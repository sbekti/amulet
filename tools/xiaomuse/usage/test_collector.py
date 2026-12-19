import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import collector


class Usage(unittest.TestCase):
    def test_snapshot_only_contains_meter_data(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(collector, "CACHE", Path(tmp)):
            data = {"session_id": "private", "rate_limits": {
                "five_hour": {"used_percentage": 0, "resets_at": 2000000000},
                "seven_day": {"used_percentage": 105, "resets_at": 2000000000}}}
            collector.save("claude", collector.claude(data))
            collector.save("claude", collector.claude({}))
            result = json.loads(collector.snapshot())
            self.assertEqual(result["claude"]["windows"], [{"minutes": 300, "used": 0, "reset": 2000000000}])
            self.assertNotIn("private", str(result))
            self.assertNotIn("codex", result)

    def test_codex_uses_the_correct_bucket(self):
        def limits(percent):
            return {"primary": {"windowDurationMins": 300, "usedPercent": percent, "resetsAt": 2000000000}}
        data = {"rateLimits": limits(10), "rateLimitsByLimitId": {"codex": limits(70)}}
        self.assertEqual(next(collector.codex(data))["used"], 70)
        del data["rateLimitsByLimitId"]
        self.assertEqual(next(collector.codex(data))["used"], 10)
