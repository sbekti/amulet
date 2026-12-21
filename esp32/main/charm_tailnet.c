/* Experimental profile. The switch is off after every boot. The worker owns all
 * library calls, including the potentially blocking shutdown. */
#include "muse_tailnet.h"

#include <stdatomic.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/opt.h"
#include "microlink.h"
#include "muse_stack.h"
#include "wifi_mgr.h"

#if !LWIP_ESP_NETIF_DATA
#error "ESP-NETIF must use client data because WireGuard owns netif->state"
#endif

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static muse_tailnet_status_t s_status = { .status = "Off" };
static atomic_bool s_enabled, s_forget;
static _Atomic(TaskHandle_t) s_worker;
static char s_login[MICROLINK_AUTH_URL_MAX];

static void publish(const muse_tailnet_status_t *status, const char *url)
{
    portENTER_CRITICAL(&s_lock);
    s_status = *status;
    memset(s_login, 0, sizeof(s_login));
    if (url) strlcpy(s_login, url, sizeof(s_login));
    portEXIT_CRITICAL(&s_lock);
}

void muse_tailnet_status(muse_tailnet_status_t *out)
{
    portENTER_CRITICAL(&s_lock);
    *out = s_status;
    portEXIT_CRITICAL(&s_lock);
    out->enabled = s_enabled;
}

void muse_tailnet_login_url(char url[256])
{
    portENTER_CRITICAL(&s_lock);
    strlcpy(url, s_enabled ? s_login : "", 256);
    portEXIT_CRITICAL(&s_lock);
}

static void worker(void *arg)
{
    microlink_t *client = NULL;
    bool stopping = false;
    for (;;) {
        bool on = s_enabled;
        char url[MICROLINK_AUTH_URL_MAX] = {0};
        muse_tailnet_status_t status = { .status = on ? "Waiting for Wi-Fi" : "Off" };
        if (stopping || s_forget || !on || !wifi_mgr_is_connected()) {
            if (client) {
                status.status = "Disconnecting";
                publish(&status, NULL);
                if (microlink_stop(client) != ESP_OK) {
                    stopping = true;
                } else {
                    microlink_destroy(client);
                    client = NULL;
                    stopping = false;
                    status.status = on ? "Waiting for Wi-Fi" : "Off";
                }
            }
            if (!client && atomic_exchange(&s_forget, false)) microlink_factory_reset();
        } else if (!client) {
            const microlink_config_t config = {
                .device_name = "amulet", .enable_derp = true, .enable_stun = true,
                .enable_disco = true, .max_peers = CONFIG_ML_MAX_PEERS,
            };
            status.status = "Connecting";
            publish(&status, NULL);
            client = microlink_init(&config);
            if (!client || microlink_start(client) != ESP_OK) {
                s_enabled = false;
                stopping = client != NULL;
                status.status = "Connection failed";
            }
        } else {
            switch (microlink_get_state(client)) {
            case ML_STATE_CONNECTED:
                status.ip = microlink_get_vpn_ip(client);
                status.status = status.ip ? "Connected" : "Connecting";
                break;
            case ML_STATE_AUTH_FAILED: status.status = "Check device approval"; break;
            case ML_STATE_NEEDS_LOGIN:
                status.status = "Sign in required";
                status.needs_login = microlink_get_auth_url(client, url, sizeof(url)) == ESP_OK &&
                    !strncmp(url, "https://login.tailscale.com/", sizeof("https://login.tailscale.com/") - 1);
                if (!status.needs_login) status.status = "Sign-in unavailable";
                break;
            case ML_STATE_RECONNECTING: status.status = "Reconnecting"; break;
            case ML_STATE_ERROR: status.status = "Connection failed"; break;
            default: status.status = "Connecting"; break;
            }
        }
        publish(&status, status.needs_login ? url : NULL);
        explicit_bzero(url, sizeof(url));
        ulTaskNotifyTake(pdTRUE, client || s_enabled ? pdMS_TO_TICKS(1000) : portMAX_DELAY);
    }
}

void muse_tailnet_enable(bool enabled)
{
    s_enabled = enabled;
    if (!s_worker && !enabled && !s_forget) return;
    if (!s_worker) {
        TaskHandle_t task;
        if (muse_task_create(worker, "tailnet", 6144, NULL, 4, &task, tskNO_AFFINITY) != pdPASS) {
            s_enabled = false;
            publish(&(muse_tailnet_status_t){ .status = "Low memory" }, NULL);
            return;
        }
        s_worker = task;
    }
    xTaskNotifyGive(s_worker);
}

void muse_tailnet_forget(void)
{
    s_enabled = false;
    s_forget = true;
    muse_tailnet_enable(false);
}
