#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool enabled;
    const char *status;
    uint32_t ip;
    bool needs_login;
    bool connecting;
    bool problem;   /* stopped until the owner acts, signing in included */
    unsigned login_generation;
} muse_tailnet_status_t;

void muse_tailnet_init(void);
void muse_tailnet_wifi_changed(void);
void muse_tailnet_enable(bool enabled);
bool muse_tailnet_quiesce(void);
void muse_tailnet_resume_off(void);
void muse_tailnet_status(muse_tailnet_status_t *out);
void muse_tailnet_login_url(char url[256]);
void muse_tailnet_forget(void);
