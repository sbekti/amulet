# Testing the charm

```sh
tools/amulet/amulet test-ui wifi      # screens, on this computer
tools/amulet/amulet e2e navigation    # the charm itself
```

Both list their choices when called without arguments. `e2e` takes any part of a file's or a test's name: `e2e sound`,
`e2e recording`, `e2e alarm bounce`. `amulet --wifi e2e NAME` runs without the cable and skips what needs it: a restart, a lock or
another network ends the Wi-Fi session.

## What belongs here

A test is here only if it needs the real charm: a finger, the buttons, sleep, the radio, sound, the card, its memory or a restart.
Everything else is faster and more certain in the simulator (`esp32/simulator/tests`) or a host test (`esp32/tests`), such as what a
screen shows, rules, limits and failures.

The files are one walk through the charm, in this order:

| File | It shows that |
| --- | --- |
| `test_smoke.py` | the charm is online, on its face, with enough memory |
| `test_navigation.py` | buttons, swipes, taps, holds and turning the charm go where they should, over an app too, and Bluetooth's switch turns off its radio |
| `test_glow.py` | the glow follows a voice at full speed, the avatar beside it doesn't slow down, and no piece of the screen is lost |
| `test_apps.py` | every installed app starts and closes as WebAssembly, a timer goes on at Home, the App Store downloads, Bounce keeps its controls, Doom gives its memory back |
| `test_sound.py` | Recorder, Music, Sampler and screenshots work with the real sound and card, also at the same time as an alarm |
| `test_sleep.py` | the screen dims, sleeps and wakes, an alarm rings in the dark, the lock and Guest Mode hold |
| `test_restart.py` | a restart keeps everything, a failed Wi-Fi switch goes back, Spectrum gives the radio back and asks for no passcode. Needs the cable |

## Before and after

Leave the charm alone during a run. Each test starts awake on the face, with no app open, the volume at 1% and Reduce Motion on, but
for a test that asks for `slides`. Only alarms are louder: they ring at a volume of their own. Afterwards the fixtures put back volume,
speaker, microphone, brightness, sleep, Standby Clock, Reduce Motion, alarms and Home swipes. What is missing (an app, a card, automatic
sleep, a charm without a passcode) skips a test. Look at the skips too: `~/.cache/amulet/e2e/report.xml`.

A test that fails leaves its log, a screenshot and what was on the screen in `~/.cache/amulet/e2e/logs`. If a recorder test fails,
look for its recording on the card.

## Writing one

- Open an app with `board.open_app("Name")`, leave it with `close_app()`, press the side buttons with `key("left")`.
- `tap()`, `hold()` and `scroll_into_view()` find something anywhere in its list. A tap that wouldn't arrive fails and says why:
  missing, covered, disabled or asleep.
- Wait for a state with `until()`, never for a guessed time.
- To wait for a log line that a tap causes, send and wait in one step: `board.ask(">ui.tap=...", "the line")`. `tap()` reads on until
  the screen is still, so a line that came before is gone.
- Nothing may reach Muse: a held right button sends a voice note.

## Release candidate

Run `amulet test-ui --release` and `amulet e2e --release`. On the actual glass, review changed screens for clipping, readability and
accidental taps. Check a full timer phase and its chime when timing or audio changes. Follow the [update and recovery
guide](../OTA.md) separately for a signed update, first boot, and the physical recovery buttons.
