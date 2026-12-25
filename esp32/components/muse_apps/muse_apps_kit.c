/* The app kit's files, which only Muse reads and only while it writes an app: packed by pack_kit.py, 9 KB instead of
 * the 34 KB of PSRAM that constants take. */
#include <string.h>
#include "esp_heap_caps.h"
#include "miniz.h"   /* the ROM's */
#include "muse_apps_priv.h"

#define OUT_SPARE 8   /* the ROM's tinfl can write 3 bytes past the end, as in muse_ui_fb.c */

extern const uint8_t kit_start[] asm("_binary_app_kit_bin_start");
extern const uint8_t kit_end[] asm("_binary_app_kit_bin_end");

char *muse_apps_kit_open(const char *files[MUSE_APPS_KIT_FILES])
{
    uint32_t bytes;
    memcpy(&bytes, kit_start, sizeof(bytes));
    size_t packed = kit_end - kit_start - sizeof(bytes), got = bytes;
    char *text = heap_caps_malloc(bytes + OUT_SPARE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    tinfl_decompressor *inflator = heap_caps_malloc(sizeof(*inflator), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    bool ok = false;
    if (text && inflator) {
        tinfl_init(inflator);
        ok = tinfl_decompress(inflator, kit_start + sizeof(bytes), &packed, (uint8_t *)text, (uint8_t *)text, &got,
                              TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF) == TINFL_STATUS_DONE &&
             got == bytes;
    }
    heap_caps_free(inflator);
    if (!ok) {
        heap_caps_free(text);
        return NULL;
    }
    const char *file = text;
    for (int i = 0; i < MUSE_APPS_KIT_FILES; i++, file += strlen(file) + 1) files[i] = file;
    return text;
}
