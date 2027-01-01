"""Which radios turn off while the charm sleeps (muse_input.c's update_radio_nap), compiled for the host."""

import subprocess
import tempfile
import unittest
from pathlib import Path

from test_link_ota import function_source

INPUT = Path(__file__).resolve().parents[1] / "components/muse/muse_input.c"

HARNESS = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#define CONFIG_MUSE_CHARM_UI 1
#define CONFIG_MUSE_CHARM_OTA 1
#define ESP_LOGI(...) ((void)0)
#define pdMS_TO_TICKS(ms) (ms)
#define WIFI_NAP_MS 120000
typedef uint32_t TickType_t;
enum { MUSE_TIMING_NAP, MUSE_TIMING_SAVER_NAP };
static int muse_timing_s(int timing) { return timing == MUSE_TIMING_NAP ? 60 : 10; }

static bool s_cpu_low, s_nap_now, saver, notes, wifi_asleep, ble_asleep, battery;
static bool muse_state_asleep(void) { return s_cpu_low; }
static bool muse_state_on_battery(void) { return battery; }
static void muse_state_set_as_if_battery(bool on) { (void)on; }
static bool muse_battery_saver(void) { return saver; }
static bool muse_voice_notes_waiting(void) { return notes; }
static bool muse_settings_wifi_asleep(void) { return wifi_asleep; }
static bool muse_settings_ble_stays_on(void) { return ble_asleep; }

static enum { NORMAL, HOLD, FORCE } profile;   /* what charm_wireless.c decides */
static bool muse_wireless_nap(bool normal) { return profile == NORMAL ? normal : profile == FORCE; }

static bool wifi_off, ble_off;
static int told;
static void muse_radio_nap(bool wifi, bool ble) { wifi_off = wifi; ble_off = ble; told++; }
@SOURCE@
static TickType_t now;

/* Asleep for s seconds on battery, from awake. */
static void sleep_for(int s)
{
    s_cpu_low = false;
    battery = true;
    update_radio_nap(now, false);
    assert(!wifi_off && !ble_off);
    s_cpu_low = true;
    update_radio_nap(now, true);
    now += s * 1000;
    assert(update_radio_nap(now, true) == (wifi_off && ble_off));   /* with either on, something can arrive */
}

static void expect(int s, bool wifi, bool ble)
{
    sleep_for(s);
    assert(wifi_off == wifi && ble_off == ble);
}

int main(void)
{
    ble_asleep = true;                 /* the defaults */
    expect(59, false, false);
    expect(60, true, false);
    int before = told;
    now += 1000;
    update_radio_nap(now, true);
    assert(told == before);            /* only a change is passed on */

    wifi_asleep = true;
    expect(3600, false, false);
    ble_asleep = false;
    expect(3600, false, true);         /* Bluetooth's switch doesn't wait for Wi-Fi's */
    wifi_asleep = false;
    expect(60, true, true);

    wifi_asleep = ble_asleep = true;
    saver = true;
    expect(9, false, false);
    expect(10, true, true);
    saver = false;
    expect(3600, false, false);
    saver = true;                      /* it starts and ends during sleep */
    update_radio_nap(now, true);
    assert(wifi_off && ble_off);
    saver = false;
    update_radio_nap(now, true);
    assert(!wifi_off && !ble_off);

    saver = notes = true;
    expect(3600, false, false);
    notes = saver = false;

    sleep_for(1);
    s_nap_now = true;                  /* Deep Sleep Now */
    update_radio_nap(now, true);
    assert(wifi_off && !ble_off);
    battery = false;                   /* USB power */
    s_cpu_low = false;
    update_radio_nap(now, false);
    assert(!wifi_off && !ble_off && !s_nap_now);

    profile = FORCE;                   /* a measurement takes Wi-Fi away, and Bluetooth by its switch */
    expect(1, true, false);
    ble_asleep = false;
    expect(1, true, true);
    profile = HOLD;
    saver = true;
    expect(3600, false, false);
    return 0;
}
"""


class MuseRadioNap(unittest.TestCase):
    def test_each_radio_follows_its_switch_and_battery_saver(self):
        source = function_source(INPUT.read_text(), "static bool update_radio_nap(")
        with tempfile.TemporaryDirectory() as tmp:
            main = Path(tmp) / "main.c"
            main.write_text(HARNESS.replace("@SOURCE@", source))
            subprocess.run(["cc", "-std=gnu2x", "-Wall", "-Wextra", "-Werror", str(main), "-o", str(main.with_suffix(""))], check=True)
            subprocess.run([str(main.with_suffix(""))], check=True)


if __name__ == "__main__":
    unittest.main()
