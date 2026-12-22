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
build adds it from a local file. Without it the app draws its own still mascot.

## Screen

```
 Claude  ● ○            10:24
      [   character   ]
 25%  5-hour    ▓▓▓░░|░░░░░
      Resets in 45m
 40%  Weekly    ▓▓▓▓|░░░░░░
      Resets in 5d 14h
```

- The line on each bar is how much of the period has passed. Green is on pace, amber is faster, red is used up. Words say
  the same.
- Right button, a tap on the name, or a swipe up or down: the other account. Left button: Back.
- After the screen timeout on USB power, a dim look with thin gray numbers. On battery the screen goes dark.

| State | Text | Next step |
|---|---|---|
| No address | Connect your computer | Enter Address |
| First reading | Getting your limits | |
| No Wi-Fi | No Wi-Fi | |
| No answer | Can't reach your computer | Try Again |
| Signed out | Sign in to Claude on your computer | |
| Period not started | Starts with your next message | |
| Old numbers | Gray, with "Updated 25 min ago" | |
