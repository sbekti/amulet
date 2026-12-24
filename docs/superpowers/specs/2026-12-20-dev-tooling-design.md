# Dev tooling for the amulet charm

How agents and people build, flash, drive and test the Waveshare ESP32-S3-Touch-AMOLED-2.16. The goal is fast,
reliable operations with one way to do each thing.

## Where time goes today (measured 2026-12-20, bench host on the LAN)

| Operation | Today | Why |
|---|---|---|
| `amulet console '>status'` | 1.6–2.4 s | rsync of the tools, an SSH command, a Python start and a port open for every call |
| `amulet shot` | 3.0 s | the same, plus a 480×480 RGB565 frame as base64 lines |
| Full `amulet hil` | about 10 min | 82 fixed sleeps (`RENDER_S` 1 s after each page switch, `PRESS_S` after each tap), port reopened for every test |
| Two firmware paths | `amulet build/flash/deploy` (board.sh profile, its own build directories and key) and `amulet ota` (signed OTA profile) | an agent can flash the wrong profile or key |

Console replies also arrive mixed with log lines (a heartbeat can land where a reply is expected), so callers retry.

## Constraints

- The board's only port is the ESP32-S3's USB-Serial-JTAG. esptool can't flash it through a remote port
  ([esptool remote serial ports](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/remote-serial-ports.html)),
  so flashing runs on the bench host.
- pyserial's RFC2217 servers accept one client at a time
  ([pyserial examples](https://pyserial.readthedocs.io/en/latest/examples.html)). An agent's console call and a test
  run can't share the port through them.
- pytest-embedded opens its port with `serial.serial_for_url()`, so `--port socket://HOST:PORT` works
  ([pytest-embedded](https://github.com/espressif/pytest-embedded)). Its `serial` service never toggles DTR or RTS.
- esptool 5.3.1 (on the bench) has `write-flash --diff-with OLD`, which rewrites only changed 4 KB sectors
  ([esptool basic commands](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/esptool/basic-commands.html)).
- LVGL 9.6 has widget names (`lv_obj_set_name()`, `lv_obj_find_by_name()`, `LV_USE_OBJ_NAME`) and a test module
  (`lv_test_display_create()`, `lv_test_mouse_click_at()`, `lv_test_screenshot_compare()`), both in the pinned
  source (`include/lvgl/core/lv_obj_tree.h`, `include/lvgl/debugging/lv_test*.h`).
- `tap=set.*`, `tap=home.*` and `tap=pass.*` are upstream SDK features with upstream host tests. This fork stops
  using them in its own tests but doesn't delete them, to avoid drift from upstream. `tap=quick.*` and `>find=` are
  this fork's and go.

## Design

### 1. One device link: a bench server (adb's model)

Replaced by [2026-12-24-lean-tooling-design.md](2026-12-24-lean-tooling-design.md).

`benchd` runs on the bench host and is the only process that opens the board's port. It follows the
`/dev/serial/by-id` link through USB re-enumeration, never touches DTR or RTS, and serves the raw byte stream on
`127.0.0.1:BENCH_PORT`. Every connected client receives every byte the board sends, and any client can write.

`amulet` starts `benchd` on demand over the existing SSH ControlMaster connection and forwards the port to this machine
(`ssh -O forward -L`). Everything else then runs here, with no rsync and no SSH command per call:

- `amulet console`, `log`, `heap`, `shot`, `ui`, `tap`, `swipe` use one small client module.
- `amulet hil` runs pytest-embedded here with `--port bench://127.0.0.1:PORT`. `bench://` is a pyserial URL handler
  (`serial.protocol_handler_packages`) that is `socket://` with a real `in_waiting`: pyserial's own reports at most
  one byte, and pytest-embedded's `read_all()` every 50 ms would then read 20 bytes a second. The termios
  workaround in `conftest.py` goes, since the port stays open in `benchd`.
- Measured: `amulet console` 0.6 s, down from 1.6–2.4 s.

This follows adb's client/server split ([Android Debug Bridge](https://developer.android.com/tools/adb)): one server
owns the device and many clients share it. Considered and rejected:

- labgrid, the shared-lab standard: built for many boards and users, with a coordinator to run.
- ser2net: closes the device when the last client leaves, and the close can reset the chip.

### 2. One firmware path

- Profiles: `tools/amulet/firmware.py bench|release`, signed by `sign.sh`. These are the images users get.
- Wi-Fi: `amulet ota` serves the signed image, and the charm installs it through Settings (production path).
- USB: `amulet flash [--release]` builds, signs, copies the image to the bench host, stops `benchd`, writes the
  **inactive** slot with `write-flash --diff-with` against the copy last written there, and selects it in otadata
  the way ESP-IDF's `otatool.py switch_ota_partition` does (a new sequence number in the other sector), marked VALID
  as `esp_ota_mark_app_valid_cancel_rollback()` would. A NEW state would stay unconfirmed in builds with Bluetooth SMP
  updates and roll back at the next reset, and otatool's undefined state reads as an unconfirmed trial to
  `charm_trial()`, which blocks Software Update and the resets. The trial is for Wi-Fi updates, which `amulet ota`
  exercises. One esptool call reads otadata and one writes both, then `flash.py` waits for the boot banner's
  version. The running version stays as the previous version, and NVS and user partitions are untouched.
  Measured: 14 s for a one-sector change, 21 s to write a full 3.4 MB slot.
- Retired: `amulet build`, `amulet deploy` and the board.sh profile path in `amulet`, its `build-muse-waveshare-s3-216-*`
  directories, and its signing key. The upstream `board.sh` file stays, since other boards use it. `amulet backup` stays.

### 3. UI queries (bench builds)

LVGL has no accessibility tree, so the firmware answers queries from its widget tree, as UiAutomator, XCUITest and
Maestro do from theirs:

- `>ui?SELECTOR` returns `@ui {"w","h","items":[...]}`, one JSON object per visible match, topmost first: `text`,
  `x`, `y`, `w`, `h` (the label, keyboard key or named widget as it shows, cut to its scrolled ancestors), and the
  `name`, `role` (its LVGL class) and `checked` and `enabled` state of the widget a tap there reaches (the label's
  nearest clickable ancestor). Selectors are `text=` (exact), `name=`, or empty for everything visible. The system
  and top layers (dialogs, keypad) come before the screen. Code: `esp32/components/muse/muse_ui_query.c`.
- `>ui.tap=SELECTOR` taps the centre of the first match's box through the real touch path, as a finger on that text,
  in one round trip.
- `>ui.idle[=MS]` answers `@idle {"ms":N}` once nothing is invalidated, no animation runs and no touch is down, or
  `@idle {"timeout":true}`. This plays the role of Espresso's idling resources
  ([Espresso idling resources](https://developer.android.com/training/testing/espresso/idling-resource)).
- Names are for controls whose text isn't stable or readable: icon-only buttons (Quick Settings, Pomodoro, the
  keyboard's special keys, the face's call and speaker buttons). This matches Compose's `testTag` and content
  descriptions ([Compose testing APIs](https://developer.android.com/develop/ui/compose/testing/apis)). Text
  controls are found by their text, as users see them. `LV_USE_OBJ_NAME` adds one pointer per widget. Measure it;
  it ships in release builds only if the cost stays within the memory floors.

### 4. Test API

```python
board.ui(text="Sound").tap()
board.ui(name="quick.wifi").wait().checked
board.ui(text="Other Network").scroll_into_view().tap()
board.swipe("up")          # computed from the screen size: up, down, back, home (bottom edge)
board.go("settings/display")
```

Every action waits for `ui.idle` afterwards. Queries poll with a timeout instead of sleeping, as Compose's
`waitUntil` and Maestro's settle waits do. Fixed sleeps stay only where the duration is the behavior under test (a
3 s hold, a screen timeout).

### 5. Host-first UI tests with goldens

A headless 480×480 build of the charm UI on this machine, from the simulator's existing host adapters and LVGL's
test display. It speaks the same console protocol on stdin and stdout, so the same tests run against it with
`--target host`. The renderer is the same LVGL 9.6 software renderer with the same fonts, so its frames match the
device's.

- Goldens: PNGs under `tools/amulet/hil/goldens/`, compared pixel by pixel. `--update-goldens` re-records them,
  as Paparazzi's record and verify tasks do ([Paparazzi](https://github.com/cashapp/paparazzi)). The diff images go
  to the output folder.
- Layout, copy and navigation tests run on the host in seconds. Device tests keep what needs the board: touch,
  timing, power, sleep, radios, OTA, memory and frame rate.

## What this retires

- `tools/amulet/bench/console.py`, `sync_tools` for everything except flashing, per-call `ports.py` lookups, and
  the termios workaround.
- `>find=`, `muse_ui_find()`, `tap=quick.*` and `muse_quick_ui_bench_point()`.
- `fixtures.find`, `fixtures.scroll_to`, and the `SWIPE_*`, `PICKER_UP`, `EDGE_UP`, `CENTRE`, `OVER_THE_CARD` and
  `TIMER_PICKER` coordinates.
- The 82 fixed sleeps, `RENDER_S` and `PRESS_S`.
- The board.sh profile in `amulet` (`build`, `flash`, `deploy`), its build directories and its key.

## Rollout

1. M3b: `benchd`, the local client, local `amulet hil`, and the one `amulet flash`. Time the old and new paths.
2. M3c: `>ui?`, `>ui.tap`, `>ui.idle`, names, the Python API, and migration of every test and `fps.py`.
3. M3d: the host target, `--target host`, goldens, and moving layout tests to the host.
