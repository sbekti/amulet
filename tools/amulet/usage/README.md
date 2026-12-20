# Charm usage collector

Run from this directory with Python 3.11+, OpenSSL and the signed-in CLIs on PATH.
The charm preview is offline. The endpoint is for testing the transport.

- Run `python3 collector.py codex` to read the current account limits through
  [Codex app-server](https://developers.openai.com/codex/app-server/).
  A user timer can run this command every five minutes.
- Prefix an existing [Claude Code status line](https://code.claude.com/docs/en/statusline)
  command with `python3 /absolute/path/to/collector.py claude | `. It passes the
  original input through and saves only the quota windows. Keep the last reading's
  timestamp when no limits are present. An idle client may have stale data.
- Run `python3 provision.py LAN_IP` once using the server's private IPv4 address.
  Keep the resulting directory private. The key and certificate stay on Linux.
  The device header includes a copy of the public certificate and a bearer token.
  Never commit it or distribute a firmware image built with it.
- Run `python3 collector.py serve --bind LAN_IP --config ~/.config/muse-gadgets/usage`
  on a trusted LAN. Restrict TCP 8443 to the charm. Stop the process to disable access.
  Rotate by provisioning a new directory and replacing the device credential.

`GET /v1/usage` requires HTTPS and a Bearer token. The version 1 JSON response
has the server's Unix time in seconds, local UTC offset in seconds and optional
`claude` and `codex` entries. Each has an observation time and up to two windows
with length in minutes, percentage used and reset time in Unix seconds. Absent
readings are unknown. Past resets require a new reading.
