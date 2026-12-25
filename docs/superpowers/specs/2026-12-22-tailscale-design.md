# Tailscale: design

The charm joins its owner's Tailscale network from Settings, in official and bench builds. Off until turned on.

## Goals

- The owner's own devices reach the charm, and wireless debugging works from any network (bench builds).
- Sign in with a phone. No key to type, none in the firmware.
- Room stays for later features, and nothing runs while it's off.

**Not in scope:** apps that use the network, exit nodes, being a subnet router, SSH, a custom control server, and other boards.

## Approaches

| Approach | Trade-off |
|---|---|
| **[MicroLink](https://github.com/CamM2325/microlink), pinned and patched (chosen)** | Signs in by QR, enforces the network's access rules, keeps its buffers in PSRAM. An independent beta client: a change in Tailscale's service can break it until we update |
| [TailTiny](https://github.com/Asimmimx/tailtiny) | Fewer static internal bytes, but larger, and its memory figures are for another chip |
| [libtailscale](https://github.com/tailscale/libtailscale) | Tailscale's own, in Go: no build for the ESP32-S3 |

## Design

**One worker.** `charm_tailnet.c` alone calls MicroLink. It connects once the boot guard is healthy and Wi-Fi has an
address, parks when either goes, and never holds Wi-Fi or the charm awake. MicroLink's tasks reuse PSRAM stacks
(`muse_stack.h`), kept after the first use.

**Safety.** `firmware.py` checks the source's SHA-256 and refuses a build without the network's access rules, certificate
checks or Tailscale's own control server, or with logging that could print the sign-in address. The charm forwards nothing
into Tailscale's network (`lwip_hooks/tailnet_forward_guard.h`), and takes from it only what is for the charm itself. A release
has no debugging service for other devices to reach.

**Sign-in.** The QR page is private: no screenshot, no console query. Sign Out erases the three NVS namespaces and
checks that they are empty before it connects again. A new owner's reset waits for the worker to stop, then erases them.

**netif.** WireGuard keeps its state where ESP-NETIF expects its own. `CONFIG_ESP_NETIF_BRIDGE_EN` moves ESP-NETIF's
elsewhere. Without it the charm crashed after sign-in. The build stops if it's missing.

## Screens

The mark is in the top bar while Tailscale is on. The line under Status says what to do next.

| State | Mark | Status | Next step |
|---|---|---|---|
| Connecting | Logo and nine gray dots take turns | Starting, Connecting, Reconnecting | |
| No Wi-Fi | Gray dots | Waiting for Wi-Fi | |
| Connected | Logo | Connected, and the address | |
| Signed out | Logo, error color | Not signed in | Sign In, and scan the code |
| Waiting for approval, removed or expired | Logo, error color | Not approved | Approve it in Tailscale, or sign out and in |
| Failed | Logo, error color | Couldn't connect | Turn it off and on |

## Limits

| | Limit |
|---|---|
| Flash free in the app slot, either build (`firmware.py` refuses less) | 512 KB |
| Internal RAM while off | 3 KB |
| Internal RAM free at its lowest, connected | 40 KB |
| Largest DMA block, connected | 24 KB: the Muse connection needs 16 KB in one piece |
| Devices it can talk to | 16. A larger network is untested |

## Measured

| | release | bench |
|---|---|---|
| Flash free | 828 KB | 700 KB |
| Flash used by Tailscale | 128 KB | 128 KB |
| Static internal RAM | +2.4 KB | +2.4 KB |
| PSRAM for its code and static data | +133 KB | +133 KB |

On the charm (bench build, enterprise Wi-Fi), against the same build with Tailscale off since the start:

| | Connected | Off again |
|---|---|---|
| Internal RAM free | -4 KB | -2 KB |
| PSRAM free | -239 KB | -45 KB |

Since 1.9.0 the client's key cache, the sign-in address, the tunnel's interface and the access rules are in PSRAM. Static internal RAM went from
2,425 to 577 bytes. Internal RAM free on the face, before and after: 68.8 and 71.0 KB with Tailscale off, 65.0 and 67.7 KB connected.

1.10.0, with 64 places, subnet routes, split DNS and the lists on the screen: 69.5 KB off and 68.2 KB connected, never below 48.6 KB. Against 16 places,
connected PSRAM free went from 2,728 to 2,638 KB.

Internal RAM never fell below 53 KB free, and its largest DMA block stayed at 52 KB, with an app, music or a screenshot.
Ten times off and on lost no memory. It connects in 10 to 12 s, 34 s after a restart, and 9 s after Wi-Fi returns.
