/* Save to SD Card (muse_history_save.c) on a FAT32 card in memory, for test_history_save.py. */
#include "card_fake.h"

#include "muse_history.h"
#include "muse_history_save.c"
#include "muse_card.h"
#include "muse_clock.h"

bool muse_clock_local(struct tm *out) { (void)out; return false; }

static uint32_t s_events = 3;
static bool s_on = true;

bool muse_settings_history_card(void) { return s_on; }
int muse_settings_history_kb(void) { return 64; }
uint32_t muse_history_next(void) { return s_events; }
bool muse_history_read(uint32_t *seq, muse_history_event_t *out)
{
    *out = (muse_history_event_t){ .at_ds = *seq };
    return *seq < s_events;
}
void muse_history_event_line(char line[MUSE_HISTORY_LINE], const char *tag, uint32_t seq, const muse_history_event_t *event)
{
    (void)event;
    sprintf(line, "@%s %u\n", tag, (unsigned)seq);
}
void muse_history_end_line(char line[MUSE_HISTORY_LINE], uint32_t next, int before) { sprintf(line, "@history %u %d\n", (unsigned)next, before); }

void *heap_caps_malloc(size_t size, int caps) { (void)caps; return malloc(size); }
void *heap_caps_calloc(size_t n, size_t size, int caps) { (void)caps; return calloc(n, size); }
void heap_caps_free(void *p) { free(p); }
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *m) { pthread_mutex_init(m, NULL); return m; }
int xSemaphoreTake(SemaphoreHandle_t m, TickType_t wait) { (void)wait; return !pthread_mutex_lock(m); }
int xSemaphoreGive(SemaphoreHandle_t m) { return !pthread_mutex_unlock(m); }
int64_t esp_timer_get_time(void) { return 0; }
unsigned uxTaskGetStackHighWaterMark(TaskHandle_t task) { (void)task; return 0; }
void vTaskDelay(TickType_t ticks) { (void)ticks; }
void vTaskDeleteWithCaps(TaskHandle_t task) { (void)task; }
int xTaskCreatePinnedToCoreWithCaps(void (*run)(void *), const char *name, uint32_t stack, void *arg, int priority,
                                    TaskHandle_t *task, int core, int caps)
{
    (void)name, (void)stack, (void)priority, (void)task, (void)core, (void)caps;
    run(arg);
    return pdPASS;
}

/* What another device finds on the card; "" without the file. */
static const char *file(const char *name)
{
    static char text[4096];
    FIL f = { 0 };
    UINT got = 0;
    write_card(false);
    if (f_open(&f, name, FA_READ) == FR_OK) {
        CHECK(f_read(&f, text, sizeof(text) - 1, &got) == FR_OK);
        f_close(&f);
    }
    card_written();
    text[got] = 0;
    return text;
}

int main(void)
{
    s_disk = calloc(SECTORS, 512);
    write_card(true);
    add("song.mp3", "x", 1, "y", 1);
    card_written();
    muse_card_init();

    muse_history_save_now(100);
    CHECK(muse_history_save_result() == MUSE_HISTORY_NOT_WRITTEN);   /* no card */
    s_inserted = true;
    muse_history_save_tick();                                         /* not asked for again at once */
    CHECK(muse_history_save_result() == MUSE_HISTORY_NOT_WRITTEN);
    muse_history_save_now(100);
    CHECK(muse_history_save_result() == MUSE_HISTORY_SAVED);
    const char *first = "@event 0\n@event 1\n@event 2\n@history 3 0\n";
    CHECK(!strcmp(file(NAME), first));

    s_events = 5;
    muse_history_save_tick();                                         /* too few for a batch */
    CHECK(!strcmp(file(NAME), first));

    CHECK(muse_card_open());                                          /* as Music does, meanwhile */
    s_writes_left = 0;                                                /* the card fails, and later works again */
    muse_history_save_now(100);
    CHECK(muse_history_save_result() == MUSE_HISTORY_NOT_WRITTEN);
    s_writes_left = -1;
    muse_card_close();
    CHECK(!s_bus && !strcmp(file(NAME), first));
    muse_history_save_now(100);
    CHECK(!strcmp(file(NAME), "@event 0\n@event 1\n@event 2\n@history 3 0\n@event 3\n@event 4\n@history 5 0\n"));

    static char big[FULL];
    write_card(false);
    add(NAME, "", 0, big, sizeof(big));
    card_written();
    s_events = 6;
    muse_history_save_now(100);                                       /* full: it starts a new file */
    CHECK(!strcmp(file(NAME), "@event 5\n@history 6 0\n"));
    write_card(false);
    FILINFO info;
    CHECK(f_stat(OLD_NAME, &info) == FR_OK && info.fsize == FULL && f_stat("song.mp3", &info) == FR_OK && info.fsize == 2);
    card_written();

    s_on = false;
    s_events = 100;
    muse_history_save_tick();
    muse_history_save_now(100);
    CHECK(!strcmp(file(NAME), "@event 5\n@history 6 0\n"));
    puts("ok");
    return 0;
}
