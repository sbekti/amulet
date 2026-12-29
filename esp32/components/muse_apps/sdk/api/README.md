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

# The apps API

`api.json` defines the API WebAssembly apps get on a gadget: every function
with its arguments and WAMR signature, the events, the constants, the LVGL
widgets and properties apps may use, the sensor kinds, the limits, and the
manifest. It doesn't list a gadget's sensors or other hardware: the gadget
describes those itself (below). Everything else here is generated from it:

| File | What it is |
|---|---|
| `../gadget.h` | The header apps include (in `sdk/`, beside `build.py`) |
| `REFERENCE.md` | The reference, for people and for Muse |
| `../../muse_apps_api.h` | The firmware's tables: imports with their signatures and permissions, widgets, properties, well-known devices |
| `api.capabilities.json` | `api.json` without the prose (about 12 KB), for `app.api` to serve |
| `../examples/dashboard.c` | An app written against it (hand-written) |

After changing `api.json`, run `python3 components/muse_apps/sdk/api/gen_api.py`, which checks it
and rewrites the generated files, and `api.json` itself in its canonical
layout. `tests/test_app_api.py` fails if they're out of date, and builds the
example to check that the header's imports match the signatures. Then run
`python3 components/muse_apps/sdk/muse_brief.py`: `components/muse_apps/sdk/MUSE.md`, the guide Muse gets, carries
`gadget.h` whole.

The firmware serves 1.18 (`components/muse_apps`, built with `MUSE_APPS=1`;
[component instructions](../../AGENTS.md)). LVGL's own functions (module
`lvgl`, [LVGL.md](../LVGL.md)) aren't part of this API: `gen_lvgl.py`
generates them from the headers of the LVGL release the firmware pins, and
they follow that release. It replaced API version 0,
whose immediate-mode canvas and raw VM requests are gone.

1.4 added `sys_ambient` and `EV_SCREEN` 2 (dim): the always-on dim look, on
gadgets built with `CONFIG_MUSE_AMBIENT`.

1.18 added `ui_plot_ridges`, smooth lines that hide what is behind them, up to 60 frames a second, and `sys_keep_awake(2)`: fully lit past the screen's timeout, while the app shows. `FONT_DISPLAY` has '.' and the degree sign. Gadgets with `CONFIG_MUSE_MOTION_GESTURES` have the device `tilt`: which way
is up, calibrated and turned with the screen. Those with `CONFIG_MUSE_SENSING` have `sensing`: how much movement nearby disturbs each of
the Wi-Fi's frequencies.

1.17 added `sys_game_controls`: a held talk button and a swipe up from the bottom edge stay the app's while a game plays, on gadgets built
with `CONFIG_MUSE_CHARM_UI`.

1.16 added `sys_alarms` and `sys_alarms_kept`: alarms at times of day that the gadget rings, on gadgets built with
`CONFIG_MUSE_CHARM_UI`. There `W_SWITCH` has the charm's own look. Gadgets with `CONFIG_MUSE_RECORDER` have the device `recorder`:
speech on the microSD card, which goes on after the app closes.

1.15 added flat pictures that are drawn and not kept: `ui_plot_runs`, `ui_plot_light` and a plot's `P_VER_DIV_LINES`. `sys_zone` also names the gadget's own zone.

1.14 includes everything in the Muse SDK's own 1.4, and nothing of its 1.5.
It added `UI_ANIM_FAILED`: an animation whose step can't be set (past the
memory budget, say) stops there and sends it, without `ui_on`, instead of
`UI_ANIM_DONE`. For apps written for earlier versions the step is skipped and
the animation goes on, as before. The error lists now name every error each
`ui_` function returns.

1.13 added `sys_zone` and `sys_zone_offset`, on gadgets built with `CONFIG_MUSE_CHARM_UI`: the time in other places.

1.12 added nothing to call: from it on, a gadget built with `CONFIG_MUSE_NATIVE_APPS` also runs apps of signed machine code
(`../../include/muse_native_api.h`).

1.11 added `FONT_SMALL`, the `plot` widget, which draws bars or a heat map anew with each frame, and the `spectrum` device on gadgets built with `CONFIG_MUSE_SPECTRUM`.

1.10 raised the largest app from 256 to 384 KB, and added `sound_play` and `sound_stop`: short .opus files from the app's memory, on gadgets built with `CONFIG_MUSE_CLIP`. `SCROLLBAR_ON` shows
the charm's own scroll indicator on gadgets built with `CONFIG_MUSE_CHARM_UI`.

1.9 added `INFO_CLOCK_24H`, and folders in the `music` device on gadgets built with `CONFIG_MUSE_MUSIC`.

1.8 added `sys_keep` and `sys_kept`: time that goes on after the app closes, on gadgets built with
`CONFIG_MUSE_CHARM_UI`.

1.7 added `FONT_ICON`: the Material icons Settings draws, on gadgets built with `CONFIG_MUSE_CHARM_UI`.

1.6 adds state_local_save and state_local_load for installed apps on boards with persistent app storage.

1.5 added `FONT_DISPLAY`, `FONT_HEADLINE` and `FONT_BODY`: the gadget's own type, so an app can match
its home screen.

1.3 added the `accel` events `tilt_left`, `tilt_right`, `upright` and
`upside_down`, and the `orientation` device. It also changed `accel` on every
BMI270 board, the StopWatch included: the pose held when `accel` starts (an
app's first `dev_open` or `dev_read` of it) still sends no event, but if the
gadget is at a diagonal then, the first pose it settles in now sends one
(`face_up` or `face_down` included).

## Changing the API

- Ids and constant values are for good: never reuse or renumber one. A removed
  property or function keeps its number, unused.
- Adding a function, widget, property, constant, event or sensor kind is a
  minor version (1.1). Removing or changing one is a major version.
- The number is Amulet's own and only goes up: apps in use compare it
  (`INFO_API_VERSION`). The Muse SDK, where this API began, gave 1.4 and later
  numbers other meanings.
- The gadget refuses an app written for a later version than its own, and one
  that calls a function it lacks, which it names. So an app gives the lowest
  version that has what it uses.
- What only Amulet has gets a number that the SDK won't soon reach: constants
  from 1000, properties from 900 to 999, widgets from 255 down, `UI_` bits
  from the top down. The lower ones in use stay (`INFO_CLOCK_24H`,
  `FONT_DISPLAY` to `FONT_SMALL`, `W_PLOT`). If the SDK uses one of those, its
  own gets a new number here.
- Code from the SDK that checks which version an app was written for
  (`muse_apps_api_minor()`) checks for the Amulet version that brought the
  change, not the SDK's.
- A widget property is an entry in `props`, not a new function: `ui_set`,
  `ui_get`, `ui_set_text` and `ui_get_text` take them all. Add a function only
  for what a property can't carry (arrays, images, a chart's series).
- Keep to LVGL's names and values where they fit (`ALIGN_`, `DIR_`), so
  LVGL's documentation still helps Muse.
- A new sensor or other device needs no change here. Add a well-known name
  only once several boards have that kind of device and apps should run on
  all of them.

## The radio device

Gadgets built with `CONFIG_MUSE_RADIO` have the device `radio`: the 2.4 GHz radio, receive only, for any installed app that lists it in
its manifest. `dev_describe` gives its readings, states and actions. `start` restarts the gadget and opens the app again with the radio, without
Wi-Fi, Bluetooth and Muse. When the app closes, or after 5.5 minutes without a touch or a button, the gadget restarts as usual. If the
state is 2 (failed), `start` tries again.

`scan` and `monitor` run one at a time, and the other is refused (`ERR_BUSY`) until the reading `job` is 0 again. Their results are files for
`file_read`, little-endian, read whole from offset 0:

| File | Content |
|---|---|
| `/radio/networks` | the last scan's networks, at most 24, the strongest first, 44 bytes each: name (33, ends with 0; empty: hidden), BSSID (6), channel, security (ESP-IDF's `wifi_auth_mode_t`), signal in dBm (signed), 2 unused |
| `/radio/channels` | 15 `uint32_t`: the frames heard on channels 1 to 13 since `monitor`, their sum, and the busiest channel (0: none yet). It listens to one channel at a time, 250 ms each |

## How the gadget describes its hardware

`api.json` fixes how apps talk to devices, not which devices there are.
Each driver in the firmware registers its device with a description, and the
gadget reports what's registered: to Muse in `device.guide`, and to apps through
`dev_count`, `dev_name`, `dev_find` and `dev_describe`. A description is
JSON (Devices in `REFERENCE.md`):

```json
{"name": "soil_moisture", "desc": "Capacitive soil moisture probe on the Grove port",
 "fields": [{"name": "moisture", "unit": "%", "min": 0, "max": 100}],
 "rate": 1, "actions": [], "events": []}
```

- **Readings** are up to 8 floats in the order of `fields`, with a time:
  `dev_read` gives the latest; `dev_open` streams them into a queue for
  `dev_take`, at up to `rate` Hz.
- **Actions** take up to 8 float parameters and optional text: a relay's
  `set(on)`, a servo's `move(degrees, ms)`, an e-ink add-on's `show(text)`.
  `dev_action` finds one by name, `dev_call` runs it.
- **Events** are things a device reports by itself (`tap`, `door_open`),
  after `dev_open`, as `EV_DEV_EVENT`.
- **Well-known names** (`temperature`, `humidity`, `accel`, `battery`,
  `vibration`...) are listed in `api.json` with fixed fields, units, actions
  and events, so an app for one runs on any gadget that has it. A driver that
  uses one must match it, which the firmware can check against
  `muse_apps_api.h`.
- **Permissions:** an app names the devices it needs (`requires`) or can use
  (`uses`) in its manifest; it can't find any other. The gadget refuses an app
  whose `requires` names a device it lacks.

In the firmware (`components/capabilities_registry`, `capabilities_registry.h`), a driver fills in a
descriptor and its callbacks:

```c
static const capability_field_t s_fields[] = {{"moisture", "%", 0, 100}};
static int soil_read(const capability_t *dev, float *v) { v[0] = s_latest; return 1; }
static const capability_t s_soil = {
    .name = "soil_moisture", .desc = "Capacitive soil moisture probe on the Grove port",
    .fields = s_fields, .n_fields = 1, .rate = 1, .read = soil_read,
};
capabilities_registry_register(&s_soil);
```

Streaming devices also give `start(rate)` and `stop()`, push readings with
`capabilities_registry_push()` and events with `capabilities_registry_event()`; devices with actions
give `call(action, params, text)`, which mustn't block. Muse's own
`sensors.read` command would read the same registry, so Muse and apps see
one set of devices. Buttons, the knob, touch and the screen stay in the core
API (`BUTTON_`, `EV_KNOB`, `sys_info`, `sys_brightness`): every app needs
them.

Calls to the VM go through typed functions (`chat_`, `file_read`, `state_`)
rather than raw routes: the gadget owns the VM's formats, its routes and the
frame limits, so apps don't break when those change.
