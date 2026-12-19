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
