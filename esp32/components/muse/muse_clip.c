#include "muse_clip.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mg_opus.h"
#include "muse_recorder.h"
#include "muse_ui.h"
#include "ogg_opus.h"

#define RING 4096               /* samples waiting to play: 256 ms */
#define TAIL 640                /* of silence at the end: music at another rate cuts off what the speaker still holds */
#define STACK (MG_OPUS_DECODE_STACK + 2048)
#define PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define AWAY_US 500000          /* the voice task asks every 20 ms: something else had the speaker */

/* One for each clip, with a task of its own, which frees it. */
typedef struct {
    int32_t id;
    muse_clip_done_t done;
    size_t len;
    ogg_opus_t file;
    mg_opus_dec_t dec;
    size_t skip, left;          /* samples to drop, then to play */
    int16_t pcm[MG_OPUS_MAX_SAMPLES];
    /* Under s_lock from here. */
    bool decoded;               /* the rest is all in the ring */
    size_t ring_at, ring_len;
    int16_t ring[RING];
    uint8_t opus[];
} clip_t;

static StaticSemaphore_t s_lock_memory;
static SemaphoreHandle_t s_lock;
static clip_t *_Atomic s_clip;  /* the one that plays; written under s_lock */
static int64_t s_asked_us;      /* under s_lock: when the voice task last wanted sound */
static muse_clip_source_t _Atomic s_source;   /* written under s_lock */

static void lock(void) { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

enum { ANY = 0 };

static void clip_task(void *arg);

/* `next`, once it has a task, plays instead of the clip `id`, if that one still plays. The old one's task sees that it is over.
 * False without memory for the task: nothing changes. */
static bool replace(int32_t id, clip_t *next, muse_clip_result_t result)
{
    muse_clip_done_t done = NULL;
    lock();
    clip_t *old = s_clip;
    bool ok = !next || xTaskCreatePinnedToCoreWithCaps(clip_task, "clip", STACK, next, 5, NULL, 0, PSRAM) == pdPASS;
    if (ok && (id == ANY || (old && old->id == id))) {
        if (old) id = old->id, done = old->done;
        s_clip = next;
        s_asked_us = esp_timer_get_time();
    }
    unlock();
    if (done) done(id, result);
    return ok;
}

/* The next packet's sound, into the ring. False if there is none. */
static bool decode(clip_t *c)
{
    const uint8_t *packet;
    size_t len = ogg_opus_next(&c->file, &packet);
    int samples = len ? mg_opus_decode(&c->dec, packet, len, c->pcm, MG_OPUS_MAX_SAMPLES) : -1;
    if (samples < 0) return false;
    size_t from = c->skip < (size_t)samples ? c->skip : (size_t)samples, n = (size_t)samples - from;
    n = n < c->left ? n : c->left;
    c->skip -= from;
    c->left -= n;
    lock();
    for (size_t i = 0; i < n; i++) {
        c->ring[(c->ring_at + c->ring_len++) % RING] = c->pcm[from + i];
    }
    unlock();
    return true;
}

static void clip_task(void *arg)
{
    clip_t *c = arg;
    lock();     /* until replace() is done with it */
    unlock();
    const uint32_t down = 48000 / MUSE_CLIP_HZ;
    if (ogg_opus_open(&c->file, c->opus, c->len) && mg_opus_dec_init(&c->dec)) {
        c->skip = c->file.skip / down;
        c->left = c->file.samples / down;
    }
    if (!c->left) replace(c->id, NULL, MUSE_CLIP_BAD);
    while (s_clip == c) {
        lock();
        bool room = c->ring_len + TAIL <= RING;
        unlock();
        if (c->decoded || !room) {
            vTaskDelay(pdMS_TO_TICKS(20));
        } else if (!c->left) {
            lock();
            for (int i = 0; i < TAIL; i++) c->ring[(c->ring_at + c->ring_len++) % RING] = 0;
            c->decoded = true;
            unlock();
        } else if (!decode(c)) {
            replace(c->id, NULL, MUSE_CLIP_BAD);
        }
    }
    heap_caps_free(c);
    vTaskDeleteWithCaps(NULL);
}

bool muse_clip_play(const void *opus, size_t len, int32_t id, muse_clip_done_t done)
{
    if (muse_recorder_refuses()) return false;
    clip_t *c = heap_caps_calloc(1, sizeof(*c) + len, PSRAM);
    if (!c) return false;
    c->id = id;
    c->done = done;
    c->len = len;
    memcpy(c->opus, opus, len);
    bool ok = replace(ANY, c, MUSE_CLIP_CUT);
    if (!ok) heap_caps_free(c);
    return ok;
}

void muse_clip_stop(void)
{
    if (s_clip) replace(ANY, NULL, MUSE_CLIP_CUT);
}

void muse_clip_set_source(muse_clip_source_t read)
{
    lock();
    s_source = read;
    unlock();
}

bool muse_clip_playing(void) { return s_clip || s_source; }

bool muse_clip_read(int16_t *pcm, size_t frames)
{
    if (s_source) {
        lock();
        muse_clip_source_t read = s_source;
        if (read) read(pcm, frames);
        unlock();
        if (read) return true;
    }
    if (!s_clip) return false;
    int64_t now = esp_timer_get_time();
    lock();
    clip_t *c = s_clip;
    bool cut = c && (now - s_asked_us > AWAY_US || muse_ui_ringing());
    bool ended = c && c->decoded && !c->ring_len;
    int32_t id = c ? c->id : ANY;
    bool plays = c && !cut && !ended;
    s_asked_us = now;
    if (plays) {
        size_t n = c->ring_len < frames ? c->ring_len : frames;
        for (size_t i = 0; i < n; i++) {
            pcm[i] = c->ring[(c->ring_at + i) % RING];
        }
        memset(pcm + n, 0, (frames - n) * sizeof(*pcm));
        c->ring_at = (c->ring_at + n) % RING;
        c->ring_len -= n;
    }
    unlock();
    if (cut || ended) replace(id, NULL, cut ? MUSE_CLIP_CUT : MUSE_CLIP_ENDED);
    return plays;
}

void muse_clip_init(void) { s_lock = xSemaphoreCreateMutexStatic(&s_lock_memory); }
