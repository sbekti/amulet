# Spectrum: design

An installable app for the Waveshare ESP32-S3-Touch-AMOLED-2.16 charm: a live spectrum and waterfall of the 2.4 GHz band.

## Goals

- A live picture of the band that looks and reads like a proper analyzer.
- Answer three questions: what is on the air, how busy the band is over time, and which Wi-Fi or Zigbee channel is clearest.
- No cost while closed: no static internal RAM, and at most 32 KB of firmware.

Not goals: transmitting, decoding packets, listing devices, other bands, settings, recordings.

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
- `start` makes a planned restart with a reason of its own (`muse_restart.c`), whose marker is checked and used up as it is read. So a crash, a hang
  or a power loss always ends in a normal start. One reset still opens the mode: `esp_restart()`'s own watchdog, when its last step stalls.
- Radio mode keeps the board, charger, low-battery shutdown, passcode, buttons, screens and app runtime. It leaves out Wi-Fi, Bluetooth, Muse, voice and
  Tailscale. SAFE mode and charging while off come first. An unlocked charm
  stays unlocked through the restarts into the mode and out of it. It locks if it locked or its screen went off before, in Guest Mode, or when the
  app closed itself. A locked one says "Tap to Unlock".
- It never starts during an update or an update's trial, and naps wait while it runs.
- Closing the app, for any reason, restarts normally. The charm refuses to start the mode in a call, while a song plays, while a timer runs, or with a voice
  note waiting.
- The app closes itself after 5 minutes without a touch or a button.

## Link to the app

The existing device interface, as for Music.

- A `spectrum` device with one reading, `state` (off, running, failed, or what keeps it from starting: a call, a timer, music, a voice note or an update), and one action, `start`.
- `file_read("/spectrum/sweep")` returns 509 bytes. First come 240 levels from 2404.5 MHz in steps of 312.5 kHz, each the strongest since the last read in
  dB above noise. Then come the 240 average levels, and how busy each of the 13 Wi-Fi and 16 Zigbee channels was, in percent.
- `/spectrum/density` returns 60 rows of 240 bytes: how often each level occurred at each frequency.
- `/spectrum/ssids` returns up to 24 networks, the strongest first: signal strength, channel and name, 35 bytes each.
- **Signal maths** (pure C, tested on the host): a Hann window and 256-point FFTs over the snapshot. The noise floor is a low percentile of the bins. A channel is
  busy in a slice when the power in its middle 16 MHz is 12 dB or more over the noise.
  At 6 dB, a strong router's spill made the channels past it look busy.
- **How much it hears:** one snapshot per frame is 0.4 % of the time, so the device takes as many as fit between frames. Short bursts are still missed. How busy a channel is
  comes from a sample: 400 snapshots in 10 seconds put it within about 5 points, so channels closer than that count as equal.

## Screens

Every page is fed by the same sweeps, which go on in the background, so neither the waterfall nor the density has a gap after a look at another page. The plots are
the only colorful thing. The rest uses the charm's colors.

- **Live:** the marker's frequency and level with what is usually there (Bluetooth's advertising channels, else the Wi-Fi channel), the average level over the peaks
  with lines at 20 and 40 dB, the channel axis, and the last 10 seconds as a waterfall, newest first, marked "10 s ago" at its end.
  The marker follows the middle of the strongest signal until a tap places it. Drag it to fine-tune. A tap on the frequency lets it follow again.
- **Density:** how often each level occurs at each frequency, with a key from Rare to Often. Old sweeps fade, so it shows the last half a minute or so.
- **Channels:** a sentence that says which channel to use and how busy it is, over its picture. Two buttons at the bottom choose Wi-Fi or Zigbee. On Wi-Fi a switch
  at the top right flips between two pictures, so each control answers one question:
  - **SSIDs:** each network over the channels it covers, as high as it is strong. The selected channel's are lit, those that overlap it in part are red, the rest
    are gray, so many stay readable. The list is from just before the charm goes offline.
  - **Usage:** a bar for each channel: the share of time it is in use.
  - Zigbee has one picture: how busy its channels 11 to 26 are, over the Wi-Fi networks in gray.
  - A tap on a channel selects it. It listens for 10 seconds before it recommends one.
- Peaks hold for 1 s, then fall, by time and not by frame.
- **Scale:** 0 dB to the loudest of late, at least 50 dB, for the trace and the waterfall.
- **Colors:** black, blue, light blue, yellow, red, white, as SDR programs commonly use. Yellow looks brighter than the stronger red, so the marker always
  gives the number.
- **Buttons:** left is Back, middle Home, right pauses.
- Swipe left for the next page and right for the one before. From Live, right closes the app.

Similar tools: [Gqrx](https://github.com/gqrx-sdr/gqrx) draws average, peak hold and a waterfall whose lines keep the strongest of what they cover.
[WiFiAnalyzer](https://github.com/VREMSoftwareDevelopment/WiFiAnalyzer) draws a network as a flat-topped shape over the frequencies it fills.
[inSSIDer](https://support.oscium.com/hc/en-us/articles/200703925-inSSIDer-4-User-Guide) colors networks by how they relate to the selected one.

| Situation | Text | Button |
|---|---|---|
| The first time | **Go offline to listen?** Muse, Wi-Fi and Bluetooth pause until you close Spectrum. | Start |
| Starting | Opening Spectrum... | none |
| In a call | End your call first | Try Again |
| Home shows a timer or an alarm | Stop the timer or alarm on Home first | Try Again |
| A song plays | Stop the music first | Try Again |
| A voice note waits | Connect your phone to send your voice note first | Try Again |
| The radio fails | The radio isn't responding | Try Again |
| Locked | Tap to Unlock | none: a tap opens the keypad |
| Closing | Exiting... | none |

## Speed

- The signal maths runs on the chip's vector unit, on the core that LVGL doesn't use, and holds no lock the app waits for.
- The average, the peaks, the waterfall and the density are plots, a widget of the apps API. It keeps the app's numbers and works out its pixels as LVGL draws,
  in the panel's byte order. A canvas takes each pixel through PSRAM twice, which was most of a frame's time. Channels changes slowly and stays a canvas.
- In the mode the app runs beside LVGL, which leaves the other core to the radio, and LVGL draws into internal RAM.

## Limits

At least 30 fps. In normal mode at least 40 KB of internal RAM free at the lowest and a 24 KB DMA block, as before.
