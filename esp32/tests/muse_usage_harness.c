#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "muse_usage.c"

#define MIDNIGHT 1766793600u   /* Unix seconds; local time is UTC here */
static muse_usage_t u;
static muse_usage_run_t run;
static muse_usage_now_t now = { .pct = 80, .user = MUSE_USAGE_ASLEEP };
static int saves;

/* The time goes on, with a reading every 10 seconds. */
static void pass(int minutes)
{
    for (int i = 0; i < minutes * 6; i++) {
        now.up_ms += 10000;
        if (now.utc) now.utc += 10;
        now.day = now.utc / 86400;
        now.hour = now.utc / 3600 % 24;
        now.minute = now.utc / 60 % 60;
        saves += muse_usage_note(&u, &run, &now);
    }
}
static void does(const char *user, bool screen, bool sound)
{
    now.user = user;
    now.screen = screen;
    now.sound = sound;
}
static muse_usage_view_t view(void)
{
    muse_usage_view_t v;
    muse_usage_view(&u, now.hour, now.minute, &v);
    return v;
}
static void restart(void)
{
    memset(&run, 0, sizeof(run));
    now.up_ms = 0;
}

static void a_day(void)
{
    pass(10);                               /* no clock yet: nothing is kept */
    assert(!u.version && !saves);
    now.utc = MIDNIGHT + 8 * 3600;
    pass(60);
    assert(saves == 3);                     /* the first reading, and two half hours */
    muse_usage_view_t v = view();
    assert(v.level[47] == 80 && v.level[45] == 80 && v.level[44] == -1 && !v.rows && !v.days[6] && !v.average && !v.usual);

    does("doom", true, true);               /* 180 mA for 20 minutes, and 5 mA for the 2 hours before and after: 6 to 1 */
    pass(20);
    does(MUSE_USAGE_ASLEEP, false, false);
    pass(60);
    now.pct = 67;
    pass(1);
    v = view();
    assert(v.days[6] == 13 && v.rows == 2);
    assert(!strcmp(v.row[0].id, "doom") && v.row[0].share == 86 && v.row[0].minutes == 20);
    assert(!strcmp(v.row[1].id, MUSE_USAGE_ASLEEP) && v.row[1].share == 14 && v.row[1].minutes == 120);

    for (int i = 0; i < 20; i++) {          /* a reading that goes back and forth counts once */
        now.pct = 66 + i % 2;
        pass(1);
    }
    assert(view().days[6] == 14);
}

static void charging(void)
{
    now.usb = now.charging = true;
    for (; now.pct < 90; now.pct++) pass(1);
    assert(u.charged_to == 89 && u.charged_at == now.utc && view().charged[47] && view().days[6] == 14);
    uint32_t then = now.utc;
    now.usb = now.charging = false;
    pass(40);
    assert(u.charged_to == 89 && u.charged_at == then);
    assert(!view().charged[47] && view().level[47] == 90);
    now.usb = true;                         /* a cable that charges nothing changes nothing */
    pass(1);
    now.usb = false;
    assert(u.charged_at == then);
}

static void restarts(void)
{
    restart();
    now.utc += 2 * 3600;                    /* off for two hours, and 4 % went: for the day, but for no row */
    now.pct -= 4;
    uint32_t doom = u.users[0].share + u.users[1].share;
    pass(1);
    muse_usage_view_t v = view();
    assert(v.days[6] == 18 && u.users[0].share + u.users[1].share == doom && v.level[45] == -1 && v.level[47] == 86);
    restart();
    now.pct = 95;                           /* charged while it was off */
    pass(1);
    now.pct = 94;
    pass(1);
    assert(view().days[6] == 19);
}

static void a_week(void)
{
    for (int day = 0; day < 8; day++) {     /* 1 % each hour of the day, twice as much on the last */
        do {
            if (now.pct < 10) now.pct = 100, u.low = 100;
            now.pct -= now.hour < 23 ? 1 : 0;
            pass(60);
        } while (now.hour);
    }
    muse_usage_view_t v = view();
    assert(v.average == 23 && v.days[0] == 23 && v.days[5] == 23 && !v.days[6] && v.usual == 1 && !v.rows);   /* 0:48 */
    pass(12 * 60 + 30);                     /* 13:18 */
    assert(view().usual == 13 && view().days[6] == 0);

    now.utc -= 3 * 86400;                   /* the clock goes back: the days after it are gone, those before stay */
    pass(1);
    v = view();
    assert(v.days[6] == 23 && v.days[3] == 23 && !v.days[2] && !v.days[0]);
    now.utc += 400 * 86400;                 /* and far ahead: all are */
    pass(1);
    v = view();
    assert(!v.average && !v.days[5] && v.level[46] == -1 && v.level[47] == now.pct);
}

static void many_apps(void)
{
    char id[16];
    for (int i = 0; i < 14; i++) {
        snprintf(id, sizeof(id), "app%d", i);
        does(id, true, false);
        pass(10);
        now.pct--;
        pass(1);
    }
    muse_usage_view_t v = view();
    int shares = 0;
    for (int i = 0; i < v.rows; i++) shares += v.row[i].share;
    assert(v.rows == MUSE_USAGE_ROWS + 1 && !v.row[MUSE_USAGE_ROWS].id[0] && shares >= 97 && shares <= 103);
}

int main(void)
{
    a_day();
    charging();
    restarts();
    a_week();
    many_apps();
    puts("ok");
    return 0;
}
