#include "muse_usage.h"

#include <string.h>

#define CHARGED 0x80
#define OTHERS (MUSE_USAGE_USERS - 1)
/* Typical currents in mA, measured with a power meter: asleep, and what the screen and sound add. */
#define BASE_MA 5
#define SCREEN_MA 120
#define SOUND_MA 55
#define LONGEST_MS (5 * 60 * 1000)   /* between two readings: more means that something was wrong */

/* From the newest slot of a ring to another one. Those between, or after it if the clock went back, know nothing. */
static void turn(uint8_t *ring, uint32_t slots, size_t size, uint32_t *newest, uint32_t to)
{
    uint32_t from = *newest, first = to > from ? from + 1 : to + 1, last = to > from ? to : from;
    if (last - first >= slots) memset(ring, 0, slots * size);
    else for (uint32_t i = first; i <= last; i++) memset(ring + i % slots * size, 0, size);
    *newest = to;
}

static int user_of(muse_usage_t *u, const char *id)
{
    for (int i = 0; i < OTHERS; i++) {
        if (!u->users[i].id[0]) strncpy(u->users[i].id, id, MUSE_USAGE_ID - 1);
        if (!strncmp(u->users[i].id, id, MUSE_USAGE_ID - 1)) return i;
    }
    return OTHERS;
}

/* A fall in percent goes to what ran since the one before. */
static void share_out(muse_usage_t *u, muse_usage_run_t *run, int percent)
{
    float all = 0;
    for (int i = 0; i < MUSE_USAGE_USERS; i++) all += run->weight[i];
    for (int i = 0; all > 0 && i < MUSE_USAGE_USERS; i++) u->users[i].share += (uint32_t)(percent * 1000 * run->weight[i] / all);
    memset(run->weight, 0, sizeof(run->weight));
}

bool muse_usage_note(muse_usage_t *u, muse_usage_run_t *run, const muse_usage_now_t *now)
{
    int64_t ms = now->up_ms - run->up_ms;
    bool goes_on = run->going && ms >= 0 && ms <= LONGEST_MS;
    run->up_ms = now->up_ms;
    run->going = now->utc && now->pct >= 0;
    if (!run->going) return false;
    if (u->version != MUSE_USAGE_VERSION) *u = (muse_usage_t){ .version = MUSE_USAGE_VERSION, .low = (uint8_t)now->pct };

    uint32_t half = now->utc / 1800;
    bool began = half != u->half;
    if (began) turn(u->level, MUSE_USAGE_HALVES, 1, &u->half, half);
    if (now->day != u->day) {
        turn(u->used[0], MUSE_USAGE_DAYS, sizeof(u->used[0]), &u->day, now->day);
        memset(u->users, 0, sizeof(u->users));
        memset(run->weight, 0, sizeof(run->weight));
    }
    uint8_t *level = &u->level[half % MUSE_USAGE_HALVES];
    *level = (uint8_t)((now->pct + 1) | (*level & CHARGED) | (now->charging ? CHARGED : 0));

    if (now->usb) {
        if (now->charging || now->full) {
            u->charged_to = (uint8_t)now->pct;
            u->charged_at = now->utc;
        }
        u->low = (uint8_t)now->pct;
        memset(run->weight, 0, sizeof(run->weight));
        return began;
    }
    if (goes_on) {
        int user = user_of(u, now->user);
        u->users[user].ms += (uint32_t)ms;
        run->weight[user] += (float)ms * (BASE_MA + (now->screen ? SCREEN_MA : 0) + (now->sound ? SOUND_MA : 0));
    }
    if (now->pct < u->low) {
        uint8_t *used = &u->used[now->day % MUSE_USAGE_DAYS][now->hour];
        int percent = u->low - now->pct;
        *used = (uint8_t)(*used + percent > 255 ? 255 : *used + percent);
        share_out(u, run, percent);
        u->low = (uint8_t)now->pct;
    } else if (!goes_on) u->low = (uint8_t)now->pct;   /* charged while it was off */
    return began;
}

void muse_usage_view(const muse_usage_t *u, int hour, int minute, muse_usage_view_t *out)
{
    memset(out, 0, sizeof(*out));
    for (int i = 0; i < MUSE_USAGE_HALVES; i++) {
        uint8_t level = u->level[(u->half + 1 + i) % MUSE_USAGE_HALVES];
        out->level[i] = (int8_t)((level & ~CHARGED) - 1);
        out->charged[i] = level & CHARGED;
    }
    int known = 0, all = 0;
    float by_now = 0;
    for (int i = 0; i < MUSE_USAGE_DAYS; i++) {
        const uint8_t *used = u->used[(u->day + 1 + i) % MUSE_USAGE_DAYS];
        float early = 0;
        for (int h = 0; h < 24; h++) {
            out->days[i] += used[h];
            early += h < hour ? used[h] : h == hour ? used[h] * minute / 60.0f : 0;
        }
        if (i == MUSE_USAGE_DAYS - 1 || !out->days[i]) continue;
        known++;
        all += out->days[i];
        by_now += early;
    }
    if (known) out->average = (all + known / 2) / known;
    if (known >= 3) out->usual = (int)(by_now / known + 0.5f);

    uint32_t shares = 0, left = 0, left_ms = 0;
    for (int i = 0; i < MUSE_USAGE_USERS; i++) shares += u->users[i].share;
    bool shown[MUSE_USAGE_USERS] = { false };
    while (shares && out->rows < MUSE_USAGE_ROWS) {
        int most = -1;
        for (int i = 0; i < OTHERS; i++) {
            if (!shown[i] && u->users[i].share * 200ULL >= shares && (most < 0 || u->users[i].share > u->users[most].share)) most = i;   /* half a percent */
        }
        if (most < 0) break;
        shown[most] = true;
        out->row[out->rows].id = u->users[most].id;
        out->row[out->rows].minutes = (int)(u->users[most].ms / 60000);
        out->row[out->rows++].share = (int)((u->users[most].share * 100ULL + shares / 2) / shares);
    }
    for (int i = 0; i < MUSE_USAGE_USERS; i++) if (!shown[i]) left += u->users[i].share, left_ms += u->users[i].ms;
    if (shares && left * 200ULL >= shares) {
        out->row[out->rows].id = "";
        out->row[out->rows].minutes = (int)(left_ms / 60000);
        out->row[out->rows++].share = (int)((left * 100ULL + shares / 2) / shares);
    }
}
