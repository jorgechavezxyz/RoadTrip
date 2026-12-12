#include "save_panel.h"
#include "audio.h"
#include <pspctrl.h>
#include <stdio.h>
#include <string.h>
#ifdef __3DS__
#include "platform_3ds.h"
enum { SAVE_SLOT_TOUCH = 700 };
#endif

typedef enum { ASK_NONE, ASK_OVERWRITE, ASK_LOAD, ASK_DELETE } Ask;

static bool open;
static const Game *const *all_games;
static unsigned all_count;
static int playing; /* TitleGame being played, or -1 on the title screen */
static SlotInfo slots[SAVE_SLOTS];
static unsigned cursor;
static Ask ask;
static char message[48];
static unsigned message_frames;
static bool message_good;
/* the notice box (save_panel_notice): open while notice_heading is set */
static char notice_heading[32], notice_lines[3][64];

void save_panel_notice(const char *heading, const char *const lines[3])
{
    snprintf(notice_heading, sizeof(notice_heading), "%s", heading);
    for (unsigned i = 0; i < 3; ++i) snprintf(notice_lines[i], sizeof(notice_lines[i]), "%s", lines[i] ? lines[i] : "");
    open = true;
}

static const SaveHooks *hooks_for(unsigned game)
{
    return game < all_count && all_games[game] ? all_games[game]->save : NULL;
}

static void rescan(void)
{
    save_slots_scan(slots);
    for (unsigned i = 0; i < SAVE_SLOTS; ++i)
        if (slots[i].status == SLOT_OK) save_slot_check(&slots[i], hooks_for(slots[i].game));
}

void save_panel_open(const Game *const *games, unsigned game_count, int game)
{
    all_games = games;
    all_count = game_count;
    playing = game;
    open = true;
    ask = ASK_NONE;
    message_frames = 0;
    rescan();
    /* saving: the first empty slot, else the oldest; loading: the newest */
    cursor = 0;
    if (playing >= 0) {
        unsigned oldest = 0;
        bool empty = false;
        for (unsigned i = 0; i < SAVE_SLOTS && !empty; ++i) {
            if (slots[i].status == SLOT_EMPTY) { cursor = i; empty = true; }
            else if (slots[i].stamp < slots[oldest].stamp) oldest = i;
        }
        if (!empty) cursor = oldest;
    } else {
        uint32_t newest = 0;
        for (unsigned i = 0; i < SAVE_SLOTS; ++i)
            if (slots[i].status == SLOT_OK && slots[i].stamp > newest) { newest = slots[i].stamp; cursor = i; }
    }
}

bool save_panel_is_open(void) { return open; }

void save_panel_message(const char *text)
{
    snprintf(message, sizeof(message), "%s", text);
    message_frames = 150;
    message_good = false;
    rescan();
}

static void say(const char *text, bool good)
{
    snprintf(message, sizeof(message), "%s", text);
    message_frames = 120;
    message_good = good;
}

static void save_here(void)
{
    const SaveHooks *hooks = hooks_for((unsigned)playing);
    if (hooks && save_slot_write(cursor, (unsigned)playing, hooks)) {
        char text[40];
        snprintf(text, sizeof(text), "Saved in slot %u", cursor + 1);
        say(text, true);
        audio_play(SFX_CONFIRM);
    } else {
        say("Could not save progress", false);
        audio_play(SFX_DENIED);
    }
    rescan();
}

PanelResult save_panel_step(Input input, unsigned direction, unsigned *slot, unsigned *game)
{
    if (!open) return PANEL_CLOSED;
    if (*notice_heading) {
        if (input.pressed & (PSP_CTRL_CROSS | PSP_CTRL_CIRCLE)) {
            *notice_heading = 0;
            open = false;
            audio_play(SFX_CONFIRM);
            return PANEL_CLOSED;
        }
        return PANEL_STAY;
    }
    if (message_frames) --message_frames;
    SlotInfo *at = &slots[cursor];
    if (ask != ASK_NONE) {
        if (input.pressed & PSP_CTRL_CIRCLE) {
            ask = ASK_NONE;
            audio_play(SFX_CANCEL);
        } else if (input.pressed & PSP_CTRL_CROSS) {
            Ask was = ask;
            ask = ASK_NONE;
            if (was == ASK_OVERWRITE) save_here();
            else if (was == ASK_DELETE) {
                bool deleted = save_slot_delete(cursor);
                say(deleted ? "Save deleted" : "Could not delete save", deleted);
                audio_play(deleted ? SFX_CANCEL : SFX_DENIED);
                rescan();
            } else if (was == ASK_LOAD) {
                *slot = cursor;
                *game = at->game;
                return PANEL_LOAD;
            }
        }
        return PANEL_STAY;
    }
    if (input.pressed & PSP_CTRL_CIRCLE) {
        open = false;
        audio_play(SFX_CANCEL);
        return PANEL_CLOSED;
    }
#ifdef __3DS__
    int touched_slot = bottom_touch_tap() - SAVE_SLOT_TOUCH;
    if (touched_slot >= 0 && touched_slot < SAVE_SLOTS) {
        if ((unsigned)touched_slot != cursor) audio_play(SFX_MENU);
        cursor = (unsigned)touched_slot;
        return PANEL_STAY;
    }
#endif
    if (direction & (PSP_CTRL_UP | PSP_CTRL_DOWN)) {
        unsigned next = direction & PSP_CTRL_UP ? (cursor + SAVE_SLOTS - 1) % SAVE_SLOTS : (cursor + 1) % SAVE_SLOTS;
        if (next != cursor) audio_play(SFX_MENU);
        cursor = next;
        return PANEL_STAY;
    }
    bool loadable = at->status == SLOT_OK;
    bool load_button = playing >= 0 ? (input.pressed & PSP_CTRL_SQUARE) : (input.pressed & PSP_CTRL_CROSS);
    if (playing >= 0 && (input.pressed & PSP_CTRL_CROSS)) {
        if (at->status == SLOT_EMPTY) save_here();
        else { ask = ASK_OVERWRITE; audio_play(SFX_MENU); }
    } else if (load_button) {
        if (!loadable) {
            say(at->status == SLOT_EMPTY ? "This slot is empty" :
                at->status == SLOT_OUTDATED ? "This version can't load the save" : "This save is damaged", false);
            audio_play(SFX_DENIED);
        } else if (playing >= 0) {
            ask = ASK_LOAD; /* leaving a game in progress: ask first */
            audio_play(SFX_MENU);
        } else {
            *slot = cursor;
            *game = at->game;
            return PANEL_LOAD;
        }
    } else if (playing < 0 && (input.pressed & PSP_CTRL_TRIANGLE)) {
        if (at->status == SLOT_EMPTY) {
            say("This slot is empty", false);
            audio_play(SFX_DENIED);
        } else {
            ask = ASK_DELETE;
            audio_play(SFX_MENU);
        }
    }
    return PANEL_STAY;
}

static const Color gold = RGB(240, 192, 100), soft_red = RGB(236, 120, 120);

static void draw_slot(int x, int y, int w, int h, unsigned index, bool focused)
{
    const SlotInfo *slot = &slots[index];
    ui_card(x, y, w, h, focused);
    char number[4];
    snprintf(number, sizeof(number), "%u", index + 1);
    label(x + 12, y + (h - 16) / 2, 2, focused ? UI_ACCENT : UI_MUTED, number);
    int tx = x + 40;
    if (slot->status == SLOT_EMPTY) {
        label(tx, y + (h - 8) / 2, 1, UI_MUTED, "Empty slot");
        return;
    }
    char date[24];
    save_slot_date(slot, date, sizeof(date));
    int dx = x + w - 12;
    if (*date) {
        dx -= label_width(1, date);
        label(dx, y + 9, 1, gold, date);
        dx -= 8;
    }
    ui_label_fit(tx, y + 9, dx - tx, slot->status == SLOT_OK ? UI_TEXT : UI_MUTED, slot->name);
    const char *detail = slot->status == SLOT_OUTDATED ? "Incompatible save version" :
                         slot->status == SLOT_DAMAGED ? "Can't be read" : slot->detail;
    ui_label_fit(tx, y + 24, x + w - tx - 12, slot->status == SLOT_OK ? UI_MUTED : soft_red, detail);
}

#ifdef __3DS__
static void draw_bottom_slots(int top, int bottom)
{
    if (*notice_heading) {
        for (unsigned i = 0; i < 3; ++i)
            ui_label_fit(12, top + 18 + (int)i * 16, BOTTOM_W - 24, UI_MUTED, notice_lines[i]);
        return;
    }

    /* The shortest footer has one row and the four actions have two. */
    int y = top + 4;
    for (unsigned i = 0; i < SAVE_SLOTS; ++i, y += 44) {
        draw_slot(8, y, BOTTOM_W - 16, 40, i, i == cursor);
        if (ask == ASK_NONE)
            bottom_touch_zone(8, y, BOTTOM_W - 16, 40, SAVE_SLOT_TOUCH + (int)i);
    }
    if (message_frames && ask == ASK_NONE && y + 12 <= bottom)
        ui_label_fit(12, y, BOTTOM_W - 24, message_good ? UI_ACCENT : soft_red, message);
}
#endif

void save_panel_draw(void)
{
    if (!open) return;
#ifdef __3DS__
    bottom_screen_panel(draw_bottom_slots);
    bottom_screen_caption(*notice_heading ? notice_heading : playing >= 0 ? "Save or load" : "Saved games");
#endif
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(4, 6, 9));
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(4, 6, 9));
    if (*notice_heading) {
        ui_panel(60, 56, 360, 150);
        rect(61, 57, 358, 3, UI_ACCENT);
        ui_center(WIDTH / 2, 72, 2, UI_TEXT, notice_heading);
        for (unsigned i = 0; i < 3; ++i)
            ui_center(WIDTH / 2, 106 + (int)i * 16, 1, i == 2 ? gold : UI_MUTED, notice_lines[i]);
        ui_action(180, 166, 120, 28, "OK", BUTTON_CONFIRM, true);
        if (HINT_STRIP_SHOWN) rect(0, 240, WIDTH, HEIGHT - 240, UI_BG);
        control_guide(246, (const ControlHint[]){{BUTTON_CONFIRM, "OK"}}, 1);
        return;
    }
    const int x = 70, w = 340, top = 26;
    ui_panel(x - 12, top, w + 24, 210);
    rect(x - 11, top + 1, w + 22, 3, UI_ACCENT);
    label(x, top + 12, 2, UI_TEXT, playing >= 0 ? "Save or load" : "Saved games");
    const char *note = "3 slots, shared by every game";
    label(x + w - label_width(1, note), top + 17, 1, UI_MUTED, note);
    for (unsigned i = 0; i < SAVE_SLOTS; ++i)
        draw_slot(x, top + 40 + (int)i * 46, w, 40, i, i == cursor);
    int line = top + 182;
    if (ask != ASK_NONE) {
        const SlotInfo *slot = &slots[cursor];
        char text[64];
        if (ask == ASK_OVERWRITE) snprintf(text, sizeof(text), "Replace the %s save?", slot->name);
        else if (ask == ASK_DELETE) snprintf(text, sizeof(text), "Delete the %s save?", slot->name);
        else snprintf(text, sizeof(text), "Load %s? Unsaved play here is lost.", slot->name);
        ui_center(WIDTH / 2, line, 1, gold, text);
    } else if (message_frames) {
        ui_center(WIDTH / 2, line, 1, message_good ? UI_ACCENT : soft_red, message);
    } else {
        ui_center(WIDTH / 2, line, 1, UI_MUTED, "Loading keeps the save in its slot");
    }
    if (HINT_STRIP_SHOWN) rect(0, 240, WIDTH, HEIGHT - 240, UI_BG);
    if (ask != ASK_NONE)
        control_guide(246, (const ControlHint[]){
            {BUTTON_CONFIRM, ask == ASK_DELETE ? "Delete" : ask == ASK_LOAD ? "Load" : "Replace"},
            {BUTTON_BACK, "Cancel"}
        }, 2);
    else if (playing >= 0)
        control_guide(246, (const ControlHint[]){
            {BUTTON_DPAD_VERTICAL, "Slot"}, {BUTTON_CONFIRM, "Save here"}, {BUTTON_SQUARE, "Load"},
            {BUTTON_BACK, "Back"}
        }, 4);
    else
        control_guide(246, (const ControlHint[]){
            {BUTTON_DPAD_VERTICAL, "Slot"}, {BUTTON_CONFIRM, "Load"}, {BUTTON_TRIANGLE, "Delete"},
            {BUTTON_BACK, "Close"}
        }, 4);
}
