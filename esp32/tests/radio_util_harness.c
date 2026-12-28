#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "muse_radio_util.h"

int main(void)
{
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
