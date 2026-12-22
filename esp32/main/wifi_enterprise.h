/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sdkconfig.h"

// Enterprise Wi-Fi (PEAP-MSCHAPv2): the sign-in to one network, the server
// certificate the person trusted for it, and ESP-IDF's EAP client. A join sends
// the password only to a server whose chain ends in the trusted certificate and
// whose own certificate carries the trusted name. The password is
// wifi_known's, as every network's. NVS: call these only from tasks with
// internal-RAM stacks, but for the two that say otherwise.

struct muse_wifi_cert;   // muse_wifi.h

#if CONFIG_MUSE_ENTERPRISE_WIFI

// Before esp_wifi_init(): puts the EAP task's stack in PSRAM.
void wifi_enterprise_init(void);

// Saves a sign-in, in place of any other network's. A NULL username keeps the
// saved one (a new password for the same network). The same network's trusted
// certificate stays. False if there's no username to keep, or it isn't stored.
bool wifi_enterprise_save(const char *ssid, const char *username);
// Forgets the sign-in to ssid (NULL: to any network) and the trusted
// certificate. False if it's still stored.
bool wifi_enterprise_forget(const char *ssid);

// Turns EAP on for a join of ssid. False without a sign-in for it, or after its
// server refused the one saved (wifi_enterprise_stop()).
bool wifi_enterprise_begin(const char *ssid, const char *password);
// Turns EAP off, for a join of any other network.
void wifi_enterprise_end(void);

// Whether the join that just ended for this reason would only end so again: its
// server's certificate didn't pass, or a trusted server refused the sign-in,
// which more tries could lock. From any task.
bool wifi_enterprise_stop(uint8_t reason);
// Why, for the person; NULL for neither. Kept until the next join of this
// network or a change to its sign-in, whatever else is joined meanwhile.
const char *wifi_enterprise_problem(void);

// The certificate the last join stopped at, if trusting it would let the next
// one pass. From any task.
bool wifi_enterprise_untrusted(struct muse_wifi_cert *out);
// Trusts the certificate the person was shown. False when it's of another
// network than the one signed in to, or isn't stored.
bool wifi_enterprise_trust(const struct muse_wifi_cert *shown);

#else

static inline void wifi_enterprise_init(void) {}
static inline bool wifi_enterprise_save(const char *ssid, const char *username) {
    (void)ssid;
    (void)username;
    return false;
}
static inline bool wifi_enterprise_forget(const char *ssid) {
    (void)ssid;
    return true;
}
static inline bool wifi_enterprise_begin(const char *ssid, const char *password) {
    (void)ssid;
    (void)password;
    return false;
}
static inline void wifi_enterprise_end(void) {}
static inline bool wifi_enterprise_stop(uint8_t reason) {
    (void)reason;
    return false;
}
static inline const char *wifi_enterprise_problem(void) { return NULL; }
static inline bool wifi_enterprise_untrusted(struct muse_wifi_cert *out) {
    (void)out;
    return false;
}
static inline bool wifi_enterprise_trust(const struct muse_wifi_cert *shown) {
    (void)shown;
    return false;
}

#endif
