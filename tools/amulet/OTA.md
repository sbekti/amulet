# Amulet firmware

This flow targets the Waveshare S3 AMOLED 2.16 with the 16 MiB Muse partition table. Open **Settings → System → Software Update** on Wi-Fi. Check first, then choose **Download & Install**. Connect USB or charge to 30% before installing.

Checks read the image description and close the connection. Installation checks the version, size, board and ELF identity again. ESP-IDF verifies the signature in the inactive slot before activation. A failed download can erase the previous version, but the running version stays bootable.

A new version starts as a trial. It confirms itself once settings load, input starts and the first frame reaches the display, with no network needed. If the charm resets before that, the bootloader returns to the version before it. A confirmed version stays selected across restarts.

## A stable slot and a development slot

`tools/amulet/amulet protect ota_1` (or `ota_0`) names the slot with the version to keep, for every worktree. `amulet flash` and
`amulet --wifi ota` install only into the other slot. That version boots as a trial: if the charm restarts before it has
confirmed itself, the bootloader goes back to the stable one. `amulet stable` goes back over USB at any time, and so
does Switch to Stable in Software Update.

Both slots share settings, pairing and apps. Only these tools know the name: Software Update and a Bluetooth update write the slot
that isn't running. From a development version they replace the stable one. From the stable version they write the other slot: name
that one afterwards.

## Amulet 1.22.1

**One tap wakes the charm.** With the screen off on battery, about one tap in four did nothing, and the charm needed another.

**The app menu is faster.** It scrolls at 54 frames a second instead of 38, as smoothly as Settings, and opens a little sooner.

Pairing, settings and installed apps stay.

## Amulet 1.22.0

**The phone reaches the charm while it sleeps.** Bluetooth now stays on with the screen off. Before, it turned off with Wi-Fi after a minute, which is Battery
Saver's job.

**Wi-Fi can stay on too.** Turn on **Stay On While Asleep** in Settings > Wi-Fi. By default Wi-Fi still turns off a minute after the screen, because it is the
largest drain: with the screen off, a 400 mAh battery lasts about 10 hours with Wi-Fi on, 50 with Bluetooth only, and 130 with both off.

- To turn Bluetooth off while the charm sleeps, as before, use the same switch in Settings > Bluetooth. If you changed it before, your choice stays.
- Battery Saver turns both off 10 seconds after the screen, whatever the switches say.
- Deep Sleep After is gone from Developer. Deep Sleep Now is still there.
- A charm whose Screen Timeout was never changed now turns its screen off after 30 seconds, not 2 minutes.

Also: the battery's voltage no longer jumps for a moment, and Muse's captions show ℃ and ℉.

Pairing, settings and installed apps stay.

## Amulet 1.21.0

**Quick Settings has a flashlight.** It starts white at 50 %. A tap changes the brightness, and the right button goes to red, for eyes that are used to the
dark, then SOS. It turns itself off after 2 minutes, SOS after 10. SOS only flashes: it calls nobody. The flashlight replaces Sleep: the middle button turns
the screen off from Home.

**You can read Standby Clock from bed.** Its digits are larger and heavier, and it shows an alarm that rings within 24 hours.

**Level is a new app.** Lay the charm down or stand it on an edge: the screen turns green when it is level. Get it in the App Store after this update.
If it is off on a level table, calibrate the sensor in Settings > Display > Gestures.

Also:

- A timer that can't be saved no longer starts. A restart would have lost it.
- Removing Music stops its song, and Recorder leaves the music alone when it can't record.
- For a snoozed alarm, the charm shows when it rings again, not when it first rang.
- Quick Settings has its buttons in groups: connections and sound, then screen, battery and lock, then tools.

Update Spectrum, Music and World Clock in the App Store too. Spectrum's scale comes back after something loud, and Spectrum and Music draw less for the
same picture.

For people who make apps: API 1.18 adds the device `tilt`, up to 60 frames a second, and `sys_keep_awake(2)`, which keeps the screen fully lit. See
`esp32/components/muse_apps/sdk/api/README.md`.

Pairing, settings and installed apps stay.

## Amulet 1.20.0

**The screen keeps its orientation through a restart.** With Rotation on Auto, a charm that lay flat came back turned the wrong way, also on the way into
and out of Spectrum.

**The glow follows your voice.** It was made for much louder sounds and hardly moved. Now it grows with a voice at arm's length.

**Speaker on Home opens the volume slider.** Hold it to mute or unmute. In Quick Settings a tap still mutes.

**Spectrum and Clawdmeter have icons of their own:** an antenna, and a ring that fills up. Update both in the App Store after this update.

For people who make apps: the new icons are `antenna` and `usage`. Older firmware refuses an app that names them.

Pairing, settings and installed apps stay.

## Amulet 1.19.0

**A glow shows that Muse is listening.** It runs around the edge of the screen in place of the red ring, also in calls, and your voice moves through it as a
wave from the Talk button. With Reduce Motion on, it stays still.

**Moving screens are smoother.** Pages, lists and apps send their pictures to the screen faster.

For people who make apps: the new `radio` device lists the Wi-Fi networks nearby and counts the Wi-Fi frames on each channel. As with Spectrum, the charm
restarts for it and is offline until the app closes. It only listens. See `esp32/components/muse_apps/sdk/api/README.md`.

Pairing, settings and installed apps stay.

## Amulet 1.18.0

**Avatars can be installed, as apps are.** An installed avatar stays when the firmware changes. Settings > Display > **Avatar** chooses one, and removes
the one you chose. Jolly comes with the charm and is always there. If an avatar can't be used, or the charm restarted after a crash, Jolly takes its place.

An avatar contains code, so the charm takes only those with this firmware's signature. The App Store has none. To make your own, build the
firmware with your own key: see `amulet help`, and `avatar`.

**An unpairing that a restart interrupts now finishes.** Before, the charm could crash at each start after it. This was rare.

Older versions show an installed avatar as an app that doesn't open.

Pairing, settings and installed apps stay.

## Amulet 1.17.0

**The keyboard works like a phone's.** One tap of shift is for one capital, and two quick taps are caps lock. Before, every tap was caps lock.

- A key that you hold types once. Backspace still repeats.
- On the symbols page, a space after a symbol goes back to the letters. Caps lock lasts until you turn it off.

**Reduce Motion**, a new switch in Settings > Display: pages, Quick Settings and apps open in place instead of sliding in.

For work on the charm from a computer, with Developer on: commands answer sooner, a tap waits until it can arrive, a text field is filled in one step, and
`amulet --wifi update` installs the published version. See `amulet help`.

Pairing, settings and installed apps stay.

## Amulet 1.16.2

**Spectrum no longer asks for your passcode if the charm is already unlocked.** It restarts the charm to open and to close, and each restart locked it.
The first time, "Opening Spectrum..." covered the lock, so the charm seemed to hang.

- If the charm locks while Spectrum is open, the screen says "Tap to Unlock".
- When Spectrum closes by itself after 5 minutes without a touch, the charm comes back locked. So it does after any other restart, as before.

**A voice note that the microphone cut short no longer gets stuck.** Muse never takes one under 0.3 seconds, but the charm saved it and kept trying for about
10 minutes. Meanwhile your next notes waited behind it, and the charm didn't go into deep sleep. This was rare.

There is no public 1.16.1.

Pairing, settings and installed apps stay.

## Amulet 1.16.0

**See where the battery went.** Settings > Battery now shows its level over the last 24 hours, how much each of the last 7 days used, and what used it today. The charm can't
measure an app's power, so the shares are estimates from how long each ran. The charts start empty and fill up as you use the charm. They stay on the charm, and Muse can't
read them.

**Muse speaks louder**, at every volume, in replies and in calls. Quiet words gain the most. Music, alarms and apps sound as before. If you want more or less, set Speech Gain in
Developer: 0 dB is Muse's voice as it was.

- **Quick Settings, Battery and Tailscale** say less that you don't need to know.
- **Usage Details**, for power work, moved from Battery to Developer.

In the App Store, update **Sampler**: a pad moves only after you hold it for 2 seconds, so holding one while you play no longer does it.

Pairing, settings and installed apps stay.

## Amulet 1.15.0

**Recovery looks and works like the rest of the charm**, in amber. Hold the right button at power-on, or let it come: if the charm keeps crashing,
it opens by itself and puts the best way out first, such as Switch to Stable. Before, the screen stayed black. Touch works there, and so do
the side buttons alone. It has no Wi-Fi or Bluetooth.

**Bluetooth has a real switch.** A tap in Quick Settings turns it off or on, and a hold opens its page. Off lasts, also after a restart. Pair
Phone, on that page, lets a phone pair for 10 minutes.

**Rename a recording** in Recorder with its pencil. The date stays with it. If you go back to 1.14.0, it doesn't list recordings with a name over 13
letters. They stay on the card.

- **Software Update** calls the two versions Stable and Dev, and offers Switch to the other one whenever it can start.
- **Settings:** back from a page that Quick Settings or the App Store opened returns to where you were. A pairing PIN stays on show. Power Off says
  which alarm won't ring.
- **After a crash** the alert names the version that crashed.
- **While something records,** Music and Sampler say why they stay silent.
- **Touch:** a swipe right closes the power menu and the volume card. Time bars are easier to grab.

In the App Store, update:

- **Recorder:** names as long as you like, and the delete question says which recording it means.
- **Pomodoro:** a second tap on Skip no longer answers its own question. Reset before a phase starts clears the four marks.
- **World Clock** opens a city from its dot. **Stopwatch** shows that its laps scroll.

Pairing, settings and installed apps stay.

## Amulet 1.14.0

**Swipe left or right on Home to open what you use most.** Hold an app, Activity, App Store or Settings in Apps, then turn on Home Swipe Left or
Home Swipe Right.

**Alarm**, a new app: up to 8 alarms, once or on the days you choose. They ring on a sleeping charm, and when it is muted or in Guest Mode. The
sound starts soft and gets louder. Any side button snoozes for 10 minutes. If nobody answers, it rings for a minute, three times in all. An alarm
can't ring while the charm is off, so the power menu says so before you turn it off.

**Recorder**, a new app: record notes and meetings on a FAT32 microSD card. Press the right button to start, and again to stop and save.

- It goes on after you leave the app and with the screen off. A red microphone shows while it does.
- An hour takes about 30 MB in the card's `Recordings` folder, as `.opus` files that VLC and most browsers play. Nothing is uploaded.
- Meanwhile Talk, calls and music wait. Alarms and timers still ring.

For app developers: a game can keep a held right button and the bottom edge of the screen while a level plays (`sys_game_controls`, API 1.17).

Install both from the App Store after this update. Update Timer and Spectrum there too.

Pairing, settings and installed apps stay.

## Amulet 1.13.1

This release fixes bugs all over the charm:

- **Sound:** unmuting after you drag Volume to 0 is no longer silent. Music shows the volume when a song starts while muted.
- **Timers:** when two end together, the second waits for the first. The next one always wakes the charm.
- **Battery Saver:** one failed battery reading no longer turns it back on.
- **Settings:** Clawdmeter's Change Address opens every time. Without Wi-Fi, Software Update offers Wi-Fi Settings. A network's page shows its
  proxy as you saved it. A work network's sign-in problem no longer shows for another network.
- **Passcode:** a computer paired over Wi-Fi can no longer remove it.
- **Apps:** they pause while Muse's face covers them. Left, or a swipe right, ends Doom's download.

Update Timer, World Clock and Calculator in the App Store too. World Clock saves a city as soon as you add or remove it, and Timer says
"Time's Up" even if you press Pause just as it ends.

Pairing, settings and installed apps stay.

## Amulet 1.13.0

**Take a screenshot on the charm.** Hold the middle button, then press left. The picture is saved as a PNG in the `Screenshots` folder of the microSD
card, in about half a second. It needs a FAT32 card. Without one, or with a full one, the charm says so.

It works on every screen but Tailscale's sign-in page, which shows a private code. Doom and a call's video can't be captured. The locked
screen and Guest Mode can take screenshots too, and whoever has the card can see them.

The middle button now closes an alert when you let it go, not when you press it, so that you can capture alerts.

Pairing, settings and installed apps stay.

## Amulet 1.12.0

**Guest Mode lets you hand over the charm.** Hold Lock in Quick Settings: a friend can look around and open apps, but can't talk to Muse, call,
reset, pair, update, join a network, or add and remove apps. The same button and your passcode end it. A restart ends it too, locked. It needs
a passcode.

**A locked charm keeps its owner.** Before this version, someone with your locked charm could set it up again from their own phone's Muse app,
which replaced you and erased the passcode. It now refuses until you unlock it. If you use a passcode, install this version.

Also:

- Doom has an icon of its own. Update it in the App Store.
- Sampler takes less memory.

Pairing, settings and installed apps stay.

## Amulet 1.11.0

**Switch Wi-Fi with one tap.** The Wi-Fi page lists the networks around you, and a tap joins one. If that fails, the charm goes back to the
network it had and says why. In Quick Settings, hold Wi-Fi, Speaker or Brightness to open its page or slider.

**Tailscale reaches devices without a direct path**, through Tailscale's relays. The charm picks the nearest relay, and picks again after
an outage.

**Apps keep their state** through a restart, Power Off and an empty battery: a stopped stopwatch, a paused timer, a calculation. If a save
fails, they try again.

**Erasing the charm takes a 3 s hold**: Factory Reset, Reset Pairing and the last step of Forgot Passcode.

Also:

- Settings, the App Store and the apps share one layout, with larger touch targets and better contrast.
- A volume of 0 mutes and keeps your level. The charging ring is green only once the battery charges.
- Settings stays open for 5 minutes with text typed on its keyboard.
- Back and Home close Muse's choices and the volume or brightness card first. A timer that rings is no longer silenced by the charging screen.
- Apps with built-in sounds or pictures take less memory. Tailscale takes less too.

Update the apps in the App Store. In Sampler you can now rearrange the pads: hold one, then tap the pad whose place it takes. All its icons
show when memory is short.

Pairing, settings and installed apps stay.

## Amulet 1.10.0

With Tailscale on, the charm reaches what your network reaches:

- **Networks behind a [subnet router](https://tailscale.com/docs/features/subnet-routers).** Clawdmeter can keep your computer's home address
  away from home. On your home network the charm still goes straight over Wi-Fi.
- **Names in a [split DNS](https://tailscale.com/docs/reference/dns-in-tailscale) domain**, such as `computer.corp.example.com`. The charm asks that domain's own
  servers through Tailscale. All other names go to the current network's DNS, as before.
- **Up to 64 devices** instead of 16.

It also connects by itself to a device that hasn't contacted it first. This needs a direct path: the charm uses one Tailscale relay, so a device that can be
reached only through another relay stays out of reach.

Settings > Tailscale now shows your devices and how each is connected, the networks and DNS domains the charm can use, and when you have to
sign in again.

Clawdmeter has a third page, Computer, to change the address at any time. Update the app in the App Store.

Pairing, settings and installed apps stay.

## Amulet 1.9.0

**Update if you use Tailscale: this version closes a security hole.** With Tailscale on, a device on the same Wi-Fi could send packets
through the charm to your other Tailscale devices, though it couldn't see any answer. Muse's own computer, which your charm is linked to,
could connect to them, as far as your Tailscale access rules let the charm. The charm now blocks both.

The App Store has **Update All**: one tap updates every app that has an update, and shows how far it is. If an app can't be updated, it
goes on with the others, and that app's page says what went wrong. Without a connection it stops, and you can tap Update All again.

Tailscale uses less of the charm's fast memory, even while it is off.

Clawdmeter can reach your computer over your home network, without Tailscale. On that computer, update your copy of this repository and
run `amulet usage install`. Then enter the address it prints in Clawdmeter on the charm. See [its guide](usage/README.md).

A screen that missed the end of a touch no longer stays pressed until the next one.

Pairing, settings and installed apps stay.

## Amulet 1.8.0

On its charger the charm now shows a dim clock when the screen would turn off, with the date and the battery. It moves a little
every minute, so nothing burns in. From 10 PM to 7 AM it is red. Settings > Display > Standby Clock sets its brightness, turns the
red off, and shows the clock never, or on battery too, which uses much more of it.

World Clock and Doom, two new apps in the App Store, need this version. World Clock shows your cities on a map with the day and the
night, and any time up to 12 hours from now. Doom is the shareware episode, with sound and saved games.

Settings and long lists scroll faster: the screen gets its picture at twice the speed. If you ever see wrong pixels, turn off
Settings > Developer > Fast Screen Updates and restart. Lists are wider, and Settings is back among the apps. The power menu opens
from Quick Settings too.

The charging screen's ring fills up to the level, the battery's bolt is yellow while it charges, and a low battery is red. A swipe
that starts on a button no longer presses it. Update the apps from the App Store to get that in them.

Pairing, settings and installed apps stay.

## Amulet 1.7.0

Your apps are now a grid of named icons, nine to a screen, in the order you want. Hold an app to move or remove it, and pull
the grid down from its top to close it. All icons come from one set, and Pomodoro gets a tomato. Update the charm before
Pomodoro: older versions don't know its icon. Settings opens from Quick Settings only.

Screens move faster. A slide now draws the new screen once and then only moves it. The apps grid scrolls at 35 frames a second
where the list did at 28.

While Wi-Fi connects, its icon lights one arc at a time, out and back in, so it no longer looks like a signal getting stronger.

A charm locked right after a restart opens its keypad when you touch it. Before, its screen had to go off first.

Pairing, settings and installed apps stay.

## Amulet 1.6.0

Spectrum, a new app in the App Store, shows the 2.4 GHz band as the charm's own radio hears it: a live spectrum with the last
10 seconds under it, how often each level occurs, and which Wi-Fi or Zigbee channel to use. It needs this version. Muse,
Wi-Fi and Bluetooth pause while it is open. The charm restarts to open and to close it, and it closes by itself after 5
minutes without a touch.

The charm has one set of sounds. It sounds at 15 % and 10 % of battery, once when the battery is full, and for a failed note or
a dropped call. At 3.3 V it turns itself off, with a sound. Pictures draw faster.

Pairing, settings and installed apps stay.

## Amulet 1.5.0

There is now one build of Amulet, so what is tested is what you get. The debugging tools are in it, off until you turn on
Settings > Developer. Wireless debugging also needs a computer paired with a six-digit PIN.

Once the charm is set up, commands over USB need Developer on and the charm unlocked. Before, a computer on the cable could
change its networks and accounts at any time. Turning Developer off forgets the paired computer.

Swipe down from the top edge for Quick Settings on any screen, over an app too. On Home, a swipe that starts lower no longer
opens it. Going back returns to where you were, and the apps list keeps its place. The charm also retries less often while
Muse can't be reached.

With a passcode, a locked charm now covers an open app and its buttons don't reach the app. Unlocking brings it back.

The charm keeps a usage history in memory: when the screen, apps, sound and connections were on, and the battery. It's for
working out where the battery went, is never sent to Muse, and is gone after a restart. Settings > Developer > Usage History
sets its size or turns it off, and `amulet history` reads it. **Save to SD Card**, there too and off by default, keeps it
after a restart in `amulet-history.txt` on a FAT32 card, which `amulet history FILE` reads. Whoever has the card can read it.

The date on Home stays a date without Wi-Fi. The Wi-Fi icon says it: its arcs fill while it connects and are dim without a
network.

Apps can play short sounds, and their lists have the scroll indicator that Settings has. Sampler, a new app in the App Store,
is a board of pads that play a horn, a rimshot and other sounds. It needs this version.

Pairing, settings and installed apps stay.

## Amulet 1.4.0

This release makes the battery last longer. Bluetooth now turns off with Wi-Fi while the charm sleeps, by default 1 minute
after the screen: about 3 mA instead of 8 with Bluetooth on. Meanwhile the Muse app can't reach the charm. Settings >
Bluetooth > Stay On While Asleep keeps it on, except in Battery Saver. Talk works from sleep: it records while the phone
comes back. Battery Saver also turns off the sound chips between uses, and no longer dims the screen.

A tap wakes the charm on battery. The battery shows its percentage inside, Home shows AM or PM with the 12-hour clock, and
a chime says that a charger is connected. Lift to Wake, Auto rotation and Flip to Mute come back by themselves if the
motion sensor misses a reading.

Pairing, settings and installed apps stay.

## Amulet 1.3.0

This release gives the three buttons one meaning on every screen: left goes back, middle goes Home, and right is the
app's own or, held, Muse. Music gains folders, titles, covers, shuffle, repeat, resume and a visualizer. Clawdmeter shows
your Claude and Codex limits from [a service on your computer](usage/README.md). A charm whose screen stops responding
restarts by itself, and says so.

Tailscale is in this version, off until you turn it on in Settings. It uses MicroLink, an independent beta client that
Tailscale doesn't make or support.

Pairing, settings and installed apps stay. The current Music and Clawdmeter need this version, so before going back to an
older one, know that they won't open there.

## Amulet 1.2.0

This release joins WPA2- and WPA3-Enterprise networks that use PEAP-MSCHAPv2, a username and password. The charm shows
the server's certificate fingerprint, and sends the password only after you choose Trust. Pairing, settings, saved
networks and installed apps stay. Older versions can't join a saved enterprise network, so keep another one saved
before going back to them.

## Amulet 1.1.0

This release adds the App Store, Music, timers that go on after their app closes, and the battery's charging settings with
Battery Saver. Music plays MP3s from a FAT32 microSD card of up to 32 GB. Pairing, settings and installed apps stay.
Timer, Stopwatch, Music and the current Pomodoro need this version. Public builds have no Tailscale and no bench console.

## Amulet 1.0.0

This release adds signed Wi-Fi updates and button-operated recovery for the Waveshare S3 AMOLED 2.16.
Compatible installations keep pairing, settings and installed WebAssembly apps. Back up flash privately
before the first upgrade. If your development firmware requests an older filename, serve the signed
image under that name for the first update. Subsequent checks request `amulet-s3-216.bin`.

For development, check the tools with `tools/amulet/amulet doctor`.
Update local scripts to use `AMULET_BENCH` and `AMULET_SIGNING_KEY_FILE`
where needed. Point the last variable at the existing key. App source now uses `charm.h` and
`charm_*` functions. The WebAssembly interface stays compatible.

## Publish

1. Set a stable X.Y.Z in `esp32/version.txt`. Merge the reviewed commit into `main`.
2. Push a matching vX.Y.Z tag on that commit. The [workflow](../../.github/workflows/amulet-release.yml) checks ancestry, version and release order. It builds without device credentials, then signs in the `firmware-release` environment using `AMULET_SIGNING_KEY`.
3. Check the public [latest asset](https://github.com/sbekti/amulet/releases/latest/download/amulet-s3-216.bin). Publish fixes under a higher version. Avoid unrelated stable releases because the charm follows GitHub's latest release.

Only the signed application and Doom, signed in the same step, belong in the release. Keep the RSA-3072 private key outside the checkout with a protected offline backup. Protect release tags and the signing environment. Anyone with the key can authorize firmware. These builds use [ESP-IDF signed updates without hardware Secure Boot](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/security/secure-boot-v2.html). Physical USB reflashing remains possible.

## Publish apps

The charm's App Store lists the apps in [`apps/`](../../apps). They are published on their own, without a firmware release.

1. Put each app in `apps/<name>/`. Its manifest needs `title`, `icon`, `color` and a `description` of at most 60 characters.
2. Merge it into `main`, then run the [Publish Apps workflow](../../.github/workflows/amulet-apps.yml) from GitHub's Actions page. It builds every app and uploads the new ones, then `apps.json`, to the [`app-store` release](https://github.com/sbekti/amulet/releases/tag/app-store).

An app that needs a newer app API than the charm's firmware can't be installed until the charm is updated, so release that firmware first. Keep `app-store` a prerelease: the charm takes its firmware from the latest release.

Don't delete the `app-store` release. This repository's releases are [immutable](https://docs.github.com/en/code-security/concepts/supply-chain-security/immutable-releases), but `app-store` was published while that setting was off, so its files can still be replaced. A release published with the setting on locks at once, and its tag name can never be used again.

To try apps before publishing them, run `tools/amulet/amulet apps --serve` and turn on **Custom Update Server** as described below. It serves the apps only, so Software Update finds nothing there.

Doom is machine code with the firmware's signature. The firmware workflow builds and signs it, and Publish Apps takes it from the latest release. So a change to Doom reaches the App Store with a firmware release and Publish Apps after it. When only its signature is new, Publish Apps keeps the published file. It stops when the release has no Doom, as 1.8.0 and older don't, when the published list has none to compare with, or when `app-store` doesn't have the data that Doom names: upload a new `.data` there by hand first. After a change of the signing key, publish the newly signed Doom by hand too, because an equal one would be kept.

Here `amulet apps` takes Doom and its data from the last `amulet doom`, and leaves it out if there is none.

## Local development

Run `tools/amulet/amulet --wifi ota` with Docker and the matching key at `~/.config/amulet/signing.pem`. `amulet build` only builds and signs; `amulet flash` also installs over USB, and `amulet --wifi ota` over Wi-Fi. The image is `esp32/build-amulet/amulet-s3-216.bin`, which `ota` serves on port 8080 while it installs it. Use a trusted LAN. The build is the released one but for its version, `x.y.z+gCOMMIT`.

Tap the firmware version five times in **System → About** to reveal **Settings → Developer**. Turn on **Custom Update Server** and enter the printed base URL, including the scheme and port. The charm adds the filename. Other servers can use HTTP or trusted HTTPS and must return the binary with a Content-Length. Use HTTP only for development. The signature check still applies.

Turn off the custom server or Developer to use GitHub again. A development version can return to an official one even when its number is lower. An official version only offers newer official versions on GitHub.

If the charm cannot connect, check that its Wi-Fi network can reach the computer on TCP port 8080. A phone or computer on another subnet may have different access. A successful check appears as a GET in the server terminal.

## First installation and recovery

Back up flash privately. Check the board, partition table and active slot. An older image with an embedded SDK token needs its token provisioned once through the existing USB SDK token console. Keep credentials out of shell arguments and logs.

On a compatible dual-slot charm with rollback enabled, `amulet flash` writes the **signed** application over USB to the slot that isn't the stable one, and starts it as a trial. NVS and data partitions stay intact. Never flash the unsigned intermediate listed in `flash_args`.

Screens and tools call a version **Stable** if it is a release (`x.y.z`), and **Dev** if it is a development build (`x.y.z+gCOMMIT`). Software Update and Recovery can switch to the version in the other slot (`ota_0` or `ota_1`) if it is whole, signed for this charm, and didn't fail to start before. It starts as a trial. Switching keeps current user data, so keep data formats backward compatible.

To open Recovery, hold the right button while powering on, then release it. It also opens by itself when the charm kept crashing (the boot guard's SAFE mode), and then puts the best way out first: **Switch to Stable** if a Dev version failed, else **Start Normally**. Touch works there, and so do the buttons alone: right goes to the next row, middle chooses, left goes back. There is no Wi-Fi or Bluetooth in Recovery. The charm powers off after 2 minutes without input. USB Recovery needs a computer. If the app cannot reach Recovery, use the board's ROM download strap.

### If the charm is lost or stolen

A passcode keeps people out of its screen, not out of its flash: that isn't encrypted. Whoever connects it by USB can read the saved Wi-Fi passwords, the Muse and SDK tokens, the Tailscale key and the recordings on the card. So, from another device:

1. Remove the charm in the Muse app, and revoke its SDK token.
2. Remove it from your tailnet, if it uses Tailscale: [Machines](https://login.tailscale.com/admin/machines), then **Remove**.
3. Change the passwords of the Wi-Fi networks it knew.

Before you give a charm away, use **Factory Reset** and take the card out.

### Check recovery without changing firmware

1. On a confirmed build, open **Settings → System → Restart**. Confirm **Restart** and immediately hold the right button through startup.
2. Release it when **Recovery** appears.
3. Tap **Device Info**. Check the version, slot and battery. Tap **OK**.
4. With the right button go to **Start Normally**, and press the middle one. The charm should restart into the same version.

### Reset options

**Reset Preferences** returns settings to their defaults. It keeps accounts, Wi-Fi networks, apps, files, calibration and the passcode. **Factory Reset** requires a three-second hold of **Hold to Erase**, in Settings and in Recovery. There the middle button can hold it too. It erases user data, the SDK token and the previous version. Keep power connected until the charm restarts. Provision the token again before pairing.
