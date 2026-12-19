"""Report the watch's heap and stack headroom without changing its state."""
import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

HEARTBEAT = r"hb t=(\d+)s .*?wifi=(\w+) ws=(\w+) raw=(\w+) ble=(\w+) .*?int=(\d+)K/(\d+)K min=(\d+)K dma=(\d+)K/(\d+)K psram=(\d+)K"
TASK = r"@task (.+?) +prio +\d+ free +(\d+) of +(\d+) (internal|psram)"


def collect(port):
    console = [sys.executable, Path(__file__).with_name("console.py"), port]
    task_count = None
    for _ in range(3):  # A heartbeat can interrupt a line of the task dump.
        output = subprocess.check_output([*console, ">tasks"], text=True)
        tasks = [dict(name=name, unused_bytes=int(free), size_bytes=int(size), memory=pool)
                 for name, free, size, pool in re.findall(TASK, output)]
        count = re.search(r"@tasks (\d+);", output)
        task_count = int(count[1]) if count else None
        if tasks and len(tasks) == task_count:
            break
    else:
        print(f"Incomplete task list from >tasks ({len(tasks)} of {task_count or 'unknown'})", file=sys.stderr)
    line = subprocess.check_output([*console, "--until", HEARTBEAT, "--secs", "65"], text=True)
    uptime, wifi, ws, raw, ble, *sizes = re.search(HEARTBEAT, line).groups()
    fields = ("internal", "internal_largest", "internal_min", "dma", "dma_largest", "psram")
    return dict(uptime_s=int(uptime), wifi=wifi, ws=ws, raw=raw, ble=ble,
                heap_kib=dict(zip(fields, map(int, sizes))), task_count=task_count, tasks=tasks)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args()
    report = collect(args.port)
    if args.json:
        print(json.dumps(report))
        return
    print("Uptime {uptime_s}s  Wi-Fi {wifi}  WS {ws}  raw {raw}  BLE {ble}".format(**report))
    print("KiB free/largest  internal {internal}/{internal_largest} (low {internal_min})  "
          "DMA {dma}/{dma_largest}  PSRAM {psram}".format(**report["heap_kib"]))
    print("Task             Memory      Stack B   Unused B")
    for task in sorted(report["tasks"], key=lambda t: (t["memory"], t["name"])):
        print("{name:16} {memory:9} {size_bytes:9} {unused_bytes:10}".format(**task))


if __name__ == "__main__":
    main()
