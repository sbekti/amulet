# Movement

An app to explore: what moves nearby, by the Wi-Fi it disturbs. A landscape of the last four seconds in glowing lines, the latest in front. An empty room is
flat water, someone who walks is mountains. One word under it: "Still" or "Movement".

**What it can't do:** one antenna gives no direction and no distance, so nothing on the screen looks like a place or a person. Someone who sits still can't
be told from an empty room: a [study with nine ESP32-C3](https://arxiv.org/html/2602.10823v3) got 38 % right for them. It is no alarm.

## The firmware's part: the device `sensing`

- While an app asks, the charm pings its router 100 times a second and reads the channel state of each answer, as in Espressif's
  [example](https://github.com/espressif/esp-csi). Only the legacy training field, which every router sends, and without the filter over neighboring
  frequencies. Two seconds after the last question it all stops.
- Each of the 52 frequencies gets a number: how much its power in one frame says about the next frame's, over 60 frames, about 0.6 s. The first numbers come after 24. It is about 0 with nothing moving
  and goes toward 1 with movement, however strong the signal is ([Feng Zhang's thesis](https://kjrayliu.org/alumni/thesis/PhD_thesis_fengzhang.pdf), chapter
  4.2, WiDetect).
- With a second channel (40 MHz) the same 52 frequencies are read from their other places.
- Each frame's power is divided by its mean, to take the receiver's gain out. That can also hide a movement that changes all frequencies alike, and
  it spreads one frequency's change over the others: to be compared with the bare power in a real room.
- `/sensing/levels` gives an app the state and the 52 numbers, 30 times a second.

## The app

| State | Shows |
|---|---|
| The first moment | "Listening", over still lines |
| It hears | The landscape and the word. The front line follows what is heard, softened over time and neighbors for the eye only |
| No Wi-Fi | "Connect to Wi-Fi first." and why |
| The router answers too rarely for 3 s | "Go closer to it." |

- **Movement** starts at a mean of 0.10, the paper's threshold, and ends 1.5 s after it stayed under 0.06. Both are the app's, so they can be tuned without
  new firmware. **They haven't been tried in a real room yet.**
- The screen goes off at its own timeout, and sensing stops with it. About 5 % of the screen's light at most.
- Left button or a swipe right: out. There is nothing else to press.

**Left out:** alerts, a log, anything in the background, counting people, breathing.

## Limits and testing

- 30 fps at the least, up to 60. The app only passes numbers to `ui_plot_ridges`, which draws them straight into the display's buffer, the front line first, so
  each pixel is written once and no picture is kept. The firmware 5 KB of flash. Channel state takes 5 KB of internal RAM for as long as
  Wi-Fi is on, and 4 KB more while the app is open. 68 KB stay free then, 52 in one piece.
- `test_sensing.py`: made-up rooms with jumping gain, early, late and lost frames. `amulet test-ui movement`: each state, and a walk past it.
- In a real room, for tuning: empty, walking in, sitting still, leaving, during a call.
