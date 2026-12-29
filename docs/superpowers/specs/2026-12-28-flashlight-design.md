# Flashlight

The screen as a light, in the firmware and one swipe and a tap away: Quick Settings has it where Sleep was, since the middle button turns the screen
off already.

| | |
|---|---|
| Tap | 50, 100, 10 % |
| Right button, or swipe left | White, Red, SOS |
| Left or middle button, or swipe right | Off, back to what was there |

- **White** starts at 50 %, which is easier on the OLED. **Red** starts at 10 %: it is for eyes that are used to the dark.
- **SOS** is white, the brightest light an OLED has. It shows its name for 2 seconds before it flashes `...---...`, so it can be read, and left again. It
  only flashes: it calls nobody.
- The mode, the brightness and three dots show for 2 seconds after each change, then nothing but light.
- Muse listening ends it, since her face must show while the microphone is on.

**From other devices:** [Apple Watch](https://support.apple.com/guide/watch/use-the-flashlight-apde99fd96c4/watchos) has white, flashing and red on pages with dots
that fade. Galaxy Watch changes the brightness by a tap and shows a hint that goes away. Both leave the light alone after that.

## Protecting the display and people

- **Off by itself** after 2 minutes without a touch, SOS after 10. It is dimmer for the last 10 seconds, and a touch keeps it on. The limit is its own, not
  the screen's timeout: a notification must not extend it, nor a recording or a call.
- Nothing stands still on it, so it leaves no shape in the OLED.
- [WCAG 2.3.1](https://www.w3.org/WAI/WCAG22/Understanding/three-flashes-or-below-threshold.html) allows three flashes a second. SOS has 2.5 (a unit is
  200 ms), and red never flashes.

## Build

`muse_flashlight.c`: one object at the back of LVGL's top layer, so pairing, an alert, the keypad, the power menu and the recording sign show over it.
Quick Settings groups its buttons as other devices do: connections and sound, then screen, battery and lock, then tools and the system.

## Testing

- `amulet test-ui flashlight`: brightness, the hint, the warning, the whole SOS pattern and both limits, against a simulated clock.
- `test_charm_buttons.py`: the three buttons. `e2e flashlight`: the same on the charm, and off by itself with a short `>timing.flashlight`.
