#include "fakes.h"
static inline uint32_t esp_crc32_le(uint32_t crc, const uint8_t *data, size_t len) { return crc + data[0] + len; }
