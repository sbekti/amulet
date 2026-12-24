"""Battery measurements with a PPK2 in place of the battery (amulet power). WIRELESS.md has the procedure.

The PPK2 is on the bench host's USB. start sends what a session needs there and runs it as the user service amulet-power:
the PPK2's owner (esp32/tools/power), guard.py and chart.py. It is the charm's only supply, so it outlives this
connection and a logout. stop cuts the power, brings the recording here and leaves nothing there.
"""
import argparse
from datetime import datetime
import hashlib
import io
import json
import math
from pathlib import Path
import secrets
import shlex
import subprocess
import sys
import tarfile
import time

from link import wireless_query as query

PROFILES = ("idle", "wifi-on", "wifi-nap")
CHART_URL = "http://127.0.0.1:4560"  # chart.py on the bench host
BENCH = Path(__file__).resolve().parent
OWNER = BENCH.parents[2] / "esp32/tools/power"
RECORDINGS = Path.home() / ".local/share/amulet/power"
THERE = "~/.local/state/amulet-power"   # on the bench host, for as long as a session lasts
CONTROL = '"$XDG_RUNTIME_DIR"/amulet-power'   # the owner's commands: in memory, so that they work with a full disk
# Asleep, the bench host can't guard. This holds only while someone is logged in at its screen.
AWAKE = "systemd-inhibit --what=sleep:handle-lid-switch --who=amulet --why='Guarding the charm'"
UNIT = "amulet-power"
QUESTIONS = ("The battery is out of the charm, and nothing but the PPK2 can power it",
             "The lead's polarity was checked against the charm's connector",
             "USB is out of the charm, and stays out until the session has stopped")
# The guard is ready, and the bench host kept awake, before the owner turns the output on. When the owner ends, systemd
# ends the others.
SESSION = """cd {there}/{name} && mkfifo guarding || exit 1
export TMPDIR={there} PYTHONPATH=$(printf %s: {there} {there}/*.whl) PYTHONDONTWRITEBYTECODE=1
{awake} python3 ../guard.py live.jsonl {control} > guarding 2> guard.log &
read -r line < guarding && rm guarding || exit 1
(until [ -e live.jsonl ]; do sleep 0.1; done; exec python3 ../chart.py live.jsonl > /dev/null 2>&1) &
exec python3 ../power/ppk2_profile.py hold {options} --output ppk.jsonl --live live.jsonl --control-dir {control} 2> owner.log
"""
LOSS = ("decoded_missing_frame_count", "total_invalid_samples", "late_unassigned_sample_count", "read_errors")


def there(host, command, **options):
    """COMMAND's output, run in a shell on the bench host."""
    done = subprocess.run(["ssh", "-o", "BatchMode=yes", host, command], capture_output=True, **options)
    if done.returncode:
        raise ValueError(done.stderr.decode().strip() or f"{host} answered with status {done.returncode}")
    return done.stdout


def tool(host, *words):
    """The JSON that the owner's command answers."""
    wheels = f"PYTHONPATH=$(printf %s: {THERE}/*.whl) PYTHONDONTWRITEBYTECODE=1"
    return json.loads(there(host, f"cd {THERE} && {wheels} python3 power/ppk2_profile.py {' '.join(words)}", timeout=15))


def control(args, label=None):
    # Never retry a timed begin on a lost reply.
    command = ["begin", "--label", label, "--duration-s", str(args.seconds)] if label else ["status"]
    return tool(args.host, f"control --control-dir {CONTROL}", shlex.join(command))


def agree(statements):
    """Only a person at a terminal can vouch for the wiring."""
    for statement in statements:
        if not sys.stdin.isatty() or input(f"{statement}. Type yes: ").strip().lower() != "yes":
            raise ValueError("Not confirmed, so nothing was changed.")


def running(host):
    """Whether the session's service or its owner is there: a service that is told to stop can leave the owner behind."""
    state = there(host, f"systemctl --user is-active {UNIT}; pgrep -f '[p]pk2_profile.py hold'; true")
    return state.strip() not in (b"inactive", b"failed")


def clean(host):
    there(host, f"[ ! -e {THERE}/linger ] || loginctl disable-linger; rm -rf {THERE} {CONTROL}")


def start(args):
    if there(args.host, f"ls -d {THERE} 2> /dev/null || true"):
        raise ValueError("The last session is still there. Look with amulet power status, and end it with amulet power stop.")
    agree(QUESTIONS)
    name = datetime.now().strftime("%Y-%m-%d-%H%M%S")
    bundle = io.BytesIO()
    with tarfile.open(fileobj=bundle, mode="w") as tar:
        for path in (*OWNER.glob("*.py"), *(BENCH / n for n in ("guard.py", "chart.py", "chart.html")), *args.wheels):
            tar.add(path, f"power/{path.name}" if path.parent == OWNER else path.name)
    # A second start fails at its own mkdir, and leaves the first one's files alone.
    there(args.host, f"umask 077 && mkdir -p $(dirname {THERE}) && mkdir {THERE} && mkdir {THERE}/{name} && tar -xC {THERE}",
          input=bundle.getvalue())
    try:
        ports = [port["port"] for port in tool(args.host, "discover")]
        if args.port not in ports and (args.port or len(ports) != 1):
            raise ValueError(f"Choose the PPK2's port with --port: {', '.join(ports) or 'none found'}")
        options = ["--port", args.port or ports[0], "--voltage-mv", str(args.voltage_mv), "--receiver-max-bytes", "16777216",
                   "--ack-battery-header-only", "--ack-battery-isolated", "--ack-source-wiring", "--ack-no-charging-backfeed"]
        options += ["--raw", "raw.bin"] if args.raw else []
        script = SESSION.format(there=THERE, name=name, control=CONTROL, awake=AWAKE, options=shlex.join(options))
        there(args.host, f"[ -e /var/lib/systemd/linger/$USER ] || {{ loginctl enable-linger && touch {THERE}/linger; }}")
        there(args.host, shlex.join(["systemd-run", "--user", "--quiet", "--collect", f"--unit={UNIT}",
                                     "--property=SendSIGKILL=no", "--expand-environment=no", "sh", "-c", script]))
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline and running(args.host):
            time.sleep(0.5)
            try:
                state = control(args)
            except ValueError:   # not listening yet
                continue
            if state["transport_ready"]:
                return dict(ready=True, voltage_mv=state["voltage_mv"], recording=name, chart=CHART_URL, chart_on=args.host)
        raise ValueError("The session didn't start:\n" + there(args.host, f"cat {THERE}/{name}/*.log").decode())
    except BaseException:
        if running(args.host):
            print("The charm may have power. Look with amulet power status.", file=sys.stderr)
        else:
            clean(args.host)
        raise


def stop(args):
    if running(args.host):
        agree(["USB is still out of the charm. Cut its power"])
        state = tool(args.host, f"control --control-dir {CONTROL} power_off --confirmed")
        if state["cleanup_errors"] or not state["power_off_confirmed"]:
            raise ValueError(f"The output may still be on. Check it with a meter: {state['cleanup_errors']}")
        while running(args.host):
            time.sleep(0.2)
    name = there(args.host, f"cd {THERE} && ls -d 2*").decode().strip()
    files = f"find {name} -type f"
    sums = there(args.host, f"cd {THERE} && {files} -exec sha256sum {{}} +").decode().splitlines()
    RECORDINGS.mkdir(parents=True, exist_ok=True)
    with tarfile.open(fileobj=io.BytesIO(there(args.host, f"cd {THERE} && {files} -print0 | tar -c --null -T -"))) as tar:
        tar.extractall(RECORDINGS, filter="data")
    for line in sums:
        digest, _, path = line.partition("  ")
        with open(RECORDINGS / path, "rb") as file:
            if hashlib.file_digest(file, "sha256").hexdigest() != digest:
                raise ValueError(f"{path} arrived damaged. The bench host still has it.")
    clean(args.host)
    try:
        end = json.loads((RECORDINGS / name / "ppk.jsonl").read_text().splitlines()[-1])
        off = end["type"] == "finish" and not end["cleanup_errors"]
    except (OSError, IndexError, ValueError):   # cut short, as by a full disk
        off = False
    if not off:
        print("The session ended without turning the output off. Check it with a meter.", file=sys.stderr)
    return dict(recording=str(RECORDINGS / name), guard=(RECORDINGS / name / "guard.log").read_text().strip() or None)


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
    # The board times its 5 s with RTOS ticks, which run up to 2% fast while it light sleeps.
    if not (4.8e6 <= board["start_us"] - board["armed_us"] <= 7e6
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
    host, *wheels = sys.argv[1:sys.argv.index("--")]
    parser = argparse.ArgumentParser(prog="amulet power", description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    begin = sub.add_parser("start", help="power the charm, guarded, with a live chart")
    begin.add_argument("--voltage-mv", type=int, default=3700, help="3500 to 4200")
    begin.add_argument("--port", help="the PPK2's port on the bench host, when it shows more than one")
    begin.add_argument("--raw", action="store_true", help="also keep every sample, up to 64 MiB. Timed runs then refuse")
    sub.add_parser("status", help="what the session says")
    sub.add_parser("stop", help="cut the power, and bring the recording here")
    check = sub.add_parser("check", help="read charm readiness without contacting the PPK2")
    run = sub.add_parser("run")
    run.add_argument("profile", choices=PROFILES)
    for command in (check, run):
        command.add_argument("--seconds", type=int, default=60)
    sub.add_parser("compare").add_argument("files", nargs=3, type=Path, metavar="JSON")
    args = parser.parse_args(sys.argv[sys.argv.index("--") + 1:])
    args.host, args.wheels = host, [Path(wheel) for wheel in wheels]
    if args.command in ("check", "run") and not 10 <= args.seconds <= 3600:
        parser.error("Use 10..3600 seconds")
    if args.command == "start" and not 3500 <= args.voltage_mv <= 4200:
        parser.error("Use 3500..4200 mV")
    if args.command == "check":
        result = check_board(args.seconds)
    elif args.command == "compare":
        result = compare(*(json.loads(path.read_text()) for path in args.files))
    else:
        result = dict(start=start, status=control, stop=stop, run=measure)[args.command](args)
    print(json.dumps(result, indent=2, allow_nan=False))
    if args.command == "check" and not result["board_ready"]:
        sys.exit(1)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
        sys.exit(str(error))
