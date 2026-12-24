/* Doom as a native module of the charm: the C library's and the Pico SDK's few functions the engine needs, over the
 * firmware's table, its tasks, picture, sound and saves.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <ctype.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "bars.h"
#include "hardware/sync.h"
#include "muse_native_api.h"
#include "pico/sem.h"
#include "port.h"

static const muse_native_host_t *host;
static void *never;        /* a semaphore that nothing gives */
static void *sound_lock;
/* Each can leave its work from anywhere, once it is to stop. */
enum { SHOW, DRAW, GAME };
static void show_run(void), draw_run(void), game_run(void);
static struct {
    void (*run)(void);
    const char *name;
    uint32_t stack;
    int core, priority;
    void *self;
    jmp_buf out;
} tasks[] = {
    [SHOW] = {show_run, "doom_show", 4096, 0, 6},
    [DRAW] = {draw_run, "doom_draw", 6144, 0, 5},
    [GAME] = {game_run, "doom_game", 16384, 1, 5},
};
static volatile bool leaving, stopping, failed;   /* asked to end; the tasks are to; after an error */
uint8_t *doom_draw_lock;

/* ---- C library ---- */

void *malloc(size_t bytes) { return host->alloc(bytes, false); }
void free(void *memory) { host->free(memory); }
void *calloc(size_t n, size_t size)
{
    void *out = malloc(n * size);
    if (out) memset(out, 0, n * size);
    return out;
}
void *realloc(void *memory, size_t bytes) { panic("realloc"); }

int vsnprintf(char *out, size_t cap, const char *format, va_list args) { return host->format(out, cap, format, args); }
int snprintf(char *out, size_t cap, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int n = host->format(out, cap, format, args);
    va_end(args);
    return n;
}
int printf(const char *format, ...) { return 0; }
int puts(const char *text) { return 0; }
int putchar(int c) { return c; }
void __assert_func(const char *file, int line, const char *func, const char *what)
{
    doom_fatal("%s:%d: %s", file, line, what);
}

/* ---- Saves: the engine's files doomsav0.dsg to 5 ----
 *
 * Each has a place of its own after the game data. The engine reads one file at a time, and writes a save whole, to
 * temp.dsg, which it then renames. */
#define SAVE_BYTES (16 * 1024)
#define SAVE_MAGIC 0x56415344u   /* "DSAV" */
typedef struct {
    uint32_t magic, bytes, sum, unused;   /* what the firmware writes last */
} save_t;

static struct {
    const uint8_t *bytes;
    size_t size, at;
} file;

static uint32_t sum(const uint8_t *bytes, size_t size)
{
    uint32_t sum = 2166136261u;
    while (size--) sum = (sum ^ *bytes++) * 16777619u;
    return sum;
}

static size_t save_at(const char *path) { return host->data_bytes + (path[strlen(path) - 5] - '0') * SAVE_BYTES; }

static bool write_save(const char *path, const void *bytes, size_t size)
{
    host->flash_leave();
    bool ok = host->data_write(save_at(path), bytes, size);
    host->flash_enter();
    return ok;
}

FILE *fopen(const char *path, const char *mode)
{
    memset(&file, 0, sizeof file);
    if (*mode == 'r') {
        const save_t *save = (const save_t *)(host->data + save_at(path));
        if (save->magic != SAVE_MAGIC || save->bytes > SAVE_BYTES - sizeof *save || sum((uint8_t *)(save + 1), save->bytes) != save->sum) {
            return NULL;
        }
        file.bytes = (const uint8_t *)(save + 1);
        file.size = save->bytes;
    }
    return (FILE *)&file;
}

int fclose(FILE *f) { return 0; }
int fseek(FILE *f, long offset, int from) { return file.at = (from == SEEK_END ? file.size : 0) + offset, 0; }
long ftell(FILE *f) { return file.at; }

size_t fread(void *out, size_t size, size_t n, FILE *f)
{
    size_t bytes = size * n;
    if (bytes > file.size - file.at) bytes = file.size - file.at;
    memcpy(out, file.bytes + file.at, bytes);
    file.at += bytes;
    return bytes / size;
}

size_t fwrite(const void *in, size_t size, size_t n, FILE *f)
{
    file.bytes = in;
    file.size = size * n;
    return n;
}

int rename(const char *from, const char *to)
{
    save_t *save = (save_t *)file.bytes - 1;   /* the engine leaves 4 KB free before the bytes */
    if (file.size > SAVE_BYTES - sizeof *save) return -1;
    *save = (save_t){SAVE_MAGIC, file.size, sum(file.bytes, file.size), 0};
    return write_save(to, save, sizeof *save + file.size) ? 0 : -1;
}

int remove(const char *path)
{
    static const save_t none;
    if (((const save_t *)(host->data + save_at(path)))->magic != SAVE_MAGIC) return 0;
    return write_save(path, &none, sizeof none) ? 0 : -1;
}

/* newlib's character classes, for toupper and friends (index 0 is EOF). */
#define CLASS(c) ((c) >= 'A' && (c) <= 'Z' ? _U | ((c) <= 'F' ? _X : 0) : (c) >= 'a' && (c) <= 'z' ? _L | ((c) <= 'f' ? _X : 0) : \
    (c) >= '0' && (c) <= '9' ? _N : (c) == ' ' ? _S | _B : (c) >= 9 && (c) <= 13 ? _C | _S : (c) < 32 || (c) == 127 ? _C : (c) < 127 ? _P : 0)
#define C4(n) CLASS(n), CLASS(n + 1), CLASS(n + 2), CLASS(n + 3)
#define C16(n) C4(n), C4(n + 4), C4(n + 8), C4(n + 12)
const char _ctype_[257] = {0, C16(0), C16(16), C16(32), C16(48), C16(64), C16(80), C16(96), C16(112)};

/* ---- Pico SDK ---- */

uint64_t time_us_64(void) { return host->time_us(); }
unsigned get_core_num(void) { return host->core() == 0; }   /* the second drawing task runs on core 0 */

static _Noreturn void leave(void)
{
    void *self = host->self();
    for (int i = 0; i < 3; i++) {
        if (self == tasks[i].self) longjmp(tasks[i].out, 1);
    }
    for (;;) host->sleep_ms(1000);   /* the firmware's task, filling the picture: the firmware restarts */
}

void doom_end(void)
{
    stopping = true;
    leave();
}

void doom_fatal(const char *format, ...)
{
    char text[200];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);
    host->log(text);
    stopping = failed = true;
    leave();
}

/* Each task holds the flash for reading except while it waits, which each does at least once a picture. */
static bool wait_for(void *sem, uint32_t ms)
{
    host->flash_leave();
    bool taken = host->sem_take(sem, ms);
    host->flash_enter();
    if (stopping) leave();
    return taken;
}

void sleep_ms(uint32_t ms) { wait_for(never, ms); }

void sem_init(semaphore_t *sem, int permits, int max) { sem->handle = host->sem_new(max, permits); }
int sem_available(semaphore_t *sem) { return host->sem_count(sem->handle); }
bool sem_release(semaphore_t *sem) { return host->sem_give(sem->handle); }
void sem_acquire_blocking(semaphore_t *sem)
{
    while (!wait_for(sem->handle, 5)) doom_sound_mix();   /* the second task's part, while it has nothing to draw */
}
bool sem_acquire_timeout_ms(semaphore_t *sem, uint32_t ms) { return wait_for(sem->handle, ms); }

/* ---- Input and sound ---- */

bool doom_input(doom_input_t *in)
{
    unsigned buttons = host->buttons();
    in->fire = buttons & 1;
    in->use = buttons & 2;
    in->menu = buttons & 4;
    in->touches = host->touches(in->at);
    return leaving;
}

/* The second task mixes ahead, in mono at the charm's 16 kHz, while it waits for something to draw. Doom's music chip
 * runs at 49,716 Hz: each sample is the mean of the three or four it lasts. */
#define DOOM_HZ 49716
#define CHARM_HZ 16000
#define MIX 160       /* frames at a time: 10 ms */
#define RING 1024     /* a power of two */
static int16_t ring[RING];
static unsigned mixed, played;   /* one writer, one reader */

void doom_sound_lock(void) { while (!wait_for(sound_lock, 100)) {} }
void doom_sound_unlock(void) { host->sem_give(sound_lock); }

void doom_sound_mix(void)
{
    static int16_t stereo[2 * (MIX * DOOM_HZ / CHARM_HZ + 2)];
    static uint32_t left;   /* of DOOM_HZ, what the samples so far didn't use */
    if (host->self() != tasks[DRAW].self || mixed + MIX - __atomic_load_n(&played, __ATOMIC_ACQUIRE) > RING) return;
    doom_sound_lock();
    doom_sound_read(stereo, (left + MIX * DOOM_HZ) / CHARM_HZ);
    doom_sound_unlock();
    const int16_t *in = stereo;
    for (int i = 0; i < MIX; i++) {
        int n = (left += DOOM_HZ) / CHARM_HZ, sum = 0;
        left %= CHARM_HZ;
        for (int k = 0; k < 2 * n; k++) sum += *in++;
        ring[(mixed + i) % RING] = sum / (2 * n);
    }
    __atomic_store_n(&mixed, mixed + MIX, __ATOMIC_RELEASE);
}

/* The firmware's sound task takes it from here. */
static void sound(int16_t *pcm, size_t frames)
{
    size_t ready = __atomic_load_n(&mixed, __ATOMIC_ACQUIRE) - played;
    for (size_t i = 0; i < frames; i++) pcm[i] = i < ready ? ring[(played + i) % RING] : 0;
    __atomic_store_n(&played, played + (frames < ready ? frames : ready), __ATOMIC_RELEASE);
}

/* ---- The picture: 320 x 200 shown at 480 x 360, Doom's own 4:3, in the middle ---- */

#define WIDTH 480
#define HEIGHT 360
#define TOP ((480 - HEIGHT) / 2)
#define FILL_ROWS 8

static uint32_t *wide_line;   /* the last line drawn, 480 pixels in the panel's byte order */
static int shown_line;

static inline uint32_t swap2(uint32_t two) { return (two & 0x00FF00FFu) << 8 | (two >> 8 & 0x00FF00FFu); }

/* Every two pixels become three, the middle one their average. */
static void widen(uint32_t *out, const uint16_t *in)
{
    for (int i = 0; i < 320; i += 4, in += 4, out += 3) {
        uint32_t a = in[0], b = in[1], c = in[2], d = in[3];
        uint32_t ab = (a & b) + (((a ^ b) & 0xF7DEu) >> 1), cd = (c & d) + (((c ^ d) & 0xF7DEu) >> 1);
        out[0] = swap2(a | ab << 16);
        out[1] = swap2(b | c << 16);
        out[2] = swap2(cd | d << 16);
    }
}

static void fill(uint8_t *dst, int stride, int row, int rows, void *arg)
{
    static uint16_t line[320] __attribute__((aligned(4)));
    for (int y = row; y < row + rows; y++, dst += stride) {
        int want = y * 5 / 9;   /* 200 lines over 360 rows */
        while (shown_line < want) {
            doom_video_line(line, ++shown_line);
            if (shown_line == want) widen(wide_line, line);
        }
        memcpy(dst, wide_line, WIDTH * 2);
    }
}

static void fill_black(uint8_t *dst, int stride, int row, int rows, void *arg) { memset(dst, 0, stride * rows); }

static uint8_t *bars;   /* the names of the controls (bars.c): TOP rows above the picture, then those below */

int doom_text(const char *text, bool note, uint8_t *gray) { return host->text(text, note, gray, TEXT_WIDE, TEXT_TALL); }

static void fill_bar(uint8_t *dst, int stride, int row, int rows, void *bar)
{
    for (int y = row; y < row + rows; y++, dst += stride) {
        const uint8_t *in = (const uint8_t *)bar + y * WIDTH;
        for (int i = 0; i < WIDTH; i++) ((uint16_t *)dst)[i] = __builtin_bswap16(in[i] >> 3 << 11 | in[i] >> 2 << 5 | in[i] >> 3);
    }
}

static void draw_bars(bool menu)
{
    doom_bars_draw(bars, menu);
    host->draw(0, 0, WIDTH, TOP, FILL_ROWS, fill_bar, bars);
    host->draw(0, TOP + HEIGHT, WIDTH, 480, FILL_ROWS, fill_bar, bars + TOP * WIDTH);
}

/* ---- Tasks ---- */

#define LEAVE_MS 3000

static void *ended;

static void show_run(void)
{
    extern semaphore_t render_frame_ready;
    extern bool menuactive;
    host->draw(0, 0, 480, 480, FILL_ROWS, fill_black, NULL);
    for (int shown_menu = -1;;) {
        while (!render_frame_ready.handle || !(sem_available(&render_frame_ready) || doom_video_melting())) sleep_ms(1);
        doom_video_next();
        if (menuactive != shown_menu) draw_bars(shown_menu = menuactive);
        shown_line = -1;
        host->draw(0, TOP, WIDTH, TOP + HEIGHT, FILL_ROWS, fill, NULL);
        sleep_ms(0);
    }
}

void pd_core1_loop(void);

static void draw_run(void)
{
    extern semaphore_t core1_wake;
    while (!core1_wake.handle) sleep_ms(1);
    for (;;) pd_core1_loop();
}

static void game_run(void) { D_DoomMain(); }

static void task(void *arg)
{
    typeof(&tasks[0]) t = arg;
    t->self = host->self();
    host->flash_enter();
    if (!setjmp(t->out)) t->run();
    host->flash_leave();
    host->sem_give(ended);
}

int module_main(const muse_native_host_t *table) __attribute__((section(".text.module_main")));
int module_main(const muse_native_host_t *table)
{
    host = table;
    doom_data = host->data;
    wide_line = host->alloc(WIDTH * 2, true);
    doom_draw_lock = host->alloc(4, true);
    bars = host->alloc(2 * TOP * WIDTH, false);
    ended = host->sem_new(3, 0);
    never = host->sem_new(1, 0);
    sound_lock = host->sem_new(1, 1);
    int started = 0;
    if (wide_line && doom_draw_lock && bars && ended && never && sound_lock) {
        *doom_draw_lock = 0;
        for (int i = 0; i < 3; i++) {
            started += host->task(task, &tasks[i], tasks[i].name, tasks[i].stack, tasks[i].core, tasks[i].priority);
        }
    }
    if (started == 3) {
        host->sound(sound);
        for (int ms = 0; !stopping && ms < LEAVE_MS; host->sleep_ms(20)) {
            leaving = leaving || host->stopping();
            if (leaving) ms += 20;   /* the game saves itself, then stops */
        }
        host->sound(NULL);
    }
    stopping = true;
    for (int i = 0; i < started; i++) host->sem_take(ended, 2000);   /* the firmware checks that they ended */
    return started < 3 || failed;
}
