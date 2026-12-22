/* The charm's side of amulet pair. Messages have fixed sizes: the greeting, the computer's public key, the salt and
 * the charm's public key, then each side's proof. */
#include "charm_pair.h"

#include <stdbool.h>
#include <string.h>
#include "esp_srp.h"
#include "lwip/sockets.h"

#define HELLO "AMULET-PAIR/1\n"
#define USER "amulet"
#define PUBLIC_BYTES 384   /* ESP_NG_3072 */
#define SALT_BYTES 16
#define PROOF_BYTES 64     /* SHA-512 */

static bool send_all(int fd, const char *bytes, size_t len)
{
    while (len) {
        ssize_t n = send(fd, bytes, len, 0);
        if (n <= 0) return false;
        bytes += n;
        len -= n;
    }
    return true;
}

static bool receive_all(int fd, char *bytes, size_t len)
{
    while (len) {
        ssize_t n = recv(fd, bytes, len, 0);
        if (n <= 0) return false;
        bytes += n;
        len -= n;
    }
    return true;
}

charm_pair_t charm_pair(int fd, const char *pin, uint8_t key[CHARM_PAIR_KEY_BYTES])
{
    esp_srp_handle_t *srp = esp_srp_init(ESP_NG_3072);
    if (!srp) return CHARM_PAIR_LOST;
    charm_pair_t result = CHARM_PAIR_LOST;
    char computer[PUBLIC_BYTES], charm[SALT_BYTES + PUBLIC_BYTES] = {0}, theirs[PROOF_BYTES], ours[PROOF_BYTES];
    char *public_key, *salt, *session;
    int public_len;
    uint16_t session_len;
    if (!send_all(fd, HELLO, strlen(HELLO)) || !receive_all(fd, computer, sizeof(computer)) ||
        esp_srp_srv_pubkey(srp, USER, strlen(USER), pin, strlen(pin), SALT_BYTES, &public_key, &public_len,
                           &salt) != ESP_OK ||
        esp_srp_get_session_key(srp, computer, sizeof(computer), &session, &session_len) != ESP_OK) goto done;
    memcpy(charm, salt, SALT_BYTES);
    memcpy(charm + sizeof(charm) - public_len, public_key, public_len);
    if (!send_all(fd, charm, sizeof(charm)) || !receive_all(fd, theirs, sizeof(theirs))) goto done;
    if (esp_srp_exchange_proofs(srp, USER, strlen(USER), theirs, ours) != ESP_OK) {
        result = CHARM_PAIR_REFUSED;
    } else if (send_all(fd, ours, sizeof(ours))) {
        memcpy(key, session, CHARM_PAIR_KEY_BYTES);
        result = CHARM_PAIR_OK;
    }
done:
    esp_srp_free(srp);
    return result;
}
