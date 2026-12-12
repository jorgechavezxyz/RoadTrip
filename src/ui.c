/* Platform-free UI built on the drawing primitives: button prompts, control
 * guides, tabs, panels and the in-game menu. Shared by every back end. */
#include "arcade.h"
#include "celebrate.h"
#include "locale.h"
#include "ui_backend.h"
#ifdef __3DS__
#include "platform_3ds.h"
#endif
#include <stdio.h>
#include <string.h>

/* Only the mask sizes and ids are used here; the coverage is drawn by the back end. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-const-variable"
#include "ui_icon_data.h"
#pragma GCC diagnostic pop

/* ---- Button prompt icons ----
 * Each icon is a stack of antialiased masks from ui_icon_data.h (made by
 * tools/make_ui_icons.swift), tinted here: a dark disc with a rim and a
 * coloured symbol for the face buttons, and likewise for the rest. */

#define ICON(large, name) ((large) ? ICON_L_##name : ICON_S_##name)

static const Color icon_rim = RGB(104, 114, 130), icon_fill = RGB(32, 37, 46), icon_ink = RGB(232, 236, 242);

static int button_width_sized(Button button, bool large)
{
    if (button == BUTTON_START) return ui_icon_masks[ICON_S_PILL_RIM].width;
    if (button == BUTTON_SELECT) return plain_label_width(1, "SELECT") + 4;
    if (button == BUTTON_R || button == BUTTON_L) return ui_icon_masks[ICON(large, SHOULDER_RIM)].width;
    int side = ui_icon_masks[ICON(large, FACE_RIM)].width;
    if (button == BUTTON_DIRECTION) return side * 2 + 3;
    return side;
}

int button_width(Button button) { return button_width_sized(button, false); }

/* Draw a button at (x, y), top left; returns its width. */
static int draw_button(int x, int y, Button button, bool large)
{
    static const Color symbols[] = {
        [BUTTON_CONFIRM] = RGB(126, 180, 255), [BUTTON_BACK] = RGB(255, 112, 128),
        [BUTTON_SQUARE] = RGB(240, 152, 214), [BUTTON_TRIANGLE] = RGB(102, 224, 166),
    };
    switch (button) {
    case BUTTON_CONFIRM: case BUTTON_BACK: case BUTTON_SQUARE: case BUTTON_TRIANGLE: {
        unsigned symbol = button == BUTTON_CONFIRM ? ICON(large, CROSS) : button == BUTTON_BACK ? ICON(large, CIRCLE) :
                          button == BUTTON_SQUARE ? ICON(large, SQUARE) : ICON(large, TRIANGLE);
#ifdef __3DS__
        /* The 3DS face buttons carry letters: A where Cross confirms, B for
         * Circle, Y for Square, X for Triangle. A solid disc in the letter's
         * colour on the console, with the letter cut in. */
        (void)symbol;
        (void)symbols;
        {
            static const Color discs[] = {
                [BUTTON_CONFIRM] = RGB(222, 62, 66), [BUTTON_BACK] = RGB(238, 190, 44),
                [BUTTON_SQUARE] = RGB(52, 168, 96), [BUTTON_TRIANGLE] = RGB(62, 124, 232),
            };
            static const Color rims[] = {
                [BUTTON_CONFIRM] = RGB(130, 28, 34), [BUTTON_BACK] = RGB(140, 100, 14),
                [BUTTON_SQUARE] = RGB(22, 92, 50), [BUTTON_TRIANGLE] = RGB(28, 62, 136),
            };
            const char *letter = button == BUTTON_CONFIRM ? "A" : button == BUTTON_BACK ? "B" :
                                 button == BUTTON_SQUARE ? "Y" : "X";
            icon_layer(x, y, ICON(large, FACE_RIM), rims[button]);
            icon_layer(x, y, ICON(large, FACE_FILL), discs[button]);
            int side = ui_icon_masks[ICON(large, FACE_RIM)].width, scale = large ? 2 : 1;
            Color ink = button == BUTTON_BACK ? RGB(58, 40, 6) : RGB(255, 255, 255);
            label_face(UI_FONT_NORMAL, x + (side - plain_label_width(scale, letter) + 1) / 2, y + (large ? 4 : 3), scale, ink, letter);
        }
#else
        icon_layer(x, y, ICON(large, FACE_RIM), icon_rim);
        icon_layer(x, y, ICON(large, FACE_FILL), icon_fill);
        icon_layer(x, y, symbol, symbols[button]);
#endif
        break;
    }
    case BUTTON_START: {
        int w = ui_icon_masks[ICON_S_PILL_RIM].width, h = ui_icon_masks[ICON_S_PILL_RIM].height;
        if (large) y += (ui_icon_masks[ICON_L_FACE_RIM].height - h) / 2;
        icon_layer(x, y, ICON_S_PILL_RIM, icon_rim);
        icon_layer(x, y, ICON_S_PILL_FILL, icon_fill);
        label_face(UI_FONT_NORMAL, x + (w - plain_label_width(1, "START")) / 2, y + 3, 1, icon_ink, "START");
        return w;
    }
    case BUTTON_SELECT: {
        /* a pill like START's, drawn to fit the longer word */
        int w = plain_label_width(1, "SELECT") + 4, h = ui_icon_masks[ICON_S_PILL_RIM].height;
        if (large) y += (ui_icon_masks[ICON_L_FACE_RIM].height - h) / 2;
        rect(x + 2, y, w - 4, h, icon_rim);
        rect(x, y + 2, w, h - 4, icon_rim);
        rect(x + 1, y + 1, w - 2, h - 2, icon_rim);
        rect(x + 2, y + 1, w - 4, h - 2, icon_fill);
        rect(x + 1, y + 2, w - 2, h - 4, icon_fill);
        label_face(UI_FONT_NORMAL, x + 2, y + 3, 1, icon_ink, "SELECT");
        return w;
    }
    case BUTTON_L: case BUTTON_R:
        icon_layer(x, y, ICON(large, SHOULDER_RIM), icon_rim);
        icon_layer(x, y, ICON(large, SHOULDER_FILL), icon_fill);
        icon_layer(x, y, button == BUTTON_L ? ICON(large, LETTER_L) : ICON(large, LETTER_R), icon_ink);
        break;
    case BUTTON_STICK:
        icon_layer(x, y, ICON(large, STICK), RGB(58, 66, 78));
        icon_layer(x, y, ICON(large, STICK_CAP), RGB(178, 186, 200));
        break;
    case BUTTON_DIRECTION: {
        int side = draw_button(x, y, BUTTON_STICK, large);
        draw_button(x + side + 3, y, BUTTON_DPAD, large);
        break;
    }
    default: {
        /* the d-pad, with the arms in use lit */
        static const unsigned arms[] = {1, 2, 4, 8, 3, 12};
        unsigned lit = button >= BUTTON_DPAD_LEFT ? arms[button - BUTTON_DPAD_LEFT] : 0;
        icon_layer(x, y, ICON(large, DPAD), lit ? RGB(84, 94, 110) : RGB(196, 203, 214));
        for (unsigned i = 0; i < 4; ++i)
            if (lit & (1u << i)) icon_layer(x, y, ICON(large, ARM_LEFT) + i, icon_ink);
        if (large) icon_layer(x, y, ICON_L_DPAD_MARKS, RGB(30, 34, 42));
        break;
    }
    }
    return button_width_sized(button, large);
}

int button_icon(int x, int y, Button button, Color color)
{
    (void)color; /* buttons keep their own colours */
    return draw_button(x, y, button, false);
}

void prompt(int x, int y, Button button, Color color, const char *action)
{
    int width = button_icon(x, y, button, color);
    label(x + width + 5, y + 3, 1, color, action);
}

void ui_label_fit(int x, int y, int width, Color color, const char *text)
{
    if (width <= 0) return;
    LocalGlyph glyphs[LOCAL_TEXT_MAX];
    unsigned count;
    int natural = locale_layout(text, glyphs, &count);
    if (natural >= 0) {
        float squeeze = natural > width * 16 ? (float)(width * 16) / natural : 1;
        locale_draw_layout(x, y, 1, color, squeeze, glyphs, count);
        return;
    }
    if (label_width(1, text) <= width) {
        label_face(ui_font_preference, x, y, 1, color, text);
        return;
    }
    char shortened[64];
    size_t length = strlen(text);
    if (length > sizeof(shortened) - 1) length = sizeof(shortened) - 1;
    memcpy(shortened, text, length);
    while (length > 2) {
        shortened[length - 2] = shortened[length - 1] = '.';
        shortened[length] = 0;
        if (label_width(1, shortened) <= width) {
            label_face(ui_font_preference, x, y, 1, color, shortened);
            return;
        }
        --length;
    }
}

enum { GUIDE_GAP = 5, GUIDE_SPACING = 17 };

static float guide_text_scale(const ControlHint *hints, unsigned count, int limit, int fixed)
{
    int text_width = 0;
    for (unsigned i = 0; i < count; ++i) {
        fixed += button_width(hints[i].button);
        text_width += label_width(1, hints[i].action);
    }
    int room = limit > fixed ? limit - fixed : 0;
    return text_width > room ? (float)room / text_width : 1.0f;
}

void control_guide(int y, const ControlHint *hints, unsigned count)
{
#ifdef __3DS__
    /* the bottom screen shows the controls, as buttons that can be touched */
    (void)y;
    bottom_screen_hints(hints, count);
    return;
#endif
    if (!count) return;
    int spacing = GUIDE_SPACING;
    int fixed = GUIDE_GAP * (int)count + spacing * (int)(count - 1);
    if (guide_text_scale(hints, count, WIDTH - 20, fixed) < 1) {
        spacing = 8;
        fixed = GUIDE_GAP * (int)count + spacing * (int)(count - 1);
    }
    float scale = guide_text_scale(hints, count, WIDTH - 20, fixed);
    int width = fixed;
    for (unsigned i = 0; i < count; ++i)
        width += button_width(hints[i].button) + (int)(label_width(1, hints[i].action) * scale);
    int x = (WIDTH - width) / 2;
    rect(10, y - 7, WIDTH - 20, 1, UI_BORDER);
    for (unsigned i = 0; i < count; ++i) {
        int icon = button_icon(x, y, hints[i].button, UI_TEXT);
        int text = (int)(label_width(1, hints[i].action) * scale);
        ui_label_fit(x + icon + GUIDE_GAP, y + 3, text, UI_TEXT, hints[i].action);
        x += icon + GUIDE_GAP + text + spacing;
    }
}

void gameplay_guide(int y, const ControlHint *hints, unsigned count)
{
#ifdef __3DS__
    (void)y;
    bottom_screen_hints(hints, count);
    return;
#endif
    int width = 6 + 11 * (int)count;
    float scale = guide_text_scale(hints, count, WIDTH - 16, width);
    for (unsigned i = 0; i < count; ++i)
        width += button_width(hints[i].button) + (int)(label_width(1, hints[i].action) * scale);
    half_tint_rect(9, y, width - 2, 18, RGB(12, 13, 15));
    half_tint_rect(8, y + 1, 1, 16, RGB(12, 13, 15));
    half_tint_rect(width + 7, y + 1, 1, 16, RGB(12, 13, 15));
    int x = 13;
    for (unsigned i = 0; i < count; ++i) {
        int icon = button_icon(x, y + 2, hints[i].button, UI_TEXT);
        int text = (int)(label_width(1, hints[i].action) * scale);
        ui_label_fit(x + icon + 4, y + 5, text, UI_TEXT, hints[i].action);
        x += icon + text + 11;
    }
}

/* Segmented L / R tabs, centred on the screen. */
void ui_tabs(int y, int tab_width, const char *const *names, unsigned count, unsigned active)
{
    const int h = 21, x0 = (WIDTH - tab_width * (int)count) / 2;
    const Color well = RGB(13, 20, 29), lit = RGB(56, 92, 124), edge = RGB(178, 219, 249);
    rect(x0 + 1, y, tab_width * (int)count - 2, h, well);
    rect(x0, y + 1, tab_width * (int)count, h - 2, well);
    for (unsigned i = 0; i < count; ++i) {
        int x = x0 + (int)i * tab_width;
        if (i == active) {
            rect(x + 3, y + 2, tab_width - 6, h - 4, lit);
            rect(x + 2, y + 3, tab_width - 4, h - 6, lit);
            rect(x + 8, y + h - 3, tab_width - 16, 1, edge);
        } else if (i && i != active + 1) {
            rect(x, y + 6, 1, h - 12, RGB(72, 98, 123));
        }
        ui_center_fit(x + tab_width / 2, y + 6, tab_width - 12, i == active ? UI_TEXT : UI_MUTED, names[i]);
    }
    button_icon(x0 - 25, y + 3, BUTTON_L, UI_MUTED);
    button_icon(x0 + tab_width * (int)count + 6, y + 3, BUTTON_R, UI_MUTED);
}

/* Draw text wrapped to `width`, at most `lines` lines; returns the lines used. */
int ui_wrap(int x, int y, int width, int lines, Color color, const char *text)
{
    int localized = locale_wrapped(x, y, width, lines, color, text);
    if (localized >= 0) return localized;
    char text_line[96];
    int used = 0;
    while (*text && used < lines) {
        int length = 0, fit = 0;
        while (text[length] && length < (int)sizeof(text_line) - 1) {
            text_line[length] = text[length];
            text_line[length + 1] = 0;
            if (label_width(1, text_line) > width) break;
            ++length;
            if (!text[length] || text[length] == ' ') fit = length;
        }
        if (!fit) fit = length ? length : 1;
        snprintf(text_line, sizeof(text_line), "%.*s", fit, text);
        label(x, y + used * 12, 1, color, text_line);
        text += fit;
        while (*text == ' ') ++text;
        ++used;
    }
    return used;
}

void ui_center(int x, int y, int scale, Color color, const char *text)
{
    int width = label_width(scale, text);
    label(x - width / 2, y, scale, color, text);
}

void ui_center_fit(int x, int y, int width, Color color, const char *text)
{
    int localized = locale_layout(text, NULL, NULL);
    int natural = localized >= 0 ? (localized + 15) / 16 : label_width(1, text);
    if (natural > width) natural = width;
    ui_label_fit(x - natural / 2, y, natural, color, text);
}

/* A raised panel: a soft shadow below, a fine frame and a lit top edge. */
void ui_panel(int x, int y, int width, int height)
{
    half_tint_rect(x + 3, y + height, width - 4, 3, RGB(0, 0, 0));
    half_tint_rect(x + width, y + 3, 3, height - 2, RGB(0, 0, 0));
    rect(x + 1, y, width - 2, height, UI_BORDER);
    rect(x, y + 1, width, height - 2, UI_BORDER);
    rect(x + 1, y + 1, width - 2, height - 2, UI_CARD);
    rect(x + 3, y + 1, width - 6, 1, RGB(88, 104, 112));
}

/* A row or tile. Focused: lit fill, accent bar on the left and a bright frame,
 * so the choice is clear at a glance even on a dim screen. */
void ui_card(int x, int y, int width, int height, bool focused)
{
    if (focused) {
        rect(x + 1, y, width - 2, height, UI_ACCENT);
        rect(x, y + 1, width, height - 2, UI_ACCENT);
        rect(x + 1, y + 1, width - 2, height - 2, UI_FOCUS);
        rect(x + 1, y + 1, 4, height - 2, UI_ACCENT);
        rect(x + 6, y + 1, width - 8, 1, RGB(74, 96, 100));
    } else {
        rect(x + 1, y, width - 2, height, RGB(24, 30, 36));
        rect(x, y + 1, width, height - 2, RGB(24, 30, 36));
        rect(x + 2, y + height - 1, width - 4, 1, RGB(40, 49, 56));
    }
}

void ui_action(int x, int y, int width, int height, const char *text, Button button, bool focused)
{
    bool large = height >= 32;
    int badge_width = large ? 44 : 21;
    int badge_height = large ? 26 : 19;
    int badge_x = x + width - badge_width - 8;
    int badge_y = y + (height - badge_height) / 2;
    ui_card(x, y, width, height, focused);
    int text_y = y + (height - (large ? 16 : 8)) / 2;
    if (focused) label(x + 10, text_y + (large ? 4 : 0), 1, UI_ACCENT, ">");
    label(x + (focused ? 20 : 12), text_y, large ? 2 : 1, focused ? UI_TEXT : UI_MUTED, text);
    int icon_w = button_width_sized(button, large), icon_h = large ? 24 : 14;
    draw_button(badge_x + badge_width - icon_w, badge_y + (badge_height - icon_h) / 2, button, large);
}

/* Drawn over the frozen game: the scene stays visible, darkened, behind a
 * centred panel. `detail` is an optional line such as the run's score. */
const char *ui_menu_primary;
bool ui_menu_restart;
bool ui_menu_save;

void ui_game_menu(const char *game, const char *title, const char *detail, bool paused, bool stats,
                  MenuAction focus)
{
    /* a win or loss card comes first; the end menu waits until it has gone */
    if (!paused && celebrate_card_pending()) return;
    const int x = 117, width = 246, row_h = 32, row_gap = 6;
    bool save = paused && ui_menu_save;
    int rows = 1 + (stats ? 1 : 0) + (!paused && ui_menu_restart ? 1 : 0) + (save ? 1 : 0) + 1;
    /* a detail may carry a second line after a newline (a run summary) */
    char first[64] = "";
    const char *second = NULL;
    if (detail) {
        const char *cut = strchr(detail, '\n');
        size_t length = cut ? (size_t)(cut - detail) : strlen(detail);
        if (length >= sizeof(first)) length = sizeof(first) - 1;
        memcpy(first, detail, length);
        first[length] = 0;
        if (cut) second = cut + 1;
    }
    int header = detail ? (second ? 80 : 66) : 52;
    int height = header + rows * (row_h + row_gap) + 8;
#ifdef __3DS__
    int y = (HEIGHT - height) / 2; /* no hint strip below: the hints are on the lower screen */
#else
    int y = (240 - height) / 2;
#endif
    if (y < 4) y = 4;
    /* darken the game strongly, so the menu is the only thing that reads */
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(4, 6, 9));
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(4, 6, 9));
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(4, 6, 9));
    ui_panel(x - 12, y, width + 24, height);
    /* header: the game in small accent capitals, the state large */
    rect(x - 11, y + 1, width + 22, 3, UI_ACCENT);
    ui_center(WIDTH / 2, y + 11, 1, UI_ACCENT, game);
    ui_center(WIDTH / 2, y + 24, 2, UI_TEXT, title);
    if (detail) ui_center(WIDTH / 2, y + 47, 1, RGB(236, 200, 112), first);
    if (second) ui_center(WIDTH / 2, y + 61, 1, UI_MUTED, second);
    rect(x + 10, y + header - 7, width - 20, 1, UI_BORDER);
    int row = y + header;
    /* After a run ends: respawn into the same arena, or start a fresh one. */
    ui_action(x, row, width, row_h, paused ? "Resume" : ui_menu_primary ? ui_menu_primary : "Respawn",
              paused ? BUTTON_START : BUTTON_CONFIRM, focus == MENU_PRIMARY);
    row += row_h + row_gap;
    if (stats) {
        ui_action(x, row, width, row_h, "Stat build", BUTTON_TRIANGLE, focus == MENU_STATS);
        row += row_h + row_gap;
    }
    if (!paused && ui_menu_restart) {
        ui_action(x, row, width, row_h, "New match", BUTTON_SQUARE, focus == MENU_RESTART);
        row += row_h + row_gap;
    }
    if (save) {
        ui_action(x, row, width, row_h, "Save or load", BUTTON_SELECT, focus == MENU_SAVE);
        row += row_h + row_gap;
    }
    ui_action(x, row, width, row_h, UI_RETURN_TO_TITLE, BUTTON_BACK, focus == MENU_PICKER);
#ifdef __3DS__
    /* On the lower screen every row is its own touch button: each already
     * has a button that does it directly. */
    {
        ControlHint rows_hints[6];
        unsigned n = 0;
        rows_hints[n++] = (ControlHint){paused ? BUTTON_START : BUTTON_CONFIRM,
                                        paused ? "Resume" : ui_menu_primary ? ui_menu_primary : "Respawn"};
        if (stats) rows_hints[n++] = (ControlHint){BUTTON_TRIANGLE, "Stat build"};
        if (!paused && ui_menu_restart) rows_hints[n++] = (ControlHint){BUTTON_SQUARE, "New match"};
        if (save) rows_hints[n++] = (ControlHint){BUTTON_SELECT, "Save/load"};
        rows_hints[n++] = (ControlHint){BUTTON_BACK, "Title"};
        rows_hints[n++] = (ControlHint){BUTTON_DPAD_VERTICAL, "Choose"};
        control_guide(246, rows_hints, n);
        bottom_screen_menu_shown();
    }
#else
    rect(0, 240, WIDTH, HEIGHT - 240, UI_BG);
    control_guide(246, (const ControlHint[]){
        {BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_CONFIRM, "Select"}
    }, 2);
#endif
}
