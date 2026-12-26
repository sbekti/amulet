#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef enum {
    CHARM_CHECK, CHARM_INSTALL, CHARM_SWITCH, CHARM_RESET_PREFS, CHARM_ERASE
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
    bool bench;
    char version[33], other[33];   /* offered; in the other slot, "" if none can start */
    char message[96];
} charm_status_t;

/* What VERSION is called: a development build has a + in it. */
static inline const char *charm_kind(const char *version) { return strchr(version, '+') ? "Dev" : "Stable"; }

/* A button's word for VERSION beside OTHER: its kind, or its number if both are of one kind. */
static inline const char *charm_name(const char *version, const char *other)
{
    return strcmp(charm_kind(version), charm_kind(other)) ? charm_kind(version) : version;
}

void charm_status(charm_status_t *out);
bool charm_start(charm_action_t action);
/* What crashed before this start: a failed check's message, if any, and the version, which needn't be this one. */
void charm_crash_text(char *out, size_t cap);
bool charm_busy(void);
void charm_forget_offer(void);

#define CHARM_SERVER_CAP 96
bool charm_server_enabled(void);
const char *charm_server(void);
bool charm_set_server(bool enabled, const char *address);
