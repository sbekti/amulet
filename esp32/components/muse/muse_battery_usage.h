/* Feeds muse_usage.h with the charm's battery readings, and keeps it in NVS. A no-op on other boards. */
#pragma once

#include "muse_state.h"
#include "muse_usage.h"

#if CONFIG_MUSE_CHARM_UI
/* Input task: each battery reading. Saves once in a half hour. */
void muse_battery_usage_note(const muse_power_t *power);
/* Before a planned restart or a power-off. Any task. */
void muse_battery_usage_save(void);
/* An owner change: gone, here and in NVS. Any task. */
void muse_battery_usage_forget(void);
void muse_battery_usage_read(muse_usage_t *out);
#else
static inline void muse_battery_usage_note(const muse_power_t *power) { (void)power; }
static inline void muse_battery_usage_save(void) {}
static inline void muse_battery_usage_forget(void) {}
#endif
