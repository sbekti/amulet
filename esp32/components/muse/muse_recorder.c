#include "muse_recorder.h"

#include <ctype.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "capabilities_registry.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "ff.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mg_opus.h"
#include "muse_card.h"
#include "muse_clip.h"
#include "muse_music.h"
#include "muse_passcode.h"
#include "muse_spk_dsp.h"
#include "muse_state.h"
#include "muse_ui.h"
#include "muse_vol_show.h"
#include "ogg_opus.h"

static const char *TAG = "muse_recorder";

#define FOLDER "Recordings"
#define NAME_BYTES (FF_MAX_LFN - 5 + 1)   /* all that FAT32 takes before ".opus", and the 0 */
#define PATH_BYTES (sizeof(FOLDER "/.opus") + NAME_BYTES)
#define LISTED 50               /* with a list's rows on the screen, well under an app's 256 objects */
#define PACKET 160              /* bytes for 20 ms: 64 kbit/s. At 32, high sounds are watery */
#define SECOND OGG_OPUS_PAGE_BYTES(OGG_OPUS_PAGE_PACKETS, PACKET)   /* a page */
#define WRITTEN 8               /* pages at once: what a crash can cost, in seconds */
#define RATE 16000
#define RING (4 * RATE)         /* samples: a card may take that long */
#define AT_ONCE (RATE / 2)      /* the processor sleeps longer between larger pieces */
#define STACK (MG_OPUS_ENCODE_STACK + 2048)
#define PRIORITY 2              /* as an app's, which draws meanwhile: the ring can wait */
#define QUIET_DB -54            /* the microphones' peaks: level 0, a quiet room */
#define LOUD_DB -20             /* level 100, a voice close by */
#define PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

typedef enum { READY, RECORDING, PAUSED, PLAYING, HELD } mode_t_;   /* HELD: playing, paused */
typedef enum { NOTHING, LIST, RECORD, PLAY, DELETE, RENAME } wish_t;

typedef struct {
    char name[NAME_BYTES];
    uint32_t seconds;
} listed_t;

/* The task's. */
typedef struct {
    FIL file;
    FF_DIR dir;
    FILINFO info;
    union {
        mg_opus_enc_t enc;
        mg_opus_dec_t dec;
    };
    muse_spk_dsp_t loudness;
    int16_t pcm[MG_OPUS_MAX_SAMPLES];
    size_t ring_at, ring_len;   /* under s_lock, as the ring is */
    int16_t ring[RING];
    uint8_t pages[WRITTEN * SECOND];
} job_t;

static StaticSemaphore_t s_lock_memory;
static SemaphoreHandle_t s_lock;
/* Under s_lock. */
static TaskHandle_t s_task;
static job_t *s_job;
static struct {
    bool open;                  /* an app has the device */
    bool ready;                 /* the list is there, or there is no card */
    mode_t_ mode;
    wish_t wish;
    bool stop;                  /* what is recorded, or about to be, or what plays: no more sound comes in or out */
    char name[NAME_BYTES];      /* to play, delete or rename */
    char new_name[NAME_BYTES];
    float seek;                 /* seconds; -1: nowhere */
    uint32_t samples;           /* recorded so far, or where it plays */
    float length;               /* of what plays, in seconds */
    uint32_t lost;              /* samples that found the ring full */
    int peak;                   /* the loudest since an app last asked, 0 to 32768 */
    int count;                  /* of listed; -1: no card */
    listed_t *listed;
} s = { .seek = -1 };
static _Atomic(const char *) s_problem;
static atomic_bool s_refused, s_hurry;
static const char TOO_SLOW[] = "The card is too slow: some of it is missing.";

static void lock(void) { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

static const capability_t s_device;
static void changed(void) { capabilities_registry_event(&s_device, 0); }

/* Under s_lock: what comes in or goes out now, for a waveform. */
static void note_peak(const int16_t *pcm, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int loud = pcm[i] < 0 ? -pcm[i] : pcm[i];
        if (loud > s.peak) s.peak = loud;
    }
}

static uint32_t seconds_in(uint32_t bytes) { return bytes > OGG_OPUS_HEAD_BYTES ? (bytes - OGG_OPUS_HEAD_BYTES + SECOND / 2) / SECOND : 0; }

static void path_of(const char *name, char path[PATH_BYTES]) { snprintf(path, PATH_BYTES, FOLDER "/%s.opus", name); }

/* The newest first: the names have the time in them. */
static bool list(job_t *j)
{
    listed_t *found = heap_caps_calloc(LISTED, sizeof(*found), PSRAM);
    int count = 0;
    f_mkdir(FOLDER);   /* or it's there */
    bool ok = found && f_opendir(&j->dir, FOLDER) == FR_OK;
    while (ok && (ok = f_readdir(&j->dir, &j->info) == FR_OK) && j->info.fname[0]) {
        size_t len = strlen(j->info.fname);
        if (j->info.fattrib & (AM_DIR | AM_HID) || len <= 5 || len - 5 >= NAME_BYTES || strcmp(j->info.fname + len - 5, ".opus")) continue;
        j->info.fname[len - 5] = 0;
        int at = count;
        while (at && strcmp(found[at - 1].name, j->info.fname) < 0) at--;
        if (at == LISTED) continue;
        if (count < LISTED) count++;
        memmove(&found[at + 1], &found[at], (count - at - 1) * sizeof(*found));
        memcpy(found[at].name, j->info.fname, len - 4);   /* with the 0 */
        found[at].seconds = seconds_in((uint32_t)j->info.fsize);
    }
    f_closedir(&j->dir);
    lock();
    heap_caps_free(s.listed);
    s.listed = found;
    s.count = ok ? count : -1;
    s.ready = true;
    unlock();
    changed();
    return ok;
}

/* ---- Recording ---- */

/* The microphones hear a voice close by at -48 dBFS. This makes it -18, and evens out near and far. */
static const muse_spk_dsp_cfg_t LOUDNESS = {
    .thr_db = -45, .ratio = 4, .makeup_db = 34, .attack_ms = 3, .release_ms = 300, .ceil_db = -1, .lim_release_ms = 50,
};

/* The next 20 ms. False: there aren't as many yet. */
static bool take(job_t *j)
{
    lock();
    bool enough = j->ring_len >= MG_OPUS_FRAME_SAMPLES;
    for (int i = 0; enough && i < MG_OPUS_FRAME_SAMPLES; i++) j->pcm[i] = j->ring[(j->ring_at + i) % RING];
    if (enough) {
        j->ring_at = (j->ring_at + MG_OPUS_FRAME_SAMPLES) % RING;
        j->ring_len -= MG_OPUS_FRAME_SAMPLES;
    }
    unlock();
    if (enough) muse_spk_dsp_process(&j->loudness, j->pcm, MG_OPUS_FRAME_SAMPLES);
    return enough;
}

/* Where a page that isn't full yet, after `len` bytes of whole ones, has its packets. */
static uint8_t *packets_after(job_t *j, size_t len) { return j->pages + len + OGG_OPUS_PAGE_BYTES(OGG_OPUS_PAGE_PACKETS, 0); }

/* The whole pages. The one after them, with in_page packets, goes on at the start. */
static bool write_out(job_t *j, size_t *len, unsigned in_page)
{
    UINT put = 0;
    bool ok = !*len || (f_write(&j->file, j->pages, *len, &put) == FR_OK && put == *len && f_sync(&j->file) == FR_OK);
    memmove(packets_after(j, 0), packets_after(j, *len), in_page * PACKET);
    *len = 0;
    return ok;
}

/* Until it's stopped. False: the card failed or is full. */
static bool record(job_t *j)
{
    char path[MUSE_CARD_PATH];
    if (!mg_opus_enc_init(&j->enc) || !muse_card_new_file(&j->file, path, FOLDER, "Recording", "opus")) return false;
    muse_spk_dsp_init(&j->loudness, &LOUDNESS, RATE);
    uint32_t packets = 0, number = 0;
    unsigned in_page = 0;
    size_t len = ogg_opus_write_head(j->pages);
    bool ok = write_out(j, &len, 0), stopping = false;
    while (ok) {
        if (take(j)) {
            ok = mg_opus_encode_to(&j->enc, j->pcm, packets_after(j, len) + in_page * PACKET, PACKET) == PACKET;
            packets++;
            if (++in_page == OGG_OPUS_PAGE_PACKETS) {
                ogg_opus_write_page(j->pages + len, number++, packets, in_page, PACKET, false);
                len += SECOND;
                in_page = 0;
                if (len == sizeof(j->pages)) ok = ok && write_out(j, &len, 0);
            }
            continue;
        }
        if (stopping) break;
        lock();
        stopping = s.stop;
        bool rests = s.mode == PAUSED;
        unlock();
        if (rests || atomic_exchange(&s_hurry, false)) ok = write_out(j, &len, in_page);
        if (!stopping) ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
    if (ok) {   /* the last page has what is left, or nothing */
        uint8_t *page = j->pages + len;
        memmove(page + OGG_OPUS_PAGE_BYTES(in_page, 0), packets_after(j, len), in_page * PACKET);
        ogg_opus_write_page(page, number, packets, in_page, PACKET, true);
        len += OGG_OPUS_PAGE_BYTES(in_page, PACKET);
        ok = write_out(j, &len, 0);
    }
    ok = f_close(&j->file) == FR_OK && ok;
    ESP_LOGI(TAG, "%s %s after %u s, %u ms lost, %u B of stack left", path, ok ? "saved" : "failed", (unsigned)(packets / 50),
             (unsigned)(s.lost / (RATE / 1000)), (unsigned)uxTaskGetStackHighWaterMark(NULL));
    if (ok && s.lost > RATE / 2) atomic_store(&s_problem, TOO_SLOW);
    return ok;
}

bool muse_recorder_on(void) { return s.mode == RECORDING || s.mode == PAUSED; }
bool muse_recorder_listens(void) { return s.mode == RECORDING && !s.stop; }
int muse_recorder_seconds(void) { return muse_recorder_on() ? (int)(s.samples / RATE) : -1; }

bool muse_recorder_refuses(void)
{
    if (!muse_recorder_on()) return false;
    atomic_store(&s_refused, true);
    return true;
}
bool muse_recorder_refused(void) { return atomic_exchange(&s_refused, false); }

void muse_recorder_hurry(void)
{
    if (!muse_recorder_on()) return;
    lock();
    atomic_store(&s_hurry, true);
    if (s_task) xTaskNotifyGive(s_task);
    unlock();
}

void muse_recorder_hear(const int16_t *pcm, size_t frames)
{
    if (!muse_recorder_listens()) return;
    lock();
    job_t *j = s_job;
    if (j && muse_recorder_listens()) {
        size_t before = j->ring_len, room = RING - before, n = frames < room ? frames : room;
        for (size_t i = 0; i < n; i++) j->ring[(j->ring_at + j->ring_len + i) % RING] = pcm[i];
        j->ring_len += n;
        note_peak(pcm, n);
        s.lost += frames - n;
        s.samples += n;
        if (before < AT_ONCE && j->ring_len >= AT_ONCE) xTaskNotifyGive(s_task);
    }
    unlock();
}

/* ---- Playing ---- */

/* The voice task's: silence while the card is slow. */
static void sound(int16_t *pcm, size_t frames)
{
    lock();
    job_t *j = s_job;
    size_t n = j && s.mode == PLAYING ? (j->ring_len < frames ? j->ring_len : frames) : 0;
    for (size_t i = 0; i < n; i++) pcm[i] = j->ring[(j->ring_at + i) % RING];
    if (n) {
        j->ring_at = (j->ring_at + n) % RING;
        j->ring_len -= n;
        note_peak(pcm, n);
        s.samples += n;
        if (j->ring_len <= RING / 2) xTaskNotifyGive(s_task);
    }
    unlock();
    memset(pcm + n, 0, (frames - n) * sizeof(*pcm));
}

/* A page's sound into the ring, which has room for it. False: that was the last one. */
static bool decode(job_t *j)
{
    ogg_opus_t page;
    const uint8_t *packet;
    UINT got = 0;
    if (f_read(&j->file, j->pages, SECOND, &got) != FR_OK || !ogg_opus_open_page(&page, j->pages, got)) return false;
    for (size_t n; (n = ogg_opus_next(&page, &packet));) {
        int samples = mg_opus_decode(&j->dec, packet, n, j->pcm, MG_OPUS_MAX_SAMPLES);
        lock();
        bool still = !muse_recorder_on();   /* else the ring has what is recorded next */
        for (int i = 0; still && i < samples; i++) j->ring[(j->ring_at + j->ring_len + i) % RING] = j->pcm[i];
        if (still && samples > 0) j->ring_len += samples;
        unlock();
    }
    return got == SECOND;
}

/* s.name, until something else is wished for. False: it can't be read. */
static bool play(job_t *j)
{
    char path[PATH_BYTES];
    lock();
    path_of(s.name, path);
    unlock();
    if (f_open(&j->file, path, FA_READ) != FR_OK) return false;
    lock();
    s.seek = 0;
    unlock();
    bool more = false, sounds = false;
    for (;;) {
        lock();
        bool over = s.wish != NOTHING || s.stop || !s.open, plays = !over && s.mode == PLAYING;
        float seek = over ? -1 : s.seek;
        s.seek = -1;
        if (seek >= 0) {
            j->ring_at = j->ring_len = 0;
            s.samples = (uint32_t)(seek * RATE);
        }
        size_t waiting = j->ring_len;
        bool ends = !over && seek < 0 && !more && !waiting && s.mode == PLAYING;
        if (ends) {   /* ready to play again from the start */
            s.mode = HELD;
            s.seek = 0;
        }
        unlock();
        if (plays != sounds) muse_clip_set_source(plays ? sound : NULL);   /* it keeps the charm from sleeping */
        sounds = plays;
        if (over) break;
        if (ends) {
            changed();
        } else if (seek >= 0) {
            mg_opus_dec_init(&j->dec);
            more = f_lseek(&j->file, OGG_OPUS_HEAD_BYTES + (FSIZE_t)seek * SECOND) == FR_OK;
        } else if (more && waiting <= RING / 2) {
            more = decode(j);
        } else {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        }
    }
    f_close(&j->file);
    lock();
    if (!muse_recorder_on() && s.wish != PLAY) {   /* another one may be about to play */
        s.mode = READY;
        s.stop = false;
    }
    unlock();
    changed();
    return true;
}

/* ---- The task ---- */

static void recorder_task(void *arg)
{
    bool card = false;
    for (;;) {
        char path[PATH_BYTES], new_path[PATH_BYTES];
        lock();
        wish_t wish = s.wish;
        s.wish = NOTHING;
        path_of(s.name, path);
        path_of(s.new_name, new_path);
        bool over = wish == NOTHING && !s.open;
        job_t *j = s_job;
        if (over) {
            s_task = NULL;
            s_job = NULL;
            s.ready = false;
        }
        unlock();
        if (over) {
            if (card) muse_card_close();
            heap_caps_free(j);
            vTaskDeleteWithCaps(NULL);
            return;
        }
        if (wish == NOTHING) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        if (!card) card = muse_card_open();
        bool ok = card;
        if (wish == RECORD) {
            ok = ok && record(j);
            lock();
            s.mode = READY;
            s.stop = s.ready = false;   /* the list isn't, until it has this one */
            unlock();
            if (!ok) {
                atomic_store(&s_problem, MUSE_CARD_ADVICE);
                muse_state_set_asleep(false);   /* for the alert */
            }
        } else if (ok && wish == PLAY) {
            ok = play(j);
            if (ok) continue;
            lock();
            if (!muse_recorder_on()) s.mode = READY;
            unlock();
        } else if (ok && wish == DELETE) {
            ok = f_unlink(path) == FR_OK;
        } else if (ok && wish == RENAME) {
            ok = f_rename(path, new_path) == FR_OK;   /* never over another one */
        }
        if (!ok && (wish == DELETE || wish == RENAME)) atomic_store(&s_problem, MUSE_RECORDER_NOT_CHANGED);
        ok = list(j) && ok;
        if (!ok && card) {   /* another card may come */
            muse_card_close();
            card = false;
        }
    }
}

/* Under s_lock. The task reads the list first. */
static bool start_task(void)
{
    if (s_task) return true;
    s_job = heap_caps_calloc(1, sizeof(*s_job), PSRAM);
    if (s_job && xTaskCreatePinnedToCoreWithCaps(recorder_task, "recorder", STACK, NULL, PRIORITY, &s_task, 0, PSRAM) == pdPASS) return true;
    heap_caps_free(s_job);
    s_job = NULL;
    return false;
}

void muse_recorder_finish(int wait_ms)
{
    lock();
    bool on = muse_recorder_on();
    if (on) {
        s.stop = true;
        xTaskNotifyGive(s_task);
    }
    unlock();
    for (; on && wait_ms > 0 && muse_recorder_on(); wait_ms -= 20) vTaskDelay(pdMS_TO_TICKS(20));
}

const char *muse_recorder_problem(void) { return atomic_exchange(&s_problem, NULL); }

char *muse_recorder_text(size_t *len)
{
    lock();
    int count = muse_passcode_guest() ? 0 : s.count;
    char *text = s.ready && count >= 0 ? heap_caps_malloc(count * (NAME_BYTES + 12) + 1, PSRAM) : NULL;
    char *end = text;
    for (int i = 0; text && i < count; i++) end += sprintf(end, "%s\t%u\n", s.listed[i].name, (unsigned)s.listed[i].seconds);
    if (text) *end = 0;
    unlock();
    *len = text ? (size_t)(end - text) : 0;
    return text;
}

/* ---- The device ---- */

enum { DO_RECORD, DO_PAUSE, DO_STOP, DO_PLAY, DO_SEEK, DO_DELETE, DO_RENAME };

/* A person's own name goes after the date in the file's name, so the newest stay first: "Recording_20261226-140503 Interview". A
 * file from elsewhere has no such date, and changes its whole name. */
static size_t date_length(const char *name)
{
    size_t n = strlen("Recording_");
    if (strncmp(name, "Recording_", n)) return 0;
    for (; n < sizeof("Recording_20261226-140503") - 1; n++) {
        if (n == 18 ? name[n] != '-' : !isdigit((unsigned char)name[n])) return 0;
    }
    if (name[n] == '-') do n++; while (isdigit((unsigned char)name[n]));   /* the second of that second */
    return name[n] && name[n] != ' ' ? 0 : n;
}

static char s_renamed[NAME_BYTES];   /* while the keyboard asks, and the app is closed */

static void rename_to(const char *text)
{
    while (*text == ' ') text++;
    int length = (int)strlen(text), date = (int)date_length(s_renamed);
    while (length && text[length - 1] == ' ') length--;
    char new_name[NAME_BYTES];
    snprintf(new_name, sizeof(new_name), "%.*s%s%.*s", date, s_renamed, date && length ? " " : "", length, text);
    if (!new_name[0] || !strcmp(new_name, s_renamed)) return;
    lock();   /* its task does so once the app opens it again: with that task's memory taken now, the app couldn't start */
    if (!muse_recorder_on()) {
        strcpy(s.name, s_renamed);
        strcpy(s.new_name, new_name);
        s.wish = RENAME;
        s.ready = false;
        if (s_task) xTaskNotifyGive(s_task);
    }
    unlock();
}

static void ask_name(const char *name)
{
    size_t date = date_length(name);
    strcpy(s_renamed, name);
    muse_ui_ask_name(MUSE_RECORDER_APP, "Recording Name", name + date + (date && name[date]), NAME_BYTES - 1 - (date ? date + 1 : 0), rename_to);
}

static int device_read(const capability_t *dev, float *values)
{
    lock();
    bool ready = s.ready;
    values[0] = (float)s.mode;
    values[1] = (float)s.samples / RATE;
    values[2] = s.length;
    values[3] = (float)(muse_passcode_guest() && s.count > 0 ? 0 : s.count);
    float level = s.peak ? (20 * log10f((float)s.peak / 32768) - QUIET_DB) * 100 / (LOUD_DB - QUIET_DB) : 0;
    values[4] = level < 0 ? 0 : level > 100 ? 100 : level;
    s.peak = 0;
    unlock();
    return ready ? 5 : -1;
}

static int device_start(const capability_t *dev, int rate)
{
    lock();
    bool ok = start_task();
    s.open = ok;
    if (ok && s.wish == NOTHING && !muse_recorder_on()) {
        s.ready = false;
        s.wish = LIST;
        xTaskNotifyGive(s_task);
    }
    unlock();
    return ok ? 0 : -1;
}

static void device_stop(const capability_t *dev)
{
    lock();
    s.open = false;
    if (s_task) xTaskNotifyGive(s_task);
    unlock();
}

static int device_call(const capability_t *dev, int action, const float *params, int n, const char *text)
{
    if (muse_passcode_locked() || muse_passcode_guest_blocks() || (action == DO_RECORD && muse_state_mode(NULL) != MUSE_MODE_IDLE)) return CAPABILITY_BUSY;
    if (action == DO_RECORD) {
        lock();
        bool can = s_task && s.ready && !(muse_recorder_on() && s.stop);
        unlock();
        if (!can) return -1;
        muse_clip_stop();
        muse_music_pause();
    }
    lock();
    bool ok = s_task && s.ready, on = muse_recorder_on();
    if (action == DO_RECORD) {
        if (ok && !on) {   /* it hears from now on, while the card starts */
            s_job->ring_at = s_job->ring_len = 0;
            s.lost = 0;
            s.samples = 0;
            s.stop = false;
            s.wish = RECORD;
        }
        ok = ok && !s.stop;
        if (ok) s.mode = RECORDING;
    } else if (action == DO_PAUSE) {
        s.mode = s.mode == RECORDING ? PAUSED : s.mode == PLAYING ? HELD : s.mode;
    } else if (action == DO_STOP) {
        s.stop = s.mode != READY;
    } else if (action == DO_SEEK) {
        ok = ok && (s.mode == PLAYING || s.mode == HELD) && n > 0 && params[0] >= 0 && params[0] <= s.length;
        if (ok) s.seek = params[0];
    } else if (action == DO_PLAY && ok && s.mode == HELD && !*text) {
        s.mode = PLAYING;
    } else {   /* a recording by its name */
        int i = 0;
        while (i < s.count && strcmp(s.listed[i].name, text)) i++;
        ok = ok && !on && i < s.count;
        if (ok && action != DO_RENAME) {
            snprintf(s.name, sizeof(s.name), "%s", text);
            s.wish = action == DO_PLAY ? PLAY : DELETE;
            s.stop = false;
            s.ready = action == DO_PLAY;   /* the list is old */
            if (action == DO_PLAY) {   /* Stop may come before the card has the file */
                s.mode = PLAYING;
                s.samples = 0;
                s.length = (float)s.listed[i].seconds;
            }
        }
    }
    if (ok) xTaskNotifyGive(s_task);
    unlock();
    if (ok && action == DO_RENAME) ask_name(text);
    if (ok && action == DO_PLAY && muse_vol_is_muted()) muse_ui_show_volume();   /* why nothing is heard */
    if (ok) changed();
    return ok ? 0 : -1;
}

static const capability_field_t FIELDS[] = {
    { "state", "", 0, 4 },          /* 1: recording, 2: that paused, 3: playing, 4: that paused */
    { "seconds", "s", 0, 0 },       /* recorded so far, or where it plays */
    { "length", "s", 0, 0 },        /* of what plays */
    { "recordings", "", -1, LISTED },   /* -1: no card */
    { "level", "", 0, 100 },        /* how loud it was since the last reading */
};
static const capability_action_t ACTIONS[] = {
    [DO_RECORD] = { "record", "Starts a recording, or goes on with the paused one.", NULL, 0, false },
    [DO_PAUSE] = { "pause", "Pauses the recording, or what plays.", NULL, 0, false },
    [DO_STOP] = { "stop", "Ends and saves the recording, or stops playing.", NULL, 0, false },
    [DO_PLAY] = { "play", "Plays the recording with this name, or without one goes on.", NULL, 0, true },
    [DO_SEEK] = { "seek", "Goes to a place in what plays.", &FIELDS[1], 1, false },
    [DO_DELETE] = { "delete", "Deletes the recording with this name.", NULL, 0, true },
    [DO_RENAME] = { "rename", "Asks for another name for the recording with this name, on the gadget's keyboard.", NULL, 0, true },
};
static const char *const EVENTS[] = { "changed" };
static const capability_t s_device = {
    .name = "recorder",
    .desc = "Records speech to the microSD card, also after the app closed, and plays it. file_read(\"/recorder/list\"): the "
            "newest 50 recordings, a line each with the name, a tab and the length in seconds.",
    .fields = FIELDS,
    .n_fields = sizeof(FIELDS) / sizeof(FIELDS[0]),
    .actions = ACTIONS,
    .n_actions = sizeof(ACTIONS) / sizeof(ACTIONS[0]),
    .events = EVENTS,
    .n_events = 1,
    .read = device_read,
    .start = device_start,
    .stop = device_stop,
    .call = device_call,
};

void muse_recorder_init(void)
{
    s_lock = xSemaphoreCreateMutexStatic(&s_lock_memory);
    capabilities_registry_register(&s_device);
}
