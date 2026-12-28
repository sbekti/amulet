#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "muse_radio_util.h"

int main(void)
{
    uint8_t out[8];
    assert(muse_radio_hex_decode("", out, sizeof out) == 0);
    assert(muse_radio_hex_decode("00", out, sizeof out) == 1 && out[0] == 0);
    assert(muse_radio_hex_decode("c0ffee", out, sizeof out) == 3 && out[0] == 0xc0 && out[1] == 0xff && out[2] == 0xee);
    assert(muse_radio_hex_decode("C0FFEE", out, sizeof out) == 3 && out[0] == 0xc0);
    assert(muse_radio_hex_decode("0", out, sizeof out) == -1);          /* odd length */
    assert(muse_radio_hex_decode("zz", out, sizeof out) == -1);         /* bad digit */
    assert(muse_radio_hex_decode("00", out, 0) == -1);                  /* no room */
    assert(muse_radio_hex_decode("0011", out, 1) == -1);                /* no room */
    assert(muse_radio_hex_decode(NULL, out, sizeof out) == -1);
    assert(muse_radio_hex_decode("00", NULL, sizeof out) == -1);

    muse_radio_net_t nets[4] = {
        {.rssi = -70, .ssid = "C"}, {.rssi = -40, .ssid = "B"}, {.rssi = -70, .ssid = "A"}, {.rssi = -50, .ssid = "D"},
    };
    muse_radio_sort_nets(nets, 4);
    assert(!strcmp(nets[0].ssid, "B") && !strcmp(nets[1].ssid, "D") && !strcmp(nets[2].ssid, "A") && !strcmp(nets[3].ssid, "C"));
    muse_radio_sort_nets(nets, 0);
    assert(!strcmp(nets[0].ssid, "B"));   /* nothing to sort */
    puts("ok");
    return 0;
}
