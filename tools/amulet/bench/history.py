"""What the charm did since its restart, from its usage history (muse_history.c): screen, apps, connections and battery."""
import argparse
from collections import Counter
from datetime import datetime, timedelta
import json
from pathlib import Path
import re

from link import Link

ROW = re.compile(r"@(before|event) (\d+) (\d+) (\w+) (\d+) (\d+) ?(.*)$")
END = re.compile(r"@history (\{.*\})$")
CLOCK_SET = 1_700_000_000   # below: the charm hadn't the time yet
TRIES = 5
SCREEN = ("off", "dim", "on")
POWER = ("battery", "USB", "charging", "charged")
RESETS = {1: "power on", 3: "restart", 4: "crash", 5: "watchdog", 6: "watchdog", 7: "watchdog", 9: "brownout"}   # esp_reset_reason_t


def parse(m):
    tag, number, at, kind, value, mv, text = m.groups()
    return dict(before=tag == "before", seq=int(number), at_s=int(at) / 10, kind=kind, value=int(value), mv=int(mv), text=text)


def page(link, seq):
    """The events from SEQ on, and the charm's word on where they end. A log line can cut into one, or output be dropped."""
    for _ in range(TRIES):
        link.send(f">history={seq}")
        rows = []
        for line in link.lines(10):
            if line.startswith("@error "):
                raise SystemExit(line)
            if m := ROW.search(line):
                rows.append(parse(m))
            elif m := END.search(line):
                end = json.loads(m[1])
                numbers = [row["seq"] for row in rows if not row["before"]]
                if numbers == list(range(max(seq, end["first"]), end["next"])) and len(rows) - len(numbers) == end["before"]:
                    return rows, end
                break
        if not rows:
            raise SystemExit("No reply. The charm may be asleep: wake it and try again.")
    raise SystemExit("The history didn't come through whole. Try again.")


def collect(link):
    rows, end = page(link, 0)
    while end["next"] < end["end"]:
        seq = end["next"]
        more, end = page(link, seq)
        if end["first"] > seq:   # overwritten or cleared meanwhile
            return collect(link)
        rows += [row for row in more if not row["before"]]
    return rows, end


def read_card(path):
    """The file Save to SD Card writes: a history for each start of the charm. A batch that was cut off has no end line:
    only the events that lead up to one count."""
    starts, batch = {}, []
    for line in path.read_text(errors="replace").splitlines():
        if m := ROW.match(line):
            batch.append(parse(m))
        elif m := END.match(line):
            end = json.loads(m[1])
            whole = len(batch)
            while whole and batch[whole - 1]["seq"] == end["next"] - 1 - (len(batch) - whole):
                whole -= 1
            rows, _ = starts.get(end["boot"], ([], None))
            known = rows[-1]["seq"] if rows else -1
            starts[end["boot"]] = rows + [row for row in batch[whole:] if row["seq"] > known], end
            batch = []
    return list(starts.values())


def summarize(rows, now_s):
    """Seconds in each state from the oldest event kept until now, and the battery's stretches without USB."""
    events = [row for row in rows if not row["before"]]
    start = events[0]["at_s"] if events else now_s
    now = {row["kind"]: row for row in rows if row["before"]}
    times, wakes, stretches, last = Counter(), Counter(), [], start

    def spend(until):
        for kind, row in now.items():
            if kind == "app":
                if row["value"]:
                    times["app", row["text"]] += until - last
            elif kind not in ("boot", "battery"):
                times[kind, row["value"]] += until - last

    def on_battery():
        return "power" in now and now["power"]["value"] == 0

    def reading(at_s, mv):
        return dict(at_s=at_s, pct=now["battery"]["value"], mv=mv)

    def begin(at_s, mv):
        stretches.append(dict(start=reading(at_s, mv), done=False))

    if on_battery() and "battery" in now:
        begin(start, max(now["battery"], now["power"], key=lambda row: row["at_s"])["mv"])
    for row in events:
        spend(row["at_s"])
        last = row["at_s"]
        was = now.get(row["kind"], {}).get("value")
        now[row["kind"]] = row
        if row["kind"] == "screen" and row["value"] == 2 and was is not None:
            wakes[row["text"] or "touch or other"] += 1
        if row["kind"] in ("battery", "power") and "battery" in now:
            if on_battery():
                if not stretches or stretches[-1]["done"]:
                    begin(row["at_s"], row["mv"])
            elif stretches and not stretches[-1]["done"]:
                stretches[-1].update(end=reading(row["at_s"], row["mv"]), done=True)
    if stretches and not stretches[-1]["done"]:
        stretches[-1]["end"] = reading(now_s, events[-1]["mv"] if events else stretches[-1]["start"]["mv"])
    spend(now_s)
    return dict(start_s=start, now_s=now_s, times=times, wakes=wakes, stretches=stretches)


def length(seconds):
    minutes = round(seconds / 60)
    return f"{seconds:.0f} s" if seconds < 60 else f"{minutes} min" if minutes < 60 else f"{minutes // 60} h {minutes % 60:02d} min"


def report(rows, end, now=None):
    if not end["holds"]:
        return "Usage History is off (Settings > Developer)."
    s = summarize(rows, end["now_ds"] / 10)
    booted = (now or datetime.now()) - timedelta(seconds=s["now_s"])
    clock = lambda at: (booted + timedelta(seconds=at)).strftime("%b %-d %H:%M")
    total = max(s["now_s"] - s["start_s"], 1)
    times = s["times"]
    out = [f"{clock(s['start_s'])} to {clock(s['now_s'])}, {length(total)}, {sum(not row['before'] for row in rows)} events"]
    if end["first"] and any(row["before"] for row in rows):
        out[0] += f" (room for {end['holds']}: older ones are gone)"
    out += [f"Started by: {RESETS.get(row['value'], 'reset %d' % row['value'])}" for row in rows if row["kind"] == "boot"]

    def line(name, seconds):
        out.append(f"  {name:<22}{length(seconds):>12}{100 * seconds / total:5.0f}%")

    for value in (2, 1, 0):
        if times["screen", value]:
            line(f"Screen {SCREEN[value]}", times["screen", value])
    for kind, name in (("sound", "Sound chips on"), ("talk", "Talking to Muse"), ("wifi", "Wi-Fi connected"),
                       ("nap", "Wi-Fi off, asleep"), ("muse", "Muse connected"), ("saver", "Battery Saver")):
        if times[kind, 1]:
            line(name, times[kind, 1])
    for value, name in enumerate(POWER):
        if times["power", value]:
            line(f"On {name}" if value < 2 else name.capitalize(), times["power", value])
    for (kind, name), seconds in times.most_common():
        if kind == "app":
            line(name, seconds)
    if s["wakes"]:
        out.append("Screen turned on: " + ", ".join(f"{n} by {why}" for why, n in s["wakes"].most_common()))
    for stretch in s["stretches"]:
        a, b = stretch["start"], stretch["end"]
        hours = (b["at_s"] - a["at_s"]) / 3600
        rate = f", {(a['pct'] - b['pct']) / hours:.1f}% an hour" if hours >= 0.25 else ""
        out.append(f"On battery {clock(a['at_s'])} to {clock(b['at_s'])}: {a['pct']}% to {b['pct']}% "
                   f"({a['mv']} to {b['mv']} mV){rate}")
    return "\n".join(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("url", help="bench://wifi or bench://127.0.0.1:PORT")
    parser.add_argument("file", nargs="?", type=Path, help="amulet-history.txt from the charm's SD card, instead of the charm")
    parser.add_argument("--json", action="store_true", help="the events themselves")
    args = parser.parse_args()
    if args.file:
        starts = read_card(args.file)
        if args.json:
            print(json.dumps([dict(end, events=rows) for rows, end in starts]))
        for rows, end in starts if not args.json else ():
            known = end["unix"] > CLOCK_SET
            print(report(rows, end, datetime.fromtimestamp(end["unix"]) if known else None) +
                  ("" if known else "\nThe charm didn't know the time: these times are only how far apart things were."), end="\n\n")
        return
    rows, end = collect(Link(args.url))
    print(json.dumps(dict(end, events=rows)) if args.json else report(rows, end))


if __name__ == "__main__":
    main()
