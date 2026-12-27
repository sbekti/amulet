#pragma once
typedef enum { MUSE_RESTART_OTHER = 1 } muse_restart_why_t;
void muse_restart(muse_restart_why_t why) __attribute__((noreturn));
