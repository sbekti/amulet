---
name: xiaomuse-bench
description: Drive and check the xiaomuse board (Waveshare ESP32-S3-Touch-AMOLED-2.16) on the bench host - flash it, run the device tests (xm hil), send console words, take screenshots. Use when verifying a firmware change on the real board or writing a device test.
---

# The xiaomuse bench

Everything about driving this watch lives in the repository's root `AGENTS.md`: the bench link and `xm` commands,
building and installing, console words, the `watch.py` test API, and how to leave the board. Read it first, then:

- `tools/xiaomuse/xm doctor` checks the setup; `xm console '>status'` shows the watch is reachable.
- `xm flash` installs the bench build; `xm hil -k NAME` runs the device tests that cover your change.
