/* tests/test_usage_address.py: the address of Clawdmeter's computer, as typed and as kept (muse_settings.c). */
#undef NDEBUG
#include <assert.h>
#include "muse_settings.c"

static char s_saved[MUSE_USAGE_SERVER_CAP + 8];
static bool s_full;

esp_err_t nvs_get_str(nvs_handle_t h, const char *key, char *v, size_t *n)
{
    (void)h;
    assert(!strcmp(key, "usage_server"));
    if (!s_saved[0]) return ESP_FAIL;
    assert(*n > strlen(s_saved));
    strcpy(v, s_saved);
    return ESP_OK;
}
esp_err_t nvs_set_str(nvs_handle_t h, const char *key, const char *v)
{
    (void)h;
    assert(!strcmp(key, "usage_server"));
    if (s_full) return ESP_FAIL;
    strcpy(s_saved, v);
    return ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t h, const char *key) { (void)h, (void)key; s_saved[0] = '\0'; return ESP_OK; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }

int main(void)
{
    static const char *const kept[][2] = {
        {"100.64.0.1", "http://100.64.0.1:4557"},
        {"desk.lan", "http://desk.lan:4557"},
        {"desk.lan:80", "http://desk.lan:80"},
        {"http://desk.lan:4557/", "http://desk.lan:4557"},
        {"https://usage.example.com", "https://usage.example.com"},
    };
    char out[MUSE_USAGE_SERVER_CAP];
    assert(!muse_settings_usage_server(out));
    for (size_t i = 0; i < sizeof(kept) / sizeof(kept[0]); i++) {
        assert(muse_settings_set_usage_server(kept[i][0]));
        assert(muse_settings_usage_server(out) && !strcmp(out, kept[i][1]));
    }
    char longest[MUSE_USAGE_SERVER_CAP + 1];
    memset(longest, 'a', sizeof(longest) - 1);
    longest[sizeof(longest) - 1] = '\0';
    const char *const refused[] = {"my computer", ":4557", "/usage", "http://", "ftp://desk.lan", "me@desk.lan", longest};
    for (size_t i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        assert(!muse_settings_set_usage_server(refused[i]));
    }
    s_full = true;
    assert(!muse_settings_set_usage_server("100.64.0.1"));
    assert(muse_settings_usage_server(out) && !strcmp(out, "https://usage.example.com"));   /* still the last good one */
    assert(muse_settings_set_usage_server("") && !muse_settings_usage_server(out));
    puts("ok");
    return 0;
}
