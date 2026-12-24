/* What the controls do, in the black above and below the picture: the side buttons' jobs above, where to swipe below.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <string.h>

#include "bars.h"

enum { WIDE = 480, BAR = 60, NAME = 0xDC, NOTE = 0x98, BUTTON = 0x30 };

static uint8_t (*bars)[WIDE];

static void lighten(int x, int y, unsigned gray)
{
    if (bars[y][x] < gray) bars[y][x] = gray;
}

/* A line with round ends, or a dot. Its radius is in eighths of a pixel, and each pixel is judged at 16 points. */
static void stroke(int x0, int y0, int x1, int y1, int radius, unsigned gray)
{
    x0 *= 8, y0 *= 8, x1 *= 8, y1 *= 8;
    int dx = x1 - x0, dy = y1 - y0, length2 = dx * dx + dy * dy;
    int left = (x0 < x1 ? x0 : x1) - radius, right = (x0 > x1 ? x0 : x1) + radius;
    int top = (y0 < y1 ? y0 : y1) - radius, bottom = (y0 > y1 ? y0 : y1) + radius;
    for (int y = top / 8; y <= bottom / 8; y++) {
        for (int x = left / 8; x <= right / 8; x++) {
            int inside = 0;
            for (int point = 0; point < 16; point++) {
                int px = x * 8 + 1 + 2 * (point % 4) - x0, py = y * 8 + 1 + 2 * (point / 4) - y0;
                int along = px * dx + py * dy;
                if (along > length2) px -= dx, py -= dy;
                int64_t across = along > 0 && along < length2 ? px * dy - py * dx : 0;
                inside += across ? across * across <= (int64_t)radius * radius * length2
                                 : (along > 0 && along < length2) || px * px + py * py <= radius * radius;
            }
            if (inside) lighten(x, y, gray * inside / 16);
        }
    }
}

enum { UP_DOWN = 1, SIDEWAYS = 2 };

/* A fingertip, and an arrow each way it goes. */
static void swipe(int x, int y, int ways)
{
    static const int8_t LINES[][4] = {{0, 10, 0, 22}, {0, 22, -7, 15}, {0, 22, 7, 15}};
    stroke(x, y, x, y, 6 * 8, NAME);
    for (int way = -1; way <= 1; way += 2) {
        for (int i = 0; i < 3; i++) {
            const int8_t *l = LINES[i];
            if (ways & UP_DOWN) stroke(x + l[0], y + way * l[1], x + l[2], y + way * l[3], 13, NAME);
            if (ways & SIDEWAYS) stroke(x + way * l[1], y + l[0], x + way * l[3], y + l[2], 13, NAME);
        }
    }
}

typedef enum { FROM, AROUND, UP_TO } place_t;   /* what x is to the text */

static void write(const char *text, place_t place, int x, int y, bool note)
{
    static uint8_t letters[TEXT_TALL][TEXT_WIDE];
    memset(letters, 0, sizeof letters);
    int width = doom_text(text, note, letters[0]);
    x -= place == AROUND ? width / 2 : place == UP_TO ? width : 0;
    for (int row = 0; row < TEXT_TALL && y + row < 2 * BAR; row++) {
        for (int i = 0; i < width; i++) {
            if (letters[row][i]) lighten(x + i, y + row, letters[row][i] * (note ? NOTE : NAME) / 255);
        }
    }
}

/* A sign for a swipe, and beside it what it does. */
static void hint(const char *does, place_t place, int sign, int ways)
{
    int gap = ways & SIDEWAYS ? 34 : 20, x = place == FROM ? sign + gap : sign - gap;
    swipe(sign, BAR + 29, ways);
    write(does, place, x, BAR + 3, false);
    write("swipe", place, x, BAR + 28, true);
}

void doom_bars_draw(uint8_t *gray, bool menu)
{
    bars = (void *)gray;
    memset(gray, 0, 2 * BAR * WIDE);
    write(menu ? "Back" : "Open", AROUND, 127, 4, false);   /* the buttons' own places */
    write(menu ? "Close" : "Menu", AROUND, 240, 4, false);
    write("Exit", AROUND, 240, 29, true);   /* held */
    write(menu ? "Select" : "Fire", AROUND, 353, 4, false);
    if (menu) {
        hint("Choose", FROM, 189, UP_DOWN);
        return;
    }
    hint("Move", FROM, 56, UP_DOWN | SIDEWAYS);
    stroke(199, BAR + 29, 281, BAR + 29, 22 * 8, BUTTON);
    write("Weapon", AROUND, 240, BAR + 15, false);
    hint("Look", UP_TO, 422, SIDEWAYS);
}
