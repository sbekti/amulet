# AGENTS.md

This guide covers building and testing Amulet on the Waveshare ESP32-S3-Touch-AMOLED-2.16 charm.
Read it before using the board. **Before you plan, change or review the firmware, an app or a screen, load the `amulet-dev` skill**, or read
`.claude/skills/amulet-dev/SKILL.md` if your tool has no skills. For an app, read `apps.md` beside it too.
See `esp32/AGENTS.md` for the Muse Gadget SDK and other boards.

## Machines

- This machine builds everything in Docker (`.devcontainer/Dockerfile`: ESP-IDF v6.0.3, and pytest for the device tests).
  Outside it, the tools need only Bash, SSH, systemd and Python 3.13 or later: never add a Python package there.
- The charm needs only power and Wi-Fi: `amulet --wifi COMMAND` (`tools/amulet/WIRELESS.md`). USB is for `flash`,
  `backup`, rescue and the device tests marked `usb`.
- The bench host owns the board's USB when it is plugged in there: `AMULET_BENCH`, default `sbekti@10.20.100.148`, over
  SSH with keys. The board's only port is the ESP32-S3's USB-Serial-JTAG, which esptool can't use through a network, so
  flashing over USB has to run there. **Install and save nothing on that computer**: it needs only SSH, systemd and Python.
- `gh` lives in Linuxbrew: `export PATH="$PATH:/home/linuxbrew/.linuxbrew/bin"`.
- `amulet doctor` checks all of it.

## The bench link

`tools/amulet/bench/bridge.py` runs here and shares the charm's console on a Unix socket, `~/.cache/amulet/usb/console` or
`~/.cache/amulet/wireless/console`. Every program gets every byte the charm sends, so the console, a log, screenshots and a test
run can all be open at once. Over Wi-Fi it reaches the charm itself. Over USB it sends `pipe.py` through SSH, and the bench host's
Python runs it without saving it. Nothing toggles DTR or RTS, so connecting never resets the board.

`amulet` starts the USB link when a command needs it, as the systemd user service `amulet-usb`. It ends when SSH does, or when
`amulet flash` takes the port. Its log is `journalctl --user -u amulet-usb`. After changing `bridge.py` or `pipe.py`, stop it with
`amulet disconnect`: the next command starts the new one.

## Commands

Run from the repository root as `tools/amulet/amulet COMMAND`. **`amulet help` lists every command**, and which work over
Wi-Fi with `amulet --wifi COMMAND`. When you add or change one, change it there: nothing else lists them.

One command at a time drives the charm. `flash`, `ota`, `backup`, `e2e`, `fps`, `--install`, `power start`
and `power run` refuse while another runs, and name it.

- `e2e NAME...`: only the tests of what changed, by any part of their name. Reserve `e2e --release` for a release candidate.
- `test-ui --update-goldens`: only for screens you have looked at.
- `test-tools`: before committing a change in `tools/amulet`.
- `clawd`, `sampler`, `bounce` and `avatar` build private art, recordings and a game: never commit or publish them.
  `~/.local/share/amulet` can be a private repository of its own. After changing a file there, commit and push it there.
- After changing `muse_pose_t`, `muse_mode_t` or `esp32/components/muse/muse_character.h`, raise `MUSE_CHARACTER_API` and run `avatar --install` again.

There is one build (`esp32/build-amulet`), with the debugging tools in it. The version is `x.y.z` on the commit tagged `vx.y.z` and
`x.y.z+gCOMMIT` anywhere else; nothing else differs. The charm takes commands only with **Developer** on (Settings) and its passcode
unlocked, over USB as over Wi-Fi. `>status` and `>version` always work over USB. It is signed with `~/.config/amulet/signing.pem`.
Install only the signed `amulet-s3-216.bin`, never the unsigned app that `flash_args` lists.

`amulet flash` and `amulet --wifi ota` never write the stable slot (`amulet protect`), and keep pairing, settings and apps. `amulet stable`
goes back to it, as Switch to Stable does in Software Update and Recovery.

## Console words

Lines starting with `>` are commands (`esp32/components/muse/muse_input.c`); a single `p` asks for a screenshot.

- `>status`: one `@status {...}` line: Wi-Fi, link, volume, speaker, mic gain, brightness, sleep.
- `>volume=N`, `>speaker=0|1`, `>mic_gain=N`, `>brightness=N`, `>sleep=S`: set or restore a user setting.
- `>wake`, `>wake?`: the screen on; `screen awake|asleep|dark`.
- `>nap`: deep sleep now, as on battery: the screen and Wi-Fi off, and Bluetooth unless a setting keeps it on. A voice note that waits
  to be sent holds it off. `>timing?`, `>timing.NAME=S`, `>timing.reset`: test values
  for `nap`, `saver_nap`, `saver_screen`, `saver_codecs` and `flashlight` (`esp32/components/muse/muse_timing.h`), gone after 15 minutes or a restart.
- `>tailnet.relay=1`: Tailscale ignores what arrives directly, so all goes through its relays, for 15 minutes or until `=0` or a
  restart. `>tailnet.relay?`: the seconds left, and the relays connected to.
- `>history=N`: the usage history from event N on, 32 at a time. `amulet history` reads all of it.
- `>swipes?`, `>swipe.left=ID`, `>swipe.right=ID`: what a swipe on Home opens: an app's ID, `@settings`, `@activity`, `@store`, or nothing.
- `>reduce_motion?`, `>reduce_motion=0|1`: Reduce Motion (Settings > Display): screens open in place instead of sliding in.
- `>alarms?`, `>alarms=N,N`: the app Alarm's, as `sys_alarms` has them (`esp32/components/muse_apps/sdk/gadget.h`).
- `>chime=N`: one of the charm's sounds, by its place in `muse_sound_t` (`esp32/components/muse/muse_voice.h`).
- `>update?`, `>update.check`, `>update.install`, `>update.switch`: Software Update's buttons, over Wi-Fi only. `>update.server=URL` turns Custom
  Update Server on, without URL off.
- `>restart`: a planned restart. The port survives it.
- `>page=face|settings|settings/PAGE`, `>page?`: go to a page (wifi, bluetooth, muse, sound, display, battery,
  about, passcode, datetime, developer, activity, tailscale); what shows now, `passcode/locked|keypad|wait|forgot` on a locked charm.
- `>ui?text=TEXT`, `>ui?name=NAME`, `>ui?`: `@ui {"w","h","items":[...]}`, each visible label, key or
  named widget, topmost first, with its box and the tapped widget's name, role, `checked` and `enabled`
  (`esp32/components/muse/muse_ui_query.h`).
- `>ui.tap=text=TEXT` or `>ui.tap=name=NAME`: a finger's tap on the first match, scrolled into view first. It waits up to 5 s until the tap
  can arrive, and answers once the screen has settled after it. `why` is `missing`, `covered`, `disabled`, `moving` or `asleep` if it
  didn't arrive, `unsettled` if the screen didn't settle. `>ui.scroll=`: only the scrolling.
- `>ui.wait=`, `>ui.gone=`: `>ui?`'s answer once a match shows, or none does, or after 5 s.
- `>ui.set=TEXT`: the text of the field on the screen, all at once; without TEXT it clears it. It skips the keyboard.
- `>ui.idle[=MS]`: answers `@ui.idle {"ms":N}` once no slide or scroll runs and nothing touches the screen, or
  `{"timeout":true,...}` with what kept it busy.
- `>press=X,Y[,X2,Y2,MS]`: a raw touch, for gestures. Prefer the words above for anything on the screen.
- `>tap=set.*`, `>tap=home.*`, `>tap=pass.N`, `>tap=pass.swipe.*`: the SDK's named controls.
- `>key=aux`: left, Back. `>key=power`: middle, Home (on Home, the screen off); `power,hold`: held. `>key=screenshot`: both, a picture on the
  microSD card. `>key=talk[,MS]`: right, held for MS (400):
  on Home it starts a voice turn, elsewhere from 500 ms.
- `>app.status|list|stop|launcher` (`list` has the installed avatars apart, under `avatars`), `>app.run=ID`, `>app.press=talk|second,down|up`, `>app.logs`: apps.
- `>motion`, `>motion.accel=X,Y,Z` (3 s, the screen's upright frame), `>ambient`, `>pass`, `>pass lock`,
  `>pass clear` (USB only).
- `>fps`: LVGL's frames since the last one, the glow's (`glow`), and what was lost since the start: pieces of the screen (`lost`) and
  of the microphone's sound (`mic_lost`). `>ring=1|0`: the glow without a recording, `>ring.level=N` its voice in percent.
- `>standby=0|1|2`: Standby Clock Off, While Charging, Always; `>ambient` has it, and its brightness (`clock`). A locked charm takes only what opens and types on the keypad.
- The heartbeat `hb t=…` comes every 5 s (60 s while unpaired) with link state and memory.

Names identify icon-only controls: `quick.wifi`, `quick.bluetooth`, `quick.speaker`, `quick.brightness`,
`quick.saver`, `quick.lock`, `quick.flashlight`, `quick.settings`, `quick.power` (Quick Settings), `home.speaker` (held, it mutes),
`home.volume` (the volume card), `home.call` (Call; End Call during a call), `home.timer` (an app's time, under Muse) and
`home.music` (the song that plays).
Give a new icon-only control a name with `lv_obj_set_name_static()`.

## Driving the UI and writing tests

From the shell, put several steps in one `amulet ui`. It goes through one link, stops at a step that fails, and prints what is on the
screen then:

    amulet --wifi ui go settings/display tap "Reduce Motion" key left wait "Display"

Tests and scripts use `tools/amulet/bench/charm.py`, never a layout's coordinates or a fixed sleep:

```python
board.ui(text="Sound").tap()
board.ui(name="quick.speaker").wait()
board.ui(text="Time Zone").tap()   # from anywhere in its list
board.set("Cafe")                  # the text field on the screen
board.swipe("back")            # also next, up, down, home, nudge: computed from the screen size
until(lambda: board.screen() == "asleep", 45, "the screen sleeping")
```

Every action returns once the screen has settled. Keep a `time.sleep` only when its length is the behavior under test (a button
hold, a keypad's lockout), and name the constant. The console loses nothing, so a test never asks twice: a missing
answer is a bug to find. To know what shows, ask `board.page()`.

Follow [the hardware QA plan](tools/amulet/e2e/README.md). No app installs, demo apps or screenshot tours in device tests.
The `board` fixture checks the original settings.

Host tests: `amulet test PATTERN`. To run many quickly, run the modules six at a time in one container:
`amulet shell -c 'idf.py -B build-host-tests -DSDKCONFIG=build-host-tests/sdkconfig -DIDF_TARGET=esp32c5 reconfigure;
echo test_a.py test_b.py | tr " " "\n" | xargs -P6 -I{} python -m unittest discover -s tests -p {}'`.
Never run host tests during a firmware build: both rewrite `esp32/managed_components/`.

## Leave the board as you found it

- On the face, no app open, no passcode, sleep 30 s, speaker on, only the owner's apps installed, in their order (`>app.list` before
  a test), and Developer and Tailscale as they were. Turning Developer off erases the Wi-Fi pairing.
- Volume and brightness are the owner's: read them with `>status` before a test and put them back.
- Custom Update Server off once an update is done: the App Store uses that server too.
- A face-down `>motion.accel` mutes the speaker (Flip to Mute) until a face-up reading.
- Settings closes 30 s after the last input, 5 minutes with text typed on its keyboard or a PIN on show. A tap on a sleeping screen is refused: `>wake` first.
- Ask the owner not to touch the charm during `amulet e2e`: a real touch fails the settings check.

## Ask the owner first

- Factory Reset, Reset Preferences, erasing flash, or `amulet backup` (backups hold credentials; keep them private).
- Pushing, tagging or releasing (`v*` tags publish to every charm through GitHub's latest release), and the Publish Apps
  workflow, which publishes every app in `apps/`.
- Anything with `~/.config/amulet/signing.pem` beyond signing a build, Doom or an avatar.
- Flashing a charm that was set up from other firmware: the first gadget build can wipe its pairing.

## Where things are

- Firmware: `esp32/main` (charm updates `charm.c`, recovery `recovery.c`), `esp32/components/muse` (UI; charm
  elements `muse_charm_ui.c`), overlays `esp32/devices/sdkconfig.amulet*`, board notes
  `esp32/devices/waveshare-s3-216.md`.
- Updates, recovery and releases: `tools/amulet/OTA.md`.
- Design decisions: `docs/superpowers/specs/`.
- Apps: `apps/` (Pomodoro, Timer, Stopwatch, Alarm, Recorder, Music, Clawdmeter, Calculator, Level, Movement, Sampler, Spectrum, World Clock), Bounce, for the owner's charm only (`tools/amulet/bounce/README.md`), and Doom, a native app (`muse_apps/include/muse_native_api.h`); SDK in `esp32/components/muse_apps/sdk`.
