#include "locale.h"
#include "achievements.h"
#include "launcher.h"
#include "save_panel.h"
#include "audio.h"
#include <pspkernel.h>
#include <psppower.h>
#include <psprtc.h>
#include <stdio.h>

#include "launcher_art.h"
#include "blocks.h"
#include "runner.h"
#include "slant.h"
#include "puzzles.h"
#include "gem_game.h"
#ifdef __3DS__
#include "platform_3ds.h"
#endif
#include "board_cover_art.h"
#include "card_cover_art.h"
#include "puzzle_cover_art.h"

_Static_assert(PUZZLE_COVER_W == (int)COVER_W && PUZZLE_COVER_H == (int)COVER_H,
               "Puzzle covers must match the launcher cover dimensions");

static const Color header = RGB(24, 35, 47);
static const Color line = RGB(72, 98, 123);
static const Color sky = RGB(178, 219, 249);
static const char *const difficulty_names[] = {"Easy", "Normal", "Hard"};
static const char *const arena_names[] = {"Slither", "Agar", "Diep", "Blockburst", "Voidrun", "Slant"};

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
    int x = WIDTH - 108 - label_width(1, clock); /* left of the corner buttons */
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

/* short enough for the small info card beside the covers */
static const char *const arena_short[] = {
    "Eat orbs, grow long, cut off rivals.", "Eat smaller cells, split, avoid giants.",
    "Break shapes, upgrade your tank.", "Fill rows and columns to clear them.",
    "Run the tunnel, flip onto any wall.",
    "Roll down a track through a neon city.",
};
static const char *const arena_players[] = {"Snake arena", "Cell arena", "Tank arena", "Block puzzle", "Tunnel runner", "Downhill roller"};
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

static const Color focus_glow = RGB(52, 86, 116);

/* A gentle top-to-bottom fade behind everything. */
static void draw_backdrop(void)
{
    for (int y = 30; y < HEIGHT; y += 4) {
        int t = (y - 30) * 16 / (HEIGHT - 30);
        rect(0, y, WIDTH, 4, RGB(22 - t / 2, 32 - t / 2, 45 - t));
    }
}

/* A cover with a focus ring; covers out of focus are dimmed. */
static void draw_cover(int x, int y, const Color *art, bool active)
{
    /* every cover stays bright; the one in focus gets a glowing ring */
    if (active) {
        rect(x - 6, y - 5, COVER_W + 12, COVER_H + 10, focus_glow);
        rect(x - 5, y - 6, COVER_W + 10, COVER_H + 12, focus_glow);
        rect(x - 4, y - 3, COVER_W + 8, COVER_H + 6, RGB(120, 190, 240));
        rect(x - 3, y - 4, COVER_W + 6, COVER_H + 8, RGB(120, 190, 240));
        rect(x - 2, y - 2, COVER_W + 4, COVER_H + 4, RGB(236, 248, 255));
    } else {
        rect(x - 1, y - 1, COVER_W + 2, COVER_H + 2, line);
    }
    blit_cpu_image(x, y, COVER_W, COVER_H, art);
}

static void draw_tabs(unsigned tab)
{
    static const char *const names[] = {"Web Games", "Board Games", "Card Games", "Puzzles"};
    ui_tabs(37, 103, names, LAUNCHER_TAB_COUNT, tab);
}

/* One line naming the game in focus, with what it is and who plays. */
static void draw_focus_line(int y, const char *name, const char *blurb, const char *players)
{
    int x = 20;
    label(x, y, 1, UI_TEXT, name);
    x += label_width(1, name) + 8;
    rect(x, y + 4, 2, 2, line);
    x += 8;
    int right = 460 - (players ? label_width(1, players) : 0);
    ui_label_fit(x, y, right - x - (players ? 12 : 0), UI_MUTED, blurb);
    if (players) label(right, y, 1, sky, players);
}

/* ---- Home tabs ---- */

static void draw_arenas(TitleGame game, Difficulty difficulty)
{
    /* the web games in the same grid as the other tabs: three, then one more */
    int focus = game == TITLE_BLOCKS ? 3 : game == TITLE_RUNNER ? 4 : game == TITLE_SLANT ? 5 : (int)game;
    for (int i = 0; i < 6; ++i) {
        const Color *art = i == 3 ? blocks_cover() : i == 4 ? runner_cover() : i == 5 ? slant_cover() : covers[i];
        draw_cover(20 + i % 3 * 150, 70 + i / 3 * 77, art, i == focus);
    }
    (void)difficulty;
    draw_focus_line(225, arena_names[focus], arena_short[focus], arena_players[focus]);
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
    int text_x = x + (selected ? 16 : 12), icon_w = button_width(BUTTON_DPAD_LEFT);
    int right = x + w - 8 - icon_w;
    int left = x + w / 2 - 4;
    ui_label_fit(text_x, y + pad, left - text_x - 6, selected ? UI_TEXT : UI_MUTED, name);
    int value_x = left + icon_w + 4, value_w = right - value_x - 4;
    ui_center_fit(value_x + value_w / 2, y + pad, value_w, selected ? sky : UI_TEXT, value);
    if (selected) {
        button_icon(left, y + pad - 3, BUTTON_DPAD_LEFT, sky);
        button_icon(right, y + pad - 3, BUTTON_DPAD_RIGHT, sky);
    }
}

#ifdef __3DS__
/* Rows have separate touch targets for focus, previous, and next. */
static void draw_touch_setting(int y, int height, const char *name, const char *value,
                               bool selected, int touch)
{
    ui_card(10, y, BOTTOM_W - 20, height, selected);
    int text_y = y + (height - 12) / 2;
    ui_label_fit(20, text_y, 130, UI_TEXT, name);
    ui_center_fit(232, text_y, 97, sky, value);
    button_icon(159, text_y - 2, BUTTON_DPAD_LEFT, UI_MUTED);
    button_icon(282, text_y - 2, BUTTON_DPAD_RIGHT, UI_MUTED);
    bottom_touch_zone(10, y, 142, height, touch);
    bottom_touch_zone(152, y, 32, height, touch + 1);
    bottom_touch_zone(184, y, 126, height, touch + 2);
}

static struct {
    const char *name;
    char value[40];
    BoardSetup row;
} setup_touch_rows[SETUP_MAX_ROWS];
static unsigned setup_touch_count;
static BoardSetup setup_touch_focus;

static void setup_bottom_panel(int top, int bottom)
{
    int height = (bottom - top - 8) / (int)setup_touch_count;
    if (height > 36) height = 36;
    for (unsigned i = 0; i < setup_touch_count; ++i) {
        draw_touch_setting(top + 4 + (int)i * height, height - 3, setup_touch_rows[i].name,
                           setup_touch_rows[i].value, setup_touch_rows[i].row == setup_touch_focus,
                           LAUNCHER_TOUCH_SETUP + (int)setup_touch_rows[i].row * 3);
    }
}
#endif

/* Game art and description on the left, settings on the right. */
static void draw_setup_frame(const Color *art, const char *name, const char *blurb)
{
#ifdef __3DS__
    bottom_screen_caption(name);
#endif
    ui_panel(16, 68, 448, 160);
    rect(28, 80, COVER_W + 4, COVER_H + 4, sky);
    blit_cpu_image(30, 82, COVER_W, COVER_H, art);
    label(30, 162, 2, UI_TEXT, name);
    ui_wrap(30, 186, 142, 3, UI_MUTED, blurb);
    rect(184, 80, 1, 136, line);
}

ChessControl launcher_chess_control;
uint8_t launcher_sol_mode;
#define launcher_ladder (launcher_sol_mode == SOL_MODE_LADDER)

unsigned launcher_setup_rows(TitleGame game, BoardTitle board, CardTitle card, bool two_players, unsigned bots,
                             BoardSetup rows[SETUP_MAX_ROWS])
{
    unsigned count = 0;
    if (game == TITLE_BOARDS) {
        rows[count++] = BOARD_SETUP_MODE;
        if (!two_players) rows[count++] = BOARD_SETUP_DIFFICULTY;
        if (board == BOARD_TITLE_CHESS) {
            rows[count++] = SETUP_CHESS_PRESET;
            rows[count++] = SETUP_CHESS_TIME;
            if (launcher_chess_control.minutes) rows[count++] = SETUP_CHESS_INCREMENT;
        }
        rows[count++] = SETUP_WARNINGS;
        rows[count++] = SETUP_THEME;
    } else if (game == TITLE_CARDS) {
        if (card == CARD_SOLITAIRE) rows[count++] = CARD_SETUP_LADDER;
        if (card != CARD_SOLITAIRE || (!launcher_ladder && launcher_sol_mode != SOL_MODE_BLITZ)) rows[count++] = BOARD_SETUP_MODE;
        if (card != CARD_SOLITAIRE) rows[count++] = BOARD_SETUP_DIFFICULTY;
        if (card == CARD_COLOR && bots) rows[count++] = CARD_SETUP_LEVEL;
        if (card == CARD_COLOR) rows[count++] = CARD_SETUP_SCORING;
        rows[count++] = SETUP_CARD_SPEED;
    } else {
        rows[count++] = SETUP_ARENA_LEVEL;
        rows[count++] = SETUP_KILL_FEED;
    }
    return count;
}

/* One setup screen for every game: art and blurb on the left, its options on the right. */
static void draw_game_setup(TitleGame game, BoardTitle board, CardTitle card, unsigned value, BoardSetup focus,
                            bool two_players, unsigned color_level, bool low_score, Difficulty difficulty)
{
    static const char *const about[] = {
        [BOARD_SETUP_MODE] = NULL, [BOARD_SETUP_DIFFICULTY] = NULL,
        [CARD_SETUP_LEVEL] = "How sharp the bots play", [CARD_SETUP_SCORING] = "How a match is won",
        [SETUP_CARD_SPEED] = "Fast: quicker card moves and bot turns",
        [SETUP_WARNINGS] = "Marks check and pieces that can be taken",
        [SETUP_THEME] = "Colours of the 3D board",
        [SETUP_ARENA_LEVEL] = "How sharp the bots are",
        [SETUP_KILL_FEED] = "Short lines when someone is taken out",
        [SETUP_CHESS_PRESET] = "Choose a preset or adjust the clock below",
        [SETUP_CHESS_TIME] = "Starting time for each player",
        [SETUP_CHESS_INCREMENT] = "Seconds added after each move",
    };
    if (game == TITLE_BOARDS)
        draw_setup_frame(board_covers[board], board_title_name(board), board_blurbs[board]);
    else if (game == TITLE_CARDS)
        draw_setup_frame(card_covers[card], card == CARD_SOLITAIRE && launcher_ladder ? "Ladder" :
                         card == CARD_SOLITAIRE && launcher_sol_mode != SOL_MODE_CLASSIC ? card_sol_mode_name((SolMode)launcher_sol_mode) :
                         card_title_name(card),
                         card == CARD_SOLITAIRE && launcher_ladder ? "A solitaire climb: beat score targets, buy trinkets" :
                         card == CARD_SOLITAIRE && two_players ? "Solve together, one move each" : card_blurbs[card]);
    else
    {
        /* shorter than the menu blurbs, to fit three lines beside the art */
        static const char *const short_blurbs[] = {
            "Eat orbs to grow. Cut off rival snakes to make them crash.",
            "Eat smaller cells, split to catch prey and avoid giants.",
            "Break shapes and tanks, then upgrade your class.",
        };
        draw_setup_frame(covers[game], arena_names[game], short_blurbs[game]);
    }

    BoardSetup rows[SETUP_MAX_ROWS];
    unsigned count = launcher_setup_rows(game, board, card, two_players, value, rows);
#ifdef __3DS__
    setup_touch_count = count;
    setup_touch_focus = focus;
    bottom_screen_panel(setup_bottom_panel);
#endif
    setting_height = count == SETUP_MAX_ROWS ? 20 : count > 4 ? 22 : 24;
    int gap = count == SETUP_MAX_ROWS ? 21 : count > 4 ? 25 : 31, top = count >= 6 ? 76 : count > 4 ? 78 : 82;
    for (unsigned i = 0; i < count; ++i) {
        char text[20];
        const char *name = "", *shown = text;
        switch (rows[i]) {
        case BOARD_SETUP_MODE: name = "Players"; shown = two_players ? "2 players" : "1 player"; break;
        case BOARD_SETUP_DIFFICULTY:
            if (game == TITLE_CARDS) { name = "Bots"; snprintf(text, sizeof(text), "%u", value); }
            else { name = "Bot difficulty"; snprintf(text, sizeof(text), "Level %u / 10", value); }
            break;
        case CARD_SETUP_LEVEL: name = "Bot difficulty"; snprintf(text, sizeof(text), "Level %u / 10", color_level); break;
        case CARD_SETUP_SCORING: name = "Scoring"; shown = low_score ? "Lowest total" : "First to 500"; break;
        case SETUP_CARD_SPEED: name = "Card speed"; shown = arcade_options.fast_cards ? "Fast" : "Normal"; break;
        case SETUP_WARNINGS: name = "Warnings"; shown = arcade_options.board_warnings ? "On" : "Off"; break;
        case SETUP_THEME: name = "Board theme"; shown = board_theme_names[arcade_options.board_theme]; break;
        case SETUP_CHESS_PRESET: name = "Clock preset"; shown = chess_preset_name(launcher_chess_control); break;
        case SETUP_CHESS_TIME:
            name = "Clock";
            if (!launcher_chess_control.minutes) shown = "Untimed";
            else snprintf(text, sizeof(text), "%u min", (unsigned)launcher_chess_control.minutes);
            break;
        case SETUP_CHESS_INCREMENT:
            name = "Increment";
            snprintf(text, sizeof(text), "+%u sec", (unsigned)launcher_chess_control.increment);
            break;
        case SETUP_ARENA_LEVEL: name = "Difficulty"; shown = difficulty_names[difficulty]; break;
        case SETUP_KILL_FEED: name = "Kill feed"; shown = arcade_options.kill_feed ? "On" : "Off"; break;
        case CARD_SETUP_LADDER: name = "Mode"; shown = card_sol_mode_name((SolMode)launcher_sol_mode); break;
        default: break;
        }
        draw_setting(196, top + (int)i * gap, 256, name, shown, rows[i] == focus);
#ifdef __3DS__
        setup_touch_rows[i].name = name;
        setup_touch_rows[i].row = rows[i];
        snprintf(setup_touch_rows[i].value, sizeof(setup_touch_rows[i].value), "%s", shown);
#endif
    }
    /* a plain line on the focused option, or the pass-and-play note */
    const char *note = focus >= 0 && focus < (int)(sizeof(about) / sizeof(about[0])) ? about[focus] : NULL;
    if (!note && game == TITLE_BOARDS && two_players) note = "Pass the " CONSOLE_NAME " between turns";
    if (game == TITLE_CARDS && card == CARD_SOLITAIRE && launcher_ladder) {
        /* how the Ladder plays, in six lines */
        ui_wrap(200, top + (int)count * gap + 2, 248, 6, UI_MUTED,
                     "Climb 8 tiers of 3 deals, each with a score target. Cards sent home give pips; "
                     "turning hidden cards, suit streaks and empty columns give heat. " TRIANGLE_NAME ", or "
                     "turning the stock over, cashes in pips x heat: 3 passes a deal. Beat the target, "
                     "then spend marks on trinkets. Miss it and the run ends.");
    } else if (game == TITLE_CARDS && card == CARD_SOLITAIRE && focus == CARD_SETUP_LADDER) {
        ui_wrap(200, top + (int)count * gap + 2, 248, 4, UI_MUTED, card_sol_mode_about((SolMode)launcher_sol_mode));
    } else if (note && game == TITLE_BOARDS && board == BOARD_TITLE_CHESS && count >= 6) {
        ui_wrap(30, 205, 142, 2, UI_MUTED, note);
    } else if (note) {
        ui_wrap(200, top + (int)count * gap + 4, 248, 1, UI_MUTED, note);
    }
    setting_height = 24;
    control_guide(246, (const ControlHint[]){
        {BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_DPAD_HORIZONTAL, "Adjust"},
        {BUTTON_CONFIRM, "Play"}, {BUTTON_BACK, "Back"}
    }, 4);
}

static void draw_quit_confirmation(bool back_focused)
{
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(6, 9, 13));
    ui_panel(96, 83, 288, 105);
    ui_center(WIDTH / 2, 99, 2, UI_TEXT, "Close Roadtrip?");
    ui_center(WIDTH / 2, 123, 1, UI_MUTED, "Your settings are saved.");
    ui_action(108, 145, 130, 30, "Close app", BUTTON_CONFIRM, !back_focused);
    ui_action(244, 145, 128, 30, "Back", BUTTON_BACK, back_focused);
    if (HINT_STRIP_SHOWN) rect(0, 240, WIDTH, HEIGHT - 240, RGB(14, 20, 28));
    control_guide(246, (const ControlHint[]){
        {BUTTON_DPAD_HORIZONTAL, "Choose"}, {BUTTON_CONFIRM, "Select"}, {BUTTON_BACK, "Back"}
    }, 3);
}

#ifdef __3DS__
static bool initial_font_focused;

static void initial_settings_bottom_panel(int top, int bottom)
{
    int height = (bottom - top - 12) / 2;
    if (height > 40) height = 40;
    draw_touch_setting(top + 6, height, "Language", language_names[ui_language],
                       !initial_font_focused, LAUNCHER_TOUCH_INITIAL);
    draw_touch_setting(top + 12 + height, height, "Reading font",
                       ui_font_preference == UI_FONT_DYSLEXIC ? "OpenDyslexic" : "Normal",
                       initial_font_focused, LAUNCHER_TOUCH_INITIAL + 3);
}
#endif

void launcher_draw_initial_settings(bool font_focused)
{
#ifdef __3DS__
    initial_font_focused = font_focused;
    bottom_screen_caption("Settings");
    bottom_screen_panel(initial_settings_bottom_panel);
#endif
    rect(0, 0, WIDTH, HEIGHT, UI_BG);
    ui_panel(34, 20, WIDTH - 68, 211);
    ui_center(WIDTH / 2, 34, 2, UI_TEXT, "Choose a language and reading font");
    draw_setting(52, 63, WIDTH - 104, "Language", language_names[ui_language], !font_focused);
    draw_setting(52, 93, WIDTH - 104, "Reading font",
                 ui_font_preference == UI_FONT_DYSLEXIC ? "OpenDyslexic" : "Normal", font_focused);
    ui_center(WIDTH / 2, 130, 1, UI_MUTED, "OpenDyslexic gives letters heavier bottoms and distinct shapes");
    ui_center(WIDTH / 2, 145, 1, UI_MUTED, "to help some people with dyslexia tell them apart.");
    ui_panel(54, 167, WIDTH - 108, 32);
    ui_center(WIDTH / 2, 177, 1, UI_TEXT, "The quick brown fox jumps over the lazy dog.");
    const char *note = ui_language == LANG_CHINESE || ui_language == LANG_HINDI || ui_language == LANG_ARABIC
                     ? "OpenDyslexic changes Latin text." : "You can change these in Settings.";
    ui_center(WIDTH / 2, 211, 1, UI_MUTED, note);
    control_guide(246, (const ControlHint[]){
        {BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_DPAD_HORIZONTAL, "Adjust"},
        {BUTTON_CONFIRM, "Continue"},
    }, 3);
}

static const char *const option_names[] = {"Music", "Sound effects", "Reading font", "Language"};

static const char *option_value(TitleOption option)
{
    switch (option) {
    case TITLE_MUSIC: return audio_music_enabled() ? "On" : "Off";
    case TITLE_EFFECTS: return audio_effects_enabled() ? "On" : "Off";
    case TITLE_FONT: return ui_font_preference == UI_FONT_DYSLEXIC ? "OpenDyslexic" : "Normal";
    default: return language_names[ui_language];
    }
}

#ifdef __3DS__
static TitleOption bottom_option;

static void options_bottom_panel(int top, int bottom)
{
    int row_height = (bottom - top - 8) / TITLE_OPTION_COUNT;
    for (int i = 0; i < TITLE_OPTION_COUNT; ++i) {
        int y = top + 4 + i * row_height;
        draw_touch_setting(y, row_height - 4, option_names[i], option_value((TitleOption)i),
                           i == (int)bottom_option, LAUNCHER_TOUCH_OPTION + i * 3);
    }
}
#endif

static void draw_options(TitleOption option)
{
    static const char *const about[] = {
        "Background music in menus and games", "Sounds for moves, hits and menus",
        "OpenDyslexic uses heavier bottoms and distinct letter shapes", "Choose your language",
    };
    ui_panel(64, 42, 352, 190);
    label(92, 55, 2, UI_TEXT, "Settings");
    ui_wrap(92, 79, 294, 2, sky, about[option]);
    for (int i = 0; i < TITLE_OPTION_COUNT; ++i)
        draw_setting(88, 105 + i * 30, 304, option_names[i], option_value((TitleOption)i), i == (int)option);
#ifdef __3DS__
    bottom_option = option;
    bottom_screen_caption("Settings");
    bottom_screen_panel(options_bottom_panel);
#endif
}

/* ---- Corner buttons: settings and trophies ---- */

static int header_focus = -1, trophy_cursor = -1;

void launcher_set_header(int focus, int trophies)
{
    header_focus = focus;
    trophy_cursor = trophies;
}

static void cog(int cx, int cy, Color color, Color hole)
{
    /* eight teeth round a wheel, with a hole in the middle */
    static const int8_t teeth[8][2] = {{0,-6},{4,-4},{6,0},{4,4},{0,6},{-4,4},{-6,0},{-4,-4}};
    for (int i = 0; i < 8; ++i) rect(cx + teeth[i][0] - 1, cy + teeth[i][1] - 1, 3, 3, color);
    disk(cx, cy, 5, color);
    disk(cx, cy, 2, hole);
}

static void header_button(int x, bool focused, bool open, int icon)
{
    const int w = 26, h = 22, y = 4;
    Color face = focused ? RGB(56, 92, 124) : open ? RGB(40, 62, 82) : RGB(18, 27, 37);
    rect(x + 1, y, w - 2, h, face);
    rect(x, y + 1, w, h - 2, face);
    if (focused) {
        rect(x + 1, y, w - 2, 1, sky);
        rect(x + 1, y + h - 1, w - 2, 1, sky);
        rect(x, y + 1, 1, h - 2, sky);
        rect(x + w - 1, y + 1, 1, h - 2, sky);
    }
    Color ink = focused || open ? UI_TEXT : UI_MUTED;
    if (icon == 2) ui_center(x + w / 2, y + 3, 2, ink, "?");
    else if (icon == 1) achievement_icon(x + 6, y + 4, true);
    else cog(x + w / 2, y + h / 2, ink, face);
}

static void draw_header_buttons(bool options_open)
{
    header_button(WIDTH - 96, header_focus == 0, options_open, 0);
    header_button(WIDTH - 66, header_focus == 1, trophy_cursor >= 0, 1);
    header_button(WIDTH - 36, header_focus == 2, false, 2);
}

/* The trophy case: every achievement in a panel over the launcher. */
#ifdef __3DS__
/* The 3DS's lower screen on the trophy list: the one in focus, large. */
static unsigned trophy_focus;

static void trophy_bottom_panel(int top, int bottom)
{
    (void)bottom;
    const AchievementInfo *info = achievement_info((Achievement)trophy_focus);
    bool open = achievement_unlocked((Achievement)trophy_focus);
    bottom_box(10, top + 6, BOTTOM_W - 20, 112);
    achievement_icon(22, top + 20, open);
    label(46, top + 16, 2, open ? UI_TEXT : UI_MUTED, info->name);
    label(46, top + 38, 1, sky, info->game);
    ui_wrap(22, top + 58, BOTTOM_W - 44, 3, open ? UI_TEXT : UI_MUTED, info->detail);
    ui_center(BOTTOM_W / 2, top + 100, 1, open ? RGB(240, 192, 100) : RGB(120, 132, 140), open ? "Unlocked" : "Locked");
    char text[40];
    unsigned done = achievements_unlocked_count();
    snprintf(text, sizeof(text), "%u of %u unlocked", done, (unsigned)ACH_COUNT);
    ui_center(BOTTOM_W / 2, top + 128, 1, UI_MUTED, text);
    rect(40, top + 142, BOTTOM_W - 80, 5, RGB(13, 20, 29));
    rect(40, top + 142, (BOTTOM_W - 80) * (int)done / ACH_COUNT, 5, RGB(240, 192, 100));
}
#endif

static void draw_trophies(unsigned cursor)
{
#ifdef __3DS__
    trophy_focus = cursor;
    bottom_screen_panel(trophy_bottom_panel);
#endif
    half_tint_rect(0, 31, WIDTH, HEIGHT - 31, RGB(4, 6, 9));
    ui_panel(10, 36, 460, 204);
    label(24, 44, 2, UI_TEXT, "Trophies");
    unsigned done = achievements_unlocked_count();
    char text[40];
    snprintf(text, sizeof(text), "%u of %u unlocked", done, (unsigned)ACH_COUNT);
    const int bar_x = 300, bar_w = 150;
    label(bar_x - 12 - label_width(1, text), 50, 1, UI_MUTED, text);
    rect(bar_x, 52, bar_w, 5, RGB(13, 20, 29));
    rect(bar_x, 52, bar_w * (int)done / ACH_COUNT, 5, RGB(240, 192, 100));
    /* two columns, four rows in view, scrolled to keep the cursor shown */
    enum { COLUMNS = 2, ROWS = 4, CARD_W = 212, CARD_H = 34, GAP = 5 };
    const unsigned total_rows = (ACH_COUNT + COLUMNS - 1) / COLUMNS;
    unsigned row = cursor / COLUMNS;
    unsigned top = row < 1 ? 0 : row - 1;
    if (top + ROWS > total_rows) top = total_rows - ROWS;
    for (unsigned r = 0; r < ROWS; ++r) {
        for (unsigned c = 0; c < COLUMNS; ++c) {
            unsigned id = (top + r) * COLUMNS + c;
            if (id >= ACH_COUNT) continue;
            int x = 20 + (int)c * (CARD_W + 8), y = 72 + (int)r * (CARD_H + GAP);
            bool open = achievement_unlocked((Achievement)id), focused = id == cursor;
            const AchievementInfo *info = achievement_info((Achievement)id);
            ui_card(x, y, CARD_W, CARD_H, focused);
            achievement_icon(x + 12, y + 10, open);
            int tag = label_width(1, info->game);
            if (tag > 65) tag = 65;
            ui_label_fit(x + 34, y + 6, CARD_W - 50 - tag, open ? UI_TEXT : UI_MUTED, info->name);
            ui_label_fit(x + CARD_W - 10 - tag, y + 6, tag, open ? sky : RGB(98, 112, 122), info->game);
            ui_label_fit(x + 34, y + 19, CARD_W - 44, open ? UI_MUTED : RGB(120, 132, 140), info->detail);
        }
    }
    int track_y = 72, track_h = ROWS * (CARD_H + GAP) - GAP;
    rect(458, track_y, 3, track_h, RGB(13, 20, 29));
    rect(458, track_y + track_h * (int)top / (int)total_rows, 3, track_h * ROWS / (int)total_rows, line);
    control_guide(246, (const ControlHint[]){
        {BUTTON_DPAD, "Browse"}, {BUTTON_BACK, "Close"}
    }, 2);
}

#ifdef __3DS__
/* The 3DS's lower screen while browsing: the tabs and the six covers of the
 * open one, to touch. Zones: LAUNCHER_TOUCH_TAB + tab, and 0..5 for covers. */
static unsigned bottom_tab;
static int bottom_focus;

static void launcher_bottom_panel(int top, int bottom)
{
    static const char *const names[] = {"Web", "Board", "Card", "Puzzles"};
    const int tab_w = 75, tab_h = 22, tab_x = (BOTTOM_W - LAUNCHER_TAB_COUNT * tab_w - 12) / 2;
    for (unsigned i = 0; i < LAUNCHER_TAB_COUNT; ++i) {
        int x = tab_x + (int)i * (tab_w + 4);
        bool active = i == bottom_tab;
        rect(x, top + 2, tab_w, tab_h, active ? UI_ACCENT : UI_BORDER);
        rect(x + 1, top + 3, tab_w - 2, tab_h - 2, active ? UI_FOCUS : UI_CARD);
        ui_center_fit(x + tab_w / 2, top + 9, tab_w - 8, active ? UI_TEXT : UI_MUTED, names[i]);
        bottom_touch_zone(x, top + 2, tab_w, tab_h, LAUNCHER_TOUCH_TAB + (int)i);
    }
    int grid_top = top + tab_h + 8, room = bottom - grid_top;
    int cover_h = (room - 6) / 2, cover_w = cover_h * 2;
    if (cover_w > 96) { cover_w = 96; cover_h = 48; }
    bool puzzles = bottom_tab == LAUNCHER_PUZZLE_TAB;
    int columns = puzzles ? 2 : 3;
    int gap = (BOTTOM_W - columns * cover_w) / (columns + 1);
    int cover_top = puzzles ? grid_top + (room - 2 * cover_h - 6) / 2 : grid_top;
    int count = puzzles ? LAUNCHER_PUZZLE_COUNT : 6;
    for (int i = 0; i < count; ++i) {
        int x = gap + (i % columns) * (cover_w + gap), y = cover_top + (i / columns) * (cover_h + 6);
        if (puzzles && i == PUZZLE_COUNT) {
            gem_cover(x, y, cover_w, cover_h, i == bottom_focus);
            bottom_touch_zone(x, y, cover_w, cover_h, i);
            continue;
        }
        const Color *art = puzzles ? puzzle_covers[i] :
                           bottom_tab == 1 ? board_covers[i] : bottom_tab == 2 ? card_covers[i] :
                           i == 3 ? blocks_cover() : i == 4 ? runner_cover() : i == 5 ? slant_cover() : covers[i];
        if (i == bottom_focus) {
            rect(x - 3, y - 3, cover_w + 6, cover_h + 6, RGB(120, 190, 240));
            rect(x - 2, y - 2, cover_w + 4, cover_h + 4, RGB(236, 248, 255));
        } else {
            rect(x - 1, y - 1, cover_w + 2, cover_h + 2, line);
        }
        blit_cpu_image_scaled(x, y, cover_w, cover_h, COVER_W, COVER_H, art);
        bottom_touch_zone(x - 3, y - 3, cover_w + 6, cover_h + 6, i);
    }
}
#endif

void launcher_draw(TitleGame game, BoardTitle board, CardTitle card, unsigned setup_value,
                   Difficulty difficulty, TitleOption option, QuitPrompt quit, BoardSetup setup, bool two_players,
                   unsigned card_level, bool low_score)
{
    bool board_tab = game == TITLE_BOARDS, card_tab = game == TITLE_CARDS;
    bool puzzle_tab = game >= TITLE_COLOR_PATHS;
    int puzzle = puzzle_tab ? game - TITLE_COLOR_PATHS : 0;
    unsigned tab = puzzle_tab ? LAUNCHER_PUZZLE_TAB : card_tab ? 2 : board_tab ? 1 : 0;
    draw_backdrop();
    rect(0, 0, WIDTH, 30, header);
    rect(0, 30, WIDTH, 1, line);
    label(16, 6, 2, UI_TEXT, "Roadtrip");
    draw_status();
    draw_header_buttons(option != TITLE_OPTIONS_CLOSED);
    if (option == TITLE_OPTIONS_CLOSED && setup == BOARD_SETUP_CLOSED) draw_tabs(tab);
    if (trophy_cursor >= 0) {
        draw_trophies((unsigned)trophy_cursor);
        return;
    }

    if (setup != BOARD_SETUP_CLOSED) {
        draw_game_setup(game, board, card, setup_value, setup, two_players, card_level, low_score, difficulty);
        return;
    }
    if (option != TITLE_OPTIONS_CLOSED) {
        draw_options(option);
        control_guide(246, (const ControlHint[]){
            {BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_DPAD_HORIZONTAL, "Adjust"},
            {BUTTON_CONFIRM, "Change"}, {BUTTON_BACK, "Close"}
        }, 4);
        return;
    }
#ifdef __3DS__
    if (quit == QUIT_CLOSED && !save_panel_is_open()) {
        bottom_tab = tab;
        bottom_focus = puzzle_tab ? puzzle : card_tab ? (int)card : board_tab ? (int)board :
                       game == TITLE_BLOCKS ? 3 : game == TITLE_RUNNER ? 4 : game == TITLE_SLANT ? 5 : (int)game;
        bottom_screen_panel(launcher_bottom_panel);
    }
#endif
    if (puzzle_tab) {
        for (int i = 0; i < LAUNCHER_PUZZLE_COUNT; ++i) {
            int x = 86 + (i % 2) * 168, y = 70 + (i / 2) * 77;
            if (i == PUZZLE_COUNT) gem_cover(x, y, COVER_W, COVER_H, i == puzzle);
            else draw_cover(x, y, puzzle_covers[i], i == puzzle);
        }
        const Game *chosen = puzzle == PUZZLE_COUNT ? &gem_game : &puzzle_games[puzzle];
        draw_focus_line(226, chosen->name, chosen->description, NULL);
    } else if (card_tab) draw_card_collection(card);
    else if (board_tab) draw_board_collection(board);
    else draw_arenas(game, difficulty);
    control_guide(246, (const ControlHint[]){
        {BUTTON_START, "Tutorials"}, {BUTTON_CONFIRM, "Select"},
        {BUTTON_TRIANGLE, "Settings"}, {BUTTON_SQUARE, "Trophies"}, {BUTTON_SELECT, "Saves"},
        {BUTTON_BACK, "Quit"}
    }, 6);
    if (quit != QUIT_CLOSED) draw_quit_confirmation(quit == QUIT_FOCUS_BACK);
}

#ifdef __3DS__
/* The one-line description the menu shows for the running game, for the
 * 3DS's lower screen. */
const char *launcher_blurb(const Game *game)
{
    const Game *const arena[] = {&coil_game, &mote_game, &tank_game, &blocks_game, &runner_game, &slant_game};
    for (unsigned i = 0; i < sizeof(arena) / sizeof(*arena); ++i)
        if (game == arena[i]) return arena_short[i];
    if (game == &board_game) return board_blurbs[board_current_title()];
    if (game == &card_game) return card_blurbs[card_current_title()];
    return game->description;
}
#endif

/* The page order matches the launcher tabs and their cover order. */
typedef struct {
    const char *name, *rules;
    ControlHint controls[4];
    unsigned count;
} Tutorial;

static const Tutorial tutorials[] = {
    {"Slither", "Eat orbs to grow. Cut off rival snakes and keep your head clear of their bodies.",
     {{BUTTON_DIRECTION, "Steer"}, {BUTTON_CONFIRM, "Boost"}}, 2},
    {"Agar", "Eat smaller cells and avoid bigger ones. Splitting helps you catch rivals. Ejected mass can feed blooms.",
     {{BUTTON_DIRECTION, "Move"}, {BUTTON_CONFIRM, "Split"}, {BUTTON_SQUARE, "Eject"}}, 3},
    {"Diep", "Break shapes and defeat tanks to level up. Spend stat points and switch builds as you unlock upgrades.",
     {{BUTTON_STICK, "Move"}, {BUTTON_DPAD, "Aim"}, {BUTTON_CONFIRM, "Fire"}, {BUTTON_SQUARE, "Upgrade"}}, 4},
    {"Blockburst", "Place pieces to fill complete rows or columns. The round ends when no remaining piece fits.",
     {{BUTTON_DPAD, "Move"}, {BUTTON_CONFIRM, "Place"}, {BUTTON_R, "Next piece"}}, 3},
    {"Voidrun", "Run through the tunnel, jump over gaps, and move onto the walls to avoid obstacles.",
     {{BUTTON_DPAD_HORIZONTAL, "Move"}, {BUTTON_CONFIRM, "Jump"}}, 2},
    {"Slant", "Steer down the slope. Stay on the track and line up with ramps to clear gaps.",
     {{BUTTON_DPAD_HORIZONTAL, "Steer"}}, 1},
    {"Chess", "Select a piece, then a legal destination. Checkmate wins. Set a clock preset before play and use Rematch to play again with the same settings.",
     {{BUTTON_DPAD, "Move cursor"}, {BUTTON_CONFIRM, "Select / move"}, {BUTTON_L, "Review"}, {BUTTON_R, "Live"}}, 4},
    {"Checkers", "Move diagonally and jump enemy pieces. Continue a capture when another jump is available. Reach the far side to crown a king.",
     {{BUTTON_DPAD, "Move cursor"}, {BUTTON_CONFIRM, "Select / move"}, {BUTTON_TRIANGLE, "View"}}, 3},
    {"Xiangqi", "Threaten the opposing general. Cannons need one piece between them and a capture. Generals cannot face each other along an open file.",
     {{BUTTON_DPAD, "Move cursor"}, {BUTTON_CONFIRM, "Select / move"}}, 2},
    {"Go", "Place stones on intersections and surround territory. A group with no empty adjacent points is captured. Two passes end the game.",
     {{BUTTON_DPAD, "Move cursor"}, {BUTTON_CONFIRM, "Place"}, {BUTTON_SQUARE, "Pass"}}, 3},
    {"Shogi", "Checkmate the opposing king. You can promote pieces near the far end and drop captured pieces back onto the board.",
     {{BUTTON_DPAD, "Move cursor"}, {BUTTON_CONFIRM, "Select / move"}, {BUTTON_SQUARE, "Drop"}}, 3},
    {"Reversi", "Place a disc so it brackets an unbroken line of opposing discs. Those discs flip to your color. The most discs wins.",
     {{BUTTON_DPAD, "Move cursor"}, {BUTTON_CONFIRM, "Place"}}, 2},
    {"Solitaire", "Build suit piles from ace to king. On the table, stack cards in descending order with alternating colors.",
     {{BUTTON_DPAD, "Move cursor"}, {BUTTON_CONFIRM, "Select"}, {BUTTON_SQUARE, "Quick move"}, {BUTTON_TRIANGLE, "Undo"}}, 4},
    {"21", "Get closer to 21 than the dealer without going over. Picture cards count as ten. An ace counts as one or eleven.",
     {{BUTTON_CONFIRM, "Hit"}, {BUTTON_SQUARE, "Stand"}}, 2},
    {"Go Fish", "Ask another player for a rank you hold. Collect four cards of a rank to score a book. If the player has none, draw a card.",
     {{BUTTON_DPAD_HORIZONTAL, "Card"}, {BUTTON_DPAD_VERTICAL, "Seat"}, {BUTTON_CONFIRM, "Ask"}}, 3},
    {"Poker", "Mark up to three cards to replace, then draw. The strongest five-card hand wins.",
     {{BUTTON_DPAD_HORIZONTAL, "Card"}, {BUTTON_CONFIRM, "Mark"}, {BUTTON_SQUARE, "Draw / keep"}}, 3},
    {"UNO", "Match the color, number, or symbol. Draw when you cannot play and call UNO as you go down to one card.",
     {{BUTTON_DPAD_HORIZONTAL, "Card"}, {BUTTON_CONFIRM, "Play"}, {BUTTON_SQUARE, "Draw"}, {BUTTON_TRIANGLE, "Call UNO"}}, 4},
    {"Cheat", "Play cards face down and claim the required rank. Challenge a claim you think is false. The loser of the challenge takes the pile.",
     {{BUTTON_DPAD_HORIZONTAL, "Card"}, {BUTTON_CONFIRM, "Mark"}, {BUTTON_SQUARE, "Claim"}, {BUTTON_TRIANGLE, "Challenge"}}, 4},
    {"Color Paths", "Join matching endpoints and fill every square without crossing paths. On 3DS, trace paths on the touch screen.",
     {{BUTTON_DPAD, "Move cursor"}, {BUTTON_CONFIRM, "Select / finish"}, {BUTTON_SQUARE, "Undo"}, {BUTTON_L, "Tools"}}, 4},
    {"Mahjong Match", "Match identical tiles. A tile is free when nothing covers it and at least one side is open.",
     {{BUTTON_DPAD, "Move cursor"}, {BUTTON_CONFIRM, "Match"}, {BUTTON_SQUARE, "Undo"}, {BUTTON_L, "Tools"}}, 4},
    {"Crate Shift", "Push each crate onto a goal. You can push one crate at a time. Use Undo if you trap a crate against a wall.",
     {{BUTTON_DPAD, "Move"}, {BUTTON_SQUARE, "Undo"}, {BUTTON_SELECT, "Undo last push"}, {BUTTON_L, "Tools"}}, 4},
    {"Bedazzled", "Swap adjacent gems to make a line of three. Matches of four or more make powered gems.",
     {{BUTTON_DPAD, "Move"}, {BUTTON_CONFIRM, "Select / swap"}, {BUTTON_SQUARE, "Hint"}, {BUTTON_L, "Game modes"}}, 4},
};
_Static_assert(sizeof(tutorials) / sizeof(tutorials[0]) == TUTORIAL_COUNT, "Tutorial count");

#ifdef __3DS__
static unsigned tutorial_page;
static void tutorial_bottom_panel(int top, int bottom)
{
    static const char *const categories[] = {"Web Games", "Board Games", "Card Games", "Puzzles"};
    for (unsigned i = 0; i < LAUNCHER_TAB_COUNT; ++i) {
        int x = 8 + (int)(i % 2) * 154, y = top + 6 + (int)(i / 2) * 31;
        bool selected = tutorial_page / 6 == i;
        ui_card(x, y, 150, 28, selected);
        ui_center_fit(x + 75, y + 9, 134, UI_TEXT, categories[i]);
        bottom_touch_zone(x, y, 150, 28, LAUNCHER_TUTORIAL_TAB + (int)i);
    }
    if (bottom - top >= 113)
        ui_center_fit(BOTTOM_W / 2, top + 86, BOTTOM_W - 24, UI_ACCENT, tutorials[tutorial_page].name);
}
#endif

void launcher_draw_tutorial(unsigned page)
{
    const Tutorial *guide = &tutorials[page];
#ifdef __3DS__
    tutorial_page = page;
    bottom_screen_panel(tutorial_bottom_panel);
#endif
    draw_backdrop();
    rect(0, 0, WIDTH, 32, header);
    label(16, 8, 2, UI_TEXT, "Tutorials");
    char number[24];
    snprintf(number, sizeof(number), "Page %u / %u", page + 1, (unsigned)TUTORIAL_COUNT);
    ui_label_fit(WIDTH - 118, 11, 104, UI_MUTED, number);
    ui_panel(16, 44, WIDTH - 32, 188);
    label(30, 56, 2, UI_TEXT, guide->name);
    ui_wrap(30, 85, WIDTH - 60, 4, UI_TEXT, guide->rules);
    label(30, 139, 1, UI_ACCENT, "Controls");
    for (unsigned i = 0; i < guide->count; ++i) {
        int x = 30 + (int)(i % 2) * 220, y = 156 + (int)(i / 2) * 21;
        int width = button_icon(x, y, guide->controls[i].button, UI_TEXT);
        ui_label_fit(x + width + 5, y + 3, 208 - width, UI_TEXT, guide->controls[i].action);
    }
    prompt(30, 202, BUTTON_START, UI_MUTED, "Pause");
    control_guide(246, (const ControlHint[]){
        {BUTTON_DPAD_LEFT, "Previous"}, {BUTTON_DPAD_RIGHT, "Next"}, {BUTTON_BACK, "Close"}
    }, 3);
}
