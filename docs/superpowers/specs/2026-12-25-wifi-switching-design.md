# Wi-Fi switching and one screen layout: design

## Goals

A person who is connected to one network can't easily switch to another. Saved Networks has no way to connect, and Add
Network lists saved networks but asks for their password again. The join code can already switch with a stored password:
`muse_settings_set_wifi(ssid, "")` does it (`app_wifi_set_credentials()`, `esp32/main/app.c:6120`). No control offers it.

A failed switch is also hard to follow. The picked network is saved and put first before it is tried
(`op_wifi_sign_in()`, `esp32/main/muse_glue.c:335`). The charm then falls back by signal strength, without giving a reason.

Outcome: one tap switches, a failed switch returns to the network before and says why, and holding a button in Quick
Settings opens what it controls.

## Behavior

- One list on the Wi-Fi page, in macOS's sections: the connected network, Known Networks, Other Networks.
- A tap on a known network switches at once.
- A failed switch goes back to the network before and shows the reason on the picked one's row.
- Quick Settings: a tap on Wi-Fi or Speaker still turns it on or off. Holding Wi-Fi opens the Wi-Fi page. Holding Speaker or
  Brightness opens its slider. Nothing on screen marks the buttons that can be held.
- Home's speaker works the same way: tap mutes, hold opens the slider.
- Space between groups of buttons, and labels that line up, on every screen.
- Rows that only show information become plain text without a pill, so only what can be tapped looks like a button.

- Holding any network opens its details. All known networks, also out of range, are in Advanced, as on a Mac.
- Hidden known networks always show in Known Networks, since a scan can't find them.
- Scan Again stays. A list that refreshes by itself could move under a finger just as a tap starts switching.
- A tap on Brightness still opens the Display page.

## Similar systems

| Source | What this takes from it |
|---|---|
| [macOS](https://support.apple.com/guide/mac-help/change-wi-fi-settings-on-mac-mh11935/mac) | Known Networks and Other Networks; the full list in Advanced |
| [Apple Watch](https://support.apple.com/guide/watch/connect-to-wi-fi-apdff5efc8fb/26/watchos) | Hold the Wi-Fi button for the list; tap the joined network for Forget |
| [Pixel Watch](https://support.google.com/googlepixelwatch/answer/13579198?hl=en) | Networks on the Wi-Fi page itself; Add Network for one that isn't listed |
| [Wear's Button source](https://raw.githubusercontent.com/androidx/androidx/androidx-main/wear/compose/compose-material3/src/main/java/androidx/wear/compose/material3/Button.kt) | A label is centered when alone, start-aligned with an icon or second line |
| [Wear lists](https://developer.android.com/design/ui/wear/guides/components/lists) | 16 dp between sections, 4 dp between a group's elements |

## Screens

**Wi-Fi page**, top to bottom:

1. The Wi-Fi switch. When it is off, only Advanced follows.
2. The connected network, or the one being joined. Highlighted when connected.
3. **Known Networks**: saved ones in the scan, strongest first, then hidden ones. No section when empty.
4. **Other Networks**: the rest, with Secured or Open. "Searching..." until the first scan ends, then "No networks found" if none.
   A picked network that is in neither list, such as a mistyped name, still gets a row here with its reason.
5. 16 dp of space, then Scan Again (refresh icon), Add Network (plus) and Advanced (gear). The icons exist already.

| A row's second line | When | Tap | Hold |
|---|---|---|---|
| Connected | In use | Details | Details |
| Connecting... | Being joined | Nothing | Details |
| Nothing, or Hidden | Known | Switches | Details |
| Secured | Other | Password, then joins | Nothing |
| Open | Other | Joins | Nothing |
| Wrong password | The last pick was refused | Password again | Details if known |
| Out of range, No IP address, Can't connect | The last pick failed | Tries again | Details if known |
| Check certificate | Enterprise server not trusted yet | The Trust dialog, as today | Details |

A failure stays on its row until the next pick or a join of that network. A wrong new password for the network in use shows there too,
although it stays connected with the old one. Rows never change places while a finger is down.
The bars still switch to dBm when tapped.

**Details**: the name; IP address and signal if connected, else Connect (Wi-Fi icon); Check Certificate when needed; Password, as
dots, for a new one; Proxy with Off, HTTP or SOCKS5; 16 dp; Forget Network (bin).

**Advanced**: Known Networks (all saved ones; a tap opens the details) and the MAC address.

**Add Network** goes straight to typing a name, then the password, as Other Network does now. Its page and Saved Networks'
place on the Wi-Fi page go away.

**Slider card**: the volume card Home has, over Quick Settings, with Volume or Brightness under the level. It closes 3 s after
the last touch, or on a tap beside it. Brightness previews while dragging.

## Approaches to a failed switch

| Approach | Trade-off |
|---|---|
| **Take a snapshot of the saved list before a switch, and put it back if the join fails (chosen)** | Reuses `wifi_known_snapshot()` and `wifi_known_put_back()`. Restores the order, an old password and a network pushed out of the 8 places. One more NVS write per failed switch |
| Pick the old network again | No snapshot, but a mistyped password or a network that never worked stays saved |
| Try first, then save | Cleanest, but joins read the saved list, so the join path would need a second source |

## Changes

### A failed switch goes back

One function does the whole switch under one hold of the setup gate, so no saved copy outlives it:

- `esp32/main/app.c`: `app_wifi_switch(ssid, username, pass, hidden, &reason)`. Take the gate and check the setup generation; take a
  `wifi_known_snapshot()`; `app_wifi_set_credentials()`; check that the pick is now first, since that call can refuse to save; disconnect;
  `JOIN_FIRST`. Joined: drop the snapshot. Otherwise: copy the reason, put the snapshot back, give the gate. It shares the body of
  `app_wifi_join_saved()`, moved into a helper that expects the gate held.
- `esp32/main/muse_glue.c`: `op_wifi_sign_in()` notes that there is a network to return to when it is connected to any network, the
  picked one included, so a mistyped new password doesn't replace a working one. The note stays through quick second picks.
- After a failure the keeper reloads its copies and joins the network from before. If that fails too, the usual search takes over.
- If the gate is busy, the pick waits and the charm stays connected. Today it disconnects first and waits offline
  (`keeper_task()` compares `s_creds_gen` before the change is saved). If the phone's setup cancels the join, the pick is dropped.
- The reason: `wifi_mgr_last_join_failure()`, copied under the gate. `not_found` is Out of range, `wrong_password` is Wrong password, `no_ip` is No
  IP address, the rest Can't connect. `wifi_enterprise_problem()` counts only when the pick is an enterprise network.
- Unchanged: enterprise networks stay saved between the refused certificate and Trust; a pick made while offline stays saved and is retried.
- `muse_wifi_status_t` (`esp32/components/muse/muse_wifi.h`) gains the failed network's name and reason. `op_wifi_status()` reports Connecting
  with the picked name from the tap on.

Accepted risk: if the power fails during a switch, the pick stays first. The old network stays saved, but an old password for the picked network,
or the oldest of 8 networks, can be lost, as today.

### The Wi-Fi page

- `esp32/components/muse/muse_settings_ui.c`, for `CONFIG_MUSE_CHARM_UI` only. Other boards share this file and keep their page, which
  also keeps merges from Meta's SDK easy. E-paper boards have their own settings (`eink/`).
- Build the list into `build_wifi_page()` with `row()`, `section()`, `column()`, `wifi_signal_icon()`, `open_network()` and `confirm_action()`.
  One tap and one hold handler replace `on_wifi_ap()` and `on_wifi_saved()` there.
- Register `LV_EVENT_SHORT_CLICKED` for taps: `row()` registers `CLICKED`, which LVGL also sends after a hold. The signal bars are a target of their
  own, so they take the hold too.
- While a finger is down, don't fetch new results at all. Rows hold indexes into `s_aps` and `s_saved`, so new data under old rows would
  switch to the wrong network.
- After Connect, details go back to the list, which shows the progress. Forget clears a failure too.
- Text entry returns to the Wi-Fi page instead of `s_add`. Update the Portuguese strings in `muse_lang.c`.
- A password of 1 to 7 characters is refused on the spot as Wrong password, since WPA needs 8. Not for enterprise networks, and an empty one stays
  allowed for a typed open network.

### Hold for more

- `esp32/components/muse/muse_quick_ui.c`: `SHORT_CLICKED` for taps, `LONG_PRESSED` for the three holds.
- `esp32/components/muse/muse_home.c`: the slider card takes what it controls. Volume keeps `on_slider()`'s rules; brightness
  uses `muse_ui_preview_brightness()` and `muse_settings_set_brightness()`, from `muse_settings_brightness_min()` up. Set the range at each opening.
- End the brightness preview in `slider_close()`, on `LV_EVENT_PRESS_LOST`, and when a volume change from the phone takes the card over.
- Name the card `home.volume` or `home.brightness` by what it shows, and keep it closed on a locked charm.
- Swap tap and hold in `on_speaker()` for the charm UI only. `>tap=home.speaker` and `home.speaker.hold` swap meaning with it: update
  `esp32/AGENTS.md` and the comments in `muse_input.c` and `muse_home.c`.

### One layout on every firmware screen

**The rules**, also in the `amulet-dev` skill:

1. A label alone is centered. With an icon or a second line it starts at the left (Wear's `Button`).
2. A row that opens a page always has an icon or a second line, so it starts at the left. A group doesn't mix the two alignments.
3. 4 dp between a group's items, 16 dp between groups (Wear's lists). A group gets a header (`section()`) when its purpose isn't clear.
4. Actions that erase, sign out or restart are a group of their own, at the end of what they affect.
5. A note belongs to the control above it: 4 dp to that one, 16 dp to the next.
6. Information is a label and its value as plain text, start-aligned with the buttons' text, with no pill and no reaction to a press.

Wear has no written rule for 2, 4, 5 and 6. They follow its `ListSubHeader` sample and spacing table. Google's pages define a button as something that takes an action, but don't say how to show information that can't be tapped. Its samples also have
cards that can't be tapped, with a filled background, so 6 is stricter than Wear.

**Problems before this design:**

| Screen | Problem |
|---|---|
| Developer | About 14 items with 4 dp between them and no sections. Wireless Debugging and Forget Computer are centered around a left-aligned PIN. Restart sits under Test Tone |
| Muse | Test Connection is centered, Advanced under it is at the left with no icon or second line |
| Bluetooth | Name, a switch and two status rows run together before Pairing |
| Tailscale | Sign Out directly under Sign-In Expires |
| Battery, Display, Gestures, Passcode | Usage Details, Gestures and Calibrate Motion have no icon or second line; switches and pages run together |
| System | Power Off and Restart in one run with About and Date & Time |
| Software Update, App Store | The same kind of action has an icon in the store and none in Software Update |
| About, Activity Monitor, Usage Details, Tailscale, Bluetooth, Developer, Battery, Muse, certificates | Information looks like a button and lights up when pressed: `card()` ignores `clickable` on the charm |
| Proxy, Sound, Motion, Deep Sleep, Usage Details | To check: notes and actions at the same 4 dp |

**How:** go through every builder in `muse_settings_ui.c`, then `muse_options_ui.c`, `muse_passcode_ui.c`, the power menu in `muse_ui.c`,
alerts, `muse_apps_online_ui.c`, `muse_apps_grid.c` and recovery. One shared helper in `muse_charm_ui.h` starts a new group, and
the Wi-Fi page uses it first. Check the store's `ACTION_GAP` (6 dp over its main action) against the same spacing. No page is rewritten, and nothing moves to another page.

**So it stays that way:** a check in the simulator's settings harness opens every page and fails on a group that mixes alignments, a
page row with neither icon nor second line, or a pill that does nothing when tapped.

### The same for the apps

Timer, Stopwatch, Pomodoro, Music, Calculator, Sampler, Spectrum, World Clock and Clawdmeter, by the same rules. Most use icon buttons
or a fixed layout, so expect few changes: World Clock, Music, Timer and Spectrum have lists. Doom draws its own screens and stays as it is.
Each changed app gets a new version and its device test. 

## Limits

| | Estimate | Limit |
|---|---|---|
| Flash | 2 KB, and 1 KB for the layout | 6 KB |
| Static internal RAM | 0 | 64 B |
| Static PSRAM | 0.2 KB | 1 KB |
| Heap during a switch | one saved list, about 3 KB | 4 KB |
| NVS writes | 1 per switch, as now; 1 more if it fails | Same |

## Left out

Auto-Join per network, choosing an order, networks with a sign-in page, sharing passwords, and a second stored enterprise sign-in:
signing in to another enterprise network still replaces the first one's username and trust.

## Tests

- Host: `test_wifi_switch.py` runs `app_wifi_switch()` on the real `wifi_known.c`; `test_muse_wifi_keeper.py` has the keeper's cases.
- Screens: every page of Settings at its top and its end. The settings harness also checks the layout rules.
- Charm: `hil wifi` picks a network that doesn't exist and sees the charm return, with the reason. `hil navigation` holds the buttons in
  Quick Settings.
