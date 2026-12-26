/* tests/test_kept_text_settings.py: the settings that muse_settings.c reads from flash each time. */
#undef NDEBUG
#include <assert.h>
#include "muse_settings.c"

static char s_saved[3][MUSE_USAGE_SERVER_CAP + 8];
static bool s_full;

static char *saved(const char *key)
{
    static const char *const KEYS[] = {"usage_server", "swipe_left", "swipe_right"};
    for (int i = 0; i < 3; i++) {
        if (!strcmp(key, KEYS[i])) return s_saved[i];
    }
    assert(!"a key of these settings");
}
esp_err_t nvs_get_str(nvs_handle_t h, const char *key, char *v, size_t *n)
{
    (void)h;
    if (!saved(key)[0]) return ESP_FAIL;
    assert(*n > strlen(saved(key)));
    strcpy(v, saved(key));
    return ESP_OK;
}
esp_err_t nvs_set_str(nvs_handle_t h, const char *key, const char *v)
{
    (void)h;
    if (s_full) return ESP_FAIL;
    strcpy(saved(key), v);
    return ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t h, const char *key) { (void)h; saved(key)[0] = '\0'; return ESP_OK; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }

static bool opens(const char *left, const char *right)
{
    char id[2][MUSE_HOME_SWIPE_CAP];
    for (int side = 0; side < 2; side++) muse_settings_home_swipe(side, id[side]);
    return !strcmp(id[0], left) && !strcmp(id[1], right);
}

/* One thing a side, until it is turned off or its app goes. */
static void home_swipes(void)
{
    assert(opens("", ""));
    muse_settings_set_home_swipe(false, "timer");
    muse_settings_set_home_swipe(true, "timer");
    assert(opens("timer", "timer"));
    muse_settings_set_home_swipe(true, "@settings");
    assert(opens("timer", "@settings"));
    muse_settings_forget_home_swipe("music");
    assert(opens("timer", "@settings"));
    muse_settings_forget_home_swipe("timer");
    assert(opens("", "@settings"));
    muse_settings_forget_home_swipe(NULL);
    assert(opens("", ""));
    muse_settings_set_home_swipe(false, "timer");
    muse_settings_set_home_swipe(false, "");
    assert(opens("", ""));
}

static void usage_server(void)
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
}

int main(void)
{
    home_swipes();
    usage_server();
    puts("ok");
    return 0;
}
