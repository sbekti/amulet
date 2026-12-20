---
name: xiaomuse-bench
description: Drive and check the xiaomuse board (Waveshare ESP32-S3-Touch-AMOLED-2.16) on the bench host - flash it, run the device tests (xm hil), send console words, take screenshots. Use when verifying a firmware change on the real board or writing a device test.
---

# The xiaomuse bench

The board's USB is on the bench host; `tools/xiaomuse/xm` runs everything that opens
the port there over SSH. Builds run in the dev container on this machine.

## Commands

| Command | What it does |
|---|---|
| `xm flash` | build the signed bench app, install it over USB into the other slot, wait for its boot |
| `xm hil [PYTEST ARGS]` | the device tests in `tools/xiaomuse/hil`, e.g. `xm hil -k sleep`; report, logs and shots in `~/.cache/xiaomuse/hil` |
| `xm console '>WORD'` | one console line and the board's answer |
| `xm log [SECS]`, `xm heap` | the log for a while; the next heartbeat |
| `xm shot OUT.png` | the screen as LVGL drew it |
| `xm app SRC.c` | builds a WebAssembly app into `tools/xiaomuse/hil/build/` (the apps tests need `hello.wasm`) |

Each `xm` call costs a few seconds (rsync and SSH). A flow of more than one or two
steps belongs in a test under `tools/xiaomuse/hil`, which runs in one SSH session.

## Console words (dev builds only)

Lines starting with `>` are commands; a single character is a key hook (`p`: a
screenshot as base64 lines). Read `esp32/components/muse/muse_input.c` for the rest.

- `>status`: one `@status {...}` JSON line: Wi-Fi, link, volume, speaker, mic gain, brightness, sleep.
- `>volume=N`, `>speaker=0|1`, `>mic_gain=N`, `>brightness=N`, `>sleep=S`: the app's settings commands
  (muse_ble.c), answered `muse_ble: cmd … -> ok`. The safe way to set or restore a setting.
- `>wake` / `>wake?`: the screen on / `screen awake|asleep|dark`.
- `>restart`: a planned restart; the port stays open through it.
- `>page=face|settings|settings/PAGE`: there at once (PAGE: wifi, sound, display, battery, about,
  passcode, ...), logged `mg.bench: page …`, and it counts as input for the menu's 30 s close.
  Prefer it to `>ui=…` and `>ui.settings=…`, which don't count as input and didn't leave Settings here.
- `>pass`, `>pass lock`, `>pass clear`: the passcode's state (`@pass on locked tries=0 wait=0` or
  `@pass off`), lock now, erase the passcode. No word unlocks. `>tap=pass.N` presses keypad keys.
- `>tap=set.NAME`: a named control on the open page, such as `set.back`, `set.rot.auto`, `set.rot.2`.
- `>motion`: the IMU's state (`@motion {…,"accel_mg":[x,y,z]}`) and `@motion.rotate {"auto":…,"turn":…}`.
  `>motion.accel=X,Y,Z` stands in for the sensor for 3 s, in the screen's upright frame
  (`muse_orient_core.h`: +x right, +y up, +z out of the face).
- `>press=X,Y[,X2,Y2,MS]`: a touch on Muse's own screen, in LVGL coordinates. `>touch=` is a phone app's stream, not the screen.
- `>key=aux`: BOOT. On a sleeping screen it only wakes it. `>key=talk[,MS]` starts a voice turn: don't use it to wake.
- `>app.status` (`@app {…"state":"running|launcher|idle"…}`), `>app.list`, `>app.run=ID`, `>app.stop`,
  `>app.launcher`, `>app.press=talk|second,down|up` (the buttons as the app view gets them). Installing
  over USB: `esp32/tools/muse/app.py --install-file` on the bench host, or `install()` in `test_apps.py`.
- `>ambient`: the dim state, `@ambient {"screen":"lit|dim|dark","look":"none|app|clock|home","walk":[dx,dy],
  "brightness":N,"min":N}`; not input, so a dim screen stays dim. `>press=` works on a dim screen (its first
  touch only wakes); `>app.event=2,B,1` hands the app a button press without waking a dim screen.
- `>options.demo` (bench builds): a sample question in Muse's options picker, to see it; `>options.demo=0` clears it.
  Never select one: the choice goes nowhere.
- `>pair.demo=CODE` (bench builds): the phone pairing question (the same code on both screens?) with no phone asking;
  `>pair.demo=0` ends it. A release build takes yes only from a real touch; bench builds take the bench's taps too.
- `>page?` (bench builds): `@page face|settings|settings/<page>|menu`, what's on screen. With the watch UI the
  face is the only page: Settings is an app (last in the apps list, or `>page=settings`) and there's no Status.
- `>ui?text=TEXT` / `>ui?name=NAME` / `>ui?` (bench builds): `@ui {"w","h","items":[...]}`, what shows on the
  screen (muse_ui_query.h): each label, key or named widget with its box and the tapped widget's name, role and state.
  `>ui.tap=text=TEXT` taps it as a finger; `>ui.idle[=MS]` answers once no slide or scroll runs and nothing touches.
  Tests use them through `tools/xiaomuse/bench/watch.py` (`board.ui(text="Sound").tap()`, `board.swipe("back")`),
  never a layout's coordinates. Icon-only controls have names: `quick.<wifi|bluetooth|speaker|brightness|sleep|lock|
  settings|power>` in Quick Settings, `home.volume` for the volume card.
- `>fps` (bench builds): the frame meter since the last `>fps`, then it starts over: `@fps {"frames","fps",
  "worst_gap_ms","frame_ms","max_ms","wait_ms","kpx","large_fps","large_gap_ms","last_large_ms"}` (fps and worst
  gap while things moved, gaps over 100 ms left out; per frame: refresh to last band handed over, the wait for the
  panel in it, thousands of pixels sent; for redraws of half the panel or more after a press, their rate and
  longest gap within a gesture, and press to the last one). For a swipe, read `large_fps` and `last_large_ms`.
  `xm fps` drives the scenes (`tools/xiaomuse/bench/fps.py`: idle face, apps list open and
  close, apps up and down, Settings up and down, Pomodoro, Timer) and prints one line each; Pomodoro is the
  installed app (`xm app apps/pomodoro/pomodoro.c --install`).
- The heartbeat `hb t=…` comes every 5 s (every 60 s while unpaired): link state, then
  `int=free/largest min=… dma=free/largest`.

## Rules

- Never press blind coordinates in automation. A page switch lands on the next frames,
  so a press sent right after it hits the page still showing and can change the
  user's settings. Use named taps (`tap=set.*`) and `page=`. The `board` fixture
  fails any test that changes the user's settings.
- Only one reader on the port at a time: two split the stream between them.
- A press or tap on a sleeping screen is refused: `>wake` first.
- Settings closes 30 s after the last input; the screen sleeps after Settings > Display's timeout.
- Screenshots are LVGL's active screen with its top layer (the passcode keypad, toasts) blended in. They
  don't show the panel's own rotation (MADCTL), a flash on the glass, or anything heard. For those, ask the user.
- The firmware is the Gadgets profile. A board set up from Wi-Fi-only firmware loses its
  pairing and settings on a gadget build's first boot (no proof key: main/app.c), so warn
  the user before flashing such a board; they re-pair with the Muse app.
- Ask the user not to touch the board during `xm hil`: a real touch fails the settings check.
- The board needs a powered USB hub: a laptop port browns it out when the screen and Wi-Fi start together.

## Writing a device test

Add `test_*.py` to `tools/xiaomuse/hil`. The `board` fixture (`conftest.py`) gives:
`send(line)`, `ask(line, regex)`, `expect(regex, timeout)`, `go(page)`, `tap(control)`,
`press(x, y)`, `heartbeat()`, `status()`, `user_settings()`, `screen()`, `shot(name)`.
Wait for an answer the board logs rather than sleeping, where one exists. Tests run in file order; `test_board.py` restarts the
board first.

`test_apps.py`'s `apps` fixture gives a board with Hello installed and no app open, plus
`drag(board, x1, y1, x2, y2)` (a `>press=` drag), `app_status`, `running` and `launcher_open`.

`test_ambient.py`'s `probe` fixture runs `tools/xiaomuse/hil/apps/ambient-probe.c` (build it with `xm app`)
with the screen's timeout at 10 s, put back after. App logs outlive a run and wrap at 4 KB: compare counts
the app logs (its "button N"), not line positions.
