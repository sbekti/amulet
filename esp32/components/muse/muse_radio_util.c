#include "muse_radio_util.h"

#include <string.h>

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
