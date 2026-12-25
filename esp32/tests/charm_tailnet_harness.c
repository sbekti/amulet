/* Advance the real supervisor one wait at a time. */
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "muse_tailnet.h"

#define LWIP_ESP_NETIF_DATA 1
#define MICROLINK_AUTH_URL_MAX 256
#define CONFIG_ML_MAX_PEERS 16
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(lock) ((void)(lock))
#define portEXIT_CRITICAL(lock) ((void)(lock))
#define pdMS_TO_TICKS(ms) (ms)
#define portMAX_DELAY (-1)
#define pdPASS 1
#define muse_task_create(fn, name, bytes, arg, prio, handle, core) (*(handle) = 1)
static unsigned notifications;
#define xTaskNotifyGive(task) (assert(task), notifications++)
#define vTaskDelay(ticks) ((void)0)
#define ulTaskNotifyTake(clear, ticks) advance(ticks)
#define strlcpy(dst, src, len) snprintf(dst, len, "%s", src)
typedef int portMUX_TYPE, TaskHandle_t, esp_err_t, nvs_handle_t, microlink_t;
typedef void *nvs_iterator_t;
typedef struct {
    const char *device_name;
    int enable_derp, enable_stun, enable_disco, max_peers;
} microlink_config_t;
enum { ESP_OK, ESP_ERR_NVS_NOT_FOUND, ML_STATE_CONNECTED, ML_STATE_AUTH_FAILED,
       ML_STATE_NEEDS_LOGIN, ML_STATE_RECONNECTING, ML_STATE_ERROR };

static int saved, starts, resets, live, state = ML_STATE_NEEDS_LOGIN;
static bool healthy, wifi, stale, timeout, full;
static const char *login = "https://login.tailscale.com/a/example";
#define nvs_open(ns, mode, out) (*(out) = 0)
#define nvs_get_u8(h, key, out) (*(out) = saved, ESP_OK)
#define nvs_set_u8(h, key, value) (full ? -1 : (saved = (value), ESP_OK))
#define nvs_commit(h) ESP_OK
#define nvs_close(h) ((void)(h))
#define nvs_entry_find(part, ns, type, it) (stale && !strcmp(ns, "ml_peers") ? ESP_OK : ESP_ERR_NVS_NOT_FOUND)
#define nvs_release_iterator(it) ((void)(it))
#define muse_bootguard_is_healthy() healthy
#define wifi_mgr_is_connected() wifi
#define microlink_init(config) ((void)(config), &live)
#define microlink_start(client) (assert(!live), live = 1, starts++, ESP_OK)
#define microlink_get_state(client) state
#define microlink_get_vpn_ip(client) 42
#define microlink_get_auth_url(client, buf, len) (strlcpy(buf, login, len), ESP_OK)
#define microlink_stop(client) (timeout ? -1 : ESP_OK)
#define microlink_destroy(client) (assert(!timeout && live), live = 0)
#define microlink_dns_config(config, first) assert(!live && !(config) && (first))   /* gone with the connection */
#define microlink_factory_reset() (assert(!live), resets++, ESP_OK)

static int advance(int ticks);
#define EXT_RAM_BSS_ATTR
#include "charm_tailnet.c"

static jmp_buf done;
static int advance(int ticks)
{
    static unsigned step, generation;
    muse_tailnet_status_t status;
    muse_tailnet_status(&status);
    switch (++step) {
    case 1: assert(!starts && ticks == portMAX_DELAY); wifi = true; muse_tailnet_wifi_changed(); break;
    case 2: assert(!starts && notifications == 2 && ticks == 1000 && status.connecting); healthy = true; break;
    case 3: assert(starts == 1 && status.connecting && !status.help); break;
    case 4:
        assert(status.needs_login && status.help && !status.connecting);
        generation = status.login_generation;
        login = "https://login.tailscale.com/a/replacement";
        break;
    case 5:
        assert(status.needs_login && status.login_generation != generation);
        login = "https://login.tailscale.com.invalid/a/example";
        break;
    case 6: assert(!status.needs_login && status.help); state = ML_STATE_CONNECTED; break;
    case 7: assert(status.ip == 42 && !status.connecting && !status.help); wifi = false; break;
    case 8: assert(!live && saved == ON && ticks == portMAX_DELAY && !status.connecting && !status.help); wifi = true; muse_tailnet_wifi_changed(); break;
    case 9: assert(starts == 2); muse_tailnet_enable(false); break;
    case 10:
        assert(!live && !resets && saved == OFF && ticks == portMAX_DELAY);
        muse_tailnet_enable(true);
        break;
    case 11:
        assert(live && saved == ON);
        muse_tailnet_forget();
        timeout = true;
        break;
    case 12:
        assert(live && !resets && saved == ERASE && !status.enabled);
        timeout = false;
        stale = true;
        break;
    case 13:
        assert(!live && resets == 1 && saved == ERASE && ticks == portMAX_DELAY);
        muse_tailnet_enable(true);
        assert(saved == ERASE);
        stale = false;
        muse_tailnet_init();  /* power restored with erase pending */
        break;
    case 14:
        assert(resets == 2 && saved == OFF);
        muse_tailnet_enable(true);
        break;
    case 15: assert(live && !muse_tailnet_quiesce()); break;
    case 16:
        assert(!live && muse_tailnet_quiesce());
        muse_tailnet_enable(true);
        assert(s_mode == QUIESCED);
        longjmp(done, 1);
    default: assert(0);
    }
    return 0;
}

int main(void)
{
    muse_tailnet_init();
    assert(!s_worker);
    full = true;
    muse_tailnet_enable(true);
    assert(!s_worker && !saved);
    full = false;
    saved = ON;
    muse_tailnet_init();
    assert(s_worker);
    if (!setjmp(done)) worker(NULL);
    return 0;
}
