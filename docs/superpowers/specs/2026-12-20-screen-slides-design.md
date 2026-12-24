# Screen slides: design

For the Waveshare ESP32-S3-Touch-AMOLED-2.16 profile (`sdkconfig.amulet`), which has the charm UI
(`CONFIG_MUSE_CHARM_UI`).

## Intent

Screens change as an instant cut, so nothing shows where a screen came from or which swipe leaves it. A
short slide shows the direction: each screen enters from the side it is swiped back towards.

## Goals

- The direction of a screen's entrance teaches the swipe that leaves it.
- The first frame after a press comes as soon as it did with the cut.
- Slides run at 28 fps or more on lists. Full screens aim for 25; apps slide even below that, so that every
  screen moves the same way.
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

A slide moves a picture that stays the same, so `muse_charm_slide_in()` (`muse_charm_slide.c`) draws the screen once, into PSRAM
(450 KB, freed after it), and sends that picture to the panel at each step, shifted, without LVGL. A profile showed why: nearly
half of the drawing was filling the background again, for every step. The widgets are in their places from the start, for touch too.
Children with `LV_OBJ_FLAG_FLOATING`, the top bar and the scroll indicator, stay still and on top. LVGL's refresh waits until the slide
ends, and the avatar pauses.

The first step draws, not the call, so of two changes in a row only the last is drawn. A screen with something over it, such as an
alert or the lock, shows at once, and so does one without memory for its picture. Something that covers it midway ends the slide.

An app's first frame is its own: the apps list stays on screen until the app's `on_start` has drawn.

## Approaches

1. **A short slide of the new screen (chosen).** One picture is sent per frame. Drawing the screen again for each frame, as LVGL's
   own scrolling does, took 39 ms on the face and 47 in Pomodoro. Sending the picture takes 28.
2. **A full slide of both screens.** Two screens are drawn per frame, about 20 fps on this board. Saved
   pictures of both would need about 900 KB of PSRAM, which apps need (`muse_apps.c`, `RESERVE_BYTES`).
3. **Screens that follow the finger.** Two screens per frame again, and new gesture handling.

## Measured

`amulet fps`, medians of three. The rate covers the slide's frames, first to last.

| Change | Slide, fps | First frame after the press, ms (with the cut) |
|---|---|---|
| Apps list opens | 31 | 131 (130) |
| Settings opens | 31 | 127 (128) |
| A Settings page opens, goes back | 32, 31 | 168, 84 (167, 85) |
| Quick Settings opens | 34 | 115 (124) |
| Back to the face from the apps list, Settings, Quick Settings | 22, 23, 24 | 126, 81, 111 (126, 81, 111) |
| Pomodoro opens, goes back to the list | 21, 27 | 198, 79 (128, 79) |

The face and Pomodoro redraw the whole screen each frame, and Pomodoro's frames take about 10 ms longer than the
face's. Pomodoro's first large frame is now its own. With the cut it was the apps list, redrawn to show the
"Opening" note, which no longer redraws the list.
