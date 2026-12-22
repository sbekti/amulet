# Usage limits for Clawdmeter

A service on the computer where you use Claude Code and Codex. It reads your limits from the two signed-in tools and
gives the charm only percentages, reset times and whether a session is working. Sign-ins stay with the tools.

```sh
tools/amulet/amulet usage install ADDRESS   # start it now and at every boot
tools/amulet/amulet usage status            # is it running, and what it answers
tools/amulet/amulet usage uninstall
```

`ADDRESS` is this computer's own:

- **On Tailscale** (`tailscale ip -4`): encrypted, and only your devices reach it. The charm needs Tailscale on.
- **On your home network:** plain HTTP, so others on that network could read the numbers.

Then open Clawdmeter on the charm and enter the address that `install` prints.

It needs Linux with systemd and Python 3.11 or later. To start before you sign in, a user service needs
[lingering](https://www.freedesktop.org/software/systemd/man/latest/loginctl.html): `loginctl enable-linger`.
`install` runs a copy of `usage.py` from `~/.local/share/amulet/usage/`. Run it again to update that copy, or after
moving either tool.

## Where the numbers come from

- **Claude:** `claude -p /usage`, which sends no message and uses no tokens. Its answer is text for people, so wording
  that `usage.py` doesn't know counts as no reading, never as 0%.
- **Codex:** `account/rateLimits/read` of the [Codex app-server](https://developers.openai.com/codex/app-server/).
- **Working:** a session's log on this computer changed in the last 90 seconds.
- **Waiting for you:** optional, below.

The tools run only when the charm asks, at most every 5 minutes and once after a reset. After a failure the wait doubles
from 1 minute up to 30, and the last reading stays with its time.

## When a session waits for you

`tools/amulet/amulet usage hooks` prints what to add to the settings of
[Claude Code](https://code.claude.com/docs/en/hooks) and [Codex](https://developers.openai.com/codex/hooks). Each hook
tells the service that a session asks something, or that you haven't answered for a minute after its turn. The wait ends
when the session goes on, or after 10 minutes. Sessions of an account in another `CLAUDE_CONFIG_DIR` or `CODEX_HOME` don't
count, as their limits aren't the ones on the screen. The service keeps nothing but the session's log path and the time.

The hooks contain the address that the service listens on, which on Tailscale can be `127.0.0.1`. After `install` with
another address, run `usage hooks` again and change both settings. On a home network address the service takes hooks from
this computer only. Through Tailscale it can't tell your devices apart, so any of them could send one.

## The answer

`GET /usage` on port 4557 answers in lines of whole numbers, so the charm needs no parser. Times are Unix seconds.

```text
1 1797970427 -18000                          version, now, seconds from UTC here
0 1797970400 1 37 1797991800 42 1798466400   Claude
0 1797970400 0 0 0 63 1798463535             Codex
```

Each account's line has:

1. its state: 0 read, 1 signed out, 2 not read yet
2. when it was read
3. what its sessions do: 0 nothing, 1 work, 2 wait for you
4. the 5-hour limit: percent used and when it resets
5. the weekly limit: percent used and when it resets

A percentage of -1 means that the plan has no such limit. A reset of 0 means that the period hasn't started.
