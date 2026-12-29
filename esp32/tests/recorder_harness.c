/* The recorder (components/muse/muse_recorder.c) with ESP-IDF's own FatFs and a FAT32 card in memory, for test_recorder.py. main() is
 * the app and the voice task. harness SOUND.raw OUT.opus: 16 kHz mono in, the first recording out. */
#include <math.h>
#include <time.h>
#include <unistd.h>

#include "muse_recorder.c"

#include "card_fake.h"

/* ---- FreeRTOS, memory and the rest ---- */

static atomic_int s_blocks, s_tasks, s_events;
void *heap_caps_calloc(size_t n, size_t size, int caps) { (void)caps; s_blocks++; return calloc(n, size); }
void *heap_caps_malloc(size_t size, int caps) { return heap_caps_calloc(1, size, caps); }
void heap_caps_free(void *p) { if (p) s_blocks--; free(p); }

SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *m) { pthread_mutex_init(m, NULL); return m; }
int xSemaphoreTake(SemaphoreHandle_t m, TickType_t wait) { (void)wait; CHECK(!pthread_mutex_lock(m)); return pdTRUE; }
int xSemaphoreGive(SemaphoreHandle_t m) { CHECK(!pthread_mutex_unlock(m)); return pdTRUE; }
void vTaskDelay(TickType_t ticks) { usleep(ticks * 100); }
unsigned uxTaskGetStackHighWaterMark(TaskHandle_t task) { return 0; }

static pthread_mutex_t s_note_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_note = PTHREAD_COND_INITIALIZER;
static uint32_t s_notes;
static void *run_task(void *arg) { recorder_task(arg); return NULL; }
int xTaskCreatePinnedToCoreWithCaps(void (*run)(void *), const char *name, uint32_t stack, void *arg, int priority,
                                    TaskHandle_t *task, int core, int caps)
{
    pthread_t thread;
    CHECK(run == recorder_task);
    s_tasks++;
    *task = &s_notes;
    CHECK(!pthread_create(&thread, NULL, run_task, NULL));
    pthread_detach(thread);
    return pdPASS;
}
void vTaskDeleteWithCaps(TaskHandle_t task) { CHECK(!task); s_tasks--; pthread_exit(NULL); }
void xTaskNotifyGive(TaskHandle_t task)
{
    CHECK(task);
    pthread_mutex_lock(&s_note_lock);
    s_notes++;
    pthread_cond_signal(&s_note);
    pthread_mutex_unlock(&s_note_lock);
}
uint32_t ulTaskNotifyTake(int clear, TickType_t wait)
{
    CHECK(clear && wait == portMAX_DELAY);
    pthread_mutex_lock(&s_note_lock);
    while (!s_notes) pthread_cond_wait(&s_note, &s_note_lock);
    s_notes = 0;
    pthread_mutex_unlock(&s_note_lock);
    return 1;
}

static bool s_muted;
static int s_volume_shown;
bool muse_settings_speaker_on(void) { return !s_muted; }
int muse_settings_volume(void) { return 50; }
void muse_ui_show_volume(void) { s_volume_shown++; }
static char s_asked[NAME_BYTES];
static int s_longest;
static void (*s_named)(const char *name);
void muse_ui_ask_name(const char *app, const char *title, const char *name, int max_len, void (*done)(const char *name))
{
    CHECK(!strcmp(app, "recorder"));
    s_longest = max_len;
    snprintf(s_asked, sizeof(s_asked), "%s", name);
    s_named = done;
}

static const capability_t *s_dev;
bool capabilities_registry_register(const capability_t *dev) { s_dev = dev; return true; }
void capabilities_registry_event(const capability_t *dev, int event) { CHECK(dev == s_dev && !event); s_events++; }
static bool s_guest;
bool muse_passcode_guest(void) { return s_guest; }
static bool s_code;
bool muse_passcode_locked(void) { return s_code; }
static int s_guest_alerts;
void muse_passcode_request_keypad(muse_pass_why_t why) { CHECK(why == MUSE_PASS_WHY_BLOCKED); s_guest_alerts++; }
static atomic_int s_wakes;
void muse_state_set_asleep(bool asleep) { CHECK(!asleep); s_wakes++; }
static muse_mode_t s_mode = MUSE_MODE_IDLE;
muse_mode_t muse_state_mode(float *since) { return s_mode; }
static int s_second;
bool muse_clock_local(struct tm *out)
{
    *out = (struct tm){ .tm_year = 126, .tm_mon = 11, .tm_mday = 26, .tm_hour = 14, .tm_min = 5, .tm_sec = s_second };
    return true;
}
static _Atomic(muse_clip_source_t) s_source;
void muse_clip_set_source(muse_clip_source_t read) { s_source = read; }
static int s_clips_stopped, s_music_paused;
void muse_clip_stop(void) { s_clips_stopped++; }
void muse_music_pause(void) { s_music_paused++; }

/* ---- The app, and the voice task ---- */

#define UNTIL(x) do { for (int i_ = 0; !(x); i_++) { if (i_ == 4000) { fprintf(stderr, "line %d: never %s\n", __LINE__, #x); exit(1); } usleep(500); } } while (0)

static float s_values[5];
static int state(void) { return s_dev->read(s_dev, s_values) == 5 ? (int)s_values[0] : -1; }
static float seconds(void) { return state() < 0 ? -1 : s_values[1]; }
static int call(const char *action, const char *text, float value)
{
    for (int i = 0; i < s_dev->n_actions; i++) {
        if (!strcmp(s_dev->actions[i].name, action)) return s_dev->call(s_dev, i, &value, 1, text);
    }
    CHECK(!"an action");
    return -1;
}
static char s_list[4096];
static const char *listed(void)
{
    size_t len;
    char *text = muse_recorder_text(&len);
    CHECK(!text || strlen(text) == len);
    snprintf(s_list, sizeof(s_list), "%s", text ? text : "none");
    heap_caps_free(text);
    return s_list;
}
static void open_app(void) { CHECK(!s_dev->start(s_dev, 0)); UNTIL(state() >= 0); }

static int16_t s_sound[RATE * 60];
static size_t s_said;
/* Speaks for `ms`, no faster than the recorder can take it. */
static void say(int ms)
{
    for (int i = 0; i < ms / 20 && muse_recorder_on(); i++, s_said += 320) {
        UNTIL(!muse_recorder_on() || !s_job || s_job->ring_len < RING / 2);
        muse_recorder_hear(s_sound + s_said % (RATE * 60), 320);
    }
}
static int16_t s_heard[RATE * 60];
static size_t s_played;
static void hear(int ms)
{
    for (int i = 0; i < ms / 20; i++, s_played += 320) {
        UNTIL(state() != PLAYING || (s_source && s_job->ring_len >= 320));
        muse_clip_source_t read = s_source;
        if (read) read(s_heard + s_played, 320);
        else memset(s_heard + s_played, 0, 640);
    }
}
/* How high the tone is that was heard in the last `ms`: second N of the sound has 300 + 10 N Hz. */
static int tone_of_last(int ms)
{
    int crossings = 0, n = ms * 16;
    for (size_t i = s_played - n + 1; i < s_played; i++) crossings += s_heard[i - 1] < 0 && s_heard[i] >= 0;
    return (crossings * 1000 + ms / 2) / ms;
}
static bool near(float a, float b) { return fabsf(a - b) < 0.11f; }

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    double phase = 0;
    for (int i = 0; i < (int)(sizeof(s_sound) / 2); i++) s_sound[i] = (int16_t)(800 * sin(phase += 2 * M_PI * (300 + 10 * (i / RATE)) / RATE));
    s_disk = calloc(SECTORS, 512);
    muse_card_init();
    muse_recorder_init();
    CHECK(!muse_recorder_on() && muse_recorder_seconds() < 0 && state() < 0);

    /* Refused, it leaves the music alone. */
    CHECK(call("record", "", 0) < 0 && !s_clips_stopped && !s_music_paused);

    /* No card, then one. */
    open_app();
    CHECK(s_values[3] == -1 && !strcmp(listed(), "none"));
    CHECK(!call("record", "", 0));
    UNTIL(!muse_recorder_on());
    const char *problem = NULL;
    UNTIL((problem = muse_recorder_problem()));
    CHECK(!strcmp(problem, MUSE_CARD_ADVICE) && !muse_recorder_problem());
    UNTIL(s_wakes == 1);
    write_card(true);
    add("Notes.txt", "", 0, "x", 1);
    card_written();
    s_inserted = true;
    open_app();
    CHECK(s_values[3] == 0 && !strcmp(listed(), ""));

    /* 40 s, with a pause after 25. */
    CHECK(!call("record", "", 0) && muse_recorder_listens());
    say(25000);
    CHECK(near(seconds(), 25) && muse_recorder_seconds() >= 24);
    CHECK(s_values[4] > 60 && s_values[4] < 90 && state() == RECORDING && !s_values[4]);   /* the tone, then nothing since */
    CHECK(muse_recorder_refuses() && muse_recorder_refused() && !muse_recorder_refused());
    CHECK(!call("record", "", 0) && call("play", "x", 0) && call("delete", "x", 0));   /* it goes on */
    CHECK(!call("pause", "", 0) && state() == PAUSED && !muse_recorder_listens() && muse_recorder_on());
    muse_recorder_hear(s_sound, 320);   /* one on its way */
    CHECK(near(seconds(), 25));
    CHECK(!call("record", "", 0) && state() == RECORDING);
    /* The app closes meanwhile, and opens again. */
    s_dev->stop(s_dev);
    say(15500);
    open_app();
    CHECK(near(seconds(), 40.5f) && !call("stop", "", 0));
    UNTIL(state() == READY && s_values[3] == 1 && !muse_recorder_refuses());
    CHECK(!strcmp(listed(), "Recording_20261226-140500\t41\n") && !muse_recorder_problem());

    /* Power Off, with the app closed: nothing stays behind. */
    s_second = 1;
    CHECK(!call("record", "", 0));
    s_dev->stop(s_dev);
    say(3000);
    muse_recorder_finish(2000);
    CHECK(!muse_recorder_on());
    UNTIL(!s_tasks);
    CHECK(!s_bus && state() < 0);
    open_app();
    CHECK(!strcmp(listed(), "Recording_20261226-140501\t3\nRecording_20261226-140500\t41\n"));

    /* Playing. */
    s_muted = true;   /* it shows why nothing is heard */
    CHECK(call("play", "nothing", 0) < 0 && !s_volume_shown && !call("play", "Recording_20261226-140500", 0) && s_volume_shown == 1);
    s_muted = false;
    UNTIL(state() == PLAYING);
    CHECK(s_values[2] == 41);
    hear(3000);
    CHECK(near(seconds(), 3) && tone_of_last(500) == 320);
    CHECK(!call("seek", "", 30));
    UNTIL(near(seconds(), 30) && s_job->ring_len);
    hear(500);
    CHECK(near(seconds(), 30.5f) && abs(tone_of_last(400) - 600) <= 5);
    CHECK(!call("pause", "", 0) && state() == HELD);
    hear(100);
    CHECK(near(seconds(), 30.5f) && !s_heard[s_played - 1] && !call("play", "", 0) && state() == PLAYING);
    CHECK(!call("seek", "", 39));
    UNTIL(near(seconds(), 39));
    for (int i = 0; i < 200 && state() == PLAYING; i++) hear(20);
    UNTIL(state() == HELD);
    CHECK(!call("play", "", 0));   /* from the start */
    UNTIL(seconds() < 1 && s_job->ring_len);
    hear(1000);
    CHECK(tone_of_last(500) == 300);
    CHECK(!call("play", "Recording_20261226-140500", 0) && !call("play", "Recording_20261226-140501", 0));   /* another, at once */
    UNTIL(state() == PLAYING && s_values[2] == 3);

    /* Record while it plays, and just as it seeks: the beginning stays. */
    s_second = 5;
    CHECK(!call("seek", "", 1) && !call("record", "", 0) && muse_recorder_listens() && s_clips_stopped && s_music_paused);
    say(2000);
    CHECK(near(seconds(), 2) && !call("stop", "", 0));
    UNTIL(state() == READY && s_values[3] == 3);
    CHECK(strstr(listed(), "Recording_20261226-140505\t2\n") == s_list);
    /* Stop before the card is ready: what was said is saved, and no more comes in. */
    CHECK(!call("record", "", 0));
    for (int i = 0; i < 50; i++) muse_recorder_hear(s_sound + i * 320, 320);
    CHECK(!call("stop", "", 0) && !muse_recorder_listens());
    muse_recorder_hear(s_sound, 320);
    UNTIL(state() == READY && s_values[3] == 4);
    CHECK(strstr(listed(), "Recording_20261226-140505-2\t1\n") == s_list);
    s_mode = MUSE_MODE_THINKING;
    CHECK(call("record", "", 0) == CAPABILITY_BUSY);
    s_mode = MUSE_MODE_IDLE;
    CHECK(!call("delete", "Recording_20261226-140505", 0));
    UNTIL(state() == READY && !strstr(listed(), "140505\t"));
    CHECK(!call("delete", "Recording_20261226-140505-2", 0));
    UNTIL(state() == READY && s_values[3] == 2);
    /* Back at once after a tap on one. */
    CHECK(!call("play", "Recording_20261226-140500", 0) && !call("stop", "", 0));
    UNTIL(state() == READY);
    usleep(20000);
    CHECK(state() == READY && !s_source);
    s_code = true;
    CHECK(call("play", "Recording_20261226-140500", 0) == CAPABILITY_BUSY && call("record", "", 0) == CAPABILITY_BUSY);
    s_code = false;
    s_dev->stop(s_dev);
    UNTIL(!s_tasks && !s_source);

    s_second = 1;
    /* A guest sees and does nothing, but what is recorded goes on. */
    open_app();
    CHECK(!call("record", "", 0));
    say(1000);
    s_guest = true;
    CHECK(call("stop", "", 0) == CAPABILITY_BUSY && s_guest_alerts == 1 && !strcmp(listed(), ""));
    say(1000);
    s_guest = false;
    CHECK(!call("stop", "", 0));
    UNTIL(state() == READY && s_values[3] == 3);
    CHECK(!call("delete", "Recording_20261226-140501-2", 0));
    UNTIL(state() == READY && s_values[3] == 2);

    /* Paused, or before the power may go: what there is is on the card, but for the last second. */
    s_second = 6;
    CHECK(!call("record", "", 0));
    say(3500);
    int before = s_disk_writes;
    CHECK(!call("pause", "", 0));
    UNTIL(s_disk_writes > before);
    CHECK(!call("record", "", 0));
    say(2700);
    UNTIL(s_job->ring_len < AT_ONCE);
    before = s_disk_writes;
    muse_recorder_hurry();
    UNTIL(s_disk_writes > before);
    say(1000);
    CHECK(!call("stop", "", 0));
    UNTIL(state() == READY && s_values[3] == 3);
    CHECK(strstr(listed(), "Recording_20261226-140506\t7\n") == s_list);
    CHECK(!call("play", "Recording_20261226-140506", 0));
    UNTIL(state() == PLAYING);
    UNTIL(s_source);
    CHECK(!call("pause", "", 0));
    UNTIL(!s_source);   /* the charm may sleep */
    CHECK(!call("delete", "Recording_20261226-140506", 0));
    UNTIL(state() == READY && s_values[3] == 2);

    /* Faster than the card takes it: it says so. */
    s_second = 7;
    CHECK(!call("record", "", 0));
    for (int i = 0; i < 20000 && !s.lost; i++) muse_recorder_hear(s_sound, 320);
    CHECK(s.lost);
    s.lost = RATE;
    CHECK(!call("stop", "", 0));
    UNTIL((problem = muse_recorder_problem()));
    CHECK(!strcmp(problem, TOO_SLOW));
    UNTIL(state() == READY && s_values[3] == 3);
    CHECK(!call("delete", "Recording_20261226-140507", 0));
    UNTIL(state() == READY && s_values[3] == 2);

    /* The card is pulled out, or full, while it records: what was written stays. */
    s_second = 2;
    CHECK(!call("record", "", 0));
    say(20000);
    UNTIL(s_job->ring_len < AT_ONCE);
    s_inserted = false;
    say(16000);
    UNTIL(!muse_recorder_on());
    UNTIL((problem = muse_recorder_problem()));
    UNTIL(state() == READY && s_values[3] == -1);
    s_inserted = true;
    open_app();
    CHECK(strstr(listed(), "Recording_20261226-140502\t16\n") == s_list);
    /* A name of its own comes after the date, while the app is closed. Another takes its place, and an empty one takes it away. */
    static const char *const NAMES[][2] = { { " Team meeting ", "Recording_20261226-140502 Team meeting\t16\n" },
                                            { "Doctor", "Recording_20261226-140502 Doctor\t16\n" }, { "", "Recording_20261226-140502\t16\n" } };
    static const char *const BEFORE[] = { "", "Team meeting", "Doctor" };
    for (int i = 0; i < 3; i++) {
        char name[NAME_BYTES];
        snprintf(name, sizeof(name), "%.*s", (int)strcspn(s_list, "\t"), s_list);
        CHECK(!call("rename", name, 0) && !strcmp(s_asked, BEFORE[i]));
        s_dev->stop(s_dev);
        UNTIL(!s_tasks);
        s_named(NAMES[i][0]);
        CHECK(!s_tasks);
        open_app();
        CHECK(strstr(listed(), NAMES[i][1]) == s_list && !muse_recorder_problem());
    }
    /* As long as FAT32 allows: it is listed and can be asked for again. */
    char longest[NAME_BYTES] = "";
    CHECK(!call("rename", "Recording_20261226-140502", 0) && s_longest == 255 - 5 - 26);
    memset(longest, 'x', s_longest);
    s_dev->stop(s_dev);
    UNTIL(!s_tasks);
    s_named(longest);
    open_app();
    char full[2 * NAME_BYTES];
    snprintf(full, sizeof(full), "Recording_20261226-140502 %s", longest);
    CHECK(strstr(listed(), full) == s_list && !strncmp(s_list + strlen(full), "\t16\n", 4) && !muse_recorder_problem());
    CHECK(!call("rename", full, 0) && !strcmp(s_asked, longest));
    s_dev->stop(s_dev);
    UNTIL(!s_tasks);
    s_named("");
    open_app();
    CHECK(strstr(listed(), "Recording_20261226-140502\t16\n") == s_list && !muse_recorder_problem());
    CHECK(date_length("Recording_20261226-140502-12 A") == 28 && !date_length("Recording_Interview") && !date_length("Recording_20261226-140502x"));
    s_inserted = false;   /* it says so when it can't delete */
    CHECK(!call("delete", "Recording_20261226-140502", 0));
    UNTIL((problem = muse_recorder_problem()));
    CHECK(!strcmp(problem, MUSE_RECORDER_NOT_CHANGED));
    s_inserted = true;
    s_dev->stop(s_dev);
    UNTIL(!s_tasks);
    open_app();
    CHECK(strstr(listed(), "Recording_20261226-140502\t16\n") == s_list);
    s_second = 3;
    CHECK(!call("record", "", 0));
    say(4000);
    s_writes_left = 2;
    say(16000);
    UNTIL(!muse_recorder_on());
    UNTIL((problem = muse_recorder_problem()));
    s_writes_left = -1;
    s_dev->stop(s_dev);
    UNTIL(!s_tasks);
    CHECK(!s_bus && s_blocks == 1);   /* the list */

    write_card(false);
    FIL f;
    UINT n;
    static uint8_t file[400000];
    CHECK(f_open(&f, "Recordings/Recording_20261226-140500.opus", FA_READ) == FR_OK && f_read(&f, file, sizeof(file), &n) == FR_OK);
    CHECK(n > 40 * SECOND && n < sizeof(file));
    CHECK(f_close(&f) == FR_OK);
    FILE *out = fopen(argv[1], "wb");
    CHECK(fwrite(file, 1, n, out) == n && !fclose(out));
    puts("ok");
    return 0;
}
