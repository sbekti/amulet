#pragma once

/*
 * What the charm's three buttons do, pure C (tests/test_charm_buttons.py;
 * docs/superpowers/specs/2026-12-22-buttons-design.md): left (BOOT, aux) is
 * Back, middle (PWR, power) is Home, right (KEY3, talk) is the screen's main
 * action, and Muse while it's held. Left while middle is down takes a
 * screenshot.
 */

#include <stdbool.h>
#include <stdint.h>

#define MUSE_CHARM_HOLD_MS 500   /* Wear's press and hold */

/* What a press lands on, the topmost first. */
typedef enum {
    MUSE_CHARM_ON_DARK,     /* the screen off or dim */
    MUSE_CHARM_ON_POWER,    /* the power menu */
    MUSE_CHARM_ON_ALERT,    /* an alert, or the charging screen */
    MUSE_CHARM_ON_PROMPT,   /* pairing, or an update over Bluetooth */
    MUSE_CHARM_ON_KEYPAD,   /* the passcode's screens */
    MUSE_CHARM_ON_LIGHT,    /* the flashlight */
    MUSE_CHARM_ON_SHEET,    /* the volume's or brightness's card, or Muse's choices: over what shows, which stays */
    MUSE_CHARM_ON_APP,
    MUSE_CHARM_ON_PANEL,    /* Settings, Quick Settings, the Apps list */
    MUSE_CHARM_ON_TALK,     /* Muse's face over an app or the list, for a turn begun there */
    MUSE_CHARM_ON_HOME,
} muse_charm_on_t;

/* What the caller does, as bits. */
enum {
    MUSE_CHARM_DO_WAKE = 1 << 0,
    MUSE_CHARM_DO_SLEEP = 1 << 1,
    MUSE_CHARM_DO_BACK = 1 << 2,
    MUSE_CHARM_DO_HOME = 1 << 3,
    MUSE_CHARM_DO_DISMISS = 1 << 4,      /* the alert */
    MUSE_CHARM_DO_CONFIRM = 1 << 5,      /* the prompt */
    MUSE_CHARM_DO_CANCEL = 1 << 6,
    MUSE_CHARM_DO_TALK = 1 << 7,         /* held long enough: Muse's from here, its release too */
    MUSE_CHARM_DO_POWER_HOLD = 1 << 8,   /* the power menu opens */
    MUSE_CHARM_DO_POWER_LET_GO = 1 << 9,
    MUSE_CHARM_DO_POWER_CLOSE = 1 << 10,
    MUSE_CHARM_DO_SHOT = 1 << 11,
    MUSE_CHARM_DO_NEXT = 1 << 12,        /* the flashlight's next light */
    /* With Tap Sound on, these sound. Not the screen going on or off, nor a hold: Muse would hear it. */
    MUSE_CHARM_DO_SOUNDS = MUSE_CHARM_DO_BACK | MUSE_CHARM_DO_HOME | MUSE_CHARM_DO_DISMISS | MUSE_CHARM_DO_CONFIRM |
                           MUSE_CHARM_DO_CANCEL | MUSE_CHARM_DO_POWER_CLOSE | MUSE_CHARM_DO_SHOT |
                           MUSE_CHARM_DO_NEXT,
};

typedef struct {
    bool talk_waits;        /* talk went down where only a hold talks */
    uint32_t talk_at;       /* when, ms */
    bool power_down;        /* on a lit screen, before its long press: left now takes a screenshot */
    bool power_held;        /* past its long press */
    unsigned power_does;    /* on its release */
    bool shot;              /* power's press took a screenshot, and does no more */
    bool shot_left;         /* left's press too */
} muse_charm_buttons_t;

/* One poll's edges (MUSE_BTN_*) with `on` showing. Returns the edges that go on to the app or the firmware as they
 * would without this, and sets *does. */
unsigned muse_charm_buttons(muse_charm_buttons_t *b, muse_charm_on_t on, unsigned ev, uint32_t now_ms, unsigned *does);
