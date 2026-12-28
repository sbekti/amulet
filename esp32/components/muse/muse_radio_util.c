#include "muse_radio_util.h"

#include <string.h>

static int nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int muse_radio_hex_decode(const char *hex, uint8_t *out, size_t cap)
{
    if (!hex || !out) return -1;
    size_t len = strlen(hex);
    if (len % 2 || len / 2 > cap) return -1;
    for (size_t i = 0; i < len; i += 2) {
        int hi = nibble(hex[i]), lo = nibble(hex[i + 1]);
        if (hi < 0 || lo < 0) return -1;
        out[i / 2] = (uint8_t)((hi << 4) | lo);
    }
    return (int)(len / 2);
}

void muse_radio_sort_nets(muse_radio_net_t *nets, int n)
{
    for (int i = 1; i < n && i < MUSE_RADIO_NETS; i++) {
        muse_radio_net_t v = nets[i];
        int j = i;
        while (j > 0 && (nets[j - 1].rssi < v.rssi ||
                         (nets[j - 1].rssi == v.rssi && strcmp(nets[j - 1].ssid, v.ssid) > 0))) {
            nets[j] = nets[j - 1];
            j--;
        }
        nets[j] = v;
    }
}
