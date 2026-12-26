# Testing the charm

Run only the features affected by a change. Choose them by what a person could
notice. A shared button change may affect several screens in different files.
For example, after changing Wi-Fi entry, run these from the repository root.

```sh
tools/amulet/amulet test-ui wifi
tools/amulet/amulet hil wifi
```

Both commands list choices when called without arguments. Combine names for
related changes, for example `amulet hil display rotation`. The hardware tests
exercise the installed firmware. Start on the unlocked face with no app running.
Leave the charm untouched during the run.

`amulet --wifi hil FEATURE` runs them without the cable. `board`, `charging`, `passcode` and `spectrum` need it and are
skipped: they read the boot, lock the charm, which ends the Wi-Fi session, or take the radio.

## What to check

| Feature | What a person should be able to do |
| --- | --- |
| `wifi` | Type a network name, change your mind and stay on the original Wi-Fi. With the cable: switch to a network that isn't there, and be back on the original with the reason. |
| `sound` | Toggle the speaker, close Quick Settings, reopen it and see the correct icon. Restore the setting. |
| `buttons` | Go back, go Home and turn the screen off with the buttons, from Settings and from Pomodoro. Open the power menu from Quick Settings and close it. Uses a few seconds of its time. |
| `navigation` | Open Quick Settings and Settings over a running Pomodoro and come back to it. Leave the apps and find them where they were. Uses a few seconds of Pomodoro's time. Hold Speaker, Brightness and Wi-Fi in Quick Settings and get their slider or page. Choose what a swipe left and right on Home open, go there and back, and put the choices back. |
| `ota` | Find the installed version. If the other slot has a version, open the switch prompt and cancel. Back should return to System in the list. |
| `display` | Let the screen dim and sleep, then show the standby clock. Wake it with a button at the original brightness. Restores the Standby Clock setting. |
| `rotation` | Turn sideways, lay the charm flat, then lock orientation and turn again. The bench supplies sensor readings. |
| `pomodoro` | Open the installed, paused Pomodoro, cancel a reset and keep the remaining time. Start it, leave, and come back to it from Home. Uses a few seconds of its time. |
| `alarm` | Add an alarm for 7:00, repeat it on Mondays and delete it. Let one ring on a sleeping, muted charm, snooze it with a button, and turn it off. Takes up to two minutes and makes sounds. Needs Alarm installed. Puts the alarms and the speaker back. |
| `recorder` | Record a few seconds, pause, leave, find Talk refused, let the screen sleep, stop with the button, play it and delete it. Needs Recorder installed and a FAT32 card. |
| `bounce` | Open Bounce. While a level plays, hold the right button and swipe up from the bottom edge: neither stops it, and both work as everywhere once it is paused. Quick Settings pauses it. Leave in the middle of a level and go on with it. Needs Bounce installed. Goes on with the game it was left in, or starts one. |
| `calculator` | Work out a sum, leave with a swipe that starts on a key, and find the result on coming back. See its tips, split between two, and go back to the keys. Needs Calculator installed. Leaves it at 0. |
| `doom` | Open Doom, press its buttons, hold the middle one to leave and find the memory it used free again. Needs Doom installed and opened once before. Starts a game, or fires a few shots in the one it was left in. |
| `worldclock` | From the map: add Reykjavik, travel in time, move the map both ways, and remove Reykjavik from the list. Needs World Clock installed, without Reykjavik and with fewer than 8 cities. |
| `sampler` | Play a few pads, stop one with the right button, leave while one plays. Move a pad and put it back. Makes short sounds. Needs Sampler installed. |
| `apps` | Hold an app for its options and go back. Start to move it and change your mind, with a button and with a swipe. Move it and find the new order, then move it back. Pull the list down to close it, but only from its top. Needs two apps installed. |
| `activity` | Open Activity from Apps, see how busy each core is, then go back to Apps. |
| `music` | Play a song from the microSD card, open the volume card, go Home while it plays, come back from the song shown there and pause it. Needs Music installed and a FAT32 card with songs, in folders or not. |
| `spectrum` | Open Spectrum, see a signal, the density and which Wi-Fi and Zigbee channel to use, then go Home and be back on Wi-Fi. Restarts twice. Needs Spectrum installed and a Wi-Fi network in reach. |
| `clawdmeter` | Open Clawdmeter, see real limits or what to do without them, change to the other account and back. Needs Clawdmeter installed. |
| `store` | Open the App Store, read about Pomodoro and go back. Needs Wi-Fi, the internet and published apps. Installs nothing. |
| `charging` | Choose another charging current, restart, and find it kept. Restores the original. |
| `passcode` | Sleep, unlock and check the delay after repeated wrong codes. Restart, then lock and unlock before the screen has slept. Lock the charm in Pomodoro and find it again after unlocking. Requires a charm without a passcode. Only the temporary code is cleared. |
| `guest` | Hold Lock to start Guest Mode. Find Talk, Call and Reset Options refused, also from Pomodoro, then sleep, wake and end it with the passcode. Requires a charm without a passcode. Only the temporary code is cleared. |
| `board` | Restart once and reconnect with the same firmware, network and preferences. |

## Release candidate

Run `amulet test-ui --release` and `amulet hil --release`. Use a charm with
Developer on, Wi-Fi, automatic sleep and Pomodoro installed. Check skips as well
as failures in `~/.cache/amulet/hil/report.xml`. The published image is the same
build with a plain version.

On the actual glass, review changed screens for clipping, readability and
accidental taps. For changed app behavior, use the affected app on a test
profile. Check a full timer phase and its chime when timing or audio changes.
Follow the [update and recovery guide](../OTA.md) separately for a signed update,
first boot, and the physical recovery buttons. Never switch firmware or erase
data just to check a dialog.

Keep failure injection, retries and boundary cases in host tests. Use
`amulet shot OUT.png` for a specific layout problem. Review changed images
before updating individual references with `amulet test-ui --update-goldens wifi`.
