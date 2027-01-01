# Copyright (c) Meta Platforms, Inc. and affiliates.
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy at http://www.apache.org/licenses/LICENSE-2.0
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
"""The charm's tap to wake: a wake from light sleep by the touch line, which is often high again before its interrupt can run."""
import os
import re
import shlex
import subprocess
import tempfile
import unittest
from pathlib import Path

BOARD = Path(__file__).resolve().parents[1] / "components/muse/boards/board_waveshare_s3_216.c"

HARNESS = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef int esp_err_t;
typedef int BaseType_t;
typedef void *TaskHandle_t;
typedef struct { bool pressed; } muse_gpio_button_t;
#define ESP_OK 0
#define IRAM_ATTR
#define pdFALSE 0
#define BIT(n) (1u << (n))
#define GPIO_NUM_0 0
#define KEY_GPIO 18
enum { ESP_SLEEP_WAKEUP_TIMER = 4, ESP_SLEEP_WAKEUP_GPIO = 7 };
static muse_gpio_button_t s_key, s_boot;
static volatile bool s_tapped;
static volatile TaskHandle_t s_tap_waiter;
static uint32_t causes = BIT(ESP_SLEEP_WAKEUP_GPIO);
static int level[32], woken_tasks;
static uint32_t esp_sleep_get_wakeup_causes(void) { return causes; }
static int gpio_get_level(int gpio) { return level[gpio]; }
#define pdMS_TO_TICKS(ms) (ms)
static int settled_low = -1, wakes;
static void vTaskDelay(int ms) { (void)ms; if (settled_low >= 0) level[settled_low] = 0; }
static void muse_gpio_buttons_wait(muse_gpio_button_t *const *b, int n, int timeout_ms) { (void)b; (void)n; (void)timeout_ms; }
static void muse_input_wake(const char *why) { (void)why; wakes++; }
static void vTaskNotifyGiveFromISR(TaskHandle_t task, BaseType_t *woken) { assert(task); (void)woken; woken_tasks++; }
%s
static bool tap(int64_t slept_us)
{
    s_tapped = false;
    woken_tasks = 0;
    on_light_sleep_end(slept_us, NULL);
    assert(woken_tasks == s_tapped);
    return s_tapped;
}
int main(void)
{
    level[KEY_GPIO] = level[GPIO_NUM_0] = 1;
    assert(!tap(1000));             /* the screen is on, or Tap to Wake off */
    s_tap_waiter = &s_key;
    assert(tap(1000));              /* the line's pulse is over already */
    assert(!tap(0));                /* it didn't sleep: the cause is an older one */
    causes = BIT(ESP_SLEEP_WAKEUP_TIMER);
    assert(!tap(1000));
    causes |= BIT(ESP_SLEEP_WAKEUP_GPIO);
    assert(tap(1000));
    wait_buttons(100);
    wait_buttons(100);
    assert(wakes == 1);             /* once for a tap */
    s_key.pressed = true;
    assert(!tap(1000));             /* a held button's release */
    s_key.pressed = false;
    s_boot.pressed = true;
    assert(!tap(1000));
    s_boot.pressed = false;
    assert(tap(1000));              /* a press whose contacts bounce */
    settled_low = GPIO_NUM_0;
    wait_buttons(100);
    assert(wakes == 1);
    level[GPIO_NUM_0] = 1;
    settled_low = KEY_GPIO;
    assert(tap(1000));
    wait_buttons(100);
    assert(wakes == 1);
    return 0;
}
'''


class TapWake(unittest.TestCase):
    def test_wake_by_the_touch_line(self):
        code = re.findall(r"^static (?:esp_err_t IRAM_ATTR on_light_sleep_end|void wait_buttons)\([^;]*?\)\n{.*?^}", BOARD.read_text(), re.M | re.S)
        self.assertEqual(len(code), 2)
        with tempfile.TemporaryDirectory() as tmp:
            source, program = Path(tmp) / "tap.c", Path(tmp) / "tap"
            source.write_text(HARNESS % "\n".join(code))
            subprocess.run([*shlex.split(os.environ.get("CC", "cc")), "-std=gnu11", "-Wall", "-Wextra", "-Werror", str(source), "-o", str(program)], check=True)
            subprocess.run([str(program)], check=True)


if __name__ == "__main__":
    unittest.main()
