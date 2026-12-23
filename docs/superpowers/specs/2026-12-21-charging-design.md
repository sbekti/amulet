# Charging and Battery Saver: design

Settings > Battery on the Waveshare ESP32-S3-Touch-AMOLED-2.16 charm gains a charging current, a charging status,
Battery Protection and Battery Saver. The firmware has never configured the charger: it runs at the AXP2101's power-on
default, which the [datasheet](https://whycan.com/files/members/7106/AXP2101_Datasheet_V1.4.pdf) gives as 300 mA,
stopping at 125 mA. The first charm tested read 200 mA and 125 mA.

## Goals

- Charge LiPo cells of 400 and 900 mAh, rated for up to 1C, at a current the owner chooses.
- Never apply one cell's higher current to another cell.
- Show every battery state in the top bar and in Settings.
- Stretch the last 15% of a charge.
- Cost little: flash and RAM are reserved for Tailscale.

## Non-goals

Deep sleep in Battery Saver, a time-until-full estimate, battery health, scheduled charging, and charging
settings on other boards. Background timers have their own design.

## Failures to avoid

- A cell charged above its rating after a swap, a restart or a failed register write.
- The owner's brightness or screen timeout changed by Battery Saver after it ends.
- An alert or charging screen over a call, a voice turn or a pairing prompt.

## Constraints

- The AXP2101 can't measure charge current, and can't tell which cell is fitted.
- The 10K thermistor on its TS pin (RP4) is on the board, not on the cell.
- Charge current (REG 62) is 25 mA steps to 200 mA, then 100 mA steps to 1000 mA. It is a linear charger: at 900 mA
  from 5 V into a 3.7 V cell, about 1.2 W becomes heat.
- Its registers survive an ESP32 restart and a soft power-off. The datasheet resets REG 61 to 64's values on the chip's
  own power-on reset, which needs both battery and USB gone. Checked on a charm without a battery: 100 mA was 200 mA
  again after USB was unplugged for 35 s.

## Approaches

| Where the current is kept | Trade-off |
|---|---|
| **In the charger's register (chosen)** | Forgotten exactly when a cell could have been swapped. Nothing to store. A fully drained cell also resets it, which only makes the next charge slower. |
| In NVS | Survives everything, including a swap: 900 mA would reach a 400 mAh cell at 2.25C. |
| A battery size setting | The same swap problem, and only the listed sizes. |

## Settings

```
Battery                          Charging
 Charging                         Battery Protection       (switch)
 Battery            80%  4.05 V    Stops at about 90% so the battery lasts longer.
 Battery Saver         (switch)   Maximum Current
 Charging        Up to 200 mA >    ( ) 100 mA   (o) 200 mA
 Battery Percentage    (switch)    ( ) 300 mA   ( ) 400 mA
 Usage Details                >    Don't exceed your battery's capacity: up to 400 mA for 400 mAh.
```

Each choice is its own row. 500, 700 and 900 mA are added once a 900 mAh cell has passed a heat test. They ask first:
"Charge at 900 mA?", "Only for batteries of 900 mAh or more.", **Use 900 mA**, Cancel.

## Charging current

- Defaults: 200 mA, 50 mA pre-charge, 25 mA stop, 4.2 V. 200 mA is 0.5C for 400 mAh and 0.22C for 900 mAh.
  [Battery University](https://batteryuniversity.com/article/bu-409-charging-lithium-ion) advises 0.5C to 1C, and a
  stop at 3 to 5% of capacity.
- The 25 mA stop value marks a configured charger. It is written last. At boot, a different stop value means the charger
  was reset, so every default is written again. A write that failed partway leaves the marker missing and is retried at
  the next boot.
- A cell fitted or removed while USB is connected keeps the chip powered. A change in battery presence between two
  readings also restores 200 mA. The first reading after a restart is not a change.
- Not covered: a battery swapped while the charm is off but on USB. The charger keeps its power and the old current.
  Up to 400 mA that is safe for both planned batteries. It must be solved before higher currents are offered.
- Until the firmware configures a reset charger, it runs at its own default, 300 mA or 0.75C for 400 mAh.
- One boot log line gives the current, stop current and voltage read back, and whether the charger had been reset.
- The board offers the setting through optional `muse_board_t` functions. Settings hides the page without them.

## Status

`muse_power_t` carries the charger's state from registers the driver already reads.

| Charger | Settings | Top bar battery |
|---|---|---|
| Trickle, pre-charge or constant current | Charging | Green, bolt |
| The same, slowed by the chip's temperature | Charging slowly to stay cool | Green, bolt |
| Constant voltage | Almost full | Green, bolt |
| Done | Fully charged | Green |
| Done, with Battery Protection | Charged to about 90% | Green |
| On USB, not charging | Not charging | White |
| On battery | As before | White, red at 20% or less |
| On battery, Battery Saver on | As before | Yellow |
| No battery | As before | A plug instead |

The top bar keeps its drawn battery, because it fills to the exact level. As on
[iOS](https://www.macrumors.com/2022/09/20/apple-ios-16-1-beta-2-battery-charge-level/), the percentage is inside it, with
the bolt. It has one width in every state: "100" and the bolt fit. The colours follow
[Android 16](https://www.androidauthority.com/android-16-new-battery-icon-3534047). Battery Percentage is on by default
and saved in NVS. From the right: the battery, Wi-Fi, Bluetooth, Tailscale, Muse unreachable, the speaker muted (not on
Home, whose Speaker button shows it). Icons that don't fit beside the clock go on in a second row right under the first.

## Battery Protection

A switch, off by default, that charges to 4.1 V instead of 4.2 V: about 90% of the capacity, for roughly
[twice the charge cycles](https://batteryuniversity.com/article/bu-808-how-to-prolong-lithium-based-batteries). It suits
any cell, so it is saved in NVS and applied at boot. Reset Preferences turns it off.

## Battery Saver

- On by its switch, by its button in Quick Settings, or at 15% on battery. Off when USB is connected.
- Turned off below 15%, it stays off until the next charge.
- Unavailable on USB. The Quick Settings button is dimmed and answers "Works on battery only".
- While on: the screen times out after 10 s at most, and the always-on dim look is replaced by a dark screen. These are
  limits applied where the settings are read, so nothing is saved over. The brightness stays: the pages are mostly black,
  and half of it saved nothing measurable.
- While on: Wi-Fi turns off 10 s after the screen, not after a minute (Settings > Developer > Deep Sleep After). Until then
  it draws about 50 mA more, and rejoining as the screen wakes costs about as much as 15 s of that.
- Bluetooth turns off with Wi-Fi in every nap, and on again as the screen wakes. It is most of what a nap draws (8.2 mA
  with it, 3.1 without), because its clock is the main crystal. Meanwhile the phone can't reach the charm. Stay On While
  Asleep (Settings > Bluetooth, off by default) and Keep Unlocked Near iPhone keep it on, but not in Battery Saver. Only
  the controller stops: a full restart of the stack would need its 30 KB block of internal RAM again, and leave our NimBLE
  timers pointing at freed memory. A Bluetooth update keeps it on.
- Talk from such a nap records until the Muse app is ready again, 8 s at most, and then goes live. Later than that it
  is saved for the phone, which got no answer in the one test of it.
- While on: the microphone's and speaker's chips turn off after 3 s without use, which saves 53 mA with the screen on. They
  take 0.2 s to come back, less than the 0.25 s that tells a held Talk from a tap. A tap sound starts that much later.
- Not kept across a restart. At or below 15% it comes back on by itself.

## Alert

`muse_charm_alert()` is the charm's standard alert, as Wear's AlertDialog: a title, a detail, a button that closes it and
an optional second one. It uses the same list, header and buttons as Settings' questions, so every dialog looks alike. It
covers apps and the lock screen, so it must show nothing private. A new alert replaces the one showing. It waits for a
voice turn, a call, a card or the video view to end, and closes when one starts or the screen turns off.

Battery Saver uses it first, once per discharge: "Battery Low", "15% left. Battery Saver is on.", **OK**, **Turn Off
Saver**. It wakes the screen, and closes with it.

## Charging screen

Connecting USB shows a large percentage, a level ring and the status for 3 s, or until a tap. It uses the alert's layer
and rules, but never waits: if something else has the screen, it isn't shown. It needs a battery. It is the first
feature to drop if flash runs short.

## Limits

At most 5 KB of code, 3 KB of constants (one new icon) and 64 bytes of static internal RAM, in all four profiles:
release and bench, each with and without Tailscale. The signed image and the PSRAM pages reserved for code don't grow.
No new task or library.

## Testing

- Host: the driver against the fake register file, including resets, swaps and failed writes; Battery Saver's rules.
- Simulator: every status, top bar state, alert and page.
- Charm, on USB alone: the chip's own defaults, a chosen current kept across a restart, and 200 mA again after USB is
  unplugged.
- Charm, with a cell: a supervised first charge at 100 mA, then 200 and 400 mA; the stop at full; a swap; Battery Saver.
  500 to 900 mA only on the 900 mAh cell, with the case temperature measured.

## Left to the builder

The alert's layout within Wear's proportions, the ring's size, and the exact glyph for the Quick Settings button.
