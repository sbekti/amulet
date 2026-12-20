#include "muse_ambient_core.h"

muse_dim_look_t muse_ambient_look(const muse_ambient_in_t *in)
{
    if (in->app_open) {
        if (in->app_ambient) return MUSE_DIM_APP;
        return in->app_keep_awake || in->held ? MUSE_DIM_CLOCK : MUSE_DIM_NONE;
    }
    return in->held ? MUSE_DIM_HOME : MUSE_DIM_NONE;
}

int muse_ambient_timeout_s(int sleep_s)
{
    return sleep_s > 0 ? sleep_s : MUSE_AMBIENT_NEVER_S;
}

int muse_idle_brightness(int target, int minimum, int timeout_s, float idle_s)
{
    if (timeout_s <= 3 || target <= minimum) return target;
    /* Fade for half a second, then hold until the configured timeout. */
    float elapsed = idle_s - (timeout_s - 3);
    if (elapsed <= 0) return target;
    if (elapsed >= 0.5f) return minimum;
    return target - (int)((target - minimum) * elapsed / 0.5f);
}
