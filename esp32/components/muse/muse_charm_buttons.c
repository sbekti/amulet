#include "muse_charm_buttons.h"

#include "muse_board.h"

static unsigned left(muse_charm_on_t on)
{
    switch (on) {
    case MUSE_CHARM_ON_DARK: return MUSE_CHARM_DO_WAKE;
    case MUSE_CHARM_ON_POWER: return MUSE_CHARM_DO_POWER_CLOSE;
    case MUSE_CHARM_ON_ALERT: return MUSE_CHARM_DO_DISMISS;
    case MUSE_CHARM_ON_PROMPT: return MUSE_CHARM_DO_CANCEL;
    case MUSE_CHARM_ON_HOME: return 0;
    default: return MUSE_CHARM_DO_BACK;
    }
}

/* On its release: a hold opens the power menu instead, and left before that takes a screenshot. */
static unsigned middle(muse_charm_on_t on)
{
    switch (on) {
    case MUSE_CHARM_ON_POWER: return MUSE_CHARM_DO_POWER_CLOSE;
    case MUSE_CHARM_ON_ALERT: return MUSE_CHARM_DO_DISMISS;
    case MUSE_CHARM_ON_DARK:   /* its press lit it */
    case MUSE_CHARM_ON_PROMPT: return 0;
    case MUSE_CHARM_ON_HOME: return MUSE_CHARM_DO_SLEEP;
    case MUSE_CHARM_ON_LIGHT:
    case MUSE_CHARM_ON_SHEET: return MUSE_CHARM_DO_BACK;
    default: return MUSE_CHARM_DO_HOME;
    }
}

/* Where the right one, pressed, is nobody's, and held, Muse's. */
static bool only_hold_talks(muse_charm_on_t on)
{
    return on == MUSE_CHARM_ON_PANEL || on == MUSE_CHARM_ON_SHEET;
}

unsigned muse_charm_buttons(muse_charm_buttons_t *b, muse_charm_on_t on, unsigned ev, uint32_t now_ms, unsigned *does)
{
    *does = 0;
    if (ev & MUSE_BTN_POWER_PRESS) {   /* before left: one poll may have both */
        b->power_down = on != MUSE_CHARM_ON_DARK;
        b->power_held = b->shot = false;
        b->power_does = middle(on);
        *does |= on == MUSE_CHARM_ON_DARK ? MUSE_CHARM_DO_WAKE : 0;
    }
    if (ev & MUSE_BTN_AUX_PRESS) {
        b->shot_left = b->power_down && on != MUSE_CHARM_ON_DARK;
        if (b->shot_left) {
            b->shot = true;
            *does |= MUSE_CHARM_DO_SHOT;
            ev &= ~MUSE_BTN_AUX_PRESS;
        } else if (on != MUSE_CHARM_ON_APP) {   /* an app goes back by itself */
            *does |= left(on);
            ev &= ~MUSE_BTN_AUX_PRESS;
        }
    }
    if (ev & MUSE_BTN_AUX_RELEASE && b->shot_left) {
        b->shot_left = false;
        ev &= ~MUSE_BTN_AUX_RELEASE;
    }
    if (ev & MUSE_BTN_POWER_LONG && !b->shot) {
        b->power_down = false;
        b->power_held = true;
        *does |= MUSE_CHARM_DO_POWER_HOLD | (on == MUSE_CHARM_ON_ALERT ? MUSE_CHARM_DO_DISMISS : 0);
    }
    if (ev & MUSE_BTN_POWER_RELEASE) {
        if (!b->shot) *does |= b->power_held ? MUSE_CHARM_DO_POWER_LET_GO : b->power_does;
        b->power_down = b->power_held = b->shot = false;
        b->power_does = 0;
    }
    ev &= ~(MUSE_BTN_POWER_PRESS | MUSE_BTN_POWER_LONG | MUSE_BTN_POWER_RELEASE);

    if (ev & MUSE_BTN_TALK_PRESS) {
        b->talk_waits = on == MUSE_CHARM_ON_APP || only_hold_talks(on);
        b->talk_at = now_ms;
        *does |= on == MUSE_CHARM_ON_ALERT ? MUSE_CHARM_DO_DISMISS : on == MUSE_CHARM_ON_PROMPT ? MUSE_CHARM_DO_CONFIRM
                 : on == MUSE_CHARM_ON_LIGHT ? MUSE_CHARM_DO_NEXT : 0;
        if (on == MUSE_CHARM_ON_POWER || on == MUSE_CHARM_ON_ALERT || on == MUSE_CHARM_ON_PROMPT ||
            on == MUSE_CHARM_ON_LIGHT || only_hold_talks(on)) {
            ev &= ~MUSE_BTN_TALK_PRESS;
        }
    }
    if (ev & MUSE_BTN_TALK_RELEASE) {
        b->talk_waits = false;
    } else if (b->talk_waits && on != MUSE_CHARM_ON_APP && !only_hold_talks(on)) {
        b->talk_waits = false;   /* something came up over it */
    } else if (b->talk_waits && now_ms - b->talk_at >= MUSE_CHARM_HOLD_MS) {
        b->talk_waits = false;
        *does |= MUSE_CHARM_DO_TALK;
        ev |= MUSE_BTN_TALK_PRESS;
    }
    return ev;
}
