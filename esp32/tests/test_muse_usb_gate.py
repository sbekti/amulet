"""Which lines the charm's USB console runs: not set up, Developer off, on, and locked."""
from pathlib import Path
import subprocess
import tempfile
import unittest

MUSE = Path(__file__).resolve().parents[1] / "components/muse"
HARNESS = r"""
#include "muse_usb_gate.h"
#include <assert.h>

int main(void)
{
    static const char *const debug[] = { "", "ui?", "ui.tap=text=x", "ui.wait=text=x", "ui.set=x", "reduce_motion=1", "log.recent", "sdk_token=x", "wifi.forget", "setup.reset", "update.arm",
                                         "pass clear", "page=settings", "statusx", "wake.on", "tap=pass.reset",
                                         "tap=pass.forgot", "tap=pass.11", "tap=pass." };
    static const char *const keypad[] = { "wake", "wake?", "page?", "pass", "ui.idle", "ui.idle=3000", "tap=pass.0", "tap=pass.9" };
    for (unsigned i = 0; i < sizeof(debug) / sizeof(*debug); i++) {
        assert(muse_usb_allows(debug[i], false, false, false, false));   /* no owner yet */
        assert(!muse_usb_allows(debug[i], true, false, false, false));
        assert(muse_usb_allows(debug[i], true, true, false, false));
        assert(!muse_usb_allows(debug[i], true, true, true, false));
        assert(!muse_usb_allows(debug[i], false, false, true, false));
    }
    for (unsigned i = 0; i < sizeof(keypad) / sizeof(*keypad); i++) {
        assert(!muse_usb_allows(keypad[i], true, false, true, true));
        assert(muse_usb_allows(keypad[i], true, true, true, true));
    }
    assert(muse_usb_allows("press=1,2", true, true, true, false));    /* opens the keypad */
    assert(!muse_usb_allows("press=1,2", true, true, true, true));    /* could press Forgot Passcode */
    assert(muse_usb_allows("status", true, false, true, true));
    assert(muse_usb_allows("version", true, false, true, true));
}
"""


class UsbGateTest(unittest.TestCase):
    def test_each_state(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "gate"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", "-I", MUSE, "-x", "c", "-", "-o", binary],
                           input=HARNESS, text=True, check=True)
            subprocess.run([binary], check=True)


if __name__ == "__main__":
    unittest.main()
