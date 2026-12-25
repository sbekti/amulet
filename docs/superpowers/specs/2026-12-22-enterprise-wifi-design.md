# Enterprise Wi-Fi: design

The charm joins WPA2- and WPA3-Enterprise networks that use PEAP-MSCHAPv2, a username and password, from Settings.

## Goals

- Never send the password to a server the owner hasn't trusted.
- Let the owner compare a private CA's fingerprint once, on the charm, without copying a file to it.
- Use almost no internal RAM, which is the tightest resource, and none of the feature's heap on other networks.

## Non-goals

More than one enterprise network at a time, client certificates (EAP-TLS), TTLS, the 192-bit mode, hidden enterprise
networks, an anonymous identity, CA import, setup from the phone, and other boards.

## Failures to avoid

- A look-alike access point that gets the password, or a hash to guess it from.
- An account locked by endless retries with an old password.
- A charm that can't join because its clock isn't set yet.

## Approaches

| What Trust remembers | Trade-off |
|---|---|
| **The CA's SHA-256 and the server's name (chosen)** | Renewed certificates keep working; another server of the same CA is refused |
| The server certificate's SHA-256 | Strictest, but asks again at every renewal |
| A CA file from the microSD card | Nothing to compare by eye, but needs a card, an import screen and more storage |

Android's [Trust on First Use](https://source.android.com/docs/core/connect/wifi-tofu) is the model for the dialog.

## Design

**Join.** There is one join path. PEAP checks the server's certificate before it sends the password, so a join to an
unknown server fails safely and leaves its certificate for the dialog. After Trust, the same join passes. The username
is the outer identity, which PEAP sends unencrypted.

**Check.** mbedTLS checks the chain's signatures, dates and purpose. `wifi_enterprise.c` adds what mbedTLS can't know:
the top certificate the server sent must have the trusted SHA-256, and the server's must carry the trusted name (its
CN, or its first DNS name without one). A server that sends only its own certificate, or one its CA didn't sign, has
that one trusted. Dates count once the clock is set. ESP-IDF attaches the check through `esp_crt_bundle_attach_fn`, an
internal symbol: renamed, the build fails to link; ignored, a private CA is refused.

**Storage.** One JSON string, `wifi_eap`, holds the network's name, the username, the server's name and the SHA-256.
The password stays with the other saved networks'. Signing in to a second enterprise network replaces the
record; forgetting the network erases it, trust included.

**Refusals.** After a trusted server refuses the username and password, the charm doesn't try again until the owner
signs in again or it restarts. A server that can't be reached is retried as usual.

**Memory.** ESP-IDF's EAP task gets its 6 KB stack from a reusable PSRAM slot (`muse_stack.h`), through the task entries
of `g_wifi_osi_funcs`. EAP is on only for a join of an enterprise network.

## Screens

| State | Connection row | Next step |
|---|---|---|
| Certificate new or changed | Check certificate | Tap: Trust Network?, with Trust and Cancel |
| Certificate expired or broken | Server certificate isn't valid | Fix the server |
| Sign-in refused | Check username and password | Pick the network again |

The dialog shows the whole SHA-256, the server, the issuer and the expiry date. It opens by itself once after signing in.
Meanwhile the charm may be back on another saved network, so the enterprise one's page in Known Networks has Check
Certificate too, and Trust picks that network again with its saved password. Cancel keeps it saved, unable to join.

## Limits

| | Limit |
|---|---|
| Internal RAM on another network | 256 B |
| Internal RAM on the enterprise network, at a join's lowest point too | 2 KB |
| PSRAM after the first enterprise join | 8 KB |
| Flash | 45 KB |
| NVS writes | Only on signing in and on Trust |

## Measured

Against the build without the feature:

| | release | bench | release, Tailscale | bench, Tailscale |
|---|---|---|---|---|
| Code | +27.8 KB | +29.2 KB | +28.8 KB | +28.5 KB |
| Constants | +4.0 KB | +4.5 KB | +4.0 KB | +4.0 KB |
| Static internal RAM | +64 B | +48 B | +64 B | +32 B |
| Static PSRAM | +2.2 KB | +2.2 KB | +2.2 KB | +2.2 KB |
| PSRAM reserved for code, in 64 KB pages | 0 | 0 | +64 KB | +64 KB |

On the charm (bench build), five hours after a start and joined to the enterprise network, against the same build on a
WPA2 network soon after a start:

| | WPA2 | Enterprise |
|---|---|---|
| Internal RAM free | 74 KB | 72 KB |
| Its lowest since the start | 61 KB | 60 KB |
| Its largest block | 54 KB | 52 KB |

The EAP task's stack is in PSRAM; 3 KB of its 6.5 KB was used at most.

The release build has 504 bytes of constants left in its last page.
