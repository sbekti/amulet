# Apps grid: design

The apps screen of the Waveshare ESP32-S3-Touch-AMOLED-2.16 charm becomes a grid of named icons in the owner's order.
It replaces the list in `2026-12-18-apps-menu-design.md`. The gestures that open and close the screen stay as they are.

## Why

The list shows three full rows at a time. With seven apps, Activity, App Store and Settings it is ten rows, about two and a
half screens. Reaching an app should take a swipe up and one tap.

## Goals

- Nine apps show at once, with their names, without scrolling.
- An app stays in its place until the owner moves it, so its place can be learned.
- The screen looks like Quick Settings, which is also three by three.

Not goals: folders, pages, search, recent or suggested apps, favorites on Home, a choice between grid and list, and other
boards. Boards without the apps menu gestures (`CONFIG_MUSE_APPS_NAV` and touch) keep their list.

## What similar devices do

| Device | Apps screen |
|---|---|
| [Apple Watch](https://support.apple.com/guide/watch/apd3cd8641c2/watchos) | Grid or list. In the grid, the owner holds an icon and drags it to a new place |
| [Apple Watch, watchOS 27](https://9to5mac.com/2026/06/29/watchos-27-has-brand-new-default-home-screen-for-apple-watch/) | Reported: suggested apps first, all apps below |
| [Wear OS](https://developer.android.com/training/wearables/user-interfaces) | Grid or list |
| [Galaxy Watch, One UI 8 beta](https://www.androidauthority.com/one-ui-8-watch-personalized-apps-screen-list-view-3572277) | Reported: the most used apps first |

Wear OS recommends [touch targets of 48 dp](https://developer.android.com/training/wearables/accessibility). A cell here is
75 x 67 dp.

## Screen

```
 09:41                     status
  (Calc)     (Clawd)    (Music)
Calculator Clawdmeter    Music
  (Pomo)     (Sampl)    (Stopw)
 Pomodoro   Sampler   Stopwatch
  (Timer)    (Activ)    (Store)
  Timer     Activity  App Store
```

| Part | Size or rule |
|---|---|
| Top bar | As on every list: the time and the status icons. No "Apps" title |
| Cell | 150 x 134 px, three to a row, all of it touchable. Column centers at 90, 240 and 390 px |
| Icon | The app's glyph on its color, 84 px across. The first row's center is at 108 px |
| Name | The 24 px body font, centered under the icon, on one line of at most 144 px. A longer name ends in "…" |
| Order | The owner's apps, then Activity, then App Store. These two are always last |
| More than nine | The grid scrolls down and stops on whole rows, with the usual scroll indicator |

- **Settings leaves this screen.** Quick Settings has it, and opens from the top edge on every screen.
- **New apps** go after the owner's other apps. An update keeps the app's place. An app that is removed and installed again
  is new.
- **After the firmware update** the apps start in the order the list had.
- **Back from an app** shows the grid scrolled to where it was.

## Holding an app

Holding an app opens its options: its icon and name, then **Move** and **Remove**. Move is left out while only one app is
installed. Activity and App Store have no options.

**Remove** asks "Remove App?", as today.

**Move** is two taps, the app and its new place:

1. The grid comes back where it was scrolled. "Move Sampler" takes the place of the time and status icons, a ring marks
   Sampler, and Activity and App Store are dimmed.
2. The owner scrolls if needed and taps the app whose place Sampler should take. Sampler goes there and the apps between
   the two places shift by one. The ring goes and the normal grid is back.

## States and buttons

| Situation | What happens |
|---|---|
| An app is tapped | It opens. If the charm is busy, a note says "Busy: try again", as today |
| No apps installed | Activity and App Store show |
| Move: the app itself, Activity, App Store or an empty place is tapped | Nothing. Move goes on |
| Move: the new order can't be saved | The old order stays, and a note says "Couldn't move Sampler" |
| Muse installs or removes another app during Move or the options | The grid updates, and Move or the options stay |
| Muse removes the app that is being moved, or whose options show | The normal grid is back |
| Left button, or a swipe right | Closes the options or cancels Move. On the normal grid, goes Home |
| Middle button, or a swipe up from the bottom edge | Home, which also cancels Move |
| Right button | Nothing. Held, it talks to Muse |
| 30 s without a touch | Home, as today |

## Approaches

| Approach | Trade-off |
|---|---|
| **A grid with names (chosen)** | Nine apps at once, and names tell apart icons that look alike. Long names are cut |
| Recent apps above the list | The last apps are close, but their places keep changing and the rest is still a long list |
| Favorites on Home | No swipe, but it crowds Muse's face and the other apps still need a screen |

| Order | Trade-off |
|---|---|
| **The owner's (chosen)** | Nothing moves by itself. Needs Move |
| Alphabetical | Nothing to build, but a new app shifts the others |
| Most used first | No setup, but icons move by themselves |

| Moving an app | Trade-off |
|---|---|
| **Tap the new place (chosen)** | Works across a scrolled grid, with large targets, and nothing has to follow the finger |
| Drag the icon | Familiar from phones, but the finger hides the icon and dragging competes with scrolling |

## Design

- **Order:** `catalog.json` already lists the apps in the order the screen shows them, so that array is the owner's order. No
  new file, setting or version.
- **`muse_apps_catalog.c`:** `muse_apps_catalog_move(id, to)` moves an entry and saves the catalog, which is replaced
  whole. If that fails, the old order is put back.
- **`muse_apps_store.c`:** `muse_apps_store_move()` posts to the store's task, as `muse_apps_store_remove()` does. The new
  list reaches the launcher through the store's revision.
- **`muse_apps_launcher.c`:** with the apps menu gestures, a wrapping grid in place of the rows, the options and Move. The
  list for other boards stays. A rebuilt grid keeps its scroll position.
- **`muse_charm_ui.c`** supplies the top bar, buttons and scroll indicator.
- `app.list` tells Muse the apps in the owner's order. Its format doesn't change.

Left to the builder: the ring's and the dimming's exact look, within the charm's colors, and how the grid shares code with the
list.

## Limits

| | Limit |
|---|---|
| Firmware flash | 4 KB more |
| Internal RAM | No new buffers |
| Opening the grid | First frame no later than the list's (131 ms), measured before and after with `amulet fps` |
| Slide and scroll | 28 fps or more, as for lists |
| Apps | 24, as today |

If drawing the glyphs is too slow while scrolling, the grid must be made faster, not the icons smaller.

## Verification

- **Host tests:** in `test_app_store.py`, moving an app forward, back, to its own place and to a place that doesn't
  exist; the order after a restart, an update, a removal and a failed save.
- **Screens:** `apps` (nine), `apps-many` (scrolled), `apps-long` (a cut name), `apps-options` and `apps-move`.
- **On the charm:** `hil navigation activity store`, and a new `apps` test: open an app from the grid and come back, cancel
  Move both ways, move an app and move it back. It installs nothing and restores the order.
- **By hand:** names near the glass's rounded corners, and reading them at arm's length.
- `test_navigation.py`, `test_store.py` and `bench/fps.py` use the Settings row and need another way to open Settings.

## Left out

- **An icon of its own for Pomodoro.** It shares Stopwatch's, and now they are told apart by color and name. A new icon needs a
  firmware release before the app can use it, so it is a separate change.
