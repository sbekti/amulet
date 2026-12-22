/* The charm's pairing (main/charm_pair.c) with ESP-IDF's SRP server, on the connected socket FD: PIN FD. Prints the key. */
#include <stdio.h>
#include <stdlib.h>
#include "charm_pair.c"
#include "psa/crypto.h"

int main(int argc, char **argv)
{
    (void)argc;
    uint8_t key[CHARM_PAIR_KEY_BYTES];
    if (psa_crypto_init() != PSA_SUCCESS) return 2;
    charm_pair_t result = charm_pair(atoi(argv[2]), argv[1], key);
    if (result != CHARM_PAIR_OK) {
        puts(result == CHARM_PAIR_REFUSED ? "refused" : "lost");
        return 0;
    }
    for (size_t i = 0; i < sizeof(key); i++) printf("%02x", key[i]);
    puts("");
    return 0;
}
