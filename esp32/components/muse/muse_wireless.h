#pragma once

#include <stdbool.h>
#include <stdio.h>
#include "sdkconfig.h"

#if CONFIG_MUSE_CHARM_WIRELESS_BENCH
void muse_wireless_init(void);
void muse_wireless_pair(void);
void muse_wireless_forget(void);
void muse_wireless_note(char *out, size_t len);
bool muse_wireless_nap(bool normal);
bool muse_wireless_snapshot(const void *data, size_t len);
void muse_ui_wireless_snapshot(const char *arg);
void muse_bench_printf(const char *format, ...) __attribute__((format(printf, 1, 2)));
#else
#define muse_bench_printf printf
#endif
