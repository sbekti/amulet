# Spectrum: design

An installable app for the Waveshare ESP32-S3-Touch-AMOLED-2.16 charm: a live spectrum and waterfall of the 2.4 GHz band.

## Goals

- A live picture of the band that looks and reads like a proper analyzer.
- Answer three questions: what is on the air, which Wi-Fi channel is clearest, and where a signal comes from.
- No cost while closed: no static internal RAM, and at most 32 KB of firmware.

Not goals: transmitting, decoding packets, listing devices, naming a source, other bands, settings, recordings.

## The radio

The ESP32-S3 has an undocumented debug path that copies the Wi-Fi receiver's raw I/Q samples to RAM. Several projects use it:

| Project | Licence | Use here |
|---|---|---|
| [ESP-SDR](https://github.com/ESPARGOS/esp-sdr) | GPL-3.0 | Shows that it works on the S3. No code from it |
| [ESP32 SDR Handheld Scanner](https://github.com/doctormord/ESP32-SDR-Handheld-scanner-with-LCD) | GPL-3.0 | Whole band on an S3 with a 480 x 320 screen, about 24 fps. No code from it |
| [esp32-sdr-trx](https://github.com/jochenhammes/esp32-sdr-trx), from [eSpDR](https://github.com/h0m3us3r/eSpDR) | 0BSD | The source for the capture and tuning |

- One snapshot is 16,380 samples at 80 MS/s: 0.2 ms, tuned to 2442 MHz. It always lands at 0x3FCD0000 to 0x3FCE0000, 64 KB of internal RAM.
- Frequencies come out mirrored: the tuner's less the signal's.
- Levels are dB above the noise floor. The receiver isn't calibrated in dBm.
- The transmitter stays off throughout.

## Approaches

| Approach | Trade-off |
|---|---|
| **Restart into a radio mode (chosen)** | Costs no memory: the 64 KB becomes the DMA pool that `main.c` sets aside today. Leaving restores Wi-Fi from a clean start. A restart each way, and Muse is offline meanwhile |
| Take the RAM while running | The region is part of the heap and holds other allocations. It can't be emptied reliably |
| Reserve the RAM for good | Internal RAM would fall below the agreed 40 KB floor |
| A second firmware | Another image to build, sign and update |

## Radio mode

- **Memory:** `main.c` already keeps 64 KB of internal RAM as a heap for DMA (`CONFIG_HOMEHUB_DMA_RESERVE_KB`), carved from wherever there is room. It gets
  the capture region instead, held back with `SOC_RESERVE_MEMORY_REGION`. In radio mode the region stays out of the heap, and only the capture uses it. A linker
  assertion keeps static data out of it.
- `start` makes a planned restart with a reason of its own (`muse_restart.c`), whose marker is checked and used up as it is read. So a crash, a watchdog
  or a power loss always ends in a normal start.
- Radio mode keeps the board, charger, low-battery shutdown, passcode, buttons, screens and app runtime. It leaves out Wi-Fi, Bluetooth, Muse, voice and
  Tailscale. SAFE mode and charging while off come first. With a passcode the charm starts locked, as after any restart.
- It never starts during an update or an update's trial, and naps wait while it runs.
- Closing the app, for any reason, restarts normally. The charm refuses to start the mode in a call, while a song plays, while a timer runs, or with a voice
  note waiting.
- The app closes itself after 5 minutes without a touch or a button.

## Link to the app

The existing device interface, as for Music.

- A `spectrum` device with one reading, `state` (off, running, failed, or what keeps it from starting: a call, a timer, music, a voice note or an update), and one action, `start`.
- `file_read("/spectrum/sweep")` returns 253 bytes: 240 levels from 2404.5 MHz in steps of 312.5 kHz, each the strongest since the last read in
  dB above noise, then how busy each of the 13 Wi-Fi channels was, in percent.
- **Signal maths** (pure C, tested on the host): a Hann window and 256-point FFTs over the snapshot. The noise floor is a low percentile of the bins. A channel is
  busy in a slice when the power in its middle 16 MHz is 12 dB or more over the noise.
  At 6 dB, a strong router's spill made the channels past it look busy.
- **How much it hears:** one snapshot per frame is 0.4 % of the time, so the device takes as many as fit between frames. Short bursts are still missed. How busy a channel is
  comes from a sample: 400 snapshots in 10 seconds put it within about 5 points, so channels closer than that count as equal.

## Screens

Every page is fed by the same sweep, and goes on in the background, so the waterfall has no gap after a look at another page. The waterfall is the only
colourful thing. The rest uses the charm's colours. The charm counts as 240 dp wide, so one level is one dp.

- **Live:** the marker's frequency and level, the trace over its falling peaks, the channel axis, and the last 10 seconds as a waterfall, newest first.
  The marker follows the middle of the strongest signal until a tap places it. Drag it to fine-tune. A tap on the frequency lets it follow again.
- **Channels:** the clearest of 1, 6 and 11 as a sentence, then a bar for each channel: the share of time it is in use, averaged over about 10 seconds.
  It listens for 10 seconds first.
- **Find:** the marker's level as a large number in a gauge, with the strongest so far.
- Peaks hold for 1 s, then fall. The marker and Find show that held level, so numbers can be read and short bursts count.
- **Scale:** 0 dB to the loudest of late, at least 30 dB, for the trace and the waterfall.
- **Colours:** black, blue, light blue, yellow, red, white, as SDR programs commonly use. Yellow looks brighter than the stronger red, so the marker always
  gives the number.
- **Buttons:** left is Back, middle Home. Right pauses Live and Channels, and resets Find's strongest.
- Swipe left for the next page and right for the one before. From Live, right closes the app.

| Situation | Text | Button |
|---|---|---|
| The first time | Spectrum takes your charm offline. Muse, Bluetooth and Wi-Fi come back when you close it. | Open |
| Starting | Opening Spectrum... | none |
| In a call | End your call first | Try Again |
| A timer runs | Stop the timer first | Try Again |
| A song plays | Stop the music first | Try Again |
| A voice note waits | Connect your phone to send your voice note first | Try Again |
| The radio fails | The radio isn't responding | Try Again |
| Closing | Going back online... | none |

**Waterfall:** two canvases take turns. Each new sweep is one row written to the upper one, and both move down a pixel. No pixels are copied.

## Limits

At least 20 fps. In normal mode at least 40 KB of internal RAM free at the lowest and a 24 KB DMA block, as before.
