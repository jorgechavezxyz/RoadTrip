/* The bottom screen: a header with the game, clock and battery; a panel the
 * running game may fill; and the controls of the current screen as buttons
 * that can be touched (a touch holds that button, like pressing it). */
#include "platform_3ds.h"
#include "locale.h"
#include "blocks.h"
#include "launcher.h"
#include "runner.h"
#include "slant.h"
#include <3ds.h>
#include <pspctrl.h>
#include <pspkernel.h>
#include <psppower.h>
#include <psprtc.h>
#include <stdio.h>
#include <math.h>
#include <string.h>

enum { MAX_HINTS = 8, HINT_TEXT = 96 };
typedef struct { Button button; char action[HINT_TEXT]; } Hint;
typedef struct { int x, y, w, h; unsigned bits; } TouchButton;

static const Game *game;
static Hint hints[MAX_HINTS];
static unsigned hint_count;
static bool compact_hints;
static const char *caption;
static BottomPanel panel;
static TouchButton touch[MAX_HINTS * 4];
static unsigned touch_count;
static unsigned touched_bits, pressed_bits;

enum { MAX_ZONES = 128 };
typedef struct { int16_t x, y, w, h; int id; } TouchZone;
static TouchZone zones[MAX_ZONES];
static unsigned zone_count;
static int tapped_zone = -1;

void bottom_touch_zone(int x, int y, int w, int h, int id)
{
    if (zone_count < MAX_ZONES) zones[zone_count++] = (TouchZone){(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h, id};
}

int bottom_touch_tap(void) { return tapped_zone; }

bool bottom_touch_position(int *x, int *y)
{
    if (!(hidKeysHeld() & KEY_TOUCH)) return false;
    touchPosition at;
    hidTouchRead(&at);
    *x = at.px;
    *y = at.py;
    return true;
}

/* the touch stick: the area marked this frame, and the drag in progress */
enum { STICK_REACH = 28 };
static struct { int x, y, w, h; bool set; } stick_area;
static bool stick_active;
static int stick_x0, stick_y0, stick_x, stick_y;

void bottom_touch_stick(int x, int y, int w, int h)
{
    stick_area.x = x;
    stick_area.y = y;
    stick_area.w = w;
    stick_area.h = h;
    stick_area.set = true;
}

bool bottom_touch_stick_read(float *x, float *y)
{
    if (!stick_active) return false;
    float dx = (float)(stick_x - stick_x0) / STICK_REACH, dy = (float)(stick_y - stick_y0) / STICK_REACH;
    float length = dx * dx + dy * dy;
    if (length > 1) {
        float scale = 1 / sqrtf(length);
        dx *= scale;
        dy *= scale;
    }
    *x = dx;
    *y = dy;
    return true;
}
void bottom_screen_pressed_buttons(unsigned psp_bits) { pressed_bits = psp_bits; }
unsigned bottom_touch_held_buttons(void) { return touched_bits; }

void bottom_screen_set_game(const Game *current) { game = current; }

static bool menu_now, menu_last;
void bottom_screen_menu_shown(void) { menu_now = true; }
bool bottom_screen_menu_open(void) { return menu_now || menu_last; }
void bottom_screen_panel(BottomPanel next) { panel = next; }

void bottom_screen_hints(const ControlHint *list, unsigned count)
{
    hint_count = 0;
    compact_hints = false;
    for (unsigned i = 0; i < count && hint_count < MAX_HINTS; ++i) {
        hints[hint_count].button = list[i].button;
        snprintf(hints[hint_count].action, HINT_TEXT, "%s", list[i].action);
        ++hint_count;
    }
}

void bottom_screen_compact_hints(const ControlHint *list, unsigned count)
{
    bottom_screen_hints(list, count);
    compact_hints = true;
}

void bottom_screen_caption(const char *text) { caption = text; }

static unsigned button_bits(Button button)
{
    switch (button) {
    case BUTTON_CONFIRM: return PSP_CTRL_CROSS;
    case BUTTON_BACK: return PSP_CTRL_CIRCLE;
    case BUTTON_SQUARE: return PSP_CTRL_SQUARE;
    case BUTTON_TRIANGLE: return PSP_CTRL_TRIANGLE;
    case BUTTON_START: return PSP_CTRL_START;
    case BUTTON_SELECT: return PSP_CTRL_SELECT;
    case BUTTON_L: return PSP_CTRL_LTRIGGER;
    case BUTTON_R: return PSP_CTRL_RTRIGGER;
    case BUTTON_DPAD_LEFT: return PSP_CTRL_LEFT;
    case BUTTON_DPAD_RIGHT: return PSP_CTRL_RIGHT;
    case BUTTON_DPAD_UP: return PSP_CTRL_UP;
    case BUTTON_DPAD_DOWN: return PSP_CTRL_DOWN;
    default: return 0; /* a direction to move in: use the pads */
    }
}

unsigned bottom_screen_touch_buttons(void)
{
    /* The button under the stylus when it lands is held until it lifts, so
     * a screen that changes under a held touch can't press something else. */
    tapped_zone = -1;
    if (!(hidKeysHeld() & KEY_TOUCH)) {
        stick_active = false;
        return touched_bits = 0;
    }
    touchPosition at;
    hidTouchRead(&at);
    if (!(hidKeysDown() & KEY_TOUCH)) {
        if (stick_active) {
            stick_x = at.px;
            stick_y = at.py;
        }
        return touched_bits;
    }
    touched_bits = 0;
    stick_active = false;
    for (unsigned i = 0; i < touch_count; ++i) {
        const TouchButton *b = &touch[i];
        if (at.px >= b->x && at.px < b->x + b->w && at.py >= b->y && at.py < b->y + b->h) {
            touched_bits = b->bits;
            return touched_bits;
        }
    }
    for (unsigned i = 0; i < zone_count; ++i) {
        const TouchZone *z = &zones[i];
        if (at.px >= z->x && at.px < z->x + z->w && at.py >= z->y && at.py < z->y + z->h) {
            tapped_zone = z->id;
            return 0;
        }
    }
    if (stick_area.set && at.px >= stick_area.x && at.px < stick_area.x + stick_area.w &&
        at.py >= stick_area.y && at.py < stick_area.y + stick_area.h) {
        stick_active = true;
        stick_x0 = stick_x = at.px;
        stick_y0 = stick_y = at.py;
    }
    return 0;
}

void bottom_box(int x, int y, int w, int h)
{
    rect(x + 1, y, w - 2, h, UI_BORDER);
    rect(x, y + 1, w, h - 2, UI_BORDER);
    rect(x + 1, y + 1, w - 2, h - 2, UI_CARD);
}

/* Up to `lines` lines of text wrapped to `width`; returns the lines used. */
static int wrap(int x, int y, int width, int lines, Color color, const char *text)
{
    int localized = locale_wrapped(x, y, width, lines, color, text);
    if (localized >= 0) return localized;
    int used = 0;
    char line[96];
    while (*text && used < lines) {
        size_t fit = 0, last_space = 0;
        while (text[fit] && fit < sizeof(line) - 1) {
            memcpy(line, text, fit + 1);
            line[fit + 1] = 0;
            if (label_width(1, line) > width) break;
            if (text[fit] == ' ') last_space = fit;
            ++fit;
        }
        if (text[fit] && last_space) fit = last_space;
        if (!fit) fit = 1;
        memcpy(line, text, fit);
        line[fit] = 0;
        label(x, y + used * 12, 1, color, line);
        text += fit;
        while (*text == ' ') ++text;
        ++used;
    }
    return used;
}

/* The name the launcher shows for the running game. */
static const char *display_name(void)
{
    if (!game) return "Roadtrip";
    if (game == &coil_game) return "Slither";
    if (game == &mote_game) return "Agar";
    if (game == &tank_game) return "Diep";
    if (game == &blocks_game) return "Blockburst";
    if (game == &runner_game) return "Voidrun";
    if (game == &slant_game) return "Slant";
    if (game == &board_game) return board_title_name(board_current_title());
    if (game == &card_game) return card_title_name(card_current_title());
    return game->name;
}

static void draw_header(void)
{
    rect(0, 0, BOTTOM_W, 22, RGB(13, 17, 22));
    rect(0, 22, BOTTOM_W, 1, UI_BORDER);
    rect(0, 0, 3, 22, UI_ACCENT);
    char text[32] = "";
    ScePspDateTime now;
    if (sceRtcGetCurrentClockLocalTime(&now) >= 0)
        snprintf(text, sizeof(text), "%02u:%02u", (unsigned)now.hour, (unsigned)now.minute);
    int x = BOTTOM_W - 10 - label_width(1, text);
    label(x, 7, 1, UI_MUTED, text);
    int battery = scePowerGetBatteryLifePercent();
    if (battery >= 0) {
        /* a small cell, filled to the charge */
        x -= 30;
        outline(x, 7, 18, 9, UI_MUTED);
        rect(x + 18, 9, 2, 5, UI_MUTED);
        int fill = battery * 14 / 100;
        if (fill > 0) rect(x + 2, 9, fill, 5, battery <= 5 ? RGB(240, 96, 96) : UI_ACCENT);
    }
    ui_label_fit(10, 7, x - 18, caption ? UI_TEXT : UI_ACCENT, caption ? caption : display_name());
}

static void draw_default_panel(int top, int bottom)
{
    int y = top + 8;
    if (game) {
        ui_center(BOTTOM_W / 2, y, 2, UI_TEXT, display_name());
        y += 26;
        wrap(20, y, BOTTOM_W - 40, (bottom - y) / 12, UI_MUTED, launcher_blurb(game));
    } else {
        ui_center(BOTTOM_W / 2, y + 4, 3, UI_TEXT, "Roadtrip");
        ui_center(BOTTOM_W / 2, y + 40, 1, UI_MUTED, "22 games for the road");
        ui_center(BOTTOM_W / 2, bottom - 18, 1, UI_MUTED, "Touch a button below, or use the controls.");
    }
}

enum { HINT_GAP = 4, HINT_BUTTON_H = 30, HINTS_PER_ROW = 3 };

/* A key with rounded corners standing on a 2px shadow; pressed, it sits on
 * the shadow and lights up. */
static void raised_button(int x, int y, int w, int h, bool pressed)
{
    const Color shadow = RGB(8, 10, 13), edge = pressed ? UI_ACCENT : RGB(70, 80, 96);
    const Color top = pressed ? UI_FOCUS : RGB(48, 56, 68), body = pressed ? UI_FOCUS : RGB(36, 42, 52);
    if (!pressed) {
        rect(x + 2, y + h - 2, w - 4, 2, shadow);
        rect(x + 1, y + h - 3, w - 2, 1, shadow);
        h -= 2;
    } else {
        y += 2;
        h -= 2;
    }
    rect(x + 2, y, w - 4, h, edge);
    rect(x + 1, y + 1, w - 2, h - 2, edge);
    rect(x, y + 2, w, h - 4, edge);
    rect(x + 2, y + 1, w - 4, h - 2, body);
    rect(x + 1, y + 2, w - 2, h - 4, body);
    rect(x + 2, y + 1, w - 4, (h - 2) / 2, top);
    if (!pressed) rect(x + 3, y + 1, w - 6, 1, RGB(92, 104, 122)); /* a catch of light on the top edge */
}

static unsigned hint_columns(void) { return compact_hints ? 4 : HINTS_PER_ROW; }

static int hint_rows(unsigned count)
{
    unsigned columns = hint_columns();
    return (int)((count + columns - 1) / columns);
}

/* A small arrow centred on (cx, cy), pointing along a D-pad bit. */
static void arrow(int cx, int cy, unsigned direction, Color color)
{
    for (int i = 0; i < 5; ++i) {
        int span = 2 * i + 1;
        if (direction == PSP_CTRL_LEFT) rect(cx - 2 + i, cy - i, 1, span, color);
        else if (direction == PSP_CTRL_RIGHT) rect(cx + 2 - i, cy - i, 1, span, color);
        else if (direction == PSP_CTRL_UP) rect(cx - i, cy - 2 + i, span, 1, color);
        else rect(cx - i, cy + 2 - i, span, 1, color);
    }
}

/* The D-pad directions a hint stands for, as arrow keys that can be touched. */
static unsigned hint_arrows(Button button, unsigned *keys)
{
    switch (button) {
    case BUTTON_DPAD_HORIZONTAL: keys[0] = PSP_CTRL_LEFT; keys[1] = PSP_CTRL_RIGHT; return 2;
    case BUTTON_DPAD_VERTICAL: keys[0] = PSP_CTRL_UP; keys[1] = PSP_CTRL_DOWN; return 2;
    case BUTTON_DPAD:
        keys[0] = PSP_CTRL_LEFT; keys[1] = PSP_CTRL_UP; keys[2] = PSP_CTRL_DOWN; keys[3] = PSP_CTRL_RIGHT;
        return 4;
    default: return 0;
    }
}

static void add_touch(int x, int y, int w, int h, unsigned bits)
{
    if (touch_count < sizeof(touch) / sizeof(touch[0])) touch[touch_count++] = (TouchButton){x, y, w, h, bits};
}

/* The controls as rows of up to three buttons along the bottom. A D-pad
 * hint becomes arrow keys; a stick or steering hint stays a plain chip.
 * Returns the top of the area they take. */
static int draw_hints(void)
{
    touch_count = 0;
    unsigned count = hint_count;
    if (!count) return BOTTOM_H;
    enum { GAP = HINT_GAP, BUTTON_H = HINT_BUTTON_H };
    unsigned per_row = hint_columns();
    unsigned rows = (unsigned)hint_rows(count);
    int top = BOTTOM_H - (int)rows * (BUTTON_H + GAP) - GAP;
    rect(0, top - 1, BOTTOM_W, 1, UI_BORDER);
    for (unsigned i = 0; i < count; ++i) {
        unsigned row = i / per_row, in_row = row + 1 < rows ? per_row : count - row * per_row;
        int w = (BOTTOM_W - GAP * ((int)in_row + 1)) / (int)in_row;
        int x = GAP + (int)(i % per_row) * (w + GAP), y = top + GAP + (int)row * (BUTTON_H + GAP);
        unsigned keys[4], key_count = hint_arrows(hints[i].button, keys);
        if (key_count) {
            const char *text = hints[i].action;
            int key_w = key_count == 4 ? (w < 120 && *text ? 16 : 22) : 26;
            int keys_w = (int)key_count * (key_w + 2) - 2;
            int room = w - keys_w - 10;
            int localized = locale_layout(text, NULL, NULL);
            int text_w = localized >= 0 ? (localized + 15) / 16 : label_width(1, text);
            bool stacked = text_w > room;
            if (stacked) {
                key_w = (w - 8) / (int)key_count - 2;
                if (key_w > 30) key_w = 30;
                keys_w = (int)key_count * (key_w + 2) - 2;
            }
            int key_h = stacked ? 17 : BUTTON_H;
            int label_gap = text_w > 0 ? 6 : 0;
            int left = x + (w - keys_w - (stacked ? 0 : label_gap + text_w)) / 2;
            for (unsigned k = 0; k < key_count; ++k) {
                int kx = left + (int)k * (key_w + 2);
                bool lit = ((touched_bits | pressed_bits) & keys[k]) != 0;
                add_touch(kx, y, key_w, key_h, keys[k]);
                raised_button(kx, y, key_w, key_h, lit);
                arrow(kx + key_w / 2, y + (lit ? 2 : 0) + (key_h - 2) / 2, keys[k], lit ? UI_ACCENT : UI_TEXT);
            }
            if (stacked)
                ui_center_fit(x + w / 2, y + 19, w - 8, UI_TEXT, text);
            else
                ui_label_fit(left + keys_w + label_gap, y + (BUTTON_H - 2 - 8) / 2, text_w, UI_MUTED, text);
            continue;
        }
        unsigned bits = button_bits(hints[i].button);
        /* lit while touched, or while the real button is held */
        bool lit = bits && ((touched_bits | pressed_bits) & bits) == bits;
        if (bits) {
            add_touch(x, y, w, BUTTON_H, bits);
            raised_button(x, y, w, BUTTON_H, lit);
            if (lit) y += 2; /* the face sinks onto its shadow */
        } else {
            /* steering: a flat, sunken chip; the panel above may take a drag */
            rect(x + 1, y + 2, w - 2, BUTTON_H - 3, RGB(15, 18, 23));
            rect(x + 1, y + 2, w - 2, 1, RGB(9, 11, 14));
        }
        int icon_w = button_width(hints[i].button);
        const char *text = hints[i].action;
        if (compact_hints) {
            button_icon(x + (w - icon_w) / 2, y + 1, hints[i].button, UI_TEXT);
            ui_center_fit(x + w / 2, y + 16, w - 8, UI_TEXT, text);
            continue;
        }
        int room = w - icon_w - 13;
        int text_w = label_width(1, text);
        if (text_w > room) text_w = room;
        int left = x + (w - icon_w - 5 - text_w) / 2;
        if (left < x + 4) left = x + 4;
        int icon_y = y + (BUTTON_H - 2 - 14) / 2;
        button_icon(left, icon_y, hints[i].button, UI_TEXT);
        ui_label_fit(left + icon_w + 5, icon_y + 3, text_w, bits ? UI_TEXT : UI_MUTED, text);
    }
    return top;
}

/* While the stylus steers: a ring where it landed and a knob where it is. */
static void draw_stick(void)
{
    if (!stick_active) return;
    float dx, dy;
    bottom_touch_stick_read(&dx, &dy);
    light_disk(stick_x0, stick_y0, STICK_REACH, RGB(26, 44, 42));
    light_disk(stick_x0 + (int)(dx * STICK_REACH), stick_y0 + (int)(dy * STICK_REACH), 10, RGB(80, 140, 120));
}

void bottom_screen_draw(void)
{
    static int last_rows;
    bottom_begin();
    rect(0, 0, BOTTOM_W, BOTTOM_H, UI_BG);
    /* A panel may add the hints itself, so size it by this frame's hints or
     * else the last frame's. The header and buttons are drawn over it. */
    int rows = hint_count ? hint_rows(hint_count) : last_rows;
    int panel_bottom = BOTTOM_H - (rows ? rows * (HINT_BUTTON_H + HINT_GAP) + HINT_GAP : 0) - 4;
    zone_count = 0;
    stick_area.set = false;
    if (panel) panel(BOTTOM_PANEL_TOP, panel_bottom);
    else draw_default_panel(BOTTOM_PANEL_TOP, panel_bottom);
    /* An in-progress drag belongs to its gameplay panel. Close it as
     * soon as that panel stops offering a stick. */
    if (!stick_area.set) stick_active = false;
    draw_translate(0, 0);
    last_rows = hint_rows(hint_count);
    if (hint_count) rect(0, panel_bottom + 3, BOTTOM_W, BOTTOM_H - panel_bottom - 3, UI_BG);
    draw_stick();
    draw_hints();
    draw_header();
    bottom_end();
    /* the screen in front sets these again for the next frame */
    hint_count = 0;
    compact_hints = false;
    caption = NULL;
    panel = NULL;
    menu_last = menu_now;
    menu_now = false;
}
