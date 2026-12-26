/* tests/test_microlink_relays.py: ml_derp.c's connections, against relays that are threads here. 1 s takes 50 ms. */
#include "microlink_internal.h"
#include "nacl_box.h"
#include <arpa/inet.h>
#include <stdatomic.h>
#include <sys/eventfd.h>
#include <time.h>

#define SPEED 20
#define CHECK(ok) do { if (!(ok)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #ok); abort(); } } while (0)

/* The clock and FreeRTOS */
uint64_t ml_get_time_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (t.tv_sec * 1000000ull + t.tv_nsec / 1000) * SPEED / 1000;
}
void vTaskDelay(TickType_t ms) { usleep(ms * 1000 / SPEED); }
int fast_select(int n, fd_set *in, fd_set *out, fd_set *err, struct timeval *tv)
{
    if (!tv) return select(n, in, out, err, NULL);
    uint64_t us = (tv->tv_sec * 1000000ull + tv->tv_usec) / SPEED;
    struct timeval fast = {.tv_sec = us / 1000000, .tv_usec = us % 1000000};
    return select(n, in, out, err, &fast);
}

struct queue { pthread_mutex_t lock; int depth, first, count; size_t size; uint8_t items[]; };
QueueHandle_t queue_new(int depth, size_t size)
{
    QueueHandle_t q = calloc(1, sizeof(*q) + depth * size);
    pthread_mutex_init(&q->lock, NULL);
    q->depth = depth;
    q->size = size;
    return q;
}
void queue_delete(QueueHandle_t q) { free(q); }
int xQueueSend(QueueHandle_t q, const void *item, TickType_t wait)
{
    pthread_mutex_lock(&q->lock);
    bool room = q->count < q->depth;
    if (room) memcpy(q->items + (q->first + q->count++) % q->depth * q->size, item, q->size);
    pthread_mutex_unlock(&q->lock);
    return room;
}
static int take(QueueHandle_t q, void *item, bool keep)
{
    pthread_mutex_lock(&q->lock);
    bool some = q->count;
    if (some) memcpy(item, q->items + q->first * q->size, q->size);
    if (some && !keep) q->first = (q->first + 1) % q->depth, q->count--;
    pthread_mutex_unlock(&q->lock);
    return some;
}
int xQueueReceive(QueueHandle_t q, void *item, TickType_t wait) { return take(q, item, false); }
int xQueuePeek(QueueHandle_t q, void *item, TickType_t wait) { return take(q, item, true); }
unsigned uxQueueMessagesWaiting(QueueHandle_t q)
{
    pthread_mutex_lock(&q->lock);
    unsigned count = q->count;
    pthread_mutex_unlock(&q->lock);
    return count;
}
struct events { _Atomic uint32_t bits; };
EventBits_t xEventGroupGetBits(EventGroupHandle_t e) { return e->bits; }
EventBits_t xEventGroupSetBits(EventGroupHandle_t e, EventBits_t bits) { return atomic_fetch_or(&e->bits, bits) | bits; }
EventBits_t xEventGroupClearBits(EventGroupHandle_t e, EventBits_t bits) { return atomic_fetch_and(&e->bits, ~bits); }

/* "TLS". What it allocates shows a session that isn't freed, or twice. */
void mbedtls_ssl_init(mbedtls_ssl_context *ssl) { memset(ssl, 0, sizeof(*ssl)); }
void mbedtls_ssl_free(mbedtls_ssl_context *ssl) { free(ssl->memory); memset(ssl, 0, sizeof(*ssl)); }
void mbedtls_ssl_config_init(mbedtls_ssl_config *conf) { conf->memory = NULL; }
void mbedtls_ssl_config_free(mbedtls_ssl_config *conf) { free(conf->memory); conf->memory = NULL; }
int mbedtls_ssl_config_defaults(mbedtls_ssl_config *conf, int e, int t, int p) { conf->memory = malloc(1); return 0; }
int mbedtls_ssl_setup(mbedtls_ssl_context *ssl, const mbedtls_ssl_config *conf) { ssl->memory = malloc(1); return 0; }
void mbedtls_ssl_set_bio(mbedtls_ssl_context *ssl, void *ctx, int (*send)(void *, const unsigned char *, size_t),
                         int (*recv)(void *, unsigned char *, size_t), void *timeout)
{
    ssl->fd = ctx;
    ssl->send = send;
    ssl->recv = recv;
}
int mbedtls_ssl_read(mbedtls_ssl_context *ssl, unsigned char *out, size_t len) { return len ? ssl->recv(ssl->fd, out, len) : 0; }
/* Every other time it has to wait, and it takes only a part. */
int mbedtls_ssl_write(mbedtls_ssl_context *ssl, const unsigned char *data, size_t len)
{
    ssl->busy = !ssl->busy;
    return ssl->busy ? MBEDTLS_ERR_SSL_WANT_WRITE : ssl->send(ssl->fd, data, len < 60 ? len : 60);
}
int mbedtls_ssl_handshake(mbedtls_ssl_context *ssl)
{
    unsigned char hi = 'H';
    if (!ssl->said && ssl->send(ssl->fd, &hi, 1) == 1) ssl->said = 1;
    int n = ssl->recv(ssl->fd, &hi, 1);
    return n == 1 ? 0 : n;
}
void esp_fill_random(void *out, size_t len) { memset(out, 7, len); }
int nacl_box(uint8_t *out, const uint8_t *text, size_t len, const uint8_t *nonce, const uint8_t *to, const uint8_t *from)
{
    CHECK(to[0] == 'S' && from[0] == 'P');
    memset(out, 0, NACL_BOX_MACBYTES);
    memcpy(out + NACL_BOX_MACBYTES, text, len);
    return 0;
}

/* The relays: region N of the list has these servers. */
enum { WORKS, SILENT, REFUSES };
typedef struct {
    int mode, listener;
    uint16_t port;
    atomic_int accepted, fd;     /* fd: the connection that is up; -1: none */
    atomic_int packets, noted, pongs;
    _Atomic char last;           /* the first letter of the last packet's text */
} server_t;
enum { DOWN, HOME, SECOND, THIRD, FOURTH, MUTE, SERVERS };
static server_t servers[SERVERS] = {[DOWN] = {.mode = REFUSES}, [MUTE] = {.mode = SILENT}};

static bool get(int fd, void *out, size_t len) { return len == 0 || recv(fd, out, len, MSG_WAITALL) == (ssize_t)len; }
static void put(int fd, const void *data, size_t len) { CHECK(send(fd, data, len, MSG_NOSIGNAL) == (ssize_t)len); }
static void header(uint8_t *out, uint8_t type, uint32_t len)
{
    out[0] = type;
    len = htonl(len);
    memcpy(out + 1, &len, 4);
}

static void serve(server_t *s, int fd)
{
    uint8_t h[5], body[2048];
    char hi, text[512] = "";
    if (!get(fd, &hi, 1)) return;
    if (s->mode == SILENT) {
        while (get(fd, &hi, 1)) { }
        return;
    }
    put(fd, "h", 1);
    for (int n = 0; n < 4 || strcmp(text + n - 4, "\r\n\r\n"); n++) if (!get(fd, text + n, 1)) return;
    CHECK(!strncmp(text, "GET /derp HTTP/1.1\r\n", 20) && strstr(text, "Upgrade: DERP\r\n"));
    static const char ANSWER[] = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: DERP\r\n\r\n";
    put(fd, ANSWER, sizeof(ANSWER) - 1);
    uint8_t key[5 + 8 + 32 + 3] = {[13] = 'S'};   /* and 3 bytes that a later version may add */
    header(key, 0x01, sizeof(key) - 5);
    memcpy(key + 5, "DERP\xf0\x9f\x94\x91", 8);
    put(fd, key, sizeof(key));
    CHECK(get(fd, h, 5) && h[0] == 0x02);
    uint32_t len = h[3] << 8 | h[4];
    CHECK(len == 32 + 24 + 16 + 49 && get(fd, body, len) && body[0] == 'N' && !memcmp(body + 72, "{\"Version\":2,", 13));
    uint8_t info[5 + 20] = {0};
    header(info, 0x03, 20);
    put(fd, info, sizeof(info));
    s->fd = fd;
    while (get(fd, h, 5)) {
        len = h[3] << 8 | h[4];
        CHECK(!h[1] && !h[2] && len <= sizeof(body));
        if (!get(fd, body, len)) break;
        if (h[0] == 0x04) {
            s->last = body[33];
            s->packets++;
        } else if (h[0] == 0x07) {
            s->noted++;
        } else {
            CHECK(h[0] == 0x13 && len == 8 && !memcmp(body, "pingpong", 8));
            s->pongs++;
        }
    }
    s->fd = -1;
}

static void *connection(void *arg)
{
    server_t *s = ((void **)arg)[0];
    int fd = (int)(intptr_t)((void **)arg)[1];
    free(arg);
    serve(s, fd);
    close(fd);
    return NULL;
}

static void *accepting(void *arg)
{
    server_t *s = arg;
    for (;;) {
        int fd = accept(s->listener, NULL, NULL);
        if (fd < 0) return NULL;
        s->accepted++;
        void **both = malloc(2 * sizeof(void *));
        both[0] = s;
        both[1] = (void *)(intptr_t)fd;
        pthread_t thread;
        pthread_create(&thread, NULL, connection, both);
        pthread_detach(thread);
    }
}

static void listen_all(void)
{
    for (int i = 0; i < SERVERS; i++) {
        server_t *s = &servers[i];
        struct sockaddr_in addr = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
        socklen_t len = sizeof(addr);
        s->fd = -1;
        s->listener = socket(AF_INET, SOCK_STREAM, 0);
        CHECK(!bind(s->listener, (void *)&addr, len) && !getsockname(s->listener, (void *)&addr, &len));
        s->port = ntohs(addr.sin_port);
        if (s->mode == REFUSES) continue;   /* bound, but nobody listens */
        CHECK(!listen(s->listener, 4));
        pthread_t thread;
        pthread_create(&thread, NULL, accepting, s);
        pthread_detach(thread);
    }
}

/* The client, but for the tasks that aren't about relays */
static microlink_t *ml;
void microlink_ip_to_str(uint32_t ip, char *out) { snprintf(out, 16, "%u", ip); }
void ml_bind_underlay(int fd) { CHECK(fd >= 0); }
bool ml_relay_only(void) { return false; }
static pthread_t tasks[ML_RELAYS];
static atomic_int left;
static const uint8_t PEER[][32] = {"0 home", "1 second", "2 third", "3 fourth"};

bool ml_shutdown_requested(const microlink_t *m) { return xEventGroupGetBits(m->events) & ML_EVT_SHUTDOWN_REQUEST; }
void ml_task_exit(microlink_t *m, uint32_t bit) { left--; }
static void *task(void *arg) { ml_derp_task(arg); return NULL; }

static void start(uint16_t home)
{
    static const struct { uint16_t id; int servers[2]; } MAP[] = {
        {1, {DOWN, HOME}}, {2, {SECOND}}, {3, {THIRD}}, {4, {FOURTH}}, {5, {MUTE}}, {6, {DOWN}},
    };
    ml = calloc(1, sizeof(*ml));
    ml->events = calloc(1, sizeof(struct events));
    ml->wg_rx_queue = queue_new(4, sizeof(ml_rx_packet_t));
    ml->disco_rx_queue = queue_new(4, sizeof(ml_rx_packet_t));
    pthread_mutex_init(&ml->relay_lock, NULL);
    ml->wg_public_key[0] = 'N';
    ml->wg_private_key[0] = 'P';
    ml->derp_region_count = sizeof(MAP) / sizeof(MAP[0]);
    ml->derp_regions = calloc(ml->derp_region_count, sizeof(ml_derp_region_t));
    for (int i = 0; i < ml->derp_region_count; i++) {
        ml_derp_region_t *r = &ml->derp_regions[i];
        r->region_id = MAP[i].id;
        r->node_count = i == 0 ? 2 : 1;
        for (int k = 0; k < r->node_count; k++) {
            r->nodes[k] = (ml_derp_node_t){"relay.test", INADDR_LOOPBACK, 0, servers[MAP[i].servers[k]].port};
        }
    }
    for (int i = 0; i < 4; i++) ml_relay_peer(&ml->relay, i, PEER[i], i + 1);
    ml_relay_stay_at(&ml->relay, home, true);
    left = ML_RELAYS;
    for (int i = 0; i < ML_RELAYS; i++) {
        ml->derp[i] = (ml_derp_conn_t){.ml = ml, .index = i, .sockfd = -1, .wake_fd = eventfd(0, 0)};
        ml->derp[i].tx_queue = queue_new(ML_DERP_TX_QUEUE_DEPTH, sizeof(ml_derp_tx_item_t));
        pthread_create(&tasks[i], NULL, task, &ml->derp[i]);
    }
}

static void stop(void)
{
    uint64_t start_ms = ml_get_time_ms();
    xEventGroupSetBits(ml->events, ML_EVT_SHUTDOWN_REQUEST);
    for (int i = 0; i < ML_RELAYS; i++) ml_derp_wake(&ml->derp[i]);
    for (int i = 0; i < ML_RELAYS; i++) {
        pthread_join(tasks[i], NULL);
        CHECK(ml->derp[i].sockfd < 0 && !ml->derp[i].region);
        ml_derp_tx_item_t item;
        while (xQueueReceive(ml->derp[i].tx_queue, &item, 0)) free(item.frame);
        queue_delete(ml->derp[i].tx_queue);
        close(ml->derp[i].wake_fd);
    }
    CHECK(!left && ml_get_time_ms() - start_ms < 2000);
    CHECK(!(xEventGroupGetBits(ml->events) & ML_EVT_DERP_CONNECTED));
    queue_delete(ml->wg_rx_queue);
    queue_delete(ml->disco_rx_queue);
    free(ml->derp_regions);
    free(ml->events);
    free(ml);
}

/* Within 40 s of the client's time */
#define UNTIL(ok) do { uint64_t end = ml_get_time_ms() + 40000; while (!(ok)) { CHECK(ml_get_time_ms() < end && #ok); usleep(500); } } while (0)

static ml_relay_conn_t conn(int i)
{
    portENTER_CRITICAL(&ml->relay_lock);
    ml_relay_conn_t c = ml->relay.conn[i];
    portEXIT_CRITICAL(&ml->relay_lock);
    return c;
}
static int conn_to(uint16_t region)
{
    for (int i = 0; i < ML_RELAYS; i++) if (conn(i).region == region) return i;
    return -1;
}
/* A handshake or data, whose second byte tells it apart; and a search for a direct path. */
static esp_err_t data(int peer, char mark) { return ml_derp_queue_send(ml, PEER[peer], (uint8_t[]){1, mark, 0, 0}, 4); }
static esp_err_t search(int peer) { return ml_derp_queue_send(ml, PEER[peer], (const uint8_t *)"TS", 2); }

static void from_relay(server_t *s, int peer, const char *text, bool split)
{
    uint8_t frame[5 + 32 + 100];
    size_t len = 32 + strlen(text);
    header(frame, 0x05, len);
    memcpy(frame + 5, PEER[peer], 32);
    memcpy(frame + 37, text, strlen(text));
    if (split) {
        put(s->fd, frame, 3);
        usleep(10000);
        put(s->fd, frame + 3, 20);
        usleep(10000);
        put(s->fd, frame + 23, len + 5 - 23);
    } else {
        put(s->fd, frame, len + 5);
    }
}

static void packets(void)
{
    start(1);
    /* The first server refuses, the second one takes it. */
    UNTIL(servers[HOME].fd >= 0 && xEventGroupGetBits(ml->events) & ML_EVT_DERP_CONNECTED);
    UNTIL(servers[HOME].noted == 1);
    CHECK(data(0, 'a') == ESP_OK);
    UNTIL(servers[HOME].last == 'a');

    /* A handshake opens the device's relay and waits for it. A search doesn't, but takes one that is open. */
    CHECK(search(1) == ESP_ERR_NOT_FOUND && !ml_derp_reaches(ml, PEER[1]));
    CHECK(data(1, 'b') == ESP_OK && search(1) == ESP_ERR_NOT_FOUND);
    UNTIL(servers[SECOND].last == 'b');
    CHECK(ml_derp_reaches(ml, PEER[1]) && search(1) == ESP_OK);
    UNTIL(servers[SECOND].packets == 2);
    CHECK(servers[SECOND].noted == 0 && servers[SECOND].accepted == 1);

    /* Packets from a device, in pieces too. It is answered where it was heard. */
    ml_rx_packet_t got;
    from_relay(&servers[HOME], 2, "\x01hello", true);
    UNTIL(xQueueReceive(ml->wg_rx_queue, &got, 0));
    CHECK(got.len == 6 && got.via_derp && !memcmp(got.data, "\x01hello", 6) && !memcmp(got.src_pubkey, PEER[2], 32));
    free(got.data);
    char disco[70] = "TS\xf0\x9f\x92\xac";
    memset(disco + 6, 'x', 60);
    from_relay(&servers[HOME], 2, disco, false);
    UNTIL(xQueueReceive(ml->disco_rx_queue, &got, 0));
    free(got.data);
    CHECK(data(2, 'c') == ESP_OK);
    UNTIL(servers[HOME].last == 'c');
    CHECK(!servers[THIRD].accepted);

    uint8_t ping[5 + 8];
    header(ping, 0x12, 8);
    memcpy(ping + 5, "pingpong", 8);
    put(servers[HOME].fd, ping, sizeof(ping));
    UNTIL(servers[HOME].pongs == 1);

    /* A frame cut short ends the connection, and only that one. The task connects again. */
    int before = servers[HOME].accepted;
    uint8_t cut[] = {0x05, 0, 0, 0, 50, 1, 2, 3};
    put(servers[HOME].fd, cut, sizeof(cut));
    shutdown(servers[HOME].fd, SHUT_RDWR);
    UNTIL(servers[HOME].accepted > before && servers[HOME].fd >= 0 && conn(0).up);
    CHECK(servers[SECOND].accepted == 1);

    /* A flood drops the oldest and never waits. */
    for (int i = 0; i < 200; i++) CHECK(data(1, 'd') == ESP_OK);
    CHECK(data(1, 'e') == ESP_OK);
    UNTIL(servers[SECOND].last == 'e');

    /* Unused for 60 s, it closes, and opens again. */
    while (conn_to(2) > 0) usleep(1000);
    UNTIL(servers[SECOND].fd < 0);
    CHECK(servers[HOME].fd >= 0);
    CHECK(data(1, 'f') == ESP_OK);
    UNTIL(servers[SECOND].last == 'f' && servers[SECOND].accepted == 2);
    stop();   /* connected */
}

static atomic_bool shown;
static void *show(void *arg)
{
    for (microlink_relay_t r; shown; usleep(200)) {
        for (int i = 0; i < ML_RELAYS; i++) microlink_get_relay(ml, i, &r);
    }
    return NULL;
}
static void measured(int region, uint16_t ms)
{
    portENTER_CRITICAL(&ml->relay_lock);
    ml->derp_regions[region].ms = ms;
    portEXIT_CRITICAL(&ml->relay_lock);
}

static void trouble(void)
{
    start(1);
    UNTIL(conn(0).up);
    ml_relay_peer(&ml->relay, 3, PEER[3], 5);   /* now at the relay that accepts and stays silent */
    CHECK(data(3, 'g') == ESP_OK && data(1, 'h') == ESP_OK);
    UNTIL(servers[SECOND].last == 'h');   /* the others don't wait for it */
    UNTIL(conn(conn_to(5)).tries == 1);
    CHECK(conn(0).up && conn(conn_to(2)).up);

    /* It makes room for a third one after 10 s, though its task is trying again. */
    while (data(2, 'i') != ESP_OK) {
        CHECK(data(1, 'j') == ESP_OK);
        usleep(5000);
    }
    uint64_t asked = ml_get_time_ms();
    UNTIL(servers[THIRD].last == 'i');
    CHECK(ml_get_time_ms() - asked < 4000);   /* it doesn't wait for the silent one either */
    CHECK(conn_to(5) < 0 && conn(conn_to(2)).up);

    /* Measured without an answer, it stays. Then another one is nearer. The screen reads them all the while. */
    pthread_t screen;
    shown = true;
    pthread_create(&screen, NULL, show, NULL);
    ml_stun_measure_regions(ml);
    CHECK(ml_derp_stay(ml, 1, true) == 1 && conn(0).up);
    measured(0, 100);
    measured(3, 10);
    CHECK(ml_derp_stay(ml, 1, true) == 4);
    UNTIL(servers[FOURTH].noted == 1 && servers[HOME].fd < 0);
    CHECK(ml_derp_stay(ml, 4, false) == 4);
    shown = false;
    pthread_join(screen, NULL);
    stop();

    start(6);   /* it can't be reached: another one, but not at the first failure */
    UNTIL(conn(0).tries);
    CHECK(ml_derp_stay(ml, 6, false) == 6);
    UNTIL(conn(0).tries >= ML_RELAY_TRIES);
    CHECK(ml_derp_stay(ml, 6, false) == 1);
    UNTIL(conn(0).up);
    stop();

    start(5);   /* stops while it waits for TLS, */
    int before = servers[MUTE].accepted;
    UNTIL(servers[MUTE].accepted > before || conn(0).tries);
    stop();
    start(0);   /* and before it knows a relay */
    stop();
}

int main(void)
{
    listen_all();
    packets();
    trouble();
    return 0;
}
