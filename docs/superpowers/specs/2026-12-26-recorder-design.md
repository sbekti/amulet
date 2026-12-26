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

After Voice Memos on Apple Watch ([its guide](https://support.apple.com/guide/watch/voice-memos-apd441786282/watchos) has pictures):

| Screen | Shows | Right button |
|---|---|---|
| Recorder | A red disc in a ring to record. Under it the newest 50 recordings, each with its date, time and length | Record |
| Recording | "Recording" in red or "Paused", the sound of the last 4 seconds as a waveform, a red square in the ring to stop, the time, and Pause | Stop, which saves |
| A recording | Its date and time, a slider, 10 s back, Play or Pause, 10 s on, Delete | Play or Pause |

- Left or a swipe right goes back. From Recording it leaves the app, and the recording goes on.
- The list shows a new recording first as soon as it is saved. Delete asks: a recording can't be made again.
- No card: the app says which one to insert, with Try Again.
- Material's numbered arrows exist for 5, 10 and 30 seconds. Wear OS' media controls use them ([Horologist](https://github.com/google/horologist/blob/main/media/ui-material3/src/main/java/com/google/android/horologist/media/ui/material3/components/controls/MediaButton.kt)).
- The waveform moves by a column 30 times a second and only while the screen is on. The device reports the loudest sound since the last reading.
- **A red microphone in the status bar** shows while it records or is paused, over apps too, which have no such bar, and on the Standby Clock. No sound marks the
  start or the end.
- Home shows the time under Muse, as for a stopwatch, and a tap there opens the app. Not for a guest or on a locked charm.

## What else happens meanwhile

| | Then |
|---|---|
| Talk or a call, also from the phone | Refused with "Recording. Stop it before you talk or call." |
| An alarm or a timer | It rings. The recording has a short gap instead of the sound |
| Music, clips and apps' notes | Music pauses, and none of them plays until the recording is over. Doom and Spectrum say "Stop the recording first." |
| Guest Mode, and the lock | The recording goes on. A guest gets "Not Available" for the Recorder's buttons, and an empty list |
| Recorder is removed | The recording is saved and ends |
| Power Off, a restart, an update | It is saved first |
| The battery runs out | It is saved as the charm turns itself off |
| The card is full | An alert says so. What was written before stays |
| The card is pulled out | An alert says so. What was written before stays playable |
| A crash | At most the last 8 s are lost |

## Sound and files

`Recordings/Recording_20261226-140503.opus`, beside `Screenshots`, named by the same function.

Opus, 16 kHz mono, 64 kbit/s at a constant rate: 160 bytes for 20 ms, 50 of them on a page of 8,077 bytes. A page is one second, so its place in the file is
its time: a seek and the length need no reading. About 29 MB an hour, 75 % less than raw sound.
Measured with a voice at 30 cm: at 32 kbit/s this encoder's noise is only 6 dB under the voice from 4 to 8 kHz, which sounds watery. At 64 it is 15 dB.

The microphones hear that voice at -48 dBFS, 25 to 30 dB above their noise. The recorder makes it -18 with the firmware's compressor and limiter
(`muse_spk_dsp.c`), so that a file is as loud as others on any player. It lifts a room's noise as much: an air conditioner stays audible.

## How it works

`muse_recorder.c` has the `recorder` device for apps and one task, which exists only while something is recorded, played or listed.

- **Recording:** the voice task is the only one that reads the microphones. It hands each 20 ms to the recorder, which never makes it wait: a ring in PSRAM of 4 s.
  The recorder's task encodes them into pages and writes 8 pages at a time, with a sync, so the card rests in between.
- **Playing:** its task decodes ahead into the same ring, and the voice task plays it through the source that native apps have (`muse_clip_set_source()`).
- **Home** asks the recorder for its time before it asks for an app's.
- **Refusing** Talk and calls: one check beside Guest Mode's, and an alert.
- Memory: about 230 KB of PSRAM while its app is open or it records, nothing otherwise.

## Battery

| What | Effect |
|---|---|
| The speaker's chip is off while it records and nothing sounds | 21 mA less, from an earlier measurement |
| Screen off: Wi-Fi and Bluetooth rest as in normal sleep | Most of 34 to 42 mA less |
| The processor sleeps between the 20 ms pieces, and slows down | It can't sleep deeply: the microphones' clock needs it |
| The card is written every 8 s | It rests otherwise |

Expected: 35 to 45 mA, so 8 to 11 hours of 400 mAh. **An estimate**, to be measured with the PPK2.

## Approaches

| Approach | Trade-off |
|---|---|
| **Firmware records, the app shows and controls (chosen)** | Goes on without the app. Costs flash on every charm, mostly the encoder |
| The app records through the microphone device | No firmware change, but it stops when the app closes and keeps the whole charm awake |
| WAV files | No encoder, but 115 MB an hour, and four times the card's work |
| 16 kbit/s, as Muse's own voice | Half the size, but it is made for a voice near the microphone. The trial compares both |

## Limits

80 KB of flash, 256 bytes of internal RAM, 20 KB for the app.

## Trial

Measured on the charm: 530 s recorded in deep sleep with nothing lost, Wi-Fi off meanwhile, an alarm that rang through it, 3 KB of stack left. The battery's current and the
sound at 1 and 3 m are still to be measured.

## Tests

- **Host:** files written, cut short and read by our reader and by ffmpeg; the ring when the card is slow; pause; a full and a pulled card; seeking.
- **Screens:** every state, and the red microphone on Home, in Settings and in an app.
- **On the charm:** record, pause, leave, sleep, stop, play, delete; Talk refused; saved by a restart.
