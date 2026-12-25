# Standby clock, charge ring and World Clock: design

For the Waveshare ESP32-S3-Touch-AMOLED-2.16 charm (`sdkconfig.amulet`). It changes the
[always-on dim look](2026-12-18-always-on-design.md) and the charging screen of the
[charging design](2026-12-21-charging-design.md).

## Goals

- A dimmed clock on the charger, readable across a room, that its owner can turn off or keep on battery too.
- No part of it stays on the same pixels for long.
- Plugging in shows the charge level with a short movement.
- An app for the time in other cities, now or at another hour.

## Non-goals

A red night look, a choice of clock faces, sunrise and sunset, alarms, reordering cities, a new display driver.

## Standby clock

Similar: [Nightstand](https://support.apple.com/guide/watch/apd2ddfd4c10/watchos) on Apple Watch shows time, date and charge on the
charger. Pixel Watch shows the [time, date and charge](https://support.google.com/googlepixelwatch/answer/12742648).

**Settings > Display > Standby Clock:** Off, While Charging (default), Always. Always says "Uses much more battery." The page takes the place
of Sleep When Charged on this charm, which held the screen only from a full charge on. Boards without the dim state keep that setting.

| At the screen's timeout | Shows |
|---|---|
| Battery Saver on | Dark |
| An app that asked for a dim look (`sys_ambient`) | The app's own |
| An app that keeps the screen awake, Screen Timeout "Never", or Standby Clock applies | The standby clock |
| Anything else, or a time that isn't known yet | Dark |

"Never" and an app that keeps the screen awake show the clock with a time that isn't known too, as before: without its digits. Unplugging ends
While Charging: the screen goes dark. The middle button on Home turns the screen off on the charger too, and it stays off.

**Look:** the time in light digits of 128 px on one line, the date and the battery's level under it, with a bolt while it charges.
No seconds. It replaces the dimmed Home screen, whose face stayed lit. 12 and 24 hours, as set.

**OLED:** Android's clock guide sets [5 % of the pixels as the most to light, and says to move the
clock](https://android.googlesource.com/platform/frameworks/base/+show/ac51da9c4eea/packages/SystemUI/docs/clock-plugins.md). The clock moves once
a minute through all the room it has, back and forth in straight lines, with a period of 83 minutes across and 521 down, the periods that Android's
always-on display uses. The place follows from the minute, so it needs no state and doesn't start over. An app's dim look
moves the same way, up to 12 px each way: more could cut off what it shows near an edge.

**Lock:** dimming counts as the screen turning off, as before: "After 5 Min" starts there. The clock shows nothing private.

**Limits:** 32 KB of flash for the digits, no new task, no internal RAM beyond LVGL's objects (in PSRAM).

| Approach | Trade-off |
|---|---|
| **One line, date below (chosen)** | Leaves the most room to move |
| Stacked digits | Larger, but lights more and moves less |
| A charge ring around the time | A ring near the edge has nowhere to move |

## Charge ring

The charging screen's ring fills from empty to the level in 0.9 s, slower at the end. The number doesn't change, so each frame draws only the piece of
the ring that was added. The screen closes after 3 s or a tap, as before.

## Faster lists

While a list scrolls, only a few rows are new. `muse_charm_scroll.c` keeps the list in a picture in PSRAM, draws the rows that come into view and
sends the picture straight to the panel, as slides do. LVGL draws the top bar and the scroll indicator, and everything when something covers the
list or there is no memory. The picture takes up to 350 KB, and only during a scroll.

| `amulet fps` | Before | After |
|---|---|---|
| Settings | 31 fps | 37 |
| An app's list | 30 | 31.5 |
| Apps, which has a picture of its own | 36 | 36 |

About 20 of a frame's 25 ms were then the panel's: 360 x 422 pixels at 40 MHz on four lines take 15 ms at best. Developer > Fast Screen Updates, on by
default, sends at 80 MHz: Settings scrolls at 51 fps, an app's list at 43, Apps at 37. The CO5300's
[datasheet](https://files.waveshare.com/wiki/common/Co5300_Datasheet.pdf) allows 50 MHz (6.4), and the chip divides its 80 MHz clock by whole numbers, so
there is nothing between 40 and 80. A panel that can't keep up shows wrong pixels: then the switch goes off. The clock runs only while something is sent.

A list is 216 dp wide, which leaves Wear's side margins of 5.2 %. It was 180 to fit the pieces LVGL draws in, which no longer matters while it scrolls.
The wider one costs 3 to 4 fps at 80 MHz (Settings 46, an app's list 39), and more text fits: a name in Music gets 36 dp more.

Tried and left out:

| Change | Measured |
|---|---|
| Fill the background only where no row covers it | 1 fps |
| Draw only a button's round ends through LVGL's corner mask | Slower |
| Draw the scroll indicator's thumb without a widget | No gain |
| Refresh a new page's styles once instead of after each property | Slower: 64 ms for 56 |

A page's first frame comes 220 to 240 ms after the finger goes down: about 45 ms to build it, 42 to lay it out and 22 to draw it.

## World Clock

Similar: Apple Watch's [World Clock](https://support.apple.com/guide/watch/apd06093d4ae/watchos) has a list of cities, and a page for each.
Samsung's has the cities' times too. Neither listed way to look at another hour, which is what planning a call needs.

| Screen | Shows | Next step |
|---|---|---|
| First run | "See the time in other cities." | Add City |
| Cities | Here, then up to 8 cities, west to east: name, time and hours from here, and the weekday where it differs. By day (6:00 to 18:00) a row is lighter | Tap a city; Add City while there are fewer than 8 |
| A city | Its name, date and large time with a sun or a moon, the time here, and a bar to drag up to 12 hours each way in steps of 15 minutes | Now, Remove |
| Add City | Regions, then a region's cities, without those already there | Tap one: back to the list |
| No time or time zone yet | "The time isn't set yet. See Settings, Date & Time." | None; it goes on once both are known |

Left button or a swipe right: back. Right button: Add City on the list, Now on a city's page. Remove asks nothing: adding a city again takes
three taps. The app draws once a minute and otherwise nothing.

**App API:** `sys_zone()` gives a zone's IANA name by its number, and `sys_zone_offset()` its minutes from UTC at a moment, or the charm's own. The
firmware's table and rules (`muse_tz.c`) serve both, so apps carry no table and daylight saving is right for the hour that is
asked for. The app saves a hash of each name, since a number may change with a new table.

| Approach | Trade-off |
|---|---|
| **Two calls to the firmware's table (chosen)** | One table to keep right. Needs new firmware |
| A table in the app | Runs on older firmware for all but the time here, but two tables can disagree |

**Limits:** 16 KB for the app, 2 KB of firmware.

## Testing

- Host: the dim rule, the clock's movement over a day (on the screen, 5 % lit at most, no pixel lit over a quarter of the time), and the zone calls
  across a daylight saving change.
- Screens: each state above, looked at.
- Charm: `hil display passcode navigation activity store worldclock` and `mem`. At least 40 KB of internal RAM and
  512 KB of the slot stay free.
