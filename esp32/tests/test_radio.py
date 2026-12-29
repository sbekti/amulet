"""The radio device (components/muse/muse_radio.c), on the host: its scans, its monitoring, and how they end or fail."""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from host_sanitizers import sanitizer_flags  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
MUSE = ROOT / "components/muse"

FAKES = r"""
#pragma once
#define EXT_RAM_BSS_ATTR
#include <assert.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "host_compat.h"
#define ESP_LOGE(tag, ...) ((void)(tag))
typedef int esp_err_t;
enum { ESP_OK, ESP_FAIL, ESP_ERR_INVALID_STATE };
enum { pdPASS = 1, pdTRUE = 1, portMAX_DELAY = 0 };
typedef int *SemaphoreHandle_t;
typedef int *TaskHandle_t;
extern int lock, notified;
extern jmp_buf idle;
#define xSemaphoreCreateMutex() (&lock)
#define xSemaphoreTake(s, wait) assert(!(*(s))++)
#define xSemaphoreGive(s) assert(!--*(s))
#define xTaskNotifyGive(task) ((void)(task), notified++)
#define ulTaskNotifyTake(clear, wait) do { if (!notified) longjmp(idle, 1); notified = 0; } while (0)
#define pdMS_TO_TICKS(ms) (ms)
void vTaskDelay(int ms);
int xTaskCreate(void (*task)(void *), const char *name, int stack, void *arg, int priority, TaskHandle_t *out);

typedef struct { bool nvs_enable; } wifi_init_config_t;
#define WIFI_INIT_CONFIG_DEFAULT() { true }
typedef struct { char cc[3]; uint8_t schan, nchan; int policy; } wifi_country_t;
typedef struct { bool show_hidden; int scan_type; struct { uint32_t passive; } scan_time; } wifi_scan_config_t;
typedef struct { uint8_t bssid[6]; uint8_t ssid[33]; uint8_t primary; int8_t rssi; int authmode; } wifi_ap_record_t;
typedef struct { struct { unsigned channel; } rx_ctrl; } wifi_promiscuous_pkt_t;
typedef struct { uint32_t filter_mask; } wifi_promiscuous_filter_t;
typedef int wifi_promiscuous_pkt_type_t;
typedef void (*wifi_promiscuous_cb_t)(void *packet, wifi_promiscuous_pkt_type_t type);
enum { WIFI_COUNTRY_POLICY_MANUAL, WIFI_STORAGE_RAM, WIFI_MODE_STA, WIFI_PS_NONE, WIFI_SCAN_TYPE_ACTIVE, WIFI_SCAN_TYPE_PASSIVE,
       WIFI_SECOND_CHAN_NONE, WIFI_PROMIS_FILTER_MASK_ALL };
#define FINE(name, type) static inline esp_err_t name(type x) { (void)x; return ESP_OK; }
static inline esp_err_t esp_netif_init(void) { return ESP_OK; }
static inline esp_err_t esp_event_loop_create_default(void) { return ESP_ERR_INVALID_STATE; }   /* there already */
FINE(esp_wifi_init, const wifi_init_config_t *)
FINE(esp_wifi_set_storage, int)
FINE(esp_wifi_set_mode, int)
FINE(esp_wifi_set_country, const wifi_country_t *)
FINE(esp_wifi_set_ps, int)
FINE(esp_wifi_set_promiscuous_filter, const wifi_promiscuous_filter_t *)
esp_err_t esp_wifi_start(void);
esp_err_t esp_wifi_scan_start(const wifi_scan_config_t *config, bool block);
esp_err_t esp_wifi_scan_get_ap_num(uint16_t *count);
esp_err_t esp_wifi_scan_get_ap_record(wifi_ap_record_t *ap);
esp_err_t esp_wifi_set_promiscuous_rx_cb(wifi_promiscuous_cb_t cb);
esp_err_t esp_wifi_set_promiscuous(bool on);
esp_err_t esp_wifi_set_channel(uint8_t channel, int second);
"""
HEADERS = ("esp_attr.h", "esp_event.h", "esp_log.h", "esp_netif.h", "esp_wifi.h", "freertos/FreeRTOS.h", "freertos/semphr.h", "freertos/task.h")

TEST = r"""
#include "muse_radio.c"

enum { STATE, JOB, NETWORKS, FRAMES, BUSIEST };
int lock, notified;
jmp_buf idle;
static bool works = true, promiscuous;
static int aps, missing, given, hops, tuned, mode_starts;
static void (*worker)(void *);
static wifi_promiscuous_cb_t receive;

bool muse_restart_boot_was(muse_restart_why_t why) { return why == MUSE_RESTART_RADIO; }
bool capabilities_registry_register(const capability_t *dev) { return dev->n_fields == 5 && dev->n_actions == 4; }
int muse_radio_mode_state(int own) { return own; }
int muse_radio_mode_start(int own, muse_restart_why_t why, void (*prepare)(void))
{
    assert(own != MUSE_RADIO_RUNNING && why == MUSE_RESTART_RADIO && !prepare);
    return mode_starts++, 0;
}
int xTaskCreate(void (*task)(void *), const char *name, int stack, void *arg, int priority, TaskHandle_t *out)
{
    (void)name, (void)stack, (void)arg, (void)priority, (void)out;
    worker = task;
    return pdPASS;
}
esp_err_t esp_wifi_start(void) { return works ? ESP_OK : ESP_FAIL; }
esp_err_t esp_wifi_scan_start(const wifi_scan_config_t *config, bool block)
{
    assert(config->scan_type == WIFI_SCAN_TYPE_PASSIVE && config->show_hidden && block && !promiscuous && !lock);
    given = 0;
    return works ? ESP_OK : ESP_FAIL;
}
esp_err_t esp_wifi_scan_get_ap_num(uint16_t *count) { *count = aps + missing; return ESP_OK; }
esp_err_t esp_wifi_scan_get_ap_record(wifi_ap_record_t *ap)   /* in no order */
{
    if (given == aps) return ESP_FAIL;
    *ap = (wifi_ap_record_t){ .bssid = { 1, given }, .primary = 1 + given % 13, .rssi = -90 + given * 7 % 40, .authmode = 3 };
    memset(ap->ssid, 'x', given ? 32 : 0);
    given++;
    return ESP_OK;
}
esp_err_t esp_wifi_set_promiscuous_rx_cb(wifi_promiscuous_cb_t cb) { receive = cb; return ESP_OK; }
esp_err_t esp_wifi_set_promiscuous(bool on) { promiscuous = on; return ESP_OK; }
esp_err_t esp_wifi_set_channel(uint8_t channel, int second) { (void)second; tuned = channel; return works ? ESP_OK : ESP_FAIL; }

static int value(int field) { float values[5]; assert(device_read(NULL, values) == 5); return (int)values[field]; }
static int call(int action) { return device_call(NULL, action, NULL, 0, NULL); }
static void work_until_idle(void) { if (!setjmp(idle)) worker(NULL); }

void vTaskDelay(int ms)   /* one hop: a frame on its channel, two on 6, and one from a channel that isn't there */
{
    assert(ms == HOP_MS && promiscuous && tuned == 1 + hops % 13);
    const int heard[] = { tuned, tuned == 6 ? 6 : 0, 14 };
    for (int i = 0; i < 3; i++) receive(&(wifi_promiscuous_pkt_t){ .rx_ctrl.channel = heard[i] }, 0);
    if (++hops == 14) {
        assert(value(JOB) == MONITOR && call(MONITOR) == 0 && call(SCAN) == CAPABILITY_BUSY);
        assert(!call(STOP) && value(JOB) == STOPPING && call(MONITOR) == CAPABILITY_BUSY && !call(STOP));
    }
    assert(hops < 15);
}

int main(void)
{
    muse_radio_net_t nets[MUSE_RADIO_NETS];
    muse_radio_channels_t channels;
    muse_radio_register();
    assert(muse_radio_mode() && value(STATE) == 0 && call(SCAN) == -1 && call(MONITOR) == -1 && !muse_radio_nets(nets));
    assert(!call(START) && mode_starts == 1 && call(9) == -1);

    works = false;
    muse_radio_listen();
    assert(value(STATE) == 2 && !muse_radio_nets(nets) && !call(START) && mode_starts == 2);
    works = true;
    muse_radio_listen();
    assert(value(STATE) == 1);

    aps = 40;
    assert(!call(STOP) && !call(SCAN) && !call(SCAN) && value(JOB) == SCAN && call(MONITOR) == CAPABILITY_BUSY);
    assert(!call(STOP) && value(JOB) == SCAN);           /* it ends by itself */
    work_until_idle();
    assert(value(JOB) == 0 && value(NETWORKS) == 24 && muse_radio_nets(nets) == 24 && !lock);
    assert(nets[0].rssi == -51 && nets[23].rssi == -74 && nets[0].auth == 3 && nets[0].bssid[0] == 1 && strlen(nets[0].ssid) == 32);
    for (int i = 1; i < 24; i++) assert(nets[i].rssi <= nets[i - 1].rssi);
    aps = 1;
    assert(!call(SCAN));
    work_until_idle();
    assert(muse_radio_nets(nets) == 1 && !nets[0].ssid[0]);

    assert(!call(MONITOR));
    work_until_idle();
    muse_radio_channels(&channels);
    assert(hops == 14 && !promiscuous && value(JOB) == 0 && value(STATE) == 1 && value(NETWORKS) == 1);
    assert(channels.total == 15 && channels.frames[0] == 2 && channels.frames[5] == 2 && channels.frames[12] == 1 && channels.busiest == 1);
    assert(value(FRAMES) == 15 && value(BUSIEST) == 1);

    assert(!call(MONITOR) && !call(STOP));               /* stopped before it began */
    work_until_idle();
    assert(hops == 14 && value(JOB) == 0 && value(STATE) == 1 && value(FRAMES) == 0);

    hops = 0;                                            /* the radio fails while it monitors */
    works = false;
    assert(!call(MONITOR));
    work_until_idle();
    assert(value(STATE) == 2 && value(JOB) == 0 && !promiscuous && call(SCAN) == -1 && !call(START) && mode_starts == 3);

    for (int i = 0; i < 2; i++) {                        /* a scan that fails, or whose records do: no list, old or partial */
        works = true;
        muse_radio_listen();
        works = i;
        missing = i;
        assert(!call(SCAN));
        work_until_idle();
        assert(value(STATE) == 2 && value(JOB) == 0 && value(NETWORKS) == 0 && !muse_radio_nets(nets) && call(MONITOR) == -1 && value(JOB) == 0);
    }
    return 0;
}
"""


class RadioTest(unittest.TestCase):
    def test_device(self):
        with tempfile.TemporaryDirectory() as tmp:
            Path(tmp, "freertos").mkdir()
            for name in HEADERS:
                Path(tmp, name).write_text('#include "fakes.h"\n')
            Path(tmp, "fakes.h").write_text(FAKES)
            Path(tmp, "sdkconfig.h").write_text("#define CONFIG_MUSE_RADIO 1\n")
            Path(tmp, "test.c").write_text(TEST)
            subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=gnu11", "-g", *sanitizer_flags("-fno-sanitize-recover=all"),
                            "-Wall", "-Wextra", "-Werror", f"-I{tmp}", f"-I{MUSE}", f"-I{ROOT / 'tests'}",
                            f"-I{ROOT / 'components/capabilities_registry/include'}", f"-I{ROOT / 'components/muse_restart/include'}",
                            f"{tmp}/test.c", "-o", f"{tmp}/test"], check=True)
            subprocess.run([f"{tmp}/test"], check=True, timeout=60)


if __name__ == "__main__":
    unittest.main()
