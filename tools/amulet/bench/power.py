"""Measure a sleeping charm through an existing battery-header PPK2 owner."""
import argparse
import json
import math
from pathlib import Path
import secrets
import shlex
import subprocess
import sys
import time

from link import wireless_query as query

PROFILES = ("idle", "wifi-on", "wifi-nap")
CHART_URL = "http://127.0.0.1:4560"  # chart.py on the bench host
LOSS = ("decoded_missing_frame_count", "total_invalid_samples", "late_unassigned_sample_count", "read_errors")


def control(args, label=None):
    # The owner starts and ends separately. Never retry a timed begin on a lost reply.
    cmd = ["python3", f"{args.repo}/esp32/tools/power/ppk2_profile.py", "control",
           "--control-dir", args.control_dir]
    if label:
        cmd += ["begin", "--label", label, "--duration-s", str(args.seconds)]
    else:
        cmd += ["status"]
    data = subprocess.check_output(["ssh", "-o", "BatchMode=yes", args.host, shlex.join(cmd)], timeout=15)
    return json.loads(data)


def check_owner(state, active=None):
    if not (state["holding"] and state["battery_header_only"] and state["transport_ready"]
            and state["active_label"] == active and 3500 <= state["voltage_mv"] <= 4200
            and not state["fault"] and not state["raw_truncated"] and state["receiver"]["running"]
            and state["elapsed_host_s"] - state["last_data_host_offset_s"] < 1):
        raise ValueError("Need a healthy battery-only PPK2 session with the expected active label")
    if any(state[field] for field in LOSS) or any(state["receiver"][field] for field in
                                                 ("discarded_bytes", "invalidated_queue_bytes", "overflow_count")):
        raise ValueError("PPK2 session has lost data")
    if abs(state["sample_vs_host_drift_s"]) + max(state["max_consumer_delay_s"],
                                                  state["max_observed_backlog_bytes"] / 400_000) > 2:
        raise ValueError("PPK2 timing uncertainty exceeds the guard")


def validate(run):
    board, capture, seconds = run["board"], run["capture"], run["seconds"]
    profile = run["profile"]
    if not (10 <= seconds <= 3600 and profile in PROFILES and board["valid"] and board["profile"] == profile
            and board["id"] == run["id"] and capture["label"] == f"amulet-{profile}-{run['id']}"):
        raise ValueError("Missing or mismatched run")
    span = board["end_us"] - board["start_us"]
    # The board times its 5 s with RTOS ticks, which run about 0.5% fast while it light sleeps.
    if not (4.9e6 <= board["start_us"] - board["armed_us"] <= 7e6
            and abs(span - (seconds + 15) * 1e6) <= 1e6 and 10 <= run["begin_ack_s"] <= 15
            and board["off_us"] == span and board["rest_us"] == span):
        raise ValueError("Capture outside the guarded rest interval or screen woke")
    wifi = board["wifi_start_us"], board["wifi_end_us"]
    if (profile == "wifi-on" and not wifi[0] == wifi[1] > 0) or (profile == "wifi-nap" and any(wifi)):
        raise ValueError("Wi-Fi state did not match the request")
    if not (capture["reason"] == "duration_elapsed" and abs(capture["host_duration_s"] - seconds) < 0.001
            and 0.99 <= capture["sample_count"] / (100_000 * seconds) <= 1.01
            and math.isfinite(capture["mean_uA"]) and math.isfinite(capture["sampled_charge_uC"])
            and not any(capture[key] for key in ("decoded_missing_frame_count", "invalid_sample_count",
                                                  "label_late_unassigned_sample_count"))):
        raise ValueError("Incomplete or lossy PPK2 window")


def collect(run):
    deadline = time.monotonic() + 90
    while True:
        try:
            run["board"] = query(">measure?", "measure")
            break
        except (ConnectionError, TimeoutError):
            if time.monotonic() >= deadline:
                raise TimeoutError("No wireless result. Check >measure? after reconnect. PPK2 owner retained.")
            time.sleep(1)
    validate(run)
    return run


def blockers(status, seconds):
    reasons = []
    if status["usb"]:
        reasons.append("USB power detected")
    if not 0 <= status["battery_pct"] <= 100:
        reasons.append("Battery reading unavailable")
    if status["trial"]:
        reasons.append("Firmware trial unconfirmed")
    if not status["asleep"]:
        reasons.append("Screen awake")
    # Include the board's 5 s settling time and 15 s after the capture.
    if 0 <= status.get("wake_in_s", -1) <= seconds + 20:
        reasons.append("Countdown may wake the charm during this run")
    return reasons


def check_board(seconds=60):
    status = query(">bench?", "bench")
    measurement = query(">measure?", "measure")
    reasons = blockers(status, seconds)
    if "ready" not in measurement:
        reasons.append("Firmware cannot confirm it is idle. Check the charm.")
    elif not reasons and measurement["ready"] is not True:
        reasons.append("Wait for idle with audio resting, Tailscale off or connected, and the charm unlocked")
    return dict(version=status["version"], sha=status["sha"], usb=status["usb"],
                battery_pct=status["battery_pct"], battery_mv=status["battery_mv"],
                asleep=status["asleep"], saver=status.get("saver"), wake_in_s=status.get("wake_in_s"),
                seconds=seconds, board_ready=not reasons, blockers=reasons)


def measure(args):
    before = control(args)
    check_owner(before)
    status = query(">bench?", "bench")
    reasons = blockers(status, args.seconds)
    if reasons:
        raise ValueError(", ".join(reasons))
    identity = secrets.token_hex(8)
    label = f"amulet-{args.profile}-{identity}"
    print(f"Arming {label}. Leave the charm untouched.", file=sys.stderr, flush=True)
    start = time.monotonic()
    ack = query(f">measure={identity},{args.profile},{args.seconds}", "armed")
    if ack != {"id": identity, "seconds": args.seconds}:
        raise ValueError(f"Arm refused or unconfirmed: {ack}")
    # Board samples counters from +5 s to +duration+20 s. Bound both edges with local round trips.
    time.sleep(10)
    if time.monotonic() - start > 15:
        raise TimeoutError("Missed the start guard")
    active = control(args, label)
    elapsed = time.monotonic() - start
    check_owner(active, label)
    if elapsed > 15:
        raise TimeoutError("Late begin acknowledgment. Timed window will end automatically.")
    time.sleep(args.seconds + 1)
    after = control(args)
    check_owner(after)
    for state in (active, after):
        if any(state[k] != before[k] for k in ("voltage_mv", "host_monotonic_origin_s", "owner_port")):
            raise ValueError("PPK2 owner changed")
    if not after["last_record"]:
        raise ValueError("No complete result in PPK2 status. Inspect the owner's JSONL.")
    return collect(dict(id=identity, profile=args.profile, seconds=args.seconds, begin_ack_s=elapsed,
                        sha=status["sha"], voltage_mv=before["voltage_mv"], origin=before["host_monotonic_origin_s"],
                        capture=after["last_record"]))


def chart(args):
    # A user service outlives this SSH connection. It only reads the trace.
    script = f"""
        test -f {shlex.quote(args.live)} || {{ echo "No live trace at {shlex.quote(args.live)}" >&2; exit 1; }}
        systemctl --user stop amulet-chart 2>/dev/null
        systemd-run --user --quiet --collect --unit=amulet-chart \
            python3 "$HOME"/{shlex.quote(args.repo)}/tools/amulet/bench/chart.py {shlex.quote(args.live)} &&
        curl -fs -o /dev/null --retry 5 --retry-connrefused --retry-delay 1 {CHART_URL}"""
    if subprocess.run(["ssh", "-o", "BatchMode=yes", args.host, script], timeout=30).returncode:
        raise ValueError("The chart did not start")
    return dict(url=CHART_URL, on=args.host, stop="systemctl --user stop amulet-chart")


def compare(a, b, c):
    for run in (a, b, c):
        validate(run)
        if any(run[k] != a[k] for k in ("voltage_mv", "seconds", "origin")):
            raise ValueError("Use equal voltage and duration within one PPK2 session")
        if any(run["board"].get(k) != a["board"].get(k) for k in ("saver", "phone")):
            raise ValueError("Use the same Battery Saver state and phone connection for all three runs")
    if (a["profile"], a["sha"], a["board"].get("tailscale")) != (c["profile"], c["sha"], c["board"].get("tailscale")):
        raise ValueError("References must use the same firmware, profile and Tailscale setting")
    x, y, z = (run["capture"] for run in (a, b, c))
    if not (x["host_start_offset_s"] + a["seconds"] <= y["host_start_offset_s"]
            and y["host_start_offset_s"] + a["seconds"] <= z["host_start_offset_s"]):
        raise ValueError("References must bracket the variant")
    # Same count-weighted A/B/A rule as esp32/tools/power/power_sweep.py.
    baseline = sum(r["mean_uA"] * r["sample_count"] for r in (x, z)) / (x["sample_count"] + z["sample_count"])
    delta = y["mean_uA"] - baseline
    drift = abs(x["mean_uA"] - z["mean_uA"])
    return dict(reference_uA=baseline, variant_uA=y["mean_uA"], delta_uA=delta, drift_uA=drift,
                unresolved=abs(delta) <= drift)


def main():
    parser = argparse.ArgumentParser(prog="amulet power", description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    check = sub.add_parser("check", help="read charm readiness without contacting the PPK2")
    run = sub.add_parser("run")
    run.add_argument("profile", choices=PROFILES)
    run.add_argument("--control-dir", required=True, help="absolute path on the bench host")
    for command in (check, run):
        command.add_argument("--seconds", type=int, default=60)
    sub.add_parser("chart", help="show an owner's live trace in a browser on the bench host").add_argument(
        "live", help="absolute path on the bench host, from hold --live")
    sub.add_parser("compare").add_argument("files", nargs=3, type=Path, metavar="JSON")
    args = parser.parse_args(sys.argv[3:])
    if args.command in ("check", "run") and not 10 <= args.seconds <= 3600:
        parser.error("Use 10..3600 seconds")
    if args.command == "check":
        result = check_board(args.seconds)
    elif args.command == "compare":
        result = compare(*(json.loads(path.read_text()) for path in args.files))
    else:
        args.host, args.repo = sys.argv[1:3]
        if not Path(args.live if args.command == "chart" else args.control_dir).is_absolute():
            parser.error("Use an absolute path")
        result = chart(args) if args.command == "chart" else measure(args)
    print(json.dumps(result, indent=2, allow_nan=False))
    if args.command == "check" and not result["board_ready"]:
        sys.exit(1)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
        sys.exit(str(error))
