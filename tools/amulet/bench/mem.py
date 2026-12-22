"""Report the charm's heap and stack headroom without changing its state."""
import argparse
import json
from pathlib import Path
import re
import sys

from link import Link

HEARTBEAT = r"hb t=(\d+)s .*?wifi=(\w+) ws=(\w+) raw=(\w+) ble=(\w+) .*?int=(\d+)K/(\d+)K min=(\d+)K dma=(\d+)K/(\d+)K psram=(\d+)K"
TASK = r"@task (.+?) +prio +\d+ free +(\d+) of +(\d+) (internal|psram)"
POOLS = ("internal", "dma", "psram")
METRICS = ("free", "minimum", "largest")


def collect(url):
    link = Link("wifi" if url == "wifi" else int(url.rpartition(":")[2]))
    device = {}
    if url == "wifi":
        status = link.ask(">bench?", "bench")
        device = {key: status[key] for key in ("version", "sha", "usb", "asleep", "trial")}
    for _ in range(3):  # A heartbeat can interrupt a line of the task dump.
        link.send(">tasks")
        output = "\n".join(link.lines(10, quiet=0.5))
        if "@error " in output:
            raise SystemExit("Task query refused. Check the bench firmware and lock state.")
        pools = {pool: dict(free=int(free), minimum=int(low), largest=int(largest))
                 for pool, free, low, largest in re.findall(r"@heap (internal|dma|psram) (\d+) (\d+) (\d+)", output)}
        tasks = [dict(name=name, unused_bytes=int(free), size_bytes=int(size), memory=pool)
                 for name, free, size, pool in re.findall(TASK, output)]
        count = re.search(r"@tasks (\d+);", output)
        task_count = int(count[1]) if count else None
        complete = bool(tasks) and len(tasks) == task_count and all(t["size_bytes"] for t in tasks)
        if complete and len(pools) == 3:
            break
    if not complete:
        print(f"Incomplete task list from >tasks ({len(tasks)} of {task_count or 'unknown'})", file=sys.stderr)
    uptime, wifi, ws, raw, ble, *sizes = link.expect(HEARTBEAT, 65).groups()
    fields = ("internal", "internal_largest", "internal_min", "dma", "dma_largest", "psram")
    return dict(uptime_s=int(uptime), transport="wifi" if url == "wifi" else "usb",
                device=device, wifi=wifi, ws=ws, raw=raw, ble=ble,
                heap_kib=dict(zip(fields, map(int, sizes))), heap_bytes=pools,
                tasks_complete=complete, task_count=task_count, tasks=tasks)


def compare(before, after):
    for sample in (before, after):
        if not sample["tasks_complete"] or len(sample["tasks"]) != sample["task_count"]:
            raise ValueError("Incomplete task list")
        for pool in POOLS:
            for metric in METRICS:
                value = sample["heap_bytes"][pool][metric]
                if type(value) is not int or value < 0:
                    raise ValueError(f"Invalid {pool} {metric}")
    for key in ("transport", "wifi", "ws", "raw", "ble"):
        if before[key] != after[key]:
            raise ValueError(f"{key} changed from {before[key]} to {after[key]}")
    if after["transport"] == "wifi":
        for key in ("usb", "asleep", "trial"):
            if before["device"][key] != after["device"][key]:
                raise ValueError(f"Device {key} changed")
    return {pool: {m: after["heap_bytes"][pool][m] - before["heap_bytes"][pool][m]
                   for m in METRICS} for pool in POOLS}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="the bench server, bench://127.0.0.1:PORT")
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--compare", type=Path, metavar="BASELINE", help="compare with a previous --json report")
    args = parser.parse_args()
    report = collect(args.port)
    if args.compare:
        try:
            baseline = json.loads(args.compare.read_text())
            report["delta_bytes"] = compare(baseline, report)
        except (KeyError, TypeError, ValueError, OSError) as error:
            parser.error(f"Cannot compare snapshots: {error}")
    complete = report["tasks_complete"] and len(report["heap_bytes"]) == len(POOLS)
    if args.json:
        print(json.dumps(report))
        return 0 if complete else 1
    print("Uptime {uptime_s}s  Wi-Fi {wifi}  WS {ws}  raw {raw}  BLE {ble}".format(**report))
    print("KiB free/largest  internal {internal}/{internal_largest} (low {internal_min})  "
          "DMA {dma}/{dma_largest}  PSRAM {psram}".format(**report["heap_kib"]))
    print("Task             Memory      Stack B   Unused B")
    for task in sorted(report["tasks"], key=lambda t: (t["memory"], t["name"])):
        print("{name:16} {memory:9} {size_bytes:9} {unused_bytes:10}".format(**task))
    if args.compare:
        print("Change in headroom (bytes, current minus baseline)")
        for pool, delta in report["delta_bytes"].items():
            print(f"{pool:9} free {delta['free']:+}  minimum {delta['minimum']:+}  largest {delta['largest']:+}")
    return 0 if complete else 1


if __name__ == "__main__":
    sys.exit(main())
