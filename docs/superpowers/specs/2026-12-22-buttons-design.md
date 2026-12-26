# Buttons: design

What the three buttons of the Waveshare ESP32-S3-Touch-AMOLED-2.16 charm do, on every screen.

## Goals

- One meaning for each button everywhere: **left (BOOT) is Back, middle (PWR) is Home, right (KEY3) is the screen's main
  action, and Muse while it is held.**
- Every button does something you can predict without looking. No hidden double presses.
- Few changes to code shared with the Muse Gadget SDK.

## What similar devices do

| Device | Buttons |
|---|---|
| [Apple Watch](https://support.apple.com/en-la/105063) | The crown shows the watch face or Home Screen. Held, it starts Siri |
| [Galaxy Watch](https://www.samsung.com/us/support/answer/ANS10006865/) | Separate Home and Back keys. Home held can open an assistant or the power menu |
| [rabbit r1](https://rabbit.tech/support/article/use-rabbit-r1) | Held, its button talks. Pressed, it sleeps or wakes |
| [Wear OS](https://developer.android.com/design/ui/wear/guides/m2-5/behaviors-and-patterns/physical-buttons) | Spare buttons suit simple actions, such as play and pause. A hold is 500 ms |
| [Casio watches](https://support.casio.com/global/en/wat/manual/5413_en/BONDSYdtjjlowl.html) | Any button stops the timer's alert |

Back, Home and a third key from left to right is also the order of Android's navigation buttons.

## Layout

| Showing | Left | Middle | Right |
|---|---|---|---|
| Screen off or dim | Wake | Wake | Wake |
| Home | Nothing | Screen off | Hold to talk |
| Timer, Stopwatch, Pomodoro | Back | Home, the time keeps running | Start or pause |
| Music | Back | Home, the music keeps playing | Play or pause. Twice: the next song |
| Calculator | Back | Home | = |
| Sampler | Back | Home | Stops the sound |
| Clawdmeter | Back | Home | The other account, Claude or Codex |
| Apps, Settings, Quick Settings | Back | Home | Nothing |
| Pomodoro's "Reset?" and "Skip?" | Cancel | Home | Confirm |
| The passcode's keypad | Back | Home | As before |
| Pairing and update prompts | Cancel | Nothing | Confirm |
| An alert or the charging screen | Dismiss | Dismiss | Dismiss |
| Power menu | Close | Close | Nothing |
| Recovery | Up | Select | Down |

- **Holding right for 0.5 s talks to Muse** in apps, Apps, Settings and Quick Settings. Muse's face covers the app for that turn. The app comes
  back 5 s after the turn ends, or at once with Back. An app never hears that the press ended, as with the SDK's exit hold.
  A game can keep the hold while it plays (`sys_game_controls`, [Bounce](2026-12-26-bounce-controls-design.md)).
- **Holding middle** opens the power menu. So does Quick Settings' power icon.
- **Left while middle is down** takes a [screenshot](2026-12-26-screenshot-design.md), and nothing else.
- **An alert takes the first press**, whichever button it is, and the press does nothing else. Middle's counts when it is let go.
- **A prompt is confirmed only by a real press made while it shows.** A finger already down confirms nothing.
- **Removed from left on Home:** screen off, power off (held) and Phone Setup (pressed twice). The middle button and
  Settings > Bluetooth have them.
- **Kept:** holding left for 2 s in an app still goes Home. It is the SDK's exit from an app and `device.guide` tells Muse about it.
- **With Tap Sound on, a press that does something sounds** like a tap, once. The screen going on or off, a hold and a press
  that does nothing are silent, so the charm is quiet at night and Muse doesn't hear the note.
- **Recovery is unchanged.** It has no touch, its screen labels the buttons, and it must work when other code doesn't.

## Approaches

| Approach | Trade-off |
|---|---|
| **One table in a small pure module, before the shared code (chosen)** | Tested whole on the host. Shared files get only hooks |
| Change each shared button path | No new file, but the rules spread over `muse_input.c`, `muse_app_view.c` and `muse_ui.c` |
| Make PWR a key that apps see | Needs an SDK API change, and an app could take Home away |

## Design

- **`muse_charm_buttons.c`** (new, pure C) turns the button edges and what is showing into actions. It replaces
  `charm_power_key()` and is the only place with the rules.
- **`muse_input.c`** works out what is showing and does what needs the input task. The rest goes to the LVGL task through
  one atomic word, so nothing waits on the display's lock.
- **`muse_ui.c`** goes back or home from what is really on screen.
- **`muse_app_view.c`** hides the app during a turn. The app keeps running.
- **`muse_apps_launcher.c`** no longer moves a highlight with the buttons on the charm. Rows take touch.
- **Apps:** Pomodoro's right button confirms, a ringing Timer takes the first press, and Music skips on a second press.

## Limits

- PWR is wired only to the power chip, so it can't wake the charm from light sleep. A quick press may be missed then. The other two wake it.
- Turning the screen off inside an app takes two presses.
- Apps written for other gadgets can't use a hold of the right button here.
