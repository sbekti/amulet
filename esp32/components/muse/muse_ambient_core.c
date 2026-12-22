#include "muse_ambient_core.h"

muse_dim_look_t muse_ambient_look(const muse_ambient_in_t *in)
{
    if (in->saver) return MUSE_DIM_NONE;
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
    if (timeout_s <= 0 || target <= minimum) return target;
    /* As Android's PowerManagerService: dim for the lesser of 7 s and a fifth of the timeout. */
    float dim_s = timeout_s * 0.2f;
    if (dim_s > 7) dim_s = 7;
    float elapsed = idle_s - (timeout_s - dim_s);
    if (elapsed <= 0) return target;
    if (elapsed >= 0.5f) return minimum;
    return target - (int)((target - minimum) * elapsed / 0.5f);
}
