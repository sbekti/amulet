# Listening glow, and faster sending to the panel: design

While Muse listens on Home, a red ring marks the screen's edge. A glow that looks like light in glass, and swells with the voice, replaces it
there. What makes the glow fast enough also speeds up the screens the charm already has.

## Goals

- The glow runs at 60 fps on Home while Muse listens, and never below 30.
- The voice turn stays as it is: no lost audio, no later start, and the avatar as smooth as before.
- It takes next to nothing: see Limits. Nothing stays in memory once Muse stops listening.
- Every screen sends its pixels to the panel faster, without more memory.

## Non-goals

- The glow in calls, in apps, over video, on other screens or on other boards. The red ring stays there: it says that the microphone is on.
- A glow for thinking or speaking, a setting for it, and colors to choose.
- Bending the picture under the glow. The look comes from color alone.

## Similar work

| Work | What it shows |
|---|---|
| [Glow on an ESP32](https://x.com/localghost/status/2137408538947580364) | The look. Over 30 fps by a simulator to test against, assembly and partial redraws |
| [lilygo-siri-orb](https://github.com/diegotl/lilygo-siri-orb) (MIT) | An ESP32-S3 with a CO5300: 50 to 60 fps for about 64,000 pixels a frame, in C++ on both cores. It keeps the panel's bus for itself |
| [siri-ribbon-shader](https://github.com/mark-x64/siri-ribbon-shader) (MIT) | The ribbon: one wave drawn in red, green and blue, a little apart. White where they meet, orange and blue where they part |
| [glsl-playground](https://github.com/aaaa-zhen/glsl-playground) | iOS 26's edge light: a sharp line and a wide falloff. It holds data taken from iOS, so nothing is copied from it |

## The glow

It covers the 40 pixels along the panel's edge and follows its corners (radius 70). Two ribbons run around it in opposite directions, each lit
in a warm, a white and a cool color, a little apart. A thin steady line marks the very edge. Buttons, icons and the time stay in front.

| State | Edge of the screen |
|---|---|
| Muse listens, Home in front | The glow. Low and slow in silence, wider and brighter with the voice (`muse_state_level()`) |
| The same with Reduce Motion | The glow, still |
| Muse listens, another screen in front, or a call | The red ring, as today |
| No memory for the glow | The red ring |
| Listening ends | The glow fades out in 150 ms |

The three buttons keep their jobs.

## How it is drawn

1. **No picture of the glow is kept.** For each of 450 places along the edge, one frame works out where the six lights are and how wide and
   bright they are. A pixel's color is then six lookups in one curve, a sum, and one lookup that turns stacked light white. Neighbors along the
   edge share it, 4 pixels at a time.
2. **No map of the screen.** On the straight sides a pixel's place is its row and column. The four corners share one eighth of a corner.
3. **What is under it is kept in tiles of 8 x 8 pixels, and only those that aren't black.** Of 1,092 tiles, 167 to 287 aren't on the eight
   pictures of Home in the tests: 22 to 37 KB in place of 134. A black tile needs no blending either.
   `on_flush_start()`, which paints the ring today, fills them from what LVGL draws, so a new minute or icon shows at once.
4. **Straight to the panel** with `draw_frame`, as slides and lists do: the top, the bottom, and the two sides. LVGL draws nothing for a frame
   of the glow.
5. **Only what changed.** A part of the edge whose light is the same as in the last frame isn't sent.
6. **Assembly last.** The sum and the blending get the chip's vector instructions, as `muse_yuv_pie.S` does for video, only if the measured
   gain is 1 ms a frame or more. The C version stays as the reference that the tests compare with.

It is one file, `muse_glow.c`, with no LVGL in it, so the simulator and the host tests draw the same pixels as the charm.

## Sending to the panel

The charm sends a picture in pieces of 7,680 bytes. Each takes 0.19 ms on the wire, and then the wire waits about 0.075 ms (measured at
40 MHz) until the next one starts: 60 times for a full screen. It waits on purpose. ESP-IDF's lock for the bus can lose a task that asks for
the bus while a piece is on its way, and then the screen hangs.

A task that already has the bus doesn't ask for it (`spi_bus_lock_acquire_start()` returns at once). So the sending task takes the bus once for
a picture, with nothing on the wire, queues the pieces one after another, waits for the last, and gives the bus back. Giving it back matters:
holding it keeps the chip's clock up and would cost battery.

`esp_lcd` takes and gives the bus for each piece, so the panel gets an `esp_lcd` IO of its own with the same functions. The panel's driver, LVGL
and the slides don't change. Only this board uses it.

Expected, not measured: 16 ms for a full screen becomes about 12. Slides, lists, video and the glow all gain.

## The rest of the UI

Most of the tricks are in use already: slides and lists go to the panel as pictures, only what moves is redrawn, and both cores draw. What is left:

| Trick | Decision |
|---|---|
| Send pieces without gaps | Yes, for every screen |
| Don't paint black behind an opaque picture | Yes, if Music's cover shows it: up to 9 ms a frame on a large picture, for a few lines |
| Vector instructions in LVGL's fills and copies | No. Memory is the limit, not math: `-O2` gained 0.7 of 27.7 ms and took 128 KB of flash |
| Drawing in internal memory | No. Wi-Fi and Bluetooth need it |
| Tiles for the pictures of slides and lists | No. They are full of content, and freed after use |

## Limits

| | Glow | Sending |
|---|---|---|
| Flash | 4 KB | 2 KB |
| Internal memory, always | 64 bytes | 100 bytes |
| PSRAM while Muse listens | 52 KB: tiles 40, places 7, corner 3, curves 1 | 0 |
| PSRAM otherwise | 0 | 0 |
| Processor, a frame of the glow | 8 ms | less than today |

A milestone that passes a limit stops there until the owner decides.

## Approaches

- **Compute each strip as it is sent (chosen).** The least memory.
- **Keep the glow as a picture along the edge, 36 KB, and copy it out.** Simpler loops, but each pixel goes through slow memory twice more.
- **Play a stored animation.** The least math, but hundreds of KB of flash, and it can't follow the voice.
- **An LVGL widget.** The least code, but LVGL redraws everything under it each frame.

## Milestones

| | Milestone | Done when |
|---|---|---|
| 1 | The glow in the simulator | The same look as the approved mockup, a reference picture, host tests for corners, tiles, a full tile store and no memory |
| 2 | The glow on the charm | 30 fps or more, within the limits, a turn's audio complete |
| 3 | Sending without gaps | `amulet fps` better on slides and lists, two hours of constant drawing without a lost piece, the same current asleep |
| 4 | The glow at 60 fps | Measured part by part; assembly only where it gains 1 ms |
| 5 | Opaque pictures | 3 ms a frame or more on Music's cover, else dropped |

Milestone 3 can hang the screen if the reading of ESP-IDF is wrong, so it is a commit of its own that can be taken back alone.

## Checks

- Host tests and `amulet test-ui`: each state in the table, and the pixels of the C and the assembly version compared.
- On the charm, medians of three before and after: `amulet fps`, `amulet mem`, `amulet size`. A device test for a voice turn on Home and one
  for the red ring elsewhere.
- By the owner: the look on the glass. A screenshot shows neither the glow's motion nor tearing.
