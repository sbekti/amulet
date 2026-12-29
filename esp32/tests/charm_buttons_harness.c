#include <assert.h>
#include <stdio.h>

#include "muse_board.h"
#include "muse_charm_buttons.h"

#define LEFT MUSE_BTN_AUX_PRESS
#define LEFT_UP MUSE_BTN_AUX_RELEASE
#define MIDDLE MUSE_BTN_POWER_PRESS
#define MIDDLE_UP MUSE_BTN_POWER_RELEASE
#define RIGHT MUSE_BTN_TALK_PRESS
#define RIGHT_UP MUSE_BTN_TALK_RELEASE
#define WAKE MUSE_CHARM_DO_WAKE
#define BACK MUSE_CHARM_DO_BACK
#define HOME MUSE_CHARM_DO_HOME
#define DISMISS MUSE_CHARM_DO_DISMISS
#define SHOT MUSE_CHARM_DO_SHOT

static muse_charm_buttons_t s;
static uint32_t now = UINT32_MAX - 200;   /* the clock wraps during these */
static unsigned does;

static unsigned step(muse_charm_on_t on, unsigned ev, uint32_t ms)
{
    now += ms;
    return muse_charm_buttons(&s, on, ev, now, &does);
}

/* The layout the owner chose: each button's press, on each screen. `passes`: the right one is left to the app or
 * the firmware. */
static const struct {
    muse_charm_on_t on;
    unsigned left, middle_down, middle_up, right;
    bool passes;
} LAYOUT[] = {
    { MUSE_CHARM_ON_DARK, WAKE, WAKE, 0, 0, true },
    { MUSE_CHARM_ON_POWER, MUSE_CHARM_DO_POWER_CLOSE, 0, MUSE_CHARM_DO_POWER_CLOSE, 0, false },
    { MUSE_CHARM_ON_ALERT, DISMISS, 0, DISMISS, DISMISS, false },
    { MUSE_CHARM_ON_PROMPT, MUSE_CHARM_DO_CANCEL, 0, 0, MUSE_CHARM_DO_CONFIRM, false },
    { MUSE_CHARM_ON_KEYPAD, BACK, 0, HOME, 0, true },
    { MUSE_CHARM_ON_SHEET, BACK, 0, BACK, 0, false },
    { MUSE_CHARM_ON_LIGHT, BACK, 0, BACK, MUSE_CHARM_DO_NEXT, false },
    { MUSE_CHARM_ON_APP, 0, 0, HOME, 0, true },
    { MUSE_CHARM_ON_PANEL, BACK, 0, HOME, 0, false },
    { MUSE_CHARM_ON_TALK, BACK, 0, HOME, 0, true },
    { MUSE_CHARM_ON_HOME, 0, 0, MUSE_CHARM_DO_SLEEP, 0, true },
};

static void presses(void)
{
    for (size_t i = 0; i < sizeof(LAYOUT) / sizeof(LAYOUT[0]); i++) {
        muse_charm_on_t on = LAYOUT[i].on;
        assert(step(on, LEFT, 10) == (on == MUSE_CHARM_ON_APP ? LEFT : 0) && does == LAYOUT[i].left);
        assert(!step(on, MUSE_BTN_POWER_PRESS, 10) && does == LAYOUT[i].middle_down);
        assert(!step(on, MUSE_BTN_POWER_RELEASE, 10) && does == LAYOUT[i].middle_up);
        /* A quick press the power chip reports whole. */
        assert(!step(on, MUSE_BTN_POWER_PRESS | MUSE_BTN_POWER_RELEASE, 10));
        assert(does == (LAYOUT[i].middle_down | LAYOUT[i].middle_up));
        assert(step(on, RIGHT, 10) == (LAYOUT[i].passes ? RIGHT : 0) && does == LAYOUT[i].right);
        step(on, RIGHT_UP, 10);
        assert(!step(on, 0, 1000) && !does);
    }
    printf("each button does what the layout says\n");
}

static int sounds(muse_charm_on_t on, unsigned ev)
{
    step(on, ev, 10);
    return (does & MUSE_CHARM_DO_SOUNDS) != 0;
}

static void tap_sound(void)
{
    for (size_t i = 0; i < sizeof(LAYOUT) / sizeof(LAYOUT[0]); i++) {
        muse_charm_on_t on = LAYOUT[i].on;
        bool screen = on == MUSE_CHARM_ON_DARK || on == MUSE_CHARM_ON_HOME;   /* on or off */
        assert(sounds(on, LEFT) == (!screen && on != MUSE_CHARM_ON_APP));   /* an app's presses sound by themselves */
        assert(sounds(on, MUSE_BTN_POWER_PRESS) + sounds(on, MUSE_BTN_POWER_RELEASE) ==
               (!screen && on != MUSE_CHARM_ON_PROMPT));
        assert(sounds(on, RIGHT) == (on == MUSE_CHARM_ON_ALERT || on == MUSE_CHARM_ON_PROMPT || on == MUSE_CHARM_ON_LIGHT));
        assert(!sounds(on, RIGHT_UP));
    }
    assert(!(MUSE_CHARM_DO_SOUNDS & (MUSE_CHARM_DO_TALK | MUSE_CHARM_DO_POWER_HOLD | MUSE_CHARM_DO_POWER_LET_GO)));
    printf("a press that does something sounds once\n");
}

static void holds(void)
{
    static const muse_charm_on_t HELD[] = { MUSE_CHARM_ON_APP, MUSE_CHARM_ON_PANEL, MUSE_CHARM_ON_SHEET };
    for (int i = 0; i < 3; i++) {
        step(HELD[i], RIGHT, 10);
        assert(!step(HELD[i], 0, MUSE_CHARM_HOLD_MS - 1) && !does);
        assert(step(HELD[i], 0, 1) == RIGHT && does == MUSE_CHARM_DO_TALK);
        assert(!step(MUSE_CHARM_ON_TALK, 0, 1000) && !does);   /* once */
        assert(step(MUSE_CHARM_ON_TALK, RIGHT_UP, 10) == RIGHT_UP);
        /* Let go in time: a press. */
        step(HELD[i], RIGHT, 10);
        assert(step(HELD[i], RIGHT_UP, MUSE_CHARM_HOLD_MS) == RIGHT_UP && !does);
        assert(!step(HELD[i], 0, 1000) && !does);
        /* An alert came up under the finger. */
        step(HELD[i], RIGHT, 10);
        step(MUSE_CHARM_ON_ALERT, 0, 100);
        assert(!step(HELD[i], 0, 1000) && !does);
        step(HELD[i], RIGHT_UP, 10);
    }
    printf("a hold talks to Muse, once\n");

    for (size_t i = 0; i < sizeof(LAYOUT) / sizeof(LAYOUT[0]); i++) {
        step(LAYOUT[i].on, MUSE_BTN_POWER_PRESS, 10);
        unsigned also = LAYOUT[i].on == MUSE_CHARM_ON_ALERT ? DISMISS : 0;   /* it doesn't ring on under the menu */
        assert(!step(LAYOUT[i].on, MUSE_BTN_POWER_LONG, 2000) && does == (MUSE_CHARM_DO_POWER_HOLD | also));
        assert(!step(MUSE_CHARM_ON_POWER, MUSE_BTN_POWER_RELEASE, 500) && does == MUSE_CHARM_DO_POWER_LET_GO);
    }
    printf("holding the middle one only opens the power menu\n");
}

static void screenshot(void)
{
    for (size_t i = 0; i < sizeof(LAYOUT) / sizeof(LAYOUT[0]); i++) {
        muse_charm_on_t on = LAYOUT[i].on;
        if (on == MUSE_CHARM_ON_DARK) continue;
        /* Middle, then left, let go in either order. An app hears nothing of it. */
        for (int left_first = 0; left_first < 2; left_first++) {
            assert(!step(on, MIDDLE, 10) && !does);
            assert(!step(on, LEFT, 200) && does == SHOT);
            assert(!step(on, left_first ? LEFT_UP : MIDDLE_UP, 50) && !does);
            assert(!step(on, left_first ? MIDDLE_UP : LEFT_UP, 50) && !does);
        }
        /* Both in one reading, also with the releases. */
        assert(!step(on, MIDDLE | LEFT, 10) && does == SHOT);
        assert(!step(on, MIDDLE_UP | LEFT_UP, 10) && !does);
        assert(!step(on, MIDDLE | LEFT | MIDDLE_UP | LEFT_UP, 10) && does == SHOT);
        /* Middle stays down: no power menu, and left again takes another. */
        step(on, MIDDLE, 10);
        step(on, LEFT, 100);
        assert(!step(on, LEFT_UP, 100) && !does);
        assert(!step(on, LEFT, 100) && does == SHOT);
        assert(!step(on, LEFT_UP, 100) && !does);
        assert(!step(on, MUSE_BTN_POWER_LONG, 2000) && !does);
        assert(!step(on, MIDDLE_UP, 100) && !does);
        /* The next presses are as ever. */
        assert(step(on, LEFT, 10) == (on == MUSE_CHARM_ON_APP ? LEFT : 0) && does == LAYOUT[i].left);
        assert(step(on, LEFT_UP, 10) == LEFT_UP && !does);
        assert(!step(on, MIDDLE, 10) && does == LAYOUT[i].middle_down);
        assert(!step(on, MIDDLE_UP, 10) && does == LAYOUT[i].middle_up);
        /* Left first is Back, and middle does its own. */
        assert(step(on, LEFT, 10) == (on == MUSE_CHARM_ON_APP ? LEFT : 0) && does == LAYOUT[i].left);
        assert(!step(on, MIDDLE, 50) && does == LAYOUT[i].middle_down);
        assert(step(on, LEFT_UP, 10) == LEFT_UP && !does);
        assert(!step(on, MIDDLE_UP, 10) && does == LAYOUT[i].middle_up);
    }
    /* Not in the dark, nor with the press that lit the screen, nor once the power menu is up. */
    assert(!step(MUSE_CHARM_ON_DARK, MIDDLE | LEFT, 10) && does == WAKE);
    step(MUSE_CHARM_ON_HOME, MIDDLE_UP | LEFT_UP, 10);
    assert(!step(MUSE_CHARM_ON_DARK, MIDDLE, 10) && does == WAKE);
    assert(!step(MUSE_CHARM_ON_PANEL, LEFT, 200) && does == BACK);
    assert(step(MUSE_CHARM_ON_PANEL, LEFT_UP, 10) == LEFT_UP);
    assert(!step(MUSE_CHARM_ON_PANEL, MIDDLE_UP, 10) && !does);
    step(MUSE_CHARM_ON_PANEL, MIDDLE, 10);
    step(MUSE_CHARM_ON_PANEL, MUSE_BTN_POWER_LONG, 2000);
    assert(!step(MUSE_CHARM_ON_POWER, LEFT, 100) && does == MUSE_CHARM_DO_POWER_CLOSE);
    step(MUSE_CHARM_ON_PANEL, LEFT_UP, 10);
    assert(!step(MUSE_CHARM_ON_PANEL, MIDDLE_UP, 10) && does == MUSE_CHARM_DO_POWER_LET_GO);
    assert(SHOT & MUSE_CHARM_DO_SOUNDS);
    printf("left while middle is down takes a screenshot, and nothing else\n");
}

int main(void)
{
    presses();
    tap_sound();
    holds();
    screenshot();
    return 0;
}
