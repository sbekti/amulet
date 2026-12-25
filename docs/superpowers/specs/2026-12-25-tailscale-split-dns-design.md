# Tailscale split DNS: design

With Tailscale on, names in a domain that the owner gave to servers of their own
([split DNS](https://tailscale.com/docs/reference/dns-in-tailscale)) work on the charm anywhere. Clawdmeter then needs one address, such as
`computer.corp.example.com`: at home the router's DNS answers it as before, elsewhere the owner's server does, through the tunnel.

**Not in scope:** MagicDNS names, search domains (short names), global resolvers, DNS over HTTPS, IPv6 answers and servers.

## Approaches

| Approach | Trade-off |
|---|---|
| **A small resolver behind lwIP's `LWIP_HOOK_DNS_EXTERNAL_RESOLVE` (chosen)** | Other lookups don't change at all. Needs its own query and answer, about 200 lines |
| Put the server among lwIP's own | lwIP picks a server by order, not by name: every lookup could go there, and these could go elsewhere |
| A DNS proxy on the charm, as Tailscale's 100.100.100.100 | Handles every client alike, but every lookup depends on it, and it needs a task and sockets all the time |

## Design

**Settings.** MicroLink hands `DNSConfig` from the network's settings to `esp32/main/tailnet_dns.c`. Absent means unchanged. An empty one clears the
table. The table holds 4 domains with 2 IPv4 servers each. Others are left out, with a line in the log.

**Which lookups.** The hook takes a name that is in one of the domains, compared by whole labels and without case; the longest domain wins. It takes it only while the way
to the server is the tunnel, or a local network. Otherwise the lookup goes on as without Tailscale: at home that is the router's DNS, which knows the names too.

**The lookup.** One UDP socket for its duration, with a random port and ID. It asks for an IPv4 address after 0, 1, 3 and 5 s, turning to the other server each
time, and gives up at 8 s. The first question can be lost while the tunnel opens a session. Two lookups can run at once; a third fails at once.
Once a server was asked, the name never goes to another resolver.

**The answer** counts only from the address and port that were asked, with the same ID and the question repeated. It takes the first IPv4 address in it, past
any aliases. Every length and compressed name is checked against the packet, and a name's jumps are bounded. "No such name" ends the lookup at once.
The last two answers are kept for their time to live, between 30 s and 1 h, because Clawdmeter asks every 5 s. New settings, or Tailscale going off, drop them.

**Threads.** The hook, the socket and its timer all run under lwIP's core lock. The settings are changed under it too, so there is no other lock.

## Memory

| | Limit |
|---|---|
| Internal RAM | 0 static. A lookup's socket and timer, about 100 bytes, while it runs |
| PSRAM | 1 KB, static |
| Flash | 3 KB |

## Verification

- `tests/test_tailnet_dns.py`: which names are taken; the order of tries; answers that are short, forged, looped, late, without an address or for another
  question; the kept answer; settings that change during a lookup. With sanitizers, and random bytes as answers.
- On the charm, from a phone's hotspot: Clawdmeter by name, another name through the hotspot's DNS, and both with Tailscale off.
