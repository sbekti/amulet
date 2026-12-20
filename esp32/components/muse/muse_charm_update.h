#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    CHARM_CHECK, CHARM_INSTALL, CHARM_PREVIOUS, CHARM_RESET_PREFS, CHARM_ERASE
} charm_action_t;

typedef enum {
    CHARM_IDLE, CHARM_CHECKING, CHARM_AVAILABLE, CHARM_CURRENT, CHARM_WRITING,
    CHARM_RESTARTING, CHARM_FAILED
} charm_phase_t;

typedef struct {
    charm_action_t action;
    charm_phase_t phase;
    int percent;
    uint32_t bytes;
    bool bench, previous_bench;
    char version[33], previous[33];
    char message[96];
} charm_status_t;

void charm_status(charm_status_t *out);
bool charm_start(charm_action_t action);
bool charm_busy(void);
void charm_forget_offer(void);

#define CHARM_SERVER_CAP 96
bool charm_server_enabled(void);
const char *charm_server(void);
bool charm_set_server(bool enabled, const char *address);
