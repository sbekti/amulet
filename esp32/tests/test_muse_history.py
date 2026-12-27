"""The charm's usage history (muse_history.c), compiled for the host: what it keeps, and what it prints."""

import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from host_sanitizers import sanitizer_flags  # noqa: E402

MUSE = Path(__file__).resolve().parents[1] / "components/muse"

STATE = """
#include <stdbool.h>
#include <stdint.h>
typedef struct { int battery_pct, battery_mv; bool usb, charging, charge_done; } muse_power_t;
"""

FREERTOS = """
#include <string.h>
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) (++*(m))
#define portEXIT_CRITICAL(m) (--*(m))
"""

HARNESS = r"""
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "muse_history.h"

static int64_t now_us = 1000000;
int64_t esp_timer_get_time(void) { return now_us; }
static bool full;
void *heap_caps_malloc(size_t n, unsigned caps) { (void)caps; return full ? NULL : malloc(n); }
void heap_caps_free(void *p) { free(p); }
uint32_t esp_random(void) { return 7; }

static int count(void)
{
    muse_history_event_t e;
    int n = 0;
    for (uint32_t seq = 0; muse_history_read(&seq, &e); seq++) n++;
    return n;
}

static muse_history_event_t nth(int n)
{
    muse_history_event_t e;
    uint32_t seq = 0;
    assert(muse_history_read(&seq, &e));
    seq += n;
    assert(muse_history_read(&seq, &e));
    return e;
}

int main(void)
{
    assert(sizeof(muse_history_event_t) == 24);
    muse_history_note(MUSE_HISTORY_WIFI, 1, NULL);   /* before there's room: the state is known once there is */
    assert(!count());
    now_us += 2000000;
    muse_history_set_size(64);
    assert(count() == 1 && nth(0).kind == MUSE_HISTORY_WIFI && nth(0).at_ds == 30);

    muse_history_note(MUSE_HISTORY_SCREEN, 2, "lift");
    muse_history_note(MUSE_HISTORY_SCREEN, 2, "touch");   /* on already */
    muse_history_note(MUSE_HISTORY_APP, 1, "pomodoro");
    muse_history_note(MUSE_HISTORY_APP, 1, "a-name-longer-than-its-room");
    char app[16];
    assert(muse_history_state(MUSE_HISTORY_APP, app) == 1 && !strcmp(app, "a-name-longer-t") && muse_history_state(MUSE_HISTORY_TALK, NULL) == -1);
    assert(count() == 4 && !strcmp(nth(1).text, "lift") && !strcmp(nth(3).text, "a-name-longer-t"));

    muse_power_t power = { .battery_pct = 80, .battery_mv = 3900 };
    muse_history_note_power(&power);
    power.battery_mv = 3890;                              /* the voltage alone isn't an event */
    muse_history_note_power(&power);
    power.usb = power.charging = true;
    muse_history_note_power(&power);
    assert(count() == 7 && nth(5).value == 80 && nth(5).mv == 3900 && nth(6).value == 2 && nth(6).mv == 3890);
    power.battery_pct = -1;                               /* no reading */
    muse_history_note_power(&power);
    assert(count() == 7);

    const int room = 64 * 1024 / 24;
    for (int i = 0; i < room; i++) muse_history_note(MUSE_HISTORY_TALK, i % 2, NULL);
    assert(count() == room && nth(0).kind == MUSE_HISTORY_TALK);
    muse_history_print(0);                                /* what the lost events said comes first */
    puts("--");
    muse_history_print(room + 5);

    full = true;
    assert(!muse_history_set_size(256) && count() == room);
    full = false;
    now_us += 60000000;
    assert(muse_history_set_size(256) && count() == 6);   /* each kind as it is now */
    for (int i = 0; i < 6; i++) assert(nth(i).at_ds == 630);
    muse_history_clear();
    assert(!count());
    muse_history_set_size(0);
    muse_history_note(MUSE_HISTORY_WIFI, 0, NULL);
    assert(!count());
    return 0;
}
"""


class MuseHistoryTest(unittest.TestCase):
    def test_keeps_changes_and_pages_through_them(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            for name in ("muse_history.c", "muse_history.h"):
                shutil.copy(MUSE / name, tmp)   # beside the stand-ins it includes
            (tmp / "freertos").mkdir()
            (tmp / "main.c").write_text(HARNESS)
            (tmp / "muse_state.h").write_text(STATE)
            (tmp / "freertos/FreeRTOS.h").write_text(FREERTOS)
            (tmp / "esp_attr.h").write_text("#define EXT_RAM_BSS_ATTR\n")
            (tmp / "esp_timer.h").write_text("#include <stdint.h>\nint64_t esp_timer_get_time(void);\n")
            (tmp / "esp_heap_caps.h").write_text("#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 0\n"
                                                 "void *heap_caps_malloc(size_t, unsigned);\nvoid heap_caps_free(void *);\n")
            (tmp / "esp_random.h").write_text("#include <stdint.h>\nuint32_t esp_random(void);\n")
            subprocess.run(["cc", "-std=gnu2x", "-Wall", "-Wextra", "-Werror", *sanitizer_flags(),
                            "-DCONFIG_MUSE_CHARM_UI=1", "-I", str(tmp), str(tmp / "muse_history.c"), str(tmp / "main.c"),
                            "-o", str(tmp / "t")], check=True)
            out = subprocess.run([str(tmp / "t")], check=True, capture_output=True, text=True).stdout
        first, last = out.split("--\n")
        rows = first.splitlines()
        self.assertEqual([r.split()[3] for r in rows if r.startswith("@before")],
                         ["screen", "app", "wifi", "power", "battery"])
        self.assertEqual(sum(r.startswith("@event") for r in rows), 32)
        self.assertRegex(rows[-1], r'^@history \{"boot":7,"before":5,"next":39,"first":7,"end":2737,"holds":2730,"now_ds":30,"unix":\d+\}$')
        self.assertNotIn("@before", last)


if __name__ == "__main__":
    unittest.main()
