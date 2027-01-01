/* Deterministic device services for the 480 px Settings layout tests. */
#include "muse_flashlight.h"
#include "muse_home.h"
#include "muse_keep.h"
#include "muse_music.h"
#include "muse_quick_ui.h"
#include "muse_standby.h"
#include "muse_ui_query.h"
#include "src/misc/lv_event_private.h"   /* what an event callback listens to */

#include "muse_motion.h"

/* The charm's motion sensor, lying flat. */
bool muse_settings_rotation_auto(void) { return true; }
void muse_settings_set_rotation_auto(bool on) { (void)on; }
bool muse_ui_set_rotation_live(int quarter_turns) { (void)quarter_turns; return true; }
bool muse_settings_lift_wake(void) { return true; }
void muse_settings_set_lift_wake(bool on) { (void)on; }
bool muse_settings_tap_wake(void) { return false; }
void muse_settings_set_tap_wake(bool on) { (void)on; }
bool muse_settings_face_down_quiet(void) { return true; }
void muse_settings_set_face_down_quiet(bool on) { (void)on; }
void muse_motion_calibrate(bool reset) { (void)reset; }
const char *muse_motion_calibration_status(void) { return ""; }
bool muse_motion_active(void) { return true; }
bool muse_motion_tilt(int turn, muse_motion_sample_t *out) { (void)turn; *out = (muse_motion_sample_t){ .z = 1000 }; return true; }
bool muse_motion_quiet(void) { return false; }

static bool started;
/* An enterprise network whose server's certificate waits for the person. */
static bool untrusted, trusted;
bool muse_wifi_untrusted(muse_wifi_cert_t *out)
{
    *out = (muse_wifi_cert_t){.ssid="Home Enterprise", .server="radius.home.example.com", .issuer="Home Root CA",
        .year=2028, .month=3, .day=3, .ca=true,
        .sha256="3F9A11C25B7E04D86AE1935C2F70B84DE6129C5A83D7410FBB26E95807CA31F4"};
    return untrusted;
}
void muse_wifi_trust(const muse_wifi_cert_t *shown) { trusted = !strcmp(shown->issuer, "Home Root CA"); untrusted = false; }
void muse_wifi_sign_in(const char *ssid, const char *username, const char *pass)
{
    assert(!strcmp(ssid, "Home Enterprise") && !strcmp(username, "ana") && !strcmp(pass, "secret"));
    untrusted = true;
}
static charm_status_t update = {.version="1.1.0", .bytes=3500000, .percent=42};
void charm_status(charm_status_t *out) { *out = update; }
bool charm_busy(void) { return update.phase == CHARM_WRITING; }
static int erased;
bool charm_start(charm_action_t action) { assert(action == CHARM_ERASE); erased++; return true; }
void charm_forget_offer(void) {}
const char *charm_server(void) { return "http://192.0.2.1:8080"; }
bool charm_server_enabled(void) { return true; }
bool charm_set_server(bool on, const char *url) { (void)on; (void)url; abort(); }
void muse_settings_device_name(char out[MUSE_DEVICE_NAME_MAX + 1]) { *out = 0; }
void muse_settings_set_device_name(const char *name) { (void)name; abort(); }
size_t muse_sim_strlcat(char *dst, const char *src, size_t size)
{
    size_t n = strnlen(dst, size);
    return n + muse_sim_strlcpy(dst + n, src, size - n);
}
static char computer[MUSE_USAGE_SERVER_CAP];
bool muse_settings_usage_server(char out[MUSE_USAGE_SERVER_CAP]) { strcpy(out, computer); return *computer; }
bool muse_settings_set_usage_server(const char *address) { strcpy(computer, address); return true; }
static bool battery_percent = true, battery_protect, saver;
bool muse_settings_battery_protect(void) { return battery_protect; }
void muse_settings_set_battery_protect(bool on) { battery_protect = on; }
static bool bluetooth = true;
bool muse_settings_bluetooth_on(void) { return bluetooth; }
void muse_settings_set_bluetooth_on(bool on) { bluetooth = on; }
bool muse_ble_setup_window_open(void) { return false; }
bool muse_settings_ble_asleep(void) { return true; }
void muse_settings_set_ble_asleep(bool on) { (void)on; }
bool muse_settings_wifi_asleep(void) { return false; }
void muse_settings_set_wifi_asleep(bool on) { (void)on; }
static int history_kb = 64;
int muse_settings_history_kb(void) { return history_kb; }
void muse_settings_set_history_kb(int kb) { (void)kb; }
bool muse_settings_history_card(void) { return false; }
void muse_settings_set_history_card(bool on) { (void)on; }
bool muse_settings_fast_screen(void) { return true; }
void muse_settings_set_fast_screen(bool on) { (void)on; }
void muse_history_save_now(int wait_ms) { (void)wait_ms; }
muse_history_saved_t muse_history_save_result(void) { return MUSE_HISTORY_NOT_SAVED; }
void muse_ui_power_menu_show(void) { abort(); }
void muse_input_nap_now(const char *why) { (void)why; }
static bool protected;   /* what the charger was told */
static esp_err_t fake_protect_battery(bool on) { protected = on; return ESP_OK; }
bool muse_battery_saver(void) { return saver; }
void muse_battery_set_saver(bool on) { saver = on; }
/* Quick Settings' own actions, and the names this LVGL is built without. */
void lv_obj_set_name_static(lv_obj_t *obj, const char *name) { (void)obj; (void)name; }
bool muse_passcode_on(void);
void muse_ui_open_settings(void) { abort(); }
void muse_passcode_lock_now(void) { abort(); }
bool muse_settings_battery_percent(void) { return battery_percent; }
void muse_settings_set_battery_percent(bool on) { battery_percent = on; }
bool muse_passcode_trusted(void) { return false; }
static bool on_tailnet;   /* a Tailscale scene, whose mark is in the bar */
lv_obj_t *real_status_bar_create(lv_obj_t *parent, int mid, int clock_w, bool muted);
lv_obj_t *muse_status_bar_create(lv_obj_t *parent, int mid, int clock_w, bool muted)
{
    if (power_now.battery_pct >= 0 || on_tailnet) return real_status_bar_create(parent, mid, clock_w, muted);
    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_set_hidden(bar, true);
    (void)mid;
    return bar;
}
/* Activity Monitor: readings 2 s apart, and none for the CPU before the second. */
bool muse_battery_cpu_us(int64_t *at_us, int64_t busy_us[2])
{
    static int64_t reads;
    reads++;
    *at_us = 2000000 * reads;
    busy_us[0] = 620000 * reads;
    busy_us[1] = 300000 * reads;
    return true;
}
const char *muse_app_view_last(size_t *peak) { *peak = 108 * 1024; return started ? "Pomodoro" : NULL; }
void muse_app_view_storage(size_t *used, size_t *total)
{
    *used = started ? 16 * 1024 : 0;
    *total = started ? 2048 * 1024 : 0;
}
static int sensors;   /* installed: one while the page is open */
esp_err_t temperature_sensor_install(const temperature_sensor_config_t *config, temperature_sensor_handle_t *sensor)
{
    (void)config;
    if (!started) return ESP_FAIL;
    assert(!sensors++);
    *sensor = (temperature_sensor_handle_t)&sensors;
    return ESP_OK;
}
esp_err_t temperature_sensor_enable(temperature_sensor_handle_t sensor) { (void)sensor; return ESP_OK; }
esp_err_t temperature_sensor_get_celsius(temperature_sensor_handle_t sensor, float *celsius)
{
    assert(sensor && sensors);
    *celsius = 48.4f;
    return ESP_OK;
}
esp_err_t temperature_sensor_disable(temperature_sensor_handle_t sensor) { (void)sensor; return ESP_OK; }
esp_err_t temperature_sensor_uninstall(temperature_sensor_handle_t sensor) { (void)sensor; sensors--; return ESP_OK; }
/* The home screen: idle, and nobody touches Muse. */
uint32_t muse_state_caption_writes(void) { return 0; }
bool muse_state_caption(char *out, size_t n, uint32_t *version) { (void)out; (void)n; (void)version; return false; }
void muse_state_caption_shown(void) {}
muse_mode_t muse_state_mode(float *secs) { (void)secs; return MUSE_MODE_IDLE; }
bool muse_link_token_stored(void) { return true; }
void muse_state_make_happy(void) { abort(); }
void muse_state_set_caption(const char *fmt, ...) { (void)fmt; abort(); }
bool muse_touch_real(void) { abort(); }
bool muse_ui_touch_swiped(void) { abort(); }
void muse_input_note_touch_tap(void) { abort(); }
void muse_input_press(muse_press_t src) { (void)src; abort(); }
bool muse_input_talk_ok(bool real) { (void)real; abort(); }
void muse_input_touch_talk(bool pressed) { (void)pressed; abort(); }
#if CONFIG_MUSE_GADGET_BLE_LIVE_CALL
bool muse_call_controls_at(int x, int y) { (void)x; (void)y; abort(); }
void muse_call_end_touch(const char *why, int x, int y, uint32_t ms) { (void)why; (void)x; (void)y; (void)ms; abort(); }
void muse_call_start_touch(const char *why, int x, int y, uint32_t ms) { (void)why; (void)x; (void)y; (void)ms; abort(); }
#endif
static const char *opened = "";
bool muse_app_view_home(const char *app, bool from_left) { (void)from_left; opened = app ? app : ""; return true; }
static muse_keep_t kept = {.app="pomodoro", .name="Pomodoro", .text="Focus Done", .kind=MUSE_KEEP_COUNTDOWN};
static int kept_ms = 753001;
bool muse_keep_first(muse_keep_t *out) { *out = kept; return kept.kind != MUSE_KEEP_NONE; }
int32_t muse_keep_ms(const muse_keep_t *k) { (void)k; return kept_ms; }
static const char *song;
bool muse_music_song(char *title, size_t cap) { if (song) snprintf(title, cap, "%s", song); return song; }
#include "muse_app_view.h"
#include "muse_battery_usage.h"
static struct tm clock_now = {.tm_hour=9, .tm_min=41};
static int live_speech_gain = -1;
void muse_spk_dsp_set_gain(int db) { live_speech_gain = db; }
static int speech_gain = 9;
int muse_settings_speech_gain(void) { return speech_gain; }
void muse_settings_set_speech_gain(int db) { speech_gain = db; }

/* What the Battery page shows: a night, a charge, a morning with some games, and the week before. */
static muse_usage_t battery_usage;
void muse_battery_usage_read(muse_usage_t *out) { *out = battery_usage; }
bool muse_app_view_title(const char *id, char out[MUSE_APP_TITLE_MAX])
{
    static const char *const APPS[][2] = { { "doom", "Doom" }, { "worldclock", "World Clock" }, { "music", "Music" } };
    for (int i = 0; i < 3; i++) if (!strcmp(id, APPS[i][0])) return strcpy(out, APPS[i][1]), true;
    return false;
}
static void use_battery(void)
{
    static const uint8_t WEEK[] = { 92, 118, 86, 0, 110, 106 };
    static const struct { const char *id; int minutes, share; } USERS[] = {
        { MUSE_USAGE_ASLEEP, 431, 5200 }, { "doom", 41, 14100 }, { MUSE_USAGE_MUSE, 12, 4400 }, { "worldclock", 2, 700 }, { MUSE_USAGE_HOME, 19, 5900 },
        { "music", 75, 7600 }, { "gone-app", 3, 900 }, { "alarm", 1, 200 } };
    battery_usage = (muse_usage_t){ .version = MUSE_USAGE_VERSION, .low = 64, .charged_to = 91, .charged_at = (uint32_t)time(NULL) - 43 * 60,
                                    .half = (uint32_t)time(NULL) / 1800, .day = 20813 };
    for (int i = 0; i < MUSE_USAGE_HALVES; i++) {
        int level = i < 9 ? 70 - i * 4 : i < 27 ? 38 - (i - 9) / 4 : i < 38 ? 34 + (i - 27) * 5 : 91 - (i - 38) * 3;
        battery_usage.level[(battery_usage.half + 1 + i) % MUSE_USAGE_HALVES] = i == 12 || i == 13 ? 0 : (uint8_t)((level + 1) | (i >= 27 && i < 38 ? 0x80 : 0));
    }
    for (int day = 0; day < 6; day++) for (int h = 0; h < 24; h++)
        battery_usage.used[(20813 + 1 + day) % MUSE_USAGE_DAYS][h] = (uint8_t)(WEEK[day] * (h + 1) / 24 - WEEK[day] * h / 24);
    for (int h = 0; h < 9; h++) battery_usage.used[20813 % MUSE_USAGE_DAYS][h] = h < 7 ? 1 : 16;
    for (size_t i = 0; i < sizeof(USERS) / sizeof(USERS[0]); i++) {
        strcpy(battery_usage.users[i].id, USERS[i].id);
        battery_usage.users[i].ms = (uint32_t)USERS[i].minutes * 60000;
        battery_usage.users[i].share = (uint32_t)USERS[i].share;
    }
}
static int64_t clock_minute;
static bool clock_24h = true;
bool muse_clock_local(struct tm *out) { *out = clock_now; return true; }
bool muse_clock_24h(void) { return clock_24h; }
static int standby = MUSE_STANDBY_CHARGING;
int muse_settings_standby(void) { return standby; }
void muse_settings_set_standby(int when) { standby = when; }
static int standby_brightness = 10;
int muse_settings_standby_brightness(void) { return standby_brightness; }
void muse_settings_set_standby_brightness(int pct) { standby_brightness = pct; }
static bool standby_red = true;
bool muse_settings_standby_red(void) { return standby_red; }
void muse_settings_set_standby_red(bool on) { standby_red = on; }
static bool reduce_motion;
bool muse_settings_reduce_motion(void) { return reduce_motion; }
void muse_settings_set_reduce_motion(bool on) { reduce_motion = on; }
bool muse_clock_automatic(void) { return true; }
bool muse_clock_auto_zone(void) { return true; }
bool muse_clock_zone_from_phone(void) { return false; }
int muse_clock_zone(void) { return 0; }
int64_t muse_clock_synced_at(void) { return 0; }
muse_clock_sync_t muse_clock_sync_from(void) { return 0; }
bool muse_clock_local_at(int64_t t, struct tm *out) { (void)t; return muse_clock_local(out); }
void muse_clock_get(int64_t *t, int16_t *offset, uint8_t *flags) { *t = clock_minute * 60000; *offset = 0; *flags = 0; }
void muse_clock_set_24h(bool on) { (void)on; abort(); }
void muse_clock_set_automatic(bool on) { (void)on; abort(); }
void muse_clock_set_auto_zone(bool on) { (void)on; abort(); }
void muse_clock_set_zone(int zone) { (void)zone; abort(); }
void muse_clock_set_local(const struct tm *t) { (void)t; abort(); }
void muse_clock_set_sync_from(muse_clock_sync_t from) { (void)from; abort(); }

static muse_tailnet_status_t tailnet = { .status = "Off" };
void muse_tailnet_status(muse_tailnet_status_t *out) { *out = tailnet; }
bool muse_tailnet_entry(muse_tailnet_list_t list, int index, char name[MUSE_TAILNET_TEXT], char value[MUSE_TAILNET_TEXT])
{
    static const char *const entries[][5][2] = {
        [MUSE_TAILNET_DEVICES] = {{"nas", "100.64.10.2\nDirect connection, 21 ms"}, {"office-router", "100.64.10.7\nThrough Ashburn, 48 ms"},
                                  {"phone", "100.64.10.3\nOnline"}, {"living-room-media-center-tv", "100.101.102.103\nOffline"}},
        [MUSE_TAILNET_NETWORKS] = {{"192.168.100.0/24", "office-router"}, {"10.20.0.0/16", "nas\nOffline"}},
        [MUSE_TAILNET_DOMAINS] = {{"corp.example.com", "10.30.0.10\n10.30.0.11"}, {"lab.example.com", "No usable server"}},
    };
    if (index >= 5 || !entries[list][index][0]) return false;
    strlcpy(name, entries[list][index][0], MUSE_TAILNET_TEXT);
    strlcpy(value, entries[list][index][1], MUSE_TAILNET_TEXT);
    return true;
}
void muse_tailnet_enable(bool enabled) { tailnet.enabled = enabled; }
void muse_tailnet_login_url(char url[256])
{
    if (tailnet.needs_login) snprintf(url, 256, "https://example.com/simulator/%u", tailnet.login_generation);
    else url[0] = 0;
}
void muse_tailnet_forget(void) { tailnet = (muse_tailnet_status_t){ .status = "Off" }; }

static bool pairing;
void muse_wireless_pair(void) { pairing = true; }
void muse_wireless_forget(void) { pairing = false; }
void muse_wireless_note(char *out, size_t len, char pin[8])
{
    strlcpy(out, pairing ? "On your computer, run\namulet pair 192.168.1.20" :
            "Connect to Wi-Fi. Pair only with a computer you trust to control this charm.", len);
    strlcpy(pin, pairing ? "012 345" : "", 8);
}
static const char *next_alarm = "07:00";
bool muse_ui_next_alarm(char *out, size_t n) { if (next_alarm) strlcpy(out, next_alarm, n); return next_alarm; }
static int charge_ma = 200;
static int fake_charge_ma(void) { return charge_ma; }
static esp_err_t fake_set_charge_ma(int ma) { charge_ma = ma; return ESP_OK; }

static void saver_off(void) { saver = false; }
static bool alert_shown(void) { return lv_obj_get_child_count(lv_layer_top()) != 0; }

/* The passcode's screens, over everything (muse_passcode_ui.c). */
static int64_t wait_ms;
int64_t muse_passcode_wait_left_ms(void) { return wait_ms; }
muse_pass_result_t muse_passcode_check(const char *digits)
{
    assert(guest && !memcmp(digits, "1234", 4));
    guest = false;
    return MUSE_PASS_RIGHT;
}
bool muse_passcode_set(const char *digits) { (void)digits; abort(); }
void muse_passcode_turn_off(void) { abort(); }
int muse_passcode_take_keypad_request(void) { return 0; }
void muse_ui_cards_changed(void) {}
bool muse_touch_tap_obj(lv_obj_t *obj, int ms, muse_touch_gesture_t *g)
{
    (void)ms; (void)g;
    lv_obj_send_event(obj, LV_EVENT_CLICKED, NULL);
    return true;
}
void real_passcode_ui_flow(muse_pass_flow_t flow, void (*done)(bool changed));

static void run_ms(int ms)
{
    for (int i = 0; i < ms; i += 10) {
        lv_tick_inc(10);
        lv_timer_handler();
    }
}

/* What erases the charm: a tap or a short hold does nothing, 3 s do it, once. */
static void check_hold(lv_obj_t *label, int *done)
{
    assert(label);
    lv_area_t a;
    lv_obj_update_layout(label);
    lv_obj_get_coords(lv_obj_get_parent(label), &a);
    assert(a.y1 >= 0 && a.y2 < 480);
    lv_indev_t *finger = lv_indev_create();
    lv_indev_set_type(finger, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(finger, touch_read);
    touch_at = (lv_point_t){ (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2 };
    static const int HOLDS[] = { 100, 2800, 3600 };
    int before = *done;
    touching = true;
    run_ms(500);
    touch_at.y -= 80;   /* it slides off: that's no hold */
    run_ms(3600);
    assert(*done == before && !strcmp(lv_label_get_text(label), "Hold to Erase (3 s)"));
    touching = false;
    run_ms(100);
    touch_at.y += 80;
    for (int i = 0; i < 3; i++) {
        touching = true;
        run_ms(HOLDS[i]);
        assert(*done == before + (i == 2));
        if (i == 1) assert(!strcmp(lv_label_get_text(label), "Keep holding (1)"));
        touching = false;
        run_ms(100);
        assert(*done == before + (i == 2));
        if (i < 2) assert(!strcmp(lv_label_get_text(label), "Hold to Erase (3 s)"));
    }
    lv_indev_delete(finger);
}

/* "End Guest Mode": the right code ends it and nothing else (the fake passcode can't be turned off), and a screen that sleeps
 * ends nothing. */
static void check_guest_keypad(void)
{
    lv_indev_t *finger = lv_indev_create();
    lv_indev_set_type(finger, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(finger, touch_read);
    lv_obj_update_layout(lv_layer_top());
    for (const char *key = "1234"; *key; key++) {
        muse_touch_gesture_t at;
        assert(muse_passcode_ui_bench_point((char[]){ *key, 0 }, &at));
        touch_at = (lv_point_t){ at.x1, at.y1 };
        touching = true;
        run_ms(60);
        touching = false;
        run_ms(60);
    }
    run_ms(300);
    assert(!guest && pass_on && !muse_passcode_ui_covering());
    assert(lv_obj_is_visible(find_label(lv_layer_top(), "Guest Mode off")));
    run_ms(2000);   /* the toast goes */
    lv_indev_delete(finger);
    guest = true;
    real_passcode_ui_flow(MUSE_PASS_FLOW_GUEST, NULL);
    muse_passcode_ui_screen_off();
    assert(guest && !muse_passcode_ui_covering());
    real_passcode_ui_flow(MUSE_PASS_FLOW_GUEST, NULL);
}

static void show_guest_passcode(bool wait)
{
    pass_on = guest = true;
    if (wait) wait_ms = 29000;
    real_passcode_ui_flow(MUSE_PASS_FLOW_GUEST, NULL);
    if (!wait) {
        check_guest_keypad();
        return;
    }
    assert(!find_label(lv_layer_top(), "Forgot Passcode"));   /* it erases the charm */
    lv_obj_send_event(lv_obj_get_parent(find_label(lv_layer_top(), "Close")), LV_EVENT_CLICKED, NULL);
    assert(guest && !muse_passcode_ui_covering());
    real_passcode_ui_flow(MUSE_PASS_FLOW_GUEST, NULL);
}

static void show_passcode(const char *scenario)
{
    lv_obj_set_hidden(s_home, true);
    muse_passcode_ui_build();
    if (!strncmp(scenario, "passcode-guest", 14)) {
        show_guest_passcode(!strcmp(scenario, "passcode-guest-wait"));
        return;
    }
    if (strcmp(scenario, "passcode")) wait_ms = 29000;
    real_passcode_ui_flow(strcmp(scenario, "passcode-choose") ? MUSE_PASS_FLOW_OFF : MUSE_PASS_FLOW_SETUP, NULL);
    if (strcmp(scenario, "passcode-forgot")) return;
    muse_touch_gesture_t at;
    assert(muse_passcode_ui_bench_point("forgot", &at));
    check_hold(find_label(lv_layer_top(), "Hold to Erase (3 s)"), &pairing_resets);
    assert(find_label(lv_layer_top(), "Resetting..."));
    assert(pairing_resets == 1);
    lv_obj_send_event(lv_obj_get_parent(find_label(lv_layer_top(), "Cancel")), LV_EVENT_CLICKED, NULL);
    assert(muse_passcode_ui_bench_point("forgot", &at));   /* shown again for the snapshot */
}

/* Every page of Settings. */
static const struct { const char *name; const page_t *page; } PAGES[] = {
    { "wifi", &WIFI }, { "saved", &SAVED_NETWORKS }, { "advanced", &WIFI_ADVANCED }, { "account", &ACCOUNT },
    { "muse", &MUSE }, { "bluetooth", &BLE }, { "sound", &SOUND }, { "microphone", &MIC }, { "timeout", &TIMEOUT },
    { "rotation", &ROTATION }, { "passcode", &PASS },
    { "passcode-lock", &PASS_LOCK }, { "usage", &USAGE }, { "tests", &TESTS }, { "talk", &TALK },
    { "about", &ABOUT }, { "system", &SYSTEM }, { "datetime", &DATE_TIME }, { "syncfrom", &SYNC_FROM },
    { "timezone", &ZONES }, { "cities", &REGION }, { "date", &PICK_DATE }, { "time", &PICK_TIME }, { "reset", &RESET_OPTIONS },
    { "homescreen", &FACE }, { "display", &SLEEP }, { "standby", &STANDBY }, { "gestures", &GESTURES }, { "character", &CHARACTER }, { "motion", &CALIBRATION },
    { "battery", &BATTERY }, { "charging", &CHARGING }, { "developer", &DEV }, { "history", &HISTORY }, { "update", &UPDATE },
    { "tailscale", &TAILNET }, { "activity", &ACTIVITY },
};

static int character = 1, character_count = 3;
bool muse_character_name(int index, char *name)
{
    static const char *const names[] = { "Jolly", "Beaver", "Tonberry" };
    if (index < character_count) strcpy(name, names[index]);
    return index < character_count;
}
int muse_character_shown(void) { return character; }
void muse_character_select(int index) { character = index; }
bool muse_character_chosen(char *name) { return character && muse_character_name(character, name); }
void muse_character_remove(void)
{
    character_count--;
    character = 0;
}

/* A page of Settings by its name, with a "+" for its foot, or "+N" for N px down. */
static void open_named_page(const char *name)
{
    size_t n = strcspn(name, "+");
    for (size_t i = 0; i < sizeof(PAGES) / sizeof(PAGES[0]); i++) {
        if (strlen(PAGES[i].name) != n || strncmp(PAGES[i].name, name, n)) continue;
        const page_t *path[4];
        int depth = 0;
        for (const page_t *p = PAGES[i].page; p; p = p->parent) path[depth++] = p;
        while (depth) open_page(path[--depth]);   /* as a person gets there: a page's tick fills in the ones above too */
        muse_settings_ui_tick(true);
        if (name[n]) {
            lv_obj_t *list = lv_obj_get_child(s_current, 0);
            lv_obj_update_layout(list);
            lv_obj_scroll_to_y(list, name[n + 1] ? atoi(name + n + 1) : LV_COORD_MAX, LV_ANIM_OFF);
        }
        return;
    }
    abort();
}

static bool tappable(lv_obj_t *o)
{
    for (uint32_t i = 0; i < lv_obj_get_event_count(o); i++) {
        lv_event_code_t code = lv_obj_get_event_dsc(o, i)->filter;
        if (code == LV_EVENT_ALL || code == LV_EVENT_CLICKED || code == LV_EVENT_SHORT_CLICKED || code == LV_EVENT_PRESSED) return true;
    }
    return false;
}

static bool centered(lv_obj_t *button)
{
    lv_obj_t *l = lv_obj_get_child(button, -1);
    while (!lv_obj_check_type(l, &lv_label_class) && lv_obj_get_child_count(l)) l = lv_obj_get_child(l, 0);
    return lv_obj_get_style_text_align(l, 0) == LV_TEXT_ALIGN_CENTER;
}

/* The lists' rules (the amulet-dev skill, "Lists"): what looks like a button is one, and a group's labels all start at the left
 * or are all centred. */
static void check_list(lv_obj_t *list, const char *page_name)
{
    int group = 0;   /* 1: at the left, 2: centred */
    for (uint32_t i = 0; i < lv_obj_get_child_count(list); i++) {
        lv_obj_t *o = lv_obj_get_child(list, i);
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) continue;
        bool pill = lv_obj_get_style_bg_opa(o, 0) == LV_OPA_COVER && lv_obj_get_style_radius(o, 0) == muse_charm_px(26);
        if (!pill && lv_obj_get_style_flex_flow(o, 0) == LV_FLEX_FLOW_COLUMN && lv_obj_get_style_pad_left(o, 0) == 0) check_list(o, page_name);
        if (!pill || lv_obj_get_style_margin_top(o, 0)) group = 0;
        if (!pill || !lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) continue;   /* a slider's: - and + are its buttons */
        lv_obj_t *first = o;
        while (lv_obj_get_child_count(first)) first = lv_obj_get_child(first, 0);
        const char *text = lv_obj_check_type(first, &lv_label_class) ? lv_label_get_text(first) : "";
        if (!tappable(o)) {
            fprintf(stderr, "%s: \"%s\" looks like a button and does nothing\n", page_name, text);
            abort();
        }
        int is = centered(o) ? 2 : 1;
        if (group && group != is) {
            fprintf(stderr, "%s: \"%s\" isn't aligned with the buttons above it\n", page_name, text);
            abort();
        }
        group = is;
    }
}

static void check_every_list(void)
{
    history_kb = 0;
    open_page(&HISTORY);
    assert(lv_obj_has_flag(s_history_note, LV_OBJ_FLAG_HIDDEN));   /* it's about a switch that isn't there */
    muse_settings_ui_go_home();
    history_kb = 64;
    wifi_place = true;
    for (size_t i = 0; i < sizeof(PAGES) / sizeof(PAGES[0]); i++) {
        open_named_page(PAGES[i].name);
        check_list(lv_obj_get_child(s_current, 0), PAGES[i].name);
        if (s_current == s_character) {
            assert(find_label(s_current, "Remove Beaver"));
            lv_obj_send_event(lv_obj_get_parent(find_label(s_current, "Tonberry")), LV_EVENT_CLICKED, NULL);
            muse_settings_ui_tick(true);
            assert(character == 2 && !find_label(s_current, "Remove Beaver"));
            lv_obj_send_event(lv_obj_get_parent(find_label(s_current, "Remove Tonberry")), LV_EVENT_CLICKED, NULL);
            assert(find_label(s_current, "Remove Avatar?") && character_count == 3);
            lv_obj_send_event(lv_obj_get_parent(find_label(s_current, "Remove")), LV_EVENT_CLICKED, NULL);
            muse_settings_ui_tick(true);
            assert(!find_label(s_current, "Tonberry") && !find_label(s_current, "Remove Beaver"));   /* Jolly stays */
            character = 1;
            character_count = 3;
        }
        muse_settings_ui_go_home();
    }
    wifi_place = false;
}

/* A guest sees Settings, but opens nothing that could harm the charm and does nothing that lasts. */
static void check_guest(void)
{
    static const page_t *const CLOSED[] = { &PASS, &DEV, &CHARGING, &ACCOUNT, &RESET_OPTIONS, &LOGIN };
    static void (*const ACTIONS[])(lv_event_t *e) = {
        on_wifi_other, ask_forget_phones, on_link_reset, confirm_sign_out, confirm_update, confirm_switch,
    };
    charm_status_t before = update;
    update.phase = CHARM_AVAILABLE;
    strcpy(update.other, "1.0.0");
    wifi_place = guest = true;
    blocked = 0;
    int refused = 0;
    for (size_t i = 0; i < sizeof(CLOSED) / sizeof(CLOSED[0]); i++) {
        open_page(CLOSED[i]);
        assert(s_current == s_home && blocked == ++refused);
    }
    open_page(&WIFI);
    lv_obj_t *wifi = s_current;
    open_network("Home");
    assert(s_current == wifi && blocked == ++refused);
    pick_network("Home");
    assert(s_current == wifi && blocked == ++refused);
    for (size_t i = 0; i < sizeof(ACTIONS) / sizeof(ACTIONS[0]); i++) {
        ACTIONS[i](NULL);
        assert(s_current == wifi && blocked == ++refused);
    }
    muse_settings_ui_go_home();
    open_page(&ABOUT);
    for (int tap = 0; tap < DEV_TAPS; tap++) on_about_fw(NULL);
    assert(blocked == ++refused);   /* and Developer's setting, whose fake aborts, wasn't touched */
    muse_settings_ui_go_home();
    for (size_t i = 0; i < sizeof(PAGES) / sizeof(PAGES[0]); i++) {
        bool closed = false;
        for (const page_t *p = PAGES[i].page; p; p = p->parent) {
            for (size_t j = 0; j < sizeof(CLOSED) / sizeof(CLOSED[0]); j++) closed |= p == CLOSED[j];
        }
        if (closed) continue;
        open_named_page(PAGES[i].name);
        assert(s_current == *PAGES[i].page->obj && blocked == refused);
        muse_settings_ui_go_home();
    }
    wifi_place = guest = false;
    update = before;
}

/* A day on the charger, as an OLED sees it: few pixels lit at a time, and none for long. */
static void check_flashlight(void)
{
    static const char SOS[] = "101010111011101110101010000000";
    lv_obj_t *light = lv_obj_get_child(lv_layer_top(), -1), *hint = lv_obj_get_child(light, 0);
    static const int TAPS[] = { 100, 10, 50 };
    for (int i = 0; i < 3; i++) {
        lv_obj_send_event(light, LV_EVENT_CLICKED, NULL);
        assert(muse_flashlight_percent() == TAPS[i]);
    }
    run_ms(1700);
    assert(!lv_obj_is_hidden(hint));
    run_ms(500);
    assert(lv_obj_is_hidden(hint));   /* nothing stands still on the light */
    muse_flashlight_next();
    assert(muse_flashlight_percent() == 10 && !lv_obj_is_hidden(hint));
    run_ms(111000);
    assert(muse_flashlight_percent() == 2);   /* the warning */
    lv_obj_send_event(light, LV_EVENT_CLICKED, NULL);
    assert(muse_flashlight_percent() == 10);
    muse_flashlight_next();
    assert(muse_flashlight_percent() == 100);
    run_ms(1900);
    assert(lv_color_brightness(lv_obj_get_style_bg_color(light, 0)) > 0 && !lv_obj_is_hidden(hint));   /* it flashes after the hint */
    run_ms(200);
    for (int i = 0; i < 60; i++, run_ms(200)) {
        assert((lv_color_brightness(lv_obj_get_style_bg_color(light, 0)) > 0) == (SOS[i % 30] == '1'));
    }
    run_ms(570000);
    assert(muse_flashlight_percent() == 100);   /* SOS stays on for longer */
    lv_tick_inc(20000);   /* one late turn */
    run_ms(100);
    assert(!muse_flashlight_percent() && !lv_obj_get_child_count(lv_layer_top()));
    muse_flashlight_open();
}

static void check_standby_day(lv_display_t *display)
{
    enum { DAY = 24 * 60 };
    static uint16_t lit[480 * 480];
    uint32_t most = 0, longest = 0;
    int widest = 0;
    lv_obj_t *block = lv_obj_get_child(lv_obj_get_child(lv_screen_active(), -1), 0);
    for (int minute = 0; minute < DAY; minute++, clock_minute++) {
        clock_now.tm_hour = minute / 60;
        clock_now.tm_min = minute % 60;
        muse_standby_tick();
        widest = LV_MAX(widest, lv_obj_get_width(block));
        lv_refr_now(display);
        uint32_t now = 0;
        for (int i = 0; i < 480 * 480; i++) {
            if (!s_frame[i]) continue;
            now++;
            if (++lit[i] > longest) longest = lit[i];
        }
        assert(now);
        if (now > most) most = now;
    }
    fprintf(stderr, "standby: %.1f%% of the pixels at most, one of them %.1f%% of the day, %d px wide\n", most * 100.0 / (480 * 480),
           longest * 100.0 / DAY, widest);
    assert(most * 100 <= 480 * 480 * 15 && longest * 2 <= DAY);   /* Wear OS allows 15 % of an always-on screen */
    assert(widest <= 480 - 2 * 32 - 40);   /* room to move */
}

/* ---- Wi-Fi: picking a network ---- */

static net_row_t *net(const char *ssid)
{
    for (int i = 0; i < s_net_n; i++) if (!strcmp(net_name(s_nets[i].net), ssid)) return &s_nets[i];
    return NULL;
}

static bool net_says(const char *ssid, const char *text) { return net(ssid) && !strcmp(lv_label_get_text(net(ssid)->text), text); }
static int net_y(const char *ssid) { lv_obj_update_layout(s_tile); return lv_obj_get_y(net(ssid)->card); }

static void net_tap(const char *ssid, lv_event_code_t code)
{
    saved_ssid[0] = '\0';
    strcpy(saved_pass, "?");
    lv_obj_send_event(net(ssid)->card, code, NULL);
}

static void wifi_becomes(muse_wifi_state_t state, const char *ssid, const char *joining, const char *failed, const char *why)
{
    wifi_state = state;
    strcpy(wifi_now.ssid, ssid);
    strcpy(wifi_now.joining, joining);
    strcpy(wifi_now.failed, failed);
    strcpy(wifi_now.why, why);
    wifi_now.refused = !strcmp(why, "Wrong password");
    muse_settings_ui_tick(true);
}

static void type_password(const char *password)
{
    assert(s_current == s_text && lv_textarea_get_password_mode(s_text_ta));
    lv_textarea_set_text(s_text_ta, password);
    lv_obj_send_event(s_text_kb, LV_EVENT_READY, NULL);
}

static void open_wifi(void)
{
    wifi_place = true;
    strcpy(wifi_now.ssid, "Home");
    strcpy(wifi_now.ip, "192.168.1.24");
    open_page(&WIFI);
    muse_settings_ui_tick(true);   /* the scan it started is in */
    assert(!s_searching && s_net_n == 6 && net_says("Home", "Connected") && net_says("Workshop", "Hidden"));
}

/* Every way to pick a network, and what follows. */
static void check_wifi(void)
{
    open_wifi();
    assert(net_y("Home") < net_y("Office") && net_y("Office") < net_y("Studio") && net_y("Studio") < net_y("Workshop") &&
           net_y("Workshop") < net_y("The coffee shop's guest network") && !net("Cabin"));

    /* A known one: at once, with its stored password. Its row stays under the finger until it's the one in use. */
    int before = net_y("Office");
    net_tap("Office", LV_EVENT_SHORT_CLICKED);
    assert(!strcmp(saved_ssid, "Office") && !saved_pass[0]);
    wifi_becomes(MUSE_WIFI_CONNECTED, "Home", "Office", "", "");
    assert(net_says("Office", "Connecting...") && net_y("Office") == before);
    net_tap("Office", LV_EVENT_SHORT_CLICKED);
    assert(!saved_ssid[0]);
    wifi_becomes(MUSE_WIFI_CONNECTING, "Office", "Office", "", "");
    assert(net_says("Office", "Connecting...") && net_y("Office") == before);
    lv_indev_t *finger = lv_indev_create();
    lv_indev_set_type(finger, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(finger, touch_read);
    touch_at = (lv_point_t){ 2, 2 };
    touching = true;   /* nothing moves under a finger */
    touch_settle();
    wifi_becomes(MUSE_WIFI_CONNECTED, "Office", "", "", "");
    assert(net_y("Office") == before);
    touching = false;
    touch_settle();
    lv_indev_delete(finger);
    muse_settings_ui_tick(true);
    assert(net_says("Office", "Connected") && net_y("Office") < net_y("Home") && net_says("Home", ""));

    /* It couldn't be joined: the reason, until another pick. A refused password is asked for again. */
    wifi_becomes(MUSE_WIFI_CONNECTED, "Home", "", "Studio", "Out of range");
    assert(net_says("Studio", "Out of range"));
    net_tap("Studio", LV_EVENT_SHORT_CLICKED);
    assert(!strcmp(saved_ssid, "Studio") && !saved_pass[0]);
    wifi_becomes(MUSE_WIFI_CONNECTED, "Home", "", "Office", "Wrong password");
    net_tap("Office", LV_EVENT_SHORT_CLICKED);
    assert(!muse_settings_ui_stays_open());
    lv_textarea_set_text(s_text_ta, "half");   /* the screen stays on for the rest, but not for ever */
    lv_display_trigger_activity(NULL);
    lv_tick_inc(4 * 60 * 1000);
    assert(muse_settings_ui_stays_open());
    lv_tick_inc(2 * 60 * 1000);
    assert(!muse_settings_ui_stays_open());
    type_password("short");   /* too short to be one: asked again */
    assert(!saved_ssid[0]);
    type_password("long enough");
    assert(!strcmp(saved_ssid, "Office") && !strcmp(saved_pass, "long enough") && s_current == s_wifi);

    /* A wrong new one for the network in use: it stays, and says so. */
    wifi_becomes(MUSE_WIFI_CONNECTED, "Home", "", "Home", "Wrong password");
    assert(net_says("Home", "Wrong password") && lv_obj_has_state(net("Home")->card, LV_STATE_CHECKED));
    wifi_becomes(MUSE_WIFI_CONNECTED, "Home", "", "", "");
    assert(net_says("Home", "Connected"));

    /* Others: a password, or none. */
    net_tap("The coffee shop's guest network", LV_EVENT_SHORT_CLICKED);
    type_password("espresso");
    assert(!strcmp(saved_ssid, "The coffee shop's guest network") && !strcmp(saved_pass, "espresso"));
    net_tap("Airport Free", LV_EVENT_SHORT_CLICKED);
    assert(!strcmp(saved_ssid, "Airport Free") && !saved_pass[0]);

    /* One that nothing shows has a row while it's joined, and with its reason after. */
    wifi_becomes(MUSE_WIFI_CONNECTING, "Attic", "Attic", "", "");
    assert(net_says("Attic", "Connecting...") && net_y("Attic") > net_y("Airport Free"));
    wifi_becomes(MUSE_WIFI_CONNECTED, "Home", "", "Cabin", "Out of range");
    assert(!net("Attic") && net_says("Cabin", "Out of range") && net_y("Cabin") < net_y("Airport Free"));

    /* Details: a tap on the one in use, a hold on any known one. Connect there comes back here. */
    net_tap("Airport Free", LV_EVENT_LONG_PRESSED);
    assert(s_current == s_wifi && !saved_ssid[0]);
    net_tap("Home", LV_EVENT_SHORT_CLICKED);
    assert(s_current == s_network && !strcmp(s_network_ssid, "Home"));
    go_back();
    net_tap("Office", LV_EVENT_LONG_PRESSED);
    assert(s_current == s_network && !strcmp(s_network_ssid, "Office") && !saved_ssid[0]);
    on_connect(NULL);
    assert(s_current == s_wifi && !strcmp(saved_ssid, "Office"));

    /* Asked for its password there, closing the keyboard comes back to its details, and the next one held has its own. */
    wifi_becomes(MUSE_WIFI_CONNECTED, "Home", "", "Office", "Wrong password");
    net_tap("Office", LV_EVENT_LONG_PRESSED);
    on_connect(NULL);
    go_back();
    assert(s_current == s_network && !strcmp(s_network_ssid, "Office"));
    on_connect(NULL);
    type_password("long enough");
    assert(s_current == s_wifi && !s_network && !strcmp(saved_ssid, "Office"));
    net_tap("Studio", LV_EVENT_LONG_PRESSED);
    assert(s_current == s_network && s_network_page.parent == &WIFI);
    go_back();
    assert(s_current == s_wifi);

    /* From the list of all known ones too: nothing old stays under the networks. */
    open_page(&WIFI_ADVANCED);
    open_page(&SAVED_NETWORKS);
    open_network("Office");
    on_connect(NULL);
    go_back();
    go_back();
    assert(s_current == s_saved_page);
    open_network("Studio");
    on_connect(NULL);
    assert(s_current == s_wifi && !s_network && !s_saved_page && !s_advanced);

    /* All known ones are under Advanced; the rows here still name the right ones after a look there. */
    open_page(&WIFI_ADVANCED);
    open_page(&SAVED_NETWORKS);
    assert(s_saved_n == 5);
    go_back();
    go_back();
    assert(s_current == s_wifi && net_says("Home", "Connected"));

    wifi_becomes(MUSE_WIFI_OFF, "Home", "", "", "");
    assert(!s_net_n && !lv_obj_get_child_count(s_wifi_list) && lv_obj_has_flag(s_wifi_scan_btn, LV_OBJ_FLAG_HIDDEN));
    wifi_becomes(MUSE_WIFI_CONNECTED, "Home", "", "", "");
    muse_settings_ui_tick(true);
    assert(s_net_n == 6);
}

/* A mode is picked, not cycled through, and Off forgets the fields only once it's saved. */
static void check_proxy_page(void)
{
    open_network("Office");
    on_wifi_proxy(NULL);
    assert(lv_obj_has_flag(s_proxy_fields, LV_OBJ_FLAG_HIDDEN));
    lv_obj_send_event(row_card(s_proxy_checks[NETWORK_PROXY_SOCKS5]), LV_EVENT_CLICKED, NULL);
    strcpy(s_proxy_edit.host, "proxy.example.com");
    s_proxy_edit.port = 1080;
    lv_obj_send_event(row_card(s_proxy_checks[NETWORK_PROXY_OFF]), LV_EVENT_CLICKED, NULL);
    lv_obj_send_event(row_card(s_proxy_checks[NETWORK_PROXY_HTTP]), LV_EVENT_CLICKED, NULL);
    tick_proxy();
    assert(s_proxy_edit.type == NETWORK_PROXY_HTTP && !strcmp(lv_label_get_text(s_proxy_host), "proxy.example.com") &&
           !lv_obj_has_flag(s_proxy_fields, LV_OBJ_FLAG_HIDDEN));
    on_proxy_save(NULL);
    assert(proxy_saved.type == NETWORK_PROXY_HTTP && proxy_saved.port == 1080);
    go_back();
    assert(s_current == s_network && !s_proxy && find_label(s_network, "HTTP"));   /* the network's page has what was saved */
    on_wifi_proxy(NULL);
    lv_obj_send_event(row_card(s_proxy_checks[NETWORK_PROXY_OFF]), LV_EVENT_CLICKED, NULL);
    on_proxy_save(NULL);
    assert(proxy_saved.type == NETWORK_PROXY_OFF && !proxy_saved.host[0] && !proxy_saved.port);
}

static void show_wifi_scene(const char *scene)
{
    check_wifi();
    lv_obj_t *list = lv_obj_get_child(s_wifi, 0);
    if (!strcmp(scene, "wifi-joining")) {
        wifi_becomes(MUSE_WIFI_CONNECTING, "Office", "Office", "", "");
        lv_obj_scroll_to_view_recursive(net("Office")->card, LV_ANIM_OFF);
    }
    else if (!strcmp(scene, "wifi-failed")) {
        wifi_becomes(MUSE_WIFI_CONNECTED, "Home", "", "Studio", "Wrong password");
        lv_obj_scroll_to_view_recursive(net("Studio")->card, LV_ANIM_OFF);
    } else if (!strcmp(scene, "wifi-off")) wifi_becomes(MUSE_WIFI_OFF, "", "", "", "");
    else if (!strcmp(scene, "wifi-more")) {
        lv_obj_update_layout(list);
        lv_obj_scroll_to_view_recursive(s_wifi_asleep, LV_ANIM_OFF);
        lv_obj_scroll_to_y(list, lv_obj_get_scroll_y(list) - lv_obj_get_height(s_wifi_asleep), LV_ANIM_OFF);
    } else if (!strcmp(scene, "wifi-asleep")) {
        lv_obj_update_layout(list);
        lv_obj_scroll_to_y(list, LV_COORD_MAX, LV_ANIM_OFF);
    } else if (!strcmp(scene, "wifi-network")) open_network("Office");
    else if (!strcmp(scene, "wifi-refused")) wifi_becomes(MUSE_WIFI_CONNECTED, "Home", "", "Home", "Wrong password");
    else if (!strcmp(scene, "wifi-connected")) open_network("Home");
    else if (!strncmp(scene, "wifi-proxy", 10)) {
        check_proxy_page();
        if (!strcmp(scene, "wifi-proxy")) {
            s_proxy_edit = (network_proxy_config_t){.type=NETWORK_PROXY_SOCKS5, .host="proxy.example.com", .port=1080};
            tick_proxy();
        }
    } else if (!strcmp(scene, "wifi-open")) open_network("Studio");
    else assert(!strcmp(scene, "wifi"));
}

static void build_face(void)
{
    muse_home_geom_t g;
    muse_home_geom(480, 480, false, 0, &g);
    muse_home_build(lv_screen_active(), &g);
}

/* The slider card, by the line under its level; NULL while it doesn't show. */
static lv_obj_t *slider_card(const char *note)
{
    lv_obj_update_layout(lv_layer_top());
    lv_obj_t *l = find_label(lv_layer_top(), note);
    return l && lv_obj_is_visible(l) ? lv_obj_get_parent(l) : NULL;
}

/* A hold in Quick Settings: its buttons in their order (muse_quick_ui.c). */
enum { QUICK_WIFI, QUICK_BLUETOOTH, QUICK_SPEAKER, QUICK_BRIGHTNESS, QUICK_LOCK = 5 };
static void hold_quick(int button)
{
    lv_obj_send_event(lv_obj_get_child(lv_obj_get_child(s_tile, -1), button), LV_EVENT_LONG_PRESSED, NULL);
}

/* A hold on Lock starts Guest Mode, with a passcode; then a hold and a tap both ask for the code that ends it. */
static void check_guest_start(void)
{
    hold_quick(QUICK_LOCK);
    assert(!guest && find_label(s_tile, "Set a passcode in Settings"));
    pass_on = true;
    open_page(&DEV);   /* left open under Quick Settings */
    lv_obj_move_background(s_dev);
    hold_quick(QUICK_LOCK);
    assert(guest && !guest_ends && s_current == s_home);
    hold_quick(QUICK_LOCK);
    assert(guest_ends == 1);
    lv_obj_send_event(lv_obj_get_child(lv_obj_get_child(s_tile, -1), QUICK_LOCK), LV_EVENT_SHORT_CLICKED, NULL);
    assert(guest && guest_ends == 2);
    guest = false;
    muse_quick_ui_refresh();
    hold_quick(QUICK_LOCK);
    lv_obj_set_hidden(s_home, true);
    run_ms(1000);   /* the status bar's icon */
}

/* The volume, in its card, on Settings' page and by the round button: 0 mutes and keeps the level, more unmutes, "on" is heard. */
static void slide(lv_obj_t *bar, int to)
{
    lv_slider_set_value(bar, to, LV_ANIM_OFF);
    lv_obj_send_event(bar, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_send_event(bar, LV_EVENT_RELEASED, NULL);
}

static void check_volume(void)
{
    sliding = true;
    hold_quick(QUICK_SPEAKER);
    lv_obj_t *card = slider_card("Volume"), *bar = lv_obj_get_child(lv_obj_get_child(card, -1), 1);
    assert(find_label(card, "70%"));
    slide(bar, 0);
    assert(find_label(card, "Muted") && !speaker_setting && volume_setting == 70);
    muse_home_slider_close();
    hold_quick(QUICK_SPEAKER);
    assert(find_label(card, "Muted") && lv_slider_get_value(bar) == 70);   /* + goes on from there */
    slide(bar, 80);
    assert(find_label(card, "80%") && speaker_setting && volume_setting == 80);
    muse_home_slider_close();

    lv_obj_t *speaker = lv_obj_get_child(lv_obj_get_child(s_tile, -1), QUICK_SPEAKER);
    lv_obj_send_event(speaker, LV_EVENT_SHORT_CLICKED, NULL);
    assert(!speaker_setting && volume_setting == 80);
    volume_setting = 0;   /* as an older version saved it */
    lv_obj_send_event(speaker, LV_EVENT_SHORT_CLICKED, NULL);
    assert(speaker_setting && volume_setting == 10);
    volume_setting = 70;
    sliding = false;
}

static void check_bluetooth_button(void)
{
    lv_obj_t *button = lv_obj_get_child(lv_obj_get_child(s_tile, -1), QUICK_BLUETOOTH);
    lv_obj_send_event(button, LV_EVENT_SHORT_CLICKED, NULL);
    assert(!bluetooth);
    lv_obj_send_event(button, LV_EVENT_SHORT_CLICKED, NULL);
    assert(bluetooth);
}

/* What a test finds, scrolls to and taps (muse_ui_query.h). */
static void check_queries(void)
{
    int x, y;
    assert(!muse_ui_query_point("text=System", &x, &y) && !muse_ui_query_scroll("text=Nowhere"));
    assert(!strcmp(muse_ui_query_tap("text=Nowhere", &x, &y), "missing"));
    assert(!muse_ui_query_tap("text=System", &x, &y) && y > 0 && y < 480);   /* from further down the list */
    lv_obj_t *over = lv_obj_create(lv_layer_top());
    lv_obj_set_size(over, 480, 480);
    assert(!strcmp(muse_ui_query_tap("text=System", &x, &y), "covered"));
    lv_obj_delete(over);
    lv_obj_t *row = lv_obj_get_parent(find_label(s_current, "System"));
    while (!lv_obj_has_flag(row, LV_OBJ_FLAG_CLICKABLE)) row = lv_obj_get_parent(row);
    lv_obj_add_state(row, LV_STATE_DISABLED);
    assert(!strcmp(muse_ui_query_tap("text=System", &x, &y), "disabled"));
    lv_obj_remove_state(row, LV_STATE_DISABLED);
    assert(muse_ui_query_scroll("text=Settings"));

    assert(!muse_ui_query_set_text("No field here"));
    open_text("Name", "Old", false, 8, NULL, NULL, s_current);
    assert(muse_ui_query_set_text("Longer than 8") && !strcmp(lv_textarea_get_text(s_text_ta), "Longer t"));
    assert(muse_ui_query_set_text("") && !*lv_textarea_get_text(s_text_ta));
    close_text();
}

static void type_key(const char *key)
{
    const char *const *map = lv_buttonmatrix_get_map(s_text_kb);
    for (uint32_t i = 0; *map[0]; map++) {
        if (!strcmp(*map, "\n")) continue;
        if (!strcmp(*map, key) && !lv_buttonmatrix_has_button_ctrl(s_text_kb, i, LV_BUTTONMATRIX_CTRL_HIDDEN)) {
            lv_buttonmatrix_set_selected_button(s_text_kb, i);
            lv_obj_send_event(s_text_kb, LV_EVENT_VALUE_CHANGED, NULL);
            return;
        }
        i++;
    }
    assert(!"no such key on this page");
}

/* Shift, caps lock and the symbols page, as on a phone. */
static void check_keyboard(void)
{
    open_text("Name", "", false, 32, NULL, NULL, s_current);
    type_key("ABC"); type_key("A"); type_key("b");            /* one capital */
    type_key("ABC"); type_key("abc"); type_key("C"); type_key("D");   /* two taps: caps lock */
    type_key("abc"); type_key("e");                             /* one ends it */
    type_key("ABC"); lv_tick_inc(500); type_key("abc"); type_key("f");   /* two slow ones: on, and off */
    type_key("1#"); type_key(" "); type_key("1"); type_key("2"); type_key(" ");   /* a space after a symbol: letters */
    type_key("g");
    assert(!strcmp(lv_textarea_get_text(s_text_ta), "AbCDef 12 g"));
    lv_textarea_set_text(s_text_ta, "x");
    type_key("ABC"); type_key(LV_SYMBOL_BACKSPACE); type_key("abc"); type_key("h");   /* no double tap */
    type_key("ABC"); type_key("abc"); type_key("1#"); type_key("1"); type_key("abc"); type_key("I");   /* caps lock lasts */
    assert(!strcmp(lv_textarea_get_text(s_text_ta), "h1I"));
    close_text();
    open_text("Name", "", false, 32, NULL, NULL, s_current);
    type_key("1#"); type_key("abc"); type_key("j");             /* but not into the next field */
    close_text();
}

/* Off, the page keeps only what needs no Bluetooth. */
static void check_bluetooth_page(void)
{
    sliding = true;
    for (int on = 0; on < 2; on++) {
        lv_obj_set_state(s_ble_sw, LV_STATE_CHECKED, on);
        lv_obj_send_event(s_ble_sw, LV_EVENT_VALUE_CHANGED, NULL);
        muse_settings_ui_tick(true);
        assert(bluetooth == on && lv_obj_is_hidden(s_ble_used) == !on);
    }
    sliding = false;
}

static void check_volume_page(void)
{
    sliding = true;
    muse_settings_ui_tick(true);
    slide(s_vol_sl, 0);
    muse_settings_ui_tick(true);
    assert(!speaker_setting && volume_setting == 70 && !lv_slider_get_value(s_vol_sl) && !strcmp(lv_label_get_text(s_vol_val), "Muted"));
    slide(s_vol_sl, 40);
    muse_settings_ui_tick(true);
    assert(speaker_setting && volume_setting == 40 && !strcmp(lv_label_get_text(s_vol_val), "40%"));
    volume_setting = 70;
    muse_settings_ui_tick(true);
    sliding = false;
}

/* The speaker's and the brightness's slider: one card, which closes by itself. */
static void check_sliders(void)
{
    hold_quick(QUICK_BRIGHTNESS);
    lv_obj_t *card = slider_card("Brightness");
    assert(card && !slider_card("Volume"));
    lv_obj_t *bar = lv_obj_get_child(lv_obj_get_child(card, -1), 1);
    assert(lv_slider_get_value(bar) == muse_settings_brightness() && lv_slider_get_min_value(bar) == muse_settings_brightness_min());
    sliding = true;
    lv_slider_set_value(bar, 80, LV_ANIM_OFF);
    lv_obj_send_event(bar, LV_EVENT_VALUE_CHANGED, NULL);
    assert(previewed == 80);
    lv_obj_send_event(bar, LV_EVENT_PRESS_LOST, NULL);   /* taken away: as it was */
    assert(previewed == -1 && lv_slider_get_value(bar) == muse_settings_brightness());
    lv_slider_set_value(bar, 80, LV_ANIM_OFF);
    lv_obj_send_event(bar, LV_EVENT_VALUE_CHANGED, NULL);
    muse_home_volume_by("Set by phone");   /* takes the card */
    assert(previewed == -1 && slider_card("Set by phone") == card);
    assert(lv_slider_get_value(bar) == muse_settings_volume() && !lv_slider_get_min_value(bar));
    sliding = false;
    assert(muse_home_slider_shown());
    lv_tick_inc(3100);
    muse_home_tick(&(muse_home_state_t){.paired=true, .token=true, .talks=true, .on_show=true});
    assert(!slider_card("Set by phone") && !muse_home_slider_shown() && !muse_home_slider_close());
    hold_quick(QUICK_BRIGHTNESS);   /* the left button's way out */
    assert(muse_home_slider_close() && !slider_card("Brightness") && !muse_home_slider_shown());

    /* Under a finger the brightness keeps the card, so the finger's place never becomes the volume. */
    hold_quick(QUICK_BRIGHTNESS);
    lv_obj_update_layout(lv_layer_top());
    lv_area_t a;
    lv_obj_get_coords(bar, &a);
    lv_indev_t *finger = lv_indev_create();
    lv_indev_set_type(finger, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(finger, touch_read);
    sliding = touching = true;
    touch_at = (lv_point_t){ (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2 };
    touch_settle();
    touch_at.x = a.x2 - 20;
    touch_settle();
    muse_home_volume_by("Set by phone");
    assert(slider_card("Brightness") && !slider_card("Set by phone") && previewed > 60);
    touching = false;
    touch_settle();
    assert(saved_brightness == previewed && saved_brightness > 60);
    sliding = false;
    lv_indev_delete(finger);
    lv_tick_inc(3100);
    muse_home_tick(&(muse_home_state_t){.paired=true, .token=true, .talks=true, .on_show=true});
}

static void charm_snapshot(lv_display_t *display, const char *scenario, const char *path)
{
    sweep = true;
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);   /* as muse_ui.c's panels */
    test_board.name = "Amulet";
    test_board.power_off = fake_mic_init;
    test_board.audio_init = fake_audio_init;
    test_board.mic_init = fake_mic_init;
    test_board.charge_ma = fake_charge_ma;
    test_board.set_charge_ma = fake_set_charge_ma;
    test_board.protect_battery = fake_protect_battery;
    lv_obj_delete(s_wifi);
    lv_obj_delete(s_home);
    s_wifi = s_home = s_current = NULL;
    crowded_bar = !strcmp(scenario, "tailnet-crowded");
    on_tailnet = !strncmp(scenario, "tailnet", 7);
    int tailnet_list = !strcmp(scenario, "tailnet-devices") ? MUSE_TAILNET_DEVICES : !strcmp(scenario, "tailnet-networks") ? MUSE_TAILNET_NETWORKS :
                       !strcmp(scenario, "tailnet-dns") ? MUSE_TAILNET_DOMAINS : -1;
    if (!strcmp(scenario, "tailnet-connected") || !strcmp(scenario, "tailnet-more") || crowded_bar || tailnet_list >= 0)
        tailnet = (muse_tailnet_status_t){ .enabled = true, .identity = true, .status = "Connected", .ip = 0x64401222, .devices = 4, .online = 3,
                                          .relay = "New York City, 12 ms", .networks = 2, .domains = 2, .expires = time(NULL) + 170 * 86400 + 3600 };
    if (!strcmp(scenario, "tailnet-full"))
        tailnet = (muse_tailnet_status_t){ .enabled = true, .identity = true, .status = "Connected", .ip = 0x64401222, .devices = 64, .left_out = 6, .relay = "Not connected" };
    if (!strcmp(scenario, "tailnet-connecting"))
        tailnet = (muse_tailnet_status_t){ .enabled = true, .identity = true, .status = "Connecting...", .connecting = true };
    if (!strcmp(scenario, "tailnet-sign-in") || !strcmp(scenario, "tailnet-login"))
        tailnet = (muse_tailnet_status_t){ .enabled = true, .identity = true, .status = "Not signed in", .needs_login = true,
                                          .help = "Sign in with your phone." };
    if (!strcmp(scenario, "tailnet-refused"))
        tailnet = (muse_tailnet_status_t){ .enabled = true, .identity = true, .status = "Not approved",
                                          .help = "Approve this device in Tailscale, or sign out and sign in again." };
    if (!strcmp(scenario, "tailnet-failed"))
        tailnet = (muse_tailnet_status_t){ .enabled = true, .identity = true, .status = "Can't connect",
                                          .help = "Turn it off and on to try again." };
    muse_settings_ui_build(s_tile);
    if (!strcmp(scenario, "settings")) {
        check_every_list();
        check_guest();
    }
    if (!strncmp(scenario, "settings", 8) || crowded_bar) {
        muse_settings_ui_tick(true);
        if (!strcmp(scenario, "settings-charm")) lv_obj_scroll_to_view(s_home_face, LV_ANIM_OFF);
    }
    else if (on_tailnet) {
        open_page(&TAILNET);
        if (!strcmp(scenario, "tailnet-login")) sign_in(NULL);
        if (!strcmp(scenario, "tailnet-more")) {
            muse_settings_ui_tick(true);
            lv_obj_scroll_to_view(row_card(s_tailnet_expires), LV_ANIM_OFF);
        }
        if (tailnet_list >= 0) {
            muse_settings_ui_tick(true);
            lv_obj_t *const rows[] = { s_tailnet_devices, s_tailnet_networks, s_tailnet_dns };
            lv_obj_send_event(row_card(rows[tailnet_list]), LV_EVENT_CLICKED, NULL);
            assert(s_current == s_tailnet_list && lv_obj_get_child_count(s_tailnet_rows) == (tailnet_list == MUSE_TAILNET_DEVICES ? 4 : 2));
        }
    }
    else if (!strcmp(scenario, "wifi-trust")) {
        open_page(&WIFI);
        strlcpy(s_join_ssid, "Home Enterprise", sizeof(s_join_ssid));
        for (int pass = 0; pass < 2; pass++) {   /* trusted, then shown again for the snapshot */
            on_enterprise_username("ana");
            assert(s_current == s_text);
            close_text();
            on_enterprise_pass("secret");
            muse_settings_ui_tick(true);
            assert(s_current == s_confirm);
            if (!pass) lv_obj_send_event(lv_obj_get_child(lv_obj_get_child(s_confirm, 0), -2), LV_EVENT_CLICKED, NULL);
            assert(pass || (trusted && s_current == s_wifi));
        }
    }
    else if (!strncmp(scenario, "wifi", 4)) show_wifi_scene(scenario);
    else if (!strncmp(scenario, "keyboard-", 9)) {
        open_text("Name", "Amulet", false, 32, NULL, NULL, s_current);
        type_key("ABC");
        if (!strcmp(scenario, "keyboard-caps")) type_key("abc");
        else assert(!strcmp(scenario, "keyboard-shift"));
    }
    else if (!strcmp(scenario, "computer-address")) {
        face_expected = true;   /* under the app that comes back */
        muse_settings_ui_ask_usage_server("clawdmeter");
        lv_textarea_set_text(s_text_ta, "100.64.0.1");
        lv_obj_send_event(s_text_kb, LV_EVENT_READY, NULL);   /* kept, and back to the app */
        assert(!strcmp(computer, "100.64.0.1") && !strcmp(opened, "clawdmeter") && s_current == s_home);
        opened = "";
        muse_settings_ui_ask_usage_server("clawdmeter");
        lv_textarea_set_text(s_text_ta, "wrong");
        go_back();
        assert(!strcmp(computer, "100.64.0.1") && !strcmp(opened, "clawdmeter") && s_current == s_home);
        opened = "";
        muse_settings_ui_ask_usage_server("clawdmeter");
        muse_settings_ui_go_home();   /* Home, the lock or another page: the app stays closed */
        assert(s_current == s_home && !s_text && !*opened);
        muse_settings_ui_ask_usage_server("clawdmeter");
    }
    else if (!strcmp(scenario, "display")) open_page(&SLEEP);
    else if (!strcmp(scenario, "developer")) open_page(&DEV);
    else if (!strcmp(scenario, "developer-more")) {
        open_page(&DEV);
        lv_obj_update_layout(lv_obj_get_child(s_dev, 0));
        lv_obj_scroll_to_y(lv_obj_get_child(s_dev, 0), LV_COORD_MAX, LV_ANIM_OFF);
    }
    else if (!strcmp(scenario, "developer-sound")) {
        open_page(&DEV);
        lv_slider_set_value(s_speech_sl, 4, LV_ANIM_OFF);
        lv_obj_send_event(s_speech_sl, LV_EVENT_VALUE_CHANGED, NULL);
        assert(live_speech_gain == 12 && speech_gain == 9);   /* heard, but saved only once the finger lifts */
        lv_obj_send_event(s_speech_sl, LV_EVENT_PRESS_LOST, NULL);
        assert(live_speech_gain == 9 && speech_gain == 9);
        lv_slider_set_value(s_speech_sl, 2, LV_ANIM_OFF);
        lv_obj_send_event(s_speech_sl, LV_EVENT_RELEASED, NULL);
        assert(live_speech_gain == 6 && speech_gain == 6);
        lv_obj_update_layout(s_dev);
        lv_obj_scroll_to_view_recursive(find_label(s_dev, "Diagnostics"), LV_ANIM_OFF);
    }
    else if (!strcmp(scenario, "history")) open_page(&HISTORY);
    else if (!strcmp(scenario, "developer-pairing")) {
        open_page(&DEV);
        assert(!lv_obj_is_visible(s_wireless_pin));
        pair_computer(NULL);
        wireless_note();
        lv_display_trigger_activity(NULL);
        assert(muse_settings_ui_stays_open());
        lv_obj_scroll_to_view_recursive(s_wireless_note, LV_ANIM_OFF);
    }
    else if (!strncmp(scenario, "activity", 8)) {
        started = strcmp(scenario, "activity-start");
        open_page(&ACTIVITY);
        if (started) {
            s_act.shown_us = 0;   /* 2 s later */
            muse_settings_ui_tick(true);
        }
        if (!strcmp(scenario, "activity-more"))
            lv_obj_scroll_to_view_recursive(lv_obj_get_parent(s_act.app), LV_ANIM_OFF);
    }
    else if (!strncmp(scenario, "battery", 7)) {
        power_now = (muse_power_t){.battery_pct=64, .battery_mv=3840};
        use_battery();
        if (!strcmp(scenario, "battery-new")) {   /* the first minutes */
            uint32_t half = battery_usage.half;
            battery_usage = (muse_usage_t){ .version = MUSE_USAGE_VERSION, .half = half, .day = 20813 };
            battery_usage.level[half % MUSE_USAGE_HALVES] = 64 + 1;
        }
        if (!strcmp(scenario, "battery-hot")) power_now.usb = power_now.charging = power_now.charge_hot = true;
        else if (!strcmp(scenario, "battery-full"))
            power_now = (muse_power_t){.battery_pct=100, .battery_mv=4190, .usb=true, .charge_done=true}, battery_usage.charged_to = 100, battery_usage.charged_at = (uint32_t)time(NULL);
        else if (!strcmp(scenario, "battery-saver")) {
            open_page(&BATTERY);
            lv_obj_send_event(lv_obj_get_parent(s_saver_sw), LV_EVENT_CLICKED, NULL);
            assert(saver);
        }
        else if (!strcmp(scenario, "battery-low")) power_now = (muse_power_t){.battery_pct=18, .battery_mv=3610};
        open_page(&BATTERY);
        static const char *const PARTS[][2] = { { "battery-days", "Daily Usage" }, { "battery-used", "Used Today" }, { "battery-saver", "Battery Saver" },
                                                  { "battery-new", "Daily Usage" } };
        for (int i = 0; i < 4; i++) {
            if (strcmp(scenario, PARTS[i][0])) continue;
            lv_obj_t *part = lv_obj_get_parent(find_label(s_battery, PARTS[i][1])), *list = lv_obj_get_parent(part);
            lv_obj_update_layout(list);
            lv_obj_scroll_to_y(list, lv_obj_get_y(part) - muse_charm_px(28), LV_ANIM_OFF);
        }
    } else if (!strcmp(scenario, "alert")) {
        power_now = (muse_power_t){.battery_pct=15, .battery_mv=3590};
        saver = true;
        muse_charm_alert("Replaced", "By the one under it.", "OK", NULL, NULL, NULL);
        muse_charm_alert("Battery Low", "15% left.\nBattery Saver is on.", "OK", NULL, "Turn Off Saver", saver_off);
    } else if (!strcmp(scenario, "crash")) {
        muse_charm_alert("Restarted After a Problem", "The screen stopped responding.\nmuse_input, muse_ui 0x4200abcd\n"
                         "1234567 s up\n1.2.0+g01234567.dirty", "OK", NULL, NULL, NULL);
    } else if (!strcmp(scenario, "plugged")) {
        power_now = (muse_power_t){.battery_pct=42, .battery_mv=3780, .usb=true, .charging=true, .charge_hot=true};
        muse_charm_charging(42, true, muse_settings_ui_charge_status(&power_now));
        lv_obj_t *ring = lv_obj_get_child(lv_obj_get_child(lv_layer_top(), -1), -2);
        int first = lv_arc_get_value(ring);
        run_ms(450);
        int half = lv_arc_get_value(ring);
        run_ms(450);
        assert(!first && half > 210 && half < 420 && lv_arc_get_value(ring) == 420);
    } else if (!strcmp(scenario, "plugged-in")) {   /* the charger hasn't started */
        power_now = (muse_power_t){.battery_pct=42, .battery_mv=3780, .usb=true};
        muse_charm_charging(42, false, "Plugged in");
    } else if (!strcmp(scenario, "plugged-full")) {
        power_now = (muse_power_t){.battery_pct=100, .battery_mv=4190, .usb=true, .charge_done=true};
        muse_charm_charging(100, true, muse_settings_ui_charge_status(&power_now));
    } else if (!strcmp(scenario, "standby-setting")) {
        open_page(&SLEEP);
        open_page(&STANDBY);
        lv_obj_send_event(row_card(s_standby_checks[MUSE_STANDBY_ALWAYS]), LV_EVENT_CLICKED, NULL);
        assert(standby == MUSE_STANDBY_ALWAYS);
    } else if (!strcmp(scenario, "standby-look")) {
        open_page(&SLEEP);
        open_page(&STANDBY);
        lv_slider_set_value(s_standby_bright, 4, LV_ANIM_OFF);
        sliding = true;
        lv_obj_send_event(s_standby_bright, LV_EVENT_VALUE_CHANGED, NULL);
        lv_obj_send_event(s_standby_bright, LV_EVENT_READY, NULL);
        assert(standby_brightness == 25 && previewed == 25);
        run_ms(1600);
        assert(previewed < 0);
        lv_obj_scroll_to_y(lv_obj_get_child(s_standby, 0), LV_COORD_MAX, LV_ANIM_OFF);
    } else if (!strncmp(scenario, "standby", 7)) {
        bool full = !strcmp(scenario, "standby-full"), widest = !strcmp(scenario, "standby-widest");
        clock_24h = !full && !widest;
        clock_now = (struct tm){.tm_mday=24, .tm_mon=11, .tm_wday=widest ? 3 : 4};
        power_now = full ? (muse_power_t){.battery_pct=100, .usb=true, .charge_done=true}
                         : (muse_power_t){.battery_pct=widest ? 18 : 80, .usb=true, .charging=true};
        if (full) next_alarm = NULL;
        if (widest) next_alarm = "10:30 AM";
        muse_standby_open(lv_screen_active());
        check_standby_day(display);
        clock_now.tm_hour = !strcmp(scenario, "standby-night") ? 23 : 21;
        clock_now.tm_min = 41;
        clock_minute = full ? 29700000 : 29700040;
        muse_standby_tick();
    } else if (!strncmp(scenario, "quick", 5)) {
        bool usb = !strcmp(scenario, "quick-usb");
        power_now = (muse_power_t){.battery_pct=64, .usb=usb, .charging=usb};
        saver = !usb;
        lv_obj_set_hidden(s_home, true);
        muse_quick_ui_build(s_tile);
        if (!strcmp(scenario, "quick-guest")) check_guest_start();
        if (!strcmp(scenario, "quick-volume") || !strcmp(scenario, "quick-brightness")) {
            build_face();
            lv_obj_move_foreground(s_tile);
            lv_obj_set_style_bg_opa(s_tile, LV_OPA_COVER, 0);   /* over Home, as the panel */
            lv_obj_set_style_bg_color(s_tile, lv_color_black(), 0);
            check_sliders();
            check_volume();
            check_bluetooth_button();
            hold_quick(!strcmp(scenario, "quick-volume") ? QUICK_SPEAKER : QUICK_BRIGHTNESS);
        }
    } else if (!strncmp(scenario, "flashlight", 10)) {
        muse_flashlight_open();
        check_flashlight();
        if (strcmp(scenario, "flashlight")) muse_flashlight_next();
        if (!strcmp(scenario, "flashlight-sos")) muse_flashlight_next();
    } else if (!strcmp(scenario, "charging")) {
        open_page(&CHARGING);
        lv_obj_send_event(row_card(s_charge_checks[0]), LV_EVENT_CLICKED, NULL);
        assert(charge_ma == 100);
        lv_obj_send_event(lv_obj_get_child(lv_obj_get_child(s_charging, 0), 1), LV_EVENT_CLICKED, NULL);
        assert(protected && battery_protect);
    } else if (!strncmp(scenario, "home-", 5)) {
        if (!strcmp(scenario, "home-stopwatch")) { kept.kind = MUSE_KEEP_STOPWATCH; kept_ms = 3723999; }
        else if (!strcmp(scenario, "home-over")) kept_ms = 0;
        else if (!strcmp(scenario, "home-music")) { kept.kind = MUSE_KEEP_NONE; song = "Morning Light"; }
        else if (!strcmp(scenario, "home-music-long")) { kept.kind = MUSE_KEEP_NONE; song = "A Song With a Very Long Title"; }
        else if (!strcmp(scenario, "home-music-timer")) song = "Morning Light";
        else assert(!strcmp(scenario, "home-countdown"));
        sdk_token = "set";
        lv_screen_load(lv_obj_create(NULL));
        lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
        build_face();
        muse_home_tick(&(muse_home_state_t){.paired=true, .token=true, .talks=true, .on_show=true});
    } else if (!strncmp(scenario, "page-", 5)) {
        wifi_place = true;
        strcpy(wifi_now.ssid, "Home");
        pass_on = !strcmp(scenario, "page-passcode");
        if (!strcmp(scenario, "page-character")) character_count = 2;
        open_named_page(pass_on ? "passcode+" : scenario + 5);   /* its foot has Guest Mode */
        if (!strcmp(scenario, "page-sound")) check_volume_page();
        if (!strcmp(scenario, "page-bluetooth")) check_bluetooth_page();
    } else if (!strncmp(scenario, "passcode", 8)) {
        show_passcode(scenario);
    } else if (!strcmp(scenario, "avatar-remove")) {
        open_page(&CHARACTER);
        ask_remove_character(NULL);
    } else if (!strcmp(scenario, "reset")) {
        open_page(&RESET_OPTIONS);
        confirm_preferences(NULL);
    } else if (!strcmp(scenario, "reset-factory") || !strcmp(scenario, "reset-pairing")) {
        bool factory = !strcmp(scenario, "reset-factory");
        for (int pass = 0; pass < 2; pass++) {   /* held, then shown again for the snapshot */
            open_page(factory ? &RESET_OPTIONS : &BLE);
            if (factory) on_factory_reset(NULL);
            else on_link_reset(NULL);
            assert(s_current == s_confirm);
            if (!pass) check_hold(find_label(s_confirm, "Hold to Erase (3 s)"), factory ? &erased : &pairing_resets);
            assert(pass || s_current != s_confirm);
        }
    } else {
        if (!strcmp(scenario, "available")) update.phase = CHARM_AVAILABLE;
        else if (!strcmp(scenario, "download")) update.phase = CHARM_WRITING;
        else if (!strcmp(scenario, "verify")) { update.phase = CHARM_WRITING; update.percent = 100; }
        else if (!strcmp(scenario, "current")) {
            update.phase = CHARM_CURRENT;
            strcpy(update.other, "1.14.0");
        }
        else if (!strcmp(scenario, "failed")) {
            update.phase = CHARM_FAILED;
            strcpy(update.message, "Connect to Wi-Fi to update.");
            wifi_becomes(MUSE_WIFI_NOT_NEARBY, "", "", "", "");
        } else abort();
        open_page(&UPDATE);
    }
    run_ms(strncmp(scenario, "plugged", 7) ? 300 : 1000);   /* the ring full */
    lv_refr_now(display);
    if (crowded_bar) {
        lv_area_t clock, bar;
        lv_obj_get_coords(lv_obj_get_child(s_home, 1), &clock);
        lv_obj_get_coords(lv_obj_get_child(s_home, 2), &bar);
        assert(clock.x2 < bar.x1);
    } else if (s_login) {
        assert(muse_settings_private_screen());
        assert(lv_obj_is_visible(s_login_code));
    } else if (s_tailnet) {
        assert(lv_obj_has_state(s_tailnet_switch, LV_STATE_CHECKED) == tailnet.enabled);
        assert(lv_obj_has_flag(lv_obj_get_parent(s_tailnet_ip), LV_OBJ_FLAG_HIDDEN) == !tailnet.ip);
        if (tailnet.ip) assert(!strcmp(lv_label_get_text(s_tailnet_ip), "100.64.18.34"));
    }
    if (s_current && s_current != s_text) check_list(lv_obj_get_child(s_current, 0), scenario);
    screenshot(path);
    if (!strcmp(scenario, "settings")) {
        check_queries();
        check_keyboard();
        on_power_row(NULL);
        assert(find_label(s_confirm, "Your 07:00 alarm won't ring."));
        go_back();
        muse_settings_ui_open("battery");   /* as Quick Settings does, from the face or an app */
        open_page(&CHARGING);
        go_back();
        assert(s_current == s_battery);
        face_expected = true;
        go_back();
        assert(s_current == s_home && !s_shortcut);
    }
    if (!strcmp(scenario, "current")) {   /* the switch asks first, and says to what */
        confirm_switch(NULL);
        assert(find_label(s_confirm, "Stable 1.14.0\nKeeps your data."));
        go_back();
        assert(s_current == s_update);
    }
    if (!strcmp(scenario, "activity")) {
        assert(sensors == 1);
        face_expected = true;   /* to the apps list under it */
        go_back();
        assert(!s_activity && !sensors);
        open_page(&ACTIVITY);
        s_act.shown_us = 0;
        muse_settings_ui_tick(true);
    }
    if (!strcmp(scenario, "home-countdown")) {
        lv_obj_t *root = lv_obj_get_child(lv_screen_active(), -2);   /* under the hold region */
        lv_obj_t *button = lv_obj_get_child(lv_obj_get_child(root, -1), 0);
        lv_obj_send_event(button, LV_EVENT_SHORT_CLICKED, NULL);
        assert(!strcmp(opened, "pomodoro") && !lv_obj_has_flag(button, LV_OBJ_FLAG_HIDDEN));
        muse_home_set_locked(true);
        muse_home_tick(&(muse_home_state_t){.paired=true, .token=true, .on_show=true});
        assert(lv_obj_has_flag(button, LV_OBJ_FLAG_HIDDEN));
        muse_home_set_locked(false);
        muse_home_tick(&(muse_home_state_t){.paired=true, .token=true, .on_show=true});
    }
    if (!strcmp(scenario, "alert")) {
        /* The action runs and the alert goes; OK only closes it. */
        for (int i = 2; i >= 1; i--) {
            lv_obj_t *list = lv_obj_get_child(lv_obj_get_child(lv_layer_top(), 0), 0);
            saver = true;
            lv_obj_send_event(lv_obj_get_child(list, i), LV_EVENT_CLICKED, NULL);
            lv_timer_handler();
            assert(!alert_shown() && saver == (i == 1));
            muse_charm_alert("Battery Low", "15% left.\nBattery Saver is on.", "OK", NULL, "Turn Off Saver", saver_off);
        }
    }
    if (!strcmp(scenario, "tailnet-login")) {
        tailnet.needs_login = false;
        tailnet.status = "Waiting for Wi-Fi";
        tick_tailnet();
        assert(!lv_obj_is_visible(s_login_code) && muse_settings_private_screen());
        tailnet.login_generation++;
        tailnet.needs_login = true;
        tick_tailnet();
        assert(lv_obj_is_visible(s_login_code) && muse_settings_private_screen());
        assert(!strcmp(lv_label_get_text(s_login_note), "Scan with your phone"));
    }
    if (!strcmp(scenario, "tailnet-connecting")) {   /* the logo and the gray dots take turns, then the logo stays */
        lv_obj_t *mark = lv_obj_get_child(lv_obj_get_child(s_tailnet, 2), 4);
        for (int second = 0; second < 6; second++) {
            bool gray = lv_obj_has_state(mark, LV_STATE_DISABLED);
            if (second == 3) tailnet = (muse_tailnet_status_t){ .enabled = true, .identity = true, .status = "Connected", .ip = 1 };
            lv_tick_inc(1000);
            lv_timer_handler();
            assert(lv_obj_has_state(mark, LV_STATE_DISABLED) == (second < 3 && !gray));
        }
        /* While Wi-Fi joins, its arcs light one at a time, out and back in, never as a signal's bars; without a network
         * they're all dim. */
        static const char *const ARCS[] = { MUSE_CHARM_ICON_WIFI_ARC_1, MUSE_CHARM_ICON_WIFI_ARC_2, MUSE_CHARM_ICON_WIFI_ARC_3,
                                            MUSE_CHARM_ICON_WIFI_ARC_2 };
        lv_obj_t *fan = lv_obj_get_child(lv_obj_get_child(s_tailnet, 2), 2), *arcs = lv_obj_get_child(fan, 0);
        wifi_state = MUSE_WIFI_CONNECTING;
        lv_tick_inc(1000);
        lv_timer_handler();
        for (int i = 0; strcmp(lv_label_get_text(arcs), ARCS[0]); i++) {
            assert(i < 3);
            lv_tick_inc(300);
            lv_timer_handler();
        }
        for (int i = 1; i <= 8; i++) {
            lv_tick_inc(300);
            lv_timer_handler();
            assert(!strcmp(lv_label_get_text(arcs), ARCS[i % 4]));
        }
        wifi_state = MUSE_WIFI_NOT_NEARBY;
        lv_tick_inc(300);
        lv_timer_handler();
        assert(!lv_label_get_text(arcs)[0] && !strcmp(lv_label_get_text(fan), MUSE_CHARM_ICON_WIFI));
    }
    if (!strcmp(scenario, "tailnet")) {
        assert(!tailnet.enabled && !lv_obj_is_visible(s_sign_out));
        tailnet.identity = true;   /* off, but still signed in */
        tick_tailnet();
        assert(!lv_obj_has_flag(s_sign_out, LV_OBJ_FLAG_HIDDEN));
        lv_obj_add_state(s_tailnet_switch, LV_STATE_CHECKED);
        lv_obj_send_event(s_tailnet_switch, LV_EVENT_VALUE_CHANGED, NULL);
        assert(tailnet.enabled);
        lv_obj_remove_state(s_tailnet_switch, LV_STATE_CHECKED);
        lv_obj_send_event(s_tailnet_switch, LV_EVENT_VALUE_CHANGED, NULL);
        assert(!tailnet.enabled);
    }
    char command[256];
    while (fgets(command, sizeof(command), stdin)) {
        command[strcspn(command, "\r\n")] = 0;
        assert(!strncmp(command, ">ui?", 4));
        muse_ui_query_print(command + 4);
    }
}
