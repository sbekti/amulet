# Always-on dim look: design

Part 2 of 3 for the Waveshare ESP32-S3-Touch-AMOLED-2.16 profile (`sdkconfig.amulet`). Part 1 put
WebAssembly apps and the apps list on the board (`CONFIG_MUSE_APPS_NAV`). Part 3, a Pomodoro app, is
the first app to use what this part adds.

## Intent

The board sits on a desk, often on its charger. While something worth watching runs, such as a
Pomodoro counting down, the screen should stay readable across the room instead of going dark, without
burning in the AMOLED panel. When nothing is running, the screen sleeps as it does today. Apps written
later (a usage meter, a timer) must get the same protection without each one solving burn-in alone.

Prior art: Wear OS and Samsung watches keep at most about 15 % of pixels lit in their always-on mode,
and the system shifts the picture a few pixels from time to time
(https://developer.android.com/training/wearables/views/always-on,
https://developer.samsung.com/galaxy-watch-design/watch-face/states.html). Garmin's AMOLED watches allow
about 10 % lit and update once a minute (https://forums.garmin.com/developer/connect-iq/b/news-announcements/posts/changes-to-watch-face-low--and-high-power-modes).
Apple Charm dims and updates about once a minute (https://support.apple.com/HT210428).

## Goals

- A **dim state** between lit and dark: minimum brightness, the picture moved 1 px a minute, the app's
  own dim look on screen, and any touch or key back to full.
- Apps opt in while they have something worth watching. A running Pomodoro does; a paused or stopped
  one doesn't, and the screen sleeps as usual.
- On battery and on the charger alike.
- The home screen held on by "Sleep when charged: Never", or by the sleep timeout "Never", goes dim
  instead of staying at full brightness.
- An app that keeps the screen awake but hasn't opted in gets a plain dim clock from the system after
  the timeout, instead of its full screen at full brightness.

## Non-goals

- A dim look for Settings, the Status page or the apps list: they time out and sleep as today.
- A night mode (red tint) or turning off when nobody is near, as iPhone StandBy does.
- Background apps: an app closed is stopped (part 1).
- Measuring or enforcing how many pixels an app's dim look lights. It's a rule for app authors, checked
  in part 3's tests for the Pomodoro.

## Anti-goals

The work has failed, even if it runs, if:

- a static picture stays lit at full brightness for hours: the home screen on the charger, an app that
  keeps the screen awake;
- the dim state lights up for no reason, or a touch that only wakes the screen also presses what's under it;
- a locked board shows more than its dim look, or lets a touch reach the app before the keypad;
- an app that never opts in behaves differently from today while the screen is lit.

## Constraints

- **Panel:** 480 × 480 AMOLED. Brightness runs from `muse_settings_brightness_min()` (10 %) up.
- **Sleep today:** the input task darkens the screen after `muse_settings_sleep_s()` of no input
  (`muse_input.c`, the sleep check), unless a turn, a reply, a call or the charged hold
  (`muse_input_charged_hold()`) holds it lit. `update_sleep()` in `muse_ui.c` applies it: brightness 0,
  `panel_sleep`, the black cover, and `muse_passcode_screen_off()` for the lock.
- **Apps today** (`components/muse_apps`): `sys_keep_awake(1)` pokes the screen every second, so it
  never times out. `sys_brightness` sets the app's own level. `EV_SCREEN` (a: 1 on, 0 off) tells the
  app the screen went dark (its `on_frame` stops) or came back. The API is `sdk/api/api.json`, from
  which `gadget.h`, `REFERENCE.md` and `api.capabilities.json` are generated (`gen_api.py`).
- **Reusable work:** the uncommitted idle-face change, saved at
  `~/Projects/worklogs/amulet-m5-burn-in.patch`. It has a pixel walk (`muse_orbit_core.c`: a 5 × 5 px
  square, one pixel a step, 16 steps, mean zero, host-tested) and the home screen's idle look
  (`muse_home_set_idle`: the Speaker and Call buttons and the hold region hidden).

## Approaches

1. **The app redraws in place (chosen).** The app says when it wants the dim state (a new call). When
   the screen goes dim, the app gets an event and redraws its own screen in a dim style; on waking, it
   gets another and redraws normally. Wear OS apps work this way. One new call and one new event value;
   the system keeps brightness and the pixel shift.
2. **A separate dim screen.** The app builds a second screen up front and the system swaps between the
   two. A cleaner swap, but every app keeps two screens in memory and keeps both current.

The owner chose 1.

## Design

### The three screen states

| State | Brightness | What shows | Updates |
|---|---|---|---|
| Lit | the setting (or the app's `sys_brightness`) | everything | as now |
| **Dim** | minimum (10 %) | the app's dim look, the home screen's idle look, or the system clock | the app's timers; no `on_frame`; the picture moves 1 px a minute |
| Dark | off | the cover | none |

**When the screen goes dim instead of dark.** The moment is the sleep timeout after the last real
input (a touch or key), or 60 s when the timeout is "Never". A turn, a reply or a call still holds the
screen lit while it lasts, as today; the timeout runs from when it ends. At that moment:

- An app is open and has opted in (`sys_ambient(1)`): dim, showing the app's dim look.
- An app is open with `sys_keep_awake(1)` but hasn't opted in: dim, showing the system clock over it.
- The screen is held lit by the charged hold or by "Never" (which today keeps it lit at full
  brightness indefinitely): dim. Showing: an opted-in app's dim look; any other app, the system clock;
  anything else, the home screen's idle look (Settings, Status and the apps list go back to the home
  screen first).
- Anything else: dark, as today.

**Input that counts.** Only touches and keys reset the timeout. `sys_keep_awake`'s poke every second
no longer counts as input: it keeps the app's own work running and decides dim over dark. The
passcode's "After N min" lock counts the same real input.

**Going dark on purpose.** A press that puts the screen to sleep (BOOT on the home screen) makes it
dark, not dim: the person asked for it.

**Leaving the dim state.** Any touch or key goes back to lit; that first touch only wakes, so nothing
under the finger is pressed (as a touch on the dark screen already does). Whatever lights a dark screen
today (a call, a pairing or update card, a plug-in, a reply) lights a dim one too: a call never rings
on a 10 % screen. An app opting out while dim (`sys_ambient(0)`, as a Pomodoro does when its time is
up) lights the screen, so the person sees why it stopped; then the usual timeout runs from there.

**Dim after dim.** A dim screen stays dim while the reason holds. It goes dark only when the reason
ends (and the timeout then passes) or on purpose.

**Order of the hand-over.** Going dim: brightness drops to the minimum first, then the app gets
`EV_SCREEN` 2 and redraws (a frame or two of its lit look at 10 % is acceptable). Going lit: the app
gets `EV_SCREEN` 1 first and brightness rises on the next frame after, within 150 ms, so the dim look
never shows at full brightness. No handshake: an app that doesn't redraw keeps what it has.

### The app contract

New in apps API 1.4 (`sdk/api/api.json`, regenerated files, `muse_apps_api.h`, the runtime):

- **`sys_ambient(int32_t on)`**: 1 while the app has something worth watching and can draw a dim look;
  0 when not. Off when an app starts.
- **`EV_SCREEN` gains `a = 2`: dim.** The app redraws its dim look: mostly black, outlines rather than
  filled shapes, no seconds, no animation, at most about 15 % of pixels lit, nothing private (it shows
  as-is on a locked board). `a = 1` returns it to normal. An app that hasn't opted in never gets 2.
- While dim, `on_frame` stops (as when dark); the app's timers keep running, so it updates its dim look
  itself (once a minute is the guide). `sys_brightness` has no effect while dim.
- SDK docs (`README.md`, `MUSE.md`, `REFERENCE.md`) describe the contract, the 15 % guide and the
  once-a-minute guide, with the Wear OS and Garmin references above.

### What the system does while dim

- Brightness to the minimum.
- The pixel walk (`muse_orbit_core.c`, from the saved patch): every minute the shown picture (the app
  view's root, or the home screen's content) moves one pixel along a 5 × 5 px square, so no pixel holds
  one value for long. Back at the centre when lit.
- **The system clock** (for opted-out keep-awake apps): the time in large thin digits, centred, on
  black, in a layer over the app, moving with the pixel walk. It goes when the screen is lit again.
- **The home screen's idle look** (from the saved patch): the Speaker and Call buttons and the hold
  region hidden; the time, date and status icons stay.

### The lock

Going dim counts as the screen turning off for the passcode (`muse_passcode_screen_off()`), so a board
set to lock does so. While locked and dim, the app's dim look stays (it holds nothing private, by the
contract); on the home screen, the locked face's dim look keeps what the locked face shows today (time,
date, status icons). A touch wakes the screen (and does nothing else, as from dark); the next one opens the keypad, and no touch reaches the app while locked; after unlocking, the running
app is back, as after unlocking over an app today.

### Gate and other boards

All of it is behind a new option, `CONFIG_MUSE_AMBIENT`, which depends on `CONFIG_MUSE_APPS_NAV`, and
is on in `sdkconfig.amulet` only. Off, everything behaves as today, including `sys_keep_awake`.
`sys_ambient` exists in the API on every board; where the option is off it's accepted and does nothing.

## Testing

- **Host:** the pixel walk (from the saved patch's `test_orbit.py`); the rule that picks dim, dark or
  lit from the inputs (app open, opted in, keep-awake, home held, timeout), as plain C with a table of
  cases.
- **Device (`amulet hil`),** with a short sleep timeout set by `>sleep=` and restored:
  - A bench app that opts in goes dim at the timeout: minimum brightness, `EV_SCREEN` 2 seen by the
    app, the root moved by one pixel after a minute; a touch brings it back lit, and that touch
    reaches no control.
  - The same app opted out goes dark at the timeout.
  - A keep-awake app that hasn't opted in shows the system clock at the timeout.
  - The home screen held by "Never" goes dim with the idle look, and back on a touch.
  - Locked while dim: a touch shows the keypad.
- The bench app is a small test app in `tools/amulet/hil/apps/`, built by `amulet app`.
- A console word reports the state (`>ambient`: lit, dim or dark, the reason, the walk's offset,
  brightness), for the tests and for debugging.
- The full `amulet hil` suite passes twice.

## Left to the builder

- Where the dim state lives (`muse_state` next to `asleep`, or the UI's own state), and how the sleep
  check asks the app runtime whether it wants dim.
- The system clock's font and size within the look above.
- How the saved patch's code is brought back and trimmed to fit.
- The console word's exact output.
