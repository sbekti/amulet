---
name: amulet-bench
description: Drive and check the amulet board (Waveshare ESP32-S3-Touch-AMOLED-2.16) on the bench host - flash it, run the device tests (amulet hil), send console words, take screenshots. Use when verifying a firmware change on the real board or writing a device test.
---

# The amulet bench

Everything about driving this charm lives in the repository's root `AGENTS.md`: the bench link and `amulet` commands,
building and installing, console words, the `charm.py` test API, and how to leave the board. Read it first, then:

- `tools/amulet/amulet --wifi doctor` shows the charm is reachable; `amulet doctor` checks the USB setup.
- `amulet --wifi ota` installs the bench build, once the owner approves it; `amulet --wifi hil FEATURE` runs the device
  tests that cover your change.
