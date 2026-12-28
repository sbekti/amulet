#pragma once

/*
 * The charm keyboard's keys (muse_charm_keyboard()): a phone's layout, each row 20 units wide. LVGL's keyboard acts
 * on a key by its text: "abc", "ABC" and "1#" change the page, its backspace and OK symbols do those, and any other
 * text is typed. Every printable ASCII character is on one of the pages (tests/test_charm_keys.py).
 */

#include "lvgl.h"

#define KEY LV_BUTTONMATRIX_CTRL_NO_REPEAT                           /* types once, however long it is held */
#define KEY_CONTROL LV_KEYBOARD_CTRL_BUTTON_FLAGS                    /* changes the page, or done */
#define KEY_BACKSPACE LV_BUTTONMATRIX_CTRL_CHECKED                   /* repeats while held */
#define KEY_INSET (LV_BUTTONMATRIX_CTRL_HIDDEN | 1)                  /* half a key, at each end of a nine-key row and of the bottom one, clear of the glass's corners */
#define KEY_ROW_7 KEY | 2, KEY | 2, KEY | 2, KEY | 2, KEY | 2, KEY | 2, KEY | 2
#define KEY_ROW_10 KEY_ROW_7, KEY | 2, KEY | 2, KEY | 2

static const char *const MUSE_CHARM_KEYS_LOWER[] = {
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    " ", "a", "s", "d", "f", "g", "h", "j", "k", "l", " ", "\n",
    "ABC", "z", "x", "c", "v", "b", "n", "m", LV_SYMBOL_BACKSPACE, "\n",
    " ", "1#", ",", " ", ".", LV_SYMBOL_OK, " ", "",
};

static const char *const MUSE_CHARM_KEYS_UPPER[] = {
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    " ", "A", "S", "D", "F", "G", "H", "J", "K", "L", " ", "\n",
    "abc", "Z", "X", "C", "V", "B", "N", "M", LV_SYMBOL_BACKSPACE, "\n",
    " ", "1#", ",", " ", ".", LV_SYMBOL_OK, " ", "",
};

static const lv_buttonmatrix_ctrl_t MUSE_CHARM_KEYS_LETTERS_CTRL[] = {
    KEY_ROW_10,
    KEY_INSET, KEY_ROW_7, KEY | 2, KEY | 2, KEY_INSET,
    KEY_CONTROL | 3, KEY_ROW_7, KEY_BACKSPACE | 3,
    KEY_INSET, KEY_CONTROL | 3, KEY | 2, KEY | 8, KEY | 2, KEY_CONTROL | 3, KEY_INSET,
};

static const char *const MUSE_CHARM_KEYS_SYMBOLS[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "!", "@", "#", "$", "%", "^", "&", "*", "(", ")", "\n",
    "-", "_", "=", "+", "[", "]", "{", "}", ";", ":", "\n",
    "'", "\"", "\\", "|", "/", "?", "<", ">", "`", "~", "\n",
    " ", "abc", ",", " ", ".", LV_SYMBOL_BACKSPACE, LV_SYMBOL_OK, " ", "",
};

static const lv_buttonmatrix_ctrl_t MUSE_CHARM_KEYS_SYMBOLS_CTRL[] = {
    KEY_ROW_10,
    KEY_ROW_10,
    KEY_ROW_10,
    KEY_ROW_10,
    KEY_INSET, KEY_CONTROL | 3, KEY | 2, KEY | 5, KEY | 2, KEY_BACKSPACE | 3, KEY_CONTROL | 3, KEY_INSET,
};
