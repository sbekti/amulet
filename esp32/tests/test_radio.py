"""The radio device (components/muse/muse_radio.c), on the host: restart
ownership, failure recovery, app switching, and the radio lifecycle."""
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
#include <stdlib.h>
#include <string.h>
#include "capabilities_registry.h"
#include "host_compat.h"
#include "muse_keep.h"
#include "muse_radio.h"
#define TAG "radio"
#define RTC_NOINIT_ATTR
#define SAVED_MAGIC 0x52414449u
#define MUSE_RESTART_RADIO 10
#define portMAX_DELAY 0
#define xSemaphoreTake(lock, wait) assert(!lock++)
#define xSemaphoreGive(lock) assert(!--lock)
#define vTaskDelete(task) longjmp(ended, 1)
#define xTaskNotifyGive(task) ((void)(task))
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) ((void)(m))
#define portEXIT_CRITICAL(m) ((void)(m))
enum { pdPASS = 1 };
static bool call, timer, music, update, guest, scan_ok = true;
static int notes, restarts, aps, rescan_n, rescan_fail;
static char running[32] = "scanner";
static void (*meanwhile)(void);
static jmp_buf ended;
static bool muse_passcode_guest_blocks(void) { return guest; }
bool muse_radio_updating(void) { return update; }
bool muse_radio_app_open(void) { return !strcmp(running, muse_radio_app_id()); }
void muse_radio_running_id(char *out, size_t cap) { strlcpy(out, running, cap); }
static void a_call_begins(void) { call = true; }
static void switch_app(void) { strlcpy(running, "other", sizeof running); }
static int scan_now(muse_radio_net_t *out)
{
    if (rescan_fail) return -1;
    memset(out, 0, sizeof(*out) * MUSE_RADIO_NETS);
    for (int i = 0; i < rescan_n; i++) {
        out[i].rssi = (int8_t)(-50 - i);
        out[i].channel = (uint8_t)(1 + i);
        out[i].bssid[0] = (uint8_t)(i + 1);
        snprintf(out[i].ssid, sizeof out[i].ssid, "net%d", i);
    }
    return rescan_n;
}
bool muse_radio_scan(void (*each)(const muse_radio_net_t *net))
{
    for (int i = 0; i < aps; i++) {
        muse_radio_net_t net = { .rssi = (int8_t)(-60 - i), .channel = (uint8_t)(1 + i), .auth = 3 };
        net.bssid[0] = (uint8_t)(i + 1);
        snprintf(net.ssid, sizeof net.ssid, "ap%d", i);
        each(&net);
    }
    if (meanwhile) meanwhile();
    return scan_ok;
}
static bool muse_voice_in_call(void) { return call; }
static int muse_voice_notes_saved(void) { return notes; }
static bool muse_music_playing(void) { return music; }
bool muse_keep_first(muse_keep_t *out) { (void)out; return timer; }
static void muse_restart_soon(int why) { assert(why == MUSE_RESTART_RADIO); restarts++; }
static int xTaskCreate(void (*task)(void *), const char *n, int stack, void *arg, int prio, void *out)
{
    (void)n, (void)stack, (void)prio, (void)out;
    if (!setjmp(ended)) task(arg);
    return pdPASS;
}
@SOURCES@
static int now(void) { float v[5]; assert(device_read(NULL, v) == 5); return (int)v[0]; }
static int job_now(void) { float v[5]; assert(device_read(NULL, v) == 5); return (int)v[1]; }
static int names_now(void) { float v[5]; assert(device_read(NULL, v) == 5); return (int)v[3]; }
static int start(void) { return device_call(NULL, MUSE_RADIO_ACT_START, NULL, 0, NULL); }
static int scan(void) { return device_call(NULL, MUSE_RADIO_ACT_SCAN, NULL, 0, NULL); }
static int monitor(void) { return device_call(NULL, MUSE_RADIO_ACT_MONITOR, NULL, 0, NULL); }
static int stop(void) { return device_call(NULL, MUSE_RADIO_ACT_STOP, NULL, 0, NULL); }
int main(void)
{
    struct { bool *is; int state; } waits[] = { { &call, 3 }, { &timer, 4 }, { &music, 5 }, { &update, 7 } };
    assert(now() == 0 && s_rx_channel == 1 && s_chan[0] == 0);
    for (int i = 0; i < 4; i++) {
        *waits[i].is = true;
        assert(now() == waits[i].state && start() == CAPABILITY_BUSY && !restarts);
        *waits[i].is = false;
    }
    notes = 1;
    assert(now() == 6 && start() == CAPABILITY_BUSY && !restarts);
    notes = 0;
    guest = true;
    assert(now() == 0 && start() == CAPABILITY_BUSY && !restarts);
    guest = false;
    /* The app that asked is captured before the scan, not after it. */
    aps = 3;
    meanwhile = switch_app;
    assert(!start() && !restarts && !strcmp(s_saved.app, "scanner"));
    assert(!strcmp(running, "other"));
    meanwhile = NULL;
    strlcpy(running, "scanner", sizeof running);
    assert(!start() && restarts == 1 && s_saved.count == 3);
    atomic_store(&s_leaving, false);   /* a restart clears RAM; the next start is a fresh boot */
    /* A call that begins during the scan stops the restart. */
    meanwhile = a_call_begins;
    assert(!start() && restarts == 1 && now() == 3);
    call = false;
    meanwhile = NULL;
    /* A failed scan reports FAILED and saves nothing. */
    scan_ok = false;
    assert(!start() && restarts == 1 && now() == 2 && s_saved.count == 0);
    scan_ok = true;
    /* FAILED does not skip the start checks: every blocker still blocks. */
    for (int i = 0; i < 4; i++) {
        *waits[i].is = true;
        assert(now() == waits[i].state && start() == CAPABILITY_BUSY && restarts == 1);
        *waits[i].is = false;
    }
    notes = 1;
    assert(now() == 6 && start() == CAPABILITY_BUSY && restarts == 1);
    notes = 0;
    /* And a clear FAILED start recovers. */
    assert(!start() && restarts == 2);
    atomic_store(&s_leaving, false);
    atomic_store(&s_state, OFF);
    /* In radio mode: scan, then monitor, never both at once. */
    atomic_store(&s_state, RUNNING);
    timer = true;   /* nothing it would cut short now */
    assert(now() == 1 && start() == -1 && restarts == 2);
    timer = false;
    assert(scan() == 0 && job_now() == MUSE_RADIO_ACT_SCAN);
    assert(monitor() == CAPABILITY_BUSY);
    rescan_n = 2;
    rescan_fail = false;
    rescan();
    assert(s_net_count == 2 && names_now() == 2 && now() == 1);
    atomic_store(&s_job, JOB_NONE);
    assert(monitor() == 0 && job_now() == MUSE_RADIO_ACT_MONITOR);
    assert(stop() == 0 && atomic_load(&s_stop));
    atomic_store(&s_stop, false);
    atomic_store(&s_job, JOB_NONE);
    /* A failed rescan clears the list and reports FAILED. */
    assert(scan() == 0);
    rescan_fail = true;
    rescan();
    assert(s_net_count == 0 && names_now() == 0 && now() == 2);
    assert(scan() == -1);
    assert(!start() && restarts == 3);
    puts("ok");
    return 0;
}
"""


class RadioTest(unittest.TestCase):
    def test_util(self):
        cc = shlex.split(os.environ.get("CC", "cc"))
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run([*cc, "-std=gnu11", "-g", *sanitizer_flags("-fno-sanitize-recover=all"), "-Wall", "-Wextra", "-Werror",
                            f"-I{MUSE}", ROOT / "tests/radio_util_harness.c", MUSE / "muse_radio_util.c",
                            "-o", f"{tmp}/radio"], check=True)
            run = subprocess.run([f"{tmp}/radio"], capture_output=True, text=True, timeout=60)
            self.assertEqual((run.returncode, run.stdout), (0, "ok\n"), run.stderr)

    def test_device(self):
        source = (MUSE / "muse_radio.c").read_text()
        enums = "\n".join(re.search(r"^enum \{ " + name + r".*?\};\n", source, re.M | re.S).group()
                          for name in ("OFF", "JOB_NONE", "STACK"))
        parts = [enums,
                 "static atomic_int s_state = OFF;",
                 "static atomic_bool s_leaving;",
                 "static atomic_bool s_stop;",
                 "static atomic_int s_job = JOB_NONE;",
                 "static volatile uint32_t s_count, s_names;",
                 "static volatile uint8_t s_channel;",
                 "static volatile uint8_t s_rx_channel = 1;",
                 "static uint32_t s_chan[MUSE_RADIO_CHANNELS];",
                 "static portMUX_TYPE s_job_mux = portMUX_INITIALIZER_UNLOCKED;",
                 "static int s_lock;",
                 "static void *s_worker;",
                 "static int s_net_count;",
                 "static muse_radio_net_t s_nets[MUSE_RADIO_NETS];",
                 "static RTC_NOINIT_ATTR struct { uint32_t magic; int count; muse_radio_net_t nets[MUSE_RADIO_NETS]; char app[32]; } s_saved;"]
        for name in ("blockers", "state", "device_read", "can_start", "insert_net", "keep_net", "save_net",
                     "leave", "device_call", "rescan", "muse_radio_app_id"):
            parts.append(re.search(r"^[a-z][^\n;]*\b" + name + r"\([^;{]*\)\n\{.*?^\}\n", source, re.M | re.S).group())
        cc = shlex.split(os.environ.get("CC", "cc"))
        with tempfile.TemporaryDirectory() as tmp:
            Path(tmp, "sdkconfig.h").write_text("#define CONFIG_MUSE_RADIO 1\n")
            Path(tmp, "device.c").write_text(DEVICE.replace("@SOURCES@", "\n".join(parts)))
            subprocess.run([*cc, "-std=gnu11", "-g", *sanitizer_flags("-fno-sanitize-recover=all"), "-Wall", "-Wextra", "-Werror",
                            f"-I{tmp}", f"-I{MUSE}", f"-I{ROOT / 'components/capabilities_registry/include'}",
                            f"-I{ROOT / 'tests'}", f"{tmp}/device.c", "-o", f"{tmp}/device"], check=True)
            run = subprocess.run([f"{tmp}/device"], capture_output=True, text=True, timeout=60)
            self.assertEqual((run.returncode, run.stdout), (0, "ok\n"), run.stderr)


if __name__ == "__main__":
    unittest.main()
