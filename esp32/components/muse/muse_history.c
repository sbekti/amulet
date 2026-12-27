#include "muse_history.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#define PAGE 32

static const char *const NAMES[MUSE_HISTORY_KINDS] = {
    "boot", "screen", "app", "talk", "sound", "wifi", "nap", "muse", "power", "battery", "saver",
};

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static muse_history_event_t *s_ring;
static uint32_t s_cap, s_first, s_next;   /* numbers of the oldest event kept and the one to come */
static EXT_RAM_BSS_ATTR muse_history_event_t s_now[MUSE_HISTORY_KINDS], s_before[MUSE_HISTORY_KINDS];
static uint32_t s_known, s_before_known;  /* bit per kind: s_now holds it; s_before does, from before the oldest kept */
static uint16_t s_mv;
static uint32_t s_boot;                   /* tells this start of the charm from others, on the card */

static uint32_t now_ds(void)
{
    return (uint32_t)(esp_timer_get_time() / 100000);
}

/* Under s_lock. */
static void add(const muse_history_event_t *event)
{
    if (!s_ring) return;
    muse_history_event_t *slot = &s_ring[s_next % s_cap];
    if (s_next - s_first == s_cap) {
        s_before[slot->kind] = *slot;
        s_before_known |= 1u << slot->kind;
        s_first++;
    }
    *slot = *event;
    s_next++;
}

void muse_history_note(muse_history_kind_t kind, int value, const char *text)
{
    muse_history_event_t event = { .kind = (uint8_t)kind, .value = (uint8_t)value };
    strlcpy(event.text, text ? text : "", sizeof(event.text));
    portENTER_CRITICAL(&s_lock);
    event.at_ds = now_ds();
    event.mv = s_mv;
    const muse_history_event_t *last = &s_now[kind];
    if (!(s_known & (1u << kind)) || last->value != event.value ||
        (kind == MUSE_HISTORY_APP && strcmp(last->text, event.text))) {
        s_now[kind] = event;
        s_known |= 1u << kind;
        add(&event);
    }
    portEXIT_CRITICAL(&s_lock);
}

void muse_history_note_power(const muse_power_t *power)
{
    if (power->battery_mv > 0) {
        portENTER_CRITICAL(&s_lock);
        s_mv = (uint16_t)power->battery_mv;
        portEXIT_CRITICAL(&s_lock);
    }
    muse_history_note(MUSE_HISTORY_POWER, power->charging ? 2 : power->charge_done ? 3 : power->usb, NULL);
    if (power->battery_pct >= 0) muse_history_note(MUSE_HISTORY_BATTERY, power->battery_pct, NULL);
}

int muse_history_state(muse_history_kind_t kind, char *text)
{
    portENTER_CRITICAL(&s_lock);
    int value = s_known & (1u << kind) ? s_now[kind].value : -1;
    if (text) memcpy(text, s_now[kind].text, sizeof(s_now[kind].text));
    portEXIT_CRITICAL(&s_lock);
    return value;
}

bool muse_history_set_size(int kb)
{
    uint32_t cap = (uint32_t)kb * 1024 / sizeof(muse_history_event_t);
    muse_history_event_t *ring = cap ? heap_caps_malloc(cap * sizeof(*ring), MALLOC_CAP_SPIRAM) : NULL;
    if (cap && !ring) return false;
    while (!s_boot) s_boot = esp_random();
    portENTER_CRITICAL(&s_lock);
    muse_history_event_t *old = s_ring;
    s_ring = ring;
    s_cap = cap;
    s_first = s_next;
    s_before_known = 0;
    for (int kind = 0; kind < MUSE_HISTORY_KINDS; kind++) {
        if (!(s_known & (1u << kind))) continue;
        muse_history_event_t event = s_now[kind];
        event.at_ds = now_ds();
        add(&event);
    }
    portEXIT_CRITICAL(&s_lock);
    heap_caps_free(old);
    return true;
}

void muse_history_clear(void)
{
    portENTER_CRITICAL(&s_lock);
    s_first = s_next;
    s_known = s_before_known = 0;
    portEXIT_CRITICAL(&s_lock);
}

bool muse_history_read(uint32_t *seq, muse_history_event_t *out)
{
    portENTER_CRITICAL(&s_lock);
    if (*seq < s_first) *seq = s_first;
    bool found = *seq < s_next;
    if (found) *out = s_ring[*seq % s_cap];
    portEXIT_CRITICAL(&s_lock);
    return found;
}

uint32_t muse_history_next(void)
{
    portENTER_CRITICAL(&s_lock);
    uint32_t next = s_next;
    portEXIT_CRITICAL(&s_lock);
    return next;
}

void muse_history_event_line(char line[MUSE_HISTORY_LINE], const char *tag, uint32_t seq, const muse_history_event_t *event)
{
    snprintf(line, MUSE_HISTORY_LINE, "@%s %" PRIu32 " %" PRIu32 " %s %u %u %s\n", tag, seq, event->at_ds, NAMES[event->kind],
             event->value, event->mv, event->text);
}

void muse_history_end_line(char line[MUSE_HISTORY_LINE], uint32_t next, int before)
{
    portENTER_CRITICAL(&s_lock);
    uint32_t first = s_first, end = s_next, cap = s_cap, now = now_ds();
    portEXIT_CRITICAL(&s_lock);
    snprintf(line, MUSE_HISTORY_LINE, "@history {\"boot\":%" PRIu32 ",\"before\":%d,\"next\":%" PRIu32 ",\"first\":%" PRIu32
             ",\"end\":%" PRIu32 ",\"holds\":%" PRIu32 ",\"now_ds\":%" PRIu32 ",\"unix\":%lld}\n",
             s_boot, before, next, first, end, cap, now, (long long)time(NULL));
}

void muse_history_print(uint32_t seq)
{
    char line[MUSE_HISTORY_LINE];
    muse_history_event_t event;
    portENTER_CRITICAL(&s_lock);
    uint32_t before = seq <= s_first ? s_before_known : 0;
    portEXIT_CRITICAL(&s_lock);
    for (int kind = 0; kind < MUSE_HISTORY_KINDS; kind++) {
        if (!(before & (1u << kind))) continue;
        portENTER_CRITICAL(&s_lock);
        event = s_before[kind];
        portEXIT_CRITICAL(&s_lock);
        muse_history_event_line(line, "before", seq, &event);
        printf("%s", line);   /* not fputs: the wireless console takes printf */
    }
    for (int i = 0; i < PAGE && muse_history_read(&seq, &event); i++, seq++) {
        muse_history_event_line(line, "event", seq, &event);
        printf("%s", line);
    }
    muse_history_end_line(line, seq, __builtin_popcount(before));
    printf("%s", line);
}
