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
#include "esp_random.h"
#include "ff.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "minimp3.h"
#include "muse_music_bars.h"
#include "muse_music_cover.h"
#include "muse_music_tag.h"
#include "muse_text.h"
#include "muse_ui.h"
#include "nvs.h"
#include "sdmmc_cmd.h"

static const char *TAG = "muse_music";

#define ENTRIES_MAX 100         /* of a folder: with their list on screen, under an app's 256 objects */
#define PATH_BYTES 256          /* of a folder: several levels of long names */
#define NAME_BYTES 96           /* of the shown folder */
#define RING 8192               /* samples waiting to play: 170 ms at 48 kHz, for a card's slow moments */
#define FRAME_ROOM 2304         /* the most samples one MP3 frame gives: 576 at 8 kHz, at four times the rate */
#define FRAME_BYTES 2308        /* the largest MP3 frame and the next one's header, which minimp3 looks for */
#define JUNK_BYTES (128 * 1024) /* without a sound: not an MP3 */
#define STACK (20 * 1024)       /* minimp3 decodes in 16 KB of it */
#define PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

enum { SD_CMD = 1, SD_CLK = 2, SD_D0 = 3, SD_CS = 41 };
enum { NO_CARD = -1 };
enum { REPEAT_OFF, REPEAT_FOLDER, REPEAT_SONG };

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
    char folder[PATH_BYTES];    /* the song's, from the main one ("") */
    uint8_t sorted[ENTRIES_MAX];/* its songs by name: each one's place among its entries */
    uint8_t order[ENTRIES_MAX]; /* as they play */
    int silent;                 /* songs in a row that gave no sound */
    char shown[PATH_BYTES];     /* the folder the app looks at */
    uint8_t listed[ENTRIES_MAX];/* its folders by name, then its songs */
    /* Under s_lock from here. */
    int folders, songs;         /* in `listed` */
    int hz;                     /* the ring's; 0 before the first sound */
    int16_t ring[RING];
    size_t ring_at, ring_len;
    char *names;
    size_t names_len;
    char path[PATH_BYTES + FF_LFN_BUF + 1]; /* the song's in `file`; empty until a chosen one is open */
    muse_music_tag_t tag;       /* its title is the file's name without one */
} player_t;

static StaticSemaphore_t s_lock_memory;
static SemaphoreHandle_t s_lock;
/* Under s_lock. */
static TaskHandle_t s_task;
static player_t *s_player;      /* while the task has a card */
static atomic_bool s_covering;  /* a cover is read from it, on another task */
static struct {
    bool open;                  /* an app has the device */
    bool scan;                  /* it just opened it: read the card (again) */
    bool ready;                 /* `songs` is known */
    atomic_bool playing;        /* read without the lock too */
    bool ended;                 /* the song is all in the ring */
    bool start;                 /* `song` was just chosen */
    int songs;                  /* in the shown folder, or NO_CARD */
    int song;                   /* from 1, as its folder plays; 0 for none */
    int playable;               /* that folder's songs */
    bool here;                  /* that folder is the shown one */
    bool shuffle;
    int repeat;
    bool save;                  /* the person may be done: keep the place */
    int change;                 /* the folder to show: 1 above, then those in it; 0 for no change */
    float progress;             /* % of the song's time */
    float length;               /* its seconds; 0 before its first sound */
    float known_length;         /* what `length` is once a kept song opens */
    float seek;                 /* where to go in it, or negative */
} s;

static void lock(void) { xSemaphoreTake(s_lock, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_lock); }

static const capability_t s_device;

static void changed(void) { capabilities_registry_event(&s_device, 0); }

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

static bool is_folder(const FILINFO *f) { return f->fattrib & AM_DIR; }

/* An entry's name as the screen's fonts have it, a song's without ".mp3". */
static void title_of(const FILINFO *f, char *out, size_t cap)
{
    snprintf(out, cap, "%.*s", (int)strlen(f->fname) - (is_folder(f) ? 0 : 4), f->fname);
    muse_text_to_ascii(out, cap);
}

/* The next folder or MP3 in the open one, into p->info. False at the end, or if the card can't be read. */
static bool next_entry(player_t *p)
{
    while (f_readdir(&p->dir, &p->info) == FR_OK && p->info.fname[0]) {
        size_t n = strlen(p->info.fname);
        if (!(p->info.fattrib & (AM_HID | AM_SYS)) && p->info.fname[0] != '.' &&
            (is_folder(&p->info) || (n > 4 && !strcasecmp(p->info.fname + n - 4, ".mp3")))) {
            return true;
        }
    }
    return false;
}

/* The entry at a place in a folder, into p->info. */
static bool find_entry(player_t *p, const char *folder, int place)
{
    if (f_opendir(&p->dir, folder) != FR_OK) return false;
    bool found = true;
    for (int i = 0; found && i <= place; i++) {
        found = next_entry(p);
    }
    f_closedir(&p->dir);
    return found;
}

/* The folder the app looks at becomes one of those in it, from 1, or the one above. A path too long stays. */
static void change_folder(player_t *p, int folder)
{
    char *slash = strrchr(p->shown, '/');
    if (!folder) {
        *(slash ? slash : p->shown) = 0;
    } else if (find_entry(p, p->shown, p->listed[folder - 1]) &&
               strlen(p->shown) + 1 + strlen(p->info.fname) < sizeof(p->shown)) {
        if (*p->shown) strlcat(p->shown, "/", sizeof(p->shown));
        strlcat(p->shown, p->info.fname, sizeof(p->shown));
    }
}

static int by_name(const void *a, const void *b)
{
    return strcasecmp(*(char *const *)a + 1, *(char *const *)b + 1);
}

/* Puts the shown folder's first ENTRIES_MAX folders and songs in order: their places for opening them, their names for
 * the app. Returns how many songs there are in all. */
static int read_folder(player_t *p)
{
    enum { FOLDER = '0', SONG = '1' };   /* folders sort first */
    int count = 0, songs = 0, n = 0, folders = 0;
    size_t bytes = NAME_BYTES + 16, len = 0;
    if (f_opendir(&p->dir, p->shown) != FR_OK) return NO_CARD;
    while (next_entry(p)) {
        songs += !is_folder(&p->info);
        if (count++ < ENTRIES_MAX) bytes += strlen(p->info.fname) + 3;
    }
    char **sorted = heap_caps_malloc(ENTRIES_MAX * sizeof(*sorted) + bytes, PSRAM);
    char *names = heap_caps_malloc(bytes, PSRAM);
    if (sorted && names) {
        char *at = (char *)(sorted + ENTRIES_MAX);
        f_rewinddir(&p->dir);
        while (n < count && n < ENTRIES_MAX && next_entry(p)) {
            sorted[n] = at;
            *at++ = (char)n++;   /* its place, its kind, then its name */
            *at++ = is_folder(&p->info) ? FOLDER : SONG;
            title_of(&p->info, at, strlen(p->info.fname) + 1);
            at += strlen(at) + 1;
        }
        qsort(sorted, n, sizeof(*sorted), by_name);
        const char *slash = strrchr(p->shown, '/');
        strlcpy(names, slash ? slash + 1 : p->shown, NAME_BYTES);
        muse_text_to_ascii(names, NAME_BYTES);
        len = strlen(names);
        len += (size_t)snprintf(names + len, bytes - len, "\n%d\n", count);
        for (int i = 0; i < n; i++) {
            bool folder = sorted[i][1] == FOLDER;
            folders += folder;
            p->listed[i] = (uint8_t)sorted[i][0];
            len += (size_t)snprintf(names + len, bytes - len, "%s%s\n", sorted[i] + 2, folder ? "/" : "");
        }
    }
    heap_caps_free(sorted);
    f_closedir(&p->dir);
    lock();
    heap_caps_free(p->names);
    p->names = names;
    p->names_len = len;
    p->folders = folders;
    p->songs = n - folders;
    unlock();
    return songs;
}

static uint32_t big_endian(const uint8_t *b) { return (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3]; }

/* Puts the song's folder in the order it plays: by name, or shuffled with that song first. `listed`: the song becomes this
 * one of the shown folder; 0: it stays. Under s_lock. */
static void arrange(player_t *p, int listed)
{
    uint8_t now = listed ? p->listed[p->folders + listed - 1] : p->order[s.song - 1];
    int at = 0;
    if (listed) {
        strlcpy(p->folder, p->shown, sizeof(p->folder));
        memcpy(p->sorted, p->listed + p->folders, (size_t)p->songs);
        s.playable = p->songs;
        s.here = true;
    }
    memcpy(p->order, p->sorted, (size_t)s.playable);
    while (p->order[at] != now) at++;
    if (s.shuffle) {
        p->order[at] = p->order[0];
        p->order[0] = now;
        at = 0;
        for (int i = s.playable - 1; i > 1; i--) {
            int k = 1 + (int)(esp_random() % (uint32_t)i);
            uint8_t moved = p->order[i];
            p->order[i] = p->order[k];
            p->order[k] = moved;
        }
    }
    s.song = at + 1;
}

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

static bool open_song(player_t *p)
{
    muse_music_tag_t tag;
    char path[sizeof(p->path)];
    f_close(&p->file);
    lock();
    int place = p->order[s.song - 1];
    strlcpy(path, p->folder, sizeof(path));
    unlock();
    if (!find_entry(p, path, place)) return false;
    size_t len = strlen(path);
    snprintf(path + len, sizeof(path) - len, "/%s", p->info.fname);
    if (f_open(&p->file, path, FA_READ) != FR_OK) return false;
    muse_music_tag(&p->file, &tag);
    if (!tag.title[0]) title_of(&p->info, tag.title, sizeof(tag.title));
    p->start = tag.sound;
    read_length(p);
    lock();
    if (!s.start) {   /* the person hasn't chosen another meanwhile */
        s.length = s.known_length;
        s.known_length = 0;
        p->tag = tag;
        strlcpy(p->path, path, sizeof(p->path));
    }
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
        p->silent = 0;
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

/* A song has ended, or gave no sound: another one, or false. Under s_lock. */
static bool go_on(player_t *p)
{
    bool last = s.song >= s.playable;
    int patience = s.repeat == REPEAT_SONG ? 1 : s.playable;   /* no sound at all: no end otherwise */
    if ((last && s.repeat == REPEAT_OFF) || ++p->silent > patience) return false;
    if (s.repeat != REPEAT_SONG) s.song = last ? 1 : s.song + 1;
    return true;
}

/* ---- The place kept in flash ---- */

#define NVS_NS "muse_music"
#define NVS_PLACE "place"

typedef struct {
    float progress, length;
    uint8_t shuffle, repeat;
    char path[sizeof(s_player->path)];   /* stored up to its end */
} place_t;

static void save_place(player_t *p)
{
    place_t *place = heap_caps_calloc(2, sizeof(*place), PSRAM), *kept = place + 1;
    size_t n = sizeof(*kept);
    nvs_handle_t h;
    if (!place) return;
    lock();
    *place = (place_t){ .progress = s.progress, .length = s.length, .shuffle = s.shuffle, .repeat = (uint8_t)s.repeat };
    strlcpy(place->path, p->path, sizeof(place->path));
    unlock();
    size_t size = offsetof(place_t, path) + strlen(place->path) + 1;
    if (*place->path && nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {   /* without a song the last one stays */
        if (nvs_get_blob(h, NVS_PLACE, kept, &n) != ESP_OK || n != size || memcmp(kept, place, size)) {
            nvs_set_blob(h, NVS_PLACE, place, size);
            nvs_commit(h);
        }
        nvs_close(h);
    }
    heap_caps_free(place);
}

/* Shows the kept song's folder with that song paused where it was, or without one the main folder. As read_folder(). */
static int open_kept(player_t *p)
{
    place_t *kept = heap_caps_calloc(1, sizeof(*kept), PSRAM);
    size_t n = kept ? sizeof(*kept) - 1 : 0;   /* always with an end */
    int songs = NO_CARD, number = 0;
    nvs_handle_t h;
    if (kept && nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_blob(h, NVS_PLACE, kept, &n) != ESP_OK) *kept->path = 0;
        nvs_close(h);
    }
    char *name = kept ? strrchr(kept->path, '/') : NULL;
    if (name) {
        *name++ = 0;
        strlcpy(p->shown, kept->path, sizeof(p->shown));
        songs = read_folder(p);
        int place = 0;
        if (songs != NO_CARD && f_opendir(&p->dir, p->shown) == FR_OK) {
            while (next_entry(p) && strcmp(p->info.fname, name)) place++;
            f_closedir(&p->dir);
            for (int i = 0; i < p->songs; i++) {
                if (p->listed[p->folders + i] == place) number = i + 1;
            }
        }
    }
    if (!number) {
        *p->shown = 0;
        songs = read_folder(p);
    }
    lock();
    if (kept) {
        s.shuffle = kept->shuffle;
        s.repeat = kept->repeat;
    }
    if (number) {
        arrange(p, number);
        s.start = true;
        s.seek = s.progress = kept->progress;
        s.length = s.known_length = kept->length;
    }
    unlock();
    heap_caps_free(kept);
    return songs;
}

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
        bool scan = s.scan, over = s.playing && s.ended && !p->ring_len, stop = over && !go_on(p);
        int change = s.change, song = s.song;
        s.scan = false;
        s.change = 0;
        if (over) {
            s.ended = opened = false;
            s.progress = 0;
            if (stop) s.playing = false;
            else p->path[0] = 0;
        }
        if (!s.open) {
            heap_caps_free(p->names);
            p->names = NULL;
            p->names_len = 0;
        }
        if (scan || change) {
            unlock();
            if (change) change_folder(p, change - 1);
            else if (song) strlcpy(p->shown, p->folder, sizeof(p->shown));
            int songs = song || change ? read_folder(p) : open_kept(p);
            lock();
            s.songs = songs;
            s.here = s.song && !strcmp(p->shown, p->folder);
            s.ready = true;
            unlock();
            changed();
            if (songs == NO_CARD) return false;
            continue;
        }
        bool playing = s.playing, ended = s.ended, start = s.start || (playing && !ended && !opened);
        float seek = s.seek >= 0 ? s.seek : start ? 0 : -1;
        if (start || opened) s.seek = -1;
        if (s.start) p->silent = 0;
        bool save = s.save;
        s.start = s.save = false;
        bool room = p->ring_len + FRAME_ROOM <= RING;
        unlock();

        if (start) opened = open_song(p);
        if (save) save_place(p);
        if (start || stop) changed();
        if (stop) continue;   /* perhaps the app has closed: nothing is left to do */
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
        if (done) save_place(p);
        lock();
        s_player = NULL;
        s.song = s.change = 0;
        s.start = s.here = s.save = false;
        s.progress = 0;
        if (!done) {
            s.songs = NO_CARD;
            s.ready = true;
            s.playing = s.scan = s.ended = false;
        }
        unlock();
        while (atomic_load(&s_covering)) vTaskDelay(pdMS_TO_TICKS(20));   /* it gives up without s_player */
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
    if (playing) strlcpy(title, s_player->tag.title, cap);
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

/* A folder's lines but its name, its count and its folders: what an app from before folders takes. */
static size_t only_songs(char *text, size_t len)
{
    size_t kept = 0;
    int line = 0;
    for (char *at = text, *end; at < text + len; at = end, line++) {
        end = (char *)memchr(at, '\n', (size_t)(text + len - at)) + 1;
        if (line < 2 || end[-2] == '/') continue;
        memmove(text + kept, at, (size_t)(end - at));
        kept += (size_t)(end - at);
    }
    return kept;
}

/* The bars of what is heard once they're drawn, a byte each; empty ones while it's quiet. */
static char *bars(size_t *len)
{
    float *sound = heap_caps_calloc(MUSE_MUSIC_BARS_SAMPLES, sizeof(*sound), PSRAM);
    char *levels = heap_caps_calloc(1, MUSE_MUSIC_BARS, PSRAM);
    int hz = 0;
    lock();
    player_t *p = s_player;
    size_t ahead = p ? (size_t)p->hz / 32 : 0;   /* about how long drawing takes */
    if (sound && levels && p && s.playing && p->ring_len >= ahead + MUSE_MUSIC_BARS_SAMPLES) {
        for (int i = 0; i < MUSE_MUSIC_BARS_SAMPLES; i++) sound[i] = p->ring[(p->ring_at + ahead + i) % RING];
        hz = p->hz;
    }
    unlock();
    if (hz) muse_music_bars(sound, hz, (uint8_t *)levels);
    heap_caps_free(sound);
    *len = levels ? MUSE_MUSIC_BARS : 0;
    return levels;
}

char *muse_music_text(const char *what, size_t *len)
{
    if (!strcmp(what, "/bars")) return bars(len);
    char song[2 * sizeof(s_player->tag.title) + 2];
    lock();
    bool about_song = !strcmp(what, "/song");
    if (s_player) snprintf(song, sizeof(song), "%s\n%s\n", s_player->tag.title, s_player->tag.artist);
    const char *from = !s_player ? NULL : !about_song ? s_player->names : s_player->tag.title[0] ? song : NULL;
    size_t n = !from ? 0 : about_song ? strlen(from) : s_player->names_len;
    char *copy = n ? heap_caps_malloc(n, PSRAM) : NULL;
    if (copy) memcpy(copy, from, n);
    unlock();
    *len = copy && !*what ? only_songs(copy, n) : copy ? n : 0;
    return copy;
}

/* The cover being decoded is still the song's. Any task. */
static bool same_song(void *path)
{
    lock();
    bool same = s_player && !strcmp(s_player->path, path);
    unlock();
    return same;
}

int muse_music_cover(uint16_t *px)
{
    static const char *const BESIDE[] = { "cover.jpg", "folder.jpg" };
    struct { FIL file; char song[sizeof(s_player->path)], path[PATH_BYTES + 16]; } *c = heap_caps_calloc(1, sizeof(*c), PSRAM);
    int size = 0;
    if (!c) return 0;
    while (atomic_exchange(&s_covering, true)) vTaskDelay(pdMS_TO_TICKS(20));   /* the song before's, about to give up */
    muse_music_part_t part = { 0 };
    for (int tries = 0; !*c->song && tries < 50; tries++) {   /* a song just chosen opens first */
        if (tries) vTaskDelay(pdMS_TO_TICKS(20));
        lock();
        bool song = s_player && s.song;
        if (song) {
            part = s_player->tag.cover;
            strlcpy(c->song, s_player->path, sizeof(c->song));
        }
        unlock();
        if (!song) break;
    }
    if (part.left && f_open(&c->file, c->song, FA_READ) == FR_OK) {
        size = muse_music_cover_decode(&c->file, part, px, same_song, c->song);
        f_close(&c->file);
    }
    for (int i = 0; i < 2 && !size && *c->song && same_song(c->song); i++) {
        snprintf(c->path, sizeof(c->path), "%.*s/%s", (int)(strrchr(c->song, '/') - c->song), c->song, BESIDE[i]);
        if (f_open(&c->file, c->path, FA_READ) != FR_OK) continue;
        part = (muse_music_part_t){ .left = (uint32_t)f_size(&c->file) };
        size = muse_music_cover_decode(&c->file, part, px, same_song, c->song);
        f_close(&c->file);
    }
    atomic_store(&s_covering, false);
    heap_caps_free(c);
    return size;
}

enum { PLAY, PAUSE, SEEK, VOLUME, OPEN, SKIP, SHUFFLE, REPEAT };

/* The song's number in the shown folder's list, or 0. Under s_lock. */
static int here(void)
{
    int i = 0;
    if (!s.here) return 0;
    while (i < s_player->songs && s_player->listed[s_player->folders + i] != s_player->order[s.song - 1]) i++;
    return i < s_player->songs ? i + 1 : 0;
}

static int device_read(const capability_t *dev, float *values)
{
    lock();
    bool ready = s.ready;
    values[0] = s.playing;
    values[1] = (float)s.song;
    values[2] = (float)(s.song && s.songs != NO_CARD ? s.playable : s.songs);
    values[3] = s.progress;
    values[4] = s.length;
    values[5] = (float)here();
    values[6] = s.shuffle;
    values[7] = (float)s.repeat;
    unlock();
    return ready ? 8 : -1;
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
    s.save = true;
    if (s_task) xTaskNotifyGive(s_task);
    unlock();
}

/* s.song was just chosen. */
static void start_song(void)
{
    s.start = true;
    s.seek = -1;
    s.progress = s.length = s.known_length = 0;
    s.ended = false;
    s_player->ring_len = 0;
    s_player->path[0] = 0;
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
    if (action == PLAY && (ok = ok && value >= 1 && value <= s_player->songs)) {
        if ((int)value != here()) {
            arrange(s_player, (int)value);
            start_song();
        }
        s.playing = true;
    } else if (action == SKIP) {
        int song = s.song + (int)value;
        if (s.repeat == REPEAT_FOLDER) song = song < 1 ? s.playable : song > s.playable ? 1 : song;
        ok = ok && s.song && song >= 1 && song <= s.playable;
        if (ok && (int)value) {
            s.song = song;
            start_song();
        }
        s.playing |= ok;
    } else if (action == SHUFFLE && ok) {
        s.shuffle = value > 0;
        if (s.song) arrange(s_player, 0);
    } else if (action == REPEAT) {
        s.repeat = (int)value;
    } else if (action == OPEN && (ok = ok && value >= 0 && value <= s_player->folders)) {
        s.change = (int)value + 1;
        s.ready = false;
    } else if (action == SEEK && (ok = ok && s.song && value >= 0 && value <= 100)) {
        s.seek = s.progress = value;
        s.ended = false;
        s_player->ring_len = 0;
    } else if (action == PAUSE) {
        s.playing = false;
        s.save = true;
    }
    if (ok) xTaskNotifyGive(s_task);
    unlock();
    if (ok) changed();
    return ok ? 0 : -1;
}

static const capability_field_t FIELDS[] = {
    { "playing", "", 0, 1 },
    { "song", "", 0, ENTRIES_MAX }, /* its place in its folder, as that plays; 0: none chosen */
    { "songs", "", 0, 0 },          /* in its folder, or the shown one while none is; -1 without a card */
    { "progress", "%", 0, 100 },
    { "length", "s", 0, 0 },        /* 0 before the song's first sound */
    { "here", "", 0, ENTRIES_MAX }, /* the song's number in the shown folder; 0: it isn't there */
    { "shuffle", "", 0, 1 },
    { "repeat", "", 0, 2 },         /* 1: the folder, 2: the song */
};
static const capability_field_t FOLDER = { "folder", "", 0, ENTRIES_MAX }, SONGS_ON = { "songs", "", -1, 1 };
static const capability_action_t ACTIONS[] = {
    [PLAY] = { "play", "Plays a song of the shown folder, or goes on with the paused one.", &FIELDS[1], 1, false },
    [PAUSE] = { "pause", "Pauses the song.", NULL, 0, false },
    [SEEK] = { "seek", "Goes to a place in the song.", &FIELDS[3], 1, false },
    [VOLUME] = { "volume", "Shows the gadget's volume control.", NULL, 0, false },
    [OPEN] = { "open", "Shows a folder of the shown one, or the one above (0).", &FOLDER, 1, false },
    [SKIP] = { "skip", "Plays the song's folder's next (1) or previous (-1) song, or goes on (0).", &SONGS_ON, 1, false },
    [SHUFFLE] = { "shuffle", "Mixes the song's folder, or puts it back in order.", &FIELDS[6], 1, false },
    [REPEAT] = { "repeat", "Repeats nothing (0), the folder (1) or the song (2).", &FIELDS[7], 1, false },
};
static const char *const EVENTS[] = { "changed" };
static const capability_t s_device = {
    .name = "music",
    .desc = "Plays MP3s from the microSD card, a folder at a time. file_read(\"/music/folder\"): the shown folder's name (empty "
            "for the main one), its number of entries, its folders with a / at the end, then its songs, a line each. "
            "file_read(\"/music/song\"): the song's title and artist, a line each. ui_image_load(image, \"/music/cover\"): "
            "its cover, dark enough for text. file_read(\"/music/bars\"): 19 bytes, how loud its notes are, low to high.",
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
