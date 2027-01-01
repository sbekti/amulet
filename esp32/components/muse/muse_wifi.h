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
#include <stdint.h>

#include "esp_err.h"

#include "muse_settings.h"

/*
 * Wi-Fi station driven by muse_settings: joins whichever saved network is in
 * range, reconnects with backoff, and runs scans for the settings screen. All
 * calls are safe from any task; status is copied out for the UI to poll.
 */

typedef enum {
    MUSE_WIFI_OFF,
    MUSE_WIFI_NO_NETWORK,     /* on, but nothing saved */
    MUSE_WIFI_CONNECTING,
    MUSE_WIFI_CONNECTED,
    MUSE_WIFI_FAILED,         /* gave up (e.g. wrong password) */
    MUSE_WIFI_NOT_NEARBY,     /* none of the saved networks showed up in a scan; looking again less often */
} muse_wifi_state_t;

typedef struct {
    muse_wifi_state_t state;
    char ssid[MUSE_SSID_MAX + 1];
    char ip[16];
    int rssi;
    char detail[40];          /* human-readable reason while connecting/failed */
    char joining[MUSE_SSID_MAX + 1];   /* the network picked or being joined, or none; ssid may still be the one in use */
    char failed[MUSE_SSID_MAX + 1];    /* the last network picked, if it couldn't be joined */
    char why[40];             /* and the reason, for the person */
    bool refused;             /* that its password is wrong */
} muse_wifi_status_t;

typedef struct {
    char ssid[MUSE_SSID_MAX + 1];
    int8_t rssi;
    bool secure;
    bool enterprise;          /* asks for a username too */
} muse_wifi_ap_t;

/* An enterprise network's server certificate, for the person to check before it gets their password. */
#define MUSE_WIFI_USER_MAX 64
#define MUSE_WIFI_NAME_MAX 64     /* X.509's longest common name */
#define MUSE_WIFI_SHA256_LEN 64
typedef struct muse_wifi_cert {
    char ssid[MUSE_SSID_MAX + 1];
    char server[MUSE_WIFI_NAME_MAX + 1];
    char issuer[MUSE_WIFI_NAME_MAX + 1];
    int year, month, day;                      /* the last it's valid */
    bool ca;                                   /* sha256 is of the CA's certificate; else the server's own */
    char sha256[MUSE_WIFI_SHA256_LEN + 1];     /* upper-case hex */
} muse_wifi_cert_t;

#define MUSE_WIFI_SAVED_MAX 8
#define MUSE_WIFI_SCAN_MAX 16   /* what a scan keeps */
typedef struct {
    char ssid[MUSE_SSID_MAX + 1];
    bool hidden;              /* joined by name; doesn't show in scans */
    bool open;                /* it has no password */
} muse_wifi_saved_t;

esp_err_t muse_wifi_start(void);
/* Re-reads on/off and credentials from settings and (re)connects. */
void muse_wifi_apply(void);
void muse_wifi_status(muse_wifi_status_t *out);
bool muse_wifi_connected(void);
typedef enum {
    MUSE_WIFI_FULL,   /* the mode from before: no modem sleep, but for BLE coexistence */
    MUSE_WIFI_DOZE,   /* modem sleep between DTIM beacons: a few hundred ms extra latency */
    MUSE_WIFI_REST,   /* over several beacons, and Link's session polls less: up to a second */
} muse_wifi_power_t;
void muse_wifi_power(muse_wifi_power_t level);
/* Holds Wi-Fi out of modem sleep whatever the level (a video stream: the
 * access point would otherwise hold each packet for the next beacon, up to
 * 100 ms). Calls nest; false releases one. */
void muse_wifi_keep_awake(bool on);
/* Which radios are off while the screen is. Leaving Wi-Fi drops Link's session
 * and Muse's; false for it rejoins at once. */
void muse_radio_nap(bool wifi, bool ble);
/* Whether Wi-Fi has gone, for a nap or by its switch, with no join under way. */
bool muse_wifi_left(void);

esp_err_t muse_wifi_scan(void);
bool muse_wifi_scanning(void);
/* Copies the latest results (strongest first); *gen changes when they do. */
int muse_wifi_scan_results(muse_wifi_ap_t *out, int max, uint32_t *gen);

/* Saves an enterprise network and joins it, up to its server's certificate the first time. */
void muse_wifi_sign_in(const char *ssid, const char *username, const char *pass);
/* The certificate that stopped the last such join, if the person may trust it. */
bool muse_wifi_untrusted(muse_wifi_cert_t *out);
/* Trusts the certificate they were shown and joins its network. */
void muse_wifi_trust(const muse_wifi_cert_t *shown);

/* Saved networks, most recently joined first. Returns the count. */
int muse_wifi_saved(muse_wifi_saved_t *out, int max);
/* Forgets one saved network, disconnecting first if it's the one in use. */
void muse_wifi_forget(const char *ssid);
