# Recorder: design

An app that records speech to the microSD card, from a quick note to a long meeting, with the screen off.

## Goals

- Open, press, talk. It goes on with the screen off and after the app is left.
- A recording survives: it is saved as it goes, and at Power Off, a restart, an update, a low battery and a full card.
- As little battery and space as speech needs: hours of it on one charge.
- Files that any computer or phone opens.

**Left out:** transcripts, translation, copying over Wi-Fi, names for recordings (apps have no keyboard), a choice of quality, skipping silence (it breaks the
timing and clips words).

## What similar apps do

| | Taken from it |
|---|---|
| [Pixel Watch Recorder](https://www.androidcentral.com/wearables/how-use-pixel-watch-recorder-app) | One big record button, then the time with pause and stop |
| [Voice Memos on Apple Watch](https://support.apple.com/en-euro/guide/watch/apd441786282/watchos) | A list by date, each with play, skip 15 s and delete |
| [Privacy indicators on Android](https://source.android.com/docs/core/permissions/privacy-indicators) | A sign in the status bar for as long as the microphone is in use |

## Screens

| Screen | Shows | Right button |
|---|---|---|
| Record | A big red button, page dots | Record |
| Recording | "Recording" or "Paused", the time, Pause or Resume, Stop | Stop, which saves |
| Recordings (swipe left) | Each by date and time, its length under it, the newest first. The first 50 | None |
| A recording | Its date, a slider with the time and the length, 15 s back, Play or Pause, 15 s on, Delete | Play or Pause |

- Left or a swipe right goes back. From Recording it leaves the app, and the recording goes on.
- Delete asks first: a recording can't be made again.
- No card, or none that can be written: the text that screenshots use, "Insert a microSD card formatted as FAT32, with free space.", and Try Again.
- **A red microphone in the status bar** shows on every screen while it records or is paused, in the color of a low battery. No sound marks the start or the end.
- Home shows the time under Muse, as for a stopwatch, and a tap there opens the app.

## What else happens meanwhile

| | Then |
|---|---|
| Talk or a call, also from the phone | Refused with "Recording. Stop it first." |
| An alarm or a timer | It rings. The recording has a short gap instead of the sound |
| Music, or another app's sound | It pauses. Playing waits until the recording is over |
| Guest Mode, and the lock | The recording goes on. A guest gets "Not Available" for the Recorder's buttons, and the list is empty |
| Power Off, a restart, an update | It is saved first |
| 3 % battery, or a full card | It is saved, and an alert says why it stopped |
| The card is pulled out | An alert says so. What was written before stays playable |
| A crash | At most the last 16 s are lost |

## Sound and files

`Recordings/Recording_20261226-140503.opus`, beside `Screenshots`, named by the same function.

Opus, 16 kHz mono, 32 kbit/s at a constant rate: 80 bytes for 20 ms, 50 of them on a page of 4,077 bytes. A page is one second, so its place in the file is
its time: a seek and the length need no reading. About 14.7 MB an hour, 87 % less than raw sound.

## How it works

`muse_recorder.c` has the `recorder` device for apps and one task, which exists only while something is recorded, played or listed.

- **Recording:** the voice task is the only one that reads the microphones. It hands each 20 ms to the recorder, which never makes it wait: a ring in PSRAM of 2 s.
  The recorder's task encodes them into pages and writes 16 pages at a time, with a sync, so the card rests in between.
- **Playing:** its task decodes ahead into the same ring, and the voice task plays it through the source that native apps have (`muse_clip_set_source()`).
- **Home's time** is a stopwatch in `muse_keep.c`, which gets a fifth place.
- **Refusing** Talk and calls uses the alert that Guest Mode has.
- Memory: about 150 KB of PSRAM while it records, nothing otherwise.

## Battery

| What | Effect |
|---|---|
| The speaker's chip is off while it records and nothing sounds | 21 mA less, from an earlier measurement |
| Screen off: Wi-Fi and Bluetooth rest as in normal sleep | Most of 34 to 42 mA less |
| The processor sleeps between the 20 ms pieces, and slows down | It can't sleep deeply: the microphones' clock needs it |
| The card is written every 16 s | It rests otherwise |

Expected: 35 to 45 mA, so 8 to 11 hours of 400 mAh. **An estimate**, to be measured with the PPK2.

## Approaches

| Approach | Trade-off |
|---|---|
| **Firmware records, the app shows and controls (chosen)** | Goes on without the app. Costs flash on every charm, mostly the encoder |
| The app records through the microphone device | No firmware change, but it stops when the app closes and keeps the whole charm awake |
| WAV files | No encoder, but 115 MB an hour, and eight times the card's work |
| 16 kbit/s, as Muse's own voice | Half the size, but it is made for a voice near the microphone. The trial compares both |

## Limits

80 KB of flash, 256 bytes of internal RAM, 20 KB for the app.

## Trial, before the app

On the charm: how long 20 ms take to encode, that nothing is lost while the card is slow, and recordings at 0.3, 1 and 3 m. If a meeting isn't clear, or it lasts under
5 hours, stop and ask.

## Tests

- **Host:** files written, cut short and read by our reader and by ffmpeg; the ring when the card is slow; pause; a full and a pulled card; seeking.
- **Screens:** every state, and the red microphone on Home, in Settings and in an app.
- **On the charm:** record, pause, leave, sleep, stop, play, delete; Talk refused; saved by a restart.
