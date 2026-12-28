/*
 * Bench UI queries (CONFIG_MUSE_BENCH_IMAGE): what is on the screen, found by the text it shows or its widget name
 * (lv_obj_set_name), as tests and agents read it (>ui?, >ui.tap=, >ui.scroll=, >ui.idle in muse_input.c). LVGL task.
 */
#pragma once

#include <stdbool.h>

/* SELECTOR is "text=TEXT", "name=NAME" or "" for everything visible. Prints @ui {"w":W,"h":H,"items":[...]}: each
 * visible match, topmost first, as {"text","name","role","x","y","w","h","checked","enabled"}, its box cut to what
 * shows on the screen. */
void muse_ui_query_print(const char *selector);
/* The centre of the first visible match, for a tap. False: nothing on the screen matches. */
bool muse_ui_query_point(const char *selector, int *x, int *y);
/* Scrolls a list on the screen until the first match shows. False: no list on the screen has it either. */
bool muse_ui_query_scroll(const char *selector);
/* Scrolls the first match into view and gives its centre. NULL, or why a tap there wouldn't reach it: "missing",
 * "disabled" or "covered". */
const char *muse_ui_query_tap(const char *selector, int *x, int *y);
/* Replaces the text of the field on the screen, within its limits. False: no field shows. */
bool muse_ui_query_set_text(const char *text);
/* Animations that end (a slide, a scroll's throw) still running. A cursor's blink or an avatar's loop never ends, so
 * it doesn't count. */
int muse_ui_query_animations(void);
/* A finger down as LVGL last read it, or a bench press on its way. */
bool muse_ui_query_touching(void);
/* No such animation running, and nothing touching. */
bool muse_ui_query_idle(void);
