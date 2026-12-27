# Battery page with charts, and five smaller changes: design

Settings > Battery says how full the battery is, but not where it went. Muse's replies are sometimes too quiet at full volume. Some labels say
what nobody needs to know, and a held pad in Sampler starts a move by accident.

## Goals

- See at a glance how the last 24 hours went, how today compares with other days, and what used the battery.
- Hear Muse in a noisy room without setting anything. Who wants more or less finds a slider in Developer.
- Fewer words on the screen.

## Non-goals

A battery health page, a forecast of the hours left, days before the last seven, power measured for each app (the charm has no sensor for it), and
sending any of this to Muse.

## Similar products

| Product | What it does |
|---|---|
| [Apple Watch](https://support.apple.com/guide/watch/check-battery-health-and-usage-apd24c6cb2dd/watchos) | Percentage, a graph of the recent hours, the last charge |
| iPhone | Percentage, last charge, daily bars with the average, a list of apps with share and time |
| [Wear OS](https://support.google.com/wearos/answer/6303917) | A chart and a list of apps; Google calls the shares estimates |

Apple's rules for [charts](https://developer.apple.com/design/human-interface-guidelines/charts): common types, one style for charts of one kind, the main message in
words, no meaning by color alone, and on a watch no interaction that is needed to understand them.

## Battery page

One list, from top to bottom:

| Part | Shows |
|---|---|
| Now | "59%" large. Under it "Last charged to 65%" and "43 min ago"; while USB doesn't fill it up: what the charger does, such as "Charging slowly to stay cool" or "Not charging" |
| Last 24 hours | A bar for each half hour, 0 to 100 %. Green with a bolt under it while it charged, as in the status bar. No bar where the charm was off |
| Daily Usage | "Less than usual today", "About as usual today" or "More than usual today". Then Today and Average, 7 bars, today's in Primary, a dashed line at the average |
| Used Today | Up to six rows with a name, a time and a share, the largest first, then Other |
| Settings | Battery Saver, Charging, Battery Percentage |

- **Empty at first.** Without a charge seen: only the percentage. Without an earlier day: no Average, no sentence, no line. Nothing used yet: "Nothing yet today."
- The sentence compares today with the average *by this time of day*, else every morning would be "less than usual". It needs three earlier days, and says "About as usual"
  within a fifth.
- No battery: "No battery" and the settings.
- The charts take no taps. Swipes and the 30 s idle close work as in the rest of Settings.
- Usage Details, for power work, moves to Developer and goes back there, with the voltage. "On battery for 5 min", "Fully charged" on an unplugged charm and "Turns the screen off sooner, then Wi-Fi and
  Bluetooth." go. "Works on battery only." stays while USB disables Battery Saver.

## What is kept

A new file, `muse_usage.c`: plain code with a host test. The input task hands it each battery reading (every 2 s awake, every 10 to 20 s asleep) with what goes on at that
moment, so it needs no lock but its own for the page that reads it.

| Data | Size |
|---|---|
| Battery level each half hour for 24 hours, with a mark for charging | 48 B |
| Percent used in each hour of 8 days | 192 B |
| Today's time and weight for 6 apps or states, and the rest together | about 170 B |
| Last charge: percentage and time | 8 B |

- **Used** counts each new low of the percentage since the cable came out, so a reading that goes back and forth counts once. It can pass 100 % in a day, as on an iPhone.
- **Time** is right within seconds. One thing counts at any moment, the first of these that applies: Muse talks or listens; the screen is on: the app, else Home; a recording
  runs: Recorder; music plays: Music; else Asleep. An app left open with the screen off is Asleep, and so is the standby clock.
- **Share** is estimated: each percent that goes is split over what ran since the percent before, by time and typical current. Three numbers from
  measurements with a power meter are enough: 5 mA always, 120 more with the screen on, 55 more with sound. The cable drops what is pending. What went while the charm was off counts for
  the day but for no row.
- **Saved** as one blob with a version, `usage` in the battery's NVS namespace, once each half hour on battery and before a planned restart or power-off. A crash costs half
  an hour at most. 48 saves a day write some 32 KB over the partition's pages: decades of flash life.
- **An owner change** clears it. A factory reset erases the namespace, and its old copies too. Muse can't
  read it: which apps run is the owner's own matter. 1.15.0 ignores it.
- Days and hours are local time, half hours are UTC. Without a set clock nothing is kept. A clock that jumps leaves a gap, never a wrong bar.

## Louder speech

`muse_spk_dsp` already makes speech louder on the ESP-Mosaico. The charm uses it for Muse's replies, by talk and in calls. Music, alarms, chimes and apps stay as they are: the
board says so with a flag of its own, because the Mosaico sends those through it too.

- **Speech Gain**, a slider in Developer like Mic Gain: 0 to 12 dB in steps of 3, heard at once, saved beside Mic Gain when the finger lifts. 0 dB is Muse's voice as
  it is sent. More than 12 would only squeeze it.
- **Measured** with the charm's microphones, playing a reply of Muse's: at volume 100 the amplifier clips above -7 dBFS, 5 dB below the peaks that Muse sends. A plain gain of 9 dB with
  the limiter made speech only 2 dB louder there, and 4 at volume 50.
- So it is the compressor, with a high-pass at 500 Hz and the limiter's ceiling at -5 dBFS. By calculation from the same reply, for the steps 3, 6, 9 and 12: 3, 4, 5 and 5.5 dB louder, quiet words 5, 8,
  9 and 10, at any volume, with no more distortion at 100 than unchained (6 %).
- **Default:** 9 dB.
- The peaks are lower than before, so the peak current is too. The average current rises while Muse speaks. It is still to be measured.

## Bounce

- All 21 levels are open. The furthest level is still kept, so an older Bounce takes the saved game.
- Options gets **Swipe Distance**, "3" of 5 steps. It opens a page with a ball on a row of blocks, the distance in words, and a slider with − and +
  (Wear OS: [3 to 9 steps](https://developer.android.com/design/ui/wear/guides/components/sliders)). After each change the ball rolls as far as a
  quick swipe takes it in the game, by a table that `check.c` compares with the game.
- The middle step is today's distance. The ends are at least 50 % less and more ([Xbox guideline 107](https://learn.microsoft.com/en-us/gaming/accessibility/xbox-accessibility-guidelines/107)).
- It takes a spare byte of the saved game, where 0 is the middle, so saved games go on.

## Sampler

A pad moves after it was held for 2 seconds instead of 0.4. Shorter holds play when the finger lifts, as a tap does. A scroll is no hold.

## Shorter labels

Quick Settings keeps its title when Bluetooth goes off with a phone connected and when Guest Mode starts. Its two answers to a tap that did nothing stay. Tailscale's page loses "Pauses when Wi-Fi sleeps."

## Approaches

| Part | Chosen | Not chosen |
|---|---|---|
| Battery data | A small summary, kept while it runs | Reading it from the history: in PSRAM only, gone at a restart, and off by default. From the SD card: not every charm has one |
| Charts | Bars for both, drawn in one draw callback each, as the switch and slider are | A line for the level (a second style). `lv_chart` (more flash and objects) |
| Shares | Estimated from three typical currents | Time only (long isn't much). A current for each app (nobody would keep it up to date) |
| Louder speech | The compressor and limiter that are there, and a slider in Developer | A plain gain with the limiter (2 dB at most). A higher codec volume (the amplifier clips) |
| Moving a pad | A 2-second hold | A Move Pads button. No moving |
| Swipe distance | Its own page with a preview | A slider in Options. Three words to switch between |

## Limits

At most 12 KB of flash, 2 KB of PSRAM and 100 B of internal RAM. The page opens and scrolls as fast as before (`amulet fps`).

## Milestones

Ordered by worth, small ones first so that the large one rests on a clean base.

| | Milestone | Shown by |
|---|---|---|
| 1 | Shorter labels, and Sampler's 2-second hold | Screens, app flow, the charm |
| 2 | Bounce: all levels, Swipe Distance | `check.c`, `compare.c`, the charm |
| 3 | Louder speech, with Speech Gain in Developer | Recordings before and after, a screen, the owner's ears |
| 4 | Battery data | Host test with made-up days, restarts and clock jumps |
| 5 | Battery page | Screens for each state, device test, `mem`, `size`, `fps` |
