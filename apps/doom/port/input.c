/* The charm's buttons and thumbs, as the engine's gamepad and mouse, once a tic.
 *
 * The left thumb is a stick where it lands. The right one turns by dragging. Between them, below the picture, a touch
 * changes the weapon. In a menu either thumb moves the choice, and a tap takes it. SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdlib.h>
#include <string.h>

#include "d_event.h"
#include "doomstat.h"
#include "doomtype.h"
#include "g_game.h"
#include "i_input.h"
#include "i_system.h"
#include "m_controls.h"
#include "p_saveg.h"
#include "port.h"

enum { MIDDLE = 240, DEAD = 24, RUN = 70, REACH = 90, TURN = 12, TAP_MOVE = 15, TAP_TICS = 10, LEAVE_TICS = 70 };
enum { FIRE = 1 << 0, SPEED = 1 << 2, USE = 1 << 3, MENU = 1 << 4, WEAPON = 1 << 5 };   /* m_controls.c's numbers */
enum { STICK, LOOK, BUTTON, FINGERS };   /* what a finger is for, by where it lands */
#define BETWEEN(low, high, x) ((x) < (low) ? (low) : (x) > (high) ? (high) : (x))

extern boolean sendsave;   /* g_game.c */
extern gameaction_t gameaction;

static struct {
    bool down;
    int x0, y0, x, y;   /* where it landed (the stick's follows the thumb), and is */
    int turn, travel, tics;
} thumbs[FINGERS];

static int away(int thumb, const int16_t at[2]) { return abs(thumbs[thumb].x - at[0]) + abs(thumbs[thumb].y - at[1]); }

/* Follows the thumbs to where they are now. Returns what their taps press. */
static int follow(const doom_input_t *in)
{
    bool seen[FINGERS] = {false}, taken[2] = {false};
    bool menu = menuactive || !usergame;
    int taps = 0;
    for (int n = 0; n < in->touches; n++) {   /* the closest thumb and finger first: the screen doesn't say which is which */
        int thumb = -1, finger = -1;
        for (int t = 0; t < FINGERS; t++) {
            for (int f = 0; f < in->touches; f++) {
                if (!thumbs[t].down || seen[t] || taken[f]) continue;
                if (thumb < 0 || away(t, in->at[f]) < away(thumb, in->at[finger])) thumb = t, finger = f;
            }
        }
        if (thumb < 0) break;
        seen[thumb] = taken[finger] = true;
        int dx = in->at[finger][0] - thumbs[thumb].x;
        thumbs[thumb].travel += away(thumb, in->at[finger]);
        thumbs[thumb].turn = dx;
        thumbs[thumb].x += dx;
        thumbs[thumb].y = in->at[finger][1];
        thumbs[thumb].tics++;
    }
    for (int t = 0; t < FINGERS; t++) {
        if (!thumbs[t].down || seen[t]) continue;
        thumbs[t].down = false;
        if (menu && thumbs[t].travel < TAP_MOVE && thumbs[t].tics < TAP_TICS) taps |= FIRE;
    }
    for (int f = 0; f < in->touches; f++) {
        int x = in->at[f][0], y = in->at[f][1];
        int t = !menu && y >= 420 && abs(x - MIDDLE) < 70 ? BUTTON : x < MIDDLE ? STICK : LOOK;
        if (taken[f] || thumbs[t].down) continue;
        if (t == BUTTON) taps |= WEAPON;
        memset(&thumbs[t], 0, sizeof thumbs[t]);
        thumbs[t].down = true;
        thumbs[t].x = thumbs[t].x0 = x;
        thumbs[t].y = thumbs[t].y0 = y;
    }
    return taps;
}

/* -1, 0 or 1, and past RUN, SPEED. */
static int push(int from, int to, int *buttons)
{
    if (abs(to - from) > RUN) *buttons |= SPEED;
    return to - from > DEAD ? 1 : from - to > DEAD ? -1 : 0;
}

/* In a level, the game saves itself first. */
static void leave_game(void)
{
    static int tics;
    if (!tics++) {
        if (gamestate == GS_LEVEL && usergame && players[consoleplayer].playerstate == PST_LIVE) G_SaveGame(AUTOSAVE, "AUTOSAVE");
        else I_Quit();
    } else if ((tics > 2 && !sendsave && gameaction != ga_savegame) || tics > LEAVE_TICS) {
        I_Quit();
    }
}

void I_GetEvent(void)
{
    static event_t last = {.type = ev_joystick};
    doom_input_t in = {0};
    event_t pad = {.type = ev_joystick}, drag = {.type = ev_mouse};
    if (doom_input(&in)) return leave_game();
    joybmenu = 4;
    joybnextweapon = 5;

    pad.data1 = follow(&in) | (in.fire ? FIRE : 0) | (in.use ? USE : 0) | (in.menu ? MENU : 0);
    for (int t = 0; t < 2; t++) {
        if (!thumbs[t].down || (t == LOOK && !menuactive)) continue;
        pad.data3 += push(thumbs[t].y0, thumbs[t].y, &pad.data1);
        *(menuactive ? &pad.data2 : &pad.data4) += push(thumbs[t].x0, thumbs[t].x, &pad.data1);
        /* Turning back works at once, however far the thumb went. */
        thumbs[t].x0 = BETWEEN(thumbs[t].x - REACH, thumbs[t].x + REACH, thumbs[t].x0);
        thumbs[t].y0 = BETWEEN(thumbs[t].y - REACH, thumbs[t].y + REACH, thumbs[t].y0);
    }
    if (memcmp(&pad, &last, sizeof pad)) D_PostEvent(&pad);   /* in a menu each event is a step */
    last = pad;
    drag.data2 = thumbs[LOOK].down && !menuactive ? thumbs[LOOK].turn * TURN : 0;
    if (drag.data2) D_PostEvent(&drag);
}

void I_GetEventTimeout(int timeout) { I_GetEvent(); }
void I_StartTextInput(int x1, int y1, int x2, int y2) {}
void I_StopTextInput(void) {}
void I_BindInputVariables(void) {}
void I_InitJoystick(void) {}
void I_BindJoystickVariables(void) {}
