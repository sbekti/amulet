# Pomodoro app: design

Part 3 of 3 for the Waveshare ESP32-S3-Touch-AMOLED-2.16 profile. Part 1 added apps and the apps list;
part 2 the always-on dim look (`sys_ambient`, `EV_SCREEN` 2). This part adds the board's speaker as an
app device and a Pomodoro app that uses both.

## Intent

A desk timer for focused work, reached from the apps list, readable from across the desk while it
runs (dim, not dark), operated by the board's buttons as well as touch, and announcing the end of each
phase with a soft marimba chime.

## Decided with the owner

- The Pomodoro method's standard cycle: 25 min focus, 5 min short break, a 15 min long break after
  every fourth focus (https://www.wikipedia.org/wiki/Pomodoro_timer,
  https://todoist.com/productivity-methods/pomodoro-technique).
- **KEY3:** start, pause, resume, or start the next phase. **KEY3 held:** reset the current phase.
  **BOOT:** skip to the next phase. **BOOT held 2 s:** home (the system's, part 1). A tap on the
  screen does what KEY3 does.
- **Running:** the dim look at the timeout instead of dark (`sys_ambient(1)`), on battery too.
  **Paused or waiting:** normal sleep (`sys_ambient(0)`).
- **Chime: marimba.** Focus over: three notes going down (1047, 784, 523 Hz, 140 ms apart). Break
  over: going up (523, 784, 1047, 1047 Hz at 0, 140, 280, 500 ms). Sine plus a quiet 4th partial,
  5 ms attack, about 0.45 s decay (the chimes page the owner picked from).
- The chime plays once, and once more a minute later if no key was pressed; then it stays quiet.
  The next phase waits for KEY3. The chime follows the speaker setting and volume; Face-down quiet
  silences it. With no sound, the lit screen is the only signal (no vibration motor).
- Swiping home closes the app and stops the timer (no background apps).

## The speaker device (firmware)

Apps API 1.3 already defines the `speaker` device: action `tone` with `hz` (100–8000), `ms` (1–2000),
`volume` (0–100 %), `ERR_BUSY` while Muse listens or speaks. No board registers it yet. This board
registers it (`components/capabilities_registry`), behind `CONFIG_MUSE_APP_SPEAKER` (on in
`sdkconfig.amulet`):

- A tone is a marimba-like note, not a flat beep: sine at `hz` plus the 4th partial at about 20 %,
  5 ms attack, exponential decay over `ms`, scaled by `volume` and played at the speaker's volume
  setting.
- `dev_call` doesn't block: notes go to a small queue that a task plays with `muse_audio_write`, the
  way the UI's chirp does. A new note waits for the one playing.
- `ERR_BUSY` during a voice turn or a reply. Speaker off, or Face-down quiet while face down: the call
  succeeds and nothing plays.

## The app

`apps/pomodoro/pomodoro.c` (this fork's own apps, built and installed with `amulet app … --install`), API 1.5, manifest
`"uses":["speaker"]`, icon and colour from the SDK's sets (a tomato-red colour and a timer glyph).

**Look:** the home screen's type and palette, through apps API 1.5's `FONT_DISPLAY` (the home's
time, 64 px here) and `FONT_BODY` (Settings' labels, 28 px): the time left as `MM:SS`, the phase above it
in its colour (tomato red for focus, mint for breaks), the state under it in the home's dim lavender
("Press to start", "Paused", "Break ready", "Focus ready"), four dots for the focus sessions done in this
set, all inside an 18 px progress ring on the home's card colour.

**Dim look** (running, screen dim): the ring as a 3 px grey arc with no track, the minutes left only
with "min" above them, dots as outlines; redrawn as the minutes change.

**Time** comes from `sys_millis()` deltas, not from counting timer ticks, so a paused or busy app
never drifts.

## Not in this part

- Changing the durations, or a settings screen.
- Installing the app at first boot from the firmware: it's installed over USB (`amulet app … --install`)
  or by Muse.
- Statistics or history.

## Testing

- Host: the note synthesis (length, attack, decay, no clipping at 100 %).
- Device, one run: the speaker device registered and a tone accepted; the app's flow through
  `app.event` presses (start, pause, skip, reset, the phase end with 2 s phases: a test mode the app
  turns on for `EV_BUTTON` UP, a key this board doesn't have, so only the bench's `app.event` sends it), the dim look at the timeout with its ring and minutes, the
  chime's tone calls logged.
