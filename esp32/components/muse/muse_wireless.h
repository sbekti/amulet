#pragma once

#include <stdbool.h>
#include <stdio.h>
#include "sdkconfig.h"

#if CONFIG_MUSE_CHARM_WIRELESS_BENCH
void muse_wireless_init(void);
void muse_wireless_pair(void);
void muse_wireless_forget(void);
/* What the Developer page says, and the PIN as "123 456" while pairing, else "". */
void muse_wireless_note(char *out, size_t len, char pin[8]);
bool muse_wireless_nap(bool normal);
bool muse_ui_wireless_snapshot(bool (*write_line)(const void *, size_t));
void muse_bench_printf(const char *format, ...) __attribute__((format(printf, 1, 2)));
#else
#define muse_bench_printf printf
#endif
