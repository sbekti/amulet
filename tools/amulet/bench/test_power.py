"""Synthetic board and PPK2 owner. No serial port, SSH or real delay."""
from copy import deepcopy
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import power

ID = "0123456789abcdef"
LABEL = "amulet-wifi-nap-" + ID
ARGS = SimpleNamespace(profile="wifi-nap", seconds=10)


def owner(active=None, record=None):
    return dict(holding=True, battery_header_only=True, transport_ready=True, active_label=active,
                voltage_mv=3700, owner_port="fake", host_monotonic_origin_s=123, raw_truncated=False,
                elapsed_host_s=100, last_data_host_offset_s=99.9, sample_vs_host_drift_s=0.1,
                max_consumer_delay_s=0.1, max_observed_backlog_bytes=0, fault=None, last_record=record,
                receiver=dict(running=True, discarded_bytes=0, invalidated_queue_bytes=0, overflow_count=0),
                **dict.fromkeys(power.LOSS, 0))


def run_fixture(offset=0, current=2000):
    board = dict(id=ID, profile="wifi-nap", valid=True, armed_us=1000000, start_us=6000000, end_us=31000000,
                 off_us=25000000, rest_us=25000000, wifi_start_us=0, wifi_end_us=0)
    capture = dict(label=LABEL, reason="duration_elapsed", host_start_offset_s=offset, host_duration_s=10,
                   sample_count=1000000, decoded_missing_frame_count=0, invalid_sample_count=0,
                   label_late_unassigned_sample_count=0, mean_uA=current, sampled_charge_uC=current * 10)
    return dict(id=ID, profile="wifi-nap", seconds=10, begin_ack_s=10.5, voltage_mv=3700,
                origin=123, sha="abc", capture=capture, board=board)


class PowerTest(unittest.TestCase):
    @patch.object(power, "control")
    def test_board_preflight_only_reads_the_charm(self, control):
        status = dict(version="test", sha="abc", usb=False, battery_pct=50, battery_mv=3700,
                      asleep=True, trial=False)
        for changes, measurement, ready in (
            ({}, {"ready": True, "valid": False}, True),
            ({}, {"ready": False, "valid": True}, False),
            ({}, {"valid": True}, False),
            ({"usb": True, "battery_pct": -1}, {"ready": True}, False),
            ({"asleep": False}, {"ready": True}, False),
            ({"trial": True}, {"ready": True}, False),
            ({"wake_in_s": -1}, {"ready": True}, True),
            ({"wake_in_s": 0}, {"ready": True}, False),
            ({"wake_in_s": 80}, {"ready": True}, False),
            ({"wake_in_s": 81}, {"ready": True}, True),
        ):
            with self.subTest(changes=changes, measurement=measurement), patch.object(
                power, "query", side_effect=[status | changes, measurement]
            ) as query:
                result = power.check_board()
                self.assertIs(result["board_ready"], ready)
                self.assertEqual([c.args[0] for c in query.call_args_list], [">bench?", ">measure?"])
        control.assert_not_called()

    def test_arm_once_and_read_after_reconnect(self):
        expected = run_fixture()
        replies = [dict(usb=False, battery_pct=45, trial=False, asleep=True, sha="abc"),
                   dict(id=ID, seconds=10), ConnectionRefusedError(), expected["board"]]
        states = [owner(), owner(LABEL), owner(record=expected["capture"])]
        with (patch.object(power, "query", side_effect=replies) as query,
              patch.object(power, "control", side_effect=states) as control,
              patch.object(power.secrets, "token_hex", return_value=ID),
              patch.object(power, "time") as clock):
            clock.monotonic.side_effect = [0, 10, 10.5, 21, 22]
            self.assertEqual(power.measure(ARGS), expected)
            self.assertEqual([c.args for c in control.call_args_list], [(ARGS,), (ARGS, LABEL), (ARGS,)])
            self.assertEqual([c.args[0] for c in query.call_args_list],
                             [">bench?", f">measure={ID},wifi-nap,10", ">measure?", ">measure?"])

    def test_owner_faults_never_arm(self):
        for fault in (dict(battery_header_only=False), dict(active_label="another"), dict(read_errors=1),
                      dict(sample_vs_host_drift_s=-3), dict(last_data_host_offset_s=90)):
            with (patch.object(power, "control", return_value=owner() | fault),
                  patch.object(power, "query") as query, self.assertRaises(ValueError)):
                power.measure(ARGS)
            query.assert_not_called()

    def test_missing_ack_never_starts_capture(self):
        with (patch.object(power, "control", return_value=owner()) as control,
              patch.object(power, "query", side_effect=[dict(usb=False, battery_pct=50, trial=False, asleep=True),
                                                         TimeoutError()]), self.assertRaises(TimeoutError)):
            power.measure(ARGS)
        control.assert_called_once_with(ARGS)

    def test_reject_stale_or_contaminated_windows(self):
        clean = run_fixture()
        for field, value in (("board", dict(id="stale")), ("board", dict(off_us=24000000)),
                             ("board", dict(wifi_start_us=5)), ("board", dict(start_us=9000000)),
                             ("capture", dict(sample_count=980000)), ("capture", dict(invalid_sample_count=1)),
                             ("capture", dict(reason="command")), ("capture", dict(decoded_missing_frame_count=1))):
            run = deepcopy(clean)
            run[field].update(value)
            with self.subTest(value=value), self.assertRaises(ValueError):
                power.validate(run)

    def test_allows_for_the_boards_fast_ticks_in_light_sleep(self):
        run = run_fixture()
        run["board"]["armed_us"] = run["board"]["start_us"] - 4976569   # from a real 5 s wait
        power.validate(run)
        run["board"]["armed_us"] = run["board"]["start_us"] - 4800000
        with self.assertRaises(ValueError):
            power.validate(run)

    def test_drift_and_bracketing(self):
        a, b, c = run_fixture(), run_fixture(30, 1000), run_fixture(60, 2100)
        b["sha"] = "variant"
        result = power.compare(a, b, c)
        self.assertEqual(result["delta_uA"], -1050)
        self.assertFalse(result["unresolved"])
        self.assertTrue(power.compare(a, run_fixture(30, 2090), c)["unresolved"])
        with self.assertRaises(ValueError):
            power.compare(c, b, a)
        with self.assertRaises(ValueError):
            power.compare(a, b | dict(voltage_mv=4200), c)

    def test_compare_requires_matching_conditions(self):
        runs = [run_fixture(i) for i in (0, 30, 60)]
        for run in runs:
            run["board"] |= dict(saver=False, phone=True, tailscale=False)
        power.compare(*runs)
        for changed in (dict(saver=True), dict(phone=False), dict(saver=None)):
            variant = runs[1] | dict(board=runs[1]["board"] | changed)
            with self.subTest(changed=changed), self.assertRaisesRegex(ValueError, "Battery Saver"):
                power.compare(runs[0], variant, runs[2])

    def test_tailscale_can_be_the_variant_but_not_drift_in_the_references(self):
        runs = [run_fixture(i) for i in (0, 30, 60)]
        for run, on in zip(runs, (False, True, False)):
            run["board"]["tailscale"] = on
        power.compare(*runs)
        runs[2]["board"]["tailscale"] = True
        with self.assertRaisesRegex(ValueError, "Tailscale"):
            power.compare(*runs)
