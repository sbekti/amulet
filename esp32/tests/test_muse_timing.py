"""The charm's power timings and their test values (muse_timing.c), compiled for the host."""

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

MUSE = Path(__file__).resolve().parents[1] / "components/muse"

HARNESS = r"""
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "muse_timing.h"

static int64_t now_us = 5000000;
int64_t esp_timer_get_time(void) { return now_us; }
int muse_settings_nap_s(void) { return 60; }

int main(void)
{
    char json[128];
    assert(muse_timing_s(MUSE_TIMING_NAP) == 60 && muse_timing_s(MUSE_TIMING_SAVER_NAP) == 10 && !muse_timing_test_left_s());
    assert(!muse_timing_test("nope", 5) && !muse_timing_test("nap", 0) && !muse_timing_test("nap", 3601));
    assert(!muse_timing_test_left_s());

    assert(muse_timing_test("nap", 5) && muse_timing_test("saver_codecs", 1));
    assert(muse_timing_s(MUSE_TIMING_NAP) == 5 && muse_timing_s(MUSE_TIMING_SAVER_CODECS) == 1);
    muse_timing_json(json, sizeof(json));
    assert(!strcmp(json, "{\"nap\":5,\"saver_nap\":10,\"saver_screen\":10,\"saver_codecs\":1,\"flashlight\":120,\"test_left_s\":900}"));

    now_us += (int64_t)MUSE_TIMING_TEST_S * 1000000;   /* they end by themselves, and stay ended as another starts */
    assert(muse_timing_s(MUSE_TIMING_NAP) == 60 && !muse_timing_test_left_s());
    assert(muse_timing_test("saver_nap", 2));
    assert(muse_timing_s(MUSE_TIMING_NAP) == 60 && muse_timing_s(MUSE_TIMING_SAVER_NAP) == 2);
    muse_timing_reset();
    assert(muse_timing_s(MUSE_TIMING_SAVER_NAP) == 10 && !muse_timing_test_left_s());
    return 0;
}
"""


class MuseTimingTest(unittest.TestCase):
    def test_test_values_end_and_reset(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            for name in ("muse_timing.c", "muse_timing.h"):
                shutil.copy(MUSE / name, tmp)   # beside the stand-ins it includes
            (tmp / "main.c").write_text(HARNESS)
            (tmp / "esp_timer.h").write_text("#include <stdint.h>\nint64_t esp_timer_get_time(void);\n")
            (tmp / "muse_settings.h").write_text("int muse_settings_nap_s(void);\n")
            subprocess.run(["cc", "-std=gnu2x", "-Wall", "-Wextra", "-Werror", str(tmp / "muse_timing.c"), str(tmp / "main.c"),
                            "-o", str(tmp / "t")], check=True)
            subprocess.run([str(tmp / "t")], check=True)


if __name__ == "__main__":
    unittest.main()
