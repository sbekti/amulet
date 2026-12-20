# Screen slides: design

For the Waveshare ESP32-S3-Touch-AMOLED-2.16 profile (`sdkconfig.xiaomuse`), which has the watch UI
(`CONFIG_MUSE_WATCH_UI`).

## Intent

Screens change as an instant cut, so nothing shows where a screen came from or which swipe leaves it. A
short slide shows the direction: each screen enters from the side it is swiped back towards.

## Goals

- The direction of a screen's entrance teaches the swipe that leaves it.
- The first frame after a press comes as soon as it did with the cut.
- Slides run at 28 fps or more on lists and 25 fps or more on full screens.
- One mechanism for every screen.

## Non-goals

- A visible back sign or hint.
- Screens that follow the finger.
- Other boards' navigation.

## Design

The old screen disappears at once. The new one's content starts 16 dp away and eases into place in 150 ms.
The time and the status icons stay still, except on the face, which moves as a whole.

| Change | The new screen enters from | Going back, the screen underneath enters from |
|---|---|---|
| Face to the apps list | bottom | top |
| Face to Quick Settings | top | bottom |
| Anywhere to Settings | right | left (the face) |
| Settings to a page, and deeper | right | left |
| Apps list to an app | right | left |

Every way out of a screen plays the same motion, so a screen always has one place. Touch works during a
slide, and a new change replaces one still running.

`muse_watch_slide_in()` (`muse_watch_ui.c`) animates the screen object's scroll offset to zero. Scrolling
moves the children without a layout pass and leaves the background in place. Children with
`LV_OBJ_FLAG_FLOATING`, the top bar and the scroll indicator, don't move.

An app's first frame is its own: the apps list stays on screen until the app's `on_start` has drawn.

## Approaches

1. **A short slide of the new screen (chosen).** One screen is drawn per frame.
2. **A full slide of both screens.** Two screens are drawn per frame, about 20 fps on this board. Saved
   pictures of both would need about 900 KB of PSRAM, which apps need (`muse_apps.c`, `RESERVE_BYTES`).
3. **Screens that follow the finger.** Two screens per frame again, and new gesture handling.
