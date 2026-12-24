/* Runs the engine on a computer, on one thread and a virtual clock, so a run always gives the same frames.
 *
 *   doom DATA [-frames N] [-every N] [-out DIR] [-wav FILE] [-input FILE]
 *
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <setjmp.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "pico/sem.h"
#include "port.h"

#define FRAME_US 28571   /* a tic */
#define RATE 49716

static uint64_t now_us;
static jmp_buf done;
static int frames, frame_limit = 1000, every;
static const char *out_dir = ".";
static FILE *wav;
static uint32_t hash = 2166136261u;
static uint64_t sound_frames;

uint64_t time_us_64(void) { return now_us; }
unsigned get_core_num(void) { return 0; }
static uint8_t draw_lock;
uint8_t *doom_draw_lock = &draw_lock;

/* -input FILE: a line for each change, "TIC fire use X Y X Y", with -1 for a finger that isn't there. fire 2 is the menu. "TIC leave" ends the game. */
static FILE *script;
bool doom_input(doom_input_t *in)
{
    static doom_input_t now;
    static int tic, next = -1;
    static bool leave;
    char line[80];
    for (tic++; script && next <= tic;) {
        static doom_input_t coming;
        static bool leaving;
        if (next >= 0) now = coming, leave = leaving;
        if (!fgets(line, sizeof line, script)) {
            next = 1 << 30;
            break;
        }
        int fire = 0, use = 0, x[2] = {-1, -1}, y[2];
        leaving = strstr(line, "leave");
        sscanf(line, "%d %d %d %d %d %d %d", &next, &fire, &use, &x[0], &y[0], &x[1], &y[1]);
        coming = (doom_input_t){.fire = fire == 1, .use = use, .menu = fire == 2};
        for (int i = 0; i < 2; i++) {
            if (x[i] < 0) continue;
            coming.at[coming.touches][0] = x[i];
            coming.at[coming.touches++][1] = y[i];
        }
    }
    *in = now;
    return leave;
}

void doom_end(void) { longjmp(done, 1); }
void doom_sound_mix(void) {}   /* play_sound does it, by the clock */
void doom_sound_lock(void) {}   /* one thread */
void doom_sound_unlock(void) {}

void doom_fatal(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    fputs("doom: ", stderr);
    vfprintf(stderr, format, args);
    fputc('\n', stderr);
    va_end(args);
    longjmp(done, 2);
}

static void play_sound(void)
{
    static int16_t pcm[2 * 1024];
    while (sound_frames < now_us * RATE / 1000000) {
        doom_sound_read(pcm, 1024);
        if (wav) fwrite(pcm, 4, 1024, wav);
        sound_frames += 1024;
    }
}

static void show(void)
{
    static uint16_t picture[200][320];
    doom_video_next();
    for (int y = 0; y < 200; y++) doom_video_line(picture[y], y);
    for (size_t i = 0; i < sizeof picture; i++) hash = (hash ^ ((uint8_t *)picture)[i]) * 16777619u;
    if (every && frames % every == 0) {
        char path[512];
        snprintf(path, sizeof path, "%s/frame%05d.ppm", out_dir, frames);
        FILE *f = fopen(path, "wb");
        if (!f) doom_fatal("can't write %s", path);
        fprintf(f, "P6 320 200 255\n");
        for (int i = 0; i < 320 * 200; i++) {
            uint16_t p = picture[0][i];
            uint8_t rgb[3] = {(p >> 11) * 255 / 31, (p >> 5 & 63) * 255 / 63, (p & 31) * 255 / 31};
            fwrite(rgb, 1, 3, f);
        }
        fclose(f);
    }
    if (++frames >= frame_limit) longjmp(done, 1);
}

static void step(uint32_t us)
{
    now_us += us;
    play_sound();
}

void sleep_ms(uint32_t ms) { step((ms ? ms : 1) * 1000); }

void sem_init(semaphore_t *sem, int permits, int max) { sem->permits = permits; sem->max = max; }
int sem_available(semaphore_t *sem) { return sem->permits; }

extern semaphore_t render_frame_ready, display_frame_freed, core1_done;
void pd_core1_loop(void);

bool sem_release(semaphore_t *sem)
{
    if (sem->permits == sem->max) return false;
    sem->permits++;
    return true;
}

/* On one thread, a wait runs what would end it: the picture being shown, or the second drawing task. */
void sem_acquire_blocking(semaphore_t *sem)
{
    while (!sem->permits) {
        if (sem == &core1_done) {
            pd_core1_loop();
        } else if (sem_available(&render_frame_ready) || sem == &display_frame_freed) {
            show();
            step(FRAME_US);
        } else {
            doom_fatal("deadlock");
        }
    }
    sem->permits--;
}

bool sem_acquire_timeout_ms(semaphore_t *sem, uint32_t ms)
{
    if (!sem->permits) return false;
    sem->permits--;
    return true;
}

int main(int argc, char **argv)
{
    if (argc < 2) return fprintf(stderr, "usage: doom DATA [-frames N] [-every N] [-out DIR] [-wav FILE] [-input FILE]\n"), 1;
    for (int i = 2; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "-frames")) frame_limit = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "-every")) every = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "-out")) out_dir = argv[i + 1];
        else if (!strcmp(argv[i], "-wav")) wav = fopen(argv[i + 1], "wb");
        else if (!strcmp(argv[i], "-input")) script = fopen(argv[i + 1], "r");
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) return perror(argv[1]), 1;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    uint8_t *data = malloc(size);
    if (!data || fread(data, 1, size, f) != (size_t)size) return fprintf(stderr, "can't read %s\n", argv[1]), 1;
    fclose(f);
    doom_data = data;
    int how = setjmp(done);
    if (!how) D_DoomMain();
    if (wav) fclose(wav);
    printf("%d frames, picture %08x, %.1f s of game time\n", frames, hash, now_us / 1e6);
    return how != 1;
}
