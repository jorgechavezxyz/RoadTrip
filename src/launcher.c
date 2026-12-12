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
#ifdef __3DS__
#include "platform_3ds.h"
#endif
#include "board_cover_art.h"
#include "card_cover_art.h"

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
    int x = WIDTH - 78 - label_width(1, clock); /* left of the corner buttons */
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

/* Draw text wrapped to `width`, at most `lines` lines; returns the lines used. */
static int draw_wrapped(int x, int y, int width, int lines, Color color, const char *text)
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
    static const char *const names[] = {"Web Games", "Board Games", "Card Games"};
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
    label(x + (selected ? 16 : 12), y + pad, 1, selected ? UI_TEXT : UI_MUTED, name);
    int center = x + w - 66, width = label_width(1, value);
    label(center - width / 2, y + pad, 1, selected ? sky : UI_TEXT, value);
    if (selected) {
        button_icon(center - 60, y + pad - 3, BUTTON_DPAD_LEFT, sky);
        button_icon(center + 46, y + pad - 3, BUTTON_DPAD_RIGHT, sky);
    }
}

/* Game art and description on the left, settings on the right. */
#ifdef __3DS__
/* The 3DS's lower screen on a setup screen: the game, its cover and what it is. */
static struct { const Color *art; const char *name, *blurb; } setup_shown;

static void setup_bottom_panel(int top, int bottom)
{
    (void)bottom;
    int x = (BOTTOM_W - COVER_W) / 2;
    rect(x - 2, top + 6, COVER_W + 4, COVER_H + 4, RGB(120, 190, 240));
    blit_cpu_image(x, top + 8, COVER_W, COVER_H, setup_shown.art);
    ui_center(BOTTOM_W / 2, top + 86, 2, UI_TEXT, setup_shown.name);
    draw_wrapped(24, top + 108, BOTTOM_W - 48, 3, UI_MUTED, setup_shown.blurb);
}
#endif

static void draw_setup_frame(const Color *art, const char *name, const char *blurb)
{
#ifdef __3DS__
    setup_shown.art = art;
    setup_shown.name = name;
    setup_shown.blurb = blurb;
    bottom_screen_panel(setup_bottom_panel);
#endif
    ui_panel(16, 68, 448, 160);
    rect(28, 80, COVER_W + 4, COVER_H + 4, sky);
    blit_cpu_image(30, 82, COVER_W, COVER_H, art);
    label(30, 162, 2, UI_TEXT, name);
    draw_wrapped(30, 186, 142, 3, UI_MUTED, blurb);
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
    setting_height = count > 4 ? 22 : 24;
    int gap = count > 4 ? 25 : 31, top = count > 4 ? 78 : 82;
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
    }
    /* a plain line on the focused option, or the pass-and-play note */
    const char *note = focus >= 0 && focus < (int)(sizeof(about) / sizeof(about[0])) ? about[focus] : NULL;
    if (!note && game == TITLE_BOARDS && two_players) note = "Pass the " CONSOLE_NAME " between turns";
    if (game == TITLE_CARDS && card == CARD_SOLITAIRE && launcher_ladder) {
        /* how the Ladder plays, in six lines */
        draw_wrapped(200, top + (int)count * gap + 2, 248, 6, UI_MUTED,
                     "Climb 8 tiers of 3 deals, each with a score target. Cards sent home give pips; "
                     "turning hidden cards, suit streaks and empty columns give heat. " TRIANGLE_NAME ", or "
                     "turning the stock over, cashes in pips x heat: 3 passes a deal. Beat the target, "
                     "then spend marks on trinkets. Miss it and the run ends.");
    } else if (game == TITLE_CARDS && card == CARD_SOLITAIRE && focus == CARD_SETUP_LADDER) {
        draw_wrapped(200, top + (int)count * gap + 2, 248, 4, UI_MUTED, card_sol_mode_about((SolMode)launcher_sol_mode));
    } else if (note && game == TITLE_BOARDS && board == BOARD_TITLE_CHESS && count == SETUP_MAX_ROWS) {
        draw_wrapped(30, 205, 142, 2, UI_MUTED, note);
    } else if (note) {
        draw_wrapped(200, top + (int)count * gap + 4, 248, 1, UI_MUTED, note);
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
    ui_action(108, 145, 130, 30, "Close app", BUTTON_START, !back_focused);
    ui_action(244, 145, 128, 30, "Back", BUTTON_BACK, back_focused);
    if (HINT_STRIP_SHOWN) rect(0, 240, WIDTH, HEIGHT - 240, RGB(14, 20, 28));
    control_guide(246, (const ControlHint[]){
        {BUTTON_DPAD_HORIZONTAL, "Choose"}, {BUTTON_CONFIRM, "Select"}, {BUTTON_BACK, "Back"}
    }, 3);
}

void launcher_draw_initial_settings(bool font_focused)
{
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

static void draw_options(TitleOption option)
{
    static const char *const names[] = {"Music", "Sound effects", "Reading font", "Language"};
    static const char *const about[] = {
        "Background music in menus and games", "Sounds for moves, hits and menus",
        "OpenDyslexic uses heavier bottoms and distinct letter shapes", "Choose your language",
    };
    const char *const values[] = {
        audio_music_enabled() ? "On" : "Off", audio_effects_enabled() ? "On" : "Off",
        ui_font_preference == UI_FONT_DYSLEXIC ? "OpenDyslexic" : "Normal", language_names[ui_language],
    };
    ui_panel(64, 56, 352, 177);
    label(92, 66, 2, UI_TEXT, "Settings");
    label(92, 88, 1, sky, about[option]);
    for (int i = 0; i < TITLE_OPTION_COUNT; ++i)
        draw_setting(88, 106 + i * 30, 304, names[i], values[i], i == (int)option);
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

static void header_button(int x, bool focused, bool open, bool trophy)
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
    if (trophy) achievement_icon(x + 6, y + 4, true);
    else cog(x + w / 2, y + h / 2, ink, face);
}

static void draw_header_buttons(bool options_open)
{
    header_button(WIDTH - 66, header_focus == 0, options_open, false);
    header_button(WIDTH - 36, header_focus == 1, trophy_cursor >= 0, true);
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
    draw_wrapped(22, top + 58, BOTTOM_W - 44, 3, open ? UI_TEXT : UI_MUTED, info->detail);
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
            label(x + 34, y + 6, 1, open ? UI_TEXT : UI_MUTED, info->name);
            int tag = label_width(1, info->game);
            label(x + CARD_W - 10 - tag, y + 6, 1, open ? sky : RGB(98, 112, 122), info->game);
            label(x + 34, y + 19, 1, open ? UI_MUTED : RGB(120, 132, 140), info->detail);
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
    static const char *const names[] = {"Web", "Board", "Card"};
    const int tab_w = 100, tab_h = 22, tab_x = (BOTTOM_W - 3 * tab_w - 8) / 2;
    for (unsigned i = 0; i < 3; ++i) {
        int x = tab_x + (int)i * (tab_w + 4);
        bool active = i == bottom_tab;
        rect(x, top + 2, tab_w, tab_h, active ? UI_ACCENT : UI_BORDER);
        rect(x + 1, top + 3, tab_w - 2, tab_h - 2, active ? UI_FOCUS : UI_CARD);
        ui_center(x + tab_w / 2, top + 9, 1, active ? UI_TEXT : UI_MUTED, names[i]);
        bottom_touch_zone(x, top + 2, tab_w, tab_h, LAUNCHER_TOUCH_TAB + (int)i);
    }
    int grid_top = top + tab_h + 8, room = bottom - grid_top;
    int cover_h = (room - 6) / 2, cover_w = cover_h * 2;
    if (cover_w > 96) { cover_w = 96; cover_h = 48; }
    int gap = (BOTTOM_W - 3 * cover_w) / 4;
    for (int i = 0; i < 6; ++i) {
        const Color *art = bottom_tab == 1 ? board_covers[i] : bottom_tab == 2 ? card_covers[i] :
                           i == 3 ? blocks_cover() : i == 4 ? runner_cover() : i == 5 ? slant_cover() : covers[i];
        int x = gap + (i % 3) * (cover_w + gap), y = grid_top + (i / 3) * (cover_h + 6);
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
    draw_backdrop();
    rect(0, 0, WIDTH, 30, header);
    rect(0, 30, WIDTH, 1, line);
    label(16, 6, 2, UI_TEXT, "Roadtrip");
    draw_status();
    draw_header_buttons(option != TITLE_OPTIONS_CLOSED);
    draw_tabs(card_tab ? 2 : board_tab ? 1 : 0);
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
            {BUTTON_BACK, "Close"}
        }, 3);
        return;
    }
#ifdef __3DS__
    if (quit == QUIT_CLOSED && !save_panel_is_open()) {
        bottom_tab = card_tab ? 2 : board_tab ? 1 : 0;
        bottom_focus = card_tab ? (int)card : board_tab ? (int)board :
                       game == TITLE_BLOCKS ? 3 : game == TITLE_RUNNER ? 4 : game == TITLE_SLANT ? 5 : (int)game;
        bottom_screen_panel(launcher_bottom_panel);
    }
#endif
    if (board_tab || card_tab) {
        if (card_tab) draw_card_collection(card);
        else draw_board_collection(board);
        control_guide(246, (const ControlHint[]){
            {BUTTON_DPAD, "Browse"}, {BUTTON_CONFIRM, "Select"},
            {BUTTON_TRIANGLE, "Settings"}, {BUTTON_SQUARE, "Trophies"}, {BUTTON_SELECT, "Saves"},
            {BUTTON_BACK, "Quit"}
        }, 6);
    } else {
        draw_arenas(game, difficulty);
        control_guide(246, (const ControlHint[]){
            {BUTTON_DPAD, "Browse"}, {BUTTON_CONFIRM, "Select"},
            {BUTTON_TRIANGLE, "Settings"}, {BUTTON_SQUARE, "Trophies"}, {BUTTON_SELECT, "Saves"},
            {BUTTON_BACK, "Quit"}
        }, 6);
    }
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
