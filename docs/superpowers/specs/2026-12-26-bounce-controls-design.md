# Bounce's controls: design

How a finger and the right button play Bounce, and what the charm leaves to a game while it plays.

## Goals

- A new player rolls and jumps without reading Help. New players drag, flick and swipe up, and expect the ball to follow.
- One thumb alone can play, and so can a thumb with the right button.
- Nothing interrupts a level by accident: not Muse, when the right button is held to go on jumping, nor Home, when a swipe up starts low.

Left out: tilting, two fingers, a mark under the finger, and any change to the game's rules (`game.h`).

## What similar games do

| Source | What it shows |
|---|---|
| [Apple's guidelines for game controls](https://developer.apple.com/design/human-interface-guidelines/game-controls.md) | Movement starts wherever the thumb lands. Gestures replace buttons over the picture |
| [Leo's Fortune](https://www.appspy.com/leos-fortune/review/) | Slide to move, swipe up to jump. [Some](https://blog.gsmarena.com/leos-fortune-ios-game-review) found it slow to respond |
| [Rolando](https://www.148apps.com/reviews/rolando-royal-edition-review) | Tilt to roll, swipe up to jump |
| [A study of 12 people](https://www.yorku.ca/mack/hcii2022a.html) | Plain buttons for a direction were more precise than a joystick or tilting |

So a slide means left or right at full strength, and its length means nothing.

## Controls while a level plays

| Input | Does |
|---|---|
| Slide left or right 8 dp, from anywhere | Rolls that way until the finger lifts |
| Slide back, without lifting | Rolls the other way at once |
| Flick left or right | Rolls for 21 ticks (164 ms), then the ball slows by itself: a block or two |
| Swipe up 20 dp, the last 12 within 300 ms | Jumps once, however long the swipe. A roll goes on. The next one needs the finger to come down first |
| Swipe up at an angle | Rolls and jumps |
| Tap | Jumps, as the finger lifts |
| Right button | Jumps, and goes on jumping while it is held |
| Left button, or a touch on the bar | Pauses |
| Middle button, or a swipe down from the top edge | As in every app |

- 8 dp is Android's [touch slop](https://developer.android.com/develop/ui/views/touch-and-input/gestures/viewgroup): less is a finger that rests.
- A direction counts if the finger goes more than half as far that way as the other. So a swipe up may drift, and a thumb's arc doesn't jump.
- A tap can't jump sooner: a finger that lands may be about to slide.
- A finger or button that was down before a pause, or before a level ended, does nothing on the next screen.

## Approaches

| Approach | Trade-off |
|---|---|
| **Slide from anywhere (chosen)** | Nothing to aim at. A finger that rests on a side no longer rolls |
| Slides, and the old zones at the sides | A slide that starts at the wrong side first rolls the wrong way |
| Tilt | No finger on the picture, but less precise, and awkward while lying down or walking |

## The firmware's part: `sys_game_controls(on)`, API 1.17

While it is on and the app is in front, the right button is the app's however long it is held, and so is a swipe up from the bottom edge.
In Bounce it is on only while a level plays: in its menus, a hold talks to Muse as everywhere.

- It is one flag in `muse_app_view.c`, off when an app opens and when it stops, and read in three places: where a hold becomes Muse's
  (`muse_input.c`), where a swipe goes Home (`muse_ui.c`), and where an app hears that it is covered (`muse_apps.c`). Quick Settings then
  sends `EV_SCREEN` 0, because a fast swipe may first be read below Bounce's bar, which pauses it otherwise.
- It isn't Doom's `muse_app_view_take_buttons()`, which also takes the middle button and screenshots.
- Not a new kind of screen for the button and swipe rules: Bounce pauses as a finger lands on its bar, so the kind would change in the middle
  of a swipe for Quick Settings, which would then be dropped.

## Hints and Help

- Level 1 from its start says "Slide to roll" until the ball is rolled, then "Swipe up to jump" until it jumps. Each new game there says it
  again, for the next person who holds the charm. Nothing is saved for it.
- No page of instructions before the first game. Help is in Options.

## Limits

- Bounce stays at 26 to 29 frames a second, and needs no more memory steps.
- Firmware: under 0.5 KB of flash and no static memory but the flag.
