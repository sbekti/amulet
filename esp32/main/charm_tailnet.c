/* Only the worker touches MicroLink. Never wait for its network tasks on the UI thread. */
#include "muse_tailnet.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/opt.h"
#include "microlink.h"
#include "muse_bootguard.h"
#include "muse_owner_keys.h"
#include "muse_stack.h"
#include "nvs.h"
#include "tailnet_dns.h"
#include "wifi_mgr.h"

#if !LWIP_ESP_NETIF_DATA
#error "ESP-NETIF must use client data because WireGuard owns netif->state"
#endif

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static muse_tailnet_status_t s_status = { .status = "Off" };
/* Only the first three values are stored. A power cut during sign-out must resume the erase. */
enum mode { OFF, ON, ERASE, DRAIN, QUIESCED };
static _Atomic enum mode s_mode;
static atomic_bool s_save_failed;
static atomic_bool s_identity;   /* stored, from the first connection until Sign Out */
static pthread_mutex_t s_control = PTHREAD_MUTEX_INITIALIZER;
static _Atomic(TaskHandle_t) s_worker;
static EXT_RAM_BSS_ATTR char s_login[MICROLINK_AUTH_URL_MAX];
static const char RETRY[] = "Turn Tailscale off and on to try again.";

/* What the screen lists, as the worker last saw it. */
#define NAME_CAP 40
typedef struct {
    char name[NAME_CAP];
    uint32_t ip;
    bool online, direct;
    int8_t relay;       /* in s_relays; -1: none */
    uint16_t ms;        /* 0: not known */
} device_t;
typedef struct {
    char router[NAME_CAP];
    uint32_t net;
    uint8_t len;
    bool online;
} network_t;
typedef struct {
    char name[TAILNET_DNS_NAME];
    uint32_t servers[TAILNET_DNS_SERVERS];
} domain_t;
#define NETWORKS 8
static pthread_mutex_t s_lists = PTHREAD_MUTEX_INITIALIZER;
static EXT_RAM_BSS_ATTR device_t s_devices[CONFIG_ML_MAX_PEERS];
static EXT_RAM_BSS_ATTR network_t s_networks[NETWORKS];
static EXT_RAM_BSS_ATTR domain_t s_domains[TAILNET_DNS_DOMAINS];
static EXT_RAM_BSS_ATTR microlink_relay_t s_relays[MICROLINK_RELAYS];

/* "phone.tail1234.ts.net" is "phone". */
static void short_name(char out[NAME_CAP], const char *host)
{
    strlcpy(out, host, NAME_CAP);
    out[strcspn(out, ".")] = '\0';
}

static void with_time(char *out, size_t cap, const char *what, unsigned ms)
{
    snprintf(out, cap, ms ? "%s, %u ms" : "%s", what, ms);
}

static int by_use(const void *a, const void *b)
{
    const device_t *x = a, *y = b;
    return x->online != y->online ? y->online - x->online : strcasecmp(x->name, y->name);
}

static void look(const microlink_t *client, muse_tailnet_status_t *status)
{
    microlink_peer_info_t peer;
    microlink_network_t networks[NETWORKS];
    domain_t domains[TAILNET_DNS_DOMAINS];
    /* These wait for the network's lock, so not with the screen's. */
    int found = microlink_get_networks(client, networks, NETWORKS);
    while (tailnet_dns_domain(status->domains, domains[status->domains].name, domains[status->domains].servers)) status->domains++;
    pthread_mutex_lock(&s_lists);
    memcpy(s_domains, domains, status->domains * sizeof(domains[0]));
    for (int i = 0; i < MICROLINK_RELAYS; i++) microlink_get_relay(client, i, &s_relays[i]);
    with_time(status->relay, sizeof(status->relay), s_relays[0].connected ? s_relays[0].name : "Not connected",
              s_relays[0].connected ? s_relays[0].latency_ms : 0);
    for (int i = 0; microlink_get_peer_info(client, i, &peer) == ESP_OK; i++) {
        if (!peer.vpn_ip) continue;
        device_t *d = &s_devices[status->devices++];
        *d = (device_t){ .ip = peer.vpn_ip, .online = peer.online, .direct = peer.in_session && peer.direct_path,
                         .relay = peer.relay, .ms = peer.latency_ms };
        short_name(d->name, peer.hostname);
        status->online += peer.online;
    }
    qsort(s_devices, status->devices, sizeof(s_devices[0]), by_use);
    for (int i = 0; i < found; i++) {
        if (microlink_get_peer_info(client, networks[i].peer, &peer) != ESP_OK) continue;
        network_t *n = &s_networks[status->networks++];
        *n = (network_t){ .net = networks[i].net, .len = networks[i].len, .online = peer.online };
        short_name(n->router, peer.hostname);
    }
    status->left_out = microlink_get_left_out(client);
    status->expires = microlink_get_key_expiry(client);
    pthread_mutex_unlock(&s_lists);
}

bool muse_tailnet_entry(muse_tailnet_list_t list, int index, char name[MUSE_TAILNET_TEXT], char value[MUSE_TAILNET_TEXT])
{
    char ip[16], other[44];
    muse_tailnet_status_t status;
    muse_tailnet_status(&status);
    if (index >= (list == MUSE_TAILNET_DEVICES ? status.devices : list == MUSE_TAILNET_NETWORKS ? status.networks : status.domains)) {
        return false;
    }
    pthread_mutex_lock(&s_lists);
    if (list == MUSE_TAILNET_DEVICES) {
        const device_t *d = &s_devices[index];
        microlink_ip_to_str(d->ip, ip);
        strlcpy(name, d->name, MUSE_TAILNET_TEXT);
        char way[40];
        snprintf(way, sizeof(way), "Through %s", d->relay >= 0 ? s_relays[d->relay].name : "");
        with_time(other, sizeof(other), d->direct ? "Direct connection" : d->relay >= 0 ? way : d->online ? "Online" : "Offline", d->ms);
        snprintf(value, MUSE_TAILNET_TEXT, "%s\n%s", ip, other);
    } else if (list == MUSE_TAILNET_NETWORKS) {
        const network_t *n = &s_networks[index];
        microlink_ip_to_str(n->net, ip);
        snprintf(name, MUSE_TAILNET_TEXT, "%s/%u", ip, n->len);
        snprintf(value, MUSE_TAILNET_TEXT, "%s%s", n->router, n->online ? "" : "\nOffline");
    } else {
        const domain_t *d = &s_domains[index];
        microlink_ip_to_str(d->servers[0], ip);
        microlink_ip_to_str(d->servers[1], other);
        strlcpy(name, d->name, MUSE_TAILNET_TEXT);
        snprintf(value, MUSE_TAILNET_TEXT, "%s%s%s", d->servers[0] ? ip : "No usable server",
                 d->servers[1] ? "\n" : "", d->servers[1] ? other : "");
    }
    pthread_mutex_unlock(&s_lists);
    return true;
}

void muse_tailnet_relay_only(bool on) { microlink_relay_only(on ? 15 * 60 : 0); }

void muse_tailnet_relays_json(char *out, size_t cap)
{
    muse_tailnet_status_t status;
    muse_tailnet_status(&status);
    int n = snprintf(out, cap, "{\"only_s\":%d,\"relays\":[", microlink_relay_only_left_s());
    pthread_mutex_lock(&s_lists);
    for (int i = 0; i < MICROLINK_RELAYS && status.ip && n < (int)cap; i++) {
        if (!s_relays[i].connected) continue;
        n += snprintf(out + n, cap - n, "%s{\"region\":%u,\"ms\":%u}", out[n - 1] == '[' ? "" : ",", s_relays[i].region,
                      s_relays[i].latency_ms);
    }
    pthread_mutex_unlock(&s_lists);
    if (n < (int)cap) snprintf(out + n, cap - n, "]}");
}

static bool save(enum mode mode)
{
    nvs_handle_t nvs;
    if (nvs_open(MUSE_SETTINGS_NS, NVS_READWRITE, &nvs) != ESP_OK) return false;
    bool ok = nvs_set_u8(nvs, MUSE_SETTINGS_KEY_TAILNET, mode) == ESP_OK && nvs_commit(nvs) == ESP_OK;
    nvs_close(nvs);
    return ok;
}

static bool nothing_in(const char *namespace)
{
    nvs_iterator_t it = NULL;
    esp_err_t err = nvs_entry_find("nvs", namespace, NVS_TYPE_ANY, &it);
    nvs_release_iterator(it);
    return err == ESP_ERR_NVS_NOT_FOUND;
}

static bool erase_identity(void)
{
    /* The pinned library ignores individual NVS failures. Check all three namespaces. */
    if (microlink_factory_reset() != ESP_OK) return false;
    const char *const names[] = { "microlink", "ml_config", "ml_peers" };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (!nothing_in(names[i])) return false;
    }
    s_identity = false;
    return save(OFF);
}

static void publish(const muse_tailnet_status_t *status, const char *url)
{
    portENTER_CRITICAL(&s_lock);
    unsigned generation = s_status.login_generation;
    if (strcmp(s_login, url ? url : "")) {
        memset(s_login, 0, sizeof(s_login));
        if (url) strlcpy(s_login, url, sizeof(s_login));
        ++generation;
    }
    s_status = *status;
    s_status.login_generation = generation;
    portEXIT_CRITICAL(&s_lock);
}

void muse_tailnet_status(muse_tailnet_status_t *out)
{
    portENTER_CRITICAL(&s_lock);
    *out = s_status;
    portEXIT_CRITICAL(&s_lock);
    out->enabled = s_mode == ON;
    out->identity = s_identity || s_mode == ERASE;   /* a sign-out that failed can be tried again */
    if (s_save_failed) {
        out->status = "Couldn't save setting";
        out->help = "Try the switch again.";
    }
    if (!out->enabled) {
        out->ip = 0;
        out->devices = out->networks = out->domains = out->left_out = 0;
        out->needs_login = out->connecting = false;
    }
}

void muse_tailnet_login_url(char url[256])
{
    portENTER_CRITICAL(&s_lock);
    strlcpy(url, s_mode == ON ? s_login : "", 256);
    portEXIT_CRITICAL(&s_lock);
}

static void worker(void *arg)
{
    microlink_t *client = NULL;
    muse_tailnet_status_t seen = {0};
    bool stopping = false, failed = false;
    for (;;) {
        enum mode mode = s_mode;
        bool on = mode == ON;
        bool online = on && wifi_mgr_is_connected();
        char url[MICROLINK_AUTH_URL_MAX] = {0};
        muse_tailnet_status_t status = { .status = on ? "Waiting for Wi-Fi" : "Off" };
        if (stopping || !online || !muse_bootguard_is_healthy()) {
            if (client) {
                status.status = "Disconnecting...";
                publish(&status, NULL);
                if (microlink_stop(client) != ESP_OK) {
                    stopping = true;
                } else {
                    microlink_destroy(client);
                    microlink_dns_config(NULL, true);
                    client = NULL;
                    seen = (muse_tailnet_status_t){0};
                    stopping = false;
                    status.status = on ? "Waiting for Wi-Fi" : "Off";
                }
            }
            if (!client && mode == DRAIN) s_mode = QUIESCED;
            if (!client && mode == ERASE) {
                if (erase_identity()) {
                    enum mode expected = ERASE;
                    atomic_compare_exchange_strong(&s_mode, &expected, OFF);
                } else {
                    status.status = "Couldn't sign out";
                    status.help = "Tap Sign Out to try again.";
                }
            }
            if (on && failed && !client) {
                status.status = "Can't connect";
                status.help = RETRY;
            } else if (online && !muse_bootguard_is_healthy()) {
                status.status = "Starting...";
                status.connecting = true;
            }
            if (!on) failed = false;
        } else if (failed) {
            status.status = "Can't connect";
            status.help = RETRY;
        } else if (!client) {
            const microlink_config_t config = {
                .device_name = "amulet", .enable_derp = true, .enable_stun = true,
                .enable_disco = true, .max_peers = CONFIG_ML_MAX_PEERS,
            };
            status.status = "Connecting...";
            status.connecting = true;
            publish(&status, NULL);
            client = microlink_init(&config);
            s_identity = true;
            if (!client || microlink_start(client) != ESP_OK) {
                failed = true;
                stopping = client != NULL;
                status.status = "Can't connect";
                status.connecting = false;
                status.help = RETRY;
            }
        } else {
            switch (microlink_get_state(client)) {
            case ML_STATE_CONNECTED:
                status.ip = microlink_get_vpn_ip(client);
                status.status = status.ip ? "Connected" : "Connecting...";
                status.connecting = !status.ip;
                if (status.ip) look(client, &status);
                seen = status;
                break;
            case ML_STATE_AUTH_FAILED:   /* waiting for approval, or removed or expired */
                status.status = "Not approved";
                status.help = "Approve this device in Tailscale, or sign out and sign in again.";
                break;
            case ML_STATE_NEEDS_LOGIN:
                status.status = "Not signed in";
                status.help = "Sign in with your phone.";
                status.needs_login = microlink_get_auth_url(client, url, sizeof(url)) == ESP_OK &&
                    !strncmp(url, "https://login.tailscale.com/", sizeof("https://login.tailscale.com/") - 1);
                if (!status.needs_login) {
                    status.status = "Can't sign in";
                    status.help = RETRY;
                }
                break;
            case ML_STATE_RECONNECTING:   /* the lists stay: someone may be reading */
                status = seen;
                status.ip = 0;
                status.status = "Reconnecting...";
                status.connecting = true;
                break;
            case ML_STATE_ERROR: status.status = "Can't connect"; status.help = RETRY; break;
            default: status.status = "Connecting..."; status.connecting = true; break;
            }
        }
        publish(&status, status.needs_login ? url : NULL);
        explicit_bzero(url, sizeof(url));
        if (ulTaskNotifyTake(pdTRUE, client || (online && !failed) ? pdMS_TO_TICKS(1000) : portMAX_DELAY))
            failed = false;
    }
}

void muse_tailnet_wifi_changed(void)
{
    TaskHandle_t task = s_worker;
    if (task && s_mode == ON) xTaskNotifyGive(task);
}

static void request(enum mode mode, bool restore)
{
    if (s_mode >= DRAIN || (s_mode == ERASE && mode != ERASE)) return;
    s_save_failed = !restore && s_mode != ERASE && !save(mode);
    if (s_save_failed) return;
    s_mode = mode;
    if (!s_worker && mode == OFF) {
        publish(&(muse_tailnet_status_t){ .status = "Off" }, NULL);
        return;
    }
    if (!s_worker) {
        TaskHandle_t task;
        if (muse_task_create(worker, "tailnet", 6144, NULL, 4, &task, tskNO_AFFINITY) != pdPASS) {
            publish(&(muse_tailnet_status_t){ .status = "Low memory", .help = "Restart the charm and try again." }, NULL);
            return;
        }
        s_worker = task;
    }
    xTaskNotifyGive(s_worker);
}

void muse_tailnet_init(void)
{
    pthread_mutex_lock(&s_control);
    s_identity = !nothing_in("microlink");
    nvs_handle_t nvs;
    if (nvs_open(MUSE_SETTINGS_NS, NVS_READONLY, &nvs) == ESP_OK) {
        uint8_t mode;
        if (nvs_get_u8(nvs, MUSE_SETTINGS_KEY_TAILNET, &mode) == ESP_OK && (mode == ON || mode == ERASE))
            request(mode, true);
        nvs_close(nvs);
    }
    pthread_mutex_unlock(&s_control);
}

void muse_tailnet_enable(bool enabled)
{
    pthread_mutex_lock(&s_control);
    request(enabled ? ON : OFF, false);
    pthread_mutex_unlock(&s_control);
}

void muse_tailnet_forget(void)
{
    pthread_mutex_lock(&s_control);
    request(ERASE, false);
    pthread_mutex_unlock(&s_control);
}

bool muse_tailnet_quiesce(void)
{
    pthread_mutex_lock(&s_control);
    if (s_mode != QUIESCED) {
        s_mode = s_worker ? DRAIN : QUIESCED;
        if (s_worker) xTaskNotifyGive(s_worker);
    }
    pthread_mutex_unlock(&s_control);
    for (int i = 0; i < 100 && s_mode != QUIESCED; ++i) vTaskDelay(pdMS_TO_TICKS(20));
    return s_mode == QUIESCED;
}

void muse_tailnet_resume_off(void)
{
    enum mode expected = QUIESCED;
    atomic_compare_exchange_strong(&s_mode, &expected, OFF);
}
