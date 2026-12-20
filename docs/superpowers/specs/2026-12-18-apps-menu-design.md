# Apps menu and navigation: design

Part 1 of 3 for the Waveshare ESP32-S3-Touch-AMOLED-2.16 profile (`sdkconfig.amulet`):

1. Apps on, the apps menu and navigation (this document).
2. Always-on display: a dim look for apps that ask for it, with burn-in protection. It replaces the
   idle-face work in `CONFIG_MUSE_BURN_IN_GUARD`.
3. A Pomodoro app, the first app to use part 2.

Parts 2 and 3 get their own designs. This one only keeps the room they need (see "What parts 2 and 3
rely on").

## Intent

The board sits on a desk. Its owner wants to add small apps of their own, such as a Pomodoro timer or a
usage meter, and reach them the way they would on a smartwatch: swipe up for the apps, pick one, and get
home again with one gesture. The SDK already runs WebAssembly apps (`components/muse_apps`) with a list
launcher, but the profile has them off, and the launcher is reached only through Settings > Apps.

## Goals

- WebAssembly apps are on in this profile, and the gadget still registers, connects and talks as before.
- Swipe up on the home screen opens the apps menu.
- The apps menu is a Wear OS style list: one app per row, rows shrink and fade at the top and bottom
  edges.
- From the apps menu or any app, a swipe up that starts at the bottom edge goes home. Holding BOOT also
  goes home.
- Closing an app this way stops it. There are no background apps.

## Non-goals

- Background apps, or an app showing anything on the home screen.
- A new way to install apps. Muse installs them (`app.install`), and the bench installs them over USB
  (`tools/muse/app.py --install-file`).
- App descriptions in the menu. The catalog keeps no description, and adding one changes `app.install`.
- Other boards' navigation. The changes apply to touch boards with the v1.0 home, and the rest keep
  today's behaviour.

## Anti-goals

The work has failed, even if it runs, if:

- the gadget no longer registers or connects with apps on (`link.register` over its size limit, or
  internal RAM too short for audio and TLS);
- a swipe meant for an app's own scrolling closes the app, or the home gesture is hard to make on
  purpose;
- the menu opens over the PIN keypad or the locked face, or during a talk turn or a call;
- holding KEY3 inside an app closes it. KEY3 is the app's main button.

## Constraints

- **Memory.** `devices/sdkconfig.muse-apps` adds WAMR, LodePNG, RGB888 drawing and the 48 px font. The
  profile already sets `CONFIG_MUSE_STATIC_BUFFERS_IN_PSRAM=y`, which `components/muse_apps/AGENTS.md`
  recommends for apps builds. The Noise send reserve (16 KB of DMA heap) must hold: don't lower it to
  pass.
- **Registration size.** Apps add their commands to `link.register`. `CONFIG_MUSE_WASM_APPS` already
  excludes `HOMEHUB_BLE_COMMANDS` for this reason, and this profile has neither BLE commands nor anything
  else that the Kconfig rules forbid.
- **Screen.** 480 × 480 square AMOLED. The UI turns with auto-rotation (`CONFIG_MUSE_AUTO_ROTATE`), so
  "bottom edge" means the bottom of the screen as it's turned now, which is LVGL's coordinates.
- **Touch.** Single point, LVGL's gesture recognition off. Swipes on the home screen go through the
  swipe classifier (`muse_swipe.h`); the pages left and right of the home screen are an LVGL tileview.
- **Buttons.** KEY3 and PWR are talk (the app's PRIMARY); BOOT is aux (the app's SECONDARY). Apps get
  DOWN, UP and LONG (600 ms) for each.
- **The SDK's own behaviour,** which this work changes only where the profile needs it: the app view
  closes on the power key or a 2 s hold of PRIMARY (`muse_app_view_exit_button()`), and an app opened
  from the launcher returns to the launcher when it closes.

## Approaches

1. **The gesture opens the existing app view (chosen).** The swipe up on the home screen shows the SDK's
   launcher on the app view, which slides up into place. The app view, which hosts both the launcher and
   every app, handles the bottom-edge swipe home in one place. The launcher is restyled as the list. The
   menu doesn't follow the finger pixel by pixel; it slides in once the swipe is recognized.
2. **The menu as a tileview page below the home screen.** It would follow the finger, as on a charm, but
   the launcher would have to leave the app view while apps stay on it, splitting one SDK piece in two
   for the drag feel alone.

The owner chose 1.

## Design

### Navigation

| Where | Gesture or key | Result |
|---|---|---|
| Home screen (unlocked, idle) | swipe up | apps menu |
| Apps menu | swipe down, or swipe up from the bottom edge | home screen |
| Apps menu | tap a row | the app opens |
| Apps menu | hold a row | asks to remove the app (as today) |
| An app | swipe up from the bottom edge | the app stops; home screen |
| Apps menu or an app | hold BOOT 2 s | the app stops; home screen |
| Home screen | swipe left or right | Settings or Status (unchanged) |
| Home screen | swipe down | nothing |

- **A free gesture.** Elsewhere a vertical drag on the face changes the volume (`on_volume_swipe`,
  `muse_volume_swipe.h`), but `muse_ui.c` never registers it with the v1.0 home, so on this board a
  vertical drag on the home screen does nothing today. Swipe up takes it; volume stays on the home
  screen's Speaker button (its slider) and in Settings > Sound.
- **Closing goes home, not back to the menu.** The SDK returns an app opened from the launcher to the
  launcher. On this profile, both the edge swipe and the BOOT hold go home.
- **The home swipe.** It counts only if the touch goes down within the bottom 40 px (about 3 mm) and moves up at least
  80 px. Any other touch, including a tap in the bottom strip and a sideways or downward move that
  starts there, reaches the app as it does today. Once a touch counts as the home swipe, the app gets no
  more of it: a touch the app saw go down ends as a release, which the SDK's input path already does
  when a card covers the screen.
- **The exit hold moves to BOOT** on this profile. The SDK's 2 s hold of PRIMARY no longer closes
  anything, so KEY3's LONG stays the app's. BOOT's DOWN and LONG still reach the app; if it's still held
  at 2 s, the app stops and its UP reaches nobody, as the SDK does for PRIMARY now.
- **When the menu doesn't open.** Swipe up opens it only when the face's own vertical-drag rule allows
  a drag now (`volume_swipe_allowed()` in `muse_ui.c`: the face showing and settled on its tile, awake,
  no pairing card, cover, picture, full reply, voice note or video, no touch talk under way), and also
  the face isn't locked, the PIN keypad isn't up, no call is under way, and "Run apps" is on.
- **Every close stops the app.** The edge swipe, the BOOT hold and the menu's timeout all close through
  the same call the power key uses (`on_view_exit(GADGET_STOP_USER)` in `muse_apps.c`), which stops the
  app. Nothing new is needed for an app that's busy: that call already handles it.
- **The home swipe, exactly.** It's recognized as soon as the finger has moved 80 px up from a start in
  the bottom 40 px, with the move mostly vertical (at least twice as far up as sideways); it doesn't wait
  for the lift. Coordinates are LVGL's, which already follow the screen's turn. Apps can't opt out, as on
  phones.
- **BOOT.** The 2 s hold goes home only while the app view is up (an app, the menu, or a card on them such
  as the remove question, which it cancels). Elsewhere BOOT keeps its meaning (on the home screen, a
  press puts the screen to sleep). An app sees BOOT's DOWN and its LONG at 600 ms before the 2 s hold.
- **The menu closes on its own** after 30 s with no touch, the same as Settings
  (`MENU_IDLE_CLOSE_MS`). An open app doesn't close on its own: it follows the normal sleep rules.
- **Run apps defaults to on** in this profile: a device with no stored value starts with it on, and one
  that stored "off" keeps it. The switch stays in Settings. The device tests turn it on if it's off.

### The apps menu

As in the mock-up the owner picked (list option B):

- A small "Apps" header at the top, then one row per installed app: the app's glyph on its colour disc
  (`muse_apps_icons.h`), then its name in the 28 px font, on a dark grey pill (`#1C1C1E`) across most of
  the width, on black.
- About four rows show at once. Rows within roughly the top and bottom fifth of the screen shrink to
  about 80 % and fade, growing back as they scroll to the middle (LVGL's scroll effect, set from the
  scroll event).
- No Close row on touch boards: the swipes close the menu. Button-only boards keep it.
- With no apps installed, the menu says so in one line: "No apps yet. Ask Muse to make one."
- It opens with a short slide up (about 200 ms) and closes with a slide down.

### Turning apps on

- `sdkconfig.amulet` takes the settings of `devices/sdkconfig.muse-apps` (copied in, or layered the
  way `amulet build` layers the overlays: the builder's call), so `amulet build` makes the apps build.
- Check after the change, with Wi-Fi and the control session up: the gadget registers (`ws=up raw=up`),
  a voice turn works, and the heartbeat's free DMA heap stays at 24 KB or more (the 16 KB Noise send
  reserve plus room). Before the change the heartbeat reads about `int=43K min=23K dma=40K`. Record the
  numbers before and after in the worklog.
- **Gate.** A new option, `CONFIG_MUSE_APPS_NAV` ("Apps menu gestures"), depends on
  `MUSE_WASM_APPS`, a touch board and the v1.0 home, and is on in `sdkconfig.amulet` only. Off, every
  board behaves as today.

### The idle-face work already on the bench

The burn-in guard work (`CONFIG_MUSE_BURN_IN_GUARD`: the idle look and the pixel walk) is uncommitted
and part 2 replaces it. It's set aside before this part starts (kept as a patch outside the repository
for part 2 to reuse), so this part builds on the committed tree.

## What parts 2 and 3 rely on

- KEY3 tap, KEY3 LONG, BOOT tap and BOOT LONG all reach the app. BOOT held 2 s goes home.
- An app stops when it's closed, by any route.
- `sys_keep_awake`, `sys_brightness` and `sys_frame_rate` keep working as they do now. Part 2 adds the
  always-on contract on top of them.

## Testing

- **Host tests** for the pure parts: the bottom-edge rule (start band, distance, a tap in the band, a
  sideways move, a move that starts above the band) and the row scale and fade against position.
- **Device tests (`amulet hil`):**
  - Swipe up on the home screen opens the menu, and swipe down closes it. Neither changes the volume.
  - An app installed over USB opens from the menu. The edge swipe closes it and ends on the home screen,
    and `app.status` says it stopped.
  - Holding BOOT 2 s does the same. Holding KEY3 2 s inside the app doesn't close it.
  - Swipe up on the locked face does nothing.
  - Boot is clean with apps on: registration, Wi-Fi, the control session and the heap line.
- The full `amulet hil` suite passes twice.

## Left to the builder

- How `sdkconfig.amulet` takes the apps settings.
- How the bottom-edge rule hooks into the app view's input path, and how the swipe up on the home
  screen reaches the launcher (through the swipe classifier or the tileview's events).
- The exact animation curves, and the fade's exact range.
- Which test app to install on the bench (one of the SDK's examples is enough).
