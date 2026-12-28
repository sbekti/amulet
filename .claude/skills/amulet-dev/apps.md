# Writing an app

For anything in `apps/`. Rules here are for an app's design, its code and its review. Where a rule names a function, read that function.

- `esp32/components/muse_apps/sdk/charm.h`: the shared parts and helpers. Read all of it first: it is short.
- `esp32/components/muse_apps/sdk/gadget.h`: every call, event, property and limit. Search it, don't read it whole.
- `amulet app apps/NAME/NAME.c`: builds the app and prints its size.

Start from the app nearest to yours:

| Yours has | Copy from |
|---|---|
| Time that goes on after it closes, a dim screen, a ring | `timer` |
| A question before something is lost | `pomodoro` |
| Two pages, a grid of keys | `calculator` |
| A long list, a player, data that a device reads | `music` |
| Sounds in the app | `sampler` |
| Live plots, dragging | `spectrum` |
| Numbers from a computer, every way that can fail | `clawdmeter` |

## Look

- **Lay out in dp** on a screen of 240 x 240, from its center, with `charm_px()`. The background is black.
- **Use a shared part where one fits:**

| For | Use |
|---|---|
| Text | `charm_label()`, `charm_lines()` when it wraps |
| Buttons | `charm_action()`, `charm_icon_action()`, `charm_toggle()` for on and off, `charm_enable()` |
| A list | `charm_list()` with `charm_row()`, `charm_row_icon()`, `charm_compact_row_style()`, `charm_group()` before a new group |
| A message, with what to do about it | `charm_message()` |
| Pages | `charm_page_dots()` |
| Time and progress | `charm_clock()`, `charm_ring()`, `charm_seek_bar()` |
| Dots, bars and cards | `charm_shape()`, `charm_box()` to place or hide several things together |
| Saving | `charm_save()`, which writes only what changed, and `charm_saved()` first in `on_event`: it notes a failed write, so that the next save tries again |
| Text from pieces | `charm_add_text()`, `charm_add_number()`, `charm_two_digits()`, `charm_time()`, `charm_time_of_day()` |

  A part that two apps need belongs in `charm.h`. Move it there instead of copying it.
- **One [main action](https://developer.android.com/design/ui/wear/guides/components/buttons) a screen**, filled (`primary` 1). The rest are tonal (0).
- **Type by role:** `FONT_DISPLAY` for the one big number (digits, `:` and `-` only), `FONT_HEADLINE` for a value or a short title,
  `FONT_BODY` for everything else, `FONT_SMALL` only for a plot's scale, `FONT_ICON` for the icons in `charm_icons.h`. The text fonts have ASCII and few other signs.
- **Colors come from `charm_colors.h`.** An app's own color must mean something: a phase, a warning, a series in a chart. Say it in words or
  by shape too.
- **Space as Wear's dialogs do:** 8 dp from a title to the text under it, 12 or more from text to a button, 4 between buttons.
- **What a finger hits is 48 dp or more**, the gap around it included (`charm_compact_row_style()` shows how). Google allows
  [40 dp](https://developer.android.com/training/wearables/accessibility) where a small screen leaves no choice, as for Calculator's keys.
- **Words:** plain and short. Title Case on buttons, a sentence elsewhere. An error says what happened, then what to do.

Design every state: first run, loading, empty, failed, can't be used now, muted, the longest text and the largest number, and dim if it has that.

## Input

| | Does | In `on_event` |
|---|---|---|
| Left button, or a swipe right | Back: a page, a question, then out of the app | `charm_back()` |
| Right button, pressed | The screen's main action | `charm_button_up() == BUTTON_PRIMARY` |
| Swipe left | The next page, with page dots | `EV_GESTURE`, `GESTURE_LEFT` |
| Tap | | `charm_tap()` |

- Middle is Home and right held is Muse. The charm keeps both, and swipes that start within 20 dp of the top or bottom edge.
  Only a game, and only while it plays, may keep the hold and the bottom edge: `sys_game_controls()` (`bounce`).
- Swipes up and down belong to scrolling. Don't give them another job.
- **Call `charm_button_up()` and `charm_tap()` first, for every event.** A swipe that starts on a button still ends in `UI_CLICKED`, so an app
  that acts on `UI_CLICKED` presses it by mistake. Other objects to tap need `ui_on(object, CHARM_TAP)`.
- A drag isn't a swipe: ignore `EV_GESTURE` while a slider or a marker is held (`seeking` in `music`).
- Check the limit where the value changes, not only by disabling the button: a second quick tap may be on its way.
- An alarm that rings takes the first press, and the press does nothing else.
- Ask only before something is lost for good, as Pomodoro's reset is. Leaving a page or moving something to a list needs no question.

## Life of an app

- `on_start` draws at once, then loads. Until the saved state is there, change nothing and save nothing.
- **State:** a struct with a `version`, at most 256 bytes, through `charm_save()`. Check its size, version and every value before use.
- **Each save wears the flash.** Save only what changed, when something is finished or paused, when the screen goes off, and in `on_stop`, not for
  each tap or tick. A crash or an empty battery skips `on_stop`, so it then loses only what came after the last of these.
- Calls that finish later (`EV_DONE`) need their buffer to stay: make it `static`. Compare the operation's number, and start no second one.
- Compare times by subtracting `uint32_t`s from `sys_millis()`.
- Time that goes on after closing is `sys_keep()`. Never count ticks.
- **Screen** (`EV_SCREEN`): 0 is off, so stop reading and drawing. 2 is dim, after `sys_ambient(1)`: `charm_clock_dim()`, no seconds, nothing
  private, a change a minute. 1 is back: refresh. `sys_ambient()` and `sys_keep_awake()` are on only while they are needed.

## Speed

A frame costs the pixels it touches, not its objects: the processor draws everything through slow memory. A plain fill of three quarters of the
screen takes 9 ms and copying a picture there 14 ms, of the 33 ms that a frame has at 30 fps.

| Do | Because |
|---|---|
| Set only what changed: keep the shown value and compare (`charm_clock_show()`) | Each set redraws its area |
| `sys_frame_rate(0)` whenever nothing moves. A timer for what changes once a second | `on_frame` runs 30 times a second otherwise |
| `W_PLOT` for bars or a map that move, and for pixel art (`sampler`) | A canvas takes each pixel through slow memory twice, and keeps 2 bytes for each |
| `ui_plot_runs` for a large flat picture, with `P_VER_DIV_LINES` and `ui_plot_light` for what is over it (`worldclock`) | It is drawn from its runs and takes no memory for pixels. World Clock's one long line as `W_LINE` took 33 ms a frame |
| Few large shapes on top of each other, not one for each bar | Music's bars: 52 to 30 ms a frame |
| Move by time passed, not by frame | Slow frames then only look coarser |
| No fades, scaling or see-through layers over pictures | A full redraw over a cover took 150 ms, and swipes were missed meanwhile |
| Build a page when it opens, not while it scrolls | The first touch would wait for it |
| In a long list of equal things, reuse those that scrolled away (`sampler`), with `on_frame` only while it moves | 40 pads: 467 KB instead of 505, and as many frames |

Aim for 30 fps where something moves. Measure with `>fps` on the charm, before and after, and keep a trick only if it gains. If you can't tell what is
slow, profile before you change anything.

## Memory and size

- An app gets what is free less 1 MB: about 768 KB on this charm, not the 2 MB in the reference. Calculator takes 124 KB, Music 246 KB with a cover.
- The app's own memory comes in steps of 64 KB, its 8 KB stack included. Big buffers are `static` and shared between uses.
- **One screen's objects at a time:** `ui_clean(UI_ROOT)`, then build the next. All objects together: 256. A row takes two or three, so limit a list and say
  so ("First 100 of 130"), or put plain lines in one label (`stopwatch`'s laps), inside a `charm_list()` if it's a page.
- Styles shared by rows, not set on each (`charm_row_style()`): each call for an object takes about 0.3 ms as the app opens.
- What the app needs must fit in 512 KB, the least it gets. A picture or canvas past the budget only returns an error, and nothing shows.
- Pictures and canvases together have at most one screen of pixels, 2 bytes each. Pack pictures as PNG and sounds as Opus.
- No `printf` and no heap for text: the helpers above.
- An app without pictures or sounds is 4 to 19 KB. The most is 384 KB. Speed rarely matters in an app's code, so a big one can be built for size
  (`minsize` in `clawdmeter`).
- Firmware that an app needs costs every charm: give it limits for flash and internal RAM in the design, and keep 40 KB of internal RAM free.

## What else a new app needs

1. A complete `GADGET_MANIFEST`: the lowest `api` that has what it uses (`esp32/components/muse_apps/sdk/api/README.md` says what each added; 1.8 suits most), an `icon` and `color` from the end of `esp32/components/muse_apps/sdk/api/REFERENCE.md`, a `description` of 60 characters or less,
   and each device in `requires` or `uses`.
2. A walk through every state (`flow`) in a harness, `esp32/simulator/tests/NAME_app_harness.c` on `charm_app_sim.h`, and in the list of harnesses in
   `esp32/simulator/CMakeLists.txt`.
3. Its screens in `HARNESSES` in `tools/amulet/test_ui.py`, one for each state, with reviewed pictures.
4. Nothing for the device tests: they start every installed app. Add one only for what needs the real charm (`tools/amulet/e2e/README.md`).
5. Its name in the app list in `AGENTS.md`.

## Bar pass for an app

- [ ] Every part that `charm.h` has comes from there, and nothing is copied from another app.
- [ ] Colors, type, touch sizes and words follow "Look". One main action a screen.
- [ ] Every state has a screen, and I looked at each one.
- [ ] Left button and swipe right go back everywhere. The right button does the main action.
- [ ] A swipe that starts on each button presses nothing. Quick double taps break no limit.
- [ ] Closing at any moment loses nothing that matters. Opening with no, old or damaged state works.
- [ ] No timer, frame or read goes on for nothing, with the screen on, dim or off.
- [ ] Only what changed is redrawn. What moves reaches 30 fps on the charm.
- [ ] Memory while open and size are within the design's limits. After closing, `amulet mem` is as before.
- [ ] `flow` passes, also with the sanitizers (`-DMUSE_SIM_SANITIZERS=ON`), and so do `test-ui` and `e2e`.
- [ ] Nothing is left that could be shorter without being harder to read.
