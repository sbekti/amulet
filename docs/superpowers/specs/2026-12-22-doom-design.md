# Doom: design

Shareware Doom (Episode 1) on the Waveshare ESP32-S3-Touch-AMOLED-2.16 charm, installed from the App Store. It also
describes native apps, which Doom is the first of.

## Goals

- The original game: 320x200 picture at 4:3, OPL2 music, sound effects, all three demos, the screen melt, saves.
- 35 frames a second, Doom's own rate, and never below 30 on average.
- No microSD card. One tap installs it and one removes it.
- Nothing left behind: memory, settings and tasks are as they were before it opened.
- Almost no cost to a charm without it: at most 32 KB of firmware flash, and no static internal RAM.

**Not in scope:** other WADs, multiplayer, other boards, lower detail to gain speed.

## Approaches

| Approach | Trade-off |
|---|---|
| **Port [rp2040-doom](https://github.com/kilograham/rp2040-doom) as a signed native module (chosen)** | Runs in 264 KB of RAM with data compressed to 1.8 MB. Its renderer and platform code are written for the RP2040 and need porting |
| [doomgeneric on this board](https://github.com/FDavis348915654/esp32s3-amoled216-doom) | Works today at a reported 27 fps without music, but needs the 4.1 MB WAD and replaces the firmware |
| A WebAssembly app | Sandboxed, but interpreted, and linear memory can't map the game data from flash |
| Linked into the firmware | Simplest to call, but its code is copied to PSRAM on every charm all the time |

## Storage

| Part | Size | Where |
|---|---:|---|
| Engine, signed | 279 KB, under the 384 KB that an app may take | `apps`, loaded into PSRAM while it runs |
| Game data (`doom1.whx`) | 1,800,344 B | `mg_queue`, mapped and read in place |
| Saves | 6 of 16 KB | `mg_queue`, after the data |

The app's file is a WebAssembly module without code. Two custom sections hold its manifest and the signed native module, so the
App Store, the apps list and removal treat it as any app. `esp32/components/muse_apps/include/muse_native_api.h` describes the
module and what the firmware offers it.

The module names its data by SHA-256. When Doom opens and the data isn't there, the charm downloads it from the App Store's server,
a sector at a time. The first sector is written last, and the whole is checked, so a download cut short starts again.

`mg_queue` keeps push-to-talk recordings made while neither the phone nor Muse can be reached, if the phone app has turned
that on. Live talking and calls don't use it. Nothing is recorded there while Doom's data is, and Doom doesn't take the space
while recordings wait in it. Removing Doom, with its saves, erases the space in the
background and gives it back without a restart.

## Memory

- The firmware keeps a list of all memory and semaphores the module asks for, and frees what is left when it ends.
- Code, data and task stacks are in PSRAM. Internal RAM holds 1 KB: one line of the picture, and a lock, because the ESP32-S3 has no
  atomic instructions for PSRAM.
- The module's code and data are loaded afresh at every start.

## Speed

| Core | Tasks |
|---|---|
| 1 | The game, and its half of the drawing |
| 0 | The other half of the drawing and, while it waits, the sound. The picture to the panel |

Two choices keep the rate up with sound on. The music chip's waves are computed for every other of its 49,716 samples a second, which
is still more than the 16,000 that the charm plays. And the sound is mixed up to 64 ms ahead, on the core with time to spare.

Measured with the game's demos and sound: 32 to 38 pictures a second, 34 on average, with the game itself always at 35 steps a second.

## Flash

Mapped flash can't be read while flash is written or erased
([ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/v6.0.3/esp32s3/api-reference/peripherals/spi_flash/spi_flash_concurrency.html)).
With code in PSRAM, ESP-IDF 6.0.3 keeps the cache on during a write, so other tasks keep running and could read garbage.
So the flash chip's erase and program commands wait until no module's task reads, which each allows at least once a picture.

Playing only reads flash. A save, also the one on leaving, erases and writes 4 to 16 KB. The log says how many writes there were.

## Starting and stopping

- Doom runs alone: LVGL is paused, and the CPU stays at full speed.
- It ends with the middle button held, the screen's timeout, a timer that is over, a nearly empty battery, or a request to stop. It has 3 s
  to save the game, and opens with it the next time. Quit in its menu forgets that game.
- Tasks return from their function, and are never killed. If one doesn't within 2 s, the charm restarts.
- The engine's fatal errors end its tasks and show a message.
- A save's first 16 bytes are written last, and it has a checksum: a damaged one counts as none.

## Controls

The picture is 480 x 360, in the middle. In the black above it stand the names of the side buttons, each beside its button, and in the
black below it where to swipe. They are always there, in the charm's own font at Wear's sizes, gray to spare the OLED.

| Control | In a level | In a menu | [On other screens](2026-12-22-buttons-design.md) |
|---|---|---|---|
| Left (BOOT) | "Open": doors and switches | "Back": a page | Back |
| Middle (PWR) | "Menu" | "Close" | Home |
| Middle, held | "Exit": saves and goes Home | The same | The power menu |
| Right (KEY3) | "Fire", also while held | "Select" | The main action. Held, it talks to Muse |
| Swipe on the left | "Move": a stick where the thumb lands. Further is faster | "Choose" | |
| Swipe on the right | "Look" | "Choose" | |
| Touch | "Weapon", the only touch button, looks like one | Anywhere: selects | |

Doom is always upright, whatever Settings > Display > Rotation says, so the names stay beside their buttons.

The charm's swipes, down from the top edge for Quick Settings and up from the bottom edge for Home, do nothing in Doom: the
thumbs start there. Holding right doesn't call Muse, because it fires.

## Trust and licenses

- Native code controls the whole charm, so the module carries the firmware's signature and is verified before it loads.
- There is no way to load an unsigned one.
- The engine is GPL-2.0-or-later. Its source is in `apps/doom` under GPL-3.0, which is
  [compatible with Apache-2.0](https://www.apache.org/licenses/GPL-compatibility.html).
- The game data is a converted copy of the shareware `DOOM1.WAD`.

## Verification

- **Host:** the demos draw the same pictures after each change to the engine (`apps/doom/host/host.c`), and run with sanitizers.
- **On the charm:** `amulet hil doom` opens Doom, plays, leaves, and compares free memory.
