#include "muse_music.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "capabilities_registry.h"
#include "diskio_impl.h"
#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "ff.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "minimp3.h"
#include "muse_text.h"
#include "muse_ui.h"
#include "sdmmc_cmd.h"

static const char *TAG = "muse_music";

#define SONGS_MAX 100           /* with their list on screen, under an app's 256 objects */
#define RING 8192               /* samples waiting to play: 170 ms at 48 kHz, for a card's slow moments */
#define FRAME_ROOM 2304         /* the most samples one MP3 frame gives: 576 at 8 kHz, at four times the rate */
#define FRAME_BYTES 2308        /* the largest MP3 frame and the next one's header, which minimp3 looks for */
#define JUNK_BYTES (128 * 1024) /* without a sound: not an MP3 */
#define STACK (20 * 1024)       /* minimp3 decodes in 16 KB of it */
#define PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

enum { SD_CMD = 1, SD_CLK = 2, SD_D0 = 3, SD_CS = 41 };
enum { NO_CARD = -1 };

typedef struct {
    sdmmc_card_t card;
    sdspi_dev_handle_t slot;
    FATFS fs;
    FF_DIR dir;
    FIL file;
    FILINFO info;
    FSIZE_t start;              /* where the sound starts: after the file's tag and its artwork */
    uint32_t frames;            /* in the song, and where each % of its time is in 256ths of its bytes, if it says so */
    uint8_t places[100];
    bool has_places;
    float from, seconds;        /* where the last seek went in %, and how much was decoded since */
    mp3dec_t dec;
    uint8_t in[4096];
    size_t in_at, in_len, junk;
    int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    int last;                   /* sample decoded */
    uint8_t order[SONGS_MAX];   /* by name: each song's place among the card's MP3s */
    /* Under s_lock from here. */
    int hz;                     /* the ring's; 0 before the first sound */
    int16_t ring[RING];
    size_t ring_at, ring_len;
    char *names;
    size_t names_len;
    char title[96];             /* the song's in `file` */
} player_t;

static StaticSemaphore_t s_lock_memory;
static SemaphoreHandle_t s_lock;
/* Under s_lock. */
static TaskHandle_t s_task;
static player_t *s_player;      /* while the task has a card */
static struct {
    bool open;                  /* an app has the device */
    bool scan;                  /* it just opened it: read the card (again) */
    bool ready;                 /* `songs` is known */
    atomic_bool playing;        /* read without the lock too */
    bool ended;                 /* the song is all in the ring */
    bool start;                 /* `song` was just chosen */
    int songs;                  /* on the card, or NO_CARD */
    int song;                   /* from 1; 0 for none */
    float progress;             /* % of the song's time */
    float length;               /* its seconds; 0 before its first sound */
    float seek;                 /* where to go in it, or negative */
} s;

static void lock(void) { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

static const capability_t s_device;

static void changed(void) { capabilities_registry_event(&s_device, 0); }

static int playable(void) { return s.songs < SONGS_MAX ? s.songs : SONGS_MAX; }

/* ---- The card ---- */

static DSTATUS disk_ok(BYTE drive) { return 0; }

static DRESULT disk_read_sectors(BYTE drive, BYTE *out, uint32_t sector, UINT count)
{
    return sdmmc_read_sectors(&s_player->card, out, sector, count) == ESP_OK ? RES_OK : RES_ERROR;
}

static DRESULT disk_no_write(BYTE drive, const BYTE *data, uint32_t sector, UINT count) { return RES_WRPRT; }

static DRESULT disk_info(BYTE drive, BYTE what, void *out)
{
    if (what != GET_SECTOR_SIZE) return RES_PARERR;
    *(WORD *)out = (WORD)s_player->card.csd.sector_size;
    return RES_OK;
}

static bool mount(player_t *p)
{
    static const ff_diskio_impl_t DISK = { disk_ok, disk_ok, disk_read_sectors, disk_no_write, disk_info };
    const spi_bus_config_t bus = { .mosi_io_num = SD_CMD, .miso_io_num = SD_D0, .sclk_io_num = SD_CLK,
                                   .quadwp_io_num = -1, .quadhd_io_num = -1 };
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = SPI3_HOST;   /* the screen has SPI2 */
    slot.gpio_cs = SD_CS;
    if (spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return false;
    if (sdspi_host_init_device(&slot, &p->slot) == ESP_OK) {
        sdmmc_host_t host = SDSPI_HOST_DEFAULT();
        host.slot = p->slot;
        host.unaligned_multi_block_rw_max_chunk_size = 1;   /* internal RAM for one sector at a time */
        esp_err_t err = sdmmc_card_init(&host, &p->card);
        if (err == ESP_OK) {
            ff_diskio_register(0, &DISK);
            FRESULT result = f_mount(&p->fs, "", 1);
            if (result == FR_OK) return true;
            ESP_LOGW(TAG, "no FAT32 on the card: %d", result);
            f_mount(NULL, "", 0);
            ff_diskio_unregister(0);
        } else {
            ESP_LOGW(TAG, "no card answers: 0x%x", err);
        }
        sdspi_host_remove_device(p->slot);
    }
    spi_bus_free(SPI3_HOST);
    return false;
}

static void unmount(player_t *p)
{
    f_close(&p->file);
    f_mount(NULL, "", 0);
    ff_diskio_unregister(0);
    sdspi_host_remove_device(p->slot);
    spi_bus_free(SPI3_HOST);
}

/* ---- The songs ---- */

/* A file's name as the screen's fonts have it, without ".mp3". */
static void title_of(const char *name, char *out, size_t cap)
{
    snprintf(out, cap, "%.*s", (int)strlen(name) - 4, name);
    muse_text_to_ascii(out, cap);
}

/* The next MP3 in the folder, into p->info. False at the end, or if the card can't be read. */
static bool next_song(player_t *p)
{
    while (f_readdir(&p->dir, &p->info) == FR_OK && p->info.fname[0]) {
        size_t n = strlen(p->info.fname);
        if (!(p->info.fattrib & (AM_DIR | AM_HID | AM_SYS)) && p->info.fname[0] != '.' && n > 4 &&
            !strcasecmp(p->info.fname + n - 4, ".mp3")) {
            return true;
        }
    }
    return false;
}

static int by_name(const void *a, const void *b)
{
    return strcasecmp(*(char *const *)a + 1, *(char *const *)b + 1);
}

/* Counts the songs, then puts the first SONGS_MAX in order: their places for playing, their names for the app. */
static int read_songs(player_t *p)
{
    int count = 0, n = 0;
    size_t bytes = 0, len = 0;
    if (f_opendir(&p->dir, "") != FR_OK) return NO_CARD;
    while (next_song(p)) {
        if (count++ < SONGS_MAX) bytes += strlen(p->info.fname) + 2;
    }
    char **sorted = heap_caps_malloc(SONGS_MAX * sizeof(*sorted) + bytes, PSRAM);
    char *names = heap_caps_malloc(bytes + 1, PSRAM);
    if (sorted && names) {
        char *at = (char *)(sorted + SONGS_MAX);
        f_rewinddir(&p->dir);
        while (n < count && n < SONGS_MAX && next_song(p)) {
            sorted[n] = at;
            *at++ = (char)n++;   /* its place, then its name */
            title_of(p->info.fname, at, strlen(p->info.fname) - 3);
            at += strlen(at) + 1;
        }
        qsort(sorted, n, sizeof(*sorted), by_name);
        for (int i = 0; i < n; i++) {
            p->order[i] = (uint8_t)sorted[i][0];
            len += strlcpy(names + len, sorted[i] + 1, bytes + 1 - len);
            names[len++] = '\n';
        }
    }
    heap_caps_free(sorted);
    f_closedir(&p->dir);
    lock();
    heap_caps_free(p->names);
    p->names = names;
    p->names_len = len;
    unlock();
    return n ? count : 0;
}

/* Where the sound starts: after an ID3v2 tag, which can hold a large picture. */
static FSIZE_t tag_bytes(FIL *file)
{
    uint8_t h[10];
    UINT got;
    if (f_read(file, h, sizeof(h), &got) != FR_OK || got < sizeof(h) || memcmp(h, "ID3", 3)) return 0;
    return sizeof(h) + ((h[6] & 0x7f) << 21 | (h[7] & 0x7f) << 14 | (h[8] & 0x7f) << 7 | (h[9] & 0x7f)) +
           (h[5] & 0x10 ? sizeof(h) : 0);   /* a footer */
}

static uint32_t big_endian(const uint8_t *b) { return (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3]; }

/* The first frame of a file whose bitrate varies holds no sound but a "Xing" header, "Info" if it doesn't vary: flags,
 * then the frames, the bytes and the places the flags name. It follows side information of 9, 17 or 32 bytes. */
static void read_length(player_t *p)
{
    uint8_t b[4 + 32 + 16 + sizeof(p->places)];
    UINT got;
    p->frames = 0;
    p->has_places = false;
    if (f_lseek(&p->file, p->start) != FR_OK || f_read(&p->file, b, sizeof(b), &got) != FR_OK || got < sizeof(b)) return;
    static const uint8_t SIDE[] = { 9, 17, 32 };
    for (size_t i = 0; i < sizeof(SIDE); i++) {
        const uint8_t *at = b + 4 + SIDE[i];
        if (memcmp(at, "Xing", 4) && memcmp(at, "Info", 4)) continue;
        uint32_t flags = big_endian(at + 4);
        at += 8;
        if (flags & 1) p->frames = big_endian(at), at += 4;
        if (flags & 2) at += 4;
        p->has_places = flags & 4;
        if (p->has_places) memcpy(p->places, at, sizeof(p->places));
        return;
    }
}

static bool open_song(player_t *p, int song)
{
    f_close(&p->file);
    if (f_opendir(&p->dir, "") != FR_OK) return false;
    bool found = true;
    for (int i = 0; found && i <= p->order[song - 1]; i++) {
        found = next_song(p);
    }
    f_closedir(&p->dir);
    if (!found || f_open(&p->file, p->info.fname, FA_READ) != FR_OK) return false;
    p->start = tag_bytes(&p->file);
    read_length(p);
    lock();
    s.length = 0;
    title_of(p->info.fname, p->title, sizeof(p->title));
    unlock();
    return true;
}

/* ---- Decoding ---- */

/* A frame's sound into the ring, as mono. The codecs take 32 kHz and up: a lower rate gets samples in between. */
static void keep(player_t *p, int samples, int channels, int hz)
{
    int times = hz < 16000 ? 4 : hz < 32000 ? 2 : 1;
    lock();
    if (s.start || s.seek >= 0) samples = 0;   /* the person has gone elsewhere */
    else p->hz = hz * times;
    for (int i = 0; i < samples; i++) {
        int x = channels == 2 ? (p->pcm[2 * i] + p->pcm[2 * i + 1]) / 2 : p->pcm[i];
        for (int k = 1; k <= times; k++) {
            p->ring[(p->ring_at + p->ring_len++) % RING] = (int16_t)(p->last + (x - p->last) * k / times);
        }
        p->last = x;
    }
    unlock();
}

/* Goes to a place in the song, in % of its time. The decoder finds the next frame itself. */
static bool seek_song(player_t *p, float percent)
{
    FSIZE_t sound = f_size(&p->file) > p->start ? f_size(&p->file) - p->start : 0;
    mp3dec_init(&p->dec);
    p->in_at = p->in_len = p->junk = 0;
    p->last = 0;
    p->from = percent;
    p->seconds = 0;
    float share = percent / 100;
    if (p->has_places && percent < 100) {
        int i = (int)percent;
        float next = i < 99 ? p->places[i + 1] : 256;
        share = (p->places[i] + (next - p->places[i]) * (percent - i)) / 256;
    }
    return f_lseek(&p->file, p->start + (FSIZE_t)(sound * share)) == FR_OK;
}

typedef enum { DECODED, ENDED, UNREADABLE } decoded_t;

static decoded_t decode(player_t *p)
{
    if (p->in_len < FRAME_BYTES && !f_eof(&p->file)) {
        UINT got;
        memmove(p->in, p->in + p->in_at, p->in_len);
        p->in_at = 0;
        if (f_read(&p->file, p->in + p->in_len, sizeof(p->in) - p->in_len, &got) != FR_OK) return UNREADABLE;
        p->in_len += got;
    }
    mp3dec_frame_info_t info;
    int samples = mp3dec_decode_frame(&p->dec, p->in + p->in_at, (int)p->in_len, p->pcm, &info);
    if (!info.frame_bytes) return ENDED;
    p->in_at += info.frame_bytes;
    p->in_len -= info.frame_bytes;
    p->junk = samples ? 0 : p->junk + info.frame_bytes;
    if (samples) {
        keep(p, samples, info.channels, info.hz);
        p->seconds += (float)samples / info.hz;
        float bytes = f_size(&p->file) - p->start;
        float length = p->frames ? (float)p->frames * samples / info.hz : bytes / (info.bitrate_kbps * 125);
        lock();
        if (!s.start && s.seek < 0) {
            if (!s.length) s.length = length;
            float progress = p->from + p->seconds * 100 / s.length;
            s.progress = progress < 100 ? progress : 100;
        }
        unlock();
    }
    return p->junk < JUNK_BYTES ? DECODED : ENDED;
}

/* ---- The task ---- */

/* Plays until the app is closed and nothing plays (true), or the card can't be read. */
static bool play(player_t *p)
{
    bool opened = false;   /* s.song is in p->file */
    for (;;) {
        lock();
        if (!s.open && !s.playing) {
            unlock();
            return true;
        }
        bool scan = s.scan, over = s.playing && s.ended && !p->ring_len, stop = over && s.song >= playable();
        s.scan = false;
        if (over) {   /* the next song, or a stop after the last */
            s.ended = opened = false;
            s.progress = 0;
            if (stop) s.playing = false;
            else s.song++;
        }
        if (!s.open) {
            heap_caps_free(p->names);
            p->names = NULL;
            p->names_len = 0;
        }
        bool playing = s.playing, ended = s.ended, start = s.start || (playing && !ended && !opened);
        float seek = s.seek >= 0 ? s.seek : start ? 0 : -1;
        if (start || opened) s.seek = -1;
        s.start = false;
        bool room = p->ring_len + FRAME_ROOM <= RING;
        int song = s.song;
        unlock();

        if (scan) {
            int songs = read_songs(p);
            lock();
            s.songs = songs;
            s.ready = true;
            unlock();
            if (songs == NO_CARD) return false;
        }
        if (scan || start || stop) changed();
        if (stop) continue;   /* perhaps the app has closed: nothing is left to do */
        if (start) opened = open_song(p, song);
        if (seek >= 0 && opened) opened = seek_song(p, seek);
        if (!playing || ended || !room) {
            ulTaskNotifyTake(pdTRUE, playing ? pdMS_TO_TICKS(20) : portMAX_DELAY);
            continue;
        }
        decoded_t result = opened ? decode(p) : ENDED;
        if (result == UNREADABLE) return false;
        if (result == ENDED) {   /* or it won't open or decode */
            lock();
            s.ended = !s.start && s.seek < 0;   /* unless the person has gone elsewhere */
            unlock();
            continue;
        }
    }
}

static void music_task(void *arg)
{
    for (;;) {
        player_t *p = heap_caps_calloc(1, sizeof(*p), PSRAM);
        lock();
        s_player = p;
        unlock();
        bool mounted = p && mount(p), done = mounted && play(p);
        lock();
        s_player = NULL;
        s.song = 0;
        s.progress = 0;
        if (!done) {
            s.songs = NO_CARD;
            s.ready = true;
            s.playing = s.start = s.scan = s.ended = false;
        }
        unlock();
        if (mounted) unmount(p);
        if (p) heap_caps_free(p->names);
        heap_caps_free(p);
        if (!done) {
            ESP_LOGW(TAG, "can't read the card");
            changed();
        }
        for (;;) {   /* until the app closes, or opens the device again to retry */
            lock();
            bool wanted = s.scan || s.playing, open = s.open;
            if (!wanted && !open) {
                s_task = NULL;
                s.ready = false;
            }
            unlock();
            if (wanted) break;
            if (!open) vTaskDeleteWithCaps(NULL);
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        }
    }
}

/* ---- For the voice task and the app ---- */

bool muse_music_playing(void) { return s.playing; }

bool muse_music_song(char *title, size_t cap)
{
    if (!s.playing) return false;
    lock();
    bool playing = s_player && s.playing;
    if (playing) strlcpy(title, s_player->title, cap);
    unlock();
    return playing;
}

int muse_music_read(int16_t *pcm, size_t frames)
{
    if (!s.playing || muse_ui_ringing()) return 0;
    lock();
    player_t *p = s_player;
    int hz = p && s.playing ? p->hz : 0;
    if (hz) {
        size_t n = p->ring_len < frames ? p->ring_len : frames;
        for (size_t i = 0; i < n; i++) {
            pcm[i] = p->ring[(p->ring_at + i) % RING];
        }
        memset(pcm + n, 0, (frames - n) * sizeof(*pcm));
        p->ring_at = (p->ring_at + n) % RING;
        p->ring_len -= n;
    }
    unlock();
    return hz;
}

char *muse_music_names(size_t *len)
{
    lock();
    char *copy = NULL;
    if (s_player && s_player->names_len && (copy = heap_caps_malloc(s_player->names_len, PSRAM))) {
        *len = s_player->names_len;
        memcpy(copy, s_player->names, *len);
    }
    unlock();
    return copy;
}

enum { PLAY, PAUSE, SEEK, VOLUME };

static int device_read(const capability_t *dev, float *values)
{
    lock();
    bool ready = s.ready;
    values[0] = s.playing;
    values[1] = (float)s.song;
    values[2] = (float)s.songs;
    values[3] = s.progress;
    values[4] = s.length;
    unlock();
    return ready ? 5 : -1;
}

static int device_start(const capability_t *dev, int rate)
{
    lock();
    s.open = s.scan = true;
    s.ready = false;
    bool running = s_task ||
                   xTaskCreatePinnedToCoreWithCaps(music_task, "music", STACK, NULL, 4, &s_task, 0, PSRAM) == pdPASS;
    if (running) xTaskNotifyGive(s_task);
    else s.open = false;
    unlock();
    return running ? 0 : -1;
}

static void device_stop(const capability_t *dev)
{
    lock();
    s.open = s.scan = false;
    if (s_task) xTaskNotifyGive(s_task);
    unlock();
}

static int device_call(const capability_t *dev, int action, const float *params, int n, const char *text)
{
    float value = n > 0 ? params[0] : 0;
    if (action == VOLUME) {
        muse_ui_show_volume();
        return 0;
    }
    lock();
    bool ok = s_player && s.ready;
    if (action == PLAY && (ok = ok && value >= 1 && value <= playable())) {
        if ((int)value != s.song) {
            s.song = (int)value;
            s.start = true;
            s.seek = -1;
            s.progress = s.length = 0;
            s.ended = false;
            s_player->ring_len = 0;
        }
        s.playing = true;
    } else if (action == SEEK && (ok = ok && s.song && value >= 0 && value <= 100)) {
        s.seek = s.progress = value;
        s.ended = false;
        s_player->ring_len = 0;
    } else if (action == PAUSE) {
        s.playing = false;
    }
    if (ok) xTaskNotifyGive(s_task);
    unlock();
    if (ok) changed();
    return ok ? 0 : -1;
}

static const capability_field_t FIELDS[] = {
    { "playing", "", 0, 1 },
    { "song", "", 0, SONGS_MAX },   /* 0: none chosen */
    { "songs", "", 0, 0 },          /* on the card; -1 without one */
    { "progress", "%", 0, 100 },
    { "length", "s", 0, 0 },        /* 0 before the song's first sound */
};
static const capability_action_t ACTIONS[] = {
    [PLAY] = { "play", "Plays a song from its start, or goes on with it if it is the paused one.", &FIELDS[1], 1, false },
    [PAUSE] = { "pause", "Pauses the song.", NULL, 0, false },
    [SEEK] = { "seek", "Goes to a place in the song.", &FIELDS[3], 1, false },
    [VOLUME] = { "volume", "Shows the gadget's volume control.", NULL, 0, false },
};
static const char *const EVENTS[] = { "changed" };
static const capability_t s_device = {
    .name = "music",
    .desc = "Plays MP3s from the microSD card. file_read(\"/music\") gives the songs' names in order, one per line.",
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

void muse_music_init(void)
{
    s_lock = xSemaphoreCreateMutexStatic(&s_lock_memory);
    capabilities_registry_register(&s_device);
}
