#include "muse_sensing.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "ping/ping_sock.h"

#include "capabilities_registry.h"
#include "muse_link.h"

#define STACK 4096
#define PING_STACK 3072
#define QUEUED 8
#define KEPT_US 2000000         /* after the last question */
#define SILENT_MS 1000
#define FRAMES_A_ROW 4          /* 7 or 8 rows a second */

static const char *TAG = "sensing";

typedef struct {
    uint32_t us;
    int8_t csi[MUSE_SENSING_CSI];
} frame_t;

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static muse_sensing_t s_heard;                       /* under s_mux, as the next two */
static int64_t s_asked_us;
static bool s_running;
static QueueHandle_t s_frames;                       /* made once */
static wifi_ap_record_t s_router;
static EXT_RAM_BSS_ATTR muse_sensing_core_t s_core;  /* the task's */

static void show(muse_sensing_state_t state, const uint8_t *levels)
{
    portENTER_CRITICAL(&s_mux);
    s_heard.state = state;
    if (levels) {
        s_heard.row++;
        memcpy(s_heard.levels, levels, sizeof(s_heard.levels));
    }
    portEXIT_CRITICAL(&s_mux);
}

/* Wi-Fi's task: only a copy. */
static void on_csi(void *ctx, wifi_csi_info_t *info)
{
    (void)ctx;
    if (info->len < MUSE_SENSING_CSI || memcmp(info->mac, s_router.bssid, sizeof(s_router.bssid))) return;
    frame_t frame = { .us = info->rx_ctrl.timestamp };
    memcpy(frame.csi, info->buf, sizeof(frame.csi));
    if (info->first_word_invalid) memcpy(&frame.csi[2], &frame.csi[4], 2);   /* bin 1 isn't measured: its neighbor's. Bin 0 is never used */
    xQueueSend(s_frames, &frame, 0);
}

static esp_ping_handle_t ping_router(void)
{
    esp_ping_handle_t ping = NULL;
    esp_netif_ip_info_t ip;
    esp_netif_t *wifi = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!wifi || esp_wifi_sta_get_ap_info(&s_router) != ESP_OK || esp_netif_get_ip_info(wifi, &ip) != ESP_OK || !ip.gw.addr) return NULL;
    esp_ping_config_t config = ESP_PING_DEFAULT_CONFIG();
    config.count = ESP_PING_COUNT_INFINITE;
    config.interval_ms = config.timeout_ms = 1000 / MUSE_SENSING_HZ;
    config.data_size = 1;
    config.task_stack_size = PING_STACK;
    config.interface = esp_netif_get_netif_impl_index(wifi);   /* not through Tailscale */
    config.target_addr.type = ESP_IPADDR_TYPE_V4;
    config.target_addr.u_addr.ip4.addr = ip.gw.addr;
    if (esp_ping_new_session(&config, &(esp_ping_callbacks_t){ 0 }, &ping) != ESP_OK) return NULL;
    esp_ping_start(ping);
    return ping;
}

static void ping_stop(esp_ping_handle_t *ping)
{
    if (!*ping) return;
    esp_ping_stop(*ping);
    esp_ping_delete_session(*ping);
    *ping = NULL;
}

static bool wanted(void)
{
    portENTER_CRITICAL(&s_mux);
    s_running = esp_timer_get_time() - s_asked_us < KEPT_US;
    bool on = s_running;
    portEXIT_CRITICAL(&s_mux);
    return on;
}

static void run(void *arg)
{
    (void)arg;
    const wifi_csi_config_t config = { .lltf_en = true };   /* and no filter over neighbors, whose noise is to stay independent */
    esp_ping_handle_t ping = NULL;
    frame_t frame;
    int frames = 0;
    muse_wifi_keep_awake(true);
    esp_err_t err = esp_wifi_set_csi_config(&config);
    if (err == ESP_OK) err = esp_wifi_set_csi_rx_cb(on_csi, NULL);
    if (err == ESP_OK) err = esp_wifi_set_csi(true);
    if (err != ESP_OK) ESP_LOGW(TAG, "%s", esp_err_to_name(err));
    do {
        if (!ping) {
            memset(&s_core, 0, sizeof(s_core));
            ping = ping_router();
            if (!ping) {
                show(MUSE_SENSING_NO_WIFI, NULL);
                vTaskDelay(pdMS_TO_TICKS(SILENT_MS / 2));
                continue;
            }
        }
        if (xQueueReceive(s_frames, &frame, pdMS_TO_TICKS(SILENT_MS)) != pdTRUE) {
            show(MUSE_SENSING_TOO_FEW, NULL);
            ping_stop(&ping);   /* the network may be another one now */
        } else if (muse_sensing_add(&s_core, frame.us, frame.csi) && ++frames % FRAMES_A_ROW == 0) {
            uint8_t levels[MUSE_SENSING_BINS];
            bool enough = muse_sensing_levels(&s_core, levels);
            show(enough ? MUSE_SENSING_RUNS : s_core.count < MUSE_SENSING_FRAMES ? MUSE_SENSING_STARTS : MUSE_SENSING_TOO_FEW,
                 enough ? levels : NULL);
        }
    } while (wanted());
    ping_stop(&ping);
    esp_wifi_set_csi(false);
    esp_wifi_set_csi_rx_cb(NULL, NULL);
    muse_wifi_keep_awake(false);
    vTaskDeleteWithCaps(NULL);
}

void muse_sensing_read(muse_sensing_t *out)
{
    portENTER_CRITICAL(&s_mux);
    s_asked_us = esp_timer_get_time();
    bool start = !s_running;
    s_running = true;
    if (start) s_heard.state = MUSE_SENSING_STARTS;
    *out = s_heard;
    portEXIT_CRITICAL(&s_mux);
    if (!start) return;
    if (!s_frames) s_frames = xQueueCreateWithCaps(QUEUED, sizeof(frame_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_frames || xTaskCreateWithCaps(run, TAG, STACK, NULL, 3, NULL, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        portENTER_CRITICAL(&s_mux);
        s_running = false;
        portEXIT_CRITICAL(&s_mux);
    }
}

static int device_read(const capability_t *dev, float *values)
{
    (void)dev;
    muse_sensing_t heard;
    muse_sensing_read(&heard);
    values[0] = heard.state;
    return 1;
}

static const capability_field_t FIELDS[] = { { "state", "", 0, MUSE_SENSING_STATES - 1 } };
static const capability_t DEVICE = {
    .name = MUSE_SENSING_DEVICE,
    .desc = "What moves nearby, by the Wi-Fi it disturbs. State: 0 it starts, 1 it runs, 2 no Wi-Fi, 3 the router answers too rarely. "
            "The file /sensing/levels has int32 state, int32 row (counts), and 52 uint8, one for each frequency: 0 still, 255 disturbed.",
    .fields = FIELDS,
    .n_fields = 1,
    .read = device_read,
};

void muse_sensing_register(void)
{
    capabilities_registry_register(&DEVICE);
}
