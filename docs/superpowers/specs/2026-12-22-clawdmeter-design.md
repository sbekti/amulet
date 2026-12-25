# Clawdmeter: design

Clawdmeter shows how much of your Claude and Codex limits you have used, when they reset, and a character that reacts to
your work.

## Goals

- Real numbers for both accounts, readable across a desk. When they are old, the screen says so.
- One design and one code path for Claude and Codex.
- Almost no cost to the firmware: at most 3 KB of flash and 16 bytes of internal RAM, and no PSRAM while closed.
- Safe on an AMOLED screen that stays on.

**Not in scope:** several accounts, spending limits, themes, keyboard shortcuts, and general network access for apps.

## Approaches

| Approach | Trade-off |
|---|---|
| **A service on your computer, which the charm asks (chosen)** | Sign-ins never leave the computer. Needs a computer that stays on |
| The charm asks Anthropic and OpenAI | No computer, but it would hold both sign-ins and have to renew them |
| The computer sends over Bluetooth, as [Clawdmeter](https://github.com/HermannBjorgvin/Clawdmeter) does | The charm's Bluetooth belongs to the phone |

## Design

**Service.** `tools/amulet/usage/usage.py`. Its README describes the sources and the answer.

**Firmware.** An app that uses the `usage` device reads `/usage` with `file_read`, as Music reads its songs. The App
Store's task downloads it, at most 1 KB, with the App Store's limits. The device has one action, which asks for the
address with the charm's keyboard. The address is stored with the settings.

**App.** `apps/clawdmeter`. It knows what the numbers mean, so a change to them needs no new firmware.

**Characters.** The official art is Anthropic's and OpenAI's, so it isn't in this repository or the App Store. A private
build (`amulet clawd`) downloads and packs it outside the repository, and is an app of its own. Without it the app draws a
still mascot. Scenes are packed with DEFLATE and unpacked one at a time. The canvas has the art's own pixels, and LVGL
enlarges it 3 or 4 times.

| | Measured |
|---|---|
| Firmware flash, release | 968 bytes |
| Firmware internal RAM | 0 |
| App | 8.3 KB, or 29 KB with both characters |
| App memory | the one 64 KB page every app gets, and 6 KB for the canvas |

**Moods.** Working and waiting come from the service. Too fast, used up and a reset come from the numbers. On the dim
screen the character walks a few steps a minute, so it never stands on the same pixels for long.

## Screen

```
                     10:24
  [ character ]      Claude
                      ● ○
 25%                 5-hour
 ▓▓▓▓▓░░░░░░░░░░░░░░|░░
 Resets in 45m
 40%                 Weekly
 ▓▓▓▓|▓▓▓░░░░░░░░░░░░░░
 Resets in 5d 14h  Too fast
```

- The line on each bar is how much of the period has passed. Green is on pace, amber is faster, red is used up. "Too fast" and
  "Used up" say the same.
- Three pages: swipe left for Codex, then for the computer, and right to go back. Right button, a tap on the name, or a
  swipe up or down: the other account. Left button: out of the app, or back from the computer's page.
- The computer's page is the screen for a missing or silent computer, with one more state. So the address can be changed at any time, also
  while old numbers cover its button. The app opens with an account, never with this page.
- When a session starts to wait, its account comes up, a dim screen lights, and the charm chimes once.
- The time follows the charm's 24-Hour Time setting, through `sys_info(INFO_CLOCK_24H)`.
- After the screen timeout on USB power, a dim look with thin gray numbers. On battery the screen goes dark.
  Without a reading there is no battery, so that counts as USB power.

| State | Text | Next step |
|---|---|---|
| No address | Connect your computer | Enter Address |
| First reading | Getting your limits... | |
| No Wi-Fi | No Wi-Fi | Turn it on in Settings |
| No answer | Can't reach your computer | Try Again, Address |
| The computer's page, with an answer | Connected | Change Address |
| Signed out | Signed out | Sign in again on your computer |
| Period not started | Not started yet | |
| Old numbers | Gray, with "Updated 25m ago" | |
| A session waits | "Needs you" in place of the time | Answer it on your computer |
