# Apps grid: design

The apps screen of the Waveshare ESP32-S3-Touch-AMOLED-2.16 charm becomes a grid of named icons in the owner's order.
It replaces the list in `2026-12-18-apps-menu-design.md`. The gestures that open and close the screen stay as they are, and a pull down closes it too.

## Why

The list shows three full rows at a time. With seven apps, Activity, App Store and Settings it is ten rows, about two and a
half screens. Reaching an app should take a swipe up and one tap.

## Goals

- Nine apps show at once, with their names, without scrolling.
- An app stays in its place until the owner moves it, so its place can be learned.
- The screen looks like Quick Settings, which is also three by three.

- App icons and system icons are one set.
- Scrolling is limited by the display link and not by drawing.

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
69 x 69 dp.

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
| Grid | 414 x 414 px under the 66 px top bar: nine square cells of 138 px (69 dp), all of each touchable |
| Icon | A 48 px Material icon on the app's color, 84 px across |
| Name | The 24 px body font, centered under the icon, on one line as wide as the cell. A longer name ends in "..." |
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
| Move: the new order can't be saved | The old order stays, and a note says "Couldn't save the new order" |
| Muse installs or removes another app during Move or the options | The grid updates, and Move or the options stay |
| Muse removes the app that is being moved, or whose options show | The normal grid is back |
| Left button, or a swipe right | Closes the options or cancels Move. On the normal grid, goes Home |
| Middle button, or a swipe up from the bottom edge | Home, which also cancels Move |
| A pull down that starts with the grid at its top | Home |
| Right button | Nothing. Held, it talks to Muse |
| 30 s without a touch | Home, as today |

## Pulling down to close

As in Android's launcher, whose [source](https://android.googlesource.com/platform/packages/apps/Launcher3/+/refs/heads/main/src/com/android/launcher3/touch/AllAppsSwipeController.java)
sets the rules: whether a drag can close the drawer is decided as the finger lands, by the
[list's scroll offset being 0](https://android.googlesource.com/platform/packages/apps/Launcher3/+/refs/heads/main/src/com/android/launcher3/FastScrollRecyclerView.java),
and the status bar's touches are the shade's. Wear OS has no such gesture: it closes with a swipe right, which stays.

| The finger lands | A swipe down |
|---|---|
| In the top 40 px | Quick Settings, as on every screen |
| Lower in the top bar and just under it, to 90 px | Nothing: it may have been meant for either |
| On the grid, scrolled | Scrolls, even if it reaches the top on the way |
| On the grid at its top | Closes it after 80 px (6.5 mm), at least twice as far down as sideways. A finger that went up first scrolls |
| On the grid, 0.3 s or less after it moved | Nothing: flicks to the top come in a row, and one too many would close it, as it does on Android |

Move, the options and the App Store don't close this way.

## Icons

The system's icons are Google's [Material Icons](https://developers.google.com/fonts/docs/material_icons), and Wear OS apps use the
same family. The apps' icons were 37 stroke drawings of this firmware's own, thinner than the system's beside them.

- Each of the 37 icon names now shows its Material icon on the charm: in the grid, in the App Store and on an app's page. The names
  don't change, so every published app gets its new icon without an update.
- **Pomodoro takes `tomato`**, a new name, and leaves `timer` to Stopwatch. The Material set has no tomato, so `tomato.svg` is drawn
  in its style and joins the icon font. Firmware must know the name before the app is published with it.
- Other boards draw icons at many sizes, so they keep the stroke drawings.

| Approach | Trade-off |
|---|---|
| **Material Icons in the charm's icon font (chosen)** | One set, sharp, and a glyph is copied and not computed. About 25 KB of flash |
| Better stroke drawings | No flash, but arcs and lines are computed for every frame of a scroll |
| Color pictures | Richer, but a style of their own, and larger to store and draw |

## Speed

The time of a frame goes into memory, not into icons: every pixel is filled, drawn, and copied out through PSRAM. A profile on
the charm showed what to leave out. With the first three below, the grid scrolls at 35 fps; the list did at 28.

- **One picture.** The cells are drawn once, into an image behind them, and then hidden. A scroll copies the image. The cells keep
  their touch and their names, and a pressed one draws itself over the image.
- **Nothing behind it.** The image tells LVGL that it covers what is below, which LVGL otherwise paints black first: 7 ms a frame.
- **One window for each band.** The display takes a band's pieces one after the other (Write Memory Continue, 3Ch) instead of a new
  window for each. This speeds up every screen: Settings scrolls at 31 fps instead of 28.
- **Memory for speed.** The image takes 115 KB of PSRAM for each row of apps, while the grid is open. It goes before an app opens.
  Without that memory, and while an app is being moved, the cells draw themselves and look the same.
- **Three bands.** The display is drawn 57,600 px at a time. The grid is 416 x 414 px, so it takes three bands, each a row. Its edges are
  on even columns, as the panel's windows are, so the image covers them whole and nothing is drawn under it.
- **Fixed positions.** Cells are placed once, by arithmetic. Scrolling causes no layout.
- **Only the grid redraws.** The top bar lies outside it, and the options screen is built when it is asked for.
- **A move shows at once.** Flash is written afterwards, and nothing redraws again if the store agrees.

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
- **`muse_apps_grid.c`** (new) is the charm's launcher: the grid, the options and Move. It has the same entry points as
  `muse_apps_launcher.c`, and `CONFIG_MUSE_APPS_NAV` chooses which one is built.
- **`muse_apps_launcher.c`** goes back to the SDK's list, without the charm's branches.
- **`muse_apps_icons.c`** has each icon's Material character beside its strokes, in one table.
- `app.list` tells Muse the apps in the owner's order. Its format doesn't change.

Left to the builder: the ring's and the dimming's exact look, within the charm's colors.

## Limits

| | Limit |
|---|---|
| Firmware flash | 40 KB more, nearly all of it icons |
| Internal RAM | No new buffers |
| PSRAM while the grid is open | 115 KB for each row of apps, 1 MB at most |
| Opening the grid | First frame no later than the list's (131 ms), measured before and after with `amulet fps` |
| Slide and scroll | Faster than the list (31 fps for its slide), measured on the charm before and after |
| Apps | 24, as today |

## Verification

- **Host tests:** in `test_app_store.py`, moving an app forward, back, to its own place and to a place that doesn't
  exist; the order after a restart, an update, a removal and a failed save.
- **Screens:** `apps` (nine), `apps-many` (scrolled, with a cut name), `apps-options` and `apps-move`.
- **On the charm:** `hil navigation activity store`, and a new `apps` test: open an app from the grid and come back, cancel
  Move both ways, move an app and move it back. It installs nothing and restores the order.
- **By hand:** names near the glass's rounded corners, and reading them at arm's length.
- `test_navigation.py`, `test_store.py` and `bench/fps.py` use the Settings row and need another way to open Settings.
