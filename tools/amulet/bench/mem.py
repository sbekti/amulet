"""Report the charm's heap and stack headroom without changing its state."""
import argparse
import json
import re
import sys

from link import Link

HEARTBEAT = r"hb t=(\d+)s .*?wifi=(\w+) ws=(\w+) raw=(\w+) ble=(\w+) .*?int=(\d+)K/(\d+)K min=(\d+)K dma=(\d+)K/(\d+)K psram=(\d+)K"
TASK = r"@task (.+?) +prio +\d+ free +(\d+) of +(\d+) (internal|psram)"


def collect(url):
    link = Link("wifi" if url == "wifi" else int(url.rpartition(":")[2]))
    task_count = None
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
    return dict(uptime_s=int(uptime), wifi=wifi, ws=ws, raw=raw, ble=ble,
                heap_kib=dict(zip(fields, map(int, sizes))), heap_bytes=pools,
                tasks_complete=complete, task_count=task_count, tasks=tasks)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="the bench server, bench://127.0.0.1:PORT")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args()
    report = collect(args.port)
    if args.json:
        print(json.dumps(report))
        return 0 if report["tasks_complete"] else 1
    print("Uptime {uptime_s}s  Wi-Fi {wifi}  WS {ws}  raw {raw}  BLE {ble}".format(**report))
    print("KiB free/largest  internal {internal}/{internal_largest} (low {internal_min})  "
          "DMA {dma}/{dma_largest}  PSRAM {psram}".format(**report["heap_kib"]))
    print("Task             Memory      Stack B   Unused B")
    for task in sorted(report["tasks"], key=lambda t: (t["memory"], t["name"])):
        print("{name:16} {memory:9} {size_bytes:9} {unused_bytes:10}".format(**task))
    return 0 if report["tasks_complete"] else 1


if __name__ == "__main__":
    sys.exit(main())
