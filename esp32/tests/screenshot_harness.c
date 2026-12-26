/* Screenshots (muse_screenshot.c) on a FAT32 card in memory, for test_screenshot.py. */
#include "card_fake.h"

#include <stdbool.h>
#include <time.h>

#include "lvgl.h"
#include "muse_card.h"
#include "muse_screenshot.h"

#define NAME "Screenshots/Screenshot_20261226-143015"
#define ADVICE "Insert a microSD card formatted as FAT32, with free space."

static uint16_t s_pixels[64 * 64];
static lv_draw_buf_t s_picture = { { 64, 64 }, (uint8_t *)s_pixels };
static bool s_clock = true, s_private, s_no_memory;
static int s_pictures, s_locks;
static char s_pill[32];

lv_draw_buf_t *muse_ui_capture(void)
{
    CHECK(!s_pill[0]);   /* the last one's pill is gone */
    if (s_private || s_no_memory) return NULL;
    s_pictures++;
    return &s_picture;
}
void lv_draw_buf_destroy(lv_draw_buf_t *picture) { CHECK(picture == &s_picture); s_pictures--; }
bool muse_settings_private_screen(void) { return s_private; }
void muse_app_view_lock(void) { s_locks++; }
void muse_app_view_unlock(void) { s_locks--; }
void muse_passcode_ui_toast(const char *text) { CHECK(s_locks == 1); strcpy(s_pill, text); }
bool muse_clock_local(struct tm *out)
{
    *out = (struct tm){ .tm_year = 126, .tm_mon = 11, .tm_mday = 26, .tm_hour = 14, .tm_min = 30, .tm_sec = 15 };
    return s_clock;
}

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

/* Takes one. The alert's words, or NULL and the pill. */
static const char *take(void)
{
    muse_screenshot_take();
    const char *problem = muse_screenshot_problem();
    CHECK(!s_pictures && !s_locks && !muse_screenshot_problem());
    CHECK(!strcmp(s_pill, problem ? "" : "Screenshot saved"));
    return problem;
}

/* The files another device finds there. */
static int files(void)
{
    int count = 0;
    FF_DIR dir;
    FILINFO info;
    write_card(false);
    if (f_opendir(&dir, "Screenshots") == FR_OK) {
        while (f_readdir(&dir, &info) == FR_OK && info.fname[0]) count++;
    }
    card_written();
    return count;
}

static bool whole(const char *name)
{
    static uint8_t data[64 * 1024];
    FIL f = { 0 };
    UINT got = 0;
    write_card(false);
    bool ok = f_open(&f, name, FA_READ) == FR_OK && f_read(&f, data, sizeof(data), &got) == FR_OK && got > 2000 &&
              !memcmp(data, "\x89PNG", 4) && !memcmp(data + got - 8, "IEND", 4);
    f_close(&f);
    card_written();
    return ok;
}

int main(void)
{
    for (int i = 0; i < 64 * 64; i++) s_pixels[i] = (uint16_t)(i * i * 31);
    s_disk = calloc(SECTORS, 512);
    write_card(true);
    add("song.mp3", "x", 1, "y", 1);
    card_written();
    muse_card_init();

    CHECK(!strcmp(take(), ADVICE));   /* no card */
    s_inserted = true;
    CHECK(!take() && whole(NAME ".png"));
    CHECK(!take() && !take() && whole(NAME "-2.png") && whole(NAME "-3.png"));   /* within one second */
    s_clock = false;
    CHECK(!take() && !take() && whole("Screenshots/Screenshot.png") && whole("Screenshots/Screenshot-2.png"));
    s_clock = true;
    CHECK(files() == 5);

    s_private = true;
    CHECK(!strcmp(take(), "This page is private."));
    s_private = false;
    s_no_memory = true;
    CHECK(!strcmp(take(), "Try again."));
    s_no_memory = false;
    CHECK(!s_bus);

    /* Pulled out at any moment, while Music has the card open: it says so, and the next one works. */
    CHECK(muse_card_open());
    int writes = 0;
    for (const char *problem = ADVICE; problem; writes++) {
        s_writes_left = writes;
        problem = take();
        CHECK(!problem || !strcmp(problem, ADVICE));
    }
    CHECK(writes > 10);
    s_writes_left = -1;
    CHECK(!take());
    muse_card_close();
    CHECK(!s_bus);

    /* Full: no part of a file is left. */
    write_card(false);
    FIL big = { 0 };
    DWORD clusters;
    FATFS *fs;
    CHECK(f_getfree("", &clusters, &fs) == FR_OK);
    CHECK(f_open(&big, "big", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK);
    CHECK(f_lseek(&big, (FSIZE_t)(clusters - 4) * 512) == FR_OK);
    CHECK(f_close(&big) == FR_OK);
    card_written();
    int before = files();
    CHECK(!strcmp(take(), ADVICE) && files() == before);
    puts("ok");
    return 0;
}
