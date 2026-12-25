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

/* On its release: a hold opens the power menu instead. */
static unsigned middle(muse_charm_on_t on)
{
    switch (on) {
    case MUSE_CHARM_ON_POWER: return MUSE_CHARM_DO_POWER_CLOSE;
    case MUSE_CHARM_ON_DARK:
    case MUSE_CHARM_ON_ALERT:   /* both acted on the press */
    case MUSE_CHARM_ON_PROMPT: return 0;
    case MUSE_CHARM_ON_HOME: return MUSE_CHARM_DO_SLEEP;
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
    if (ev & MUSE_BTN_AUX_PRESS && on != MUSE_CHARM_ON_APP) {   /* an app goes back by itself */
        *does |= left(on);
        ev &= ~MUSE_BTN_AUX_PRESS;
    }

    if (ev & MUSE_BTN_POWER_PRESS) {
        b->power_held = false;
        b->power_does = middle(on);
        *does |= on == MUSE_CHARM_ON_DARK ? MUSE_CHARM_DO_WAKE : on == MUSE_CHARM_ON_ALERT ? MUSE_CHARM_DO_DISMISS : 0;
    }
    if (ev & MUSE_BTN_POWER_LONG) {
        b->power_held = true;
        *does |= MUSE_CHARM_DO_POWER_HOLD;
    }
    if (ev & MUSE_BTN_POWER_RELEASE) {
        *does |= b->power_held ? MUSE_CHARM_DO_POWER_LET_GO : b->power_does;
        b->power_held = false;
        b->power_does = 0;
    }
    ev &= ~(MUSE_BTN_POWER_PRESS | MUSE_BTN_POWER_LONG | MUSE_BTN_POWER_RELEASE);

    if (ev & MUSE_BTN_TALK_PRESS) {
        b->talk_waits = on == MUSE_CHARM_ON_APP || only_hold_talks(on);
        b->talk_at = now_ms;
        *does |= on == MUSE_CHARM_ON_ALERT ? MUSE_CHARM_DO_DISMISS : on == MUSE_CHARM_ON_PROMPT ? MUSE_CHARM_DO_CONFIRM : 0;
        if (on == MUSE_CHARM_ON_POWER || on == MUSE_CHARM_ON_ALERT || on == MUSE_CHARM_ON_PROMPT ||
            only_hold_talks(on)) {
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
