#pragma once

#include <stdint.h>

#define CHARM_PAIR_KEY_BYTES 16

typedef enum { CHARM_PAIR_LOST, CHARM_PAIR_REFUSED, CHARM_PAIR_OK } charm_pair_t;

/* Agrees on a key with the computer at the other end of fd (tools/amulet/bench/wireless.py) when it knows the PIN.
 * REFUSED is a wrong PIN, LOST anything else. Neither the PIN nor the key is sent, and who listens or answers in the
 * charm's place can't work out the PIN: SRP-6a, RFC 5054. */
charm_pair_t charm_pair(int fd, const char *pin, uint8_t key[CHARM_PAIR_KEY_BYTES]);
