# Screenshots on the microSD card: design

Hold the middle button and press the left one: the charm saves a picture of its screen on its microSD card.

## Goals

- Works anywhere, without a computer, on any screen LVGL draws. Always on, no setting.
- Fast, and no memory held between screenshots.
- Made of messages, sounds and drawing code the charm already has.

**Left out:** a gallery, downloading over Wi-Fi, a button in Quick Settings, sound of its own, Doom and a call's video (they draw past LVGL),
and Tailscale's sign-in page, which is private.

## What similar devices do

| Device | Taken from it |
|---|---|
| [Apple Watch](https://support.apple.com/en-gb/105060), [Pixel Watch](https://9to5google.com/2023/10/14/pixel-watch-2-screenshot-physical-buttons/), [Galaxy Watch](https://www.samsung.com/ca/support/mobile-devices/take-a-screenshot-on-your-galaxy-watch/) | Two buttons together |
| [Apple Watch, another way](https://www.macworld.com/article/671663/how-to-take-a-screenshot-on-apple-watch-2.html) | Hold one, then press the other |
| Android ([a copy of its code](https://gitlab.e.foundation/e/os/android_frameworks_base/-/commit/7bba5072d48a5e6dcce189ca900aeafd980b7ef4)) | `Screenshots/Screenshot_20261226-143015.png` |

## States

| When | What shows |
|---|---|
| Left pressed while middle is down, before its long press | The tap sound, if Tap Sound is on |
| Saved | The pill "Screenshot saved" |
| No card, not FAT32, full, or removed meanwhile | The alert "Screenshot Not Saved", "Insert a microSD card formatted as FAT32, with free space.", OK |
| Too little memory, or the screen can't be drawn now | The same alert, "Try again." |
| Tailscale's sign-in page | The same alert, "This page is private." |
| Another one while the last is being saved | Nothing |

A name that is taken gets `-2`, `-3` and so on. While the clock isn't set, the name is `Screenshot.png`.

## Buttons

- Middle acts when it is let go, so the screen is unchanged when left goes down. Left first is Back, as before.
- After a screenshot neither button does anything else until its next press. An app doesn't hear of left at all.
- Middle closes an alert when it is let go, no longer when it goes down, so an alert can be in the picture. Held, it closes the alert and
  opens the power menu.
- A dark screen, and the press that lit it, take no screenshot.
- Middle is read from the power chip every 20 ms, left every 10. Left going down reads the chip too, or both pressed together could be Back.

## Approaches

| Approach | Trade-off |
|---|---|
| **An RGB PNG, compressed by the chip's ROM (chosen)** | No library and little code. Some 170 KB of PSRAM while saving |
| The same with a palette | 0.15 s faster and smaller files, for a color table and a second kind of file |
| The ROM's own PNG function | One call, but it needs a `malloc()` that the ROM doesn't have in this build |
| LodePNG, which LVGL has | One call, but the whole picture several times over in memory: too much beside a large app |
| A BMP | Simplest, but 690 KB a picture |

Measured on the charm, Home:

| Part | Time |
|---|---|
| Drawing the screen | 46 ms |
| Compressing it, RGB | 280 ms, 13.4 KB with 32 probes |
| Compressing it, with a palette | 125 ms, 9.0 KB |
| Opening the card | 67 ms |
| Writing 15 KB at once from PSRAM, or in 4 KB pieces from internal RAM | 54 ms, or 65 ms |

PNG's Up filter made 60 stored pictures of its screens a third larger, so there is none.

## Design

- **Capture** (`muse_ui.c`): `muse_charm_draw()` draws the screen and the layers over it into one RGB565 buffer, then the talk ring and the
  status dot are painted as at a flush. Another task does this under the display's lock. USB, Wi-Fi and the card share it.
- **PNG** (`muse_png.c`): pure C, a row at a time, into the ROM's compressor and out to a callback.
- **Saving** (`muse_screenshot.c`): a task that lives for one screenshot. It captures, opens the card, and compresses into the file. A file
  that couldn't be finished is deleted.
- **Buttons** (`muse_charm_buttons.c`): one more action.
- Turning off and restarting wait up to 2 s for a screenshot being saved.

## Limits

- Targets: saved within 1 s (measured: 0.5 to 0.65 s), 5 KB of flash, 100 bytes of static internal RAM, and all memory back afterwards.
- A timer that rings while middle is down over another alert is closed as middle is let go.
- Whoever has the card can read the pictures. A locked charm and a guest can take them.
- Music lists the folder "Screenshots", empty.
- The file's date is in UTC, as the firmware sets no time zone. Its name has the local time.
