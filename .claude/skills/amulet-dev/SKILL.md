---
name: amulet-dev
description: Use when working on Amulet, the firmware and apps of the Waveshare ESP32-S3-Touch-AMOLED-2.16 charm - planning, writing, refactoring or reviewing an app in apps/ or a firmware feature; a change to a screen, icon, button, swipe, text or sound; a bug; slow or jerky drawing, frame rate, RAM or flash; device, host or screenshot tests; installing on the charm; battery measurements; the App Store or a release.
---

# Amulet development

Make the smallest change that reaches the goal, in code and screens that look as if they had always been there.

Read the root `AGENTS.md` first: commands, console words, the test API, how to leave the board, what needs the owner's
approval. **For an app, read [apps.md](apps.md) before you design, write or review it**: components, gestures, states, speed, memory, and the
checklist for its bar pass.

| Task | Path |
|---|---|
| Feature, app, or a change to how something looks or works | Steps 1 to 6. Skip 2 if it leaves nothing for the owner to decide |
| Bug | Step 1, `superpowers:systematic-debugging`, a failing test (on the charm if only it shows the bug), then steps 3 to 6 |
| Check something on the board | Step 4 |
| Battery and power | `tools/amulet/WIRELESS.md`, "Timed battery measurements" |
| Release, or publish an app | `tools/amulet/OTA.md` |

## 1. Start in a worktree

1. Look for existing work in `git worktree list` and in `HANDOFF.md` (main checkout, not in git). If this work has a
   worktree, ask the owner whether to continue in it.
2. Otherwise branch from local `main`. If `HANDOFF.md` calls its last commit broken or unfinished, ask which commit to use.

       git worktree add .claude/worktrees/NAME -b NAME main

   Enter it with `EnterWorktree` and `path`. With `name` it would start from `origin/main`, which can be far behind.
3. Use the worktree's own `tools/amulet/amulet`: it builds the checkout it is in.

Uncommitted files in the main checkout are someone's work. Leave them there, and ask if yours depends on them.

## 2. Research and design

1. Find how similar apps work on similar devices (Wear OS, Apple Watch, Garmin, InfiniTime, Bangle.js), and the standard
   or platform guideline for each part.
2. Interview the owner with `superpowers:brainstorming`: what it is for, what they expect to see and press, what to leave
   out. Bring what you found and a recommendation.
3. Design the screens by Wear OS rules. `android-skills:wear-compose-m3`, "Component guidance", says which component to use.
   Google has the rules for [layout](https://developer.android.com/design/ui/wear/guides/foundations/common-layouts),
   [type](https://developer.android.com/design/ui/wear/guides/styles/typography) and
   [touch sizes](https://developer.android.com/training/wearables/accessibility). Ignore Compose and Gradle steps: the charm
   draws with LVGL, through `esp32/components/muse_apps/sdk/charm.h` in an app and
   `esp32/components/muse/muse_charm_ui.h` in the firmware.
4. Prefer an app to a firmware screen: it installs and updates by itself.
5. Write `docs/superpowers/specs/YYYY-MM-DD-NAME-design.md`: goals, what is left out, similar apps with links, every state
   with its text, icon and next step, the three buttons, and limits for flash and RAM. Get a design review (step 5) of a complex one.
6. Get the owner's approval before writing code.

## 3. Build

- Build a firmware screen from `muse_charm_list()` or `muse_charm_dialog()`, not by placing text by hand.
- Lists look alike on every screen:
  - Only what can be tapped has a button's look. Information is plain text: `info_row()` in Settings.
  - A label alone is centered; with an icon or a second line it starts at the left. A group's labels all do the same, so a row that
    opens a page gets an icon or a second line.
  - 4 dp between a group's items, 16 between groups: `muse_charm_group()`, or a header if the group needs a name. A note ends its group.
  - What erases, signs out or restarts is a group of its own, after what it is about.
  - `amulet test-ui settings` checks the first two on every Settings page. Add a new page to `PAGES` in
    `esp32/simulator/tests/charm_settings.inc`.
- Reuse what `charm.h` (apps) and `muse_charm_ui.h` (firmware) have, and match the code and screens around yours. What two places need goes there.
- If an app needs something the firmware lacks, add a general call to the app API that other apps can use
  (`esp32/components/muse_apps/sdk/api/README.md`).
- An app is `apps/NAME/NAME.c`. Build it with `amulet app apps/NAME/NAME.c`. `apps.md` lists what else it needs.
- A new icon or API call is part of the firmware, which must be released before the app is published.

## 4. Check

1. On this computer: `amulet test PATTERN` and `amulet test-ui SCREEN...`. Look at every changed screen yourself.
   A screen that no picture shows needs one: nobody sees it drift.
2. On the charm, over Wi-Fi if `amulet --wifi doctor` passes, else over USB. Flash wears out, so make each install count.

   | | Wi-Fi | USB |
   |---|---|---|
   | Firmware | `amulet --wifi ota` | `amulet flash` |
   | App | `amulet --wifi app apps/NAME/NAME.c --install` | `amulet app apps/NAME/NAME.c --install` |

   Before installing firmware, run `amulet protect` in the main checkout and respect its lock: it doesn't cover other
   worktrees. `amulet --wifi ota` switches Custom Update Server by itself, once the owner has entered this computer's address there.
3. Run `hil FEATURE`, take a `shot` of each changed screen, and compare `mem`, and `size` for firmware, with the design's
   limits. Install an app before running its device test. An app that the owner asked for stays on the charm.

## 5. Review

Read the whole diff against `main`: first for bugs, then for what can be shorter, clearer or removed. For an app, go through the checklist
at the end of `apps.md`. Get a subagent's code review of a large change, and always before an app is released.

A review subagent is an advisor. Check its claims; the owner decides. Spawn it with the Agent tool: `general-purpose`,
`model: "opus"`, and `effort: "high"` for a design review or `effort: "medium"` for a code review. Give it the worktree's
full path, the facts, the options and your recommendation, and say that it must not edit, build or touch hardware.

## 6. Finish

1. Remove debug code, unused files and temporary images. Commit in the worktree.
2. Show the owner screenshots, test results, memory, and what you didn't check. Ask before merging.
3. If `main` moved on, rebase and test again. In the main checkout: `git merge --ff-only NAME`. If uncommitted files there
   block it, ask.
4. `ExitWorktree` with `keep`, `git worktree remove .claude/worktrees/NAME`, `git branch -d NAME`. Never force either.
   Ignored files go without a warning, so move out anything worth keeping first.
5. Update `HANDOFF.md`. Releasing or publishing is a separate question for the owner.
