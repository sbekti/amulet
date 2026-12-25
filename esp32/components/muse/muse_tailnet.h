#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool enabled;
    bool identity;      /* there is something to sign out of */
    const char *status;
    uint32_t ip;
    bool needs_login;
    bool connecting;
    const char *help;   /* stopped until the owner does this, signing in included; else NULL */
    unsigned login_generation;
    /* While connected: */
    int devices, online, left_out;   /* left_out: those that the charm has no room for */
    int networks, domains;
    int64_t expires;                 /* when to sign in again, Unix seconds; 0: never */
} muse_tailnet_status_t;

typedef enum { MUSE_TAILNET_DEVICES, MUSE_TAILNET_NETWORKS, MUSE_TAILNET_DOMAINS } muse_tailnet_list_t;
#define MUSE_TAILNET_TEXT 64

void muse_tailnet_init(void);
void muse_tailnet_wifi_changed(void);
void muse_tailnet_enable(bool enabled);
bool muse_tailnet_quiesce(void);
void muse_tailnet_resume_off(void);
void muse_tailnet_status(muse_tailnet_status_t *out);
/* One of a list's entries, as it shows on the screen. False past the last, and while not connected. */
bool muse_tailnet_entry(muse_tailnet_list_t list, int index, char name[MUSE_TAILNET_TEXT], char value[MUSE_TAILNET_TEXT]);
void muse_tailnet_login_url(char url[256]);
void muse_tailnet_forget(void);
