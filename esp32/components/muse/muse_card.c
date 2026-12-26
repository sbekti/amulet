#include "muse_card.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "diskio_impl.h"
#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "ff.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "muse_clock.h"
#include "sdmmc_cmd.h"

static const char *TAG = "muse_card";

#define NAMES 1000   /* tried for one moment */

enum { SD_CMD = 1, SD_CLK = 2, SD_D0 = 3, SD_CS = 41 };

typedef struct {
    sdmmc_card_t card;
    sdspi_dev_handle_t slot;
    FATFS fs;
} mounted_t;

static StaticSemaphore_t s_lock_memory;
static SemaphoreHandle_t s_lock;
/* Under s_lock. */
static mounted_t *s_mounted;
static int s_users;

static DSTATUS disk_ok(BYTE drive) { return 0; }

static DRESULT disk_read_sectors(BYTE drive, BYTE *out, uint32_t sector, UINT count)
{
    return sdmmc_read_sectors(&s_mounted->card, out, sector, count) == ESP_OK ? RES_OK : RES_ERROR;
}

static DRESULT disk_write_sectors(BYTE drive, const BYTE *data, uint32_t sector, UINT count)
{
    return sdmmc_write_sectors(&s_mounted->card, data, sector, count) == ESP_OK ? RES_OK : RES_ERROR;
}

static DRESULT disk_info(BYTE drive, BYTE what, void *out)
{
    if (what == CTRL_SYNC) return RES_OK;   /* a write returns once the card has it */
    if (what != GET_SECTOR_SIZE) return RES_PARERR;
    *(WORD *)out = (WORD)s_mounted->card.csd.sector_size;
    return RES_OK;
}

static bool mount(void)
{
    static const ff_diskio_impl_t DISK = { disk_ok, disk_ok, disk_read_sectors, disk_write_sectors, disk_info };
    const spi_bus_config_t bus = { .mosi_io_num = SD_CMD, .miso_io_num = SD_D0, .sclk_io_num = SD_CLK,
                                   .quadwp_io_num = -1, .quadhd_io_num = -1 };
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = SPI3_HOST;   /* the screen has SPI2 */
    slot.gpio_cs = SD_CS;
    if (spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return false;
    if (sdspi_host_init_device(&slot, &s_mounted->slot) == ESP_OK) {
        sdmmc_host_t host = SDSPI_HOST_DEFAULT();
        host.slot = s_mounted->slot;
        host.unaligned_multi_block_rw_max_chunk_size = 1;   /* internal RAM for one sector at a time */
        esp_err_t err = sdmmc_card_init(&host, &s_mounted->card);
        if (err == ESP_OK) {
            ff_diskio_register(0, &DISK);
            FRESULT result = f_mount(&s_mounted->fs, "", 1);
            if (result == FR_OK) return true;
            ESP_LOGW(TAG, "no FAT32 on the card: %d", result);
            f_mount(NULL, "", 0);
            ff_diskio_unregister(0);
        } else {
            ESP_LOGW(TAG, "no card answers: 0x%x", err);
        }
        sdspi_host_remove_device(s_mounted->slot);
    }
    spi_bus_free(SPI3_HOST);
    return false;
}

void muse_card_init(void)
{
    s_lock = xSemaphoreCreateMutexStatic(&s_lock_memory);
}

bool muse_card_open(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_users) {
        s_mounted = heap_caps_calloc(1, sizeof(*s_mounted), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (s_mounted && !mount()) {
            heap_caps_free(s_mounted);
            s_mounted = NULL;
        }
    }
    bool open = s_mounted;
    s_users += open;
    xSemaphoreGive(s_lock);
    return open;
}

void muse_card_close(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (--s_users == 0) {
        f_mount(NULL, "", 0);
        ff_diskio_unregister(0);
        sdspi_host_remove_device(s_mounted->slot);
        spi_bus_free(SPI3_HOST);
        heap_caps_free(s_mounted);
        s_mounted = NULL;
    }
    xSemaphoreGive(s_lock);
}

bool muse_card_new_file(void *file, char path[MUSE_CARD_PATH], const char *folder, const char *name, const char *extension)
{
    char at[24] = "", again[16] = "";
    struct tm now;
    memset(file, 0, sizeof(FIL));   /* f_open() writes through a buffer pointer that is left over in it */
    if (muse_clock_local(&now)) strftime(at, sizeof(at), "_%Y%m%d-%H%M%S", &now);
    f_mkdir(folder);   /* or it's there */
    FRESULT result = FR_EXIST;
    for (int i = 2; result == FR_EXIST && i <= NAMES; i++) {
        snprintf(path, MUSE_CARD_PATH, "%s/%s%s%s.%s", folder, name, at, again, extension);
        result = f_open(file, path, FA_WRITE | FA_CREATE_NEW);
        snprintf(again, sizeof(again), "-%d", i);
    }
    return result == FR_OK;
}
