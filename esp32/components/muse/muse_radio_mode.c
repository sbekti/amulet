#include "muse_radio_mode.h"

#include <stdatomic.h>
#include <string.h>

#include "capabilities_registry.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "muse_keep.h"
#include "muse_music.h"
#include "muse_passcode.h"
#include "muse_recorder.h"
#include "muse_voice.h"

enum { STACK = 4096 };

static atomic_bool s_starting, s_restarting;
static struct { int own; muse_restart_why_t why; void (*prepare)(void); } s_start;
/* RTC memory outlasts the restart, and only one into the mode reads it: that has just written it. In the mode it stays as it is. */
static RTC_NOINIT_ATTR char s_app[32];

int muse_radio_mode_state(int own)
{
    muse_keep_t time;
    if (own != MUSE_RADIO_OFF) return own;
    if (muse_voice_in_call()) return MUSE_RADIO_IN_CALL;
    if (muse_recorder_on()) return MUSE_RADIO_RECORDS;
    if (muse_keep_first(&time)) return MUSE_RADIO_TIMER_RUNS;
    if (muse_music_playing()) return MUSE_RADIO_MUSIC_PLAYS;
    if (muse_voice_notes_saved()) return MUSE_RADIO_NOTE_WAITS;
    return muse_radio_mode_updating() ? MUSE_RADIO_UPDATING : MUSE_RADIO_OFF;
}

static bool can_start(int own)
{
    int now = muse_radio_mode_state(own);
    return (now == MUSE_RADIO_OFF || now == MUSE_RADIO_FAILED) && !muse_passcode_guest_blocks();   /* it would end Guest Mode */
}

static void start(void *arg)
{
    (void)arg;
    if (s_start.prepare && !muse_restart_radio_mode()) s_start.prepare();
    if (can_start(s_start.own) && muse_radio_mode_app_open()) {
        muse_passcode_keep_open();
        atomic_store(&s_restarting, true);
        muse_restart_soon(s_start.why);
    } else {
        atomic_store(&s_starting, false);
    }
    vTaskDelete(NULL);
}

int muse_radio_mode_start(int own, muse_restart_why_t why, void (*prepare)(void))
{
    if (!can_start(own)) return CAPABILITY_BUSY;
    if (atomic_exchange(&s_starting, true)) return muse_radio_mode_app_open() ? 0 : CAPABILITY_BUSY;
    s_start.own = own;
    s_start.why = why;
    s_start.prepare = prepare;
    if (!muse_restart_radio_mode()) muse_radio_mode_running_app(s_app, sizeof(s_app));
    if (muse_radio_mode_app_open() && xTaskCreate(start, "radio_mode", STACK, NULL, 1, NULL) == pdPASS) return 0;
    atomic_store(&s_starting, false);
    return CAPABILITY_BUSY;
}

bool muse_radio_mode_restarting(void)
{
    return atomic_load(&s_restarting);
}

const char *muse_radio_mode_app(void)
{
    s_app[sizeof(s_app) - 1] = 0;
    return s_app;
}

bool muse_radio_mode_app_open(void)
{
    char id[sizeof(s_app)];
    muse_radio_mode_running_app(id, sizeof(id));
    return id[0] && !strncmp(id, s_app, sizeof(id));
}
