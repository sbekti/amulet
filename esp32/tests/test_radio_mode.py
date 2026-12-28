"""A radio app's restart (components/muse/muse_radio_mode.c), on the host: what holds it back, before it and while it prepares."""
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from host_sanitizers import sanitizer_flags  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
MUSE = ROOT / "components/muse"

FAKES = r"""
#pragma once
#include <assert.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define RTC_NOINIT_ATTR
enum { pdPASS = 1 };
extern jmp_buf ended;
#define vTaskDelete(task) longjmp(ended, 1)
int xTaskCreate(void (*task)(void *), const char *name, int stack, void *arg, int priority, void *out);
bool muse_voice_in_call(void);
int muse_voice_notes_saved(void);
bool muse_recorder_on(void);
bool muse_music_playing(void);
bool muse_passcode_guest_blocks(void);
void muse_passcode_keep_open(void);
"""
HEADERS = ("esp_attr.h", "freertos/FreeRTOS.h", "freertos/task.h", "muse_music.h", "muse_passcode.h", "muse_recorder.h", "muse_voice.h")

TEST = r"""
#include "muse_radio_mode.c"

jmp_buf ended;
static bool mode, call, records, timer, music, update, guest, no_task;
static int notes, prepared, kept_open, restarts, last_why;
static char running[32] = "scanner";
static void (*task)(void *), (*meanwhile)(void);

bool muse_voice_in_call(void) { return call; }
int muse_voice_notes_saved(void) { return notes; }
bool muse_recorder_on(void) { return records; }
bool muse_music_playing(void) { return music; }
bool muse_keep_first(muse_keep_t *out) { (void)out; return timer; }
bool muse_passcode_guest_blocks(void) { return guest; }
void muse_passcode_keep_open(void) { kept_open++; }
bool muse_radio_mode_updating(void) { return update; }
void muse_radio_mode_running_app(char *id, size_t cap) { snprintf(id, cap, "%s", running); }
bool muse_restart_radio_mode(void) { return mode; }
void muse_restart_soon(muse_restart_why_t why) { assert(kept_open == ++restarts && muse_radio_mode_restarting()); last_why = why; }
int xTaskCreate(void (*fn)(void *), const char *name, int stack, void *arg, int priority, void *out)
{
    (void)name, (void)stack, (void)arg, (void)priority, (void)out;
    assert(!task);
    task = no_task ? NULL : fn;
    return no_task ? 0 : pdPASS;
}

static void run_task(void)
{
    void (*fn)(void *) = task;
    assert(fn);
    task = NULL;
    if (!setjmp(ended)) fn(NULL);
}
static void prepare(void) { prepared++; if (meanwhile) meanwhile(); }
static int begin(int own) { return muse_radio_mode_start(own, MUSE_RESTART_SPECTRUM, prepare); }
static void a_call_begins(void) { call = true; }
static void guest_mode_begins(void) { guest = true; }
static void the_app_closes(void) { running[0] = 0; }
static void another_app_opens(void) { strcpy(running, "other"); }

int main(void)
{
    struct { bool *is; int state; } waits[] = { { &call, 3 }, { &timer, 4 }, { &music, 5 }, { &update, 7 }, { &records, 8 } };
    for (int i = 0; i < 5; i++) {
        *waits[i].is = true;
        assert(muse_radio_mode_state(MUSE_RADIO_OFF) == waits[i].state && begin(MUSE_RADIO_OFF) == CAPABILITY_BUSY);
        assert(muse_radio_mode_state(MUSE_RADIO_RUNNING) == 1);   /* nothing it would cut short now */
        *waits[i].is = false;
    }
    notes = 1;
    assert(muse_radio_mode_state(MUSE_RADIO_OFF) == 6 && begin(MUSE_RADIO_OFF) == CAPABILITY_BUSY);
    notes = 0;
    guest = true;
    assert(muse_radio_mode_state(MUSE_RADIO_OFF) == 0 && begin(MUSE_RADIO_OFF) == CAPABILITY_BUSY);
    guest = false;
    assert(begin(MUSE_RADIO_RUNNING) == CAPABILITY_BUSY);
    the_app_closes();                                             /* Muse can call a device too, without an app */
    assert(begin(MUSE_RADIO_OFF) == CAPABILITY_BUSY && !task);
    strcpy(running, "scanner");
    no_task = true;
    assert(begin(MUSE_RADIO_OFF) == CAPABILITY_BUSY);
    no_task = false;

    void (*changes[])(void) = { a_call_begins, guest_mode_begins, the_app_closes, another_app_opens };
    for (int i = 0; i < 4; i++) {                                 /* while it prepares */
        meanwhile = changes[i];
        assert(!begin(MUSE_RADIO_OFF));
        run_task();
        assert(prepared == i + 1 && !restarts && !kept_open && !muse_radio_mode_restarting());
        call = guest = false;
        strcpy(running, "scanner");
    }
    meanwhile = NULL;
    assert(!begin(MUSE_RADIO_OFF));                               /* and before its task runs */
    another_app_opens();
    assert(begin(MUSE_RADIO_OFF) == CAPABILITY_BUSY);             /* it wouldn't be the one that restarts */
    run_task();
    assert(!restarts && !strcmp(muse_radio_mode_app(), "scanner") && !muse_radio_mode_app_open());
    strcpy(running, "scanner");

    assert(!begin(MUSE_RADIO_OFF) && !begin(MUSE_RADIO_OFF));     /* once is enough */
    run_task();
    assert(restarts == 1 && last_why == MUSE_RESTART_SPECTRUM && muse_radio_mode_app_open());

    atomic_store(&s_starting, false);                             /* the next start of the charm */
    assert(!muse_radio_mode_start(MUSE_RADIO_OFF, MUSE_RESTART_RADIO, NULL));
    run_task();
    assert(restarts == 2 && last_why == MUSE_RESTART_RADIO);
    atomic_store(&s_starting, false);                             /* and again, in the mode, after the radio failed */
    mode = true;
    int before = prepared;
    another_app_opens();
    assert(begin(MUSE_RADIO_FAILED) == CAPABILITY_BUSY && !strcmp(muse_radio_mode_app(), "scanner"));
    strcpy(running, "scanner");
    assert(!begin(MUSE_RADIO_FAILED));
    run_task();
    assert(restarts == 3 && prepared == before);
    memset(s_app, 'x', sizeof(s_app));                            /* as RTC memory can be */
    assert(!muse_radio_mode_app_open() && strlen(muse_radio_mode_app()) == sizeof(s_app) - 1);
    return 0;
}
"""


class RadioModeTest(unittest.TestCase):
    def test_restart(self):
        with tempfile.TemporaryDirectory() as tmp:
            Path(tmp, "freertos").mkdir()
            for name in HEADERS:
                Path(tmp, name).write_text('#include "fakes.h"\n')
            Path(tmp, "fakes.h").write_text(FAKES)
            Path(tmp, "sdkconfig.h").write_text("")
            Path(tmp, "test.c").write_text(TEST)
            for name in ("muse_radio_mode.c", "muse_radio_mode.h"):   # beside the fakes, so its includes find them first
                shutil.copy(MUSE / name, tmp)
            subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=gnu11", "-g", *sanitizer_flags("-fno-sanitize-recover=all"),
                            "-Wall", "-Wextra", "-Werror", f"-I{tmp}", f"-I{MUSE}", f"-I{ROOT / 'components/capabilities_registry/include'}",
                            f"-I{ROOT / 'components/muse_restart/include'}", f"{tmp}/test.c", "-o", f"{tmp}/test"], check=True)
            subprocess.run([f"{tmp}/test"], check=True, timeout=60)


if __name__ == "__main__":
    unittest.main()
