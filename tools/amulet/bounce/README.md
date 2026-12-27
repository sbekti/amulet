# Bounce

The charm's port of Nokia's Bounce for Series 60 phones: all 21 levels, with the original's pictures and sounds. It is for the owner's charm
only. The game's files stay outside this repository, and neither they nor an app built from them may be committed or published.
`amulet apps` leaves it out.

## Build

1. Put your copy of the game, a Symbian installer (`.sis`), at `~/.local/share/amulet/bounce/bounce.sis`.
2. Run `amulet --wifi bounce --install`.

`convert.py` unpacks the installer and writes the app's `data.h`: levels as they are, pictures as bytes with 256 colors, sounds as Opus, and
the menus' letters from `montserrat.ttf`. The source is `apps/bounce/game.h` (the rules, which know nothing of the charm) and `apps/bounce/bounce.c` (drawing, input, sound and
screens).

## Check

The commands are at the top of each file. Run both after a change.

| | Shows that |
|---|---|
| `compare.c` | The rules are the original's. It runs the original's own ARM code (`original.h`) beside `game.h` in all levels and compares place, speed, size, lives, rings, points, powers, pages and sounds after each tick, to the last bit |
| `check.c` | The screens, keys, saving and drawing work: from the first start to the last level |

`amulet bounce --perf` builds an app that logs how long each part of a frame takes. Read it with `amulet --wifi console '>app.logs'`.

## What the original does

Found in its program, `Bounce.app`. The addresses in the source are offsets in that file.

- It ticks 128 times a second (`0x78d8`) and draws every sixth tick. A tick moves the ball in steps of a pixel at most (`0xb60`).
- Only what is on the current page moves and collides (`0x7fec`). A page is 352 x 168 pixels. It follows the ball by 176 pixels
  sideways and by 144 up and down.
- Spikes move every sixth tick, two of a page's moving objects at a time (`0x8320`). Platforms and the exit move with each tick.
- It saves when a level is complete, and never within one (`0x73f4`).

## Where the port differs

- It shows the whole screen, more of the level than the original's 176 x 168 pixels. "Wide View" in Options turns that off.
- It continues in the middle of a level. High scores have no names.
- All levels are open from the start. "Swipe Distance" in Options sets how far a quick swipe rolls the ball.
- A finger rolls the ball by sliding and makes it jump by swiping up or tapping, and the right button jumps. The original used the phone's keys.
- It draws its own menus, on blue or over the level that waits. The original used the phone's.
- The original's hidden key codes are a list. Tap the title picture five times, then pause.
- Pictures have 256 colors instead of the original's 646, most of which are a shade apart.
- The star on a bonus twinkles at regular times, not at random ones.

## Speed

An app is interpreted, at about 5 to 7 million steps a second, but `memcpy()` is native. So pictures are copied in runs of pixels, what
stands still is drawn once for each page, and a page to the side of the last one is drawn only where it is new. `W_PLOT` shows the picture
doubled without LVGL's scaling, which took three times as long. It runs at 26 to 29 frames a second in the fullest levels. The charm gives an app 30 at most.

The app is 323 KB and needs 720 KB of memory, more than the 512 that an app is sure of. It usually gets over 1 MB.
