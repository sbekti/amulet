# Faster remote control, and Reduce Motion

## Goal

A computer, an agent above all, operates the charm fast: one round trip for each action, and no time spent on animations. The owner gets
Reduce Motion as a setting of their own. First for live use. The device tests gain from it without a change to each test.

Not a goal: new test frameworks, scripts that run on the charm, request IDs, a fake clock, or more words for a locked charm.

## What costs time (measured over Wi-Fi, 1.16.2)

| Step | Time |
|---|---|
| A command and its reply | 71 ms median, 231 at most. The charm waits up to 50 ms before it sends a reply that the screen task wrote |
| A tap that opens a page, until it has settled | 0.4 to 0.6 s, in two round trips. The slide takes 150 ms of it |
| Typing | about 0.3 s for each key. A field can't be set or cleared |
| Waiting until something shows or goes | two round trips for each look |

## Design

1. **Reduce Motion**, a switch in Settings > Display, off by default and kept through a restart. Pages, Quick Settings and apps then
   open in place instead of sliding in. `muse_charm_slide_in()` brings in every one of them, so it is the only place that asks.
   `>reduce_motion=0|1` sets it, like `>standby=`. What a finger drags still follows the finger, and Muse's face still moves.
2. **Replies leave sooner.** The wireless session looks for output every 10 ms instead of 50.
3. **`>ui.tap=` goes on to `@ui.idle`.** A tap that arrives is followed by the answer that `>ui.idle` gives, without being asked.
4. **`>ui.wait=SELECTOR` and `>ui.gone=SELECTOR`** answer once the first match shows, or none does, or after 5 s. They look on each frame, as
   `>ui.idle` does.
5. **`>ui.set=TEXT`** replaces the text of the field on the screen. Without TEXT it clears it. The field's own limits apply: its length and its
   characters. It answers `missing` without a field. The text is never logged. It isn't for passcodes: their keypad has no field.

`charm.py` keeps its API: `tap()`, `wait()` and `wait_gone()` use the new words, and `set_text("...")` is new. The `board` fixture turns Reduce
Motion on for a run and puts the owner's choice back. One test runs with it off, so that the slides stay tested.

## What this doesn't prove

Setting a text skips the keyboard. A test of the keyboard still taps its keys. A tap stays a finger's: it goes through the touch path, and is
refused when the control is covered or disabled.

## Approaches

- **Commands that act and wait on the charm (chosen).** The change is small, and one reply says what happened.
- **A queue with request IDs.** Many commands at once, but the next step usually depends on the last answer. More state on both sides.
- **Scripts on the charm.** The fewest round trips, but a second language to write, test and debug.

Playwright (`fill`, waits before each action), UI Automator (`setText`, `clear`, `wait`) and Espresso (animations off) work the first way.

## Checks

- Host and simulator tests: each word's answers, the switch, and that a slide doesn't start with Reduce Motion on.
- On the charm: the table above, measured again. Expected, as an estimate: a tap that opens a page in about 0.25 s, and any text in one round trip.

## After this

The keyboard (shift, held letters, space on the symbols page) gets a design of its own. Then the device tests' real waits.

Sources: [Playwright](https://playwright.dev/docs/input), [UI Automator](https://developer.android.com/reference/androidx/test/uiautomator/UiObject2),
[Espresso](https://developer.android.com/training/testing/espresso/setup), [Apple on motion](https://developer.apple.com/design/human-interface-guidelines/accessibility).
