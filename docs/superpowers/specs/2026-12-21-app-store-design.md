# App Store: design

An App Store on the Waveshare ESP32-S3-Touch-AMOLED-2.16 charm: browse, install and update WebAssembly apps published
as GitHub release assets. Until now apps reached the charm only over USB (`amulet app SRC.c --install`) or from Muse's
VM (`app.install`).

## Goals

- Browse, install, update, open and remove apps on the charm, over Wi-Fi, without a phone or computer.
- Publish apps without a firmware release.
- Cost almost nothing while the store is closed. Flash and RAM are reserved for Tailscale.

## Non-goals

Third-party catalogs, app signing, permission prompts, accounts, ratings, search, screenshots, categories, automatic
updates and new Muse commands. There is one publisher, the repository's owner.

## Approaches

| Approach | Trade-off |
|---|---|
| **One `app-store` prerelease in this repository (chosen)** | Apps stay beside their SDK and update without firmware. The list is replaced in place; git keeps its history. |
| A separate apps repository | Cleaner release history, but a second repository and an SDK version to keep in sync. |
| Inside each firmware release | Least to build, but every app change needs a firmware release. |

The shape follows similar devices. [Tactility](https://github.com/TactilityProject/Tactility) browses, installs and
updates apps on an ESP32. [Bangle.js](https://github.com/espruino/BangleApps) generates `apps.json` from each app's
metadata. [Flipper Zero](https://github.com/flipperdevices/flipper-application-catalog) builds its catalog from source.

## Publishing

```
apps/*/  --Publish Apps workflow-->  release "apps": apps.json + <sha256>.wasm
                                              | HTTPS
Apps menu > App Store > details > Install --> existing installer --> "apps" partition
```

The workflow is started by hand on `main`. The release is a prerelease and never the latest: the charm finds firmware
through `releases/latest`, and a prerelease cannot take that place
([GitHub's releases API](https://docs.github.com/en/rest/releases/releases)).

```json
{"version":1,"apps":[{"id":"pomodoro","name":"Pomodoro","description":"Focus for 25 minutes, then take a break.",
  "icon":"timer","color":"red","api":"1.7","bytes":6223,"sha256":"..."}]}
```

- Every field comes from the built app. `description`, up to 60 characters, is a key in the app's own `GADGET_MANIFEST`. The
  firmware and `sdk/build.py` ignore keys they don't know, so the app API doesn't change. Its length keeps an app's main
  button on its first screen.
- A file is named by its SHA-256, as on the charm. App files are uploaded first and `apps.json` last, so the list never
  names a missing file. Old files stay, so a charm holding an older list can still install from it.
- Apps have no version numbers. An installed app whose SHA-256 differs from the list's has an update.
- The list holds at most 24 apps, the charm's own limit, in at most 8 KB.
- GitHub's [immutable releases](https://docs.github.com/en/code-security/concepts/supply-chain-security/immutable-releases)
  lock a release's files as it is published, and this repository uses them for its firmware. The `app-store` release was
  published with the setting off, so `apps.json` can be replaced in place. The Publish Apps workflow never creates the
  release: with the setting on, an empty one would lock, and GitHub never frees its tag name.

Anyone who can publish to the repository can publish apps. The hashes catch damage, not a stolen account. Reconsider
signing if anyone else contributes apps.

## On the charm

- **Address:** `https://github.com/sbekti/amulet/releases/download/app-store`, or the Custom Update Server when it is on, so
  apps can be tested before they are published. Only that server may use HTTP.
- **Download:** one bounded GET with `esp_http_client` and the certificate bundle, a 10 s socket timeout and an overall
  deadline. ESP-IDF 6.0.3 refuses a redirect from HTTPS to HTTP.
- **Install:** `muse_apps_catalog_install()` as it is, with the list's SHA-256 as `want_sha256`. A failed download or
  check leaves the installed app and its saved state as they were.
- **Task:** the store task that already does every install, on its 8 KB PSRAM stack. `image_fetch.c` uses the same size
  for HTTPS. Opening an app waits while a list or an app downloads; the timeouts bound the wait.
- **Memory:** an app download allocates the size the list gives and refuses any other. The JSON is freed once parsed. The
  parsed list is allocated for the apps it has and freed when the store closes. It is never written to flash, so
  browsing wears nothing.
- **Validation:** an entry with a bad id, hash or size is skipped.
- **Gate:** `CONFIG_MUSE_APPS_ONLINE`, for the charm only. Other boards build as before.

## Screens

The screens follow Wear OS Material 3 through the parts in `muse_charm_ui.h`: a list header, full-width tonal buttons
with a large icon, a label and a secondary label, and one filled button for the main action. Type, colours and touch
targets come from those parts.

```
      Apps                  App Store                 Pomodoro
 ( ● Pomodoro   )     ( ● Pomodoro       )               ●
 ( ● Clawdmeter )     (   Update available)     Focus for 25 minutes,
 ( ▣ App Store  )     ( ● Clawdmeter     )       then take a break.
 ( ⚙ Settings   )     (   Installed      )              6 KB
                                              (  ↓  Update       )
                                              (  ▷  Open         )
                                              (  🗑  Remove       )
```

An installed app also has Open and Remove under its main button. One request runs at a time: during a download, every
other button that would wait for it is disabled.

| Situation | Text | Button and icon |
|---|---|---|
| Loading the list | Getting apps... | none |
| Not installed | the app's description | Install, `download` (new) |
| Installed | Installed | Open, `play_arrow` |
| Update available | Update available | Update, `download` |
| Working | Installing... or Updating... | disabled |
| Finished | Installed or Updated | Open, `play_arrow` |
| Needs newer firmware, for its API, icon or colour | Needs newer charm software. | Update Charm, `settings`: opens Settings > System |

A message says what happened, then what to do, without repeating its button. On an app's page it takes the place of the
description, so the button stays in view.

| What went wrong | Text | Button and icon |
|---|---|---|
| No Wi-Fi | Your charm isn't connected to Wi-Fi. Connect to see the apps. (or: to get this app) | Wi-Fi Settings, `wifi` |
| No answer from GitHub | The App Store isn't answering. Check that your Wi-Fi has internet. | Try Again, `refresh` |
| No answer from a Custom Update Server | Your custom server isn't answering. Check that it's running and that this Wi-Fi can reach it. | Try Again |
| An answer without the list or app | The App Store isn't working right now. Try again later. | Try Again |
| Cut off, or over 30 s | The download stopped partway. Check your Wi-Fi connection. | Try Again |
| Wrong size or SHA-256 | The download was damaged, so nothing was installed. | Try Again |
| The listed version is gone | There's a newer version of this app. Refresh to get it. | Refresh, `refresh` |
| Too little memory | Your charm is busy right now. Give it a moment. | Try Again |
| No room | There's no room for this app. Remove one you don't use first. | Try Again |
| 24 apps installed | Your charm is full, with 24 apps. Remove one you don't use first. | Try Again |
| Couldn't write the app | Your charm couldn't save this app. Restarting the charm may help. | Try Again |
| Refused by the installer | This app couldn't be installed. Try again later. | Try Again |
| Won't open | This app couldn't open. If it happens again, restart your charm. | Open, `play_arrow` |
| Its file was damaged on the charm | This app was damaged, so your charm removed it. Install it again. | Install, `download` |

- The App Store row uses Material's `storefront` (new). Apps keep the glyph and colour they have in the Apps menu.
- Remove uses the Apps menu's "Remove App?" question. Holding a row in that menu still works.
- Swipe back, or the second button, goes from details to list to Apps. The list keeps its scroll position.
- Swipe home and the 30 s idle close work as in the Apps menu, except that a running download keeps the screen open.
  Leaving doesn't cancel an install: open the App Store again and it's still shown, and so is how it went.
- One screen exists at a time: its widgets are freed before the next is built.
- An app Muse made with the same id as a store app is replaced only when the person taps Update.

## Cost

Measured by building all four profiles before and after:

| | Release | Bench | Release + Tailscale | Bench + Tailscale |
|---|---:|---:|---:|---:|
| Code | +4,844 B | +4,680 B | +4,752 B | +4,820 B |
| Constants and icons | +2,784 B | +2,768 B | +2,784 B | +2,768 B |
| Signed image, padded to 64 KB | 0 | 0 | 0 | 0 |
| PSRAM reserved for code, in 64 KB pages | 0 | 0 | 0 | 0 |
| Static PSRAM | -4,520 B | -4,520 B | -4,520 B | -4,520 B |
| Static internal RAM | +64 B | +80 B | +80 B | +48 B |
| Code that still fits the current pages | 9.3 KB | 24.5 KB | 40.5 KB | 54.9 KB |

Static PSRAM falls because the launcher kept a second copy of the installed apps only to notice changes. A revision number
from the store replaces it. HTTPS, certificates, JSON and the UI parts were already linked.

While it is in use, with the store's own code in Espressif's ESP32-S3 emulator and the release build's TLS, network and
memory settings, over Ethernet rather than Wi-Fi:

| | Internal RAM, peak | PSRAM, peak | Kept afterwards |
|---|---:|---:|---:|
| Loading the list from GitHub | 2.7 KB | 55 KB | the list, about 0.3 KB an app |
| Installing Pomodoro from a local HTTP server | 2.5 KB | 18 KB | 0 |
| Downloading 54 KB through GitHub's redirects | 2.7 KB | 116 KB | 0 |
| 20 rounds of open, remove, install and close | | | 0 |

The store task's 8 KB stack kept at least 2.1 KB free throughout. The screens add at most 6.4 KB of PSRAM to what the Apps
menu uses with four apps listed, measured in the 64-bit simulator, whose pointers are twice the charm's. With 24 apps that
is about 45 KB, an estimate.

On the charm, with the bench build, Wi-Fi and both Muse links up:

| | Tailscale off | Tailscale connected |
|---|---:|---:|
| Internal RAM free, App Store closed | 61,755 B | 57,659 B |
| Internal RAM free, App Store open with two apps | 61,755 B | 57,695 B |
| Lowest internal RAM free since the restart, downloads included | 48,387 B | 46,579 B |
| Lowest free stack of the store task: HTTP, then HTTPS to GitHub | 3,252 B | 2,676 B |

After seven rounds of open, install, remove and close, internal RAM was the same to the byte and PSRAM was 208 B higher.
The other rounds ran in the emulator, which spares the charm's flash. The list took 0.4 s from a local server, and an
install about 1 s.

## Limits

- Signed image size and reserved code pages stay the same in all four profiles: release and bench, each with and without
  Tailscale. At most 9 KB of code and 4 KB of constants.
- No new task, no larger stack, no new library and no static buffers. Raise the stack, by 2 to 4 KB of PSRAM, only if
  less than 1.5 KB of it stays free during a download.
- A download starts only if it leaves the 16 KB DMA reserve that Noise needs to send, and passes the memory check
  `image_fetch.c` makes for HTTPS.
- Free memory returns to its starting level after 20 rounds of open, install and close, run in the emulator: repeated
  installs wear the charm's flash.

## Verification

- **Host:** the catalog tool (`tools/amulet/test_apps.py`); the list's parser with valid, malformed, oversized,
  duplicate and newer-API entries (`test_app_store.py`); downloads, redirects, failures and closing mid-request against a
  scripted server (`test_app_online.py`). An unchanged app builds to the same SHA-256.
- **Screens:** the simulator's `amulet_apps flow` works them with a finger, and `amulet test-ui` compares eleven of them with
  reference images.
- **Size and memory:** `amulet size` for the four profiles. `amulet mem --json` with the store closed, open, downloading
  and after 20 rounds, with both links up. Repeat with Tailscale running before shipping that profile.
- **On the charm, from a local server:** list, install, open, update with saved state kept, remove. Then Wi-Fi off, a
  server that stops mid-download, a wrong hash, and leaving during an install.
- **On the charm, from GitHub:** an install through the real redirects. `releases/latest/download/amulet-s3-216.bin` still
  returns the firmware.
- **Hardware test:** one `store` journey opens the list and an app's details, then goes back. It installs nothing.
