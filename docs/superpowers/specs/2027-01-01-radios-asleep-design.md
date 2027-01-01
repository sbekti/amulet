# Wi-Fi and Bluetooth while asleep

Today both radios turn off a minute after the screen. That belongs to Battery Saver. In normal use Bluetooth stays on, so the phone still reaches the
charm, and the owner can keep Wi-Fi on too.

| On battery, screen off | Normal, by default | With its switch changed | Battery Saver |
|---|---|---|---|
| Wi-Fi | Off after 1 minute | Stays on | Off after 10 seconds |
| Bluetooth | Stays on | Off after 1 minute | Off after 10 seconds |

On USB power both stay on, as now. They come back when the screen wakes or USB power arrives.

**Left out:** an automatic mode that keeps Wi-Fi on only without a phone near. It would spend the most when the charm is used the least, and needs rules
for a phone that comes and goes. Also left out: a choice of times, and waking now and then to fetch something.

## Why Wi-Fi isn't on by default

Measured at 4.0 V with the screen off, as a share of a 400 mAh battery:

| Radios on | Current | 8 hours |
|---|---|---|
| None | 3 mA | 6 % |
| Bluetooth | 7 to 8 mA | 14 to 16 % |
| Wi-Fi | 34 to 42 mA | 68 to 84 % |

Joining Wi-Fi again takes 9 to 10 seconds and as much charge as 22 to 35 seconds of staying on it. Espressif measures
[1 to 2.5 mA](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/low-power-mode/low-power-mode-wifi.html) for an idle connection
in a shielded box. If ours gets much cheaper, the default is worth another look.

**Other devices:** Android had this very setting,
[`WIFI_SLEEP_POLICY`](https://developer.android.com/reference/android/provider/Settings.Global#WIFI_SLEEP_POLICY): by default Wi-Fi slept shortly
after the screen, or never, if the owner chose so. Wear OS talks [through the phone over Bluetooth](https://developer.android.com/training/wearables/data/network-access), and its Wi-Fi
"might be off to preserve battery". Apple Watch turns Wi-Fi off in
[Low Power Mode](https://support.apple.com/en-us/108320) when the iPhone isn't near. Garmin's
[Battery Saver](https://www8.garmin.com/manuals/webhelp/GUID-EECCAC99-90D6-4AB1-9A3A-EC433D3365E2/EN-US/GUID-6A33BE86-1A19-480A-BC44-01EAAFDA869A.html)
can disconnect the phone and Wi-Fi.

## Settings

| Page | Change |
|---|---|
| Wi-Fi | New switch **Stay On While Asleep** under the networks, off by default. Note: "The charm stays on the network while its screen is off. Uses much more battery. Battery Saver turns it off anyway." |
| Bluetooth | The same switch, which is there already, is on by default |
| Display > Screen Timeout | 30 seconds by default, not 2 minutes |
| Developer | **Deep Sleep After** goes. Deep Sleep Now stays, and turns Wi-Fi off whatever its switch says |

The Wi-Fi switch hides while Wi-Fi is off, as Bluetooth's does.

An update keeps what the owner has set: a saved Bluetooth switch or Screen Timeout wins over the new default. Reset Preferences gives the new defaults.

## Build

- `muse_input.c` decides for each radio by itself, with one clock: low power for `nap` seconds (60, or `saver_nap` in Battery Saver). It tells the keeper when
  either answer changes, so Battery Saver that starts during sleep takes effect at once.
- The keeper in `muse_glue.c` only carries it out. Its own rule for Bluetooth goes. Today that rule hangs on Wi-Fi's: with Wi-Fi always on,
  Bluetooth could never turn off.
- Unchanged: Keep Unlocked Near iPhone keeps Bluetooth on. A voice note that waits holds both radios on for 30 minutes at most. A Bluetooth update ends
  first. The wireless console's test profiles override Wi-Fi. The CPU's sleep memory is held only while Wi-Fi is away.
- `nap_s` is no longer read. `>timing.nap` stays for tests.
- With Bluetooth on, something from the phone can come at any time: the input task looks every second, and every 10 seconds only with both radios off.
  Pair Phone still ends after 10 minutes.
- RAM: two flags. Flash: less than today, since a page goes.

## Testing

- Host: each radio with its switch on and off, in Battery Saver, when Battery Saver starts or ends during sleep, with a waiting note, on USB power.
  Saved settings win over the new defaults.
- `amulet test-ui settings`: the Wi-Fi, Bluetooth and Developer pages.
- On the charm, with a short `>timing.nap`: Wi-Fi's switch on, the wireless console stays; off, it goes and comes back with the screen. Bluetooth's the same with a phone.
- Current, with the power meter: each row of the first table once.
