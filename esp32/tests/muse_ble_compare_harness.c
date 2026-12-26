/* muse_ble.c's pairing events and compare answer (ble_compare.inc, cut out by test_muse_ble_compare.py) on a fake
 * NimBLE host. */
#include <assert.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CONFIG_MUSE_CHARM_UI 1
#define ESP_LOGI(tag, ...) ((void)printf(__VA_ARGS__))
#define ESP_LOGW(tag, ...) ((void)printf(__VA_ARGS__))
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define taskENTER_CRITICAL(m) ((void)(m))
#define taskEXIT_CRITICAL(m) ((void)(m))
#define portMAX_DELAY 0
typedef void *SemaphoreHandle_t, *QueueHandle_t;
typedef struct { char *cmd; } write_t;
static void xSemaphoreTake(SemaphoreHandle_t s, int t) { (void)s; (void)t; }
static void xSemaphoreGive(SemaphoreHandle_t s) { (void)s; }
static void xQueueSend(QueueHandle_t q, const write_t *w, int t) { (void)q; (void)w; (void)t; }

#define BLE_HS_CONN_HANDLE_NONE 0xffff
enum { BLE_GAP_EVENT_CONNECT, BLE_GAP_EVENT_DISCONNECT, BLE_GAP_EVENT_PASSKEY_ACTION, BLE_GAP_EVENT_ENC_CHANGE,
       BLE_GAP_EVENT_REPEAT_PAIRING };
enum { BLE_SM_IOACT_DISP = 3, BLE_SM_IOACT_NUMCMP = 4 };
#define BLE_ERR_AUTH_FAIL 5
#define BLE_GAP_REPEAT_PAIRING_RETRY 1
struct ble_gap_event {
    int type;
    struct { int status; uint16_t conn_handle; } connect, enc_change;
    struct { uint16_t conn_handle; struct { uint8_t action; uint32_t numcmp; } params; } passkey;
    struct { uint16_t conn_handle; } repeat_pairing;
};
struct ble_gap_conn_desc { struct { bool encrypted, authenticated; } sec_state; int peer_id_addr; };
struct ble_sm_io { uint8_t action; uint32_t passkey; uint8_t numcmp_accept; };

static int answers, last_answer;   /* numeric comparisons answered; -1: none yet */
static int shown, refused;         /* passkeys given to the host, and connections ended */
static int ble_sm_inject_io(uint16_t conn, struct ble_sm_io *io)
{
    assert(conn == 7);
    if (io->action == BLE_SM_IOACT_NUMCMP) {
        answers++;
        last_answer = io->numcmp_accept;
    }
    shown += io->action == BLE_SM_IOACT_DISP;
    return 0;
}
static int ble_gap_conn_find(uint16_t conn, struct ble_gap_conn_desc *d)
{
    (void)conn;
    *d = (struct ble_gap_conn_desc){ { true, true }, 0 };
    return 0;
}
static void ble_gap_terminate(uint16_t conn, int why) { assert(conn == 7 && why == BLE_ERR_AUTH_FAIL); refused++; }
static void ble_store_clear(void) {}
static void ble_store_util_delete_peer(int *addr) { (void)addr; }
static bool secure_random(void *p, size_t n) { memset(p, 1, n); return true; }
static void muse_state_poke(void) {}
static bool locked, guest;
static bool muse_passcode_muse_off(void) { return locked || guest; }
static void apply_device_name(void) {}
static void ask_to_pair(uint16_t conn) { (void)conn; }

static uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static volatile uint32_t s_passkey;
static volatile bool s_compare, s_secure, s_forget_pending;
static atomic_bool s_trusted;
static bool link_ok(uint16_t conn) { (void)conn; return true; }
static portMUX_TYPE s_compare_mux;
static bool s_write_lost;
static atomic_uint s_conn_gen, s_ended_gen;
static SemaphoreHandle_t s_writes_lock;
static QueueHandle_t s_writes;

#include "ble_compare.inc"

static void event(struct ble_gap_event e) { muse_ble_gap_event(&e); }
static void ask(uint32_t code)
{
    event((struct ble_gap_event){ .type = BLE_GAP_EVENT_PASSKEY_ACTION,
                                  .passkey = { 7, { BLE_SM_IOACT_NUMCMP, code } } });
}
static void start(void)
{
    locked = false;
    answers = 0;
    last_answer = -1;
    event((struct ble_gap_event){ .type = BLE_GAP_EVENT_CONNECT, .connect = { 0, 7 } });
}

int main(void)
{
    start();
    ask(123456);
    assert(s_passkey == 123456 && s_compare && !answers);   /* nothing until the user answers */
    muse_ble_compare_answer(654321, true);
    assert(!answers && s_compare);                          /* a tap on another code */
    muse_ble_compare_answer(123456, true);
    assert(answers == 1 && last_answer == 1 && !s_passkey);
    muse_ble_compare_answer(123456, true);
    assert(answers == 1);                                   /* once */

    start();
    ask(123456);
    muse_ble_compare_answer(123456, false);
    assert(answers == 1 && last_answer == 0);

    start();
    ask(123456);
    event((struct ble_gap_event){ .type = BLE_GAP_EVENT_DISCONNECT });
    muse_ble_compare_answer(123456, true);
    assert(!answers && !s_passkey && !s_compare);           /* the phone left first */

    start();
    ask(123456);
    event((struct ble_gap_event){ .type = BLE_GAP_EVENT_ENC_CHANGE, .enc_change = { 1, 7 } });   /* timed out */
    muse_ble_compare_answer(123456, true);
    assert(!answers && !s_secure);

    start();
    locked = true;
    ask(123456);
    assert(answers == 1 && last_answer == 0 && !s_compare); /* a locked charm asks nobody */

    start();
    ask(123456);
    locked = true;                                          /* it locked while asking */
    muse_ble_compare_answer(123456, true);
    assert(answers == 1 && last_answer == 0);

    /* A device that types a passkey: its code shows, but not on a locked charm or to a guest. */
    struct ble_gap_event passkey = { .type = BLE_GAP_EVENT_PASSKEY_ACTION, .passkey = { 7, { BLE_SM_IOACT_DISP, 0 } } };
    start();
    event(passkey);
    assert(shown == 1 && !refused && s_passkey);
    event((struct ble_gap_event){ .type = BLE_GAP_EVENT_DISCONNECT });
    start();
    locked = true;
    event(passkey);
    assert(shown == 1 && refused == 1 && !s_passkey);
    guest = true;
    start();
    event(passkey);
    assert(shown == 1 && refused == 2 && !s_passkey);
    ask(123456);
    assert(answers == 1 && last_answer == 0 && !s_compare);
    guest = false;

    start();
    ask(0);
    assert(answers == 1 && last_answer == 0);               /* 000000 can't be shown */

    start();
    event((struct ble_gap_event){ .type = BLE_GAP_EVENT_PASSKEY_ACTION, .passkey = { 7, { BLE_SM_IOACT_DISP, 0 } } });
    uint32_t shown = s_passkey;
    muse_ble_compare_answer(shown, true);
    assert(shown && !s_compare && !answers && s_passkey == shown);   /* a code to type isn't one to compare */
    printf("ok\n");
    return 0;
}
