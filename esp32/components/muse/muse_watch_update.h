#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    WATCH_CHECK, WATCH_INSTALL, WATCH_PREVIOUS, WATCH_RESET_PREFS, WATCH_ERASE
} watch_action_t;

typedef enum {
    WATCH_IDLE, WATCH_CHECKING, WATCH_AVAILABLE, WATCH_CURRENT, WATCH_WRITING,
    WATCH_RESTARTING, WATCH_FAILED
} watch_phase_t;

typedef struct {
    watch_action_t action;
    watch_phase_t phase;
    int percent;
    uint32_t bytes;
    bool bench, previous_bench;
    char version[33], previous[33];
    char message[96];
} watch_status_t;

void watch_status(watch_status_t *out);
bool watch_start(watch_action_t action);
bool watch_busy(void);
void watch_forget_offer(void);

#define WATCH_SERVER_CAP 96
bool watch_server_enabled(void);
const char *watch_server(void);
bool watch_set_server(bool enabled, const char *address);
