#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "muse_charm_keys.h"

/* Checks a page's shape and marks the characters it types. */
static void page(const char *const *keys, const lv_buttonmatrix_ctrl_t *ctrl, size_t ctrls, bool typed[128])
{
    size_t key = 0;
    int units = 0, done = 0, backspace = 0;
    for (;; keys++) {
        if (!strcmp(*keys, "\n") || !**keys) {
            assert(units == 20);
            units = 0;
            if (!**keys) {
                break;
            }
            continue;
        }
        assert(key < ctrls);
        units += ctrl[key] & 0xF;
        if (!(ctrl[key] & LV_BUTTONMATRIX_CTRL_HIDDEN) && strlen(*keys) == 1) {
            typed[(unsigned char)**keys] = true;
        }
        done += !strcmp(*keys, LV_SYMBOL_OK);
        backspace += !strcmp(*keys, LV_SYMBOL_BACKSPACE);
        assert(ctrl[key] & LV_BUTTONMATRIX_CTRL_HIDDEN || !(ctrl[key] & LV_BUTTONMATRIX_CTRL_NO_REPEAT) == !strcmp(*keys, LV_SYMBOL_BACKSPACE));
        key++;
    }
    assert(key == ctrls);
    assert(done == 1 && backspace == 1);
}

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

int main(void)
{
    bool typed[128] = { false };
    page(MUSE_CHARM_KEYS_LOWER, MUSE_CHARM_KEYS_LETTERS_CTRL, COUNT(MUSE_CHARM_KEYS_LETTERS_CTRL), typed);
    page(MUSE_CHARM_KEYS_UPPER, MUSE_CHARM_KEYS_LETTERS_CTRL, COUNT(MUSE_CHARM_KEYS_LETTERS_CTRL), typed);
    page(MUSE_CHARM_KEYS_SYMBOLS, MUSE_CHARM_KEYS_SYMBOLS_CTRL, COUNT(MUSE_CHARM_KEYS_SYMBOLS_CTRL), typed);
    for (int c = ' '; c <= '~'; c++) {
        if (!typed[c]) {
            printf("no key types '%c'\n", c);
            return 1;
        }
    }
    return 0;
}
