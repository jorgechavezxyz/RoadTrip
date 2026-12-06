#include "launcher.h"
#include "audio.h"
#include <pspkernel.h>
#include <psppower.h>
#include <psprtc.h>
#include <stdio.h>

#include "launcher_art.h"
#include "board_cover_art.h"
#include "card_cover_art.h"

static const Color background = RGB(18, 27, 38);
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
    label(x, 14, 1, UI_MUTED, clock);
    if (battery >= 0 && battery <= 100) {
        char text[6];
        snprintf(text, sizeof(text), "%d%%", battery);
        x -= 12 + label_width(1, text);
        label(x, 14, 1, UI_TEXT, text);
        rect(x - 24, 13, 17, 9, UI_MUTED);
        rect(x - 23, 14, 15, 7, header);
        rect(x - 22, 15, (13 * battery + 50) / 100, 5, sky);
        rect(x - 7, 16, 2, 3, UI_MUTED);
    }
}

static void draw_tab(int x, const char *name, bool active)
{
    const int y = 39, width = 123, height = 26;
    rect(x + 5, y, width - 10, height, active ? sky : line);
    rect(x + 2, y + 2, width - 4, height - 2, active ? sky : line);
    rect(x, y + 5, width, height - 5, active ? sky : line);
    Color fill = active ? RGB(71, 110, 143) : header;
    rect(x + 5, y + 1, width - 10, height - 2, fill);
    rect(x + 3, y + 3, width - 6, height - 4, fill);
    rect(x + 1, y + 6, width - 2, height - 7, fill);
    ui_center(x + width / 2, y + 8, 1, active ? UI_TEXT : UI_MUTED, name);
}

static void draw_cover(int x, int y, const Color *art, bool active)
{
    if (active) {
        rect(x - 5, y - 3, COVER_W + 10, COVER_H + 6, RGB(48, 77, 104));
        rect(x - 3, y - 5, COVER_W + 6, COVER_H + 10, RGB(48, 77, 104));
    }
    rect(x - 2, y - 2, COVER_W + 4, COVER_H + 4, active ? sky : line);
    blit_cpu_image(x, y, COVER_W, COVER_H, art);
}

static void draw_arenas(TitleGame game, Difficulty difficulty)
{
    for (int i = TITLE_SLITHER; i <= TITLE_DIEP; ++i) {
        int x = 20 + i * 150;
        bool active = i == (int)game;
        draw_cover(x, 88, covers[i], active);
        ui_center(x + COVER_W / 2, 170, 1, active ? UI_TEXT : UI_MUTED, arena_descriptions[i]);
        if (active) rect(x + COVER_W / 2 - 9, 186, 18, 2, sky);
    }
    label(20, 211, 1, UI_MUTED, "Arena difficulty");
    label(108, 211, 1, sky, difficulty_names[difficulty]);
}

static void draw_board_collection(BoardTitle board)
{
    for (int i = 0; i < BOARD_TITLE_COUNT; ++i)
        draw_cover(20 + i % 3 * 150, 77 + i / 3 * 77, board_covers[i], i == (int)board);
}

static void draw_card_collection(CardTitle selected)
{
    for (int i = 0; i < CARD_TITLE_COUNT; ++i) {
        int x = 20 + (i % 3) * 150, y = 77 + (i / 3) * 80;
        bool active = i == (int)selected;
        if (active) {
            rect(x - 5, y - 3, CARD_COVER_W + 10, CARD_COVER_H + 6, RGB(44,74,99));
            rect(x - 3, y - 5, CARD_COVER_W + 6, CARD_COVER_H + 10, RGB(44,74,99));
        }
        rect(x - 3, y - 1, CARD_COVER_W + 6, CARD_COVER_H + 2, active ? sky : line);
        rect(x - 1, y - 3, CARD_COVER_W + 2, CARD_COVER_H + 6, active ? sky : line);
        blit_cpu_image(x,y,CARD_COVER_W,CARD_COVER_H,card_covers[i]);
    }
}

static void draw_setting(int y, const char *name, const char *value, bool selected)
{
    ui_card(117, y, 246, 25, selected);
    label(127, y + 8, 1, selected ? UI_TEXT : UI_MUTED, name);
    int center = 308, width = label_width(1, value);
    label(center - width / 2, y + 8, 1, selected ? sky : UI_MUTED, value);
    if (selected) {
        button_icon(250, y + 6, BUTTON_DPAD_LEFT, sky);
        button_icon(343, y + 6, BUTTON_DPAD_RIGHT, sky);
    }
}

static void draw_board_setup(BoardTitle board, unsigned level, BoardSetup setup, bool two_players)
{
    ui_panel(107, 82, 266, two_players ? 91 : 121);
    label(121, 94, 2, UI_TEXT, board_title_name(board));
    draw_setting(124, "Players", two_players ? "2 players" : "1 player", setup == BOARD_SETUP_MODE);
    if (!two_players) {
        char difficulty[19];
        snprintf(difficulty, sizeof(difficulty), "Level %u / 10", level);
        draw_setting(154, "Bot difficulty", difficulty, setup == BOARD_SETUP_DIFFICULTY);
    }
    control_guide(240, (const ControlHint[]){
        {BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_DPAD_HORIZONTAL, "Adjust"},
        {BUTTON_CONFIRM, "Play"}, {BUTTON_BACK, "Back"}
    } + (two_players ? 1 : 0), two_players ? 3 : 4);
}

static void draw_card_setup(CardTitle card, unsigned bots, BoardSetup setup, bool two_players,
                            unsigned level, bool low_score)
{
    bool solitaire = card == CARD_SOLITAIRE;
    bool color = card == CARD_COLOR;
    ui_panel(107, 75, 266, color ? 154 : 139);
    label(121, 84, 2, UI_TEXT, card_title_name(card));
    draw_setting(108, "Players", two_players ? "2 players" : "1 player", setup == BOARD_SETUP_MODE);
    if (!solitaire) {
        char value[10];
        snprintf(value, sizeof(value), "%u", bots);
        draw_setting(138, "Bots", value, setup == BOARD_SETUP_DIFFICULTY);
    }
    static const char *const variants[] = {"Klondike", "Dealer stands on 17", "Collect sets of four",
        "Five-card draw", "Match color or rank", "Claim a rank or call a bluff"};
    if (color) {
        char value[16];
        snprintf(value,sizeof(value),"Level %u / 10",level);
        if (bots) draw_setting(168,"Bot difficulty",value,setup == CARD_SETUP_LEVEL);
        draw_setting(bots ? 198 : 168,"Scoring",low_score ? "Lowest total" : "First to 500",
                     setup == CARD_SETUP_SCORING);
    } else {
        label(126, 190, 1, UI_MUTED, solitaire && two_players ? "Solve together, one move each" : variants[card]);
    }
    control_guide(240, (const ControlHint[]){
        {BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_DPAD_HORIZONTAL, "Adjust"},
        {BUTTON_CONFIRM, "Play"}, {BUTTON_BACK, "Back"}
    } + solitaire, solitaire ? 3 : 4);
}

static void draw_quit_confirmation(void)
{
    half_tint_rect(0, 0, WIDTH, HEIGHT, background);
    ui_panel(106, 83, 268, 105);
    ui_center(WIDTH / 2, 101, 2, UI_TEXT, "Close Pocket Arcade?");
    ui_action(118, 143, 120, 30, "Close app", BUTTON_CONFIRM, true);
    ui_action(244, 143, 118, 30, "Back", BUTTON_BACK, false);
}

static void draw_options(Difficulty difficulty, TitleOption option)
{
    static const char *const names[] = {"Arena difficulty", "Music", "Sound effects"};
    const char *const values[] = {
        difficulty_names[difficulty], audio_music_enabled() ? "On" : "Off",
        audio_effects_enabled() ? "On" : "Off"
    };
    ui_panel(107, 82, 266, 143);
    label(121, 93, 2, UI_TEXT, "Options");
    for (int i = 0; i < TITLE_OPTION_COUNT; ++i)
        draw_setting(121 + i * 30, names[i], values[i], i == (int)option);
}

void launcher_draw(TitleGame game, BoardTitle board, CardTitle card, unsigned setup_value,
                   Difficulty difficulty, TitleOption option, bool confirm_quit, BoardSetup setup, bool two_players,
                   unsigned card_level, bool low_score)
{
    bool board_tab = game == TITLE_BOARDS;
    rect(0, 0, WIDTH, HEIGHT, background);
    rect(0, 0, WIDTH, 30, header);
    rect(0, 29, WIDTH, 1, line);
    label(19, 6, 2, UI_TEXT, "Pocket Arcade");
    draw_status();
    bool card_tab = game == TITLE_CARDS;
    button_icon(24, 46, BUTTON_L, UI_MUTED);
    draw_tab(49, ".io Games", !board_tab && !card_tab);
    draw_tab(178, "Board Games", board_tab);
    draw_tab(307, "Card Games", card_tab);
    button_icon(442, 46, BUTTON_R, UI_MUTED);
    rect(0, 64, WIDTH, 1, line);

    if (setup != BOARD_SETUP_CLOSED) {
        if (card_tab) draw_card_setup(card, setup_value, setup, two_players, card_level, low_score);
        else draw_board_setup(board, setup_value, setup, two_players);
        return;
    }
    if (option != TITLE_OPTIONS_CLOSED) {
        draw_options(difficulty, option);
        control_guide(240, (const ControlHint[]){
            {BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_DPAD_HORIZONTAL, "Adjust"},
            {BUTTON_CONFIRM, "Change"}, {BUTTON_BACK, "Close"}
        }, 4);
        return;
    }
    if (board_tab || card_tab) {
        if (card_tab) draw_card_collection(card);
        else draw_board_collection(board);
        control_guide(240, (const ControlHint[]){
            {BUTTON_DPAD, "Browse"}, {BUTTON_CONFIRM, "Select"},
            {BUTTON_TRIANGLE, "Options"}, {BUTTON_BACK, "Quit"}
        }, 4);
    } else {
        draw_arenas(game, difficulty);
        control_guide(240, (const ControlHint[]){
            {BUTTON_DPAD_HORIZONTAL, "Browse"}, {BUTTON_CONFIRM, "Launch"},
            {BUTTON_TRIANGLE, "Options"}, {BUTTON_BACK, "Quit"}
        }, 4);
    }
    if (confirm_quit) draw_quit_confirmation();
}
