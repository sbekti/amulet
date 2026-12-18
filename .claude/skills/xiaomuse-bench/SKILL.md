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
| `xm deploy` | build the dev profile, then flash it (verified, boot checked) |
| `xm hil [PYTEST ARGS]` | the device tests in `tools/xiaomuse/hil`, e.g. `xm hil -k sleep`; report, logs and shots in `~/.cache/xiaomuse/hil` |
| `xm console '>WORD'` | one console line and the board's answer |
| `xm log [SECS]`, `xm heap` | the log for a while; the next heartbeat |
| `xm shot OUT.png` | the screen as LVGL drew it |

Each `xm` call costs a few seconds (rsync and SSH). A flow of more than one or two
steps belongs in a test under `tools/xiaomuse/hil`, which runs in one SSH session.

## Console words (dev builds only)

Lines starting with `>` are commands; a single character is a key hook (`p`: a
screenshot as base64 lines). Read `esp32/components/muse/muse_input.c` for the rest.

- `>status`: one `@status {...}` JSON line: Wi-Fi, link, volume, speaker, mic gain, brightness, sleep.
- `>wake` / `>wake?`: the screen on / `screen awake|asleep|dark`.
- `>restart`: a planned restart; the port stays open through it.
- `>page=settings`: Settings home. It counts as input for the menu's 30 s close.
- `>ui.settings=PAGE`: a Settings page (wifi, sound, display, battery, about, ...). It doesn't count as input.
- `>ui=face`: back to the face.
- `>tap=set.NAME`: a named control on the open page, such as `set.back`, `set.rot.2`, `set.rot.confirm`.
- `>press=X,Y[,X2,Y2,MS]`: a touch on Muse's own screen, in LVGL coordinates. `>touch=` is a phone app's stream, not the screen.
- `>key=aux`: BOOT. On a sleeping screen it only wakes it. `>key=talk[,MS]` starts a voice turn: don't use it to wake.
- The heartbeat `hb t=…` comes every 5 s: link state, then `int=free/largest min=… dma=free/largest`.

## Rules

- Never press blind coordinates in automation. A page switch lands on the next frames,
  so a press sent right after it hits the page still showing and can change the
  user's settings. Use named taps (`tap=set.*`) and `page=`. The `board` fixture
  fails any test that changes the user's settings.
- Only one reader on the port at a time: two split the stream between them.
- A press or tap on a sleeping screen is refused: `>wake` first.
- Settings closes 30 s after the last input; the screen sleeps after Settings > Display's timeout.
- Screenshots are LVGL's frame. They don't show the panel's own rotation (MADCTL), a
  flash on the glass, or anything heard. For those, ask the user.
- The board needs a powered USB hub: a laptop port browns it out when the screen and Wi-Fi start together.

## Writing a device test

Add `test_*.py` to `tools/xiaomuse/hil`. The `board` fixture (`conftest.py`) gives:
`send(line)`, `ask(line, regex)`, `expect(regex, timeout)`, `heartbeat()`, `status()`,
`user_settings()`, `screen()`, `shot(name)`. Wait for an answer the board logs rather
than sleeping, where one exists. Tests run in file order; `test_board.py` restarts the
board first.
