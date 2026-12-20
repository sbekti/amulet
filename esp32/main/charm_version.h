#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* Charm releases use x.y.z. Only the private bench build adds +g<sha>[.dirty]. */
static inline bool charm_version(const char *s, bool bench, uint32_t parts[3])
{
    for (int i = 0; i < 3; i++) {
        if (*s < '0' || *s > '9') return false;
        if (*s == '0' && s[1] >= '0' && s[1] <= '9') return false;
        uint32_t value = 0;
        do {
            uint32_t digit = *s++ - '0';
            if (value > (UINT32_MAX - digit) / 10) return false;
            value = value * 10 + digit;
        } while (*s >= '0' && *s <= '9');
        parts[i] = value;
        if (i < 2 && *s++ != '.') return false;
    }
    if (!bench) return !*s;
    if (strncmp(s, "+g", 2) || strspn(s + 2, "0123456789abcdef") != 8) return false;
    return !s[10] || !strcmp(s + 10, ".dirty");
}

static inline bool charm_upgrade(const char *current, const char *next, bool bench)
{
    uint32_t a[3], b[3];
    if (!charm_version(next, bench, b)) return false;
    if (bench || charm_version(current, true, a)) return true;
    if (!charm_version(current, false, a)) return false;
    for (int i = 0; i < 3; i++) {
        if (a[i] != b[i]) return b[i] > a[i];
    }
    return false;
}
