# Tailscale subnet routes: design

With Tailscale on, the charm reaches networks behind the owner's [subnet routers](https://tailscale.com/docs/features/subnet-routers). Clawdmeter keeps one
address at home and elsewhere, and so does all that the firmware fetches for an app. Apps still get no network access of their own.

**Not in scope:** exit nodes, IPv6 routes, being a router, and names (split DNS has its own design).

## Design

| Part | Change |
|---|---|
| Peer list (`ml_coord.c`) | Reads `AllowedIPs`: the networks for which a peer is now the primary router |
| Tunnel (`wireguard-filter.c`) | One table of 8 networks for all peers, 4 for one. The longest match wins, for sending and for accepting |
| Which way out (`ml_tunnel.c`, `lwip_hooks/tailnet_route.h`) | What no local network has goes into the tunnel, if a peer has it |
| Tailscale's own packets | Its two UDP sockets are bound to Wi-Fi, or they'd enter the tunnel that they carry |
| Sessions (`wireguardif.c`) | Traffic to a peer without a session opens one. Before, only a direct ping or the peer did, so a peer behind a relay stayed out of reach |
| Direct paths (`ml_wg_mgr.c`) | Traffic to a device without a session also looks for a direct path. The charm has one relay, and relays don't pass packets to each other, so this is the only way to most routers |
| Places (`ml_wg_mgr.c`) | The charm keeps 64 peers, 1.5 KB of PSRAM each. When they are taken, a router takes the place of a device without a session, and keeps its own |

- **Always on with Tailscale**, as on phones. No switch.
- **Private ranges only** (10/8, 172.16/12, 192.168/16), so no route can take the connections to Tailscale's servers.
- **The local network wins.** On a foreign network with the same range as home, home can't be reached.
- **Tailscale's own addresses** (100.64/10) go the same way. While no peer has a session the tunnel's link is down, and lwIP then passes over the tunnel's own
  network. The first packet has to get through to open a session.
- **Name servers stay outside the tunnel.** Without them Tailscale couldn't connect again.
- **Only the charm's own packets** enter the tunnel (`lwip_hooks/tailnet_forward_guard.h`).
- **The table changes under lwIP's core lock**, which its readers hold. The one other reader is the task that changes it. So it needs no lock of its own.

lwIP asks its routing hook *before* it looks at the local networks when a socket gives its address, even an empty one. The hook answers only
the other question, from `ip4_route()`. Otherwise home traffic would go into the tunnel at home.

## Screen

Settings, Tailscale has what Tailscale's own apps show, as far as the charm has it:

| Row | Shows |
|---|---|
| Status, and a line under it | "Only 64 of 70 devices fit." when that is so |
| Devices | How many are online. Its page: name, address, and Direct or Relayed connection while in use, else Online or Offline |
| Networks | Its page: each network and its router |
| DNS | Its page: each domain with servers of its own, and these |
| Sign-In Expires | In how many days |

The three pages are one, with other rows. `charm_tailnet.c` copies the lists once a second, so the screen never waits for the network.

## Limits

- A foreign network can claim the home range, and while the tunnel is down the traffic goes to the foreign gateway. An address alone never proves that the
  other side is home: what is secret needs TLS.
- A router that can be reached through a relay only, and whose relay isn't the charm's, stays out of reach.
- With more than 8 networks in all, those that found no room stay out until their router's next full record.
- The first packet of a session is lost, and TCP sends it again after about 3 s.

## Memory

| | Cost |
|---|---|
| Internal RAM | none |
| PSRAM, connected | 1.5 KB for each of the 64 places, 96 bytes for the networks. 192 KB while the list of devices arrives |

## Verification

- `tests/test_tailnet_forward.py`, on ESP-IDF's own lwIP: which way packets go at home and elsewhere, and what is never forwarded.
- `tests/test_microlink_routes.py`, on MicroLink as patched: two real WireGuard ends exchange packets for a network behind one of them. Withdrawn routes, a
  removed peer, lost and repeated handshakes.
- No host test covers `ml_coord.c` and `ml_wg_mgr.c`: reading `AllowedIPs`, the places, looking for a direct path, and the sockets bound to Wi-Fi. The trial on the charm does, but for a
  full table.
- On the charm, from a phone's hotspot: Clawdmeter at its home address, and internal RAM before and after.
