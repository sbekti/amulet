#include "muse_timing.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_timer.h"

#include "muse_settings.h"

static const struct {
    const char *name;
    int seconds;
} TIMINGS[MUSE_TIMING_COUNT] = {
    [MUSE_TIMING_NAP] = { "nap", 0 },   /* the setting's */
    [MUSE_TIMING_SAVER_NAP] = { "saver_nap", 10 },
    [MUSE_TIMING_SAVER_SCREEN] = { "saver_screen", 10 },
    [MUSE_TIMING_SAVER_CODECS] = { "saver_codecs", 3 },
    [MUSE_TIMING_FLASHLIGHT] = { "flashlight", 120 },
};
static atomic_int s_test[MUSE_TIMING_COUNT];   /* 0: none */
static atomic_int s_test_until_s;

static int now_s(void)
{
    return (int)(esp_timer_get_time() / 1000000);
}

int muse_timing_test_left_s(void)
{
    int left = atomic_load(&s_test_until_s) - now_s();
    return left > 0 ? left : 0;
}

int muse_timing_s(muse_timing_t timing)
{
    int test = muse_timing_test_left_s() ? atomic_load(&s_test[timing]) : 0;
    return test ? test : timing == MUSE_TIMING_NAP ? muse_settings_nap_s() : TIMINGS[timing].seconds;
}

void muse_timing_reset(void)
{
    atomic_store(&s_test_until_s, 0);
    for (int i = 0; i < MUSE_TIMING_COUNT; i++) atomic_store(&s_test[i], 0);
}

bool muse_timing_test(const char *name, int seconds)
{
    for (int i = 0; i < MUSE_TIMING_COUNT; i++) {
        if (!strcmp(name, TIMINGS[i].name) && seconds >= 1 && seconds <= 3600) {
            if (!muse_timing_test_left_s()) muse_timing_reset();   /* ended ones don't come back */
            atomic_store(&s_test[i], seconds);
            atomic_store(&s_test_until_s, now_s() + MUSE_TIMING_TEST_S);
            return true;
        }
    }
    return false;
}

void muse_timing_json(char *out, size_t cap)
{
    size_t n = (size_t)snprintf(out, cap, "{");
    for (int i = 0; i < MUSE_TIMING_COUNT && n < cap; i++) {
        n += (size_t)snprintf(out + n, cap - n, "\"%s\":%d,", TIMINGS[i].name, muse_timing_s(i));
    }
    if (n < cap) snprintf(out + n, cap - n, "\"test_left_s\":%d}", muse_timing_test_left_s());
}
