/* A calculator. Works as a phone's does: x and / before + and -, and a share of the first number for "100 + 10 %".
 * A page to its right works out the tip on the number shown. */
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.8\",\"name\":\"calculator\",\"title\":\"Calculator\",\"icon\":\"calculator\",\"color\":\"indigo\","
                "\"description\":\"Quick sums, and tips to split.\"}");

enum { DIGITS = 12, COLUMNS = 4 };

/* The keys, row by row: C is AC, ~ changes the sign and < deletes. */
static const char KEYS[] = "C~%/"
                           "789*"
                           "456-"
                           "123+"
                           "0.<=";
enum { KEY_COUNT = sizeof(KEYS) - 1 };

/* A number and the operator after it, waiting for the next number. op 0: none. */
typedef struct {
    double left;
    char op;
} term_t;

typedef struct {
    double value;         /* the number shown */
    term_t sum, product;  /* 2 + 3 x: both wait */
} calc_t;

typedef struct {
    int32_t version, unused;   /* no gap, for charm_save() */
    double value;
} state_t;

static calc_t now, before;   /* before: as it was when the lit operator was pressed */
static char typed[DIGITS + 3] = "0";   /* the number shown, as its digits: "-1234.5" */
static int typing;          /* the next digit goes on with it */
static char lit;            /* the operator just pressed */
static state_t saved = {.version = 1};
static int load_op, save_op, number;
static charm_action_t keys[KEY_COUNT];
static int colon;           /* over a minus, it makes the divide sign no app font has */

/* The tips: a row for each rate, under the columns' names. */
static const int RATES[] = {10, 15, 18, 20};
enum { ROWS = 1 + sizeof(RATES) / sizeof(RATES[0]) };
enum { RATE, TIP, TOTAL, EACH, TIP_COLUMNS };
enum { MAX_BILL = 8000, MAX_PEOPLE = 20 };   /* the columns have room for 9,999.99 */
static int tips;            /* this page shows, not the keys */
static int cells[ROWS][TIP_COLUMNS], heading, party, people = 1;
static charm_action_t fewer, more;

/* ---- Numbers as text ---- */

static int length(const char *s)
{
    int n = 0;
    while (s[n]) n++;
    return n;
}

static int has_point(void)
{
    for (const char *s = typed; *s; s++) {
        if (*s == '.') return 1;
    }
    return 0;
}

static double typed_value(void)
{
    double digits = 0, scale = 1;
    int point = 0;
    for (const char *s = typed; *s; s++) {
        if (*s == '.') point = 1;
        if (*s < '0' || *s > '9') continue;
        digits = digits * 10 + (*s - '0');
        if (point) scale *= 10;
    }
    return (typed[0] == '-' ? -digits : digits) / scale;
}

/* Rounds value into typed. 0: it has more digits than fit, or isn't a number. */
static int type_value(double value)
{
    double size = value < 0 ? -value : value, scale = 1, limit = 1e12;
    if (!(size < limit)) return 0;
    int decimals = 0;
    while (decimals < DIGITS - 1 && size * scale * 10 < limit) scale *= 10, decimals++;
    int64_t digits = (int64_t)(size * scale + 0.5);
    if (!decimals && digits >= (int64_t)limit) return 0;
    for (; decimals && digits % 10 == 0; decimals--) digits /= 10;
    char reversed[DIGITS + 3], *r = reversed, *s = typed;
    for (int i = 0; digits || i <= decimals; i++, digits /= 10) {
        if (i && i == decimals) *r++ = '.';
        *r++ = (char)('0' + digits % 10);
    }
    if (value < 0 && !(r == reversed + 1 && *reversed == '0')) *s++ = '-';
    while (r > reversed) *s++ = *--r;
    *s = 0;
    return 1;
}

/* typed, with its thousands apart. */
static void show_typed(void)
{
    char text[sizeof(typed) + DIGITS / 3], *t = text;
    int whole = 0;
    for (const char *s = typed; *s && *s != '.'; s++) whole += *s != '-';
    for (const char *s = typed; *s; s++) {
        *t++ = *s;
        if (*s != '-' && --whole > 0 && whole % 3 == 0) *t++ = ',';
    }
    *t = 0;
    ui_set_text(number, P_TEXT, text);
}

/* ---- The keys ---- */

static void paint_operator(int i, int on)
{
    int color = on ? MUSE_CHARM_ON_PRIMARY : MUSE_CHARM_PRIMARY;
    ui_set(keys[i].button, P_BG_COLOR, on ? MUSE_CHARM_PRIMARY : MUSE_CHARM_PRIMARY_CONTAINER);
    ui_set(keys[i].label, P_TEXT_COLOR, color);
    if (KEYS[i] == '/') ui_set(colon, P_TEXT_COLOR, color);
}

static void light(char op)
{
    for (int i = COLUMNS - 1; i < KEY_COUNT - 1; i += COLUMNS) {
        if ((KEYS[i] == op) != (KEYS[i] == lit)) paint_operator(i, KEYS[i] == op);
    }
    lit = op;
}

static void clear(void)
{
    now = (calc_t){0};
    typed[0] = '0';
    typed[1] = 0;
    typing = 0;
}

static void show_value(void)
{
    typing = 0;
    if (type_value(now.value)) {
        show_typed();
    } else {
        clear();
        light(0);
        ui_set_text(number, P_TEXT, "Error");
    }
}

/* Works out what waits for the number shown. Dividing by zero gives no number to show. */
static void finish(term_t *term)
{
    double left = term->left;
    if (term->op == '+') now.value = left + now.value;
    else if (term->op == '-') now.value = left - now.value;
    else if (term->op == '*') now.value = left * now.value;
    else if (term->op == '/') now.value = left / now.value;
    term->op = 0;
}

static void operator(char op)
{
    if (lit) now = before;   /* another one instead */
    else before = now;
    finish(&now.product);
    if (op == '+' || op == '-') finish(&now.sum);
    *(op == '+' || op == '-' ? &now.sum : &now.product) = (term_t){now.value, op};
    light(op);
    show_value();
}

/* Forgets an operator with no number after it. */
static void drop_operator(void)
{
    if (!lit) return;
    now = before;
    light(0);
    show_value();
}

static void equals(void)
{
    drop_operator();
    finish(&now.product);
    finish(&now.sum);
    show_value();
}

static void percent(void)
{
    light(0);
    now.value *= (now.sum.op && !now.product.op ? now.sum.left : 1) / 100;
    show_value();
}

static void type(char c)
{
    if (!typing) typed[0] = '0', typed[1] = 0;
    typing = 1;
    light(0);
    int end = length(typed), digits = end - has_point() - (typed[0] == '-');
    if (c == '.' ? has_point() : digits == DIGITS) return;
    if (c != '.' && digits == 1 && typed[end - 1] == '0') end--;   /* a digit takes a lone 0's place */
    typed[end] = c;
    typed[end + 1] = 0;
}

static void change_sign(void)
{
    light(0);
    int end = length(typed), minus = typed[0] == '-';
    if (minus) {
        for (int i = 0; i < end; i++) typed[i] = typed[i + 1];
    } else {
        for (int i = end; i >= 0; i--) typed[i + 1] = typed[i];
        typed[0] = '-';
    }
    if (!now.value) typing = 1;   /* the minus can come first */
    now.value = -now.value;
    show_typed();
}

static void delete(void)
{
    if (lit) {
        drop_operator();
        return;
    }
    typing = 1;
    int end = length(typed) - 1;
    typed[end] = 0;
    if (!end || typed[end - 1] == '-') typed[0] = '0', typed[1] = 0;
}

static void press(char key)
{
    switch (key) {
    case 'C':
        clear();
        light(0);
        show_typed();
        break;
    case '~': change_sign(); break;
    case '%': percent(); break;
    case '=': equals(); break;
    case '/':
    case '*':
    case '-':
    case '+': operator(key); break;
    default:
        if (key == '<') delete();
        else type(key);
        if (!typing) break;   /* it took an operator back */
        now.value = typed_value();
        show_typed();
    }
}

/* ---- The pages ---- */

static charm_action_t make_key(int i)
{
    char key = KEYS[i], digit[] = {key, 0};
    int column = i % COLUMNS, icon = 1;
    const char *text = digit;
    switch (key) {
    case '/':
    case '-': text = MUSE_CHARM_ICON_REMOVE; break;
    case '*': text = MUSE_CHARM_ICON_CLOSE; break;
    case '+': text = MUSE_CHARM_ICON_ADD; break;
    case '<': text = MUSE_CHARM_ICON_BACKSPACE; break;
    case 'C': text = "AC"; icon = 0; break;
    case '~': text = "+/-"; icon = 0; break;
    default: icon = 0;
    }
    charm_action_t a = charm_action(56 * column - 84, 40 * (i / COLUMNS) - 68, 56, key == '=');
    ui_set(a.button, P_HEIGHT, charm_px(40));
    ui_set(a.button, P_BORDER_WIDTH, charm_px(2));   /* the gap between two keys takes touches too */
    ui_set(a.button, P_BORDER_COLOR, MUSE_CHARM_BACKGROUND);
    ui_set(a.label, P_TEXT_FONT, icon ? FONT_ICON : text == digit ? FONT_HEADLINE : FONT_BODY);
    if (i < COLUMNS - 1) ui_set(a.label, P_TEXT_COLOR, MUSE_CHARM_PRIMARY);
    ui_set_text(a.label, P_TEXT, text);
    if (key == '/') {
        colon = charm_label(a.button, FONT_HEADLINE, 0);
        ui_set_text(colon, P_TEXT, ":");
    }
    return a;
}

static void show_keys(void)
{
    tips = 0;
    ui_clean(UI_ROOT);
    number = charm_label(UI_ROOT, FONT_HEADLINE, -102);
    ui_set(number, P_WIDTH, charm_px(200));
    ui_set(number, P_TEXT_ALIGN, TEXT_ALIGN_RIGHT);
    ui_set(number, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    for (int i = 0; i < KEY_COUNT; i++) keys[i] = make_key(i);
    for (int i = COLUMNS - 1; i < KEY_COUNT - 1; i += COLUMNS) paint_operator(i, KEYS[i] == lit);
    charm_page_dots(UI_ROOT, 2, 0);
    show_typed();
}

/* "1,234.50" of cents, under 10,000. */
static const char *money(int cents)
{
    static char text[9];
    char *s = text;
    for (int place = 100000; place; place /= 10) {
        if (s > text || cents >= place || place <= 100) *s++ = (char)('0' + cents / place % 10);
        if (s > text && place == 100000) *s++ = ',';
        if (place == 100) *s++ = '.';
    }
    *s = 0;
    return text;
}

static void draw_tips(void)
{
    int known = now.value > 0 && now.value <= MAX_BILL, bill = known ? (int)(now.value * 100 + 0.5) : 0;
    int last = people > 1 ? EACH : TOTAL, step = people > 1 ? 67 : 90;
    for (int row = 0; row < ROWS; row++) {
        int tip = row ? (bill * RATES[row - 1] + 50) / 100 : 0, total = bill + tip;
        int cents[] = {0, tip, total, (total + people - 1) / people};   /* each rounds up: together they cover it */
        for (int column = TIP; column < TIP_COLUMNS; column++) {
            ui_set(cells[row][column], P_HIDDEN, column > last);
            ui_align(cells[row][column], ALIGN_CENTER, charm_px(80 - step * (last - column)), charm_px(28 * row - 78));
            if (row) ui_set_text(cells[row][column], P_TEXT, known ? money(cents[column]) : "-");
        }
    }
    char text[24];
    charm_add_text(charm_add_text(text, "Tip on "), money(bill));
    ui_set_text(heading, P_TEXT, known ? text : now.value > 0 ? "Up to 8,000 only" : "Type the bill first");
    charm_add_text(charm_add_number(text, people), people > 1 ? " people" : " person");
    ui_set_text(party, P_TEXT, text);
    charm_enable(fewer, people > 1);
    charm_enable(more, people < MAX_PEOPLE);
}

static void show_tips(void)
{
    static const char *const NAMES[] = {"", "Tip", "Total", "Each"};
    tips = 1;
    ui_clean(UI_ROOT);
    heading = charm_label(UI_ROOT, FONT_BODY, -103);
    for (int row = 0; row < ROWS; row++) {
        for (int column = RATE; column < TIP_COLUMNS; column++) {
            int cell = cells[row][column] = charm_label(UI_ROOT, FONT_BODY, 0);
            ui_set(cell, P_WIDTH, charm_px(68));
            ui_set(cell, P_TEXT_LETTER_SPACE, 0);   /* the largest numbers just fit */
            ui_set(cell, P_TEXT_ALIGN, column == RATE ? TEXT_ALIGN_LEFT : TEXT_ALIGN_RIGHT);
            ui_set(cell, P_TEXT_COLOR, !row ? MUSE_CHARM_ON_SURFACE_VARIANT : column == RATE ? MUSE_CHARM_PRIMARY : MUSE_CHARM_ON_SURFACE);
            ui_set_text(cell, P_TEXT, NAMES[row ? 0 : column]);
        }
        if (!row) continue;
        char rate[4] = {0};
        *charm_two_digits(rate, RATES[row - 1]) = '%';
        ui_set_text(cells[row][RATE], P_TEXT, rate);
        ui_align(cells[row][RATE], ALIGN_CENTER, charm_px(-80), charm_px(28 * row - 78));
    }
    fewer = charm_icon_action(-80, 80, 48, 0);
    more = charm_icon_action(80, 80, 48, 0);
    ui_set_text(fewer.label, P_TEXT, MUSE_CHARM_ICON_REMOVE);
    ui_set_text(more.label, P_TEXT, MUSE_CHARM_ICON_ADD);
    party = charm_label(UI_ROOT, FONT_BODY, 80);
    charm_page_dots(UI_ROOT, 2, 1);
    draw_tips();
}

/* ---- The app ---- */

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    show_keys();
    load_op = state_local_load(&saved, sizeof(saved));
    if (load_op < 0) load_op = 0;
}

static void save(void)
{
    state_t state = {.version = 1, .value = now.value};
    if (!load_op) charm_save(&save_op, &saved, &state, sizeof state);
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    save();
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    charm_saved(&save_op, type, a, b);
    int button = charm_button_up(type, a, b), tapped = charm_tap(type, a, b);
    if (type == EV_DONE && a == load_op) {
        load_op = 0;
        if (b != sizeof(saved) || saved.version != 1) saved = (state_t){.version = 1};
        now.value = saved.value;
        show_value();
    } else if (charm_back(type, a, button)) {
        if (tips) show_keys();
        else sys_exit();
    } else if (load_op) return;
    else if (type == EV_SCREEN) {
        if (a != 1) save();
    } else if (tips) {
        if (!tapped) return;
        int next = people + (tapped == more.button) - (tapped == fewer.button);
        if (next < 1 || next > MAX_PEOPLE) return;   /* a second quick tap, from before the button was greyed */
        people = next;
        draw_tips();
    } else if (button == BUTTON_PRIMARY) press('=');
    else if (type == EV_GESTURE && a == GESTURE_LEFT) show_tips();
    else if (tapped) {
        for (int i = 0; i < KEY_COUNT; i++) {
            if (keys[i].button == tapped) press(KEYS[i]);
        }
    }
}
