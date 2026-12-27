/* The charm's Recovery (main/recovery.c), worked with its buttons and a finger. The charm's functions behind it are stand-ins that
 * say what was asked of them. */
#undef NDEBUG
#include <setjmp.h>

#include "../../main/recovery.c"

#include "charm_sim.h"

static jmp_buf s_left;              /* a restart, or off */
static const char *s_asked = "";
static bool s_failed, s_key, s_usb, s_opened;
static int s_light;

static void __attribute__((noreturn)) left(const char *how) { s_asked = how; longjmp(s_left, 1); }

/* ---- The charm ---- */

static esp_err_t ok(void) { return ESP_OK; }
static lv_display_t *display_start(lv_indev_t **touch) { s_opened = true; *touch = lv_indev_get_next(NULL); return lv_display_get_default(); }
static bool display_lock(int ms) { (void)ms; return true; }
static void display_unlock(void) {}
static void set_brightness(int pct) { s_light = pct; }
static bool safe_key(void) { return s_key; }
static esp_err_t read_power(muse_power_t *p) { p->battery_pct = 80; p->usb = s_usb; return ESP_OK; }
static esp_err_t power_off(void) { if (s_usb) return ESP_FAIL; left("off"); }
static unsigned poll_buttons(void);
static const muse_board_t CHARM = {
    .width = SIZE, .height = SIZE, .init = ok, .display_start = display_start, .display_lock = display_lock, .display_unlock = display_unlock,
    .set_brightness = set_brightness, .safe_key = safe_key, .poll_buttons = poll_buttons, .read_power = read_power, .power_off = power_off,
};
const muse_board_t *muse_board_get(void) { return &CHARM; }

static const char *s_version, *s_other;
static esp_app_desc_t s_desc;
const esp_app_desc_t *esp_app_get_description(void) { strcpy(s_desc.version, s_version); return &s_desc; }
void charm_status(charm_status_t *out) { *out = (charm_status_t){ 0 }; strcpy(out->other, s_other); }
bool charm_select_other(void) { left("switch"); }
bool charm_request_reset(charm_action_t action) { left(action == CHARM_ERASE ? "erase" : "preferences"); }
muse_boot_mode_t muse_bootguard_mode(void) { return s_failed ? MUSE_BOOT_SAFE : MUSE_BOOT_NORMAL; }
muse_boot_why_t muse_bootguard_safe_why(void) { return s_failed ? MUSE_BOOT_WHY_CRASHES : MUSE_BOOT_WHY_NONE; }
bool muse_bootguard_leave_safe(const char *why) { (void)why; if (s_failed) left("start after crashes"); return false; }
bool muse_bootguard_reenable(void) { return true; }
bool muse_bootguard_usb_recovery(void) { return false; }
void muse_restart(muse_restart_why_t why) { (void)why; left("start"); }
void esp_log_write(esp_log_level_t level, const char *tag, const char *format, ...) {}
static esp_reset_reason_t s_reset = ESP_RST_POWERON;
esp_reset_reason_t esp_reset_reason(void) { return s_reset; }
esp_err_t muse_input_safe_console_start(void) { return ESP_OK; }
static const esp_partition_t SLOTS[] = { { .label = "ota_0" }, { .label = "ota_1" } };
const esp_partition_t *esp_ota_get_running_partition(void) { return &SLOTS[0]; }
const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *from) { (void)from; return &SLOTS[1]; }
esp_err_t esp_ota_get_state_partition(const esp_partition_t *p, esp_ota_img_states_t *state) { (void)p; *state = ESP_OTA_IMG_VALID; return ESP_OK; }

/* ---- Time: the charm waits for its buttons, and the person's steps wait for the charm ---- */

static void run(int ms)
{
    for (; ms > 0; ms -= 10) { s_now += 10; lv_timer_handler(); }
}

/* The steps are a list of what to do at each wait, so that menu()'s own loop goes on between them. */
typedef struct { enum { END, KEY, TAP_ON, SEE, UNSEEN, WAIT, LIGHT, SAVE } what; const char *text; int n; } step_t;
static const step_t *s_step;
static int s_wait;
static const char *s_path;

void vTaskDelay(TickType_t ticks) { run((int)ticks * portTICK_PERIOD_MS); }
TickType_t xTaskGetTickCount(void) { return s_now / portTICK_PERIOD_MS; }

static unsigned poll_buttons(void)
{
    static unsigned release;
    unsigned edges = release;
    release = 0;
    s_key = false;   /* let go */
    if (edges || (s_wait -= 10) > 0) return edges;
    const step_t *step = s_step++;
    s_wait = 50;   /* the page that comes of it */
    switch (step->what) {
    case KEY:
        if (step->n == MUSE_BTN_POWER_PRESS) {   /* held for text's sake: "3 s" */
            if (step->text) s_wait = 3200; else release = MUSE_BTN_POWER_RELEASE;
        }
        return step->n;
    case TAP_ON: tap(step->text); break;
    case SEE: see(step->text); break;
    case UNSEEN: assert(!shows(step->text)); break;
    case WAIT: s_wait = step->n; break;
    case LIGHT: assert(s_light == step->n); break;
    case SAVE: view_answer(s_path); left("picture");
    default: assert(!"left by now");
    }
    return 0;
}

static void recovery(bool failed, const char *version, const char *other, const step_t *steps, const char *ends)
{
    s_failed = failed;
    s_key = !failed;
    s_version = version;
    s_other = other;
    s_step = steps;
    s_wait = 0;
    lv_obj_clean(lv_screen_active());
    lv_display_trigger_activity(NULL);
    if (!setjmp(s_left)) charm_recovery();
    if (strcmp(s_asked, ends)) fprintf(stderr, "%s, not %s\n", s_asked, ends), abort();
}

#define RIGHT { KEY, NULL, MUSE_BTN_TALK_PRESS }
#define LEFT { KEY, NULL, MUSE_BTN_AUX_PRESS }
#define MIDDLE { KEY, NULL, MUSE_BTN_POWER_PRESS }
#define STEPS(...) (const step_t[]){ { WAIT, NULL, 400 }, __VA_ARGS__, { END } }
#define DEV "1.15.0+g04a8d1f2"

static void flow(void)
{
    s_version = "1.14.0";
    charm_recovery();   /* without its button held, nothing */
    assert(!s_opened);
    /* Opened on purpose: the first row starts it. */
    recovery(false, "1.14.0", DEV, STEPS({ SEE, "Start Normally" }, { SEE, "Stable 1.14.0" }, { UNSEEN, "The charm kept restarting. Nothing was erased." }, MIDDLE), "start");
    recovery(false, "1.14.0", DEV, STEPS({ TAP_ON, "Start Normally" }), "start");
    /* After a dev version's crashes the way back is first. A stable one tries again first. */
    recovery(true, DEV, "1.14.0", STEPS({ SEE, "The charm kept restarting. Nothing was erased." }, MIDDLE, { SEE, "Stable 1.14.0\nKeeps your data." }, MIDDLE), "switch");
    recovery(true, DEV, "1.14.0", STEPS(RIGHT, MIDDLE), "start after crashes");
    recovery(true, "1.14.0", DEV, STEPS(MIDDLE), "start after crashes");
    /* Without another version there is nothing to switch to. */
    recovery(false, "1.14.0", "", STEPS({ UNSEEN, "Switch to Dev" }, RIGHT, MIDDLE, { SEE, "Reset Options" }, { SEE, "Reset Preferences" }, LEFT, { SEE, "Recovery" }, MIDDLE), "start");
    /* Cancel changes nothing, with either. */
    recovery(false, "1.14.0", DEV, STEPS({ TAP_ON, "Switch to Dev" }, { TAP_ON, "Cancel" }, RIGHT, MIDDLE, RIGHT, MIDDLE, { SEE, "Start Normally" }, MIDDLE), "start");
    /* What erases needs a choice first, and the last of it a hold of 3 s. */
    recovery(false, "1.14.0", DEV, STEPS({ TAP_ON, "Reset Options" }, MIDDLE, { SEE, "Reset Preferences" }, RIGHT, MIDDLE, { SEE, "Reset Preferences?" }, MIDDLE,
                                         { SEE, "Reset" }, RIGHT, MIDDLE), "preferences");
    recovery(false, "1.14.0", DEV, STEPS({ TAP_ON, "Reset Options" }, { TAP_ON, "Factory Reset" }, { TAP_ON, "Hold to Erase (3 s)" }, { SEE, "Erase This Charm?" },
                                         RIGHT, RIGHT, MIDDLE, { SEE, "Erase This Charm?" }, { KEY, "3 s", MUSE_BTN_POWER_PRESS }), "erase");
    /* It crashed while its screen started: not again. It powers off. */
    s_reset = ESP_RST_PANIC;
    s_starting = IN_SCREEN;
    s_opened = false;
    recovery(true, DEV, "1.14.0", STEPS(MIDDLE), "off");
    assert(!s_opened);
    s_reset = ESP_RST_POWERON;
    /* Two minutes alone: off. On a cable it can't: dark, and a press only wakes it. */
    recovery(false, "1.14.0", DEV, STEPS({ WAIT, NULL, 3 * 60 * 1000 }, { SEE, "off by now" }), "off");
    s_usb = true;
    recovery(false, "1.14.0", DEV, STEPS({ LIGHT, NULL, BRIGHTNESS }, { WAIT, NULL, 5 * 60 * 1000 }, { LIGHT, NULL, 0 }, MIDDLE, { LIGHT, NULL, BRIGHTNESS },
                                         { SEE, "Start Normally" }, MIDDLE), "start");
    s_usb = false;
}

int main(int argc, char **argv)
{
    assert(argc == 2 || argc == 3);
    glass_on();
    if (!strcmp(argv[1], "flow")) {
        flow();
        return 0;
    }
    s_path = argv[2];
    bool failed = !strncmp(argv[1], "recovery-failed", 15), dev = !strcmp(argv[1], "recovery-failed");
    const step_t *more = STEPS(RIGHT, RIGHT, RIGHT, RIGHT, RIGHT, { SAVE }), *info = STEPS(RIGHT, RIGHT, RIGHT, RIGHT, MIDDLE, { SAVE }),
                 *erase = STEPS({ TAP_ON, "Reset Options" }, { TAP_ON, "Factory Reset" }, RIGHT, { SAVE }), *first = STEPS({ SAVE });
    recovery(failed, dev ? DEV : "1.14.0", dev ? "1.14.0" : DEV, !strcmp(argv[1], "recovery-more") ? more :
             !strcmp(argv[1], "recovery-info") ? info : !strcmp(argv[1], "recovery-erase") ? erase : first, "picture");
    return 0;
}
