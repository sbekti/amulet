# Wireless bench

Use a trusted computer and network. The paired computer can read the screen and logs and operate the UI.
Every build contains this service, off until its owner turns on Developer and pairs a computer. A locked charm refuses debugging.

1. Use the [custom server update procedure](OTA.md) for the first bench install. Enable Developer
   and connect the charm to Wi-Fi. The computer connects to the charm on TCP 4556. No update server
   is needed for debugging. On Linux the background bridge uses a transient systemd user service.
2. Tap **Wireless Debugging** on the charm, run `tools/amulet/amulet pair HOST` with the address it shows and enter the
   six-digit PIN within two minutes. Three wrong PINs end the pairing. Python 3.13+ is needed, for
   [OpenSSL PSK support](https://docs.python.org/3/library/ssl.html#ssl.SSLContext.set_psk_client_callback).

   The PIN never leaves either side. Both derive the same random key from it with SRP-6a
   ([RFC 5054](https://datatracker.ietf.org/doc/html/rfc5054), ESP-IDF's
   [`esp_srp.h`](https://docs.espressif.com/projects/esp-idf/en/v6.0.3/esp32s3/api-reference/provisioning/provisioning.html#security-2-scheme)),
   so someone who records or intercepts the pairing can't guess the PIN afterwards. Later connections use that key
   with [ESP-TLS](https://docs.espressif.com/projects/esp-idf/en/v6.0.3/esp32s3/api-reference/protocols/esp_tls.html).
   It is kept in the charm's settings and in `~/.config/amulet/wireless.key`. Treat that file like a password.
3. Use `amulet devices` to check the authenticated link and `amulet disconnect` to stop the bridge.
   Resume with `amulet connect`. The bridge saves the last authenticated address in
   `~/.config/amulet/wireless.host` and removes it on `amulet forget`. Supply `amulet connect HOST`
   after an address change or on first use. Check `amulet --wifi doctor` for pairing, TLS support,
   firmware identity, trial state and dropped messages without contacting USB.
   An empty device list means there is no responding charm. Wi-Fi can nap
   normally and the service reconnects when the charm returns at the same address. Without `--wifi` the existing bench
   commands still use USB. Lost connections close all local clients. Check state before repeating an action.
   If DHCP assigns the charm a different address, run `amulet connect NEW_HOST`.
   The existing key still works. An idle, unreachable connection can take about two minutes to close.

Tailscale is in both profiles and starts off. Once turned on in Settings, it waits
for a healthy boot and Wi-Fi before connecting. Turning it off keeps the charm signed in.
Reset Preferences keeps network credentials and the switch. Sign Out erases the charm's
identity and its list of devices. If it fails, tap Sign Out again before reconnecting.

Over Tailscale the charm keeps one address on every network. Use `amulet connect tailscale:100.x.y.z` with the
IPv4 address shown in Settings → Tailscale. The same prefix works for `amulet pair`. This runs
`tailscale nc` with the existing TLS pairing checks and has no LAN fallback. Check that the computer
can reach the charm on TCP 4556 in [Preview rules](https://tailscale.com/docs/features/tailnet-policy-file/manage-tailnet-policies).
A discovery ping alone does not verify access. Use `amulet devices` to confirm the authenticated connection.
Use `amulet tailnet` to inspect the saved Tailscale peer or `amulet tailnet IP` to check a specific
charm address. This reads the local client only. A home relay indicates a possible path.

```sh
tools/amulet/amulet devices
tools/amulet/amulet --wifi mem --json
tools/amulet/amulet --wifi console '>status'
tools/amulet/amulet --wifi console '>power'
tools/amulet/amulet --wifi console '>guard?'
tools/amulet/amulet --wifi console '>wake'
tools/amulet/amulet --wifi shot /tmp/charm.png
tools/amulet/amulet --wifi log 10
tools/amulet/amulet --wifi hil sound display ota
```

Save a complete idle sample with `amulet --wifi mem --json > idle.json`. Repeat the workload
and run `amulet --wifi mem --compare idle.json`. Positive byte deltas mean more headroom.
Add `--json` for the full report with `delta_bytes`. Comparisons require the same transport,
link states and complete task and heap reports. Wireless samples also record the running ELF
and check USB power, screen sleep and trial state. Match the workloads, route, enabled features
and boot history separately. Heap minima cover the whole boot. Internal and DMA pools overlap.

`amulet --wifi doctor` reports the running slot and the one the next update overwrites. `>guard?` gives boot
counts and the last crash since power-on. Slot labels alone do not verify an image's contents.

Commands run through the USB console's own code, so `amulet --wifi` takes the same words, apps (`app SRC.c --install`),
device tests and benchmarks (`fps`) as the cable. `amulet --wifi log` starts with the last 16 KB the charm kept, from
before the computer connected. The bridge fans out replies to all local clients. Use one command driver at a time.
Logs may drop under load.

These need the cable:

- Resets and accounts: `setup.`, `wifi.`, `hatch.`, `sdk_token`, `pair.`, `ble.forget`, `safe` and
  `power.off` (`cable_only` in [`charm_wireless.c`](../../esp32/main/charm_wireless.c)).
- `amulet flash`, `amulet backup` and a charm that can't start or join Wi-Fi.
- The log of a boot while it happens, and a charm with its passcode locked. The device tests marked `usb` need one or
  the other.

`amulet devices` prints JSON with the running image, trial and battery state, available internal RAM
and PSRAM, minimum free debug task stack (bytes), and dropped or truncated output count since boot.

For a battery-powered development session, use
`amulet --wifi console '>wifi.hold=1'` while connected. It defers Wi-Fi nap for up to 15 minutes
without keeping the screen on. Check the remaining time with `amulet --wifi doctor`.
Repeat to renew or send `>wifi.hold=0` to release early. Normal nap may resume immediately.
The hold survives a lost session, but not a reboot. An accepted
timed measurement closes the session and uses its own Wi-Fi policy. Keep the hold off when
observing normal idle behavior.

**Revoke access.** Tap **Forget Computer** or turn Developer off. Run `amulet forget`
to remove the computer's copy. Changing the update URL leaves pairing intact.

Never attach USB to the charm while the PPK2 lead is connected. Follow the [fixture procedure](../../esp32/docs/power/ppk2.md).

## Signed bench updates

After pairing, set Developer → Custom Update Server to the computer's reachable base URL
(`http://HOST:8080`), stop the initial HTTP server and leave the bridge running. With approval to install,
`tools/amulet/amulet --wifi ota` builds, signs and serves one image. The charm checks the offer
against the requested ELF SHA and uses the normal [update safeguards](OTA.md). Success requires that
same firmware to report a confirmed boot. If the connection drops, the tool retries status reads only.
Check `amulet --wifi doctor` after any timeout. Keep power stable throughout installation. To return to
a published release, turn off Custom Update Server and use Software Update.

## Timed battery measurements

Use `amulet power check --seconds 60` to read the charm over the paired bridge. It never contacts the PPK2
or arms a measurement. Exit 0 means the board reports it can accept a run now. Exit 1 lists
blockers, including USB power or an unavailable gauge.
The last run's `valid` flag describes only that run. The board rechecks conditions at arm time.
This check cannot verify wiring or supply state.

Use the same duration for the check and the run. `wake_in_s` reports
whole seconds to the next background countdown. A value of -1 means none, 0 means due or
waiting for the clock. The charm refuses runs that overlap a countdown, including the 20 s
of measurement guards. Stopwatches can keep running. The result records Battery Saver, Tailscale,
the phone's Bluetooth connection and the Wi-Fi signal (`rssi`) at arming. It is invalid if any of
the first three differs at either board sample. A `wifi-nap` run expects the phone to disconnect, unless Stay On While
Asleep or Keep Unlocked Near iPhone keeps Bluetooth on outside Battery Saver: its saving is then Wi-Fi's and Bluetooth's. `compare` needs the same Battery Saver state and
phone connection in all three runs.
Stop playback before arming. Even with the screen off, active audio prevents the charm from resting.

For battery work connect to a LAN address, not through Tailscale. Allow TCP 4556 from the
paired computer. Use a DHCP reservation if possible. A change of network or DHCP address
can require `amulet disconnect` followed by `amulet connect NEW_HOST`. Verify the link with
`amulet --wifi doctor`. During normal battery idle the charm can disconnect Wi-Fi after
a minute in low power (Settings > Developer > Deep Sleep After). Wake it with a tap or a button to restore the link. A sleeping
radio cannot receive a remote wake. Timed runs request a 90-second reconnect window.

Before starting the owner, use `amulet setup` to sync the bench tools. Follow the Amulet battery-header
procedure above and verify READY. Keep the owner terminal open. The measurement client sends only status
and timed begin requests to that owner over SSH. It cannot enable or cut power. Use the absolute control
directory on the bench host. Leave the bridge running, the charm on the face and the screen asleep.

```sh
tools/amulet/amulet power run wifi-on  --control-dir "$CONTROL" > before.json
tools/amulet/amulet power run wifi-nap --control-dir "$CONTROL" > nap.json
tools/amulet/amulet power run wifi-on  --control-dir "$CONTROL" > after.json
tools/amulet/amulet power compare before.json nap.json after.json
```

To watch the current live, start the owner with `--live "$RUN/live.jsonl"`, then run this and open
<http://127.0.0.1:4560> in a browser on the bench host:

```sh
tools/amulet/amulet power chart "$RUN/live.jsonl"
```

The chart shows all the time since the owner started, with each timed run marked and listed. It only reads
that file, so stopping it can't affect the charm. Stop it with `systemctl --user stop amulet-chart` there.

Use `idle` for normal nap policy. `wifi-on` keeps the station connected. `wifi-nap` requests the existing
disconnect as soon as the input task allows it. All three close TLS after acknowledging a unique run ID.
Once the bridge sees the matching acknowledgment it pauses TCP retries for the sample duration
plus 20 seconds to keep connection attempts out of the measurement window.
The default 60-second PPK2 window (`--seconds 10..3600`) starts at least 10 seconds after acknowledgment.
The charm samples its battery counters after 5 seconds and again 15 seconds beyond the requested duration
from that first reading. These counters include guards. Current and sampled charge cover the inner window.
Wi-Fi timestamps describe the endpoints. They cannot rule out every interior transition.
After the last reading the charm allows 90 seconds for Wi-Fi to reconnect and return the result.
To measure Tailscale's cost, turn it on for the middle run only. A run needs it off, or connected.

The client rejects late starts, lost data, sample coverage outside 99–101%, wakes and mismatched results.
Treat A/B/A differences within reference drift as unresolved. Repeat with the same phone, apps and settings.
The result excludes reconnect energy. Include it separately when estimating whole-day charge.
On timeout or interruption leave the supply alone. Inspect owner status and JSONL. After reconnect
`tools/amulet/amulet --wifi console '>measure?'` returns the last counters until reboot or the next arm.
