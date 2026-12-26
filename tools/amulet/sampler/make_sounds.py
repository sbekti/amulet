"""Make apps/sampler/samples.h: Sampler's sounds, from oscillators and noise. From the repository's root:

    tools/amulet/amulet shell -c "python $PWD/tools/amulet/sampler/make_sounds.py OUT_DIR"

OUT_DIR gets a WAV of each sound to listen to, and the .opus file the app carries.
"""
import argparse
from pathlib import Path
import subprocess
import wave

import numpy as np

HEADER = Path(__file__).resolve().parents[3] / "apps/sampler/samples.h"
RATE = 16000        # the speaker's usual rate: its codec needn't restart
PEAK = 0.89         # -1 dB, room for what the encoder adds
LOWEST = 250        # Hz: the charm's speaker is too small for less, which would only take volume and bytes
LOUDNESS = 0.28     # RMS of the loud parts, so that no pad startles after another
BITRATE = "24k"     # of Opus


def seconds(length):
    return np.arange(int(length * RATE)) / RATE


def noise(length, seed):
    return np.random.default_rng(seed).uniform(-1, 1, int(length * RATE))


def sweep(hz):
    """The phase of a pitch that changes, one value for each sample."""
    return 2 * np.pi * np.cumsum(hz) / RATE


def harmonics(phase, levels):
    return sum(level * np.sin(n * phase) for n, level in enumerate(levels, 1))


def band(x, low, high):
    """Keeps low to high Hz, with soft edges."""
    spectrum = np.fft.rfft(x)
    hz = np.fft.rfftfreq(len(x), 1 / RATE)
    keep = 1 / (1 + (low / np.maximum(hz, 1)) ** 6) / (1 + (hz / high) ** 6)
    return np.fft.irfft(spectrum * keep, len(x))


def fade(x, attack=0.004, release=0.02):
    a, r = int(attack * RATE), int(release * RATE)
    x = x.copy()
    x[:a] *= np.linspace(0, 1, a)
    x[-r:] *= np.linspace(1, 0, r)
    return x


def mix(length, *parts):
    """Lays (start, sound) parts over each other."""
    out = np.zeros(int(length * RATE))
    for start, x in parts:
        at = int(start * RATE)
        x = x[:len(out) - at]
        out[at:at + len(x)] += x
    return out


def dj_horn():
    def blast(length):
        t = seconds(length)
        hz = 1 + 0.05 * np.exp(-t * 40) - 0.04 * np.clip((t - length + 0.08) / 0.08, 0, 1)
        reeds = [harmonics(sweep(f * hz), [1 / n ** 0.6 for n in range(1, 15)]) for f in (466, 587, 698)]
        return fade(np.tanh(1.2 * sum(reeds)), 0.006, 0.04)
    return mix(1.75, (0, blast(0.13)), (0.19, blast(0.13)), (0.38, blast(0.13)), (0.6, blast(1.1)))


def startup():
    def bell(hz, length):
        t = seconds(length)
        return fade((np.sin(2 * np.pi * hz * t) + 0.35 * np.sin(4 * np.pi * hz * t) * np.exp(-3 * t)) * np.exp(-2.2 * t), 0.012, 0.2)
    t = seconds(2.6)
    pad = sum(np.sin(2 * np.pi * f * t) for f in (146.8, 220, 277.2)) * np.sin(np.pi * t / 2.6) ** 1.5
    rise = [(0.1, 293.7), (0.32, 440), (0.54, 370), (0.86, 659.3), (1.18, 554.4)]
    return mix(2.6, (0, 0.22 * pad), *((at, 0.6 * bell(hz, 1.4)) for at, hz in rise))


def modem():
    def tones(length, *hz):
        t = seconds(length)
        return fade(sum(np.sin(2 * np.pi * f * t) for f in hz) / len(hz))
    pairs = [(697, 1209), (770, 1477), (852, 1336), (941, 1336), (697, 1477)]
    dial = [(0.09 * i, tones(0.065, *p)) for i, p in enumerate(pairs)]
    t = seconds(0.6)
    bits = np.repeat(np.random.default_rng(4).integers(0, 2, 200), RATE // 300 + 1)[:len(t)]
    chirps = 0.7 * fade(np.sin(sweep(np.where(bits, 1270.0, 1070.0))) + 0.5 * np.sin(sweep(np.where(bits, 2225.0, 2025.0))))
    hiss = fade(band(noise(1.1, 5), 500, 3300) * 2.2 + 0.35 * np.sin(2 * np.pi * 1800 * seconds(1.1)), 0.01, 0.06)
    return mix(3.35, *dial, (0.6, 0.8 * tones(0.55, 2100)), (1.2, chirps), (1.85, 0.9 * tones(0.16, 1200, 2400)),
               (2.05, 0.8 * tones(0.12, 600, 3000)), (2.2, hiss))


def drum(hz, length, seed, snap):
    t = seconds(length)
    body = np.sin(sweep(hz * (1 + 0.6 * np.exp(-t * 45)))) * np.exp(-t * 16)
    return fade(body + snap * band(noise(length, seed), 1200, 7000) * np.exp(-t * 24), 0.001, 0.02)


def cymbal(length, seed, decay):
    t = seconds(length)
    metal = sum(np.sign(np.sin(2 * np.pi * f * t)) for f in (2071, 3107, 3989, 5273, 6317)) / 5
    return fade(band(0.5 * metal + noise(length, seed), 3000, 7600) * np.exp(-t * decay), 0.001, 0.05)


def rimshot():
    return mix(1.35, (0, drum(210, 0.3, 1, 0.8)), (0.17, drum(150, 0.3, 2, 0.6)), (0.42, drum(75, 0.4, 3, 0.2)),
               (0.42, 1.1 * cymbal(0.9, 6, 5)))


def sad_trombone():
    def note(hz, length, wobble):
        t = seconds(length)
        pitch = hz * (1 - 0.03 * np.exp(-t * 25) + wobble * np.sin(2 * np.pi * 5.5 * t) * np.clip(t * 3, 0, 1))
        if wobble:
            pitch = pitch * (1 - 0.09 * (t / length) ** 2)
        bright = 0.45 + 0.4 * np.sin(np.pi * np.clip(t / length, 0, 1))
        return fade(sum(bright ** n * np.sin((n + 1) * sweep(pitch)) for n in range(9)), 0.03, 0.07)
    return mix(2.75, (0, note(311.1, 0.36, 0)), (0.42, note(277.2, 0.36, 0)), (0.84, note(246.9, 0.36, 0)),
               (1.26, note(207.7, 1.45, 0.022)))


def wrong():
    t = seconds(0.75)
    return fade(np.tanh(2 * (harmonics(sweep(np.full(len(t), 123.0)), [1 / n for n in range(1, 20)]) +
                             harmonics(sweep(np.full(len(t), 130.5)), [1 / n for n in range(1, 20)]))), 0.004, 0.05)


def correct():
    def ding(hz, length):
        t = seconds(length)
        return fade((np.sin(2 * np.pi * hz * t) + 0.3 * np.sin(2 * np.pi * 2.76 * hz * t) * np.exp(-9 * t)) * np.exp(-4.5 * t), 0.002, 0.1)
    return mix(1.0, (0, ding(988, 0.5)), (0.14, ding(1319, 0.85)))


def applause():
    length, rng = 3.2, np.random.default_rng(11)
    clap_shapes = []
    for i in range(24):
        t = seconds(0.03)
        center = rng.uniform(900, 2600)
        clap_shapes.append(band(noise(0.03, 100 + i), center * 0.6, center * 1.7) * np.exp(-t * rng.uniform(130, 260)))
    out = np.zeros(int(length * RATE) + RATE)
    for _ in range(45):         # people, each clapping at a pace of their own
        shape, level, pace, at = clap_shapes[rng.integers(24)], rng.uniform(0.15, 1) ** 2, rng.uniform(0.19, 0.29), rng.uniform(0, 0.45)
        while at < length:
            start = int(at * RATE)
            out[start:start + len(shape)] += shape * level * rng.uniform(0.7, 1)
            at += pace * rng.normal(1, 0.07)
    t = seconds(length)
    room = np.exp(-seconds(0.25) * 22) * noise(0.25, 12) * 0.12
    out = out[:len(t)]
    out = out + np.convolve(out, room)[:len(t)]
    return out * np.clip(t / 0.35, 0.15, 1) * np.clip((length - t) / 1.1, 0, 1)


def crickets():
    def chirp(hz, level):
        pulses = [(0.028 * i, fade(np.sin(2 * np.pi * hz * seconds(0.017)) * np.hanning(int(0.017 * RATE)), 0.001, 0.001))
                  for i in range(4)]
        return level * mix(0.13, *pulses)
    near = [(at, chirp(4300, 1)) for at in (0.15, 0.72, 1.3, 1.86, 2.45)]
    far = [(at, chirp(4750, 0.3)) for at in (0.42, 0.93, 1.5, 2.13, 2.7)]
    return mix(3.0, *near, *far)


def drum_roll():
    rng, parts, at = np.random.default_rng(14), [], 0
    while at < 2.0:
        parts.append((at, (0.35 + 0.4 * at / 2) * rng.uniform(0.8, 1) * drum(185, 0.12, int(rng.integers(1000)), 0.9)))
        at += 0.043 * rng.uniform(0.92, 1.08)
    return mix(3.0, *parts, (2.08, 1.2 * drum(80, 0.4, 15, 0.4)), (2.08, 1.3 * cymbal(0.9, 16, 5)))


def record_scratch():
    t = seconds(0.62)
    speed = np.interp(t, [0, 0.08, 0.17, 0.2, 0.3, 0.36, 0.62], [0.3, 2.6, 0.4, 0.3, 3.2, 1.2, 0.15])
    phase = sweep(420 * speed)
    groove = np.interp(np.cumsum(speed) % 4000, np.arange(4000), noise(0.25, 17))
    return fade(np.tanh(1.5 * harmonics(phase, [1, 0.7, 0.5, 0.4, 0.3])) * 0.6 + band(groove, 500, 6500) * speed / 2.2, 0.004, 0.06)


def fart():
    t = seconds(0.95)
    flutter = np.interp(t, np.linspace(0, 0.95, 24), np.random.default_rng(18).uniform(0.82, 1.2, 24))
    hz = np.interp(t, [0, 0.12, 0.6, 0.95], [95, 120, 82, 58]) * flutter
    pulses = np.maximum(np.sin(sweep(hz)), 0) ** 5
    buzz = pulses * (0.7 + 0.5 * band(noise(0.95, 19), 100, 2500))
    return fade(band(buzz - buzz.mean(), 110, 2600) * np.interp(t, [0, 0.05, 0.7, 0.95], [0.5, 1, 0.85, 0.2]), 0.005, 0.06)


def boing():
    t = seconds(1.1)
    hz = 170 + 60 * t + 75 * np.exp(-2.2 * t) * np.sin(2 * np.pi * (13 - 3 * t) * t)
    return fade(harmonics(sweep(hz), [1, 0.6, 0.45, 0.3, 0.2, 0.12]) * np.exp(-2.8 * t), 0.002, 0.1)


def rubber_duck():
    def squeak(length, low, high):
        t = seconds(length)
        hz = low + (high - low) * np.sin(np.pi * np.clip(t / length, 0, 1) ** 0.7)
        reed = np.tanh(2.5 * harmonics(sweep(hz), [1, 0.8, 0.6, 0.5, 0.3]))
        return fade(band(reed, 700, 5500) + 0.12 * band(noise(length, 20), 1500, 6000), 0.008, 0.04)
    return mix(0.62, (0, squeak(0.2, 620, 1050)), (0.27, 0.8 * squeak(0.3, 520, 900)))


def slide_whistle():
    t = seconds(1.25)
    hz = np.interp(t, [0, 0.55, 0.65, 1.25], [560, 1750, 1750, 480]) * (1 + 0.008 * np.sin(2 * np.pi * 6 * t))
    return fade(np.sin(sweep(hz)) + 0.12 * np.sin(3 * sweep(hz)) + 0.05 * band(noise(1.25, 21), 800, 5000), 0.02, 0.09)


def master(x):
    """For the charm's speaker: no lows, and as loud as the other pads. Peaks are rounded off."""
    x = band(x, LOWEST, 7600)
    power = np.convolve(x ** 2, np.ones(800) / 800, "same")
    loud = np.sqrt(power[power > power.max() / 10].mean())
    return PEAK * np.tanh(x * LOUDNESS / loud / PEAK)


PADS = [    # in the app's order
    ("DJ Horn", dj_horn), ("Startup", startup), ("Modem", modem), ("Rimshot", rimshot), ("Trombone", sad_trombone), ("Wrong", wrong),
    ("Applause", applause), ("Crickets", crickets), ("Correct", correct), ("Drum Roll", drum_roll), ("Scratch", record_scratch),
    ("Fart", fart), ("Boing", boing), ("Duck", rubber_duck), ("Whistle", slide_whistle),
]


def encode(sound, name, bitrate=BITRATE):
    with wave.open(f"{name}.wav", "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(RATE)
        f.writeframes((sound * 32767).astype("<i2").tobytes())
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", f"{name}.wav", "-c:a", "libopus", "-application", "lowdelay",
                    "-b:a", bitrate, "-page_duration", "4000000", "-map_metadata", "-1", "-fflags", "+bitexact", f"{name}.opus"], check=True)
    return Path(f"{name}.opus").read_bytes()


def array(name, data):
    rows = (",".join(map(str, data[i:i + 40])) for i in range(0, len(data), 40))
    return f"static const unsigned char {name}[] = {{\n" + ",\n".join(rows) + "};\n"


def header(arrays, rows):
    return ("#pragma once\n\n" + "".join(arrays) + "\nstatic const struct {\n    const char *name, *icon;   /* a word of icons.h in the second */\n    const unsigned char *opus;\n"
            "    int opus_size;\n    const unsigned char *png;   /* an image instead of that icon, or NULL */\n    int png_size;\n    const art_t *art;           /* or pixel art instead of it, or NULL */\n} PADS[] = {\n" + "".join(rows) + "};\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("out", type=Path)
    out = parser.parse_args().out
    out.mkdir(parents=True, exist_ok=True)
    arrays, rows, total = [], [], 0
    for number, (label, pad) in enumerate(PADS, 1):
        key = pad.__name__
        sound = encode(master(pad()), out / f"{number:02}-{key}")
        arrays.append(array(f"{key}_opus", sound))
        rows.append(f'    {{"{label}", "{label}", {key}_opus, sizeof {key}_opus, 0, 0, 0}},\n')
        total += len(sound)
        print(f"{label:10} {len(sound):6} B")
    HEADER.write_text("/* Made by tools/amulet/sampler/make_sounds.py. */\n" + header(arrays, rows))
    print(f"{total} B in {HEADER}")


if __name__ == "__main__":
    main()
