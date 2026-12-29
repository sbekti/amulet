# Level

An app that shows if something is level, on a table or against a frame. It switches between the two by itself.

| | |
|---|---|
| Lying flat | Two discs that meet when it is level |
| On an edge | The screen fills up to the horizon, between two marks |
| Within 0.5 degrees | All of it turns green. It ends over 0.8, so it doesn't flicker |
| Tap, or the right button | This tilt is zero, and again: the real zero. The other view starts from the real one |
| Left button, or swipe right | Out |

The edge view starts at 50 degrees from flat and ends at 40. The number has one decimal. Face down it stops drawing.

**From other devices:** iPhone's [level](https://support.apple.com/guide/iphone/use-the-level-iphbd435673d/ios) has the same two views, green at zero, and a tap
that sets zero. Apps with painted glass and brass are slower to read and to draw.

**Left out:** sound, a ruler, and a calibration of its own. The sensor can be off by about 6 degrees, and Settings > Display > Gestures corrects that for the
whole charm.

## The firmware's part, API 1.18

- **Device `tilt`:** which way is up, in g, calibrated and turned with the screen, about 100 times a second while it is read: the sensor runs
  faster only then. Settings' own level draws the same reading.
  It isn't the API's `accel`, whose name promises taps and shakes that so few readings can't give. Without a reading it returns an error, never 0.
- **`sys_keep_awake(2)`:** fully lit. With 1 the standby clock covers an app at the screen's timeout. It holds only while the app shows, and Level ends it
  after 2 minutes without a movement.
- **`FONT_DISPLAY`** has "." and the degree sign.

## Limits and testing

- 15 KB, no internal RAM, 30 fps at the least and up to 60. The horizon is a `W_PLOT`, which is drawn without a picture in memory, and only
  between where it was and where it is.
- `amulet test-ui level`: each state, and a walk through tilts, both zeros, the timeout and a sensor that stops.
- On the charm: `>motion.accel`, then by hand on a table and turned by half a turn to compare.
