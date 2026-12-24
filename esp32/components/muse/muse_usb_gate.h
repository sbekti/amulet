#pragma once

#include <stdbool.h>
#include <string.h>

/*
 * Whether the charm's USB console may run a line (a single-key command: ""). Debugging is its owner's to allow, as over
 * Wi-Fi: Developer on and the charm unlocked. A charm that isn't set up has no owner yet. A locked one takes only what
 * the passcode's device tests need: which passcode screen shows, opening the keypad and typing on it, never its Forgot
 * Passcode.
 */
static inline bool muse_usb_allows(const char *line, bool set_up, bool developer, bool locked, bool keypad_up)
{
    if (!strcmp(line, "status") || !strcmp(line, "version")) return true;
    if (!locked) return developer || !set_up;
    if (!developer) return false;
    if (!strncmp(line, "tap=pass.", 9)) return line[9] >= '0' && line[9] <= '9' && !line[10];
    if (!strncmp(line, "press=", 6)) return !keypad_up;
    return !strcmp(line, "wake") || !strcmp(line, "wake?") || !strcmp(line, "page?") || !strcmp(line, "pass") || !strncmp(line, "ui.idle", 7);
}
