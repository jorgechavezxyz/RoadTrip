#include "launcher.h"
#include "audio.h"
#include <pspkernel.h>
#include <psppower.h>
#include <psprtc.h>
#include <stdio.h>

#include "launcher_art.h"
#include "board_cover_art.h"
#include "card_cover_art.h"

static const Color header = RGB(24, 35, 47);
static const Color line = RGB(72, 98, 123);
static const Color sky = RGB(178, 219, 249);
static const char *const difficulty_names[] = {"Easy", "Normal", "Hard"};
static const char *const arena_descriptions[] = {"Snake arena", "Cell arena", "Tank arena"};

static void draw_status(void)
{
    static uint32_t sampled_at;
    static bool sampled;
    static int battery;
    static char clock[28];
    uint32_t now = sceKernelGetSystemTimeLow();
    if (!sampled || now - sampled_at >= 1000000u) {
        sampled = true;
        sampled_at = now;
        battery = scePowerGetBatteryLifePercent();
        ScePspDateTime time;
        if (sceRtcGetCurrentClockLocalTime(&time) >= 0)
            snprintf(clock, sizeof(clock), "%u/%u   %02u:%02u",
                     (unsigned)time.month, (unsigned)time.day,
                     (unsigned)time.hour, (unsigned)time.minute);
    }
    int x = 462 - label_width(1, clock);
    label(x, 11, 1, UI_MUTED, clock);
    if (battery >= 0 && battery <= 100) {
        char text[6];
        snprintf(text, sizeof(text), "%d%%", battery);
        x -= 12 + label_width(1, text);
        label(x, 11, 1, UI_TEXT, text);
        rect(x - 24, 10, 17, 9, UI_MUTED);
        rect(x - 23, 11, 15, 7, header);
        rect(x - 22, 12, (13 * battery + 50) / 100, 5, battery <= 15 ? RGB(255, 112, 128) : sky);
        rect(x - 7, 13, 2, 3, UI_MUTED);
    }
}

/* ---- Shared pieces ---- */

static const char *const arena_blurbs[] = {
    "Eat glowing orbs to grow longer. Cut across rival snakes to make them crash.",
    "Eat anything smaller than you. Split to catch prey and steer clear of giants.",
    "Break shapes and rival tanks for points, then upgrade your class and stats.",
};
static const char *const board_blurbs[] = {
    "The classic duel of kings", "Jump pieces and crown your kings", "Chinese chess across the river",
    "Surround territory and capture stones", "Japanese chess, with captured pieces dropped back",
    "Flip discs to take over the board",
};
static const char *const card_blurbs[] = {
    "Klondike: build four suit piles from ace to king", "Beat the dealer without going over 21",
    "Ask for ranks and collect sets of four", "Five-card draw: swap up to three cards",
    "Match the color, number or symbol to empty your hand", "Claim a rank, bluff, and call out liars",
};
static const char *const card_players[] = {"1-2 players", "1-2 players + bots", "1-2 players + bots",
    "1-2 players + bots", "1-2 players + bots", "1-2 players + bots"};

static const Color dim = RGB(12, 18, 26), focus_glow = RGB(52, 86, 116);

/* A gentle top-to-bottom fade behind everything. */
static void draw_backdrop(void)
{
    for (int y = 30; y < HEIGHT; y += 4) {
        int t = (y - 30) * 16 / (HEIGHT - 30);
        rect(0, y, WIDTH, 4, RGB(22 - t / 2, 32 - t / 2, 45 - t));
    }
}

/* Draw text wrapped to `width`, at most `lines` lines; returns the lines used. */
static int draw_wrapped(int x, int y, int width, int lines, Color color, const char *text)
{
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

/* A cover with a focus ring; covers out of focus are dimmed. */
static void draw_cover(int x, int y, const Color *art, bool active)
{
    if (active) {
        rect(x - 5, y - 4, COVER_W + 10, COVER_H + 8, focus_glow);
        rect(x - 4, y - 5, COVER_W + 8, COVER_H + 10, focus_glow);
        rect(x - 2, y - 2, COVER_W + 4, COVER_H + 4, sky);
    } else {
        rect(x - 1, y - 1, COVER_W + 2, COVER_H + 2, line);
    }
    blit_cpu_image(x, y, COVER_W, COVER_H, art);
    if (!active) half_tint_rect(x, y, COVER_W, COVER_H, dim);
}

static void draw_tabs(unsigned tab)
{
    static const char *const names[] = {".io Games", "Board Games", "Card Games"};
    ui_tabs(37, 116, names, 3, tab);
}

/* One line naming the game in focus, with what it is and who plays. */
static void draw_focus_line(int y, const char *name, const char *blurb, const char *players)
{
    int x = 20;
    label(x, y, 1, UI_TEXT, name);
    x += label_width(1, name) + 8;
    rect(x, y + 4, 2, 2, line);
    x += 8;
    label(x, y, 1, UI_MUTED, blurb);
    if (players) label(460 - label_width(1, players), y, 1, sky, players);
}

/* ---- Home tabs ---- */

static void draw_arenas(TitleGame game, Difficulty difficulty)
{
    for (int i = TITLE_SLITHER; i <= TITLE_DIEP; ++i) {
        int x = 20 + i * 150;
        bool active = i == (int)game;
        draw_cover(x, 76, covers[i], active);
        ui_center(x + COVER_W / 2, 154, 1, active ? UI_TEXT : UI_MUTED, arena_descriptions[i]);
    }
    ui_card(20, 174, 440, 52, false);
    rect(20, 174, 2, 52, sky);
    draw_wrapped(32, 183, 300, 3, UI_TEXT, arena_blurbs[game]);
    rect(344, 182, 1, 36, line);
    label(356, 183, 1, UI_MUTED, "Difficulty");
    label(356, 199, 1, sky, difficulty_names[difficulty]);
    label(356 + label_width(1, difficulty_names[difficulty]) + 6, 199, 1, UI_MUTED, "(Options)");
}

static void draw_board_collection(BoardTitle board)
{
    for (int i = 0; i < BOARD_TITLE_COUNT; ++i)
        draw_cover(20 + i % 3 * 150, 70 + i / 3 * 77, board_covers[i], i == (int)board);
    draw_focus_line(225, board_title_name(board), board_blurbs[board], "1-2 players");
}

static void draw_card_collection(CardTitle selected)
{
    for (int i = 0; i < CARD_TITLE_COUNT; ++i)
        draw_cover(20 + (i % 3) * 150, 70 + (i / 3) * 77, card_covers[i], i == (int)selected);
    draw_focus_line(225, card_title_name(selected), card_blurbs[selected], card_players[selected]);
}

/* ---- Setup, options and quit ---- */

static int setting_height = 24;

static void draw_setting(int x, int y, int w, const char *name, const char *value, bool selected)
{
    int pad = (setting_height - 8) / 2;
    ui_card(x, y, w, setting_height, selected);
    label(x + (selected ? 16 : 12), y + pad, 1, selected ? UI_TEXT : UI_MUTED, name);
    int center = x + w - 66, width = label_width(1, value);
    label(center - width / 2, y + pad, 1, selected ? sky : UI_TEXT, value);
    if (selected) {
        button_icon(center - 60, y + pad - 3, BUTTON_DPAD_LEFT, sky);
        button_icon(center + 46, y + pad - 3, BUTTON_DPAD_RIGHT, sky);
    }
}

/* Game art and description on the left, settings on the right. */
static void draw_setup_frame(const Color *art, const char *name, const char *blurb)
{
    ui_panel(16, 68, 448, 160);
    rect(28, 80, COVER_W + 4, COVER_H + 4, sky);
    blit_cpu_image(30, 82, COVER_W, COVER_H, art);
    label(30, 162, 2, UI_TEXT, name);
    draw_wrapped(30, 186, 142, 3, UI_MUTED, blurb);
    rect(184, 80, 1, 136, line);
}

static void draw_board_setup(BoardTitle board, unsigned level, BoardSetup setup, bool two_players)
{
    draw_setup_frame(board_covers[board], board_title_name(board), board_blurbs[board]);
    draw_setting(196, 82, 256, "Players", two_players ? "2 players" : "1 player", setup == BOARD_SETUP_MODE);
    if (!two_players) {
        char difficulty[19];
        snprintf(difficulty, sizeof(difficulty), "Level %u / 10", level);
        draw_setting(196, 113, 256, "Bot difficulty", difficulty, setup == BOARD_SETUP_DIFFICULTY);
    } else {
        draw_wrapped(208, 120, 236, 2, UI_MUTED, "Pass the PSP between turns.");
    }
    control_guide(246, (const ControlHint[]){
        {BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_DPAD_HORIZONTAL, "Adjust"},
        {BUTTON_CONFIRM, "Play"}, {BUTTON_BACK, "Back"}
    } + (two_players ? 1 : 0), two_players ? 3 : 4);
}

static void draw_card_setup(CardTitle card, unsigned bots, BoardSetup setup, bool two_players,
                            unsigned level, bool low_score)
{
    bool solitaire = card == CARD_SOLITAIRE;
    bool color = card == CARD_COLOR;
    draw_setup_frame(card_covers[card], card_title_name(card),
                     solitaire && two_players ? "Solve together, one move each" : card_blurbs[card]);
    draw_setting(196, 82, 256, "Players", two_players ? "2 players" : "1 player", setup == BOARD_SETUP_MODE);
    if (!solitaire) {
        char value[10];
        snprintf(value, sizeof(value), "%u", bots);
        draw_setting(196, 113, 256, "Bots", value, setup == BOARD_SETUP_DIFFICULTY);
    }
    if (color) {
        char value[16];
        snprintf(value,sizeof(value),"Level %u / 10",level);
        if (bots) draw_setting(196, 144, 256, "Bot difficulty", value, setup == CARD_SETUP_LEVEL);
        draw_setting(196, bots ? 175 : 144, 256, "Scoring", low_score ? "Lowest total" : "First to 500",
                     setup == CARD_SETUP_SCORING);
    }
    control_guide(246, (const ControlHint[]){
        {BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_DPAD_HORIZONTAL, "Adjust"},
        {BUTTON_CONFIRM, "Play"}, {BUTTON_BACK, "Back"}
    } + solitaire, solitaire ? 3 : 4);
}

static void draw_quit_confirmation(bool back_focused)
{
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(6, 9, 13));
    ui_panel(96, 83, 288, 105);
    ui_center(WIDTH / 2, 99, 2, UI_TEXT, "Close Pocket Arcade?");
    ui_center(WIDTH / 2, 123, 1, UI_MUTED, "Your settings are saved.");
    ui_action(108, 145, 130, 30, "Close app", BUTTON_START, !back_focused);
    ui_action(244, 145, 128, 30, "Back", BUTTON_BACK, back_focused);
    rect(0, 240, WIDTH, HEIGHT - 240, RGB(14, 20, 28));
    control_guide(246, (const ControlHint[]){
        {BUTTON_DPAD_HORIZONTAL, "Choose"}, {BUTTON_CONFIRM, "Select"}, {BUTTON_BACK, "Back"}
    }, 3);
}

static void draw_options(Difficulty difficulty, TitleOption option)
{
    static const char *const names[] = {
        "Arena difficulty", "Music", "Sound effects", "Card speed", "Board warnings", "Board theme", "Kill feed"
    };
    /* one plain line on what the focused option does */
    static const char *const about[] = {
        "How sharp the bots are in Slither, Agar and Diep",
        "Background music in menus and games",
        "Sounds for moves, hits and menus",
        "Fast: quicker card moves and bot turns",
        "Marks check and pieces that can be taken",
        "Colours of the 3D board and table",
        "Short lines when you or a leader takes someone out",
    };
    const char *const values[] = {
        difficulty_names[difficulty], audio_music_enabled() ? "On" : "Off",
        audio_effects_enabled() ? "On" : "Off", arcade_options.fast_cards ? "Fast" : "Normal",
        arcade_options.board_warnings ? "On" : "Off", board_theme_names[arcade_options.board_theme],
        arcade_options.kill_feed ? "On" : "Off"
    };
    ui_panel(76, 34, 328, 206);
    label(92, 42, 2, UI_TEXT, "Options");
    label(92, 62, 1, sky, about[option]);
    setting_height = 21;
    for (int i = 0; i < TITLE_OPTION_COUNT; ++i)
        draw_setting(88, 76 + i * 23, 304, names[i], values[i], i == (int)option);
    setting_height = 24;
}

void launcher_draw(TitleGame game, BoardTitle board, CardTitle card, unsigned setup_value,
                   Difficulty difficulty, TitleOption option, QuitPrompt quit, BoardSetup setup, bool two_players,
                   unsigned card_level, bool low_score)
{
    bool board_tab = game == TITLE_BOARDS, card_tab = game == TITLE_CARDS;
    draw_backdrop();
    rect(0, 0, WIDTH, 30, header);
    rect(0, 30, WIDTH, 1, line);
    label(16, 6, 2, UI_TEXT, "Pocket Arcade");
    draw_status();
    draw_tabs(card_tab ? 2 : board_tab ? 1 : 0);

    if (setup != BOARD_SETUP_CLOSED) {
        if (card_tab) draw_card_setup(card, setup_value, setup, two_players, card_level, low_score);
        else draw_board_setup(board, setup_value, setup, two_players);
        return;
    }
    if (option != TITLE_OPTIONS_CLOSED) {
        draw_options(difficulty, option);
        control_guide(246, (const ControlHint[]){
            {BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_DPAD_HORIZONTAL, "Adjust"},
            {BUTTON_BACK, "Close"}
        }, 3);
        return;
    }
    if (board_tab || card_tab) {
        if (card_tab) draw_card_collection(card);
        else draw_board_collection(board);
        control_guide(246, (const ControlHint[]){
            {BUTTON_DPAD, "Browse"}, {BUTTON_CONFIRM, "Select"},
            {BUTTON_TRIANGLE, "Options"}, {BUTTON_BACK, "Quit"}
        }, 4);
    } else {
        draw_arenas(game, difficulty);
        control_guide(246, (const ControlHint[]){
            {BUTTON_DPAD_HORIZONTAL, "Browse"}, {BUTTON_CONFIRM, "Play"},
            {BUTTON_TRIANGLE, "Options"}, {BUTTON_BACK, "Quit"}
        }, 4);
    }
    if (quit != QUIT_CLOSED) draw_quit_confirmation(quit == QUIT_FOCUS_BACK);
}
