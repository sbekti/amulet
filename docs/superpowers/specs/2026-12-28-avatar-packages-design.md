# Avatar packages: design

An owner's avatars are installed like apps, and stay when the firmware changes. This replaces private firmware builds with art in them.

## Goals

- An avatar stays through every firmware install, development or published, and looks and moves as it did inside the firmware.
- One way to store, list and remove packages. A type says what a package is.
- Every firmware build is the public one.

**Left out:** avatars in the App Store, avatars made only of pictures, more than one in memory.

## What others do

| | Taken from it |
|---|---|
| [Wear OS watch faces](https://developer.android.com/training/wearables/wff) | A package of another type, chosen in a picker, not in the launcher |
| [Linux modules](https://docs.kernel.org/admin-guide/module-signing.html) | Code is loaded only with a valid signature |
| [Zephyr's LLEXT](https://docs.zephyrproject.org/latest/services/llext/index.html) | Code that is loaded while the firmware runs |

## What the owner sees

Settings > Display > **Avatar** always shows, with the name of the avatar in use.

| State | What happens |
|---|---|
| The page | Jolly, then the installed avatars, as radio buttons. One tap chooses |
| An installed one is chosen, usable or not | Below the list, apart from it: **Remove Beaver**. It asks "Remove Avatar?" first. Then Jolly shows |
| Jolly is chosen | No Remove button: it is part of the firmware |
| The chosen one is missing, damaged, unsigned or for another interface | Jolly shows. The choice stays, and works again once the avatar is installed anew |
| The charm restarts after a crash | Jolly shows until an avatar is chosen or installed, or the next restart: a bad avatar can't crash each start |
| Unpaired | Avatars go with the apps |
| Guest Mode | A guest can choose, not remove |

## Approaches

| | Trade-off |
|---|---|
| **Signed code, in packages of the app catalog (chosen)** | Reuses the installer, the storage and Doom's loader. Only the owner of the signing key can make one, and a bug in one can crash the charm |
| Signed code, one file with all avatars | The smallest change, but a second way to install things |
| Pictures only, as watch faces are | Safe from strangers. Needs a format and a player, about 300 KB an avatar, and the mouth no longer follows the voice |
| WebAssembly | Sandboxed, but interpreted, 25 times a second |

## Parts

- **Package:** a WebAssembly file without code, as [Doom's](2026-12-22-doom-design.md). Its manifest has `"type": "avatar"`. The section `gadget.avatar` holds the
  signed module. It isn't `gadget.native`, because firmware erases Doom's data and saved games with any app that has that section.
- **Interface:** `esp32/components/muse/muse_character.h`: a table of `muse_pixel.h`'s functions, and the firmware's math functions for the
  module. Raise `MUSE_CHARACTER_API` with any change to them or to the pose, and build the avatars again. The firmware compares it before it runs any code.
- **Catalog:** an entry can have the type. Avatars count toward its 24 packages. Places in the apps menu count apps only. `>app.list` names avatars apart, under `avatars`.
- **Loading:** on the store's task, before the UI starts or once another is chosen. The change happens under LVGL's lock, when no frame is drawn.
- **Source:** `~/.local/share/amulet/avatar/NAME.c`, a renderer as in `muse_pixel.h`. `amulet avatar --install` builds, signs and installs each.

Firmware before 1.18 lists avatars as apps that don't open. If it changes its list of apps, the type is lost until they are installed again.

## Limits

| | Limit | Measured |
|---|---:|---:|
| Package | 32 KB | 25 KB Beaver, 16 KB Tonberry |
| PSRAM, for the one in use | 40 KB | 33 KB, 20 KB |
| Firmware flash | 8 KB | 1.9 KB |
| Internal RAM that stays in use | 0 | 16 B |
| A frame on Home | as before | 6.1 ms, Jolly in 1.17.0 6.2 ms |
