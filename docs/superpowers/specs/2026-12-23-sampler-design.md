# Sampler: design

An installable app for the Waveshare ESP32-S3-Touch-AMOLED-2.16 charm: pads that each play a short sound.

## Goals

- One tap plays a sound at once. The likeliest pads show without scrolling.
- Everything is inside the app: no microSD card and no download.
- Every sound and icon in this repository is original or in the public domain, so the App Store can carry them.
- An owner can build it with recordings of their own, for their own charm.
- The firmware gains general calls that any app can use, and holds almost no memory while they are unused.

Not goals: recording, layering, looping, a volume for each pad, reordering, and adding sounds on the charm.

## What similar apps do

| App | What it does |
|---|---|
| [CatFX](https://apps.apple.com/us/app/id1531026660) (Apple Watch) | Six buttons, each with a sound you record |
| [Thwip](https://apps.apple.com/app/apple-store/id6466668240) (iPhone, Apple Watch) | Taps play. Has an air horn, a rimshot, a sad trombone and crickets |
| [FunFX](https://apps.apple.com/om/app/funfx/id6767931905) (iPad) | Applause, buzzers, rimshots and sad trombones |

## Screen

One scrolling list, two pads to a row. A pad is about 88 x 64 dp, with an icon over a short name. Six show at once.

| Place | Pads, in order |
|---|---|
| First screen | DJ Horn, Startup, Modem, Rimshot, Trombone, Wrong |
| One scroll | Applause, Crickets, Correct, Drum Roll, Scratch, Fart |
| Last | Boing, Duck, Whistle |

Pages to swipe between were turned down: a swipe right is Back on the charm.

| Situation | What happens |
|---|---|
| A pad is tapped | It plays, and is lit until its sound ends |
| The pad that plays is tapped | It starts again from the top |
| Another pad is tapped | It cuts in at once |
| A pad is held for 2 seconds | It gets a ring, and the top says "Move" and its name. A tap on another pad gives it that place, and those between make room, as in the apps menu. Left button or a swipe right gives up |
| Right button | Stops the sound. Held, it talks to Muse |
| Left, middle, or a swipe right | Back or Home, and the sound stops |
| Music is playing | It waits during the sound, then goes on |
| Muse listens or speaks, or an alert rings | The sound stops. A tap does nothing |
| Speaker off, volume 0, or Flip to Mute | The pad says "Muted" for 3 s, in place of its name |

## Approaches

| Approach | Trade-off |
|---|---|
| **The app holds the clips, the firmware plays an .opus file from the app's memory (chosen)** | Small and general. The app decides what a pad is |
| Clips in the firmware | Every charm would carry them, and a new sound would need a firmware release |
| The app computes the sound itself | No clips to store, but too slow in WebAssembly for a tap to feel instant |
| The `music` device plays the clips | Nothing new, but it would lose the owner's song and place, and go on to the next file |

## Design

**Apps API 1.10**

- `sound_play(data, len)` takes an .opus file of up to 64 KB and returns an operation, as `file_read` does. `EV_DONE` says that it
  ended or was cut short. `sound_stop()` stops it.

**Firmware**

- `components/libopus` serves Opus to whatever selects `CONFIG_MUSE_OPUS`: `mg_opus.h` for packets, which Bluetooth audio had to itself
  before, and `ogg_opus.h` for the packets of an `.opus` file. The linker leaves out what nobody calls, here the encoder.
- `muse_clip.c`, behind `CONFIG_MUSE_CLIP`: copies the file to PSRAM and decodes it into a small ring, on a task of its own that ends
  with the app. Closing an app cancels its sound first, so nothing waits for it.
- `muse_voice.c`: the idle loop asks the clip for sound before it asks the music. A clip keeps the codecs awake and silences Tap
  Sound, as music does. While a clip loads or runs dry the speaker gets silence, never a piece of the music.
- `muse_apps_icons.c` gains the launcher icon `pads`.
- `muse_charm_scroll_indicator()` is the scroll indicator of Settings and the apps list, for any scrolling column. `SCROLLBAR_ON` shows it in
  an app, and `charm_list()` asks for it.
- An app can be 384 KB (`MUSE_APPS_MODULE_MAX`).

**Sounds and icons**

`tools/amulet/sampler/make_sounds.py` makes the sounds from oscillators and noise, and writes `apps/sampler/samples.h`. The icons are
pixel art of 24 x 24, a letter for each pixel (`apps/sampler/icons.h`). A `W_PLOT` draws them twice as large and keeps only the letters.
A pad gets its icon by a word in its name, or else a music note.

The order of the pads is saved once one has moved, as a hash of each one's name, so it outlives a build with other pads: new ones go where that build has them.
A pad under a finger keeps its color and gets a rim, because its icon is drawn on that color.

`amulet sampler` builds the app from the recordings in `~/.local/share/amulet/sampler` instead (`tools/amulet/sampler/convert.py`). Each
file is a pad, up to 30 s long. `pads.csv` beside them sets names, order, lengths and icons, which can be pixel art of the owner's, up to
32 pixels a side. That build stays outside the repository and has an ID of its own, `mysampler`, as the private Clawdmeter does.

Only the pads on the screen exist, with two rows more on each side: 18 at most. A pad that scrolls away becomes the next to come, as in
[RecyclerView](https://developer.android.com/develop/ui/views/layout/recyclerview). So more pads take no more memory than their sounds and pictures. From a touch
until the list rests, `on_frame` puts the next row in place, about 1 ms a pad. The rest of the time it doesn't run. A touch that the charm takes
away has no release, so it also stops after 10 seconds without movement.

Sounds are `.opus` files, 16 kHz mono, the speaker's usual rate, so the codec needn't restart. They have no sound below 250 Hz, which the
speaker can't play, and all are about as loud. The repository takes a recording only if it is CC0, with its source noted in the script.

| Format | Trade-off |
|---|---|
| **Opus, its CELT layer (chosen)** | The better sound at 20 to 24 kbps, for 55 KB of firmware. Refuses files in Opus's speech mode |
| MP3 | No new code, as Music has the decoder, but audible artifacts at these rates |
| ADPCM | A decoder of a few lines, but 64 kbps: 33 sounds wouldn't fit |

## Limits

| | Limit |
|---|---|
| App | 160 KB, or 384 KB with the owner's recordings: the most an app can be, 256 KB before API 1.10 |
| RAM while open | 504 KB with the owner's 40 recordings (467 KB measured, 505 KB with every pad built at once). An app gets 512 KB at least, so every icon shows however little is free |
| Firmware flash | 64 KB, of which 55 KB is the decoder |
| RAM while unused | A few bytes |
| RAM while a sound plays | About 35 KB and the file, in PSRAM |
| Tap to sound | 150 ms, or 300 ms if the speaker was resting |

## Verification

- **Host tests:** `test_clip.py` for playing to the end, restarting, switching, stopping, a damaged or incomplete file, an alert and Muse
  interrupting. `test_music.py` and `test_app_api.py` cover the music's side and the calls.
- **Screens:** `sampler`, `sampler-playing`, `sampler-muted` and `sampler-end`. With 41 pads, `sampler_many_app` flicks to both ends and looks for a missing pad in each frame.
- **On the charm:** `hil sampler music sound buttons navigation`, a pad over music, memory before and after eight rounds of opening,
  playing and stopping, and the sounds by ear. The delay from tap to sound is judged by ear too: nothing measures it.
