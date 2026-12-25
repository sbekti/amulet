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

/* The tailnet: a place that is free, and devices in no order. */
typedef struct {
    uint32_t vpn_ip;
    char hostname[64];
    bool online, direct_path, in_session;
    int relay;
    uint32_t latency_ms;
} microlink_peer_info_t;
#define MICROLINK_RELAYS 3
typedef struct {
    char name[24];
    uint16_t region;
    bool connected;
    uint16_t latency_ms;
} microlink_relay_t;
static microlink_relay_t relays[MICROLINK_RELAYS] = {{"New York City", 1, true, 12}, {{0}}, {"Ashburn", 27, true, 0}};
static bool microlink_get_relay(const microlink_t *client, int i, microlink_relay_t *out)
{
    assert(client && live);
    *out = relays[i];
    return out->region;
}
static int relay_only_s;
#define microlink_relay_only(seconds) (relay_only_s = (seconds))
#define microlink_relay_only_left_s() relay_only_s
typedef struct { uint32_t net; uint8_t len; int peer; } microlink_network_t;
static const microlink_peer_info_t peers[] = {
    {0x64400003, "phone.tail1.ts.net", false, false, false, -1}, {0, "", false, false, false, -1},
    {0x64400002, "router.tail1.ts.net", true, true, true, -1, 21}, {0x64400004, "nas.tail1.ts.net", true, false, true, 2, 48},
    {0x64400005, "Desk.tail1.ts.net", true, false, true, -1},   /* its relay is closed again */
};
static int microlink_get_peer_info(const microlink_t *client, int i, microlink_peer_info_t *out)
{
    assert(client && live);
    if (i >= (int)(sizeof(peers) / sizeof(peers[0]))) return -1;
    *out = peers[i];
    return ESP_OK;
}
static int microlink_get_networks(const microlink_t *client, microlink_network_t *out, int max)
{
    assert(client && max >= 2);
    out[0] = (microlink_network_t){0x0A1E0000, 16, 2};
    out[1] = (microlink_network_t){0xC0A81200, 24, 0};
    return 2;
}
#define microlink_get_left_out(client) 6
#define microlink_get_key_expiry(client) 1800000000
static void microlink_ip_to_str(uint32_t ip, char *out)
{
    snprintf(out, 16, "%u.%u.%u.%u", ip >> 24, ip >> 16 & 255, ip >> 8 & 255, ip & 255);
}
#include "tailnet_dns.h"
bool tailnet_dns_domain(int index, char name[TAILNET_DNS_NAME], uint32_t servers[TAILNET_DNS_SERVERS])
{
    strcpy(name, index ? "none.test" : "corp.test");
    servers[0] = index ? 0 : 0x0A1E000A;
    servers[1] = index ? 0 : 0x0A1E000B;
    return index < 2;
}

static int advance(int ticks);
#define EXT_RAM_BSS_ATTR
#include "charm_tailnet.c"

static void entry(muse_tailnet_list_t list, int index, const char *name, const char *value)
{
    char n[MUSE_TAILNET_TEXT], v[MUSE_TAILNET_TEXT];
    assert(muse_tailnet_entry(list, index, n, v) == (name != NULL));
    if (name) assert(!strcmp(n, name) && !strcmp(v, value));
}

static void check_lists(const muse_tailnet_status_t *status)
{
    assert(status->devices == 4 && status->online == 3 && status->left_out == 6 && status->expires == 1800000000);
    assert(status->networks == 2 && status->domains == 2);
    entry(MUSE_TAILNET_DEVICES, 0, "Desk", "100.64.0.5\nOnline");   /* online first, then by name */
    entry(MUSE_TAILNET_DEVICES, 1, "nas", "100.64.0.4\nThrough Ashburn, 48 ms");
    entry(MUSE_TAILNET_DEVICES, 2, "router", "100.64.0.2\nDirect connection, 21 ms");
    entry(MUSE_TAILNET_DEVICES, 3, "phone", "100.64.0.3\nOffline");
    entry(MUSE_TAILNET_DEVICES, 4, NULL, NULL);
    entry(MUSE_TAILNET_NETWORKS, 0, "10.30.0.0/16", "router");
    entry(MUSE_TAILNET_NETWORKS, 1, "192.168.18.0/24", "phone\nOffline");
    entry(MUSE_TAILNET_NETWORKS, 2, NULL, NULL);
    entry(MUSE_TAILNET_DOMAINS, 0, "corp.test", "10.30.0.10\n10.30.0.11");
    entry(MUSE_TAILNET_DOMAINS, 1, "none.test", "No usable server");
    assert(!strcmp(status->relay, "New York City, 12 ms"));

    char json[128];
    muse_tailnet_relay_only(true);
    muse_tailnet_relays_json(json, sizeof(json));
    assert(!strcmp(json, "{\"only_s\":900,\"relays\":[{\"region\":1,\"ms\":12},{\"region\":27,\"ms\":0}]}"));
    relays[0].connected = false;
    muse_tailnet_status_t later = {0};
    look(&live, &later);
    assert(!strcmp(later.relay, "Not connected"));
}

static jmp_buf done;
static int advance(int ticks)
{
    static unsigned step, generation;
    muse_tailnet_status_t status;
    muse_tailnet_status(&status);
    switch (++step) {
    case 1: assert(!status.identity && !starts && ticks == portMAX_DELAY); wifi = true; muse_tailnet_wifi_changed(); break;
    case 2: assert(!starts && notifications == 2 && ticks == 1000 && status.connecting); healthy = true; break;
    case 3: assert(status.identity && starts == 1 && status.connecting && !status.help); break;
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
    case 7: assert(status.ip == 42 && !status.connecting && !status.help); check_lists(&status); wifi = false; break;
    case 8: entry(MUSE_TAILNET_DEVICES, 0, NULL, NULL); assert(!live && saved == ON && ticks == portMAX_DELAY && !status.connecting && !status.help); wifi = true; muse_tailnet_wifi_changed(); break;
    case 9: assert(starts == 2); muse_tailnet_enable(false); break;
    case 10:
        assert(status.identity && !live && !resets && saved == OFF && ticks == portMAX_DELAY);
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
        muse_tailnet_status(&status);
        assert(status.identity);   /* Sign Out is there to try again */
        break;
    case 14:
        assert(!status.identity && resets == 2 && saved == OFF);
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
