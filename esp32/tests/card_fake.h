/* A FAT32 card in memory behind muse_card.c, with ESP-IDF's own FatFs, for the harnesses that use one. */
#pragma once

#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "diskio_impl.h"
#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "ff.h"
#include "sdmmc_cmd.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

enum { SECTORS = 80000 };   /* enough clusters for FAT32 */
static uint8_t *s_disk;
static bool s_inserted;
static int s_writes_left = -1;   /* until the card fails; -1: it doesn't */
static atomic_int s_sectors_read;
static atomic_int s_disk_writes;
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
esp_err_t sdmmc_write_sectors(sdmmc_card_t *card, const void *data, size_t sector, size_t count)
{
    (void)card;
    if (!s_inserted || s_writes_left == 0) return ESP_FAIL;
    s_writes_left -= s_writes_left > 0;
    s_disk_writes++;
    CHECK(sector + count <= SECTORS);
    memcpy(s_disk + sector * 512, data, count * 512);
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
    FIL f = { 0 };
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
