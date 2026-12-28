# Faster remote control, and Reduce Motion

## Goal

A computer, an agent above all, operates the charm fast: one round trip for each action, and no time spent on animations. The owner gets
Reduce Motion as a setting of their own. First for live use. The device tests gain from it without a change to each test.

Not a goal: new test frameworks, scripts that run on the charm, request IDs, a fake clock, or more words for a locked charm.

## What costs time (measured over Wi-Fi, 1.16.2)

| Step | Time |
|---|---|
| One `amulet --wifi` command from the shell | 0.3 to 0.8 s: `console` waits until the charm has been quiet for 0.3 s. An agent's turn between two commands costs more |
| A command and its reply on an open link | 71 ms median, 231 at most. The charm waits up to 50 ms before it sends a reply that the screen task wrote |
| A tap that opens a page, until it has settled | 0.4 to 0.6 s, in two round trips. The slide takes 150 ms of it |
| Typing | about 0.3 s for each key. A field can't be set or cleared |
| Waiting until something shows or goes | two round trips for each look |
| A screenshot | 3.2 s. The list of what is on the screen: 0.3 s |

## Design

On the charm:

1. **Reduce Motion**, a switch in Settings > Display, off by default and kept through a restart. Pages, Quick Settings and apps then
   open in place instead of sliding in. `muse_charm_slide_in()` brings in every one of them, so it is the only place that asks.
   `>reduce_motion=0|1` sets it, like `>standby=`. What a finger drags still follows the finger, and Muse's face still moves.
2. **Replies leave sooner.** The wireless session looks for output every 10 ms instead of 50.
3. **`>ui.tap=` waits for both ends.** It taps once the screen is still and the target can be reached, for up to 5 s, and answers once the
   screen has settled after it.
4. **`>ui.wait=SELECTOR` and `>ui.gone=SELECTOR`** answer once the first match shows, or none does, or after 5 s. They look on each frame, as
   `>ui.idle` does.
5. **`>ui.set=TEXT`** replaces the text of the field on the screen. Without TEXT it clears it. The field's own limits apply: its length and its
   characters. It answers `missing` without a field. The text is never logged. It isn't for passcodes: their keypad has no field.
6. **Updates by console.** `>update.server=URL` (off without URL), `>update.check`, `>update.install` and `>update.switch` call what the buttons
   call. A paired computer could already tap those, and the signature check stays. `amulet --wifi ota` stops using the pages, and
   `amulet --wifi update` installs the published version.

On the computer:

7. **`amulet ui` takes several steps**, does them over one link, and then prints what is on the screen. It stops at the first step that fails
   and says which:

       amulet --wifi ui go settings/wifi tap "Add Network" set "Cafe" key left wait "Wi-Fi"

   The steps are the methods of `charm.py`, by the same names: `tap`, `hold`, `scroll`, `set`, `wait`, `gone`, `key`, `swipe`, `go`.
8. **`charm.py` keeps its API.** `tap()`, `wait()` and `wait_gone()` use the new words, and `set()` is new. The `board` fixture turns Reduce Motion
   on for a run and puts the owner's choice back. One test runs with it off: taps and buttons arrive while screens slide.

## What other frameworks do

| Ability | Playwright, UI Automator, Maestro | Amulet |
|---|---|---|
| Find by text or name, not by place | yes | has it |
| Scroll the target into view | yes | has it, at once and without a drag |
| Refuse a covered or disabled target | Playwright | has it |
| Set or clear a field in one step | yes | 5 |
| Wait on the device for a state | yes | 3, 4 |
| No animations | Espresso asks for it | 1 |
| The new screen after each action, as a list instead of a picture | Playwright's agent tools | 7 |
| Several steps in one go | Maestro's flows | 7 |
| Fail when two controls match | Playwright | left out: the topmost match wins, as a finger's tap would |

## What this doesn't prove

Setting a text skips the keyboard. A test of the keyboard still taps its keys. A tap stays a finger's: it goes through the touch path, and is
refused when the control is covered or disabled.

## Approaches

- **Commands that act and wait on the charm (chosen).** The change is small, and one reply says what happened.
- **A queue with request IDs.** Many commands at once, but the next step usually depends on the last answer. More state on both sides.
- **Scripts on the charm.** The fewest round trips, but a second language to write, test and debug.

## Checks

- Host and simulator tests: each word's answers, the switch, and that a slide doesn't start with Reduce Motion on.
- On the charm, measured again over Wi-Fi: a command and its reply 45 ms, any text set in 50 ms, a tap that opens a page about 0.3 s with
  Reduce Motion, with the screen's own work in it. The e2e tests take 157 s instead of 316, with two more tests.

## The e2e tests' route

It is a shortest route with waits, but for 28 tests an order by hand is enough. They already follow the screens. What was slow was between
them:

- The owner's settings are read and put back once for each run. Each test leaves the charm as the next one needs it.
- An alarm test moves the charm's clock to just before the alarm, and the sleep test sets a 3 s timeout. Both waits stay real, only shorter.
- Back closes the volume's card, and an app's start is known from the reply that starts it.
- A crash of the charm ends the run and says so.

Left as it is: Wi-Fi sleeps between beacons, as the ESP32-S3 has to while Bluetooth is on. That is most of a reply's 45 ms. Without
Bluetooth the tests would be faster, but no longer show how the charm is used.

Sources: [Playwright](https://playwright.dev/docs/input), [UI Automator](https://developer.android.com/reference/androidx/test/uiautomator/UiObject2),
[Espresso](https://developer.android.com/training/testing/espresso/setup), [Playwright's checks](https://playwright.dev/docs/actionability) and
[its agent tools](https://playwright.dev/mcp/snapshots), [Maestro](https://docs.maestro.dev/api-reference/commands), [Apple on motion](https://developer.apple.com/design/human-interface-guidelines/accessibility).
