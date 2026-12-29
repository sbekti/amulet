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

A choice of clock faces, sunrise and sunset, alarms, reordering cities, a new display driver.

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

**Look:** the time in tall, narrow digits of medium weight on one line, about three quarters of the screen wide. Under it the date and the battery: an
outline filled to its level, which lights fewer pixels, a bolt while it charges, and the number only below 20 %. It has no "%", as in the top bar. An
alarm that rings within 24 hours has a line of its own: beside the date it would leave the clock no room to move.
No seconds. It replaces the dimmed Home screen, whose face stayed lit. 12 and 24 hours, as set.

**Brightness:** its own, in nine steps from 2 to 100 %, 10 at first. A dark room needs less than the screen's own 10 % minimum, and a lit one more. The
steps grow, to look alike. Settings can't show the clock, so the screen itself takes a new step for 1.5 s.

**Red at Night,** on at first: from 10 PM to 7 AM all of it is `0xff0000`. StandBy on iPhone and Night Mode on Apple Watch Ultra turn red in the dark too, by
a light sensor, which the charm doesn't have. The eye's rods, which see in the dark, hardly notice
[light beyond 640 nm](https://webvision.med.utah.edu/?p=163), so the red has no green or blue, unlike iOS's own (`0xff453a`). At the same
brightness it is about a third darker than the gray.

**OLED:** at most 11 % of the pixels are lit. Wear OS allows [15 % on an always-on
screen](https://developer.android.com/docs/quality-guidelines/wear-app-quality). Android's clock guide aims for [5 %, and says to move the
clock](https://android.googlesource.com/platform/frameworks/base/+show/ac51da9c4eea/packages/SystemUI/docs/clock-plugins.md), but digits that thin were hard
to read in bed. The clock moves once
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

## The top bar's bolt

While it charges, the green battery has a yellow bolt with a black outline of 2 px. Yellow alone has a contrast of 1.4 to 1 on the green.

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

The picture to match is World Clock on the iPad: a map with the day's edge, and each city's name and time on it. That map is 1,540 px wide, so the
charm shows half the world at a time and the map goes around. Similar: Apple Watch's
[World Clock](https://support.apple.com/guide/watch/apd06093d4ae/watchos), a list; Garmin's
[map faces](https://forums.garmin.com/developer/connect-iq/f/showcase/437349/natural-earth---realtime-solar-world-face).

| Screen | Shows | Next step |
|---|---|---|
| First run | "See the time in other cities." | Add City, then the map at that city |
| Map | Land and sea, light by day; the day's edge; a line an hour; each city's dot, name and time, the charm's own in white; a bar to travel 12 hours each way in steps of 15 minutes, with "Now" or "Here at 13:45" under it | Drag: moves the map, without an end. Tap a city. List, or at the top right Add, which is Now while the time is another |
| Cities | The charm's own, then up to 8, west to east: name, time, hours from here, and the weekday where it differs. Each row has its sky: day, sunrise or sunset, night with stars | Tap a city; Add City while there are fewer than 8 |
| A city | Its name, date and large time with a sun or a moon, the time here, and the bar | Now, Remove |
| Add City | Regions, then a region's cities, without those already there | Tap one: back to where Add City was. The map shows the new city |
| No time or time zone yet | "The time isn't set yet. See Settings, Date & Time." | None; it goes on once both are known |

- **Buttons:** left goes back. Right goes back to now after traveling in time, else to the list, and there to Add City.
- **What a gesture does, a button does too:** a swipe up on the map is the list. On the map a swipe right moves it, and goes back from the left edge, as Wear's
  [edge swipe](https://developer.android.com/training/wearables/compose/navigation) does.
- **Days:** a time has its weekday where that isn't the day here at the chosen time: "03:45 Fri". The time here has it where it isn't today:
  "Here at 21:45 Wed". "Tomorrow" would leave open which day it follows once the time is another.
- **Now is five steps wide on the bar,** the others one, so a finger finds it again.
- **List and Add are at the map's top corners,** as Edit and + are on the iPad. Beside the bar, + would read as "more", as on the brightness slider.
- Remove asks nothing: adding a city again takes three taps.
- UTC has no place, nor has the charm's own zone when only the phone knows it. They are in the list alone.
- The app draws once a minute and otherwise nothing.

### Drawing the map

No picture of it is kept. The land is 22 KB of runs ("120 px sea, 34 px land"), which `ui_plot_runs` draws straight into LVGL's buffer, each pixel once.
Night comes from a trick of [sunclock](https://github.com/memarc/sunclock): the lit width of a row changes only with the date, and through the hours
its middle moves. So the app works out 392 widths a day, and `ui_plot_light` gets them with where noon is. The firmware draws the day's edge as it
goes, smooth, from how far it moves between two rows.

| On the charm, frames a second | Moving the map | Traveling in time |
|---|---|---|
| Night worked out in the app, edge and hour lines as LVGL's | 14 | 5 |
| **Runs with a light (chosen)** | 29 | 22, a step at a time |

The edge as LVGL's line took 33 ms of a 67 ms frame, and night in the app 136 ms a step. Now the map takes 14 ms to paint, and a plain fill of its size 9.
A picture would have taken 376 KB, and filling coastlines as polygons means 5,000 points for each frame.

`apps/worldclock/map.py` makes the runs from [Natural Earth](https://www.naturalearthdata.com)'s 1:110m land (public domain), and the cities' places from the time zone
database.

**App API:** `sys_zone()` gives a zone's IANA name by its number, and `sys_zone_offset()` its minutes from UTC at a moment, or the charm's own. The
firmware's table and rules (`muse_tz.c`) serve both, so apps carry no table and daylight saving is right for the hour that is
asked for. The app saves a hash of each name, since a number may change with a new table.

| Approach | Trade-off |
|---|---|
| **Two calls to the firmware's table (chosen)** | One table to keep right. Needs new firmware |
| A table in the app | Runs on older firmware for all but the time here, but two tables can disagree |

`sys_zone(-1)` names the charm's own zone, for its place on the map.

**Limits:** 64 KB for the app, 256 KB of memory while it runs, 4 KB of firmware.

## Testing

- Host: the dim rule, the clock's movement over a day (on the screen, 15 % lit at most, no pixel lit over half of the time, 40 px of room), and the zone calls
  across a daylight saving change.
- Screens: each state above, looked at.
- Charm: `hil display passcode navigation activity store worldclock` and `mem`. At least 40 KB of internal RAM and
  512 KB of the slot stay free.
