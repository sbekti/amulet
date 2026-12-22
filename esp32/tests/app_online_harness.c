/* tests/test_app_online.py: the App Store's downloads and whose its list is (muse_apps_online.c), against a scripted
 * server. The store's task runs when the test says so, so a request can be caught halfway. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "muse_apps_online.h"
#include "muse_apps_priv.h"
#include "muse_settings.h"

#define GITHUB "https://github.com/sbekti/amulet/releases/download/app-store/"
#define SHA "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"

static const char LIST[] = "{\"version\":1,\"apps\":[{\"id\":\"timer\",\"name\":\"Timer\",\"description\":\"Count down.\","
                           "\"api\":\"1.0\",\"bytes\":2000,\"sha256\":\"" SHA "\"}]}";

/* ---- The server ---- */

struct fake_client { int sent, redirects; };
static struct fake_client s_client;
static struct { int status, redirects; int64_t length; int body, stall_ms, hop_ms; const char *text; } s_reply;
static char s_url[256];
static int s_open_clients;
static bool s_wifi = true, s_custom, s_tls;
static size_t s_dma = 64 * 1024;
static int64_t s_now;

esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c)
{
    snprintf(s_url, sizeof(s_url), "%s", c->url);
    s_tls = c->crt_bundle_attach != NULL;
    s_client = (struct fake_client){0};
    s_open_clients++;
    return &s_client;
}
esp_err_t esp_http_client_open(esp_http_client_handle_t c, int len) { (void)c; assert(!len); s_now += s_reply.hop_ms * 1000LL; return s_reply.status ? ESP_OK : -1; }
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c) { (void)c; return 0; }
int esp_http_client_get_status_code(esp_http_client_handle_t c) { return c->redirects < s_reply.redirects ? 302 : s_reply.status; }
int64_t esp_http_client_get_content_length(esp_http_client_handle_t c) { (void)c; return s_reply.length; }
esp_err_t esp_http_client_set_redirection(esp_http_client_handle_t c) { c->redirects++; return ESP_OK; }
int esp_http_client_read(esp_http_client_handle_t c, char *out, int len)
{
    s_now += s_reply.stall_ms * 1000LL;
    int n = s_reply.body - c->sent < len ? s_reply.body - c->sent : len;
    for (int i = 0; i < n; i++) out[i] = s_reply.text ? s_reply.text[c->sent + i] : 'x';
    c->sent += n;
    return n;
}
esp_err_t esp_http_client_close(esp_http_client_handle_t c) { (void)c; return ESP_OK; }
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c) { (void)c; s_open_clients--; return ESP_OK; }
int esp_crt_bundle_attach(void *conf) { (void)conf; return 0; }
int64_t esp_timer_get_time(void) { return s_now; }
bool muse_wifi_connected(void) { return s_wifi; }
size_t heap_caps_get_free_size(unsigned caps) { (void)caps; return s_dma; }
bool charm_server_enabled(void) { return s_custom; }
const char *charm_server(void) { return "http://192.0.2.1:8080/"; }

/* ---- Around Clawdmeter's numbers ---- */

static const char *s_computer;
static int32_t s_op, s_result;
static char s_numbers[1100];
bool muse_settings_usage_server(char out[MUSE_USAGE_SERVER_CAP]) { strcpy(out, s_computer ? s_computer : ""); return s_computer; }
void muse_apps_op_finish(int32_t op, int32_t result, void *data, size_t len)
{
    s_op = op;
    s_result = result;
    if (data) memcpy(s_numbers, data, len + 1);
    free(data);
}

static int32_t usage(void)
{
    muse_apps_online_usage(7);
    assert(s_op == 7 && !s_open_clients);
    return s_result;
}

static void serve(int status, int64_t length, int body, const char *text)
{
    memset(&s_reply, 0, sizeof(s_reply));
    s_reply.status = status;
    s_reply.length = length;
    s_reply.body = body;
    s_reply.text = text;
}
static void serve_list(void) { serve(200, sizeof(LIST) - 1, sizeof(LIST) - 1, LIST); }

/* ---- The store's task ---- */

static bool s_full, s_list_asked;
static muse_apps_entry_t s_app_asked;
bool muse_apps_store_online_list(void) { s_list_asked = !s_full; return !s_full; }
bool muse_apps_store_online_install(const muse_apps_entry_t *app) { s_app_asked = *app; return !s_full; }

static void task_turn(void)
{
    if (s_list_asked) {
        s_list_asked = false;
        muse_apps_online_done(muse_apps_online_load());
    } else {
        uint8_t *module;
        const char *code = muse_apps_online_fetch_app(s_app_asked.sha256, s_app_asked.bytes, &module);
        assert(!module == !!code);
        free(module);
        muse_apps_online_done(code);
    }
    assert(!s_open_clients);
}

static muse_apps_online_result_t load(void)
{
    muse_apps_online_reload();
    assert(muse_apps_online_busy());
    task_turn();
    assert(!muse_apps_online_busy());
    int n;
    assert(!!muse_apps_online_list(&n) == (muse_apps_online_result() == MUSE_APPS_ONLINE_OK));
    return muse_apps_online_result();
}

static muse_apps_online_result_t install(void)
{
    int n;
    muse_apps_online_install(muse_apps_online_list(&n));
    task_turn();
    assert(muse_apps_online_list(&n) && n == 1);   /* whatever came of it */
    return muse_apps_online_result();
}

int main(void)
{
    int n;
    /* The list, through GitHub's redirects. */
    serve_list();
    s_reply.redirects = 2;
    assert(load() == MUSE_APPS_ONLINE_OK && !strcmp(s_url, GITHUB "apps.json") && s_tls);
    assert(!strcmp(muse_apps_online_list(&n)->app.id, "timer") && n == 1);

    /* What keeps it from loading. */
    s_reply.redirects = 99;
    assert(load() == MUSE_APPS_ONLINE_NO_ANSWER);
    static const struct { int status; int64_t length; int body; const char *text; muse_apps_online_result_t result; } broken[] = {
        {0, 0, 0, NULL, MUSE_APPS_ONLINE_NO_ANSWER},
        {404, 9, 9, "Not Found", MUSE_APPS_ONLINE_UNAVAILABLE},
        {500, 0, 0, NULL, MUSE_APPS_ONLINE_UNAVAILABLE},
        {200, 9, 9, "not a list", MUSE_APPS_ONLINE_UNAVAILABLE},
        {200, 0, 0, NULL, MUSE_APPS_ONLINE_UNAVAILABLE},
        {200, -1, 100, LIST, MUSE_APPS_ONLINE_UNAVAILABLE},
        {200, 8193, 8193, NULL, MUSE_APPS_ONLINE_UNAVAILABLE},
        {200, sizeof(LIST) - 1, 40, LIST, MUSE_APPS_ONLINE_INTERRUPTED},
    };
    for (size_t i = 0; i < sizeof(broken) / sizeof(broken[0]); i++) {
        serve(broken[i].status, broken[i].length, broken[i].body, broken[i].text);
        assert(load() == broken[i].result);
    }
    serve_list();
    s_reply.stall_ms = 31000;   /* past the deadline after one read */
    s_reply.body = 40;
    assert(load() == MUSE_APPS_ONLINE_INTERRUPTED);
    serve_list();
    s_reply.redirects = 5;
    s_reply.hop_ms = 9000;   /* past it before the last redirect */
    assert(load() == MUSE_APPS_ONLINE_NO_ANSWER && s_client.redirects < 5);
    serve_list();
    s_wifi = false;
    assert(load() == MUSE_APPS_ONLINE_NO_WIFI);
    s_wifi = true;
    s_dma = 27 * 1024;
    assert(load() == MUSE_APPS_ONLINE_BUSY);
    s_dma = 64 * 1024;
    s_full = true;
    muse_apps_online_reload();
    assert(!muse_apps_online_busy() && muse_apps_online_result() == MUSE_APPS_ONLINE_BUSY);
    s_full = false;

    /* The Custom Update Server, over HTTP. */
    s_custom = true;
    assert(load() == MUSE_APPS_ONLINE_OK && !strcmp(s_url, "http://192.0.2.1:8080/apps.json") && !s_tls);
    s_custom = false;
    assert(load() == MUSE_APPS_ONLINE_OK);

    /* An app: the size the list gives, or it isn't that app. */
    serve(200, 2000, 2000, NULL);
    assert(install() == MUSE_APPS_ONLINE_OK && !strcmp(s_url, GITHUB SHA ".wasm"));
    serve(200, 1999, 1999, NULL);
    assert(install() == MUSE_APPS_ONLINE_DAMAGED);
    serve(404, 0, 0, NULL);
    assert(install() == MUSE_APPS_ONLINE_CHANGED);
    serve(200, 2000, 1500, NULL);
    assert(install() == MUSE_APPS_ONLINE_INTERRUPTED);
    serve(500, 0, 0, NULL);
    assert(install() == MUSE_APPS_ONLINE_UNAVAILABLE);

    /* What the installer answers. */
    static const struct { const char *code; muse_apps_online_result_t result; } codes[] = {
        {"hash_mismatch", MUSE_APPS_ONLINE_DAMAGED},   {"no_space", MUSE_APPS_ONLINE_NO_SPACE},
        {"too_many_apps", MUSE_APPS_ONLINE_TOO_MANY},  {"no_memory", MUSE_APPS_ONLINE_BUSY},
        {"storage_failed", MUSE_APPS_ONLINE_NOT_SAVED}, {"invalid_app", MUSE_APPS_ONLINE_FAILED},
        {NULL, MUSE_APPS_ONLINE_OK},
    };
    for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
        muse_apps_online_install(muse_apps_online_list(&n));
        muse_apps_online_done(codes[i].code);
        assert(muse_apps_online_result() == codes[i].result);
    }

    /* Closed while idle, then while each kind of request runs: the list goes either way. */
    muse_apps_online_close();
    assert(!muse_apps_online_list(&n) && !n);
    serve_list();
    assert(!muse_apps_online_open());
    muse_apps_online_close();
    assert(muse_apps_online_busy());
    task_turn();
    assert(!muse_apps_online_busy() && !muse_apps_online_list(&n));

    /* Opened again before an install from last time is done: it's waited for, and its list kept. */
    assert(load() == MUSE_APPS_ONLINE_OK);
    muse_apps_online_install(muse_apps_online_list(&n));
    muse_apps_online_close();
    assert(muse_apps_online_open() && muse_apps_online_busy() && !s_list_asked);
    assert(muse_apps_online_list(&n) && n == 1);
    serve(200, 2000, 2000, NULL);
    task_turn();
    assert(muse_apps_online_list(&n) && n == 1);
    muse_apps_online_close();

    /* Clawdmeter's numbers: from the owner's computer only, and what keeps them away. */
    static const char NUMBERS[] = "1 1797970427 -18000\n0 1797970400 1 37 1797991800 42 1798466400\n";
    serve(200, sizeof(NUMBERS) - 1, sizeof(NUMBERS) - 1, NUMBERS);
    s_url[0] = '\0';
    assert(usage() == GADGET_ERR_NOT_FOUND && !s_url[0]);
    s_computer = "http://192.0.2.2:4557";
    assert(usage() == sizeof(NUMBERS) - 1 && !strcmp(s_numbers, NUMBERS));
    assert(!strcmp(s_url, "http://192.0.2.2:4557/usage") && !s_tls);
    s_wifi = false;
    assert(usage() == GADGET_ERR_OFFLINE);
    s_wifi = true;
    static const struct { int status; int64_t length; int body; } absent[] = {
        {0, 0, 0}, {404, 9, 9}, {200, 0, 0}, {200, -1, 100}, {200, 1025, 1025}, {200, 100, 40},
    };
    for (size_t i = 0; i < sizeof(absent) / sizeof(absent[0]); i++) {
        serve(absent[i].status, absent[i].length, absent[i].body, NULL);
        assert(usage() == GADGET_ERR_FAILED);
    }
    serve(200, 1024, 1024, NULL);
    assert(usage() == 1024);
    printf("ok\n");
    return 0;
}
