/* The music player (components/muse/muse_music.c) with ESP-IDF's own FatFs and a FAT32 card in memory, for
 * test_music.py. main() is the app and the voice task. */
#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "muse_audio.h"
#include "muse_music.c"
#include "muse_music_cover.c"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

/* ---- The card ---- */

enum { SECTORS = 80000 };   /* enough clusters for FAT32 */
static uint8_t *s_disk;
static bool s_inserted;
static atomic_int s_sectors_read;
static int s_bus, s_slots;   /* taken and not given back */

esp_err_t spi_bus_initialize(int host, const spi_bus_config_t *bus, int dma)
{
    (void)host, (void)bus, (void)dma;
    CHECK(s_bus++ == 0);
    return ESP_OK;
}
esp_err_t spi_bus_free(int host) { (void)host; CHECK(--s_bus == 0 && !s_slots); return ESP_OK; }
esp_err_t sdspi_host_init_device(const sdspi_device_config_t *c, int *slot) { (void)c; *slot = 1; s_slots++; return ESP_OK; }
esp_err_t sdspi_host_remove_device(int slot) { (void)slot; s_slots--; return ESP_OK; }
esp_err_t sdmmc_card_init(const sdmmc_host_t *host, sdmmc_card_t *card)
{
    (void)host;
    card->csd.sector_size = 512;
    return s_inserted ? ESP_OK : ESP_FAIL;
}
esp_err_t sdmmc_read_sectors(sdmmc_card_t *card, void *out, size_t sector, size_t count)
{
    (void)card;
    if (!s_inserted) return ESP_FAIL;
    CHECK(sector + count <= SECTORS);
    s_sectors_read += (int)count;
    memcpy(out, s_disk + sector * 512, count * 512);
    return ESP_OK;
}

/* Another device writes the card. */
static DSTATUS writer_ok(BYTE d) { (void)d; return 0; }
static DRESULT writer_read(BYTE d, BYTE *out, uint32_t sector, UINT n)
{
    (void)d;
    memcpy(out, s_disk + sector * 512ul, n * 512ul);
    return RES_OK;
}
static DRESULT writer_write(BYTE d, const BYTE *in, uint32_t sector, UINT n)
{
    (void)d;
    memcpy(s_disk + sector * 512ul, in, n * 512ul);
    return RES_OK;
}
static DRESULT writer_info(BYTE d, BYTE what, void *out)
{
    (void)d;
    if (what == GET_SECTOR_COUNT) *(LBA_t *)out = SECTORS;
    if (what == GET_SECTOR_SIZE) *(WORD *)out = 512;
    if (what == GET_BLOCK_SIZE) *(DWORD *)out = 1;
    return RES_OK;
}
static FATFS s_writer;
static void write_card(bool format)
{
    static const ff_diskio_impl_t RW = { writer_ok, writer_ok, writer_read, writer_write, writer_info };
    ff_diskio_register(0, &RW);
    if (format) {
        BYTE work[4096];
        const MKFS_PARM fat32 = { .fmt = FM_FAT32 | FM_SFD, .au_size = 512 };
        CHECK(f_mkfs("", &fat32, work, sizeof(work)) == FR_OK);
    }
    CHECK(f_mount(&s_writer, "", 1) == FR_OK);
    CHECK(s_writer.fs_type == FS_FAT32);
}
static void card_written(void)
{
    f_mount(NULL, "", 0);
    ff_diskio_unregister(0);
}
static void add(const char *name, const void *head, size_t head_len, const void *data, size_t len)
{
    FIL f;
    UINT put;
    CHECK(f_open(&f, name, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK);
    CHECK(f_write(&f, head, head_len, &put) == FR_OK && put == head_len);
    CHECK(f_write(&f, data, len, &put) == FR_OK && put == len);
    CHECK(f_close(&f) == FR_OK);
}

/* What FatFs asks of the system. Two tasks read the card: its own Linux port doesn't lock. */
static pthread_mutex_t s_volume[FF_VOLUMES + 1];
int ff_mutex_create(int vol) { return !pthread_mutex_init(&s_volume[vol], NULL); }
void ff_mutex_delete(int vol) { pthread_mutex_destroy(&s_volume[vol]); }
int ff_mutex_take(int vol) { return !pthread_mutex_lock(&s_volume[vol]); }
void ff_mutex_give(int vol) { pthread_mutex_unlock(&s_volume[vol]); }
void *ff_memalloc(UINT size) { return malloc(size); }
void ff_memfree(void *p) { free(p); }

/* ---- FreeRTOS, memory and the rest ---- */

static atomic_int s_blocks, s_tasks, s_events;
void *heap_caps_calloc(size_t n, size_t size, int caps) { (void)caps; s_blocks++; return calloc(n, size); }
void *heap_caps_malloc(size_t size, int caps) { return heap_caps_calloc(1, size, caps); }
void heap_caps_free(void *p) { if (p) s_blocks--; free(p); }

SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *m) { pthread_mutex_init(m, NULL); return m; }
int xSemaphoreTake(SemaphoreHandle_t m, TickType_t wait) { (void)wait; CHECK(!pthread_mutex_lock(m)); return pdTRUE; }
void vTaskDelay(TickType_t ticks) { usleep(ticks * 100); }
int xSemaphoreGive(SemaphoreHandle_t m) { CHECK(!pthread_mutex_unlock(m)); return pdTRUE; }

static pthread_mutex_t s_note_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_note = PTHREAD_COND_INITIALIZER;
static uint32_t s_notes;
static void *run_task(void *run) { (*(void (**)(void *))run)(NULL); return NULL; }
int xTaskCreatePinnedToCoreWithCaps(void (*run)(void *), const char *name, uint32_t stack, void *arg, int priority,
                                    TaskHandle_t *task, int core, int caps)
{
    (void)name, (void)stack, (void)arg, (void)priority, (void)core, (void)caps;
    static void (*s_run)(void *);
    pthread_t thread;
    s_run = run;
    s_tasks++;
    *task = &s_notes;
    CHECK(!pthread_create(&thread, NULL, run_task, &s_run));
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
    (void)clear;
    pthread_mutex_lock(&s_note_lock);
    if (!s_notes && wait == portMAX_DELAY) {
        while (!s_notes) pthread_cond_wait(&s_note, &s_note_lock);
    } else if (!s_notes) {   /* a tenth of the time: the test needn't wait as long */
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_nsec += wait * 100000l;
        until.tv_sec += until.tv_nsec / 1000000000;
        until.tv_nsec %= 1000000000;
        pthread_cond_timedwait(&s_note, &s_note_lock, &until);
    }
    s_notes = 0;
    pthread_mutex_unlock(&s_note_lock);
    return 0;
}

uint32_t esp_random(void) { return (uint32_t)random(); }

/* The one value kept in flash. */
static char s_kept[1024];
static size_t s_kept_n;
static atomic_int s_writes;
esp_err_t nvs_open(const char *name, int mode, nvs_handle_t *h)
{
    CHECK(!strcmp(name, "muse_music"));
    *h = 1;
    return mode == NVS_READWRITE || s_kept_n ? ESP_OK : ESP_FAIL;
}
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out, size_t *n)
{
    CHECK(h == 1 && !strcmp(key, "place"));
    if (!s_kept_n || s_kept_n > *n) return ESP_FAIL;
    memcpy(out, s_kept, *n = s_kept_n);
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *in, size_t n)
{
    CHECK(h == 1 && !strcmp(key, "place") && n <= sizeof(s_kept));
    memcpy(s_kept, in, s_kept_n = n);
    s_writes++;
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h) { return ESP_OK; }
void nvs_close(nvs_handle_t h) {}

static const capability_t *s_dev;
bool capabilities_registry_register(const capability_t *dev) { s_dev = dev; return true; }
void capabilities_registry_event(const capability_t *dev, int event) { CHECK(dev == s_dev && !event); s_events++; }
static int s_volume_shown;
void muse_ui_show_volume(void) { s_volume_shown++; }
static atomic_bool s_ringing;
bool muse_ui_ringing(void) { return s_ringing; }

/* ---- The app and the voice task ---- */

typedef struct { float playing, song, songs, progress, length, here, shuffle, repeat; } reading_t;
#define now() now_at(__LINE__)
static reading_t now_at(int line)
{
    float v[CAPABILITY_FIELDS];
    for (int tries = 0; s_dev->read(s_dev, v) != 8; tries++) {
        if (tries == 5000) {
            fprintf(stderr, "line %d: no reading\n", line);
            exit(1);
        }
        usleep(1000);
    }
    return (reading_t){ v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7] };
}
static int call(int action, float value) { return s_dev->call(s_dev, action, &value, 1, ""); }
static void open_app(void) { CHECK(s_dev->start(s_dev, 0) == 0); }
static void close_app(void) { s_dev->stop(s_dev); }
#define wait_gone() wait_gone_at(__LINE__)
static void wait_gone_at(int line)
{
    for (int tries = 0; s_tasks; tries++) {
        if (tries == 5000) {
            fprintf(stderr, "line %d: the task stays\n", line);
            exit(1);
        }
        usleep(1000);
    }
    CHECK(!s_blocks && !s_bus && !s_slots);
}

/* The next piece is all sound, or the song's end: not silence while the player catches up. */
static bool loaded(void)
{
    lock();
    bool yes = s_player && (s_player->ring_len >= MUSE_AUDIO_CHUNK || (s.ended && s_player->ring_len));
    unlock();
    return yes;
}

static int s_hz;   /* what the card's songs play at */
static int16_t s_heard[8000000];
static size_t s_heard_n;
/* Listens until `samples` more have played, the song number changes from `song` (unless 0), or the music stops. */
static void listen(size_t samples, int song)
{
    size_t end = s_heard_n + samples;
    for (int idle = 0; s_heard_n < end && muse_music_playing() && (!song || (int)now().song == song);) {
        CHECK(s_heard_n + MUSE_AUDIO_CHUNK <= sizeof(s_heard) / sizeof(*s_heard));
        if (loaded() && muse_music_read(s_heard + s_heard_n, MUSE_AUDIO_CHUNK) == s_hz) {
            s_heard_n += MUSE_AUDIO_CHUNK;
            idle = 0;
        } else {
            CHECK(idle++ < 20000);
            usleep(100);
        }
    }
}
static size_t whole_song(int song)
{
    s_heard_n = 0;
    CHECK(call(PLAY, song) == 0);
    listen(SIZE_MAX / 4, 0);
    return s_heard_n;
}
static bool near(double a, double b, double by) { return fabs(a - b) <= by; }

#define check_text(what, want) check_text_at(__LINE__, what, want)
static void check_text_at(int line, const char *what, const char *want)
{
    size_t len = 0;
    now();
    char *text = muse_music_text(what, &len);
    if (len != strlen(want) || (len && memcmp(text, want, len))) {
        fprintf(stderr, "line %d: \"%s\" is %.*s", line, what, (int)len, text ? text : "");
        exit(1);
    }
    heap_caps_free(text);
}
#define check_names(want) check_text("", want)

/* How many samples the file plays, and their rate, decoded straight through. */
static double decoded_length(const uint8_t *mp3, size_t len)
{
    static mp3dec_t dec;
    static int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    mp3dec_frame_info_t info;
    double n = 0;
    mp3dec_init(&dec);
    for (int got; len; mp3 += info.frame_bytes, len -= info.frame_bytes) {
        got = mp3dec_decode_frame(&dec, mp3, (int)len, pcm, &info);
        if (!info.frame_bytes) break;
        int times = info.hz < 16000 ? 4 : info.hz < 32000 ? 2 : 1;
        if (got) s_hz = info.hz * times;
        n += got * times;
    }
    return n;
}

static void test_rates(void)
{
    /* Every rate becomes one the codecs take. A tone keeps its level, and full scale stays exact. */
    static const int RATES[][2] = { { 8000, 32000 }, { 11025, 44100 }, { 12000, 48000 }, { 16000, 32000 }, { 22050, 44100 },
                                    { 24000, 48000 }, { 32000, 32000 }, { 44100, 44100 }, { 48000, 48000 } };
    player_t *p = calloc(1, sizeof(*p));
    s.seek = -1;
    for (size_t r = 0; r < sizeof(RATES) / sizeof(*RATES); r++) {
        int hz = RATES[r][0], samples = hz < 32000 ? 576 : 1152, times = RATES[r][1] / hz;
        double level = 0;
        size_t out = 0;
        p->last = 0;
        for (int f = 0; f < 50; f++) {
            for (int i = 0; i < samples; i++) {
                double x = 10000 * sin(2 * M_PI * 440 * (f * samples + i) / hz);
                p->pcm[2 * i] = (int16_t)(x + 5000);
                p->pcm[2 * i + 1] = (int16_t)(x - 5000);
            }
            p->ring_at = p->ring_len = 0;
            keep(p, samples, 2, hz);
            CHECK(p->hz == RATES[r][1] && p->ring_len == (size_t)(samples * times) && p->ring_len <= FRAME_ROOM);
            for (size_t i = 0; i < p->ring_len; i++) level += (double)p->ring[i] * p->ring[i];
            out += p->ring_len;
        }
        CHECK(near(sqrt(level / out), 10000 / sqrt(2), 100));
        for (int i = 0; i < 1152; i++) p->pcm[i] = i & 64 ? -32768 : 32767;
        p->ring_len = 0;
        keep(p, samples, 1, hz);
        for (int i = 0; i < samples; i++) CHECK(p->ring[(i + 1) * times - 1] == p->pcm[i]);
    }
    free(p);
}

/* ---- The analyser ---- */

static int loudest(const uint8_t *bars)
{
    int most = 0;
    for (int i = 1; i < MUSE_MUSIC_BARS; i++) most = bars[i] > bars[most] ? i : most;
    return most;
}

static uint8_t tone(uint8_t *bars, int rate, int hz, double height)
{
    static float sound[MUSE_MUSIC_BARS_SAMPLES];
    for (int i = 0; i < MUSE_MUSIC_BARS_SAMPLES; i++) sound[i] = (float)(height * sin(2 * M_PI * hz * i / rate));
    muse_music_bars(sound, rate, bars);
    return bars[loudest(bars)];
}

static void test_bars(void)
{
    static const int RATES[] = { 32000, 44100, 48000 };
    uint8_t bars[MUSE_MUSIC_BARS], louder[MUSE_MUSIC_BARS];
    for (int r = 0; r < 3; r++) {
        int before = -1;
        for (int hz = 80; hz < 16000; hz *= 2) {   /* a tone is in one place, further right the higher it is */
            uint8_t level = tone(bars, RATES[r], hz, 3000);
            int most = loudest(bars);
            CHECK(most > before && level > 30);
            for (int i = 0; i < MUSE_MUSIC_BARS; i++) CHECK(abs(i - most) < 3 || bars[i] < level / 6);
            before = most;
            if (hz > 200) CHECK(near(tone(louder, RATES[r], hz, 3000 * sqrt(10)) / (double)level, 2, 0.1) || louder[most] == 255);
        }
        CHECK(tone(bars, RATES[r], 1000, 1000000) == 255 && tone(bars, RATES[r], 1000, 0) == 0);
        CHECK(tone(bars, RATES[r], 50, 10000) < tone(louder, RATES[r], 1000, 10000));   /* as heard */
    }
}

/* ---- Tags and covers ---- */

typedef struct { uint8_t b[60000]; size_t n; } bytes_t;
static void put(bytes_t *t, const void *b, size_t n) { memcpy(t->b + t->n, b, n); t->n += n; }
static void put_size(uint8_t *at, uint32_t v, int bits) { for (int i = 3; i >= 0; i--, v >>= bits) at[i] = v & ((1 << bits) - 1); }

static void tag_start(bytes_t *t, int version, int flags)
{
    const uint8_t h[10] = { 'I', 'D', '3', (uint8_t)version, 0, (uint8_t)flags };
    t->n = 0;
    put(t, h, 10);
}
static void tag_frame(bytes_t *t, const char *id, int flags, const void *data, size_t n)
{
    uint8_t h[10] = { 0 };
    int version = t->b[3];
    memcpy(h, id, strlen(id));
    if (version == 2) h[3] = (uint8_t)(n >> 16), h[4] = (uint8_t)(n >> 8), h[5] = (uint8_t)n;
    else put_size(h + 4, (uint32_t)n, version == 3 ? 8 : 7), h[9] = (uint8_t)flags;
    put(t, h, version == 2 ? 6 : 10);
    put(t, data, n);
}
static void tag_end(bytes_t *t, const char *name, const uint8_t *mp3, size_t len)
{
    static const uint8_t padding[50];
    put(t, padding, sizeof(padding));
    put_size(t->b + 6, (uint32_t)t->n - 10, 7);
    add(name, t->b, t->n, mp3, len);
}
/* A 00 after every FF that something could take for sound. */
static size_t stuff(uint8_t *out, const uint8_t *in, size_t n)
{
    size_t len = 0;
    for (size_t i = 0; i < n; i++) {
        out[len++] = in[i];
        if (in[i] == 0xff && (i + 1 == n || in[i + 1] >= 0xe0 || !in[i + 1])) out[len++] = 0;
    }
    return len;
}
static size_t read_file(const char *folder, const char *name, uint8_t *out, size_t cap)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", folder, name);
    FILE *f = fopen(path, "rb");
    CHECK(f);
    size_t n = fread(out, 1, cap, f);
    fclose(f);
    CHECK(n && n < cap);
    return n;
}

static uint16_t s_cover[MUSE_MUSIC_COVER_PX * MUSE_MUSIC_COVER_PX];
/* The average colour around a place in the cover, 0 to 255 each, brightened back. */
static void check_colour(int line, int side, int x, int y, int r, int g, int b)
{
    double sum[3] = { 0 };
    for (int j = 0; j < 8; j++) {
        for (int i = 0; i < 8; i++) {
            uint16_t px = s_cover[(y + j) * side + x + i];
            sum[0] += (px >> 11) * 8, sum[1] += (px >> 5 & 63) * 4, sum[2] += (px & 31) * 8;
        }
    }
    const int want[] = { r, g, b };
    for (int i = 0; i < 3; i++) {
        double got = sum[i] / 64 * 256 / BRIGHTNESS;
        if (!near(got, want[i], 14)) {
            fprintf(stderr, "line %d: colour %d is %.0f, not %d\n", line, i, got, want[i]);
            exit(1);
        }
    }
}
static void check_quarters(int line, int side)
{
    check_colour(line, side, 0, 0, 255, 255, 255);
    check_colour(line, side, side - 8, 0, 255, 0, 0);
    check_colour(line, side, 0, side - 8, 0, 255, 0);
    check_colour(line, side, side - 8, side - 8, 0, 0, 255);
    check_colour(line, side, side / 2 - 12, side / 2 - 12, 255, 255, 255);
    check_colour(line, side, side / 2 + 4, side / 2 + 4, 0, 0, 255);
}
/* Plays a song, and says what it is and how large its cover comes out. */
static int play_about(int line, int song, const char *want)
{
    CHECK(call(PLAY, song) == 0);
    listen(MUSE_AUDIO_CHUNK, song);
    check_text_at(line, "/song", want);
    memset(s_cover, 0x55, sizeof(s_cover));
    return muse_music_cover(s_cover);
}
#define about(song, want) play_about(__LINE__, song, want)

static void *read_cover(void *arg) { (void)arg; muse_music_cover(s_cover); return NULL; }

static void test_tags(const uint8_t *mp3, size_t len, const char *folder)
{
    static bytes_t t;
    static uint8_t cover[40000], small[4000], wide[20000], progressive[4000], stuffed[60000], body[60000];
    size_t cover_n = read_file(folder, "cover.jpg", cover, sizeof(cover)), small_n = read_file(folder, "small.jpg", small, sizeof(small)),
           wide_n = read_file(folder, "wide.jpg", wide, sizeof(wide)),
           progressive_n = read_file(folder, "progressive.jpg", progressive, sizeof(progressive));
    write_card(true);
    CHECK(f_mkdir("a") == FR_OK && f_mkdir("b") == FR_OK);

    /* 2.3: UTF-16 text, another picture before the front cover, of a thousand pixels a side. */
    tag_start(&t, 3, 0);
    tag_frame(&t, "TIT2", 0, "\1\xff\xfe" "C\0a\0f\0\xe9\0\0\0", 13);
    tag_frame(&t, "TPE1", 0, "\1\xfe\xff" "\0B\0j\0\xf6\0r\0k", 13);
    memcpy(body, "\0image/jpeg\0\4\0", 14);
    memcpy(body + 14, small, small_n);
    tag_frame(&t, "APIC", 0, body, 14 + small_n);
    memcpy(body, "\1image/jpeg\0\3\xff\xfe" "x\0\0\0", 19);
    memcpy(body + 19, cover, cover_n);
    tag_frame(&t, "APIC", 0, body, 19 + cover_n);
    tag_end(&t, "a/1.mp3", mp3, len);

    /* 2.2, and a cover smaller than the screen's. */
    tag_start(&t, 2, 0);
    tag_frame(&t, "TT2", 0, "\0Old", 4);
    tag_frame(&t, "TP1", 0, "\0Tagger", 7);
    memcpy(body, "\0JPG\3\0", 6);
    memcpy(body + 6, small, small_n);
    tag_frame(&t, "PIC", 0, body, 6 + small_n);
    tag_end(&t, "a/2.mp3", mp3, len);

    /* 2.4, unsynchronised, with a title that needs it. */
    tag_start(&t, 4, 0x80);
    tag_frame(&t, "TIT2", 2, stuffed, stuff(stuffed, (const uint8_t *)"\1\xff\xfeH\0i\0", 7));
    memcpy(body, "\0image/jpeg\0\3\0", 14);
    memcpy(body + 14, cover, cover_n);
    tag_frame(&t, "APIC", 2, stuffed, stuff(stuffed, body, 14 + cover_n));
    tag_frame(&t, "TPE1", 0, "\3Ren\xc3\xa9" "e\n\xe5\x98\x80", 12);   /* what the fonts can't show goes */
    tag_end(&t, "a/3.mp3", mp3, len);

    /* 2.3, all of it unsynchronised. */
    tag_start(&t, 3, 0);
    tag_frame(&t, "TIT2", 0, "\1\xff\xfeH\0o\0", 7);
    tag_frame(&t, "APIC", 0, body, 14 + cover_n);
    tag_frame(&t, "TPE1", 0, "\1\xff\xfe" "A\0f\0t\0e\0r\0\0V", 15);   /* and stray bytes after the text */
    size_t stuffed_n = stuff(stuffed, t.b + 10, t.n - 10);
    t.n = 10;
    t.b[5] = 0x80;
    put(&t, stuffed, stuffed_n);
    tag_end(&t, "a/4.mp3", mp3, len);

    /* Only a tag at the end. */
    uint8_t v1[128] = "TAG";
    memset(v1 + 3, ' ', 60);
    memcpy(v1 + 3, "At the end", 10);
    memcpy(v1 + 33, "Someone", 7);
    memcpy(stuffed, mp3, len);
    memcpy(stuffed + len, v1, 128);
    add("a/5.mp3", NULL, 0, stuffed, len + 128);

    /* Nonsense sizes and a cut picture end nothing but themselves. */
    tag_start(&t, 3, 0);
    tag_frame(&t, "TIT2", 0, "\0Broken", 7);
    tag_frame(&t, "APIC", 0, body, 14 + cover_n / 2);
    tag_frame(&t, "TPE1", 0, "", 0);
    put_size(t.b + t.n - 6, 0x7fffffff, 8);
    tag_end(&t, "a/6.mp3", mp3, len);

    /* A progressive cover inside, and one the decoder takes beside the songs. */
    tag_start(&t, 3, 0);
    memcpy(body + 14, progressive, progressive_n);
    tag_frame(&t, "APIC", 0, body, 14 + progressive_n);
    tag_end(&t, "b/1.mp3", mp3, len);
    add("b/Folder.JPG", NULL, 0, wide, wide_n);
    card_written();

    open_app();
    now();
    CHECK(muse_music_cover(s_cover) == 0);   /* no song */
    CHECK(call(OPEN, 1) == 0 && now().songs == 6);
    CHECK(about(1, "Cafe\nBjork\n") == 240);
    check_quarters(__LINE__, 240);
    CHECK(about(2, "Old\nTagger\n") == 120);
    check_quarters(__LINE__, 120);
    CHECK(s_cover[120 * 120] == 0x5555);   /* nothing past it */
    CHECK(about(3, "Hi\nRenee\n") == 240);
    check_quarters(__LINE__, 240);
    CHECK(about(4, "Ho\nAfter\n") == 240);
    check_quarters(__LINE__, 240);
    CHECK(about(5, "At the end\nSomeone\n") == 0);
    for (int i = 0; i < 10; i++) {   /* asked for as soon as a song follows on by itself: its own, not the last one's */
        CHECK(call(PLAY, 1) == 0);
        listen(MUSE_AUDIO_CHUNK, 1);
        CHECK(call(SEEK, 100) == 0);
        while (s.song == 1) muse_music_read(s_heard, MUSE_AUDIO_CHUNK);
        CHECK(muse_music_cover(s_cover) == 120);
    }
    (void)about(6, "Broken\n\n");
    char title[96];
    CHECK(muse_music_song(title, sizeof(title)) && !strcmp(title, "Broken"));
    CHECK(call(OPEN, 0) == 0);
    now();
    CHECK(call(OPEN, 2) == 0);
    now();
    CHECK(about(1, "1\n\n") == 240);
    check_colour(__LINE__, 240, 0, 0, 255, 0, 0);   /* the middle of a wide one */
    check_colour(__LINE__, 240, 232, 232, 255, 0, 0);
    close_app();
    CHECK(call(PAUSE, 0) == 0 || true);
    wait_gone();
    CHECK(muse_music_cover(s_cover) == 0);   /* no player */

    /* Songs change and the app closes while a cover is read: it gives up, and nothing is left. */
    for (int i = 0; i < 40; i++) {
        pthread_t reader;
        s_kept_n = 0;
        open_app();
        now();
        CHECK(call(OPEN, 1) == 0);
        now();
        CHECK(call(PLAY, 1) == 0);
        listen(MUSE_AUDIO_CHUNK, 0);
        CHECK(!pthread_create(&reader, NULL, read_cover, NULL));
        usleep((unsigned)(i * 300));
        if (i % 2) call(SKIP, 1);
        call(PAUSE, 0);
        close_app();
        pthread_join(reader, NULL);
        wait_gone();
    }
}

/* ---- Shuffle, repeat and resume ---- */

/* The titles of the songs from the one that plays on, each cut short, until the music stops or `most` have begun. */
static int play_through(char heard[][8], int most)
{
    int n = 0;
    while (muse_music_playing() && n < most) {
        char title[96];
        int song = (int)now().song;
        listen(MUSE_AUDIO_CHUNK, song);
        CHECK(muse_music_song(title, sizeof(title)));
        snprintf(heard[n++], 8, "%.7s", title);
        CHECK(call(SEEK, 100) == 0);
        for (int tries = 0; muse_music_playing() && now().progress > 50; tries++) {
            int16_t rest[MUSE_AUDIO_CHUNK];
            CHECK(tries < 5000);
            muse_music_read(rest, MUSE_AUDIO_CHUNK);
            usleep(500);
        }
    }
    return n;
}

static void restart(void)   /* the charm, with the app closed */
{
    close_app();
    if (muse_music_playing()) CHECK(call(PAUSE, 0) == 0);
    wait_gone();
}

static void test_order(const uint8_t *mp3, size_t len, double length)
{
    enum { SONGS = 8 };
    char heard[3 * SONGS][8], title[96];
    static uint8_t junk[1000];
    write_card(true);
    CHECK(f_mkdir("a") == FR_OK && f_mkdir("quiet") == FR_OK);
    add("0.mp3", mp3, len, "", 0);
    for (int i = 1; i <= SONGS; i++) {
        char name[] = "a/0.mp3";
        name[2] += i;
        add(name, mp3, len, "", 0);
    }
    add("quiet/1.mp3", junk, sizeof(junk), "", 0);
    add("quiet/2.mp3", junk, sizeof(junk), "", 0);
    card_written();
    s_kept_n = 0;

    /* Shuffled: the song goes on, and each of the others follows once. In order again: it goes on from there. */
    open_app();
    now();
    CHECK(call(OPEN, 1) == 0 && now().songs == SONGS && call(PLAY, 3) == 0);
    listen(4 * MUSE_AUDIO_CHUNK, 0);
    float before = now().progress;
    CHECK(call(SHUFFLE, 1) == 0 && now().shuffle && now().song == 1 && now().here == 3 && now().progress >= before);
    bool mixed = false;
    unsigned seen = 0;
    CHECK(play_through(heard, 3 * SONGS) == SONGS && !strcmp(heard[0], "3") && now().song == SONGS);
    for (int i = 0; i < SONGS; i++) {
        seen |= 1u << (heard[i][0] - '0');
        mixed |= i && heard[i][0] < heard[i - 1][0] && heard[i][0] != '1';
    }
    CHECK(seen == 0x1fe && mixed);
    CHECK(call(PLAY, 5) == 0 && now().song == 1 && now().here == 5);
    CHECK(call(SHUFFLE, 0) == 0 && now().song == 5 && now().here == 5);
    CHECK(play_through(heard, 3 * SONGS) == 4 && !strcmp(heard[1], "6") && !strcmp(heard[3], "8"));

    /* The folder repeats, by itself and with the buttons. */
    CHECK(call(PLAY, 7) == 0 && call(SKIP, 1) == 0 && call(SKIP, 1) < 0);
    CHECK(call(REPEAT, REPEAT_FOLDER) == 0 && now().repeat == REPEAT_FOLDER);
    CHECK(play_through(heard, 3) == 3 && !strcmp(heard[0], "8") && !strcmp(heard[1], "1") && !strcmp(heard[2], "2"));
    CHECK(call(PLAY, 1) == 0 && call(SKIP, -1) == 0 && now().song == SONGS && call(SKIP, 1) == 0 && now().song == 1);

    /* The song repeats, whole, until the person goes on. */
    CHECK(call(REPEAT, REPEAT_SONG) == 0);
    s_heard_n = 0;
    CHECK(call(PLAY, 2) == 0);
    listen((size_t)(2.5 * length), 0);
    CHECK(now().song == 2 && now().progress > 30 && now().progress < 70 && call(SKIP, 1) == 0 && now().song == 3);

    /* Nothing that plays: both end by themselves. */
    CHECK(call(OPEN, 0) == 0);
    now();
    CHECK(call(OPEN, 2) == 0 && now().songs == SONGS && now().here == 0 && call(PLAY, 1) == 0);
    listen(SIZE_MAX / 4, 0);
    CHECK(!muse_music_playing() && now().song == 1 && call(REPEAT, REPEAT_FOLDER) == 0 && call(PLAY, 2) == 0);
    listen(SIZE_MAX / 4, 0);
    CHECK(!muse_music_playing());

    /* A restart: the same song, paused where it was, with its folder, time, order and repeat. */
    CHECK(call(OPEN, 0) == 0);
    now();
    CHECK(call(OPEN, 1) == 0);
    now();
    CHECK(call(PLAY, 6) == 0 && call(SHUFFLE, 1) == 0 && call(SEEK, 40) == 0);
    listen(4 * MUSE_AUDIO_CHUNK, 0);
    CHECK(call(PAUSE, 0) == 0);
    reading_t was = now();
    restart();
    int writes = s_writes;
    s.shuffle = false;
    s.repeat = REPEAT_OFF;
    open_app();
    reading_t is = now();
    CHECK(!is.playing && is.song == 1 && is.here == 6 && is.songs == SONGS && is.shuffle && is.repeat == REPEAT_FOLDER);
    CHECK(near(is.progress, was.progress, 1) && near(is.length, was.length, 0.01) && is.length > 0);
    check_text("/song", "6\n\n");
    restart();
    CHECK(s_writes == writes);   /* nothing changed */
    open_app();
    s_heard_n = 0;
    CHECK(now().song == 1 && call(REPEAT, REPEAT_OFF) == 0 && call(SKIP, 0) == 0);
    listen(MUSE_AUDIO_CHUNK, 0);
    CHECK(muse_music_song(title, sizeof(title)) && !strcmp(title, "6") && near(now().progress, was.progress, 25));
    int playing_writes = s_writes;
    listen((size_t)length, 0);
    CHECK(s_writes == playing_writes);   /* none while it plays */

    /* Left at once after a choice, or never opened: the last place stays. */
    restart();
    size_t kept = s_kept_n;
    open_app();
    close_app();
    wait_gone();
    CHECK(s_kept_n == kept);

    /* Another card: its main folder. */
    write_card(true);
    add("z.mp3", mp3, len, "", 0);
    card_written();
    open_app();
    CHECK(now().song == 0 && now().songs == 1);
    check_text("/folder", "\n1\nz\n");
    restart();
    CHECK(s_kept_n == kept);
}

/* A folder with a very long name: four fit in a path, a fifth doesn't. */
static void add_deep(char *path, size_t cap)
{
    *path = 0;
    for (int i = 0; i < 5; i++) {
        size_t len = strlen(path);
        snprintf(path + len, cap - len, "%s%d%059d", len ? "/" : "", i, 0);
        CHECK(f_mkdir(path) == FR_OK);
    }
}

static void test_folders(const uint8_t *mp3, size_t len, double length)
{
    char deep[400];
    write_card(true);
    CHECK(f_mkdir("Zebra") == FR_OK && f_mkdir("Albums") == FR_OK && f_mkdir("Albums/Caf\xc3\xa9") == FR_OK &&
          f_mkdir("Albums/Empty") == FR_OK && f_mkdir(".hidden") == FR_OK);
    add("a song.mp3", NULL, 0, mp3, len);
    add("Albums/Caf\xc3\xa9/02 Two.mp3", NULL, 0, mp3, len);
    add("Albums/Caf\xc3\xa9/01 One.mp3", NULL, 0, mp3, len);
    add("Albums/Caf\xc3\xa9/cover.jpg", mp3, 100, "", 0);
    add_deep(deep, sizeof(deep));
    card_written();
    open_app();
    check_text("/folder", "\n4\n000000000000000000000000000000000000000000000000000000000000/\nAlbums/\nZebra/\na song\n");
    check_names("a song\n");   /* what the app from before folders shows, and plays by number */
    CHECK(call(OPEN, 4) < 0 && call(OPEN, -1) < 0 && call(SKIP, 0) < 0 && call(SKIP, 1) < 0);

    /* Down two levels, a song there, and back up while it plays: it goes on, to the end of its own folder. */
    CHECK(call(OPEN, 2) == 0);
    check_text("/folder", "Albums\n2\nCafe/\nEmpty/\n");
    CHECK(now().songs == 0 && call(PLAY, 1) < 0);
    CHECK(call(OPEN, 2) == 0);
    check_text("/folder", "Empty\n0\n");
    CHECK(call(OPEN, 0) == 0);
    now();
    CHECK(call(OPEN, 1) == 0);
    check_text("/folder", "Cafe\n2\n01 One\n02 Two\n");
    s_heard_n = 0;
    CHECK(call(PLAY, 1) == 0 && now().here == 1);
    listen(MUSE_AUDIO_RATE / 2, 1);
    check_text("/song", "01 One\n\n");
    CHECK(call(OPEN, 0) == 0);
    listen(MUSE_AUDIO_RATE / 2, 0);
    CHECK(now().playing && now().song == 1 && now().songs == 2 && now().here == 0);
    CHECK(call(OPEN, 0) == 0);
    check_text("/folder", "\n4\n000000000000000000000000000000000000000000000000000000000000/\nAlbums/\nZebra/\na song\n");
    CHECK(call(SKIP, -1) < 0);
    listen(SIZE_MAX / 4, 0);
    CHECK(near((double)s_heard_n, 2 * length, 6 * MUSE_AUDIO_CHUNK));
    CHECK(!now().playing && now().song == 2 && !now().here && call(SKIP, 1) < 0);

    /* The same number in another folder is another song. */
    CHECK(call(SKIP, -1) == 0);
    listen(MUSE_AUDIO_RATE / 2, 1);
    check_text("/song", "01 One\n\n");
    CHECK(call(PLAY, 1) == 0 && now().here == 1);
    listen(MUSE_AUDIO_RATE / 2, 0);
    check_text("/song", "a song\n\n");
    CHECK(now().songs == 1);

    /* Opened again: at the song's folder, also once everything had closed. */
    CHECK(call(OPEN, 2) == 0 && now().songs == 1 && call(OPEN, 1) == 0 && now().here == 0 && call(PLAY, 2) == 0);
    listen(MUSE_AUDIO_RATE / 2, 0);
    CHECK(call(OPEN, 0) == 0);
    now();
    close_app();
    listen(MUSE_AUDIO_RATE / 2, 0);
    open_app();
    check_text("/folder", "Cafe\n2\n01 One\n02 Two\n");
    CHECK(now().here == 2 && call(PAUSE, 0) == 0);
    close_app();
    wait_gone();
    open_app();
    CHECK(!now().playing && now().here == 2 && call(OPEN, 0) == 0 && now().here == 0);
    CHECK(call(OPEN, 0) == 0);
    now();

    /* As deep as a path goes, and up again. */
    CHECK(call(OPEN, 1) == 0);
    for (int i = 1; i < 6; i++) {
        now();
        CHECK(i > 4 || call(OPEN, 1) == 0);
    }
    lock();
    CHECK(strlen(s_player->shown) == 4 * 60 + 3);
    unlock();
    for (int i = 0; i < 6; i++) {
        now();
        CHECK(call(OPEN, 0) == 0);
    }
    check_text("/folder", "\n4\n000000000000000000000000000000000000000000000000000000000000/\nAlbums/\nZebra/\na song\n");
    close_app();
    wait_gone();
}

int main(int argc, char **argv)
{
    CHECK(argc == 3);
    static uint8_t mp3[100000], tag[300010], junk[4000000];
    FILE *f = fopen(argv[1], "rb");
    size_t len = f ? fread(mp3, 1, sizeof(mp3), f) : 0;
    CHECK(len > 1000 && len < sizeof(mp3));
    double length = decoded_length(mp3, len);
    CHECK(length > MUSE_AUDIO_RATE);
    /* A tag with a picture full of what looks like sound. */
    memcpy(tag, "ID3\4\0\0", 6);
    tag[6] = (300000 >> 21) & 0x7f, tag[7] = (300000 >> 14) & 0x7f, tag[8] = (300000 >> 7) & 0x7f, tag[9] = 300000 & 0x7f;
    for (size_t at = 10; at + len <= sizeof(tag); at += len) memcpy(tag + at, mp3, len);
    memset(junk, 0x55, sizeof(junk));

    s_disk = calloc(SECTORS, 512);
    write_card(true);
    add("banana.MP3", NULL, 0, mp3, len);
    add("Apple.mp3", NULL, 0, mp3, len);
    add("Caf\xc3\xa9 del Mar, a rather long name.mp3", tag, sizeof(tag), mp3, len);
    add("damaged.mp3", junk, sizeof(junk), "", 0);
    add("._Apple.mp3", junk, 100, "", 0);
    add("notes.txt", junk, 100, "", 0);
    add(".mp3", junk, 100, "", 0);
    add("hidden.mp3", mp3, len, "", 0);
    CHECK(f_chmod("hidden.mp3", AM_HID, AM_HID) == FR_OK);
    CHECK(f_mkdir("folder.mp3") == FR_OK);
    card_written();
    uint8_t *before = malloc(SECTORS * 512ul);
    memcpy(before, s_disk, SECTORS * 512ul);

    CHECK(!muse_music_playing() && !muse_music_read(s_heard, MUSE_AUDIO_CHUNK));   /* before muse_music_init() */
    muse_music_init();
    test_rates();
    test_bars();

    /* No card, then one put in and the device opened again. */
    open_app();
    CHECK(now().songs == NO_CARD && now().song == 0);
    char title[96];
    CHECK(call(PLAY, 1) < 0 && !muse_music_playing() && !muse_music_song(title, sizeof(title)));
    close_app();
    s_inserted = true;
    open_app();
    CHECK(now().songs == 4);
    check_names("Apple\nbanana\nCafe del Mar, a rather long name\ndamaged\n");
    check_text("/folder", "\n5\nfolder.mp3/\nApple\nbanana\nCafe del Mar, a rather long name\ndamaged\n");
    CHECK(call(PLAY, 0) < 0 && call(PLAY, 5) < 0 && call(SEEK, 50) < 0);
    CHECK(s_dev->call(s_dev, VOLUME, NULL, 0, NULL) == 0 && s_volume_shown == 1);

    /* Three songs in a row, past the picture and over the damaged one, then a stop. */
    int events = s_events;
    CHECK(near((double)whole_song(1), 3 * length, 6 * MUSE_AUDIO_CHUNK));
    s_sectors_read = 0;
    CHECK(!whole_song(4) && s_sectors_read < 400);   /* 4 MB that isn't sound: given up early */
    CHECK(s_events >= events + 4 && !now().playing && now().song == 4 && now().progress == 0);

    /* The song after its picture sounds as the one without. */
    static int16_t plain[1000000];
    s_heard_n = 0;
    CHECK(call(PLAY, 2) == 0);
    listen((size_t)length - MUSE_AUDIO_CHUNK, 2);
    memcpy(plain, s_heard, s_heard_n * 2);
    size_t compared = s_heard_n;
    double seconds = length / s_hz;
    CHECK(near(now().length, seconds, 0.1) && now().progress > 90);   /* the encoder wrote it into the file */
    s_heard_n = 0;
    CHECK(call(PLAY, 3) == 0);
    listen(compared, 3);
    CHECK(s_heard_n == compared && !memcmp(plain, s_heard, compared * 2));

    /* Its bars move while it plays, and are empty in a pause. */
    size_t n;
    uint8_t *levels = (uint8_t *)muse_music_text("/bars", &n);
    CHECK(call(PLAY, 2) == 0);
    heap_caps_free(levels);
    listen((size_t)length / 2, 2);
    while (!loaded() || s_player->ring_len < 2 * MUSE_MUSIC_BARS_SAMPLES + 512) usleep(100);
    levels = (uint8_t *)muse_music_text("/bars", &n);
    CHECK(n == MUSE_MUSIC_BARS && levels[loudest(levels)] > 20);
    heap_caps_free(levels);
    CHECK(call(PAUSE, 0) == 0);
    levels = (uint8_t *)muse_music_text("/bars", &n);
    CHECK(n == MUSE_MUSIC_BARS && levels[loudest(levels)] == 0);
    heap_caps_free(levels);
    CHECK(call(PLAY, 3) == 0);

    /* Seeking plays the rest, forwards and backwards, and shows at once. */
    s_heard_n = 0;
    CHECK(call(SEEK, 50) == 0 && near(now().progress, 50, 5));
    listen(SIZE_MAX / 4, 0);
    CHECK(near((double)s_heard_n, length / 2, length / 10));
    CHECK(call(PLAY, 3) == 0);
    listen(MUSE_AUDIO_RATE / 2, 0);
    s_heard_n = 0;
    CHECK(call(SEEK, 0) == 0);
    listen(compared, 3);
    CHECK(s_heard_n == compared && !memcmp(plain, s_heard, compared * 2));
    CHECK(call(PLAY, 1) == 0 && call(SEEK, 100) == 0);   /* the end: the next song */
    listen(MUSE_AUDIO_RATE / 2, 1);
    CHECK(now().song == 2);

    /* A pause is silent, loses nothing, and allows seeking. */
    CHECK(call(PLAY, 1) == 0);
    s_heard_n = 0;
    listen(5 * MUSE_AUDIO_CHUNK, 0);
    CHECK(s_dev->call(s_dev, PAUSE, NULL, 0, NULL) == 0 && !muse_music_read(s_heard, MUSE_AUDIO_CHUNK) && !now().playing && now().song == 1);
    usleep(20000);
    CHECK(call(PLAY, 1) == 0);
    s_ringing = true;   /* an alert is as a pause */
    CHECK(muse_music_playing() && !muse_music_read(s_heard, MUSE_AUDIO_CHUNK));
    s_ringing = false;
    listen(compared - s_heard_n, 1);
    CHECK(!memcmp(plain, s_heard, s_heard_n * 2));
    CHECK(call(PAUSE, 0) == 0 && call(SEEK, 0) == 0 && call(PLAY, 1) == 0);
    s_heard_n = 0;
    listen(compared, 1);
    CHECK(s_heard_n == compared && !memcmp(plain, s_heard, compared * 2));

    /* The last song plays again after the stop, also from a place chosen meanwhile. */
    CHECK(call(PLAY, 3) == 0 && call(SEEK, 95) == 0);
    listen(SIZE_MAX / 4, 0);
    CHECK(!now().playing && now().song == 4);
    CHECK(call(PLAY, 3) == 0);
    s_heard_n = 0;
    listen(compared, 3);
    CHECK(s_heard_n == compared && !memcmp(plain, s_heard, compared * 2));

    /* The app closes: the music goes on without the names, and everything goes with its end. */
    CHECK(call(PLAY, 1) == 0);
    listen(MUSE_AUDIO_RATE / 2, 0);
    close_app();
    listen(MUSE_AUDIO_RATE / 2, 0);
    size_t unused;
    CHECK(!muse_music_text("", &unused));
    CHECK(muse_music_song(title, sizeof(title)) && !strcmp(title, "Apple"));
    open_app();   /* back while it plays */
    CHECK(now().playing && now().song == 1 && now().songs == 4);
    check_names("Apple\nbanana\nCafe del Mar, a rather long name\ndamaged\n");
    close_app();
    listen(SIZE_MAX / 4, 0);
    wait_gone();

    /* Closed while paused: gone at once. */
    open_app();
    now();
    CHECK(call(PLAY, 1) == 0);
    listen(MUSE_AUDIO_RATE / 2, 0);
    CHECK(call(PAUSE, 0) == 0);
    close_app();
    wait_gone();

    /* The card pulled out mid-song, with the app open and closed. */
    for (int closed = 0; closed < 2; closed++) {
        s_kept_n = 0;
        open_app();
        CHECK(now().songs == 4 && now().song == 0);
        CHECK(call(PLAY, 1) == 0);
        listen(MUSE_AUDIO_RATE / 4, 0);
        if (closed) close_app();
        s_inserted = false;
        listen(SIZE_MAX / 4, 0);
        CHECK(!muse_music_playing());
        if (!closed) {
            CHECK(now().songs == NO_CARD);
            close_app();
        }
        wait_gone();
        s_inserted = true;
    }

    /* Opening and closing quickly. */
    for (int i = 0; i < 300; i++) {
        open_app();
        if (i % 3 == 0) now();
        if (i % 6 == 0) call(PLAY, 1);
        if (i % 7 == 0) listen(MUSE_AUDIO_CHUNK, 0);
        call(PAUSE, 0);
        close_app();
    }
    wait_gone();
    CHECK(!memcmp(before, s_disk, SECTORS * 512ul));   /* nothing was written to the card */

    /* More songs than the list takes: the first 100, and how many there are. Then none. */
    write_card(true);
    for (int i = 0; i < 130; i++) {
        char name[16];
        snprintf(name, sizeof(name), "%03d.mp3", i);
        add(name, NULL, 0, mp3, len);
    }
    card_written();
    open_app();
    CHECK(now().songs == 130 && call(PLAY, 101) < 0);
    size_t names_len;
    char *names = muse_music_text("", &names_len);
    CHECK(names && names_len == 400 && !memcmp(names + 396, "099\n", 4));
    heap_caps_free(names);
    CHECK(near((double)whole_song(100), length, 2 * MUSE_AUDIO_CHUNK));
    CHECK(now().song == 100);
    close_app();
    wait_gone();

    /* A song whose bitrate varies says how long it is, and where half its time is: here after a quarter of its bytes. */
    mp3dec_t dec;
    mp3dec_frame_info_t info;
    static int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    static uint8_t first[2000];
    mp3dec_init(&dec);
    int per_frame = mp3dec_decode_frame(&dec, mp3, (int)len, pcm, &info);
    memcpy(first, mp3 + info.frame_offset, 4);
    uint8_t *xing = first + 4 + (info.hz >= 32000 ? info.channels == 2 ? 32 : 17 : info.channels == 2 ? 17 : 9);
    memcpy(xing, "Xing\0\0\0\7\0\0\3\xe8\0\0\0\0", 16);   /* 1,000 frames */
    for (int i = 0; i < 100; i++) xing[16 + i] = (uint8_t)(i < 50 ? i * 64 / 50 : 64 + (i - 50) * 192 / 50);
    write_card(true);
    add("varies.mp3", first, (size_t)(info.frame_bytes - info.frame_offset), mp3, len);
    card_written();
    open_app();
    CHECK(now().songs == 1 && call(PLAY, 1) == 0);
    listen(MUSE_AUDIO_CHUNK, 0);
    CHECK(near(now().length, 1000.0 * per_frame / info.hz, 0.01));
    s_heard_n = 0;
    CHECK(call(SEEK, 50) == 0);
    listen(SIZE_MAX / 4, 0);
    CHECK(near((double)s_heard_n, length * 3 / 4, length / 10));
    close_app();
    wait_gone();

    test_folders(mp3, len, length);
    test_tags(mp3, len, argv[2]);
    test_order(mp3, len, length);

    write_card(true);
    card_written();
    open_app();
    CHECK(now().songs == 0 && !muse_music_text("/song", &names_len));
    close_app();
    wait_gone();
    free(before);
    free(s_disk);
    puts("ok");
    return 0;
}
