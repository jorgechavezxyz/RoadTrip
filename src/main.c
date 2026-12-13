#include "locale.h"
#include "celebrate.h"
#include "achievements.h"
#include "arcade.h"
#include "audio.h"
#include "launcher.h"
#include "blocks.h"
#include "runner.h"
#include "slant.h"
#include "board_bot.h"
#include "save_panel.h"
#include "bench.h"
#include "puzzles.h"
#include "gem_game.h"
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <pspctrl.h>
#include <pspkernel.h>
#include <psppower.h>
#include <psprtc.h>

#ifdef __3DS__
#include "platform_3ds.h"
#else
PSP_MODULE_INFO("Roadtrip", PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);
#endif

static const Game *const games[TITLE_GAME_COUNT] = {
    [TITLE_SLITHER] = &coil_game, [TITLE_AGAR] = &mote_game,
    [TITLE_DIEP] = &tank_game, [TITLE_BOARDS] = &board_game, [TITLE_CARDS] = &card_game,
    [TITLE_BLOCKS] = &blocks_game, [TITLE_RUNNER] = &runner_game, [TITLE_SLANT] = &slant_game,
    [TITLE_COLOR_PATHS] = &puzzle_games[PUZZLE_FLOW], [TITLE_MAHJONG] = &puzzle_games[PUZZLE_MAHJONG],
    [TITLE_CRATE_SHIFT] = &puzzle_games[PUZZLE_WAREHOUSE], [TITLE_BEDAZZLED] = &gem_game
};
static const unsigned dpad = PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT;

#ifndef __3DS__
static volatile bool psp_resumed;

static int power_callback(int arg1, int flags, void *arg)
{
    (void)arg1;
    (void)arg;
    if (flags & PSP_POWER_CB_RESUME_COMPLETE) psp_resumed = true;
    return 0;
}

static int exit_callback(int arg1, int arg2, void *arg)
{
    (void)arg1;
    (void)arg2;
    (void)arg;
    sceKernelExitGame();
    return 0;
}

static int callback_thread(SceSize args, void *arg)
{
    (void)args;
    (void)arg;
    int callback = sceKernelCreateCallback("Exit", exit_callback, NULL);
    if (callback >= 0)
        sceKernelRegisterExitCallback(callback);
    int power = sceKernelCreateCallback("Power", power_callback, NULL);
    if (power >= 0) scePowerRegisterCallback(-1, power);
    sceKernelSleepThreadCB();
    return 0;
}
#endif

static Input read_input(void)
{
    SceCtrlData pad;
    static Input last_input;
    if (sceCtrlPeekBufferPositive(&pad, 1) != 1) {
        Input input = last_input;
        input.pressed = 0;
        return input;
    }
    Input input = {
        .x = ((int)pad.Lx - 128) / 128.0f,
        .y = ((int)pad.Ly - 128) / 128.0f,
        .held = pad.Buttons,
        .pressed = pad.Buttons & ~last_input.held
    };
    if (input.x * input.x + input.y * input.y < 0.055f)
        input.x = input.y = 0;
    input.analog_x = input.x;
    input.analog_y = input.y;
    if (pad.Buttons & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT | PSP_CTRL_UP | PSP_CTRL_DOWN)) {
        input.x = !!(pad.Buttons & PSP_CTRL_RIGHT) - !!(pad.Buttons & PSP_CTRL_LEFT);
        input.y = !!(pad.Buttons & PSP_CTRL_DOWN) - !!(pad.Buttons & PSP_CTRL_UP);
    }
    last_input = input;
    return input;
}

unsigned menu_dpad_press(Input input)
{
    unsigned held = input.held & dpad;
    return (held & (held - 1)) == 0 ? held & input.pressed : 0;
}

static unsigned launcher_direction(Input input, bool *stick_held, unsigned *dpad_latched)
{
    unsigned held = input.held & dpad;
    float x = fabsf(input.analog_x), y = fabsf(input.analog_y);
    float deflection = fmaxf(x, y);
    if (deflection < 0.32f) *stick_held = false;
    if (!held) *dpad_latched = 0;
    if (held) {
        if (deflection >= 0.32f) *stick_held = true;
        /* A diagonal has no action. A different cardinal direction can
         * take over once the previous direction is released. */
        if ((held & (held - 1)) != 0 || held == *dpad_latched) return 0;
        *dpad_latched = held;
        return held;
    }
    if (*stick_held || deflection < 0.60f || fabsf(x - y) < 0.15f) return 0;
    *stick_held = true;
    return x > y ? (input.analog_x < 0 ? PSP_CTRL_LEFT : PSP_CTRL_RIGHT)
                 : (input.analog_y < 0 ? PSP_CTRL_UP : PSP_CTRL_DOWN);
}

#ifdef PERF_HUD
#include <stdio.h>
#include <pspdisplay.h>
#ifdef PERF_LOG
#include <string.h>
static uint32_t split_time[8];
static unsigned split_mask, play_marks;
static char perf_log[96 * 1024];
static size_t perf_log_used;
static unsigned perf_dropped_frames;
static const Game *log_game;
static const char *log_phase;
static unsigned log_frames, log_missed;
static uint32_t log_sum[3], log_peak[3], log_split[6];

void perf_split_mark(unsigned section)
{
    split_time[section] = sceKernelGetSystemTimeLow();
    split_mask |= 1u << section;
}

void perf_play_mark(unsigned flag)
{
    play_marks |= flag;
}

static void perf_read_splits(uint32_t out[6])
{
    for (unsigned i = 0; i < 6; ++i) {
        unsigned from = i + (i >= 3);
        out[i] = split_time[from + 1] - split_time[from];
    }
}

/* Each arena game times three drawing and three simulation sections. */
static const char *const *split_names(const Game *game)
{
    static const char *const coil[] = {"floor", "spark", "snake", "bots", "hit", "eat"};
    static const char *const mote[] = {"pool", "cells", "hud", "bots", "move", "eat"};
    static const char *const tank[] = {"shapes", "shots", "tanks", "bots", "ram", "hits"};
    return game == &coil_game ? coil : game == &mote_game ? mote : game == &tank_game ? tank : NULL;
}

static void perf_format_splits(char *out, size_t size, const Game *game, const uint32_t split[6],
                               const char *gap)
{
    const char *const *names = split_names(game);
    if (!names) {
        *out = 0;
        return;
    }
    snprintf(out, size, "%s %u %s %u %s %u%s%s %u %s %u %s %u",
             names[0], (unsigned)split[0], names[1], (unsigned)split[1], names[2], (unsigned)split[2], gap,
             names[3], (unsigned)split[3], names[4], (unsigned)split[4], names[5], (unsigned)split[5]);
}

static void perf_flush_window(void)
{
    if (!log_frames) return;
    enum { TRUNCATION_NOTE_SPACE = 96 };
    char line[240], splits[112] = "";
    if (split_names(log_game)) {
        perf_format_splits(splits, sizeof(splits) - 3, log_game, log_split, " ");
        strcat(splits, " | ");
    }
    int n = snprintf(line, sizeof(line),
        "step %u/%u draw %u/%u gpu %u/%u missed %u | %sgame %s phase %s frames %u\n",
        (unsigned)(log_sum[0] / log_frames), (unsigned)log_peak[0],
        (unsigned)(log_sum[1] / log_frames), (unsigned)log_peak[1],
        (unsigned)(log_sum[2] / log_frames), (unsigned)log_peak[2], log_missed,
        splits, log_game->name, log_phase, log_frames);
    size_t room = sizeof(perf_log) - perf_log_used;
    if (n > 0 && (size_t)n < sizeof(line) && (size_t)n + TRUNCATION_NOTE_SPACE <= room) {
        memcpy(perf_log + perf_log_used, line, (size_t)n);
        perf_log_used += (size_t)n;
    } else {
        perf_dropped_frames += log_frames;
    }
    log_frames = log_missed = 0;
    for (unsigned i = 0; i < 3; ++i) log_sum[i] = log_peak[i] = 0;
}

static void perf_record(const Game *game, const char *phase, uint32_t step_us, uint32_t draw_us,
                        unsigned elapsed_vblanks)
{
    if (!phase) game = NULL;
    if (game != log_game || phase != log_phase) {
        perf_flush_window();
        log_game = game;
        log_phase = phase;
    }
    if (!phase) return;
    uint32_t sample[] = {step_us, draw_us, present_us};
    for (unsigned i = 0; i < 3; ++i) {
        log_sum[i] += sample[i];
        if (sample[i] > log_peak[i]) log_peak[i] = sample[i];
    }
    if (elapsed_vblanks > 1) log_missed += elapsed_vblanks - 1;
    if (split_mask == 0xff) perf_read_splits(log_split);
    if (++log_frames == 120) perf_flush_window();
}

static void perf_save(void)
{
    perf_flush_window();
    if (!perf_log_used && !perf_dropped_frames) return;
    FILE *log = fopen("perf.txt", "a");
    if (!log) return;
    if (perf_dropped_frames) {
        size_t room = sizeof(perf_log) - perf_log_used;
        int n = snprintf(perf_log + perf_log_used, room,
                         "# log full: dropped %u gameplay frames\n", perf_dropped_frames);
        if (n > 0 && (size_t)n < room) {
            perf_log_used += (size_t)n;
            perf_dropped_frames = 0;
        }
    }
    size_t written = fwrite(perf_log, 1, perf_log_used, log);
    if (fclose(log) == 0) {
        perf_log_used -= written;
        memmove(perf_log, perf_log + written, perf_log_used);
    }
}
#endif
/* Debug overlay: average and worst step/draw/present time in microseconds over
 * each 30-frame window, and how many vblanks went by without a new frame.
 * Build with -DPERF_HUD=ON. */
static void perf_hud(const Game *current, uint32_t step_us, uint32_t draw_us)
{
    (void)current;
    enum { WINDOW = 30 };
    static uint32_t sum[3], peak[3], shown_avg[3], shown_peak[3], frames;
    static unsigned last_vblank, missed, shown_missed;
    unsigned vblank = (unsigned)sceDisplayGetVcount();
    if (last_vblank && vblank - last_vblank > 1) missed += vblank - last_vblank - 1;
    last_vblank = vblank;
    uint32_t sample[3] = {step_us, draw_us, present_us};
    for (int i = 0; i < 3; ++i) {
        sum[i] += sample[i];
        if (sample[i] > peak[i]) peak[i] = sample[i];
    }
    if (++frames == WINDOW) {
        for (int i = 0; i < 3; ++i) {
            shown_avg[i] = sum[i] / WINDOW;
            shown_peak[i] = peak[i];
            sum[i] = peak[i] = 0;
        }
        shown_missed = missed;
        missed = 0;
        frames = 0;
    }
    char text[96];
    snprintf(text, sizeof(text), "STEP %u/%u  DRAW %u/%u  GPU %u/%u us  MISSED %u",
             (unsigned)shown_avg[0], (unsigned)shown_peak[0], (unsigned)shown_avg[1],
             (unsigned)shown_peak[1], (unsigned)shown_avg[2], (unsigned)shown_peak[2],
             shown_missed);
    rect(0, HEIGHT - 12, WIDTH, 12, RGB(0, 0, 0));
    label(4, HEIGHT - 10, 1, RGB(255, 255, 0), text);
#ifdef PERF_LOG
    if (perf_dropped_frames)
        label(WIDTH - 66, HEIGHT - 10, 1, RGB(255, 128, 92), "LOG FULL");
    if (split_mask == 0xff) {
        uint32_t split[6];
        perf_read_splits(split);
        perf_format_splits(text, sizeof(text), current, split, " |");
        rect(0, HEIGHT - 24, WIDTH, 12, RGB(0, 0, 0));
        label(4, HEIGHT - 22, 1, RGB(0, 255, 255), text);
    }
#endif
}
#endif

static void cycle_language(bool previous)
{
    int index = ui_language - LANG_ENGLISH;
    int count = LANG_COUNT - LANG_ENGLISH;
    ui_language = LANG_ENGLISH + (index + (previous ? count - 1 : 1)) % count;
}

static void adjust_title_option(TitleOption option, unsigned direction)
{
    if (option == TITLE_MUSIC) audio_toggle_music();
    else if (option == TITLE_EFFECTS) audio_toggle_effects();
    else if (option == TITLE_FONT)
        ui_font_preference = ui_font_preference == UI_FONT_DYSLEXIC ? UI_FONT_NORMAL : UI_FONT_DYSLEXIC;
    else if (option == TITLE_LANGUAGE) cycle_language(direction & PSP_CTRL_LEFT);
}

enum { FADE_FRAMES = 11 };
static unsigned screen_fade;

/* Launcher choices kept in settings.dat next to the EBOOT. */
typedef struct {
    uint32_t magic;
    uint8_t music, effects, difficulty, tab, arena, board, card, two_players, card_two_players;
    uint8_t color_level, color_low_score;
    uint8_t board_levels[BOARD_TITLE_COUNT], card_bots[CARD_TITLE_COUNT];
    /* added later: an older, shorter file keeps the defaults for these */
    uint8_t fast_cards, board_warnings, kill_feed, extras_present;
    uint8_t board_theme, theme_present; /* added later still */
    uint8_t sol_ladder, ladder_present;  /* and later: Solitaire's Ladder mode */
    uint8_t reserved; /* the final padding byte in the previous file layout */
    uint8_t font;
    uint8_t font_padding[3]; /* trailing padding before the language field was added */
    uint8_t language;
    uint8_t language_padding[3];
    ChessControl chess_control;
    uint8_t puzzle;
} Settings;
const char *const board_theme_names[THEME_COUNT] = {"Walnut", "Marble", "Tournament", "Midnight"};

ArcadeOptions arcade_options = {.fast_cards = false, .board_warnings = true, .kill_feed = true};
UiFontFace ui_font_preference = UI_FONT_NORMAL;
#define SETTINGS_MAGIC 0x50415331u /* "PAS1" */

static bool read_settings(const char *path, Settings *settings, bool *damaged)
{
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    Settings loaded;
    memset(&loaded, 0, sizeof(loaded));
    size_t got = fread(&loaded, 1, sizeof(loaded), file);
    bool complete = !ferror(file);
    bool ok = complete && got >= offsetof(Settings, fast_cards) && loaded.magic == SETTINGS_MAGIC;
    if (damaged) *damaged = complete && !ok;
    if (got <= offsetof(Settings, extras_present)) loaded.extras_present = 0;
    if (got <= offsetof(Settings, theme_present)) loaded.theme_present = 0;
    if (got <= offsetof(Settings, ladder_present)) loaded.ladder_present = 0;
    if (got <= offsetof(Settings, font) || (loaded.font != UI_FONT_NORMAL && loaded.font != UI_FONT_DYSLEXIC))
        loaded.font = UI_FONT_UNSET;
    if (got <= offsetof(Settings, language) || loaded.language >= LANG_COUNT)
        loaded.language = LANG_UNSET;
    fclose(file);
    if (ok && settings) *settings = loaded;
    return ok;
}

static void save_settings(const Settings *settings)
{
    static Settings saved;
    if (!memcmp(&saved, settings, sizeof(saved))) return;
    bool damaged = false;
    read_settings("settings.dat", NULL, &damaged);
    if (save_write_record("settings.dat", "settings.tmp", "settings.bak", settings, sizeof(*settings), !damaged))
        saved = *settings;
}

static BoardTitle move_board_focus(BoardTitle board, unsigned direction)
{
    int column = board % 3, row = board / 3;
    if (direction == PSP_CTRL_LEFT && column > 0) --column;
    if (direction == PSP_CTRL_RIGHT && column < 2) ++column;
    if (direction == PSP_CTRL_UP) row = 0;
    if (direction == PSP_CTRL_DOWN) row = 1;
    return (BoardTitle)(row * 3 + column);
}

static CardTitle move_card_focus(CardTitle card, unsigned direction)
{
    int column = card % 3, row = card / 3;
    if (direction == PSP_CTRL_LEFT && column > 0) --column;
    if (direction == PSP_CTRL_RIGHT && column < 2) ++column;
    if (direction == PSP_CTRL_UP) row = 0;
    if (direction == PSP_CTRL_DOWN) row = 1;
    return (CardTitle)(row * 3 + column);
}

static unsigned minimum_card_bots(CardTitle card, bool two_players)
{
    return !two_players && card != CARD_SOLITAIRE && card != CARD_21;
}

static BoardSetup move_setup_focus(BoardSetup setup, int step, unsigned tab, TitleGame arena, BoardTitle board, CardTitle card,
                                   bool two_players, unsigned bots)
{
    BoardSetup rows[SETUP_MAX_ROWS];
    TitleGame game = tab == 2 ? TITLE_CARDS : tab == 1 ? TITLE_BOARDS : arena;
    unsigned count = launcher_setup_rows(game, board, card, two_players, bots, rows), at = 0;
    while (at < count && rows[at] != setup) ++at;
    if (at == count) return rows[0];
    int next = (int)at + step;
    return next >= 0 && next < (int)count ? rows[next] : setup;
}

bool save_clock(uint16_t *year, uint8_t *month, uint8_t *day, uint8_t *hour, uint8_t *minute)
{
    ScePspDateTime now;
    if (sceRtcGetCurrentClockLocalTime(&now) < 0) return false;
    *year = now.year;
    *month = (uint8_t)now.month;
    *day = (uint8_t)now.day;
    *hour = (uint8_t)now.hour;
    *minute = (uint8_t)now.minute;
    return true;
}

typedef struct {
    const Game *game;
    Difficulty difficulty;
} SaveLoad;

static void prepare_saved_game(void *context)
{
    const SaveLoad *load = context;
    audio_cancel_pending();
    celebrate_stop();
    if (load->game->save->before_load) load->game->save->before_load();
    else load->game->start(sceKernelGetSystemTimeLow(), load->difficulty);
}

static const Game *load_saved_game(unsigned slot, unsigned index, Difficulty difficulty)
{
    if (index >= TITLE_GAME_COUNT || !games[index]->save) return NULL;
    SaveLoad load = {games[index], difficulty};
    if (!save_slot_restore(slot, (int)index, load.game->save, prepare_saved_game, &load))
        return NULL;
    if (load.game->save->after_load) load.game->save->after_load();
    return load.game;
}

static MenuAction move_menu_focus(MenuAction focus, unsigned direction, bool stats, bool restart, bool save)
{
    /* Left/right also move, for menus whose buttons sit side by side. */
    int offset = !!(direction & (PSP_CTRL_DOWN | PSP_CTRL_RIGHT)) - !!(direction & (PSP_CTRL_UP | PSP_CTRL_LEFT));
    if ((!stats && focus == MENU_STATS) || (!restart && focus == MENU_RESTART) || (!save && focus == MENU_SAVE))
        focus = MENU_PRIMARY;
    if (!offset) return focus;
    do {
        focus = (focus + MENU_ACTION_COUNT + offset) % MENU_ACTION_COUNT;
    } while ((!stats && focus == MENU_STATS) || (!restart && focus == MENU_RESTART) || (!save && focus == MENU_SAVE));
    return focus;
}

int main(void)
{
#ifdef __3DS__
    platform_init();
#else
    int thread = sceKernelCreateThread("Exit thread", callback_thread, 0x11, 0x1000, 0, NULL);
    if (thread >= 0)
        sceKernelStartThread(thread, 0, NULL);
    /* Run at the PSP's full 333MHz instead of the 222MHz default. */
    scePowerSetClockFrequency(333, 333, 166);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
#endif
    draw_init();
    audio_init();

    const Game *current = NULL;
    TitleGame arena = TITLE_SLITHER;
    BoardTitle board = BOARD_TITLE_CHESS;
    unsigned board_levels[BOARD_TITLE_COUNT] = {5, 5, 5, 5, 5, 5};
    CardTitle card = CARD_SOLITAIRE;
    unsigned card_bots[CARD_TITLE_COUNT] = {0, 0, 2, 2, 2, 2};
    unsigned tab = 0, trophy_cursor = 0;
    int puzzle = PUZZLE_FLOW;
    int header_focus = -1;     /* -1 games, 0 settings, 1 trophies, 2 tutorials */
    bool trophies_open = false;
    int tutorial = -1;
    achievements_load();
    QuitPrompt quit = QUIT_CLOSED;
    bool two_players = false, card_two_players = false;
    TitleOption options = TITLE_OPTIONS_CLOSED;
    BoardSetup setup = BOARD_SETUP_CLOSED;
    bool setup_two_players = false;
    unsigned setup_level = 5, color_level = 5, setup_color_level = 5;
    bool color_low_score = false, setup_low_score = false;
    unsigned sol_mode = SOL_MODE_CLASSIC; /* Solitaire's mode, kept like the other choices */
    Difficulty difficulty = DIFFICULTY_NORMAL;
    Difficulty setup_original_difficulty = difficulty;
    ArcadeOptions setup_original_options = arcade_options;
    MenuAction menu_focus = MENU_PRIMARY;
    bool stick_held = false;
    unsigned dpad_latched = 0;
    ChessControl chess_control = {0};
    Settings settings;
    memset(&settings, 0, sizeof(settings));
    if (read_settings("settings.dat", &settings, NULL) || read_settings("settings.bak", &settings, NULL)) {
        if (settings.font) ui_font_preference = (UiFontFace)settings.font;
        if (settings.language) ui_language = (Language)settings.language;
        chess_control = chess_control_valid(settings.chess_control);
        if (!settings.music == audio_music_enabled()) audio_toggle_music();
        if (!settings.effects == audio_effects_enabled()) audio_toggle_effects();
        if (settings.difficulty < DIFFICULTY_COUNT) difficulty = settings.difficulty;
        if (settings.tab < LAUNCHER_TAB_COUNT) tab = settings.tab;
        if (settings.puzzle < LAUNCHER_PUZZLE_COUNT) puzzle = settings.puzzle;
        if (settings.arena <= TITLE_DIEP || settings.arena == TITLE_BLOCKS || settings.arena == TITLE_RUNNER || settings.arena == TITLE_SLANT) arena = settings.arena;
        if (settings.board < BOARD_TITLE_COUNT) board = settings.board;
        if (settings.card < CARD_TITLE_COUNT) card = settings.card;
        two_players = settings.two_players;
        if (settings.extras_present) {
            arcade_options.fast_cards = settings.fast_cards;
            arcade_options.board_warnings = settings.board_warnings;
            arcade_options.kill_feed = settings.kill_feed;
        }
        if (settings.theme_present && settings.board_theme < THEME_COUNT)
            arcade_options.board_theme = settings.board_theme;
        if (settings.ladder_present && settings.sol_ladder < SOL_MODE_COUNT) sol_mode = settings.sol_ladder;
        card_two_players = settings.card_two_players;
        if (settings.color_level >= 1 && settings.color_level <= 10) color_level = settings.color_level;
        color_low_score = settings.color_low_score;
        for (int i = 0; i < BOARD_TITLE_COUNT; ++i)
            if (settings.board_levels[i] >= BOARD_LEVEL_MIN && settings.board_levels[i] <= BOARD_LEVEL_MAX)
                board_levels[i] = settings.board_levels[i];
        for (int i = 0; i < CARD_TITLE_COUNT; ++i)
            if (settings.card_bots[i] <= 4) card_bots[i] = settings.card_bots[i];
    }
#define SAVE_SETTINGS() do { \
        settings.magic = SETTINGS_MAGIC; \
        settings.music = audio_music_enabled(); settings.effects = audio_effects_enabled(); \
        settings.difficulty = difficulty; settings.tab = tab; settings.arena = arena; \
        settings.board = board; settings.card = card; settings.two_players = two_players; \
        settings.card_two_players = card_two_players; settings.color_level = color_level; \
        settings.color_low_score = color_low_score; \
        settings.fast_cards = arcade_options.fast_cards; \
        settings.board_warnings = arcade_options.board_warnings; \
        settings.kill_feed = arcade_options.kill_feed; settings.extras_present = 1; \
        settings.board_theme = arcade_options.board_theme; settings.theme_present = 1; \
        settings.sol_ladder = (uint8_t)sol_mode; settings.ladder_present = 1; \
        settings.font = (uint8_t)ui_font_preference; settings.language = (uint8_t)ui_language; \
        settings.chess_control = chess_control; settings.puzzle = (uint8_t)puzzle; \
        for (int i = 0; i < BOARD_TITLE_COUNT; ++i) settings.board_levels[i] = board_levels[i]; \
        for (int i = 0; i < CARD_TITLE_COUNT; ++i) settings.card_bots[i] = card_bots[i]; \
        save_settings(&settings); \
    } while (0)
#ifndef BENCH
    if (settings.language == LANG_UNSET || settings.font == UI_FONT_UNSET) {
        bool font_focused = false;
        if (settings.font == UI_FONT_UNSET) ui_font_preference = UI_FONT_DYSLEXIC;
        for (;;) {
            Input input = read_input();
            unsigned direction = launcher_direction(input, &stick_held, &dpad_latched);
#ifdef __3DS__
            int tapped = bottom_touch_tap() - LAUNCHER_TOUCH_INITIAL;
            if (tapped >= 0 && tapped < 6) {
                font_focused = tapped / 3 != 0;
                direction = tapped % 3 == 1 ? PSP_CTRL_LEFT : tapped % 3 == 2 ? PSP_CTRL_RIGHT : 0;
            }
#endif
            if (direction & PSP_CTRL_UP) font_focused = false;
            if (direction & PSP_CTRL_DOWN) font_focused = true;
            if (direction & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT))
                adjust_title_option(font_focused ? TITLE_FONT : TITLE_LANGUAGE, direction);
            if (input.pressed & PSP_CTRL_CROSS) {
                SAVE_SETTINGS();
                audio_play(SFX_CONFIRM);
                break;
            }
            launcher_draw_initial_settings(font_focused);
            present();
        }
    }
#endif
#ifdef PERF_LOG
    unsigned last_present_vblank = (unsigned)sceDisplayGetVcount();
#endif
    for (;;) {
        Input input = read_input();
#ifdef BENCH
        {
            const Game *bench_game = bench_frame(&input, current);
            if (bench_game != current) {
                current = bench_game;
                menu_focus = MENU_PRIMARY;
                if (!current) audio_music(MUSIC_MENU);
            }
        }
#endif
#ifdef __3DS__
        /* back from the HOME menu or sleep: a game in play pauses itself */
        if (platform_take_suspend() && current) {
            if (current == &board_game) board_sync_chess_clock();
            if (current->pause_menu_open && !current->pause_menu_open() &&
                !(current->run_ended && current->run_ended()) &&
                !(current->setup_menu_open && current->setup_menu_open()))
                input.pressed |= PSP_CTRL_START;
        }
#else
        if (psp_resumed) {
            psp_resumed = false;
            if (current == &board_game) board_sync_chess_clock();
            if (current == &gem_game && !current->pause_menu_open() &&
                !current->run_ended() && !current->setup_menu_open())
                input.pressed |= PSP_CTRL_START;
        }
#endif
        /* while a win card is up, buttons wait for it to finish: a press
         * would otherwise start the next game under the card */
        if (current && celebrate_card_pending()) {
            input.pressed = input.held = 0;
            input.analog_x = input.analog_y = 0;
        }
        bool launched = false;
        bool save_panel_had_input = save_panel_is_open();
        if (save_panel_had_input) {
            unsigned slot = 0, index = 0;
            PanelResult panel = save_panel_step(input, launcher_direction(input, &stick_held, &dpad_latched),
                                                &slot, &index);
            if (panel == PANEL_LOAD) {
                const Game *loaded = load_saved_game(slot, index, difficulty);
                if (loaded) {
                    save_panel_step((Input){.pressed = PSP_CTRL_CIRCLE}, 0, &slot, &index);
                    if (!current) SAVE_SETTINGS();
                    current = loaded;
                    launched = true;
                    menu_focus = MENU_PRIMARY;
                    if (index >= TITLE_COLOR_PATHS) { tab = LAUNCHER_PUZZLE_TAB; puzzle = (int)index - TITLE_COLOR_PATHS; }
                    else if (index <= TITLE_DIEP || index >= TITLE_BLOCKS) { tab = 0; arena = (TitleGame)index; }
                    else if (index == TITLE_BOARDS) {
                        tab = 1;
                        BoardTitle loaded_board = board_current_title();
                        if (loaded_board < BOARD_TITLE_COUNT) board = loaded_board;
                    } else {
                        /* the title screen comes back on the game that was loaded */
                        tab = 2;
                        CardTitle loaded_card = card_current_title();
                        if (loaded_card < CARD_TITLE_COUNT) card = loaded_card;
                        if (loaded_card == CARD_SOLITAIRE) sol_mode = card_current_sol_mode();
                    }
                } else {
                    save_panel_message("That save failed its check: can't load");
                    audio_play(SFX_DENIED);
                }
            }
            /* the panel has the buttons to itself, this frame included */
            input = (Input){0};
        }
        bool paused = current && current->pause_menu_open();
        bool ended = current && current->run_ended();
        bool in_setup = current && current->setup_menu_open && current->setup_menu_open();
        /* Only Circle (or the menu's own row) leaves a game; Start on a
         * game-over screen used to as well, with nothing on screen saying so. */
        bool returned_to_launcher =
            (paused || ended || in_setup) && (input.pressed & PSP_CTRL_CIRCLE);
        if (paused || ended) {
#ifdef __3DS__
            /* a touched A is the menu's first row (the touch button says so),
             * whatever row the D-pad had picked */
            if (input.pressed & bottom_touch_held_buttons() & PSP_CTRL_CROSS) menu_focus = MENU_PRIMARY;
#endif
            bool arena = current == &coil_game || current == &mote_game || current == &tank_game;
            bool can_save = paused && !ended && current->save;
            menu_focus = move_menu_focus(menu_focus, menu_dpad_press(input),
                                        paused && !ended && current == &tank_game,
                                        ended && !paused && arena, can_save);
            bool open_saves = can_save && (input.pressed & PSP_CTRL_SELECT);
            if ((input.pressed & PSP_CTRL_CROSS) && !returned_to_launcher) {
                if (menu_focus == MENU_SAVE) open_saves = true;
                else if (menu_focus == MENU_PICKER) returned_to_launcher = true;
                else if (menu_focus == MENU_STATS) input.pressed = PSP_CTRL_TRIANGLE;
                else if (menu_focus == MENU_RESTART) input.pressed = PSP_CTRL_SQUARE;
                else if (paused) input.pressed = PSP_CTRL_START;
            }
            if (open_saves && !returned_to_launcher) {
                unsigned index = 0;
                while (index < TITLE_GAME_COUNT && games[index] != current) ++index;
                save_panel_open(games, TITLE_GAME_COUNT, (int)index);
                audio_play(SFX_MENU);
                input.pressed = 0;
            }
        } else {
            menu_focus = MENU_PRIMARY;
        }
        if (returned_to_launcher) {
            audio_music(MUSIC_MENU);
            audio_cancel_pending();
            celebrate_stop();
            audio_play(SFX_CANCEL);
            current = NULL;
            stick_held = fabsf(input.analog_x) >= 0.32f || fabsf(input.analog_y) >= 0.32f;
            /* Directions still held from gameplay must not move the pickers. */
            dpad_latched = input.held & dpad;
        } else if (!current && !save_panel_had_input && !BENCH_RESULTS_OPEN()) {
            unsigned direction = launcher_direction(input, &stick_held, &dpad_latched);
            const Game *launch = NULL;
            if (tutorial >= 0) {
#ifdef __3DS__
                int tutorial_tab = bottom_touch_tap() - LAUNCHER_TUTORIAL_TAB;
                if (tutorial_tab >= 0 && tutorial_tab < LAUNCHER_TAB_COUNT) {
                    tutorial = tutorial_tab * 6;
                    audio_play(SFX_MENU);
                }
#endif
                if (input.pressed & PSP_CTRL_CIRCLE) {
                    tutorial = -1;
                    audio_play(SFX_CANCEL);
                } else if (direction & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT)) {
                    int step = direction & PSP_CTRL_LEFT ? -1 : 1;
                    tutorial = (tutorial + step + TUTORIAL_COUNT) % TUTORIAL_COUNT;
                    audio_play(SFX_MENU);
                }
            } else if (trophies_open) {
                int next = (int)trophy_cursor;
                if (direction == PSP_CTRL_LEFT && next % 2) --next;
                else if (direction == PSP_CTRL_RIGHT && !(next % 2) && next + 1 < ACH_COUNT) ++next;
                else if (direction == PSP_CTRL_UP && next >= 2) next -= 2;
                else if (direction == PSP_CTRL_DOWN && next + 2 < ACH_COUNT) next += 2;
                if ((unsigned)next != trophy_cursor) { trophy_cursor = (unsigned)next; audio_play(SFX_MENU); }
                if (input.pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_SQUARE)) {
                    trophies_open = false;
                    audio_play(SFX_CANCEL);
                }
            } else if (quit != QUIT_CLOSED) {
                if (direction == PSP_CTRL_LEFT || direction == PSP_CTRL_RIGHT) {
                    QuitPrompt next = direction == PSP_CTRL_LEFT ? QUIT_FOCUS_CLOSE : QUIT_FOCUS_BACK;
                    if (quit != next) audio_play(SFX_MENU);
                    quit = next;
                } else if ((input.pressed & PSP_CTRL_CIRCLE) ||
                           ((input.pressed & PSP_CTRL_CROSS) && quit == QUIT_FOCUS_BACK)) {
                    quit = QUIT_CLOSED;
                    audio_play(SFX_CANCEL);
                } else if (input.pressed & PSP_CTRL_CROSS) {
                    SAVE_SETTINGS();
#ifdef PERF_LOG
                    perf_save();
#endif
                    break;
                }
            } else if (setup != BOARD_SETUP_CLOSED) {
#ifdef __3DS__
                int tapped = bottom_touch_tap() - LAUNCHER_TOUCH_SETUP;
                if (tapped >= 0 && tapped / 3 <= SETUP_CHESS_PRESET) {
                    setup = (BoardSetup)(tapped / 3);
                    direction = tapped % 3 == 1 ? PSP_CTRL_LEFT : tapped % 3 == 2 ? PSP_CTRL_RIGHT : 0;
                    if (!direction) audio_play(SFX_MENU);
                }
#endif
                if (input.pressed & PSP_CTRL_CIRCLE) {
                    setup = BOARD_SETUP_CLOSED;
                    difficulty = setup_original_difficulty;
                    arcade_options = setup_original_options;
                    audio_play(SFX_CANCEL);
                } else if (input.pressed & PSP_CTRL_CROSS) {
                    setup = BOARD_SETUP_CLOSED;
                    if (tab == 0) {
                        launch = games[arena];
                        achievement_game_played((unsigned)arena);
                    } else if (tab == 2) {
                        card_two_players = setup_two_players;
                        card_bots[card] = setup_level;
                        if (card == CARD_COLOR) {
                            color_level = setup_color_level;
                            color_low_score = setup_low_score;
                        }
                        sol_mode = launcher_sol_mode;
                        bool solo = card == CARD_SOLITAIRE && (sol_mode == SOL_MODE_LADDER || sol_mode == SOL_MODE_BLITZ);
                        card_select_sol_mode(card == CARD_SOLITAIRE ? (SolMode)sol_mode : SOL_MODE_CLASSIC);
                        card_select_game(card, card_two_players && !solo ? 2 : 1,
                                         setup_level, setup_color_level, setup_low_score);
                        achievement_game_played(ACH_CARD_SLOT + card);
                        launch = &card_game;
                    } else {
                        two_players = setup_two_players;
                        board_levels[board] = setup_level;
                        if (board == BOARD_TITLE_CHESS) {
                            chess_control = launcher_chess_control;
                            board_set_chess_control(chess_control);
                        }
                        board_select_game(board, setup_level, two_players);
                        achievement_game_played(ACH_BOARD_SLOT + board);
                        launch = &board_game;
                    }
                } else if (direction == PSP_CTRL_UP || direction == PSP_CTRL_DOWN) {
                    int step = direction == PSP_CTRL_DOWN ? 1 : -1;
                    BoardSetup next = move_setup_focus(setup, step, tab, arena, board, card, setup_two_players, setup_level);
                    if (setup != next) audio_play(SFX_MENU);
                    setup = next;
                } else if (direction == PSP_CTRL_LEFT || direction == PSP_CTRL_RIGHT) {
                    int change = direction == PSP_CTRL_LEFT ? -1 : 1;
                    if (setup == SETUP_ARENA_LEVEL) {
                        difficulty = (Difficulty)((difficulty + DIFFICULTY_COUNT + change) % DIFFICULTY_COUNT);
                        audio_play(SFX_MENU);
                    } else if (setup == SETUP_KILL_FEED) {
                        arcade_options.kill_feed = !arcade_options.kill_feed;
                        audio_play(SFX_MENU);
                    } else if (setup == SETUP_WARNINGS) {
                        arcade_options.board_warnings = !arcade_options.board_warnings;
                        audio_play(SFX_MENU);
                    } else if (setup == SETUP_THEME) {
                        arcade_options.board_theme = (arcade_options.board_theme + THEME_COUNT + change) % THEME_COUNT;
                        audio_play(SFX_MENU);
                    } else if (setup == SETUP_CHESS_PRESET) {
                        launcher_chess_control = chess_preset_adjust(launcher_chess_control, change);
                        audio_play(SFX_MENU);
                    } else if (setup == SETUP_CHESS_TIME || setup == SETUP_CHESS_INCREMENT) {
                        launcher_chess_control = chess_control_adjust(launcher_chess_control,
                                                                     setup == SETUP_CHESS_INCREMENT, change);
                        audio_play(SFX_MENU);
                    } else if (setup == CARD_SETUP_LADDER) {
                        /* Classic, Draw Three, Daily Deal, Blitz, Ladder run */
                        static const uint8_t order[SOL_MODE_COUNT] = {SOL_MODE_CLASSIC, SOL_MODE_DRAW3, SOL_MODE_DAILY,
                                                                      SOL_MODE_BLITZ, SOL_MODE_LADDER};
                        unsigned at = 0;
                        while (at < SOL_MODE_COUNT && order[at] != launcher_sol_mode) ++at;
                        at = (at + SOL_MODE_COUNT + change) % SOL_MODE_COUNT;
                        launcher_sol_mode = order[at];
                        audio_play(SFX_MENU);
                    } else if (setup == SETUP_CARD_SPEED) {
                        arcade_options.fast_cards = !arcade_options.fast_cards;
                        audio_play(SFX_MENU);
                    } else if (setup == BOARD_SETUP_MODE) {
                        bool next = direction == PSP_CTRL_RIGHT;
                        if (setup_two_players != next) audio_play(SFX_MENU);
                        setup_two_players = next;
                        if (tab == 2 && setup_level < minimum_card_bots(card, next)) ++setup_level;
                        if (tab == 2 && card == CARD_COLOR && setup_level > (next ? 2u : 3u))
                            setup_level = next ? 2 : 3;
                    } else if (setup == CARD_SETUP_LEVEL) {
                        int next = (int)setup_color_level + (direction == PSP_CTRL_LEFT ? -1 : 1);
                        if (next >= 1 && next <= 10) {
                            setup_color_level = next;
                            audio_play(SFX_MENU);
                        }
                    } else if (setup == CARD_SETUP_SCORING) {
                        setup_low_score = direction == PSP_CTRL_RIGHT;
                        audio_play(SFX_MENU);
                    } else {
                        int next = (int)setup_level + (direction == PSP_CTRL_LEFT ? -1 : 1);
                        int minimum = tab == 2 ? (int)minimum_card_bots(card, setup_two_players) : BOARD_LEVEL_MIN;
                        int maximum = tab != 2 ? BOARD_LEVEL_MAX : card == CARD_COLOR ?
                                      4 - (setup_two_players ? 2 : 1) : 4;
                        if (next >= minimum && next <= maximum) {
                            setup_level = (unsigned)next;
                            audio_play(SFX_MENU);
                        }
                    }
                }
            } else if (options != TITLE_OPTIONS_CLOSED) {
                if (input.pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_TRIANGLE)) {
                    SAVE_SETTINGS();
                    options = TITLE_OPTIONS_CLOSED;
                    audio_play(SFX_CANCEL);
                } else {
                    bool change = false;
#ifdef __3DS__
                    int tapped = bottom_touch_tap() - LAUNCHER_TOUCH_OPTION;
                    if (tapped >= 0 && tapped < TITLE_OPTION_COUNT * 3) {
                        options = (TitleOption)(tapped / 3);
                        direction = tapped % 3 == 1 ? PSP_CTRL_LEFT : tapped % 3 == 2 ? PSP_CTRL_RIGHT : 0;
                        change = direction != 0;
                        if (!change) audio_play(SFX_MENU);
                    } else
#endif
                    if (direction == PSP_CTRL_UP || direction == PSP_CTRL_DOWN) {
                        int offset = direction == PSP_CTRL_UP ? -1 : 1;
                        options = (TitleOption)((options + TITLE_OPTION_COUNT + offset) % TITLE_OPTION_COUNT);
                        audio_play(SFX_MENU);
                    } else {
                        change = direction == PSP_CTRL_LEFT || direction == PSP_CTRL_RIGHT ||
                                 (input.pressed & PSP_CTRL_CROSS);
                    }
                    if (change) {
                        adjust_title_option(options, direction);
                        SAVE_SETTINGS();
                        audio_play(SFX_MENU);
                    }
                }
            } else if (input.pressed & PSP_CTRL_CIRCLE) {
                quit = QUIT_FOCUS_BACK;
                audio_play(SFX_MENU);
            } else if (input.pressed & PSP_CTRL_TRIANGLE) {
                options = TITLE_MUSIC;
                audio_play(SFX_MENU);
            } else {
                unsigned previous_tab = tab;
                TitleGame previous_arena = arena;
                BoardTitle previous_board = board;
                CardTitle previous_card = card;
                int previous_puzzle = puzzle;
#ifdef __3DS__
                /* the lower screen: a tab, or a cover (which opens it) */
                int tapped = save_panel_is_open() ? -1 : bottom_touch_tap();
                if (tapped >= LAUNCHER_TOUCH_TAB && tapped < LAUNCHER_TOUCH_TAB + LAUNCHER_TAB_COUNT) {
                    tab = (unsigned)(tapped - LAUNCHER_TOUCH_TAB);
                    header_focus = -1;
                } else if (tapped >= 0 && tapped < (tab == LAUNCHER_PUZZLE_TAB ? LAUNCHER_PUZZLE_COUNT : 6)) {
                    static const TitleGame order[] = {TITLE_SLITHER, TITLE_AGAR, TITLE_DIEP,
                                                      TITLE_BLOCKS, TITLE_RUNNER, TITLE_SLANT};
                    if (tab == 0) arena = order[tapped];
                    else if (tab == 1) board = (BoardTitle)tapped;
                    else if (tab == 2) card = (CardTitle)tapped;
                    else puzzle = tapped;
                    header_focus = -1;
                    input.pressed |= PSP_CTRL_CROSS;
                }
#endif
                unsigned shoulders = input.pressed & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER);
#ifdef __3DS__
                if (tapped >= 0) shoulders = 0;
#endif
                if (shoulders == PSP_CTRL_LTRIGGER && tab) { --tab; header_focus = -1; }
                else if (shoulders == PSP_CTRL_RTRIGGER && tab + 1 < LAUNCHER_TAB_COUNT) { ++tab; header_focus = -1; }
                else if (header_focus >= 0) {
                    /* the corner buttons: left and right between them, down back to the games */
                    if (direction == PSP_CTRL_LEFT && header_focus > 0) { --header_focus; audio_play(SFX_MENU); }
                    else if (direction == PSP_CTRL_RIGHT && header_focus < 2) { ++header_focus; audio_play(SFX_MENU); }
                    else if (direction == PSP_CTRL_DOWN) { header_focus = -1; audio_play(SFX_MENU); }
                }
                else if (direction == PSP_CTRL_UP && (tab == 0 ? arena <= TITLE_DIEP : tab == 1 ? board < 3 : tab == 2 ? card < 3 : puzzle < 2)) {
                    header_focus = 0;
                    audio_play(SFX_MENU);
                }
                else if (tab == LAUNCHER_PUZZLE_TAB) {
                    if (direction == PSP_CTRL_LEFT && puzzle % 2) --puzzle;
                    else if (direction == PSP_CTRL_RIGHT && !(puzzle % 2)) ++puzzle;
                    else if (direction == PSP_CTRL_DOWN && puzzle < 2) puzzle += 2;
                    else if (direction == PSP_CTRL_UP && puzzle >= 2) puzzle -= 2;
                }
                else if (tab == 2) card = move_card_focus(card, direction);
                else if (tab == 1) board = move_board_focus(board, direction);
                else {
                    /* web games, a 3x2 grid: Slither, Agar, Diep on top,
                     * Blockburst, Voidrun, Slant below */
                    static const TitleGame grid[2][3] = {{TITLE_SLITHER, TITLE_AGAR, TITLE_DIEP},
                                                         {TITLE_BLOCKS, TITLE_RUNNER, TITLE_SLANT}};
                    int gr = arena <= TITLE_DIEP ? 0 : 1;
                    int gc = gr == 0 ? (int)arena : arena == TITLE_BLOCKS ? 0 : arena == TITLE_RUNNER ? 1 : 2;
                    if (direction == PSP_CTRL_DOWN && gr == 0) gr = 1;
                    else if (direction == PSP_CTRL_UP && gr == 1) gr = 0;
                    else if (direction == PSP_CTRL_LEFT && gc > 0) --gc;
                    else if (direction == PSP_CTRL_RIGHT && gc < 2) ++gc;
                    arena = grid[gr][gc];
                }
                if (tab != previous_tab || arena != previous_arena || board != previous_board ||
                    card != previous_card || puzzle != previous_puzzle)
                    audio_play(SFX_MENU);
                if ((input.pressed & PSP_CTRL_START) || ((input.pressed & PSP_CTRL_CROSS) && header_focus == 2)) {
                    tutorial = tab == 1 ? 6 + (int)board : tab == 2 ? 12 + (int)card :
                               tab == LAUNCHER_PUZZLE_TAB ? 18 + puzzle :
                               arena <= TITLE_DIEP ? (int)arena : arena == TITLE_BLOCKS ? 3 : arena == TITLE_RUNNER ? 4 : 5;
                    audio_play(SFX_MENU);
                } else if ((input.pressed & PSP_CTRL_CROSS) && header_focus >= 0) {
                    if (header_focus == 0) options = TITLE_MUSIC;
                    else { trophies_open = true; trophy_cursor = 0; }
                    audio_play(SFX_MENU);
                } else if (input.pressed & PSP_CTRL_SELECT) {
                    save_panel_open(games, TITLE_GAME_COUNT, -1);
                    audio_play(SFX_MENU);
                } else if (input.pressed & PSP_CTRL_SQUARE) {
                    trophies_open = true;
                    trophy_cursor = 0;
                    audio_play(SFX_MENU);
                } else if (input.pressed & PSP_CTRL_CROSS) {
                    if (tab == LAUNCHER_PUZZLE_TAB) {
                        launch = games[TITLE_COLOR_PATHS + puzzle];
                        achievement_game_played(ACH_PUZZLE_SLOT + (unsigned)puzzle);
                    } else if (tab) {
                        setup_original_difficulty = difficulty;
                        setup_original_options = arcade_options;
                        launcher_sol_mode = (uint8_t)sol_mode;
                        launcher_chess_control = chess_control;
                        setup = tab == 2 && card == CARD_SOLITAIRE ? CARD_SETUP_LADDER : BOARD_SETUP_MODE;
                        setup_two_players = tab == 2 ? card_two_players : two_players;
                        setup_level = tab == 2 ? card_bots[card] : board_levels[board];
                        setup_color_level = color_level;
                        setup_low_score = color_low_score;
                        if (tab == 2 && card == CARD_COLOR && setup_level > (setup_two_players ? 2u : 3u))
                            setup_level = setup_two_players ? 2 : 3;
                        if (tab == 2 && setup_level < minimum_card_bots(card, setup_two_players)) ++setup_level;
                        audio_play(SFX_MENU);
                    } else if (arena > TITLE_DIEP) {
                        launch = games[arena]; /* these have their own setup screens */
                        achievement_game_played(arena == TITLE_BLOCKS ? ACH_BLOCKS_SLOT
                                                : arena == TITLE_RUNNER ? ACH_RUNNER_SLOT : ACH_SLANT_SLOT);
                    } else {
                        setup_original_difficulty = difficulty;
                        setup_original_options = arcade_options;
                        setup = SETUP_ARENA_LEVEL;
                        audio_play(SFX_MENU);
                    }
                }
            }
            if (launch) {
                SAVE_SETTINGS();
                audio_play(SFX_CONFIRM);
                current = launch;
                celebrate_stop();
                current->start(sceKernelGetSystemTimeLow(), difficulty);
                launched = true;
            }
        }
#ifdef PERF_HUD
#ifdef PERF_LOG
        split_mask = play_marks = 0;
#endif
        uint32_t t0 = sceKernelGetSystemTimeLow();
#endif
#ifdef BENCH
        bench_mark(0);
#endif
        if (current && !launched && !save_panel_had_input && !save_panel_is_open()) current->step(input);
#ifdef BENCH
        bench_mark(1);
#endif
#ifdef PERF_HUD
        uint32_t t1 = sceKernelGetSystemTimeLow();
#endif
        /* A short fade from black whenever the screen changes: into or out of
         * a game, or between the launcher's pages. Stacked half tints, so it
         * costs almost nothing. */
        {
            static unsigned last_screen = ~0u;
            unsigned screen = current ? (unsigned)(uintptr_t)current
                                      : 1u + (setup != BOARD_SETUP_CLOSED ? 2u : 0u) + (options != TITLE_OPTIONS_CLOSED ? 4u : 0u) +
                                        (trophies_open ? 8u : 0u) + (tutorial >= 0 ? 16u : 0u);
            if (screen != last_screen) {
                if (last_screen != ~0u) screen_fade = FADE_FRAMES;
                last_screen = screen;
            }
        }
        ui_menu_restart = current == &coil_game || current == &mote_game || current == &tank_game;
        ui_menu_save = current && current->save;
        if (current) current->draw(menu_focus);
        else if (BENCH_RESULTS_OPEN()) bench_draw_results();
        else if (tutorial >= 0) launcher_draw_tutorial((unsigned)tutorial);
        else {
            launcher_set_header(options == TITLE_OPTIONS_CLOSED && !trophies_open ? header_focus : -1,
                                trophies_open ? (int)trophy_cursor : -1);
            TitleGame title = tab == LAUNCHER_PUZZLE_TAB ? (TitleGame)(TITLE_COLOR_PATHS + puzzle) :
                              tab == 2 ? TITLE_CARDS : tab == 1 ? TITLE_BOARDS : arena;
            launcher_draw(title, board, card, setup_level,
                           difficulty, options, quit, setup, setup_two_players, setup_color_level, setup_low_score);
        }
        save_panel_draw();
        if (screen_fade) {
            /* black, then 7/8, 3/4 and 1/2 dark over the new screen */
            unsigned layers = screen_fade > FADE_FRAMES - 2 ? 4 : (screen_fade + 2) / 3;
            if (layers >= 4) rect(0, 0, WIDTH, HEIGHT, RGB(0, 0, 0));
            else for (unsigned i = 0; i < layers; ++i) half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(0, 0, 0));
            --screen_fade;
        }
        if (current) celebrate_draw();
        achievements_draw_banner();
#ifdef BENCH
        bench_mark(2);
        bench_draw_overlay();
#endif
#ifdef PERF_HUD
        uint32_t t2 = sceKernelGetSystemTimeLow();
        perf_hud(current, t1 - t0, t2 - t1);
#endif
#ifdef __3DS__
        bottom_screen_set_game(current);
#endif
        present();
#ifdef PERF_LOG
        unsigned vblank = (unsigned)sceDisplayGetVcount();
        const char *phase = NULL;
        if (current == &coil_game && split_mask == 0xff) phase = coil_perf_phase();
        else if (current == &mote_game && play_marks == 3) phase = mote_perf_phase();
        else if (current == &tank_game && play_marks == 3) phase = tank_perf_phase();
        else if (current && play_marks == 3) phase = "play";
        perf_record(current, phase, t1 - t0, t2 - t1, vblank - last_present_vblank);
        last_present_vblank = vblank;
        if (returned_to_launcher) {
            perf_save();
            last_present_vblank = (unsigned)sceDisplayGetVcount();
        }
#endif
    }
#ifdef __3DS__
    platform_exit();
#else
    sceKernelExitGame();
#endif
    return 0;
}
