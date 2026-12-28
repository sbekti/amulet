<!--
Copyright (c) Meta Platforms, Inc. and affiliates.

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

    http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.
-->

# Waveshare ESP32-S3-Touch-AMOLED-2.16

This profile runs Muse's avatar, touch settings, push-to-talk, images, BLE
setup, Wi-Fi and home-network tunnel on the **Waveshare ESP32-S3-Touch-AMOLED-2.16**.
It is not a profile for the 1.75 or 1.75C (`s3n`, `s3`), which are round and
use different pins.

Sources: [Waveshare wiki](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-2.16),
[vendor repo](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.16)
(clone it, don't read it on the web) and
[schematic](https://files.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-2.16/ESP32-S3-Touch-AMOLED-2.16-Schematic.pdf).
Display, touch and codec come from Waveshare's BSP,
`waveshare/esp32_s3_touch_amoled_2_16` 2.0.1 from the ESP Component Registry,
which pulls in `waveshare/esp_lcd_touch_cst9217`.

## Hardware

| | |
|---|---|
| Chip | ESP32-S3 (QFN56, rev v0.2), 240 MHz, native USB Serial/JTAG |
| Memory | 16 MB quad flash, 8 MB octal PSRAM |
| Display | 2.16" 480×480 CO5300 AMOLED over QSPI: CS 12, SCLK 38, D0–D3 on 4–7, RST 39 |
| Touch | CST9220 (it answers the CST9217 driver and reports chip type 0x9220): INT 11, RST 40 |
| I2C bus (shared) | SCL 14, SDA 15: touch, codecs, AXP2101, PCF85063, QMI8658 |
| Audio | ES8311 speaker codec and ES7210 dual mic ADC. I2S MCLK 42, BCLK 9, LRCK 45, speaker data 8, mic data 10, amp enable 46 |
| Power | AXP2101. DCDC1 is VCC3V3 and ALDO1 is the codecs' A3V3; the schematic leaves the other rails unconnected. Its IRQ line is not wired to the ESP32 |
| IMU | QMI8658 at 0x6b (INT1 17, INT2 21, not used: it is polled), read only with `CONFIG_MUSE_MOTION_GESTURES` |
| Clock chip | PCF85063A at 0x51, kept in UTC. It runs from the AXP2101's RTCLDO, so it goes on while the board is off as long as a battery, or a cell on the backup pads (VBAT2), has charge. INT 13 is not used |
| TF slot | SPI: CMD 1, CLK 2, D0 3, CS 41, on SPI3; no card-detect pin. Used only with `CONFIG_MUSE_MUSIC` |

## Build and flash

This is the SDK's own build for the board. Amulet's is `tools/amulet/amulet build` and `flash` (`AGENTS.md`): never put this one on an Amulet charm.

```sh
tools/muse/board.sh build s3-216        # -> build-muse-waveshare-s3-216/muse-gadget.bin
tools/muse/board.sh flash s3-216        # finds the port by its USB serial number (the chip's MAC)
```

Put your SDK token in its own file before building (see `../AGENTS.md`,
Build). The build uses `devices/sdkconfig.muse` and
`devices/sdkconfig.muse-waveshare-s3-216` with the 16 MB `partitions_muse.csv`;
the app takes about 2.1 MB of its 4 MB slot. The console and flashing both go
through the chip's own USB port (`/dev/cu.usbmodem*`). Reflashing keeps
pairing and Wi-Fi settings.

The board ships with Waveshare's factory demo. Back up the flash before the
first Muse flash; the whole 16 MB takes about two minutes:

```sh
tools/flash_backup.py waveshare-s3-216 --chip esp32s3 -p PORT -b 921600 0 0x1000000
```

To go back, `python -m esptool --chip esp32s3 -p PORT write-flash 0 ~/.local/share/muse-gadgets/backups/waveshare-s3-216-MAC.bin`.
The factory partition table is a different layout (factory app at `0x20000`,
`ota_0` at `0x620000`, two 3 MB data partitions after it), so restore the
whole image, not just the app.

## Controls and limits

The three buttons are on the top edge. Seen from the front they are BOOT, PWR
and KEY3 from left to right; the label on the back lists them the other way
round (`+/KEY`, `PWR`, `BOOT/-`). The mic icon sits under KEY3 and the power
icon under BOOT.

With the charm UI (`CONFIG_MUSE_CHARM_UI`; `components/muse/muse_charm_buttons.c`), on every screen but recovery:

- **BOOT (GPIO0) is Back.** On Home it does nothing. In an app or the apps list, held 2 s it goes home.
- **PWR is Home.** On Home it turns the screen off. Held 2 s, it opens the power menu. Held 6 s, the power chip cuts the
  power. It is wired only to the AXP2101, whose key edges the port polls over I2C. Its IRQ isn't wired to the ESP32, so
  PWR can't wake the chip from light sleep, and a quick press then may be missed.
- **KEY3 (GPIO18, active low) is the screen's main action.** Held, it talks to Muse: at once on Home, after 0.5 s elsewhere,
  with Muse's face over an app for that turn.
- **PWR held, then BOOT pressed** saves a screenshot in `Screenshots` on the microSD card.
- On a pairing or update prompt, BOOT cancels and KEY3 confirms. On an alert, any button dismisses it and does only that.
- On a dark or dim screen, any of them wakes it. So does a tap: always on USB, and on battery with Settings > Display >
  Gestures > Tap to Wake on Battery.

Without it:

- **KEY3** is push-to-talk, pairing confirmation and wake.
- **PWR** talks too. While the firmware runs, holding PWR never powers the board off: the port turns off the PMU's
  power-off hold while PWR is down, so a talk can run its full length. If the firmware has stopped, a 10 s hold still
  cuts the power, unless it stopped during a PWR talk: then only removing power turns it off. Holding KEY3 and PWR
  together keeps one turn going until both are released.
- **BOOT** is the aux button: a press turns the screen off, two toggle phone setup, and a hold powers off.

- **Apps** (`CONFIG_MUSE_APPS_NAV`; amulet builds with `devices/sdkconfig.muse-apps`): swipe up
  on Home for Apps, or left or right for what the owner chose: hold an app, Activity, App Store or Settings in Apps and
  turn on Home Swipe Left or Right. On every screen, swipe down from the top 40 px for Quick Settings, which opens over an app and
  leaves it running, and up from the bottom 40 px for Home. Swipe right to go back to the screen it was opened from.
  An upward swipe also closes Quick Settings. In an app, holding BOOT for 2 s goes Home too.
  Closing an app stops it. The list closes itself after 30 s. `amulet app SRC.c` builds an
  app (the SDK's `build.py` and its pinned Zig) for the device tests.
- **Charm UI** (`CONFIG_MUSE_CHARM_UI`): Wear OS's layout and elements. Settings is last in Apps
  and opens at the top. Swipe right to return one level, keeping your place in the
  parent list. At the top level this returns to Apps, an app or Home, whichever Settings opened over. Settings includes Bluetooth, Battery, Sound and About.
- **Always-on dim look** (`CONFIG_MUSE_AMBIENT`): at the screen's timeout (a minute when
  it's "Never"), an app that called `sys_ambient(1)` stays visible in its own dim look at
  the lowest brightness instead of going dark. The standby clock shows over an app that only keeps
  the screen awake, and wherever the screen stays on: while Settings > Display > Standby Clock applies
  (While Charging unless changed), or with the timeout at "Never". Against burn-in it moves through all the free
  room, a pixel or so a minute; an app's look moves up to 12 px each way. The first touch or key only
  wakes it; dim counts as off for the passcode lock.
- After a crash or a freeze the charm restarts and says so: the task and address involved, how long it had been up and the
  version. A photo of it is enough to start debugging. `>guard?` has the full record until the power goes.
- **Speaker for apps** (`CONFIG_MUSE_APP_SPEAKER`): the apps API's `speaker` device; a tone plays
  as a soft mallet note when Muse is idle (`ERR_BUSY` otherwise), at the speaker's volume.
- **Pomodoro**, **Timer** and **Stopwatch** (`apps/`), installed from the App Store or with
  `tools/amulet/amulet app apps/timer/timer.c --install`. They need firmware with apps API 1.8.
  Their time goes on after they close (`sys_keep`, `muse_keep.c`): Home shows it, a tap there opens the app, and the
  charm wakes and rings when a countdown is over. Tap the main button or press and release KEY3 to start, pause or
  resume. Swipe right or press BOOT to go back.
  In Pomodoro only completed focus periods count toward the long break, and each phase waits to be started.
- **Sampler** (`CONFIG_MUSE_CLIP`, `apps/sampler/sampler.c`): pads that play short .opus files from the app itself, through the apps
  API's `sound_play` (1.10). The firmware's player (`muse_clip.c`) takes about 35 KB of PSRAM while a sound plays. Music waits
  meanwhile.
- **Music** (`CONFIG_MUSE_MUSIC`, `apps/music/music.c`): plays the MP3s of a FAT32 card, one folder at a time, in mono, on
  other screens and with the screen off too, whenever Muse is idle. The firmware's player (`muse_music.c`) is the apps
  API's `music` device, and the app is its screens. Home shows the playing song, and a tap there
  opens Music. The card is only read. The player takes about 53 KB of PSRAM, and
  only while the app is open or a song plays.
- **Alarm** (`apps/alarm/alarm.c`): the app edits the alarms and the firmware rings them (`sys_alarms`, `muse_keep.c`), so they need no open app.
  They ring from deep sleep and after a restart, not while the charm is off.
- **Recorder** (`CONFIG_MUSE_RECORDER`, `apps/recorder/recorder.c`): speech as Opus, 64 kbit/s, 16 kHz, mono, in `Recordings` on a FAT32 card. The
  firmware records (`muse_recorder.c`, the apps API's `recorder` device), so it goes on without the app. With the screen off, Wi-Fi rests as in
  normal sleep and the speaker's chip is off. A crash costs 8 s at most. It takes about 230 KB of PSRAM while its app is open or it records.
- **Spectrum** (`CONFIG_MUSE_SPECTRUM`, `apps/spectrum/spectrum.c`): the 2.4 GHz band, live. Opening it restarts the charm into a mode without
  Wi-Fi, Bluetooth and Muse, and closing it restarts the charm normally (`muse_spectrum.h`), so only the USB console works meanwhile. The
  radio's samples land in the bank of internal RAM that is the DMA reserve otherwise. The log says every 1,000 snapshots how many were missed
  and how long each took. Receive only.
- **Radio** (`CONFIG_MUSE_RADIO`): the apps API's `radio` device, for any app: the Wi-Fi networks nearby and the frames on each channel, in the
  same kind of start as Spectrum's (`muse_radio_mode.h`). Receive only: its scans are passive.
- Replies from Muse are text and show as captions; there is no spoken output
  yet (see `../README.md`, "Replies from Muse are text").
- Settings > Date & Time: Automatic keeps the clock right from NTP, the phone or both (Sync From); off, the date and
  time are set by hand. The clock chip gives the time at a power-on, before Wi-Fi or a phone. A time zone chosen there
  follows daylight saving; the phone's, if Automatic, is only known while the Muse app has connected since the start.
- Settings > Wi-Fi lists the network in use, the known ones nearby and the others. A tap on a known one switches to it with
  its stored password; holding it shows its details. If the new one can't be joined, the charm goes back to the one before and
  the row says why. Advanced has every known network.
- Enterprise Wi-Fi (`CONFIG_MUSE_ENTERPRISE_WIFI`): WPA2 or WPA3 with PEAP-MSCHAPv2, one network at a time. Pick it in
  Settings > Wi-Fi and enter the username and password. Then compare the fingerprint under Trust Network?
  with your CA's: `openssl x509 -in ca.pem -noout -fingerprint -sha256`. The password is sent only after you choose
  Trust. Have the RADIUS server send its CA with its certificate; if it doesn't, the charm asks again at each renewal.
  The server needs TLS 1.2.
- Settings > Battery > Charging sets the most the battery charges at. The charger starts at 200 mA, and goes back to it
  after losing both USB and battery, or when a battery is fitted or removed on USB. Choose no more than the battery's
  capacity (1C). Use a 3.7 V cell that charges to 4.2 V and has a protection circuit. Check the plug's polarity with a
  meter first: the schematic shows no reverse protection, and pin 1 of J1 is positive.
- Battery Protection charges to 4.1 V, about 90 %. Battery Saver halves the brightness, turns the screen off within 10 s
  and stops the always-on look. It turns on at 15 %, or from Settings or Quick Settings, and off with USB.
- The IMU serves Lift to Wake and Flip to Mute (Face-Down Quiet on other boards)
  (`CONFIG_MUSE_MOTION_GESTURES`) and Settings > Display > Rotation > Auto (`CONFIG_MUSE_AUTO_ROTATE`).
- Touch is single-point only (LVGL gesture recognition is off).

## Notes for maintainers

- The vendor's `bsp/display.h` uses `esp_err_t` without including `esp_err.h`;
  `board_waveshare_s3_216.c` includes it first.
- The BSP's own `bsp_display_start()` draws from PSRAM, which needs a fresh
  46 KB internal DMA buffer per flush and fails once Wi-Fi and BLE are up. The
  board file starts the display itself and draws in bands through two fixed
  internal buffers (`muse_lcd_bands.c`), as the 1.75C does.
- Touch is mapped as the BSP's own `bsp_display_start()` maps it at rotation 0
  (`swap_xy` and `mirror_y`).
- Settings > Display > Rotation turns the picture with the CO5300's own
  addressing (MADCTL, as on the StopWatch), so video follows; touch turns with
  the touch driver's flags, and the key icons move to the edge the keys are on.
  With `CONFIG_MUSE_AUTO_ROTATE` a turn applies at once, without the restart.
- The QMI8658's axes match the motion frame as mounted (+x right, +y up, +z out
  of the face, with rotation 0 upright), so the board passes its readings
  through unchanged. One board read 0.895 g face up and 1.111 g face down: a
  -108 mg z offset, within the part's ±100 mg and ±6 % tolerance. Lift to Wake
  compares only directions, so such offsets do not stop it (`../README.md`,
  "motion controls").
- The CO5300 needs even-aligned update windows. Brightness is the panel's
  command `0x51`; sleep is plain `SLPIN`/`SLPOUT` (`0x10`/`0x11`), because the
  driver's own sleep enters deep standby and its wake pulses the reset line,
  and panel (GPIO39) and touch (GPIO40) resets are separate lines here.
- **Moving pictures tear a little.** The CO5300's tearing effect line (LCD_TE) ends at a test point, so `muse_lcd_bands_set_te()` has no GPIO to
  watch, and the panel scans across the bands that LVGL draws: its picture is turned (36h, `0xA0`).
- The AXP2101's charge current (REG 62) is set only through `muse_pmu.c` and kept only in the charger. Its stop current
  (REG 63) at 25 mA marks a charger already set up. The TS thermistor (RP4) is on the board, so the charger doesn't
  sense the battery's own temperature.
- Internal RAM is the tightest resource: free internal memory dipped to about
  6 KB while Wi-Fi joined after boot and settles at 14–35 KB with the tunnel
  up. Measure before adding anything that allocates internally (a second TLS
  session, big buffers).

## Hardware verification

Checked on a real board, USB powered, with no battery attached:

- Boots as `Waveshare ESP32-S3-Touch-AMOLED-2.16` with 8 MB PSRAM, no panics or
  reset loops over 10-minute runs.
- The panel draws the 480×480 UI and avatar; the touch controller is detected.
- ES8311 and ES7210 come up and pass the audio self-test; the speaker plays the
  built-in test sound.
- BLE pairing, Wi-Fi, the control session and the home-network tunnel work.
- KEY3 push-to-talk sends a voice note and Muse's text reply shows as captions.
- Muse sends a picture to the screen.
