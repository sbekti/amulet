# Tailscale relays: design

With Tailscale on, the charm reaches the owner's devices also where direct connections are blocked, as in some hotels and offices. Then
[Tailscale's relays](https://tailscale.com/kb/1232/derp-servers) (DERP) carry the traffic, still encrypted from end to end.

**Now:** MicroLink knows one relay, Dallas. A relay delivers only to devices that are connected to it, and most of the owner's routers are at others. So without
a direct connection the charm can't open a session with them, and subnet routes and split DNS fail.

**Not in scope:** relays over IPv6 only, relays run by the owner's own devices (peer relays), a relay chosen by hand.

## Approaches

| Approach | For and against |
|---|---|
| **The nearest relay, and up to two more while needed (chosen)** | As Tailscale's own client, with a limit. The owner's DNS server and router are at two different relays, and both stay open |
| The nearest, and one more | Less memory, but those two would close each other, with a new TLS handshake each time |
| One relay, moved to where the traffic goes | Least memory, but others can't find the charm while it moves, and Tailscale has to tell them each time |

## Design

The rules come from Tailscale's [`netcheck.go`](https://github.com/tailscale/tailscale/blob/main/net/netcheck/netcheck.go) and
[`derp.go`](https://github.com/tailscale/tailscale/blob/main/wgengine/magicsock/derp.go).

| Part | Change |
|---|---|
| Nearest relay (`ml_coord.c`) | For each connection to Tailscale's server, once the list of relays is there: a [STUN](https://www.rfc-editor.org/rfc/rfc8489) request to one address of each region, three times within a second. The fastest answer of each counts, and the fastest region wins. The last one stays unless the new one is over 10 ms faster and takes under 2/3 of its time, or while it is connected and only its answers are missing |
| UDP blocked | No answers: the last relay since the start, else the first one in the list. Traffic to a device goes through *its* relay, so this costs no speed |
| Telling Tailscale | The charm reports its choice when it registers and when it changes, with or without STUN's answer. The server's older value doesn't replace it |
| Connecting (`ml_derp.c`) | At most 5 s for TCP. After a failure the region's next server, then the next region, with growing pauses, and never giving up. After an outage, when the charm has measured again, at once |
| Which relay (`ml_relay.c`) | For a packet without a direct path: the open one of the device's region, else the one it was heard on in the last 60 s, else its region's is opened |
| What opens one | Handshakes and data. Searches for direct paths and keepalives use an open one, or are dropped |
| Closing | 60 s after the last handshake or data. A third region takes the place of the least recently used, but not of one used in the last 10 s |
| Back to direct | While a relay carries a session, the charm asks the device every 15 s to try a direct path |

- **One task for each connection.** Connecting blocks, and a relay that hangs mustn't stop the others. An idle one waits on its queue.
- **`ml_relay.c` only decides.** It has no sockets, tasks or time of its own, so the host can test it.
- **One writer for each thing.** The coordinator owns the choice of the nearest relay. The WireGuard manager owns the devices, and publishes each one's region for
  the sender, which can run on lwIP's thread and so never waits. A server's name is copied before use, because a new list can arrive meanwhile.

## Screen

| Where | Shows |
|---|---|
| Settings, Tailscale, a new row Relay | "New York City, 12 ms". Without an answer to STUN only the city. "Not connected" while there is none |
| Devices, while in use | "Direct connection, 21 ms" or "Through Ashburn, 48 ms". Without a time until the first answer |

The times come from pings that already run. The row is text: nothing to press.

## Developer

`>tailnet.relay=1` makes the client ignore all UDP that arrives, so nothing direct works. It ends with `=0`, after 15 minutes or with a restart. `>tailnet.relay?` tells
it, and each open relay.

## Limits

- After a restart on a network that blocks UDP, devices reach the charm through the first relay in the list until it has measured elsewhere.
- Three regions at once. A fourth waits until one was idle for 10 s.
- A device that moves to another relay can be out of reach for up to 60 s.
- The first packet to a new relay waits for its connection, 1 to 2 s.

## Memory

| | Limit |
|---|---|
| Static internal RAM | none more |
| Internal RAM free at its lowest, three relays open | 40 KB, and a 24 KB DMA block |
| PSRAM with direct paths only | no more than 1.10.0 |
| PSRAM for each extra relay, while open | 40 KB: two 16 KB TLS buffers and the connection |

The two extra task stacks stay. The relay list, a third of its size, and stacks cut to their measured use pay for them. Waiting packets are in PSRAM.

## Verification

- `tests/test_microlink_relays.py`: the choice and its thresholds, blocked UDP, failing over, which relay a packet takes, what opens one, closing and making room.
- `ml_derp.c` against a small relay on the host, also under ThreadSanitizer: one that accepts and stays silent, a refused first server, a frame cut short, a
  packet that waits for the connection, closing while something is sent, an extra one failing while the nearest stays up, stopping in each state.
- `tests/test_charm_tailnet.py` and pictures for both screens.
- On the charm, from a phone's hotspot with `>tailnet.relay=1`: Clawdmeter by name, through both routers' relays. Memory after 20 times opening and closing.
- Not tested: a network that really blocks UDP.
