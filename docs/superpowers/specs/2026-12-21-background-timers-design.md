# Background timers: design

Pomodoro, a new Timer and a new Stopwatch keep time after they close, and the charm says when time is up.

## Goals

- Leaving an app never stops its timer. Neither does a dark screen, a nap on battery or a restart.
- Time's up wakes the screen, chimes and shows the standard alert (`muse_charm_alert()`).
- The home screen shows what is running. A tap opens it.
- Very little flash and RAM: both are reserved for Tailscale.

**Not in scope:** apps that run code in the background, alarms at a time of day, several countdowns in one app, and waking
from the planned deep sleep.

## Approaches

| Approach | Trade-off |
|---|---|
| **The firmware keeps the time, installable apps are the screens (chosen)** | One small firmware part serves every app. The App Store delivers the screens. |
| Apps keep running in the background | Each needs up to 2 MB of PSRAM, and only one can run at a time today. |
| Timer and Stopwatch in the firmware | Every charm carries the screens, and Pomodoro still stops when closed. |

## What people see

```
 10:05           * = +      Home, with a timer running. The chip is Wear OS's compact
 Mon Dec 21                 button: 32 dp tall, 48 dp to touch, under Muse.
        (Muse)
 (vol)           (call)
      [ ⏲ 12:34 ]

      Focus done            Time's up. "Stop" ends the sound. "Open" goes to the app.
      Pomodoro
   (     Stop      )
   (     Open      )
```

**Home chip**
- Shows a countdown's time left or a stopwatch's time, once a second. Drawn only while Home is lit.
- With several running: a finished one first, then the countdown ending soonest, then the stopwatch.
- A finished one that nobody answered says "Focus done" until it is opened.
- When the charm is locked, the lock icon has that place and the chip hides.

**Time's up**

| Situation | What happens |
|---|---|
| The app is open | The app shows and sounds it itself, as Pomodoro does today. |
| Anything else is showing, or the screen is dark | The screen wakes, the alert shows, and three notes repeat every 4 s for up to 30 s. |
| Speaker off, or face down | The same, without sound. |
| A call, or Muse listening or speaking | Waits, then shows when that ends. |
| Locked | Only **Stop**. Unlock to open the app. |
| Nobody answers | The screen sleeps as usual, and the home chip says "Focus done". |
| It ended while the charm was off | Shows at the next start. |

Two ending together: the newer alert replaces the older one, whose chip stays on Home.

## The app call (apps API 1.8)

| Call | Meaning |
|---|---|
| `sys_keep(kind, ms, text)` | Keep this app's time after it closes: `KEEP_COUNTDOWN` with the time left, `KEEP_STOPWATCH` with the time so far, or `KEEP_NONE` to stop. `text` is the alert's title, such as "Focus done". |
| `sys_kept()` | The time left (0 once it is over) or the time so far, in ms. `ERR_NOT_FOUND` when nothing is kept. |

- One kept time per installed app, four in all. A fifth gets `ERR_LIMIT`.
- The app saves everything else itself with `state_local_save()`: paused time, laps, the phase.
- Durations, not dates: setting the clock by hand doesn't change a running timer. A restart after that does: the time is
  picked up again from the clock.
- Removing the app, or unpairing the charm, forgets its time.

## Firmware

- **`muse_keep.c/.h`, new:** the four entries in PSRAM and one `esp_timer` for the next end, which also wakes the CPU from
  light sleep on battery. No new task.
- **Restarts:** each start, pause or stop writes one small record to NVS with the UTC time. At boot it is read back once
  the clock is known. This is the only flash write, never one per second.
- **`muse_ui.c`:** `alert_tick()` shows the alert and repeats the notes with `muse_voice_request_note()`.
- **`muse_home.c`:** the chip, a new shared `muse_charm_compact_button()` that Muse's Options button also uses.
- **`muse_apps_sys.c`:** the two calls. Opening from the chip or alert uses `muse_apps_store_open()`, as the launcher does.

## Apps

- **Pomodoro:** hands its phase to the charm on Start, takes it back on Pause, Reset and Skip. Reopened after the end, it
  shows the next phase, which still waits for the person.
- **Timer (new):** 1, 3, 5 and 10 minutes, or a custom time on wheels. Then a ring with the time left, Pause and Cancel. At
  the end, Repeat and Done.
- **Stopwatch (new):** Start, Lap, Stop, Reset. The last laps scroll under the time.
- All three share `charm.h`: the big time with its dim look, the ring, the chime, buttons and time text. The new apps cost
  the firmware nothing.

## Conventions followed

| Guidance | Here |
|---|---|
| [Wear OS ongoing activity](https://developer.android.com/training/wearables/ongoing-activity): a tappable icon at the bottom of the watch face, and "a one-tap way to return to the app" | The home chip |
| [Apple Watch timers](https://support.apple.com/guide/watch/timers-apdf448955b2/watchos): 1, 3, 5 or 10 minutes, a custom time, and Repeat | The Timer app |
| [Apple Watch stopwatch](https://support.apple.com/guide/watch/stopwatch-apd0d5883fca/watchos): "The timing continues even if you switch back to the watch face" | The Stopwatch app |

The length of the ring and the order on Home are this design's own choices.

## Cost

The release build has 6,136 bytes of code room and 9,432 of constants before it takes another 64 KB of PSRAM.

| | Limit | Release | Bench with Tailscale |
|---|---|---|---|
| Code | 4 KB | 2,412 bytes | 2,344 bytes |
| Constants | 1 KB | 240 bytes | 240 bytes |
| Internal RAM | 64 bytes | 16 bytes | 16 bytes |
| PSRAM | | 592 bytes | 592 bytes |
| Signed image and PSRAM code pages | No growth | 0 | 0 |

Measured against `7c12f585`. Release has 3,724 bytes of code room left.

## Steps

1. Kept time, its two app calls and the alert.
2. The home chip.
3. Pomodoro.
4. Timer.
5. Stopwatch.

## Testing

- **Host:** ends in order, replace and stop, limit, app removed, restart with and without a known clock, ended while off, the
  clock set by hand.
- **Screens:** the chip in each state and every app screen, reviewed as reference pictures. `amulet_time_apps flow` works the
  real apps with a finger, each opening starting from only what the app saved and the charm kept.
- **On the charm, with the owner's approval:** close the app, sleep, ring, Open, Stop, restart in the middle, speaker off.
- **With a battery:** ringing out of a nap.
