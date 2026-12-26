# Alarm: design

An app that sets alarms, and a charm that rings them: from sleep, over any screen, and with its speaker off.

## Goals

- It looks and works like the alarms on a watch or phone.
- An alarm that is set rings, unless the charm has no power. The charm says so before that happens.
- Waiting for an alarm costs no measurable battery, and one that nobody answers costs little.

**Left out:** labels (apps have no keyboard), a choice of sounds or snooze lengths, alarms set by Muse, ringing from Power Off.

## What similar apps do

| | Taken from it |
|---|---|
| [Apple Watch](https://support.apple.com/guide/watch/alarms-apd27ce65478/5/watchos) | A list, each alarm with a switch. A tap on one changes its time and repeat |
| [Google Clock](https://support.google.com/clock/answer/2840926?hl=en) | Tap the days it repeats on. Snooze is 10 minutes |
| [Wear OS](https://developer.android.com/reference/kotlin/androidx/wear/compose/material3/TimePicker.composable) | The time on wheels, with AM and PM as a third one |

## Screens

| Screen | Shows | Right button |
|---|---|---|
| Alarm | Each alarm's time, its days under it, and a switch. Then Add Alarm, while there are fewer than 8. None yet: only Add Alarm | Add Alarm |
| Time | Hour and minute wheels, AM and PM on a 12-hour clock, and a check | The check |
| An alarm | Its time and its repeat, each a button, and Delete | None |
| Repeat | Monday to Sunday, each with a switch | None |

- Add Alarm opens Time at 7:00 AM. The check saves the alarm, on and without days, and shows it, so that the next step is Repeat.
- Days read Once, Weekdays, Weekends, Every Day, or "Mon, Wed".
- A new time or day turns the alarm on. The list is in order of time.
- Back goes one screen up. Time without the check changes nothing. Delete doesn't ask: an alarm is quickly set again.

## Ringing

The charm's alert, over everything and the lock too: **Alarm**, the alarm's time, **Snooze** and **Stop**.

| What happens | Then |
|---|---|
| Snooze, any side button, or a swipe right | It rings again 10 minutes from now, and has three tries again |
| Stop | It's over until its next day. An alarm that rings once is off |
| Nobody answers for a minute | The screen sleeps as usual. It rings again 10 and 20 minutes after the first time, then gives up |
| It gave up | Home's chip says "Alarm" until the app is opened or another alarm rings |
| Snoozed | Home's chip counts down to it. A tap opens the app. Turning that alarm off there, or deleting it, ends the snooze |
| Another alarm comes while one is snoozed | It rings and takes the snoozed one's place |
| A call, a voice turn, a pairing card or the keypad shows | It waits for the end, as a timer does, and wakes the screen for it every 30 s |
| Doom runs | Doom saves and closes, as for a timer |
| Restart, or Spectrum, which has no sound of its own | It rings after that, if it is less than 30 minutes late. Later, Home's chip says "Alarm" |
| Powered off or out of battery | It can't ring: the clock chip's alarm goes only to the ESP32 (GPIO13), and the power chip turns on only by its button or USB |

- **Sound:** Time's Up's notes every 4 s, from 30 % to 70 % volume over the first 30 s, whatever the volume, Speaker and Flip to Mute say. 70 % because
  a song at 100 % drew 814 mA, twice what this battery is made for.
- **Warnings:** if the next alarm is less than a day away, the power menu says "Your 7:00 AM alarm won't ring while it's off", and the alerts at 15 % and
  10 % add "Your 7:00 AM alarm needs power."
- **Daylight saving:** the alarm follows it if a city is chosen in Date & Time and the phone last agreed with it. With only the phone's zone the charm knows no
  rule, so on that one morning it can be an hour off until the phone connects.

## Who keeps what

The firmware keeps the alarms, all of them, off ones too, and the app only shows and changes them. A closed app can't set its next alarm, and two copies
could disagree.

**`muse_keep.c`** gets a third kind beside countdown and stopwatch, `MUSE_KEEP_ALARM`, so the wake-up, the restart, the removed app and the new owner
stay in one place. Its record grows by:

| Field | Meaning |
|---|---|
| `alarms[8]` | Minute of the day, days (bit 0 is Monday; none: once), on |
| `from` | UTC: everything before it is dealt with. An edit sets it to now |
| `again` | UTC: the snooze or the next try; 0: none |
| `rang`, `tries` | The minute that rang last, and how often nobody answered |

- **Alarms are kept in UTC**, never in the time since the start as countdowns are, so they can be read and saved while the clock isn't known.
- One pure function finds the first alarm after `from`, by the local time of each day. A time that daylight saving skips rings as much later.
- What the timer waits for is the earlier of that and `again`, worked out from these fields and never saved. The timer looks again when anything
  changes, and when the clock or the zone does: `muse_keep_clock_changed()` only starts it, since the clock is set by tasks that mustn't wait for a flash write.
- Because it starts at `from`, a clock corrected forward by a minute can't jump over an alarm, and one corrected back can't ring it twice. A `from` more than an
  hour ahead comes from a wrong date and becomes now.
- `muse_keep_due()` notes the ring at once and sets `again`, so a crash or a lost alert only costs that ring. An alarm that rings once is off when it ends: stopped,
  given up or replaced by another.
- An alarm that is due but not yet shown wakes the charm again every 30 s.
- `muse_keep_first()` gives Home a snoozed alarm as a countdown and one that gave up as over, so Home's code stays as it is.
- Records of 1.13 are shorter and still load. 1.13 drops the longer ones after a downgrade.

**App API 1.16:** `sys_alarms(list)` replaces the app's alarms, `sys_alarms_kept(list)` reads them. An alarm is one `int32_t`: minute, days << 16, on << 24.
The app reads them before each change, since the firmware turns some off. The four apps that may keep time stay four: Timer, Stopwatch, Pomodoro and Alarm.

**Sound:** `muse_audio.c` holds the alarm's volume while its notes play. It goes before the owner's wherever that is applied, so opening the codec again or a slider
can't undo it, and mute doesn't count.

**Shared:** Timer's wheels move to `charm.h` for both apps, and Settings' time text ("7:00 AM") moves beside the clock for Settings, the alert and the warnings.

## Approaches

| Approach | Trade-off |
|---|---|
| **The firmware keeps the schedule in `muse_keep.c` (chosen)** | One wake-up for all. The record grows |
| The app sets only its next alarm, as a countdown | No new call, but a repeating alarm stops after the first ring, and daylight saving shifts it by an hour |
| The charm opens the app to ring | The app could plan the next one, but it needs up to 768 KB free, and can't open over a lock |
| A module of its own for alarms | Cleaner alone, but repeats the timer, saving and removal |

## Limits

4 KB of flash, 64 bytes of internal RAM, 20 KB for the app. Waiting: no difference in sleep current. An unanswered alarm: three times a minute with the
screen on, about 6.5 mAh or 1.6 %, and the speaker.

## Tests

- **Host:** the next time over days, weeks, both changes of daylight saving and a new zone; the clock corrected both ways; snooze, stop, three tries, giving up; two
  alarms close together; late after a restart; a record of 1.13; the app removed.
- **Screens:** every state of the app and the alert, on 12 and 24 hours.
- **On the charm:** rings out of deep sleep, with the speaker off; snooze by button; stop; still set after a restart; the owner's alarms put back.
