/* tests/test_tailnet_dns.py: split DNS (main/tailnet_dns.c) on ESP-IDF's lwIP: its lookups, sockets, timers and routing are
 * the real ones. The name servers are here. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "lwip/dns.h"
#include "lwip/inet_chksum.h"
#include "lwip/init.h"
#include "lwip/ip4.h"
#include "lwip/netif.h"
#include "lwip/prot/ip4.h"
#include "lwip/prot/udp.h"
#include "lwip/timeouts.h"
#include "lwip/udp.h"
#include "microlink.h"
#include "tailnet_dns.h"
#include "tailnet_device.h"

static u32_t s_ms = 1000;
u32_t sys_now(void) { return s_ms; }
static uint32_t noise(void)
{
    static uint32_t n = 12345;
    return n = n * 1103515245 + 12345;
}
static bool s_no_radio;
bool secure_random(void *out, size_t n)
{
    for (size_t i = 0; i < n; i++) ((uint8_t *)out)[i] = (uint8_t)(noise() >> 16);
    return !s_no_radio;
}

/* ---- The network ---- */

static struct netif wifi, tunnel;
static struct { struct netif *by; uint8_t bytes[600]; size_t len; } s_sent;
static int s_count;   /* packets sent */

static err_t out(struct netif *netif, struct pbuf *p, const ip4_addr_t *to)
{
    (void)to;
    s_sent.by = netif;
    s_sent.len = pbuf_copy_partial(p, s_sent.bytes, sizeof(s_sent.bytes), 0);
    s_count++;
    return ERR_OK;
}

static err_t start(struct netif *netif)
{
    netif->output = out;
    netif->mtu = 1280;
    return ERR_OK;
}

static void add(struct netif *netif, char *name, const char *ip, const char *mask)
{
    ip4_addr_t a, m, none = {0};
    assert(ip4addr_aton(ip, &a) && ip4addr_aton(mask, &m));
    assert(netif_add(netif, &a, &m, &none, &s_device, start, ip4_input));
    memcpy(netif->name, name, 2);
    netif_set_up(netif);
    netif_set_link_up(netif);
}

static void pass(int ms)
{
    for (; ms > 0; ms -= 10) {
        s_ms += 10;
        sys_check_timeouts();
    }
}

/* ---- A lookup, and the server's answer ---- */

typedef struct { int calls; bool ok; char address[16]; } result_t;

static void on_found(const char *name, const ip_addr_t *address, void *arg)
{
    result_t *r = arg;
    assert(name && *name);
    r->calls++;
    if ((r->ok = address != NULL)) ipaddr_ntoa_r(address, r->address, sizeof(r->address));
}

static err_t look_up_type(const char *name, result_t *r, u8_t type)
{
    ip_addr_t address;
    memset(r, 0, sizeof(*r));
    err_t err = dns_gethostbyname_addrtype(name, &address, on_found, r, type);
    assert(!r->calls);   /* never before the hook has returned */
    if (err == ERR_OK) ipaddr_ntoa_r(&address, r->address, sizeof(r->address));
    return err;
}
static err_t look_up(const char *name, result_t *r) { return look_up_type(name, r, LWIP_DNS_ADDRTYPE_DEFAULT); }

#define DNS_AT (IP_HLEN + UDP_HLEN)

/* The last question comes back with this after it, from this server. */
static void answer_from(const char *server, int code, int answers, const void *records, size_t len, struct netif *by)
{
    uint8_t *q = s_sent.bytes;
    size_t question = s_sent.len - DNS_AT, size = DNS_AT + question + len;
    struct pbuf *p = pbuf_alloc(PBUF_LINK, (u16_t)size, PBUF_RAM);
    uint8_t *b = p->payload;
    struct ip_hdr *ip = (struct ip_hdr *)b;
    ip4_addr_t from;
    assert(ip4addr_aton(server, &from));
    memcpy(b, q, DNS_AT + question);
    memcpy(b + DNS_AT + question, records, len);
    memcpy(b + 12, &from, 4);
    memcpy(b + 16, q + 12, 4);
    memcpy(b + IP_HLEN, q + IP_HLEN + 2, 2);
    memcpy(b + IP_HLEN + 2, q + IP_HLEN, 2);
    b[IP_HLEN + 4] = (uint8_t)((size - IP_HLEN) >> 8);
    b[IP_HLEN + 5] = (uint8_t)(size - IP_HLEN);
    b[IP_HLEN + 6] = b[IP_HLEN + 7] = 0;
    b[DNS_AT + 2] = 0x81;
    b[DNS_AT + 3] = (uint8_t)(0x80 | code);
    b[DNS_AT + 7] = (uint8_t)answers;
    IPH_LEN_SET(ip, lwip_htons((u16_t)size));
    IPH_CHKSUM_SET(ip, 0);
    IPH_CHKSUM_SET(ip, inet_chksum(ip, IP_HLEN));
    by->input(p, by);
}

#define A(ttl, a, b, c, d) 0xC0, 12, 0, 1, 0, 1, 0, 0, (ttl) >> 8, (ttl) & 255, 0, 4, a, b, c, d
#define ALIAS 0xC0, 12, 0, 5, 0, 1, 0, 0, 0, 60, 0, 4, 1, 'x', 0xC0, 12
#define SERVER "10.30.0.10"
#define ANSWER(code, count, ...) answer_from(SERVER, code, count, (const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__}), &tunnel)

static bool asked(struct netif *by, const char *server)
{
    ip4_addr_t to;
    assert(ip4addr_aton(server, &to));
    return s_sent.by == by && !memcmp(s_sent.bytes + 16, &to, 4) && s_sent.bytes[IP_HLEN + 3] == 53;
}

static void settings(const char *json, bool first)
{
    cJSON *config = json ? cJSON_Parse(json) : NULL;
    assert(!json || config);
    microlink_dns_config(config, first);
    cJSON_Delete(config);
}

#define CORP "{\"Routes\":{\"corp.example.com\":[{\"Addr\":\"10.30.0.10\"}]},\"Domains\":[\"corp.example.com\"]}"

int main(void)
{
    result_t r, other;
    ip_addr_t local;
    lwip_init();
    add(&wifi, "st", "172.20.10.3", "255.255.255.240");
    add(&tunnel, "wg", "100.64.0.1", "255.192.0.0");
    netif_set_default(&wifi);
    add_device(0, "100.64.0.2", "10.30.0.0", "255.255.0.0");   /* the owner's servers are behind it */
    ml_tunnel_set(&tunnel);
    netif_set_link_down(&tunnel);                              /* no session yet */
    assert(ipaddr_aton("172.20.10.1", &local));
    dns_setserver(0, &local);

    /* Without settings, and for every other name, the network's own server is asked. */
    assert(look_up("vm.corp.example.com", &r) == ERR_INPROGRESS && asked(&wifi, "172.20.10.1"));
    settings(CORP, true);
    static const char *const OTHERS[] = {"example.com", "notcorp.example.com", "corp.example.com.evil.test", "com"};
    for (size_t i = 0; i < sizeof(OTHERS) / sizeof(OTHERS[0]); i++) {
        assert(look_up(OTHERS[i], &other) == ERR_INPROGRESS && asked(&wifi, "172.20.10.1"));
        pass(20000);
    }

    /* A name in the domain goes through the tunnel, and past an alias to its address. */
    assert(look_up("vm.Corp.Example.com.", &r) == ERR_INPROGRESS && asked(&tunnel, SERVER));
    static const char QUESTION[] = "\2vm\4corp\7example\3com\0\0\1\0\1";
    assert(s_sent.len == DNS_AT + 12 + sizeof(QUESTION) - 1 && !memcmp(s_sent.bytes + DNS_AT + 12, QUESTION, sizeof(QUESTION) - 1));
    ANSWER(0, 2, ALIAS, A(60, 10, 20, 100, 10));
    assert(r.calls == 1 && r.ok && !strcmp(r.address, "10.20.100.10"));

    /* Kept for its time to live, and at least 30 s. */
    int count = s_count;
    assert(look_up("VM.corp.example.com", &r) == ERR_OK && !strcmp(r.address, "10.20.100.10") && s_count == count);
    pass(61000);
    assert(look_up("vm.corp.example.com", &r) == ERR_INPROGRESS && s_count > count);
    ANSWER(0, 1, A(0, 10, 20, 100, 11));
    pass(29000);
    assert(look_up("vm.corp.example.com", &r) == ERR_OK && !strcmp(r.address, "10.20.100.11"));

    /* Asked at 0, 1, 3 and 6 s, and given up at 8 s. An answer afterwards changes nothing. */
    count = s_count;
    assert(look_up("a.corp.example.com", &r) == ERR_INPROGRESS && s_count == count + 1);
    pass(900); assert(s_count == count + 1);
    pass(200); assert(s_count == count + 2);
    pass(2000); assert(s_count == count + 3);
    pass(3000); assert(s_count == count + 4 && !r.calls);
    pass(2000); assert(r.calls == 1 && !r.ok && s_count == count + 4);
    ANSWER(0, 1, A(60, 1, 2, 3, 4));
    assert(r.calls == 1);

    /* What isn't the server's answer to this question is ignored. */
    assert(look_up("b.corp.example.com", &r) == ERR_INPROGRESS);
    const uint8_t good[] = {A(60, 10, 20, 100, 12)};
    answer_from("10.30.0.11", 0, 1, good, sizeof(good), &tunnel);
    answer_from(SERVER, 0, 1, good, sizeof(good), &wifi);      /* forged on the Wi-Fi */
    uint8_t *id = &s_sent.bytes[DNS_AT], *letter = &s_sent.bytes[DNS_AT + 13], *port = &s_sent.bytes[IP_HLEN + 3];
    ++*id; ANSWER(0, 1, A(60, 6, 6, 6, 6)); --*id;
    ++*letter; ANSWER(0, 1, A(60, 6, 6, 6, 6)); --*letter;
    ++*port; ANSWER(0, 1, A(60, 6, 6, 6, 6)); --*port;
    assert(!r.calls);
    answer_from(SERVER, 0, 1, good, sizeof(good), &tunnel);
    assert(r.calls == 1 && r.ok && !strcmp(r.address, "10.20.100.12"));

    /* No such name, no address, and broken ones end it at once. */
    for (int i = 0; i < 6; i++) {
        assert(look_up("c.corp.example.com", &r) == ERR_INPROGRESS);
        switch (i) {
        case 0: ANSWER(3, 0, 0); break;
        case 1: ANSWER(0, 1, ALIAS); break;
        case 2: ANSWER(2, 0, 0); break;                                   /* refused, and there is no other server */
        case 3: ANSWER(0, 1, 0xC0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 10); break;       /* cut short */
        case 4: ANSWER(0, 9, 0xC0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0xFF, 0xFF, 1, 2, 3, 4); break;
        case 5: ANSWER(0, 255, 63, 'x'); break;
        }
        assert(r.calls == 1 && !r.ok);
    }

    /* Names it takes and can't ask for fail: they don't go to the network's server. */
    count = s_count;
    assert(look_up_type("vm.corp.example.com", &r, LWIP_DNS_ADDRTYPE_IPV6) == ERR_VAL);
    assert(look_up("..corp.example.com", &r) == ERR_VAL);
    char longest[200];
    snprintf(longest, sizeof(longest), "%060d.%060d.corp.example.com", 1, 1);
    assert(look_up(longest, &r) == ERR_VAL && s_count == count);

    /* No question that is easy to forge. */
    s_no_radio = true;
    count = s_count;
    assert(look_up("d.corp.example.com", &r) == ERR_MEM && s_count == count);
    s_no_radio = false;

    /* Two at once, and no third. */
    assert(look_up("d.corp.example.com", &r) == ERR_INPROGRESS && look_up("e.corp.example.com", &other) == ERR_INPROGRESS);
    result_t third;
    assert(look_up("f.corp.example.com", &third) == ERR_MEM);
    ANSWER(0, 1, A(60, 10, 20, 100, 14));
    assert(other.ok && !r.calls);

    /* New settings end what runs. The same ones again, or none, change nothing. */
    settings(CORP, false);
    settings(NULL, false);
    assert(!r.calls && look_up("e.corp.example.com", &other) == ERR_OK);
    settings("{\"Routes\":{\"Corp.Example.com.\":[{\"Addr\":\"https://dns.test/\"}],\"\":[{\"Addr\":\"10.30.0.66\"}],"
             "\"none.test\":[],\"lab.corp.example.com\":[{\"Addr\":\"10.30.0.20\"},{\"Addr\":\"10.30.0.21:53\"}]}}", false);
    assert(r.calls == 1 && !r.ok);
    count = s_count;
    assert(look_up("vm.corp.example.com", &r) == ERR_VAL && s_count == count);   /* only a server that the charm can't use */
    assert(look_up("x.none.test", &r) == ERR_INPROGRESS && asked(&wifi, "172.20.10.1"));
    pass(20000);

    /* An IPv6 server isn't taken for an IPv4 one, and one at a Tailscale address is reached. */
    settings("{\"Routes\":{\"six.test\":[{\"Addr\":\"2606:4700:4700::1111\"},{\"Addr\":\"2001:4860:4860::8888\"}],"
             "\"both.test\":[{\"Addr\":\"2606:4700:4700::1111\"},{\"Addr\":\"fd7a::1\"},{\"Addr\":\"100.64.0.2\"}]}}", false);
    count = s_count;
    assert(look_up("x.six.test", &r) == ERR_VAL && s_count == count);
    assert(look_up("x.both.test", &r) == ERR_INPROGRESS && asked(&tunnel, "100.64.0.2"));
    settings("{\"Routes\":{\"lab.corp.example.com\":[{\"Addr\":\"10.30.0.20\"},{\"Addr\":\"10.30.0.21:53\"}]}}", false);
    assert(r.calls == 1 && !r.ok);

    char name[TAILNET_DNS_NAME];
    uint32_t servers[TAILNET_DNS_SERVERS];
    assert(tailnet_dns_domain(0, name, servers) && !strcmp(name, "lab.corp.example.com") && servers[0] == 0x0A1E0014 && servers[1] == 0x0A1E0015);
    assert(!tailnet_dns_domain(1, name, servers) && !tailnet_dns_domain(TAILNET_DNS_DOMAINS, name, servers));

    /* The longest domain counts, and its servers take turns. One that refuses gives way at once. */
    assert(look_up("x.lab.corp.example.com", &r) == ERR_INPROGRESS && asked(&tunnel, "10.30.0.20"));
    pass(1010);
    assert(asked(&tunnel, "10.30.0.21"));
    answer_from("10.30.0.21", 5, 0, "", 0, &tunnel);
    assert(!r.calls && asked(&tunnel, "10.30.0.20"));
    answer_from("10.30.0.21", 0, 1, good, sizeof(good), &tunnel);   /* the other's, late */
    assert(r.calls == 1 && r.ok);

    /* The tunnel goes: a lookup that runs never leaves by Wi-Fi, and a new one goes as without Tailscale. */
    settings(CORP, false);
    assert(look_up("g.corp.example.com", &r) == ERR_INPROGRESS && asked(&tunnel, SERVER));
    netif_set_down(&tunnel);
    count = s_count;
    s_sent.by = NULL;
    pass(9000);
    assert(r.calls == 1 && !r.ok && s_sent.by != &wifi);
    assert(look_up("g.corp.example.com", &r) == ERR_INPROGRESS && asked(&wifi, "172.20.10.1"));
    netif_set_up(&tunnel);
    settings(NULL, true);
    assert(look_up("h.corp.example.com", &r) == ERR_INPROGRESS && asked(&wifi, "172.20.10.1"));
    pass(20000);

    /* Any bytes as an answer: it ends or goes on, and reads nothing outside the packet. */
    settings(CORP, false);
    for (int i = 0; i < 20000; i++) {
        uint8_t bytes[40];
        for (size_t j = 0; j < sizeof(bytes); j++) bytes[j] = (uint8_t)(noise() >> 16);
        if (i % 2) memcpy(bytes, (const uint8_t[]){0xC0, 12, 0, (uint8_t)(i % 7), 0, 1}, 6);
        assert(look_up("n.corp.example.com", &r) == ERR_INPROGRESS);
        answer_from(SERVER, i % 5 ? 0 : i % 16, i % 256, bytes, (size_t)i % sizeof(bytes), &tunnel);
        if (!r.calls) pass(9000);
        assert(r.calls == 1);
        settings(NULL, true);
        settings(CORP, false);
    }
    puts("ok");
    return 0;
}
