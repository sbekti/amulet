/* A calculator. Works as a phone's does: x and / before + and -, and a share of the first number for "100 + 10 %". */
#include "../../esp32/components/muse_apps/sdk/charm.h"

GADGET_MANIFEST("{\"api\":\"1.8\",\"name\":\"calculator\",\"title\":\"Calculator\",\"icon\":\"calculator\",\"color\":\"indigo\","
                "\"description\":\"Quick sums on your charm.\"}");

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
    int32_t version;
    double value;
} state_t;

static calc_t now, before;   /* before: as it was when the lit operator was pressed */
static char typed[DIGITS + 3] = "0";   /* the number shown, as its digits: "-1234.5" */
static int typing;          /* the next digit goes on with it */
static char lit;            /* the operator just pressed */
static state_t saved;
static int load_op, number;
static charm_action_t keys[KEY_COUNT];
static int colon;           /* over a minus, it makes the divide sign no app font has */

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

/* ---- The app ---- */

static charm_action_t make_key(int i)
{
    char key = KEYS[i], digit[] = {key, 0};
    int column = i % COLUMNS, icon = 1;
    const char *text = digit;
    switch (key) {
    case '/':
    case '-': text = CHARM_ICON_REMOVE; break;
    case '*': text = CHARM_ICON_CLOSE; break;
    case '+': text = CHARM_ICON_ADD; break;
    case '<': text = CHARM_ICON_BACKSPACE; break;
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

GADGET_EXPORT(on_start) void on_start(void)
{
    ui_set(UI_ROOT, P_BG_COLOR, MUSE_CHARM_BACKGROUND);
    number = charm_label(UI_ROOT, FONT_HEADLINE, -102);
    ui_set(number, P_WIDTH, charm_px(200));
    ui_set(number, P_TEXT_ALIGN, TEXT_ALIGN_RIGHT);
    ui_set(number, P_TEXT_COLOR, MUSE_CHARM_ON_SURFACE);
    for (int i = 0; i < KEY_COUNT; i++) keys[i] = make_key(i);
    for (int i = COLUMNS - 1; i < KEY_COUNT - 1; i += COLUMNS) paint_operator(i, 0);
    show_typed();
    load_op = state_local_load(&saved, sizeof(saved));
    if (load_op < 0) load_op = 0;
}

GADGET_EXPORT(on_stop) void on_stop(int32_t reason)
{
    (void)reason;
    if (load_op || now.value == saved.value) return;
    saved = (state_t){1, now.value};
    state_local_save(&saved, sizeof(saved));
}

GADGET_EXPORT(on_event) void on_event(int32_t type, int32_t a, int32_t b)
{
    int button = charm_button_up(type, a, b);
    if (type == EV_DONE && a == load_op) {
        load_op = 0;
        if (b != sizeof(saved) || saved.version != 1) saved = (state_t){0};
        now.value = saved.value;
        show_value();
    } else if (button == BUTTON_SECONDARY || (type == EV_GESTURE && a == GESTURE_RIGHT)) sys_exit();
    else if (load_op) return;
    else if (button == BUTTON_PRIMARY) press('=');
    else if (type == EV_UI && b == UI_CLICKED) {
        for (int i = 0; i < KEY_COUNT; i++) {
            if (keys[i].button == a) press(KEYS[i]);
        }
    }
}
