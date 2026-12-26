# Guest Mode: design

The owner hands the charm to a friend, who can look at everything but can't talk to Muse or do harm. The passcode ends it.

## Goals

- Talking to Muse is blocked: Talk, Call, a call from the phone, and answering Muse's choices.
- What erases, unpairs or could harm the charm is blocked. The rest stays open, to show it off.
- The owner starts it with one hold and ends it in the same place with the passcode.
- The friend never meets the keypad by accident.

**Not goals:** protection from a thief or from someone with a computer, a second code, a list of allowed apps, hiding what apps
show, a time limit, and other boards.

## What similar devices do

| Device | Ending it | Taken from it |
|---|---|---|
| [iPhone Guided Access](https://support.apple.com/en-us/ht202612) | The triple-click that starts it, then the passcode | One control starts and ends it |
| [Apple Vision Pro Guest User](https://support.apple.com/en-gb/117742) | Control Center > Guest User > End | It is in the quick controls |
| [Android app pinning](https://support.google.com/android/answer/9455138) | A gesture, then the PIN if the owner wants one | It says how to end it [when it starts](https://www.androidpolice.com/2015/02/22/android-5-1-feature-spotlight-clearer-instructions-less-hassle-screen-pinning-interface-settings/) |
| [Google Nest Guest Mode](https://blog.google/products/assistant/introducing-guest-mode/) | By voice | An icon shows while it is on |

Wear OS advises [no extra confirmation](https://developer.android.com/design/ui/wear/guides/components/confirmation-overlay) where the
screen itself shows that an action worked, so starting has none.

## Screens and states

| State | What shows | Next step |
|---|---|---|
| No passcode, Lock held | The title says "Set a passcode in Settings", as for a tap today | Settings > Passcode |
| Off, Lock held | Guest Mode starts. Lock's button turns on with a person icon, and the title says "Guest Mode on. Tap to end" | Hand it over |
| On, any screen | The person icon in the status bar | |
| On, Lock tapped or held | The keypad, "End Guest Mode" | The right code ends it, with the toast "Guest Mode off". Cancel and Back keep it on |
| On, five wrong codes | "Too Many Tries" and the time left, with Close in place of Forgot Passcode, which erases the charm | Wait |
| On, Talk or Call pressed, or the phone calls | The alert "Muse Is Off", "Guest Mode is on.", OK | OK, a swipe right or any side button closes it |
| On, something blocked is tapped | The alert "Not Available", "Guest Mode is on.", OK | The same |

- **Settings > Passcode has a Guest Mode row** that starts it too, with the note "Blocks Muse, resets and pairing. You can also hold Lock in
  Quick Settings." It then goes Home.
- **A blocked button looks as usual.** Dimming each one would need more code, and the alert says why.
- **It stays on** while the screen sleeps and however long nobody touches the charm. The passcode's own locks (screen off, 5 minutes) wait
  until it ends.
- **A restart ends it.** A charm with a passcode starts locked, so nothing is saved.
- **After the right code** the charm is unlocked, as after any entry.
- **Starting it ends a live call.** A reply that Muse is giving ends as usual.
- **The alert waits for its turn:** not over the keypad or while Muse talks (then it is dropped), and after a timer that rings.

Buttons: Talk shows the alert at the press on Home, and once held for 0.5 s elsewhere. Call shows it for a tap or a hold. A finger held on
Muse's face does nothing, and a tap there still makes it bounce. A press that wakes the screen only wakes it. The
other two buttons don't change.

## What is blocked

| Area | Blocked | Still works |
|---|---|---|
| Muse | Talk, Call, a call from the phone (declined after 60 s, as on a locked charm), Muse's choices, reply text and drawings | The face |
| Settings pages, whole | Passcode, Developer, Reset Options, Charging, Muse > Advanced, Tailscale's sign-in, a network's own page | The other pages |
| Single actions | Joining or adding a network, turning Developer on (five taps on Firmware), Forget Paired Phones, Reset Pairing, Tailscale's Sign Out, installing an update, Previous Version | Their pages |
| A new phone | Pair Phone, pairing, a new setup from the Muse app (it replaces the owner), a firmware update over Bluetooth | Bluetooth's switch |
| Apps | Move, Remove, Install, Update, Update All, Clawdmeter's computer address, and Spectrum's start: it restarts the charm, which would end Guest Mode | Opening the apps, browsing the App Store |

Wi-Fi, Bluetooth and Tailscale on and off, sound, display, time, Battery Saver, Restart and Power Off stay open: they are easy to undo.

## Approaches

| Approach | Trade-off |
|---|---|
| **A third state of the passcode, beside locked and unlocked (chosen)** | Few changes, at gates that exist. A new harmful action must be marked by whoever adds it |
| Locked underneath, with exceptions for what a guest may see | New Muse features are blocked by default, but about 50 checks of the lock need a look, a missed one shows the friend the keypad, and Settings still needs its own blocks |
| Only the microphone off | Smallest, but leaves calls, choices and resets |

## Design

**The state** is `guest` in `muse_pass_t` (`muse_passcode_core.c`), in RAM.

- It starts only with a passcode on and unlocked.
- `lock_due()`, which every automatic lock goes through, does nothing while it is on.
- The right code, Lock Now (`>pass lock`), and turning off or erasing the passcode end it.
- `muse_passcode.h` gets `muse_passcode_guest_start()`, `muse_passcode_guest()`, and `muse_passcode_muse_off()`: locked or guest.

**The alert** uses the request that opens the keypad today, `muse_passcode_request_keypad()`, which any task may call. When locked,
`muse_passcode_ui_tick()` answers it with the keypad, as now. In Guest Mode, `alert_tick()` in `muse_ui.c` answers it with the alert, beside
Battery Low and by the same rules. The title follows the reason: "Muse Is Off" for Talk and Call, "Not Available" for the rest. So no
gate knows about the alert.

**Muse's gates** ask `muse_passcode_muse_off()` where they ask for the lock today:

| File | Gate |
|---|---|
| `muse_input.c` | `talk_input()`. It also ends the talk view that a hold in an app opened, and asks for nothing if the press woke the screen |
| `muse_call.c` | Its five checks: starting a call, the phone's call, and a call from an unproven phone. `muse_call_poll()` ends a call that is up in Guest Mode |
| `muse_ble.c` | Its two checks before pairing, and a third for a device that types a passkey, which had none |
| `muse_glue.c` | The check before a firmware update over Bluetooth |
| `muse_ui.c` | Reply text and drawn files. Muse's choices get the check too: they have none today |
| `muse_home.c` | The caption of a turn |

A new setup from another phone had no check for the lock at all. `app_resetup_open()` (`app.c`) now refuses it, and a press on the prompt of one
that began before only dismisses it.

Only for Guest Mode: `screen_talks()` is false, and a tap on Call asks for the alert instead of saying "Hold to call" (both in `muse_home.c`).

**What is blocked elsewhere** asks one function, `muse_passcode_guest_blocks()`: in Guest Mode it requests the alert and returns true.

- `open_page()` in `muse_settings_ui.c`, the one way into every page, refuses the pages in one short list, `owners_page()`.
- One line each in `open_network()`, `pick_network()`, `on_wifi_other()`, `ask_forget_phones()`, `on_link_reset()`, `confirm_sign_out()`, `confirm_update()`,
  `confirm_previous()` and `on_about_fw()`.
- One line in `on_answer()` (`muse_apps_grid.c`), except for Cancel. The apps grid and the App Store share it, so it covers Move and both
  Removes, also on a page left open from before.
- One line where Move places an app, in case it was left open, and one where an app sends Muse a message (`muse_apps_chat.c`).
- One line for Install, Update and Update All, one in `ask_server()` (both in `muse_apps_online_ui.c`), and one where Spectrum starts
  (`muse_spectrum.c`).

**The keypad** gets one more flow, `MUSE_PASS_FLOW_GUEST`, beside setting, changing and turning off the passcode. It has
its own purpose and its own branch in `submit()`, whose last branch turns the passcode off. Close on "Too Many Tries" leaves the flow:
the existing Cancel there would open the keypad and so the wait again.

**Starting** is one function for both places. It takes Settings back to its first page, so a blocked page that was left open doesn't
show.

**Quick Settings:** Lock joins the buttons with a hold. No new button: the grid is full at nine.

**The icon** is Material's `person`, in the charm's icon fonts for buttons and the status bar.

Left to the builder: names inside a file, and the order of the status bar's icon among those that show only while they apply.

## Limits

| | Limit |
|---|---|
| Flash | 4 KB |
| RAM | A few bytes, no task, timer or buffer |

- A voice note recorded before Guest Mode and sent during it can still be answered aloud, as on a locked charm. Its text stays hidden.
- A friend who restarts the charm ends Guest Mode and meets the locked keypad, whose Forgot Passcode can erase the charm, as today.
- The owner's phone and paired computer keep working, and can still open apps or change settings.

## Verification

- **Host:** in `test_muse_passcode.py`: no start without a passcode or while locked, none of the three automatic locks while on, and an end
  by the right code, Lock Now, a restart and a cleared passcode. A wrong code doesn't end it.
- **Screens:** Quick Settings in Guest Mode, both alerts, the keypad, "Too Many Tries", the Passcode page, and Home with the icon. In the Settings
  harness, every page and action under "What is blocked" shows the alert, and the other pages open.
- **On the charm:** one test in `test_guest.py`: hold Lock, press Talk on Home and hold it in an app, press Call, open Reset Options, let the
  screen sleep and wake, then end it with the code and check that the passcode is still on. Then
  `hil guest navigation buttons`, and `size` and `mem` against the limits.
- **By hand:** a call started from the phone, and a new setup from another phone's Muse app, which must be refused.
