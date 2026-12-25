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

**Settings.** MicroLink hands `DNSConfig` from the network's settings to `esp32/main/tailnet_dns.c`. Absent means unchanged, or none in the first settings of a
connection. The table holds 4 domains with 2 IPv4 servers each; more are left out, with a line in the log. A domain without servers is for Tailscale's own
resolver, which the charm lacks, and is ignored. A domain whose servers the charm can't use (`https://`, IPv6) is kept, and its names fail. When Tailscale goes off, the table is
cleared.

**Which lookups.** The hook takes a name in one of the domains, compared by whole labels and without case. The longest domain wins. It does so only while the
way to one of its servers is the tunnel. Otherwise the lookup goes on as without Tailscale. A name it took but can't ask for (too long, or for an IPv6
address only) fails.

**The lookup.** One UDP socket for its duration, bound to the tunnel, with a random port and ID. If the tunnel goes, no question leaves by another way. It asks for an IPv4
address after 0, 1, 3 and 6 s, turning to the other server each time, and gives up at 8 s. A question that can't be sent counts as lost, because the first one can come while
the tunnel opens a session, and a lost handshake is repeated after 5 s.

**The answer** counts only from a server and port that were asked, with the same ID and the question repeated. It takes the first IPv4 address in it, past
any aliases. "No such name" and an answer without an address end the lookup at once. A server that refuses gives way to the other.

**Two places** each hold a lookup that runs or the answer of one. An answer is kept for its time to live, between 30 s and 1 h, because Clawdmeter asks every 5 s. A third
lookup at once fails. New settings end the lookups that run and drop the answers.

**Threads.** The hook, the socket, its timer and the change of settings all run under lwIP's core lock. A caller waits without a time limit, so one function ends
every lookup, and it calls back exactly once.

## Limits

- While Tailscale is off or connecting, these names go to the current network's DNS in clear, as they always did, and that network can answer them. Refusing them
  would break home, where the router's DNS answers them.
- At home with Tailscale on, the names are asked through the tunnel too. If the owner's server is down, they fail, as they do at home without Tailscale when the router
  forwards them to the same server.

## Memory

| | Measured |
|---|---|
| Internal RAM, static | none |
| PSRAM, static | 632 bytes |
| Flash, and PSRAM while it runs from there | 2.3 KB |

## Verification

- `tests/test_tailnet_dns.py`, on ESP-IDF's own lwIP: which names are taken; the order of tries; answers that are short, forged, late, without an address or for another
  question; the kept answer; settings that change and a tunnel that goes during a lookup; random bytes as answers. With sanitizers.
- On the charm, from a phone's hotspot: Clawdmeter by name, another name through the hotspot's DNS, and both with Tailscale off.
