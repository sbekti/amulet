/* The clip player (components/muse/muse_clip.c) for test_clip.py. main() is the app and the voice task. */
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "muse_clip.c"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static atomic_int s_blocks, s_tasks;
static bool s_no_task, s_ringing;
static int64_t s_now;

void *heap_caps_calloc(size_t n, size_t size, int caps) { (void)caps; s_blocks++; return calloc(n, size); }
void heap_caps_free(void *p) { if (p) s_blocks--; free(p); }
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *m) { pthread_mutex_init(m, NULL); return m; }
int xSemaphoreTake(SemaphoreHandle_t m, TickType_t wait) { (void)wait; CHECK(!pthread_mutex_lock(m)); return pdTRUE; }
int xSemaphoreGive(SemaphoreHandle_t m) { CHECK(!pthread_mutex_unlock(m)); return pdTRUE; }
void vTaskDelay(TickType_t ticks) { (void)ticks; usleep(200); }
int64_t esp_timer_get_time(void) { return s_now; }
bool muse_ui_ringing(void) { return s_ringing; }

typedef struct { void (*run)(void *); void *arg; } start_t;
static void *run_task(void *arg) { start_t t = *(start_t *)arg; free(arg); t.run(t.arg); return NULL; }
int xTaskCreatePinnedToCoreWithCaps(void (*run)(void *), const char *name, uint32_t stack, void *arg, int priority,
                                    TaskHandle_t *task, int core, int caps)
{
    (void)name, (void)stack, (void)priority, (void)task, (void)core, (void)caps;
    if (s_no_task) return !pdPASS;
    start_t *t = malloc(sizeof(*t));
    *t = (start_t){ run, arg };
    pthread_t thread;
    s_tasks++;
    CHECK(!pthread_create(&thread, NULL, run_task, t));
    pthread_detach(thread);
    return pdPASS;
}
void vTaskDeleteWithCaps(TaskHandle_t task) { CHECK(!task); s_tasks--; pthread_exit(NULL); }

/* ---- The app ---- */

static atomic_int s_results[16];   /* by id: how often it was done, times 10, and the result */
static void done(int32_t id, muse_clip_result_t result) { s_results[id] += 10 + (int)result; }
static void gone(void) { for (int i = 0; s_tasks && i < 20000; i++) usleep(200); CHECK(!s_tasks && !s_blocks); }

/* The voice task for up to `ms`. Returns how many of them had sound in them. */
static int listen(int ms)
{
    int loud = 0;
    int16_t pcm[320];
    for (int at = 0; at < ms; at += 20) {
        usleep(1000);
        s_now += 20000;
        if (!muse_clip_read(pcm, 320)) break;
        double sum = 0;
        for (int i = 0; i < 320; i++) sum += (double)pcm[i] * pcm[i];
        loud += sqrt(sum / 320) > 500 ? 20 : 0;
    }
    return loud;
}

static void ones(int16_t *pcm, size_t frames) { for (size_t i = 0; i < frames; i++) pcm[i] = 1000; }

int main(int argc, char **argv)
{
    CHECK(argc == 3);
    static uint8_t clip[MUSE_CLIP_BYTES_MAX], speech[MUSE_CLIP_BYTES_MAX];
    FILE *f = fopen(argv[1], "rb");   /* 1 s of a tone */
    size_t len = fread(clip, 1, sizeof(clip), f);
    fclose(f);
    f = fopen(argv[2], "rb");         /* in Opus's other mode */
    size_t speech_len = fread(speech, 1, sizeof(speech), f);
    fclose(f);
    muse_clip_init();
    CHECK(!muse_clip_playing() && !listen(100));
    muse_clip_stop();

    /* To its end, once. */
    CHECK(muse_clip_play(clip, len, 1, done) && muse_clip_playing());
    int loud = listen(3000);
    CHECK(loud >= 980 && loud <= 1020);   /* no more than the file says */
    CHECK(s_results[1] == 10 + MUSE_CLIP_ENDED && !muse_clip_playing());
    gone();

    /* Again and again: each cuts the one before, and only the last goes on to its end. */
    for (int id = 2; id < 8; id++) {
        CHECK(muse_clip_play(clip, len, id, done));
        listen(100);
        CHECK(id == 2 || s_results[id - 1] == 10 + MUSE_CLIP_CUT);
    }
    listen(3000);
    CHECK(s_results[7] == 10 + MUSE_CLIP_ENDED);
    gone();

    /* Stopped, also before its first sound. */
    CHECK(muse_clip_play(clip, len, 8, done));
    muse_clip_stop();
    CHECK(s_results[8] == 10 + MUSE_CLIP_CUT && !listen(100));
    gone();

    /* An alert rings, or Muse keeps the voice task busy. */
    CHECK(muse_clip_play(clip, len, 9, done) && listen(200));
    s_ringing = true;
    CHECK(!listen(100) && s_results[9] == 10 + MUSE_CLIP_CUT);
    s_ringing = false;
    CHECK(muse_clip_play(clip, len, 10, done) && listen(200));
    s_now += 2000000;
    CHECK(!listen(100) && s_results[10] == 10 + MUSE_CLIP_CUT);
    gone();

    /* No .opus file, one the decoder doesn't take, one cut off in the middle. */
    CHECK(muse_clip_play(speech, speech_len / 2, 12, done) && !listen(1000) && s_results[12] == 10 + MUSE_CLIP_BAD);
    s_results[12] = 0;
    static uint8_t hurt[MUSE_CLIP_BYTES_MAX];   /* a packet in the middle says it is another kind */
    memcpy(hurt, clip, len);
    for (size_t i = len / 2; i < len; i++) hurt[i] = 0;
    CHECK(muse_clip_play(hurt, len, 3, done));
    s_results[3] = 0;
    listen(3000);
    CHECK(s_results[3] == 10 + MUSE_CLIP_BAD);
    uint8_t junk[3000];
    for (size_t i = 0; i < sizeof(junk); i++) junk[i] = (uint8_t)(i * 7);
    CHECK(muse_clip_play(junk, sizeof(junk), 11, done) && !listen(1000) && s_results[11] == 10 + MUSE_CLIP_BAD);
    CHECK(muse_clip_play(speech, speech_len, 12, done) && !listen(1000) && s_results[12] == 10 + MUSE_CLIP_BAD);
    CHECK(muse_clip_play(clip, len / 2 + 7, 13, done) && !listen(1000) && s_results[13] == 10 + MUSE_CLIP_BAD);
    gone();

    /* No room for a task: the app hears it from the call alone. */
    s_no_task = true;
    CHECK(!muse_clip_play(clip, len, 14, done) && !muse_clip_playing() && !s_results[14] && !s_blocks);
    s_no_task = false;
    CHECK(muse_clip_play(clip, len, 15, done));
    s_no_task = true;           /* and what plays goes on */
    CHECK(!muse_clip_play(clip, len, 14, done) && !s_results[14] && listen(3000) > 900);
    CHECK(s_results[15] == 10 + MUSE_CLIP_ENDED);
    gone();

    /* A native app's own sound, ahead of a clip. */
    s_no_task = false;
    CHECK(muse_clip_play(clip, len, 4, done));
    muse_clip_set_source(ones);
    int16_t pcm[320];
    CHECK(muse_clip_playing() && muse_clip_read(pcm, 320) && pcm[0] == 1000 && pcm[319] == 1000);
    muse_clip_stop();
    CHECK(muse_clip_playing() && listen(100) == 100);
    muse_clip_set_source(NULL);
    CHECK(!muse_clip_playing() && !listen(100));
    gone();
    puts("ok");
    return 0;
}
