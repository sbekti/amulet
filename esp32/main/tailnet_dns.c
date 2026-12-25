/*
 * Split DNS (docs/superpowers/specs/2026-12-25-tailscale-split-dns-design.md): while Tailscale is up, names in a domain
 * that has servers of its own are asked there, through the tunnel. lwIP hands every lookup to the hook at the end first.
 *
 * All of it but the parsing of the settings runs under lwIP's core lock. A caller waits for found() without a time limit, so each lookup taken calls it
 * exactly once, from finish(), and never before the hook has returned.
 */
#include "tailnet_dns.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "cJSON.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "lwip/dns.h"
#include "lwip/ip4.h"
#include "lwip/netif.h"
#include "lwip/sys.h"
#include "lwip/tcpip.h"
#include "lwip/timeouts.h"
#include "lwip/udp.h"
#include "microlink.h"
#include "secure_random.h"

#define NAME_CAP 96      /* as the addresses that the charm's keyboard takes */
#define LOOKUPS 2
#define HEADER_BYTES 12
#define TYPE_A 1
#define CLASS_IN 1
#define TTL_MIN_S 30     /* Clawdmeter asks every 5 s */
#define TTL_MAX_S 3600

_Static_assert(DNS_MAX_HOST_IP == 1, "the hook has room for one address");

typedef struct {
    char name[TAILNET_DNS_NAME];   /* lower case, no dot at its end; "" ends the list */
    struct { ip4_addr_t ip; uint16_t port; } servers[TAILNET_DNS_SERVERS];
    uint8_t count;           /* 0: none that the charm can use, so its names fail */
} domain_t;

/* A lookup that runs, or the answer of one. */
typedef struct {
    enum { FREE, RUNNING, KEPT } state;
    char name[NAME_CAP];
    const domain_t *domain;
    struct udp_pcb *pcb;
    dns_found_callback found;
    void *arg;
    uint16_t id;
    uint8_t tries;
    ip_addr_t address;
    uint32_t until;          /* KEPT, sys_now() */
} lookup_t;

static const char *TAG = "link.tailnet_dns";
/* After each try. A session's lost handshake is sent again after 5 s, so the last try comes later than that. */
static const uint16_t WAIT_MS[] = {1000, 2000, 3000, 2000};
#define TRIES (sizeof(WAIT_MS) / sizeof(WAIT_MS[0]))

static EXT_RAM_BSS_ATTR domain_t s_domains[TAILNET_DNS_DOMAINS];
static EXT_RAM_BSS_ATTR lookup_t s_lookups[LOOKUPS];

/* ---- A lookup ---- */

static void on_time(void *arg);

/* The last thing done with a lookup: found() may start another in its place. */
static void finish(lookup_t *l, bool ok, uint32_t ttl_s)
{
    sys_untimeout(on_time, l);
    udp_remove(l->pcb);
    l->pcb = NULL;
    l->state = ok ? KEPT : FREE;
    l->until = sys_now() + LWIP_MIN(LWIP_MAX(ttl_s, TTL_MIN_S), TTL_MAX_S) * 1000;
    ip_addr_t address = l->address;
    l->found(l->name, ok ? &address : NULL, l->arg);
}

/* Puts name at p as labels. The room was checked. */
static uint8_t *put_name(uint8_t *p, const char *name)
{
    while (*name) {
        size_t n = strcspn(name, ".");
        *p++ = (uint8_t)n;
        memcpy(p, name, n);
        p += n;
        name += n + (name[n] == '.');
    }
    *p++ = 0;
    return p;
}

/* A question that can't be sent counts as lost: the tunnel may still be opening its session. */
static void ask(lookup_t *l)
{
    size_t len = HEADER_BYTES + strlen(l->name) + 2 + 4;
    struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, (u16_t)len, PBUF_RAM);
    int server = l->tries % l->domain->count;
    if (p) {
        uint8_t *at = p->payload;
        const uint8_t header[HEADER_BYTES] = {l->id >> 8, l->id & 0xFF, 1 /* recursion desired */, 0, 0, 1};
        memcpy(at, header, sizeof(header));
        at = put_name(at + sizeof(header), l->name);
        memcpy(at, (const uint8_t[]){0, TYPE_A, 0, CLASS_IN}, 4);
        ip_addr_t to;
        ip_addr_copy_from_ip4(to, l->domain->servers[server].ip);
        udp_sendto(l->pcb, p, &to, l->domain->servers[server].port);
        pbuf_free(p);
    }
    sys_timeout(WAIT_MS[l->tries++], on_time, l);
}

static void on_time(void *arg)
{
    lookup_t *l = arg;
    if (l->tries < TRIES) {
        ask(l);
    } else {
        finish(l, false, 0);
    }
}

/* ---- An answer ---- */

static uint32_t number(const struct pbuf *p, size_t at, int bytes)
{
    uint32_t n = 0;
    while (bytes--) n = n << 8 | pbuf_get_at(p, (u16_t)at++);
    return n;
}

/* Past the question, if it is ours; or 0. */
static size_t skip_question(const struct pbuf *p, const char *name)
{
    size_t at = HEADER_BYTES, len = strlen(name) + 2;
    if (p->tot_len < at + len + 4) return 0;
    uint8_t asked[NAME_CAP + 1];
    put_name(asked, name);
    for (size_t i = 0; i < len; i++) {
        if (tolower(pbuf_get_at(p, (u16_t)(at + i))) != asked[i]) return 0;
    }
    at += len;
    return number(p, at, 2) == TYPE_A && number(p, at + 2, 2) == CLASS_IN ? at + 4 : 0;
}

/* Past a name, which a pointer can end; or 0. */
static size_t skip_name(const struct pbuf *p, size_t at)
{
    while (at < p->tot_len) {
        uint8_t n = pbuf_get_at(p, (u16_t)at);
        if (n >= 0xC0) return at + 2;
        if (n > 63) return 0;
        at += 1 + n;
        if (!n) return at;
    }
    return 0;
}

/* The first IPv4 address among the answers, past any aliases. */
static bool find_address(const struct pbuf *p, size_t at, ip_addr_t *address, uint32_t *ttl_s)
{
    for (uint32_t left = number(p, 6, 2); left; left--) {
        at = skip_name(p, at);
        if (!at || at + 10 > p->tot_len) return false;
        uint32_t type = number(p, at, 2), class = number(p, at + 2, 2), size = number(p, at + 8, 2);
        if (at + 10 + size > p->tot_len) return false;
        if (type == TYPE_A && class == CLASS_IN && size == 4) {
            *ttl_s = number(p, at + 4, 4);
            ip_addr_set_ip4_u32(address, lwip_htonl(number(p, at + 10, 4)));
            return true;
        }
        at += 10 + size;
    }
    return false;
}

static void on_answer(void *arg, struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *from, u16_t port)
{
    (void)pcb;
    enum { IGNORED, REFUSED, NO_ADDRESS, FOUND } answer = IGNORED;
    lookup_t *l = arg;
    uint32_t ttl_s = 0;
    for (int i = 0; i < l->domain->count && i < l->tries; i++) {   /* a late one from a server asked before counts */
        size_t at;
        if (!IP_IS_V4(from) || !ip4_addr_eq(ip_2_ip4(from), &l->domain->servers[i].ip) || port != l->domain->servers[i].port ||
            p->tot_len < HEADER_BYTES || number(p, 0, 2) != l->id || (number(p, 2, 1) & 0xF8) != 0x80 /* an answer to a query */ ||
            number(p, 4, 2) != 1 || !(at = skip_question(p, l->name))) {
            continue;
        }
        uint32_t code = number(p, 3, 1) & 15;
        answer = code == 3                                             ? NO_ADDRESS   /* no such name */
                 : code                                                ? REFUSED
                 : find_address(p, at, &l->address, &ttl_s)            ? FOUND
                                                                       : NO_ADDRESS;
        break;
    }
    pbuf_free(p);
    if (answer == REFUSED && l->domain->count > 1 && l->tries < TRIES) {
        sys_untimeout(on_time, l);
        ask(l);
    } else if (answer != IGNORED) {
        finish(l, answer == FOUND, ttl_s);
    }
}

/* ---- lwIP's hook ---- */

/* The domain that name is in, the longest one, by whole labels. */
static const domain_t *domain_of(const char *name, size_t len)
{
    const domain_t *best = NULL;
    size_t best_len = 0;
    for (int i = 0; i < TAILNET_DNS_DOMAINS && s_domains[i].name[0]; i++) {
        size_t n = strlen(s_domains[i].name);
        if (n <= len && n > best_len && !strncasecmp(name + len - n, s_domains[i].name, n) && (n == len || name[len - n - 1] == '.')) {
            best = &s_domains[i];
            best_len = n;
        }
    }
    return best;
}

/* Each label has 1 to 63 bytes, and all fit. */
static bool is_name(const char *name, size_t len)
{
    size_t label = 0;
    for (size_t i = 0; i < len; i++) {
        label = name[i] == '.' ? 0 : label + 1;
        if (label > 63 || (!label && (i == 0 || name[i - 1] == '.'))) return false;
    }
    return label && len < NAME_CAP;
}

/* Tailscale's interface, if the way to one of the domain's servers is through it. */
static struct netif *way(const domain_t *domain)
{
    struct netif *netif;
    for (int i = 0; i < domain->count; i++) {
        netif = ip4_route(&domain->servers[i].ip);
        if (netif && netif->name[0] == 'w' && netif->name[1] == 'g') return netif;
    }
    return NULL;
}

int lwip_hook_dns_external_resolve(const char *name, ip_addr_t *address, dns_found_callback found, void *arg, u8_t type, err_t *err)
{
    size_t len = strlen(name);
    if (len && name[len - 1] == '.') len--;
    const domain_t *domain = domain_of(name, len);
    struct netif *tunnel = domain ? way(domain) : NULL;
    if (!domain || (domain->count && !tunnel)) return 0;   /* as without Tailscale */

    *err = ERR_VAL;
    if (!domain->count || !is_name(name, len) || type == LWIP_DNS_ADDRTYPE_IPV6) return 1;
    lookup_t *l = NULL;
    for (int i = 0; i < LOOKUPS; i++) {
        lookup_t *other = &s_lookups[i];
        if (other->state == KEPT && (int32_t)(other->until - sys_now()) <= 0) other->state = FREE;
        if (other->state == KEPT && strlen(other->name) == len && !strncasecmp(other->name, name, len)) {
            *address = other->address;
            *err = ERR_OK;
            return 1;
        }
        if (other->state != RUNNING && (!l || (l->state == KEPT && (other->state == FREE || (int32_t)(other->until - l->until) < 0)))) {
            l = other;
        }
    }
    uint16_t secret[2];   /* the ID and the port, which a forged answer would have to guess */
    struct udp_pcb *pcb = l && secure_random(secret, sizeof(secret)) ? udp_new() : NULL;
    *err = ERR_MEM;
    if (!pcb) return 1;
    udp_bind_netif(pcb, tunnel);   /* if the tunnel goes, a question never leaves by another way */
    if (udp_bind(pcb, IP4_ADDR_ANY, (u16_t)(49152 + secret[1] % 16384)) != ERR_OK && udp_bind(pcb, IP4_ADDR_ANY, 0) != ERR_OK) {
        udp_remove(pcb);
        return 1;
    }
    *l = (lookup_t){ .state = RUNNING, .domain = domain, .pcb = pcb, .found = found, .arg = arg, .id = secret[0] };
    for (size_t i = 0; i < len; i++) l->name[i] = (char)tolower((unsigned char)name[i]);
    udp_recv(pcb, on_answer, l);
    ask(l);
    *err = ERR_INPROGRESS;
    return 1;
}

/* ---- The settings ---- */

/* "10.30.0.10", with or without a port. Others, such as https://, aren't supported. */
static bool parse_server(const char *text, ip4_addr_t *ip, uint16_t *port)
{
    char address[IP4ADDR_STRLEN_MAX];
    size_t n = text ? strcspn(text, ":") : sizeof(address);
    int number = 53;
    char more;
    if (n >= sizeof(address) || (text[n] && sscanf(text + n, ":%5d%c", &number, &more) != 1) || number < 1 || number > 65535) return false;
    memcpy(address, text, n);
    address[n] = '\0';
    *port = (uint16_t)number;
    return ip4addr_aton(address, ip);
}

static void parse(const cJSON *config, domain_t domains[TAILNET_DNS_DOMAINS])
{
    int count = 0, left_out = 0;
    const cJSON *route, *server;
    cJSON_ArrayForEach(route, cJSON_GetObjectItemCaseSensitive(config, "Routes")) {
        size_t len = strlen(route->string);
        if (len && route->string[len - 1] == '.') len--;
        if (!len || !cJSON_GetArraySize(route)) continue;   /* no servers: for Tailscale's own resolver, which the charm lacks */
        if (count == TAILNET_DNS_DOMAINS || len >= TAILNET_DNS_NAME) {
            left_out++;
            continue;
        }
        domain_t *d = &domains[count++];
        for (size_t i = 0; i < len; i++) d->name[i] = (char)tolower((unsigned char)route->string[i]);
        cJSON_ArrayForEach(server, route) {
            const char *text = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(server, "Addr"));
            if (d->count < TAILNET_DNS_SERVERS && parse_server(text, &d->servers[d->count].ip, &d->servers[d->count].port)) d->count++;
        }
        ESP_LOGI(TAG, "%s: %d servers", d->name, d->count);
    }
    if (left_out) ESP_LOGW(TAG, "%d domains left out", left_out);
}

void microlink_dns_config(const cJSON *config, bool first)
{
    if (!config && !first) return;   /* unchanged */
    domain_t *domains = heap_caps_calloc(TAILNET_DNS_DOMAINS, sizeof(*domains), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (domains) parse(config, domains);
    LOCK_TCPIP_CORE();
    if (!domains || memcmp(domains, s_domains, sizeof(s_domains))) {
        memset(s_domains, 0, sizeof(s_domains));
        if (domains) memcpy(s_domains, domains, sizeof(s_domains));
        for (int i = 0; i < LOOKUPS; i++) {
            if (s_lookups[i].state == RUNNING) {
                finish(&s_lookups[i], false, 0);   /* its place may hold a new one now */
            } else {
                s_lookups[i].state = FREE;
            }
        }
    }
    UNLOCK_TCPIP_CORE();
    heap_caps_free(domains);
}

bool tailnet_dns_domain(int index, char name[TAILNET_DNS_NAME], uint32_t servers[TAILNET_DNS_SERVERS])
{
    LOCK_TCPIP_CORE();
    bool found = index < TAILNET_DNS_DOMAINS && s_domains[index].name[0];
    if (found) {
        memcpy(name, s_domains[index].name, TAILNET_DNS_NAME);
        for (int i = 0; i < TAILNET_DNS_SERVERS; i++) servers[i] = lwip_ntohl(s_domains[index].servers[i].ip.addr);
    }
    UNLOCK_TCPIP_CORE();
    return found;
}
