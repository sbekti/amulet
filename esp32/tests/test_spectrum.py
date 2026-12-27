"""The spectrum's signal maths (components/muse/muse_spectrum_dsp.c) with known signals, and its device (muse_spectrum.c), on the host."""
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import tempfile
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from host_sanitizers import sanitizer_flags  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
MUSE = ROOT / "components/muse"

DEVICE = r"""
#include <assert.h>
#include <setjmp.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "capabilities_registry.h"
#include "muse_keep.h"
#include "muse_spectrum.h"
static atomic_bool s_leaving;
static bool call, timer, music, update, radio;
static int notes, restarts, captures, looks;
static bool guest;
static bool muse_passcode_guest_blocks(void) { return guest; }
static int kept_open;
static void muse_passcode_keep_open(void) { kept_open++; }
static jmp_buf ended;
static uint32_t samples[1];
#define TAG "spectrum"
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGI(tag, ...) snprintf(logged, sizeof(logged), __VA_ARGS__)
static char logged[128];
static int64_t esp_timer_get_time(void) { static int64_t t; return t += 1000; }
#define uxTaskGetStackHighWaterMark(task) 1
#define MUSE_RESTART_SPECTRUM 1
#define portMAX_DELAY 0
#define xSemaphoreTake(lock, wait) assert(!lock++)
#define xSemaphoreGive(lock) assert(!--lock)
#define vTaskDelete(task) longjmp(ended, 1)
static int s_lock;
static muse_spectrum_t spectrum = { .counted = 1 }, *s_heard = &spectrum;
#define RTC_NOINIT_ATTR
#define SSID(s, ...) { .ssid = s, __VA_ARGS__ }
enum { pdPASS = 1 };
static bool opened = true;
bool muse_spectrum_app_open(void) { return opened; }
static int aps;
static void (*meanwhile)(void);                     /* what happens while it scans */
void muse_spectrum_scan(void (*each)(int8_t rssi, uint8_t channel, const char *ssid)) {   /* in no order */
    char name[33] = "";
    assert(!restarts);
    for (int i = 0; i < aps; i++, memset(name, 'x', 32)) each((int8_t)(-90 + i * 7 % 40), (uint8_t)(1 + i % 13), name);
    if (meanwhile) meanwhile();
}
static void a_call_begins(void) { call = true; }
static void the_app_closes(void) { opened = false; }
static int xTaskCreate(void (*task)(void *), const char *n, int stack, void *arg, int prio, void *out) {
    (void)n, (void)stack, (void)prio, (void)out;
    if (!setjmp(ended)) task(arg);
    return pdPASS;
}
static bool mode;
bool muse_spectrum_mode(void) { return mode; }
static void vTaskDelay(int ticks) { assert(ticks > 0 && !s_lock); if (captures == 1500) radio = false; if (captures == 5000) longjmp(ended, 2); }
static bool muse_voice_in_call(void) { return call; }
static int muse_voice_notes_saved(void) { return notes; }
static bool muse_music_playing(void) { return music; }
static bool muse_recorder_on(void) { return false; }
bool muse_keep_first(muse_keep_t *out) { (void)out; return timer; }
bool muse_spectrum_updating(void) { return update; }
static void muse_restart_soon(int why) { assert(why == MUSE_RESTART_SPECTRUM && kept_open == 1); restarts++; }
static const uint32_t *muse_spectrum_radio_capture(void) { captures++; return radio ? samples : NULL; }
bool muse_spectrum_hear(const muse_spectrum_t *s, const uint32_t *words, int count, muse_spectrum_snapshot_t *heard) {
    assert(!s_lock);                                /* the app never waits for this */
    return s && words && count && heard && captures % 50;
}
void muse_spectrum_add(muse_spectrum_t *s, const muse_spectrum_snapshot_t *heard) { assert(s && heard && s_lock); }
bool muse_spectrum_take(muse_spectrum_t *s, muse_spectrum_sweep_t *sweep) { memset(sweep, 7, sizeof(*sweep)); return s && looks++; }
void muse_spectrum_take_density(const muse_spectrum_t *s, muse_spectrum_density_t density) { assert(s && s_lock); density[0][0] = 9; }
#define MUSE_SPECTRUM_SAMPLES 1
@SOURCES@
static int now(void) { float v; assert(device_read(NULL, &v) == 1); return (int)v; }
static int start(void) { return device_call(NULL, 0, NULL, 0, NULL); }
int main(void) {
    struct { bool *is; int state; } waits[] = { { &call, 3 }, { &timer, 4 }, { &music, 5 }, { &update, 7 } };
    muse_spectrum_sweep_t sweep;
    assert(now() == 0 && muse_spectrum_read(&sweep) < 0);
    for (int i = 0; i < 4; i++) {
        *waits[i].is = true;
        assert(now() == waits[i].state && start() == CAPABILITY_BUSY);
        *waits[i].is = false;
    }
    notes = 1;
    assert(now() == 6 && start() == CAPABILITY_BUSY && !restarts);
    notes = 0;
    guest = true;                                   /* the restart would end Guest Mode */
    assert(now() == 0 && start() == CAPABILITY_BUSY && !restarts);
    guest = false;
    const muse_spectrum_ssid_t *list;
    aps = 40;
    s_ssids.count = 0x5a5a5a;                       /* as RTC memory is at power-on */
    mode = true;
    assert(!muse_spectrum_ssids(&list));
    meanwhile = a_call_begins;
    assert(!start() && !restarts && start() == CAPABILITY_BUSY);
    call = false;
    meanwhile = the_app_closes;
    assert(!start() && !restarts);
    opened = true;
    meanwhile = NULL;
    assert(!start() && restarts == 1 && device_call(NULL, 1, NULL, 0, NULL) < 0);
    assert(!start() && restarts == 1);              /* once is enough */
    assert(muse_spectrum_ssids(&list) == 24 && list[0].rssi == -51 && list[23].rssi == -74 && !list[0].name[32]);
    for (int i = 1; i < 24; i++) assert(list[i].rssi == list[i - 1].rssi - 1);
    mode = false;
    assert(!muse_spectrum_ssids(&list));
    s_state = RUNNING;
    timer = true;                                   /* nothing it would cut short now */
    assert(now() == 1 && start() == CAPABILITY_BUSY && restarts == 1);
    assert(muse_spectrum_read(&sweep) == 0 && muse_spectrum_read(&sweep) == 509 && !s_lock);
    static muse_spectrum_density_t density;
    assert(muse_spectrum_read_density(density) == 60 * 240 && density[0][0] == 9 && !s_lock);
    radio = true;
    if (!setjmp(ended)) listen(NULL);
    assert(captures == 1599 && now() == 2);         /* a blank one now and then is no failure, 100 in a row are: the 1500th, then none */
    assert(!strncmp(logged, "1000 snapshots, 20 missed, 1000 us each", 39));
    assert(muse_spectrum_read(&sweep) < 0 && muse_spectrum_read_density(density) < 0 && !start());
    return 0;
}
"""


class SpectrumTest(unittest.TestCase):
    def test_device(self):
        source = (MUSE / "muse_spectrum.c").read_text()
        parts = [re.search(r"^enum \{ OFF.*?\};\nenum .*?\};\n", source, re.M | re.S).group(), "static volatile int s_state = OFF;",
                 re.search(r"^static RTC_NOINIT_ATTR.*\n", source, re.M).group()]
        for name in ("state", "device_read", "can_start", "keep_ssid", "leave", "device_call", "muse_spectrum_ssids", "hear", "listen", "muse_spectrum_read", "muse_spectrum_read_density"):
            parts.append(re.search(r"^[a-z][^\n;]*\b" + name + r"\([^;{]*\)\n\{.*?^\}\n", source, re.M | re.S).group())
        cc = shlex.split(os.environ.get("CC", "cc"))
        with tempfile.TemporaryDirectory() as tmp:
            Path(tmp, "sdkconfig.h").write_text("#define CONFIG_MUSE_SPECTRUM 1\n")
            Path(tmp, "device.c").write_text(DEVICE.replace("@SOURCES@", "\n".join(parts)))
            subprocess.run([*cc, "-std=gnu11", "-g", *sanitizer_flags("-fno-sanitize-recover=all"), "-Wall", "-Wextra", "-Werror", f"-I{tmp}",
                            f"-I{MUSE}", f"-I{ROOT / 'components/capabilities_registry/include'}", f"{tmp}/device.c", "-o", f"{tmp}/device"], check=True)
            subprocess.run([f"{tmp}/device"], check=True, timeout=60)

    def test_signal_maths(self):
        cc = shlex.split(os.environ.get("CC", "cc"))
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run([*cc, "-std=gnu11", "-g", "-O2", *sanitizer_flags("-fno-sanitize-recover=all"), "-Wall", "-Wextra", "-Werror",
                            "-Wno-unused-function", f"-I{MUSE}", f"-I{ROOT / 'tests'}", f"-I{ROOT / 'tests/esp_dsp'}", ROOT / "tests/spectrum_dsp_harness.c",
                            MUSE / "muse_spectrum_dsp.c", MUSE / "muse_fft.c", "-o", f"{tmp}/spectrum", "-lm"], check=True)
            run = subprocess.run([f"{tmp}/spectrum"], capture_output=True, text=True, timeout=300)
            self.assertEqual((run.returncode, run.stdout), (0, "ok\n"), run.stderr)


if __name__ == "__main__":
    unittest.main()
