/* The app view (muse_app_view.c) on this LVGL: Muse's face goes over an app while the passcode locks the charm and for
 * a talk turn, no button reaches the app meanwhile, and the app is back afterwards. */
#undef NDEBUG
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "esp_err.h"
#include "esp_timer.h"

/* The holds' timers: none runs out here. */
typedef void *esp_timer_handle_t;
typedef struct {
    void (*callback)(void *arg);
    const char *name;
} esp_timer_create_args_t;
static esp_err_t esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out)
{
    *out = (void *)args->name;
    return ESP_OK;
}
static esp_err_t esp_timer_start_once(esp_timer_handle_t t, uint64_t us) { (void)t; (void)us; return ESP_OK; }
static esp_err_t esp_timer_stop(esp_timer_handle_t t) { (void)t; return ESP_OK; }

static void task_delay(int ms);
#define vTaskDelay task_delay
#include "../../components/muse/muse_app_view.c"

#define SIZE 480

static const muse_board_t BOARD = { .width = SIZE, .height = SIZE, .touch = true, .aux_button = "BOOT",
                                    .talk_button = "KEY3" };
const muse_board_t *muse_board;

static uint8_t s_draw[SIZE * 64 * 2];
static int64_t s_us;
static bool s_locked;
static muse_mode_t s_mode = MUSE_MODE_IDLE;
static int s_presses, s_releases, s_exits;

static bool display_lock(int ms) { (void)ms; return true; }
static void display_unlock(void) {}
int64_t esp_timer_get_time(void) { return s_us; }
size_t muse_sim_strlcpy(char *dst, const char *src, size_t cap) { return (size_t)snprintf(dst, cap, "%s", src); }
void esp_log_write(esp_log_level_t level, const char *tag, const char *format, ...) { (void)level; (void)tag; (void)format; }
bool muse_passcode_locked(void) { return s_locked; }
muse_mode_t muse_state_mode(float *t) { (void)t; return s_mode; }
static muse_dim_look_t s_dim;
bool muse_state_asleep(void) { return false; }
muse_dim_look_t muse_state_dim(void) { return s_dim; }
void muse_state_set_asleep(bool asleep) { (void)asleep; }
void muse_state_poke(void) {}
bool muse_voice_in_call(void) { return false; }
muse_link_state_t muse_link_state(void) { return MUSE_LINK_ONLINE; }
bool muse_local_press_prompting(void) { return false; }
void muse_ui_uncovered(muse_charm_move_t move) { (void)move; }
void muse_ui_close_panels(muse_charm_move_t move) { (void)move; }
void muse_charm_slide_in(lv_obj_t *screen, muse_charm_move_t move) { (void)screen; (void)move; }

static void input(int type, int a, int b)
{
    (void)a;
    s_presses += type == MUSE_APP_EV_BUTTON && b == MUSE_APP_BTN_DOWN;
    s_releases += type == MUSE_APP_EV_BUTTON && b == MUSE_APP_BTN_UP;
}
static int s_reason, s_closes_in_ms = -1;   /* the app closes this long after it's told to, or never */
static void leave(int reason) { s_reason = reason; s_exits++; }
static void task_delay(int ms)
{
    s_us += ms * 1000;
    if (s_exits && s_closes_in_ms > 0 && (s_closes_in_ms -= ms) <= 0) muse_app_view_close();
}

static uint32_t now(void) { return (uint32_t)(s_us / 1000); }
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) { (void)a; (void)px; lv_display_flush_ready(d); }

static void frame(void)
{
    s_us += 33000;
    muse_app_view_cover_tick();
}

static bool app_shows(void) { return !lv_obj_has_flag(s_root, LV_OBJ_FLAG_HIDDEN); }

int main(void)
{
    static muse_board_t board;
    board = BOARD;
    board.display_lock = display_lock;
    board.display_unlock = display_unlock;
    muse_board = &board;
    lv_init();
    lv_tick_set_cb(now);
    lv_display_t *d = lv_display_create(SIZE, SIZE);
    lv_display_set_buffers(d, s_draw, NULL, sizeof s_draw, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, flush);

    const muse_app_view_cbs_t cbs = { .input = input, .exit = leave };
    assert(muse_app_view_open(&cbs));
    muse_app_view_set_app(true, false, false);
    frame();
    assert(app_shows() && muse_app_view_tick());
    assert(!muse_app_view_buttons(MUSE_BTN_AUX_PRESS) && !muse_app_view_buttons(MUSE_BTN_AUX_RELEASE));
    assert(s_presses == 1 && s_releases == 1);

    assert(!muse_app_view_game_controls());
    muse_app_view_set_game_controls(true);
    muse_app_view_set_app(true, false, true);   /* another wish of the same app */
    assert(muse_app_view_game_controls());
    for (int late = 0; late < 2; late++) {
        muse_app_view_set_app(false, false, false);   /* it stops, and saves */
        if (late) muse_app_view_set_game_controls(true);
        assert(!muse_app_view_game_controls());
        muse_app_view_set_app(true, false, false);   /* the next one, in the same view */
        assert(!muse_app_view_game_controls());
        muse_app_view_set_game_controls(true);   /* and on from here, for what covers it */
    }
    printf("ok  a game keeps the button and the edge until it stops\n");

    assert(!muse_app_view_buttons(MUSE_BTN_TALK_PRESS) && s_presses == 2);   /* held as it locks */
    s_locked = true;
    frame();
    assert(!app_shows() && !muse_app_view_tick() && muse_app_view_app_running());
    assert(muse_app_view_buttons(MUSE_BTN_AUX_PRESS) == MUSE_BTN_AUX_PRESS && s_presses == 2);
    assert(!muse_app_view_buttons(MUSE_BTN_TALK_RELEASE) && s_releases == 2);
    const unsigned all = MUSE_BTN_AUX_PRESS | MUSE_BTN_AUX_RELEASE | MUSE_BTN_TALK_PRESS | MUSE_BTN_TALK_RELEASE;
    assert(muse_app_view_buttons(all) == all && s_presses == 2 && s_releases == 2 && !s_exits);
    printf("ok  locked, the face is over the app, and a press isn't the app's\n");

    s_dim = MUSE_DIM_APP;
    frame();
    frame();
    assert(app_shows());
    s_dim = MUSE_DIM_NONE;
    frame();
    assert(!app_shows());
    printf("ok  locked and dim, its always-on look stays, until the screen is lit\n");

    assert(muse_app_view_open(&cbs) && !app_shows());   /* what comes in its place, the apps list say */
    s_locked = false;
    frame();
    assert(app_shows() && muse_app_view_tick());
    printf("ok  unlocked, it's back\n");

    muse_app_view_talk();
    s_mode = MUSE_MODE_LISTENING;
    frame();
    assert(!app_shows());
    s_mode = MUSE_MODE_IDLE;
    s_us += TALK_STAY_US / 2;
    frame();
    assert(!app_shows());
    s_locked = true;
    s_us += TALK_STAY_US;
    frame();
    frame();
    assert(!muse_app_view_talking() && !app_shows());   /* the turn is over, the lock isn't */
    s_locked = false;
    frame();
    assert(app_shows());
    printf("ok  a talk turn's face goes a while after it, but not while locked\n");

    muse_app_view_talk();
    frame();
    assert(muse_app_view_power() && s_exits == 1 && !app_shows());
    muse_app_view_close();
    frame();
    assert(!muse_app_view_is_open() && !s_root);
    printf("ok  going home from there, it doesn't come back\n");

    assert(muse_app_view_open(&cbs));
    s_closes_in_ms = 500;   /* it saves first */
    int64_t from = s_us;
    muse_app_view_finish();
    assert(!muse_app_view_is_open() && s_reason == MUSE_APP_STOP_UPDATE && s_us - from == 500 * 1000);
    from = s_us;
    muse_app_view_finish();   /* nothing is open: no wait */
    assert(s_us == from);
    assert(muse_app_view_open(&cbs));
    muse_app_view_finish();   /* it hangs */
    assert(muse_app_view_is_open() && s_us - from == FINISH_MS * 1000);
    printf("ok  a restart waits for an app to save, but not for one that hangs\n");
    return 0;
}
