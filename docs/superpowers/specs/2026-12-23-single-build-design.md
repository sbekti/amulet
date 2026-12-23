# One build: design

Amulet has two builds, bench and release. From 1.5.0 there is one, so what is tested is what people get.

## Goals

- One configuration, one image, one set of commands to build and test it.
- Debugging works as on Android: in every device, [off by default](https://source.android.com/docs/compatibility/16/android-16-cdd),
  and turned on by its owner in Developer.
- Less code than before. No new settings, and few changes to code shared with the Muse Gadget SDK.

Not goals: approving each USB computer, new debugging features, changes to other boards' builds.

## Approaches

| | Trade-off |
|---|---|
| **One image, debugging behind Developer** (chosen) | The debug code ships to everyone, 131 KB, so its gate must hold |
| Two images, closer to each other | No debug code ships, but they can still drift apart |
| One image, always open | The least code, and unsafe for a charm that isn't yours |

## What the owner sees

- **Developer** stays the only switch, off by default. On, it allows commands over USB, and **Wireless Debugging** pairs a computer with
  the six-digit PIN, as now. Off, it ends both and forgets the paired computer.
- A charm locked by its passcode refuses debugging until it is unlocked.
- Factory Reset works in every build. The bench build refused it.

## The gate

One function answers whether a debug command may run: Developer is on and the charm isn't locked. The USB console and the wireless
console both ask it, for each command, before anything is dispatched. That includes the single characters (`p`, `d`, `u` and so on).

| Commands | USB | Wi-Fi |
|---|---|---|
| `status`, `version` | Always | When allowed |
| Setup, accounts and networks: today's `cable_only` list | Until the charm is set up, then when allowed | Never |
| The keypad: `wake`, `wake?`, `ui.idle`, `pass`, opening it, and `tap=pass.0` to `tap=pass.9` | Developer on, also while locked | When allowed |
| Everything else | When allowed | When allowed |

The passcode's device tests need the third row. It never reaches Forgot Passcode, which can reset the charm, so `press=` and
`tap=pass.reset` stay refused while locked. `pass clear` goes: the tests unlock with their own code and remove it in Settings.
1.4.0 takes the setup commands over USB at any time, locked too. This closes that. SAFE mode and the Recovery Menu keep their own consoles and don't depend on the gate.

## The build

- `devices/sdkconfig.amulet` turns on the tools: `MUSE_BENCH_IMAGE`, `LV_USE_SNAPSHOT` and `FREERTOS_USE_TRACE_FACILITY` (for
  `>tasks`). Amulet stops using `devices/sdkconfig.muse-bench`, which stays for other boards.
- `firmware.py` has no profiles. The version is `1.5.0` on the commit tagged `v1.5.0`, and `1.5.0+gCOMMIT` anywhere else. Nothing else differs.
- Updates tell a development version by its `+` and by a bit in the image's board descriptor, which must agree. That bit follows
  `MUSE_BENCH_IMAGE` today. It has to follow the version, so that 1.4.0 accepts 1.5.0 and a development build can go back to an official one.
- The release workflow builds and signs this one image.
- Diagnostics drawn on the call screen stay off, as in release today.

## Removed

- **From the image, for good:** `MUSE_GADGET_AUTOMATION`, `MUSE_GADGET_TEST_BUILD` and `MUSE_PAIR_CONFIRM_CONSOLE`. They open Bluetooth commands
  without proof of the owner and skip physical confirmation. `firmware.py` refuses an image that has them.
- `MUSE_CHARM_WIRELESS_BENCH`: wireless debugging is part of `MUSE_CHARM_OTA`, with what the option selected or guarded: TLS-PSK, the linker
  wrappers in `main/CMakeLists.txt` and the heap report in `>tasks`.
- The three refusals of Factory Reset, `>ui.hang`, `>pass clear`, `>pair.demo`, `>options.demo`, and the run-time statistics, which nothing in Amulet reads.
- `--release` in `build`, `flash`, `ota` and `size`, `build-amulet-release`, and the text about two profiles.

The SDK's own code stays, even where Amulet doesn't use it, so its updates still merge.

## Upgrading

- From 1.4.0: Developer keeps its setting. The USB console took most commands without it until now, but with Developer already on
  it gains screenshots and the wireless service can be paired.
- A paired computer stays paired. A key exists only on a charm whose owner turned Developer on and entered the PIN.

## Limits

At least 512 KB of the app slot free. With Developer off, against 1.4.0: free internal memory within 1 KB, no slower start, and the same
sleep current.

## Steps

Each is its own commit, approved before and after.

1. Take the Bluetooth and pairing relaxations out of the bench build, and fix the tests that relied on them.
2. Add the gate for USB and Wi-Fi, with host tests for every row of the table: not set up, Developer off, on, and locked.
3. Merge the builds and delete what is listed under Removed. Test updating from 1.4.0 and back. Measure the limits.
4. Correct the guides, run every test on the charm, and release 1.5.0.
