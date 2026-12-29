/* The charm's face (muse_ui.c) with what comes over it: a phone that pairs, Muse's question with its answers, and the alerts. Settings,
 * Quick Settings, the passcode and the apps have harnesses of their own: stand-ins here. */
#undef NDEBUG
#define CONFIG_MUSE_GADGET_BLE_AUDIO 1
#include "sim_platform.h"
#include "sim_services.h"
#include "muse_ble.h"
#include "mgcommands.h"
#include "muse_call.h"
#include "muse_history.h"
#include "muse_options.h"

static muse_ble_status_t s_pairing;
static int s_confirms;
static void ble_status(muse_ble_status_t *out) { *out = s_pairing; }
static bool confirm_key_press(void) { s_confirms++; return true; }
static bool s_finger_real = true;   /* no: a press from the console */
static bool touch_real(void) { return s_finger_real; }
#define muse_ble_status ble_status
#define muse_link_confirm_key_press confirm_key_press
#define muse_touch_real touch_real
#include "../../components/muse/muse_ui.c"

#define CHARM_SIM_PLATFORM
#include "charm_sim.h"

static void run(int ms)
{
    for (; ms > 0; ms -= 20) {
        s_now += 20;
        sim_time_set_us(s_now * 1000LL);
        lv_timer_handler();
    }
}

/* ---- Stand-ins ---- */

void charm_crash_text(char *out, size_t cap) { if (cap) *out = 0; }
void mg_ble_update_ui_clear(void) {}
uint8_t mg_ble_update_ui(uint8_t *pct) { *pct = 0; return 0; }
const char *mg_ble_update_stop_text(void) { return ""; }
void mg_ble_update_ui_shown(uint8_t state) { (void)state; }
bool mg_ble_ptt_ready(void) { return false; }
bool muse_local_press_prompting(void) { return false; }
bool muse_local_press_note(const char *what) { (void)what; return false; }
void muse_local_press_cancel(const char *what) { (void)what; }
bool muse_touch_bench_pressing(void) { return false; }
bool muse_lvgl_hold_stopped(void) { return false; }
void muse_app_view_lock(void) {}
void muse_app_view_unlock(void) {}
static uint32_t s_compared;
void muse_ble_compare_answer(uint32_t passkey, bool same) { s_compared = same ? passkey : 0; }

void muse_passcode_ui_build(void) {}
void muse_passcode_ui_tick(bool face) { (void)face; }
void muse_passcode_ui_screen_off(void) {}
bool muse_passcode_ui_locked_face(void) { return false; }
bool muse_passcode_ui_covering(void) { return false; }
const char *muse_passcode_ui_page_name(void) { return NULL; }

static bool s_went_home;
void muse_settings_ui_build(lv_obj_t *tile) { (void)tile; }
void muse_settings_ui_tick(bool visible) { (void)visible; }
bool muse_settings_ui_stays_open(void) { return false; }
bool muse_settings_ui_in_subpage(void) { return false; }
void muse_settings_ui_go_home(void) { s_went_home = true; }
void muse_settings_ui_enter(muse_charm_move_t move) { (void)move; }
void muse_settings_ui_open(const char *name) { (void)name; }
const char *muse_settings_ui_page_name(void) { return "settings"; }
const char *muse_settings_ui_charge_status(const muse_power_t *p) { return p->charge_done ? "Fully charged" : "Charging"; }
void muse_quick_ui_build(lv_obj_t *panel) { (void)panel; }
void muse_quick_ui_refresh(void) {}

static char s_opened_app[32];
bool muse_app_view_is_open(void) { return false; }
static bool s_in_app, s_game_plays;
static int s_homes;
bool muse_app_view_tick(void) { return s_in_app; }
bool muse_app_view_game_controls(void) { return s_game_plays; }
void muse_app_view_cover_tick(void) {}
bool muse_app_view_enter(muse_charm_move_t move) { (void)move; return false; }
static void go_home(void) { s_homes++; }   /* muse_ui.c has it for the charm's own board */
bool muse_app_view_pulls(bool landing) { (void)landing; return false; }
bool muse_app_view_leave(muse_charm_move_t move) { (void)move; return false; }
static bool s_apps_off;
bool muse_settings_apps_on(void) { return !s_apps_off; }
static char s_swipe_opens[2][MUSE_HOME_SWIPE_CAP];
void muse_settings_home_swipe(bool right, char out[MUSE_HOME_SWIPE_CAP]) { strcpy(out, s_swipe_opens[right]); }
static bool s_from_left;
bool muse_app_view_home(const char *app, bool from_left)
{
    snprintf(s_opened_app, sizeof(s_opened_app), "%s", app ? app : "apps");
    s_from_left = from_left;
    return true;
}

/* What the recorder says of itself. */
static int s_recorded = -1;   /* seconds; -1: nothing is recorded */
static bool s_refused, s_in_app;
static const char *s_recording_problem;
bool muse_recorder_on(void) { return s_recorded >= 0; }
int muse_recorder_seconds(void) { return s_recorded; }
bool muse_recorder_refuses(void) { return muse_recorder_on() && (s_refused = true); }
bool muse_recorder_refused(void) { bool was = s_refused; s_refused = false; return was; }
const char *muse_recorder_problem(void) { const char *p = s_recording_problem; s_recording_problem = NULL; return p; }
void muse_recorder_hurry(void) {}
bool muse_app_view_app_running(void) { return s_in_app; }

static const char *s_due;   /* what a timer that is over says */
static bool s_alarm_due, s_alarm_set;
static int s_snoozed, s_stopped, s_alarm_notes, s_alarm_volume;
bool muse_keep_next_alarm(int *minute) { *minute = 7 * 60; return s_alarm_set; }
void muse_keep_snooze(const char *app) { assert(!strcmp(app, "alarm")); s_snoozed++; }
void muse_voice_alarm(int volume) { s_alarm_notes++; s_alarm_volume = volume; }
bool muse_keep_first(muse_keep_t *out) { (void)out; return false; }
int32_t muse_keep_ms(const muse_keep_t *k) { (void)k; return 0; }
void muse_keep_seen(const char *app) { s_stopped += !strcmp(app, "alarm"); }
bool muse_keep_due(muse_keep_t *out)
{
    if (s_alarm_due) {
        *out = (muse_keep_t){ .app = "alarm", .name = "Alarm", .text = "Alarm", .kind = MUSE_KEEP_ALARM, .rang = 7 * 60 };
        s_alarm_due = false;
        return true;
    }
    if (!s_due) return false;
    *out = (muse_keep_t){ .app = "timer", .name = "Timer", .kind = MUSE_KEEP_COUNTDOWN };
    snprintf(out->text, sizeof(out->text), "%s", s_due);
    s_due = NULL;
    return true;
}

bool muse_battery_saver(void) { return false; }
void muse_battery_set_saver(bool on) { (void)on; }
bool muse_settings_battery_percent(void) { return true; }
void muse_history_note(muse_history_kind_t kind, int value, const char *text) { (void)kind; (void)value; (void)text; }
void muse_history_note_power(const muse_power_t *power) { (void)power; }

/* ---- The charm ---- */

const muse_board_t *muse_board_get(void) { return muse_board; }

static lv_display_t *display_start(lv_indev_t **touch)
{
    glass_on();
    *touch = lv_indev_get_next(NULL);
    return lv_display_get_default();
}

static bool lock(int timeout_ms) { (void)timeout_ms; return true; }
static void unlock(void) {}
static void set_brightness(int pct) { (void)pct; }
static esp_err_t audio_init(esp_codec_dev_handle_t *spk, esp_codec_dev_handle_t *mic) { (void)spk; (void)mic; return ESP_OK; }

static int s_sent;   /* edges that went to the panel without LVGL */

static void draw_frame(int x1, int y1, int x2, int y2, int rows, void (*fill)(uint8_t *dst, int stride, int row, int rows, void *arg),
                       void *arg)
{
    static uint16_t piece[SIZE * SIZE];
    int w = x2 - x1, h = y2 - y1;
    assert(!((x1 | y1 | x2 | y2) & 1) && rows > 0);
    fill((uint8_t *)piece, w * 2, 0, h, arg);
    muse_glow_paint_plain((uint8_t *)piece, w * 2, x1, y1, w, h);
    lv_draw_sw_rgb565_swap(piece, w * h);
    for (int y = 0; y < h; y++) memcpy(&s_frame[(y1 + y) * SIZE + x1], &piece[y * w], w * 2);
}

static void draw_parts(int count, muse_board_win_t (*fill)(uint8_t *dst, int i))
{
    static uint16_t part[MUSE_GLOW_PART_BYTES / 2];
    for (int i = 0; i < count; i++) {
        muse_board_win_t w = fill((uint8_t *)part, i);
        if (!w.w) break;
        lv_draw_sw_rgb565_swap(part, w.w * w.h);
        for (int y = 0; y < w.h; y++) memcpy(&s_frame[(w.y + y) * SIZE + w.x], &part[y * w.w], w.w * 2);
    }
    s_sent++;
}

/* muse_glow_task.c without tasks: a frame for each call. */
static bool s_glow_task;
void muse_glow_task_start(void) { assert(!s_glow_task && muse_glow_on()); s_glow_task = true; }
void muse_glow_task_stop(void) { assert(!s_glow_task || muse_glow_on()); s_glow_task = false; }
void muse_glow_task_pause(void) {}
void muse_glow_task_lock(void) {}
void muse_glow_task_unlock(void) {}
int muse_flashlight_percent(void) { return 0; }
void muse_flashlight_close(void) {}
bool muse_glow_task_run(bool over)
{
    assert(s_glow_task);
    if (!muse_glow_kept()) return false;
    muse_glow_step(s_now, muse_mic_ring_level(), over);
    draw_parts(MUSE_GLOW_PARTS, muse_glow_render);
    return true;
}

static void charm_on(void)
{
    static muse_board_t board;
    board = BOARD;
    board.no_ring = true;
    board.frame_ms = 40;
    board.talk_button = "right";
    board.display_start = display_start;
    board.display_lock = lock;
    board.display_unlock = unlock;
    board.set_brightness = set_brightness;
    board.audio_init = audio_init;
    board.draw_frame = draw_frame;
    muse_board = &board;
    sim_time_reset();
    sim_services_reset();
    muse_state_init();
    muse_state_set_power(&(muse_power_t){ .battery_pct = 80 });
    assert(muse_ui_start() == ESP_OK);
    muse_state_set_mode(MUSE_MODE_IDLE);
    muse_state_set_asleep(false);
    run(1000);
}

static bool card_shown(void) { return lv_obj_is_visible(s_pair); }

/* Muse on a phone asks to pair with the charm. */
static void ask_to_pair(bool ask)
{
    sim_services_set_link_state(ask ? MUSE_LINK_CONFIRM : MUSE_LINK_UNPAIRED);
    run(1000);
    assert(card_shown() == ask);
}

/* A phone pairs over Bluetooth: its code is on both screens. */
static void ask_to_compare(uint32_t code)
{
    s_pairing = (muse_ble_status_t){ .state = MUSE_BLE_CONNECTED, .passkey = code, .compare = code };
    run(1000);
    assert(card_shown() == (code != 0));
}

static void ask_a_question(void)
{
    muse_options_t question = { .count = 3, .selected = -1, .widget_id = "widget", .message_id = "message",
                                .question = "What do you want for lunch?", .labels = { "Pasta", "Salad", "Something else" } };
    assert(muse_options_publish(&question));
    run(1000);
    assert(muse_options_ui_open());
}

static void listen_on_home(void)
{
    muse_mic_ring_set(true);
    muse_state_set_mode(MUSE_MODE_LISTENING);
    muse_mic_ring_set_level(0.6f);
    run(3000);
    assert(muse_glow_on() && s_avatar_up);
}

static int lit(void)
{
    int n = 0;
    for (int i = 0; i < SIZE * 40; i++) n += s_frame[i] != 0;
    return n;
}

/* The microphone's sign: on Home, over another screen, when something under it changes, and gone without a trace. */
static void check_glow(void)
{
    static uint16_t before[SIZE * SIZE], still[SIZE * SIZE];
    muse_ui_show_face();
    muse_state_set_mode(MUSE_MODE_IDLE);
    run(1500);
    int edge = SIZE / 2, face = 292 * SIZE + 24;   /* the top's middle; the Speaker button's left end, which stays in front */
    assert(!muse_glow_on() && !s_frame[edge] && s_frame[face]);
    uint16_t color = s_frame[face];

    listen_on_home();
    assert(s_frame[edge] && s_frame[face] == color);
    assert(!s_glow_over);
    int sent = s_sent;
    run(200);
    assert(s_sent >= sent + 9);   /* the edge goes without LVGL */

    /* In a call the microphone can be on while Muse speaks: the light is low then, and still moves. */
    int loud = lit();
    muse_state_set_mode(MUSE_MODE_SPEAKING);
    muse_state_set_level(1);
    muse_mic_ring_set_level(0);
    run(3000);
    assert(lit() < loud * 3 / 4);
    memcpy(still, s_frame, sizeof(still));
    run(200);
    assert(memcmp(still, s_frame, SIZE * 8 * sizeof(uint16_t)));
    muse_state_set_mode(MUSE_MODE_LISTENING);
    muse_mic_ring_set_level(0.6f);
    run(8000);

    /* Another screen in front: the light goes over it. */
    lv_obj_t *page = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(page);
    lv_obj_set_size(page, SIZE, SIZE);
    lv_obj_set_style_bg_color(page, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    run(100);
    assert(s_glow_over && s_frame[edge] != 0xFFFF && s_frame[SIZE * SIZE / 2 + edge] == 0xFFFF);
    lv_obj_delete(page);
    run(200);

    /* Still, and what is drawn again under it keeps its light. */
    s_reduce_motion = true;
    run(200);
    assert(!s_glow_over);
    memcpy(still, s_frame, sizeof(still));
    run(500);
    assert(!memcmp(still, s_frame, SIZE * 8 * sizeof(uint16_t)));
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(NULL);
    assert(!memcmp(still, s_frame, SIZE * 8 * sizeof(uint16_t)));
    s_reduce_motion = false;

    /* Not on a dark screen, and back with it. */
    muse_state_set_asleep(true);
    run(200);
    assert(!muse_glow_on());
    muse_state_set_asleep(false);
    run(1500);
    assert(muse_glow_on() && s_frame[edge]);

    /* Over a screen that slides in. A slide that the microphone meets ends at once: it wouldn't draw all of the edge. */
    lv_obj_t *home = lv_screen_active();
    for (int late = 0; late < 2; late++) {
        muse_mic_ring_set(!late);
        run(200);
        page = lv_obj_create(NULL);
        lv_obj_remove_style_all(page);
        lv_obj_t *content = lv_obj_create(page);
        lv_obj_remove_style_all(content);
        lv_obj_set_pos(content, 0, 56);
        lv_obj_set_size(content, SIZE, SIZE - 56);
        lv_obj_set_style_bg_color(content, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(content, LV_OPA_COVER, 0);
        lv_screen_load(page);
        muse_charm_slide_in(page, MUSE_CHARM_OPEN);
        run(60);
        assert(muse_charm_sliding());
        muse_mic_ring_set(true);
        run(40);
        assert(muse_charm_sliding() == !late && muse_glow_on());
        assert(late ? s_frame[edge] != 0 : s_frame[SIZE * SIZE / 2 + SIZE - 2] != 0xFFFF);
        run(1500);
        assert(!muse_charm_sliding() && muse_glow_on() && s_frame[edge]);
        lv_screen_load(home);
        lv_obj_delete(page);
        run(200);
    }

    /* A press too short to talk, then nothing left of it. */
    muse_mic_ring_set(false);
    muse_state_set_level(0);
    muse_state_set_mode(MUSE_MODE_IDLE);
    run(1500);
    memcpy(before, s_frame, sizeof(before));
    assert(!muse_glow_on() && !s_frame[edge]);
    muse_mic_ring_set(true);
    run(40);
    assert(muse_glow_on());
    muse_mic_ring_set(false);
    run(40);
    assert(!muse_glow_on() && !memcmp(before, s_frame, SIZE * 8 * sizeof(uint16_t)));
}

static void check_pairing(void)
{
    int x, y;
    ask_to_pair(true);
    see("Pair with Muse");
    assert(muse_ui_query_point("text=Confirm", &x, &y));
    press(x, y, x, y + 160);   /* it slides off */
    press(x, 60, x, 60);
    s_finger_real = false;
    tap("Confirm");
    assert(!s_confirms);
    s_finger_real = true;
    tap("Confirm");
    assert(s_confirms == 1);
    ask_to_pair(false);
    ask_to_compare(123456);
    see("123456");
    assert(!shows("Confirm"));
    s_finger_real = false;
    tap(MUSE_CHARM_ICON_CHECK);
    assert(!s_compared);
    s_finger_real = true;
    tap(MUSE_CHARM_ICON_CHECK);
    assert(s_compared == 123456);
    ask_to_compare(0);
}

static void check_question(void)
{
    ask_a_question();
    press(100, 240, 380, 240);   /* back */
    assert(!muse_options_ui_open());
    tap("Options");
    tap("Salad");
    assert(!muse_options_ui_open() && muse_options_pending());
    muse_options_clear();
    run(1000);
}

/* Each side opens what was chosen for it, from anywhere on Home, and nothing if nothing was. */
static void check_swipes(void)
{
    enum { left, right };
    s_opened_app[0] = '\0';
    press(100, 240, 380, 240);
    press(380, 240, 100, 240);
    assert(!s_opened_app[0]);
    strcpy(s_swipe_opens[left], "timer");
    strcpy(s_swipe_opens[right], MUSE_SCREEN_SETTINGS);
    press(380, 240, 100, 240);
    assert(!strcmp(s_opened_app, "timer") && !s_from_left);
    press(413, 292, 113, 292);   /* from Call, which isn't pressed */
    assert(!strcmp(s_opened_app, "timer") && !muse_call_active());
    press(100, 240, 380, 240);
    assert(!strcmp(s_opened_app, MUSE_SCREEN_SETTINGS) && s_from_left);
    press(240, 400, 240, 200);
    assert(!strcmp(s_opened_app, "apps"));
    s_apps_off = true;   /* Run Apps: Settings still opens */
    press(380, 240, 100, 240);
    assert(!strcmp(s_opened_app, "apps"));
    press(100, 240, 380, 240);
    assert(!strcmp(s_opened_app, MUSE_SCREEN_SETTINGS));
    s_apps_off = false;
}

/* Up from the bottom edge goes home from an app, but not from a game that plays. Quick Settings comes down over both. */
static void check_app_swipes(void)
{
    s_in_app = true;
    for (int game = 0; game < 2; game++) {
        s_game_plays = game;
        s_homes = 0;
        press(240, 470, 240, 300);
        assert(s_homes == !game);
        press(240, 10, 240, 200);
        assert(quick_shown());
        close_quick(MUSE_CHARM_UP);
        run(500);
    }
    s_in_app = s_game_plays = false;
}

static void plug_in(void)
{
    muse_state_set_power(&(muse_power_t){ .battery_pct = 80, .usb = true, .charging = true });
    muse_ui_plugged_in();
    run(500);
}

/* An alarm rings for a minute, soft and then loud. Its alert stays, to be stopped even then. */
static int s_pokes;
static void count_poke(void) { s_pokes++; }
static void check_alarm(void)
{
    muse_state_set_poke_listener(count_poke);
    s_alarm_due = true;
    run(500);
    assert(s_alarm_notes == 1 && s_alarm_volume == 30);
    run(32000);
    assert(s_alarm_notes >= 8 && s_alarm_volume == 70);
    run(60000);
    assert(s_alarm_notes == 15 && !muse_ui_ringing() && !s_snoozed && !s_stopped);
    assert(s_pokes >= 15);   /* the screen can't sleep before the last one: that would end the ringing */
    s_alarm_due = true;   /* the next try takes its place */
    run(500);
    assert(s_alarm_volume == 30);
    tap("Snooze");
    assert(s_snoozed == 1 && !s_stopped);
    s_alarm_due = true;
    run(500);
    tap("Stop");
    assert(s_snoozed == 1 && s_stopped == 1 && !muse_ui_ringing());
}

/* A recording: its sign, its time on Home, which opens the app, and what it refuses. */
static void check_recording(void)
{
    assert(!shows(MUSE_CHARM_ICON_MIC));
    s_recorded = 754;
    run(1500);
    see(MUSE_CHARM_ICON_MIC);
    tap("12:34");
    assert(!strcmp(s_opened_app, "recorder"));
    assert(muse_recorder_refuses());
    run(500);
    see("Stop the recording first.");
    tap("OK");
    s_recorded = -1;
    s_recording_problem = "Insert a microSD card.";
    run(1500);
    see("Recording Stopped");
    tap("OK");
    assert(!shows(MUSE_CHARM_ICON_MIC) && !shows("12:34"));
}

static void check_alerts(void)
{
    plug_in();
    see("Charging");
    run(CHARGING_MS);
    assert(!shows("Charging"));
    /* A timer that ends takes the charging screen's place, and that one's end doesn't close it. */
    plug_in();
    s_due = "Time's Up";
    run(CHARGING_MS + 1000);
    see("Time's Up");
    /* Nothing else takes its place while it rings. */
    plug_in();
    muse_ui_low_battery(true);
    run(1000);
    see("Time's Up");
    show_panel(s_settings);
    tap("Open");
    assert(s_went_home && !settings_shown() && !strcmp(s_opened_app, "timer") && !muse_ui_ringing());
    run(1000);
    see("Battery Low");
    tap("OK");
    run(CHARGING_MS);
    assert(!shows("Charging"));   /* old news */
    /* Two timers: the second waits for the first. */
    s_due = "Time's Up";
    run(500);
    s_due = "Focus Done";
    run(1000);
    see("Time's Up");
    tap("Stop");
    run(500);
    see("Focus Done");
    tap("Stop");
}

static void ask(muse_pass_why_t why)
{
    muse_passcode_request_keypad(why);
    run(500);
}

/* Guest Mode: what is asked of Muse, and what is blocked, gets an alert. Muse says and shows nothing. */
static void check_guest(void)
{
    static const struct { muse_pass_why_t why; const char *title; } ASKS[] = {
        { MUSE_PASS_WHY_TALK, "Muse Is Off" },          { MUSE_PASS_WHY_CALL, "Muse Is Off" },
        { MUSE_PASS_WHY_PHONE_CALL, "Muse Is Off" },    { MUSE_PASS_WHY_UPDATE, "Not Available" },
        { MUSE_PASS_WHY_BLOCKED, "Not Available" },
    };
    assert(muse_passcode_set("1234"));
    ask(MUSE_PASS_WHY_TALK);
    assert(!shows("Muse Is Off") && muse_passcode_take_keypad_request() == MUSE_PASS_WHY_TALK);   /* the keypad's */
    muse_state_set_mode(MUSE_MODE_SPEAKING);
    muse_state_set_caption("A secret");
    run(500);
    see("A secret");
    muse_call_start_from("test");
    assert(muse_call_active());
    assert(muse_passcode_guest_start());
    muse_call_poll();
    assert(!muse_call_active());   /* it ends with the owner's turn */
    run(500);
    assert(!shows("A secret"));
    muse_state_set_own_turn(true);
    ask(MUSE_PASS_WHY_TALK);   /* over a turn it would be closed at once: none, and none after it */
    muse_state_set_mode(MUSE_MODE_IDLE);
    run(1000);
    assert(!shows("Muse Is Off") && !shows("A secret"));
    for (size_t i = 0; i < sizeof(ASKS) / sizeof(ASKS[0]); i++) {
        ask(ASKS[i].why);
        see(ASKS[i].title);
        see("Guest Mode is on.");
        tap("OK");
        assert(!shows(ASKS[i].title));
    }
    enum { x = 413, y = 292 };   /* Call */
    sim_stubs_set_call_available(false);   /* the owner's phone may be away */
    press(x, y, x, y - 200);   /* a swipe that starts on Call: to the apps */
    assert(!shows("Muse Is Off"));
    press(x, y, x, y);
    see("Muse Is Off");
    tap("OK");
    s_due = "Time's Up";   /* a timer rings: its Stop stays */
    run(1000);
    ask(MUSE_PASS_WHY_PHONE_CALL);
    see("Time's Up");
    tap("Stop");
    run(500);
    see("Muse Is Off");
    tap("OK");
    muse_options_t question = { .count = 1, .selected = -1, .widget_id = "widget", .message_id = "guest",
                                .question = "Lunch?", .labels = { "Pasta" } };
    assert(muse_options_publish(&question));
    run(1000);
    assert(!muse_options_ui_open());
    muse_options_clear();
    /* A call from the phone waits as behind the keypad: declined after a minute, so the next one asks again, and opened
     * once Guest Mode ends. */
    for (int ends = 0; ends < 2; ends++) {
        muse_call_client_state(mg_live_call_state_live);
        run(500);
        see("Muse Is Off");
        tap("OK");
        run(ends ? 1000 : 61000);
        if (ends) assert(muse_passcode_check("1234") == MUSE_PASS_RIGHT);
        muse_call_poll();
        assert(muse_call_active() == ends);
    }
    muse_call_end_from("test");
}

static void show_guest_alert(muse_pass_why_t why)
{
    assert(muse_passcode_set("1234") && muse_passcode_guest_start());
    ask(why);
}

int main(int argc, char **argv)
{
    assert(argc == 2 || argc == 3);
    charm_on();
    if (!strcmp(argv[1], "flow")) {
        check_glow();
        check_pairing();
        check_question();
        check_swipes();
        check_app_swipes();
        check_alerts();
        check_alarm();
        check_recording();
        check_guest();
        return 0;
    }
    if (!strcmp(argv[1], "pair")) ask_to_pair(true);
    else if (!strcmp(argv[1], "pair-code")) ask_to_compare(123456);
    else if (!strcmp(argv[1], "question")) ask_a_question();
    else if (!strcmp(argv[1], "guest-muse")) show_guest_alert(MUSE_PASS_WHY_TALK);
    else if (!strcmp(argv[1], "guest-blocked")) show_guest_alert(MUSE_PASS_WHY_BLOCKED);
    else if (!strcmp(argv[1], "recording-home")) s_recorded = 754, run(1500);
    else if (!strcmp(argv[1], "listening-home")) listen_on_home();
    else if (!strcmp(argv[1], "alarm-rings")) s_alarm_due = true, run(500);
    else if (!strcmp(argv[1], "alarm-battery")) s_alarm_set = true, muse_ui_low_battery(true), run(500);
    else assert(!"a scene");
    view_answer(argv[2]);
    return 0;
}
