"""The time zones (components/muse/muse_tz.c) against the host's tzdata, around every change of a year."""
import os
import shlex
import subprocess
import sys
import tempfile
import unittest
import zoneinfo
from datetime import datetime, timezone
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from host_sanitizers import sanitizer_flags  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "components/muse/muse_tz.c"
MAIN = r"""
#include <stdio.h>
#include <stdlib.h>
#include "muse_tz.h"
int main(int argc, char **argv)
{
    char city[40];
    for (int z = 0; z < MUSE_TZ_COUNT; z++) {
        muse_tz_city(z, city, sizeof(city));
        printf("%s|%s", MUSE_TZ[z].name, city);
        for (int64_t t = atoll(argv[1]); t < atoll(argv[2]); t += atoi(argv[argc - 1])) {
            printf("|%d", muse_tz_offset(z, t));
        }
        printf("\n");
    }
    return 0;
}
"""
START = int(datetime(2026, 12, 1, tzinfo=timezone.utc).timestamp())
END = int(datetime(2028, 1, 5, tzinfo=timezone.utc).timestamp())
STEP = 1800


class TimeZoneTests(unittest.TestCase):
    def test_offsets(self):
        try:
            zoneinfo.ZoneInfo("America/New_York")
        except zoneinfo.ZoneInfoNotFoundError:
            self.skipTest("no tzdata on this host")
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "main.c").write_text(MAIN)
            binary = Path(tmp) / "tz"
            built = subprocess.run([
                *shlex.split(os.environ.get("CC", "cc")), "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                *sanitizer_flags(), "-I", str(SOURCE.parent), str(Path(tmp) / "main.c"), str(SOURCE), "-o", str(binary),
            ], capture_output=True, text=True)
            self.assertEqual(built.returncode, 0, built.stderr)
            run = subprocess.run([str(binary), str(START), str(END), str(STEP)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)
        lines = run.stdout.splitlines()
        names = [line.split("|")[0] for line in lines]
        self.assertEqual(names, sorted(names))
        moments = [datetime.fromtimestamp(t, timezone.utc) for t in range(START, END, STEP)]
        for line in lines:
            name, city, *offsets = line.split("|")
            self.assertEqual(city, name.rsplit("/", 1)[1].replace("_", " "))
            zone = zoneinfo.ZoneInfo(name)
            expected = [int(m.astimezone(zone).utcoffset().total_seconds()) // 60 for m in moments]
            self.assertEqual([int(o) for o in offsets], expected, name)


if __name__ == "__main__":
    unittest.main()
