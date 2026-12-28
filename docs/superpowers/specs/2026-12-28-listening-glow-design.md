# Listening glow, and faster sending to the panel: design

While the microphone is on for Muse, a red ring marks the screen's edge. A glow that looks like light in glass, and swells with the voice,
replaces it everywhere on the charm. What makes the glow fast enough also speeds up the screens the charm already has.

## Goals

- The glow runs at 60 fps on Home while Muse listens, and never below 30.
- One sign for the microphone, not two: the ring's drawing is no longer part of the charm's firmware.
- The voice turn stays as it is: no lost audio, no later start, and the avatar as smooth as before.
- It takes next to nothing: see Limits. Nothing stays in memory once Muse stops listening.
- Every screen sends its pixels to the panel faster, without more memory.

## Non-goals

- Other boards. They keep the ring, which is made for screens of any shape.
- Recorder. It has its own sign, in the status bar.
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
in a warm, a white and a cool color, a little apart. A thin steady line marks the very edge.

| State | Edge of the screen |
|---|---|
| Muse listens, Home in front | The glow, low and slow in silence, wider and brighter with the voice (`muse_state_level()`). Buttons, icons and the time stay in front: a black pixel takes all of the light, one whose brightest channel is a third or more takes none |
| Anything over Home, another screen, an app | The glow over it, so that a bright screen can't hide that the microphone is on |
| A slide or a scrolling list, which LVGL doesn't draw | The same |
| A call | The same as in a turn. It swells with the owner's voice only, not with Muse's |
| Reduce Motion | The glow, still |
| A press too short to talk | The glow comes and goes, as the ring did |
| The microphone goes off | Gone with the next frame |
| No memory for it | It tries again with each refresh |

The three buttons keep their jobs.

## How it is drawn

1. **LVGL redraws the edge, and the glow is painted on what it drew.** `on_flush_start()` painted the ring that way. Nothing under the
   glow is kept, and a new minute or icon can't tear a hole in it. The work is done in LVGL's task, below the voice's priority.
2. **The light is worked out along the edge, not for each pixel.** For each of 450 places a frame has two numbers for each ribbon: how far the
   light reaches in and how bright it is. The three colors read the same numbers 12 places apart. A color is then six lookups in one curve,
   a sum, and one lookup that turns stacked light white. Neighbors along the edge share it, 4 pixels at a time.
3. **Corners share one table** of an eighth of a circle, and each is worked out once a frame.
4. **Whole numbers only** once the tables are made, as the glow starts.
5. **Its own timer**, since Home's runs at 25 fps.

It is one file, `muse_glow.c`, with no LVGL in it, so the simulator and the host tests draw the same pixels as the charm.

If the charm shows that LVGL's redraw is what keeps it from 60 fps, the next step is to send the edge without LVGL and keep what is under it in
tiles of 8 x 8 pixels, only those that aren't black (22 to 37 KB). Vector instructions come last. Each stays only if it gains 1 ms a frame.

## Sending to the panel

The charm sends a picture in pieces of 7,680 bytes. Each takes 0.19 ms on the wire, and then the wire waits about 0.075 ms (measured at
40 MHz) until the next one starts: 60 times for a full screen. It waits on purpose. ESP-IDF's lock for the bus could lose a task that asks for
the bus while a piece is on its way, and then the screen hangs.

Queueing a transaction doesn't ask for the bus: `spi_device_queue_trans()` leaves it to the interrupt, which starts the next piece as one ends.
`esp_lcd` asks for it with each piece, to send the command before the pixels. The panel therefore gets an `esp_lcd` IO of its own:

- **Pixels:** one transaction with the command, the address and the pixels, queued. At most two are out, one for each buffer.
- **Everything else:** collects what is out first, then sends with nothing on the wire, as now.

The bus is never held, so the chip can still sleep. The panel's driver, LVGL and the slides don't change. A board opts in; only this one does.
A piece that never comes back is handled as today, and its buffer isn't used again until the driver returns it.

Expected, not measured: 16 ms for a full screen becomes about 12.

## The rest of the UI

Most of the tricks are in use already: slides and lists go to the panel as pictures, only what moves is redrawn, and both cores draw. What is left:

| Trick | Decision |
|---|---|
| Send pieces without gaps | Yes, for every screen |
| Don't paint black behind an opaque picture | Yes, if Music's cover shows it: up to 9 ms a frame on a large picture, for a few lines |
| Vector instructions in LVGL's fills and copies | No. Memory is the limit, not math: `-O2` gained 0.7 of 27.7 ms and took 128 KB of flash |
| Drawing in internal memory | No. Wi-Fi and Bluetooth need it |

## Limits

| | Glow | Sending |
|---|---|---|
| Flash | 4 KB | 2 KB |
| Internal memory, always | 0 | 100 bytes |
| PSRAM while Muse listens | 12 KB | 0 |
| PSRAM otherwise | 0 | 0 |

A milestone that passes a limit stops there until the owner decides.

## Approaches

- **Paint on what LVGL redraws (chosen).** The least memory and code, and always right about what is under it.
- **Send the edge without LVGL.** Perhaps faster, but it keeps what is under the glow, and has to notice every change to it.
- **Play a stored animation.** The least math, but hundreds of KB of flash, and it can't follow the voice.

## Milestones

| | Milestone | Done when |
|---|---|---|
| 1 | The glow in the simulator | The look of the approved mockup, a reference picture, host tests |
| 2 | The glow on the charm | 30 fps or more, within the limits, no audio lost |
| 3 | Sending without gaps | `amulet fps` better on slides and lists, the long test below, the same current asleep |
| 4 | The glow at 60 fps | Measured part by part; a trick stays only if it gains 1 ms |
| 5 | Opaque pictures | 3 ms a frame or more on Music's cover, else dropped |

Milestone 3 is a commit of its own that can be taken back alone.

## Checks

- Host tests and `amulet test-ui`: each state in the table, and the pixels of the C and the assembly version compared.
- On the charm, medians of three before and after: `amulet fps`, `amulet mem`, `amulet size`. A device test for the glow on Home and one
  over another screen.
- Lost audio and lost pieces are counted and readable from the console. Both stay 0 over many turns with the glow.
- Sending: two hours of drawing mixed with turns, Wi-Fi traffic, brightness, rotation, sleep and waking.
- By the owner: the look on the glass. A screenshot shows neither the glow's motion nor tearing.
