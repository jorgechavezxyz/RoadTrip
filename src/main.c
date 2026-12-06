#include "arcade.h"
#include "audio.h"
#include "launcher.h"
#include "board_bot.h"
#include <math.h>
#include <stddef.h>
#include <pspctrl.h>
#include <pspkernel.h>
#include <psppower.h>

PSP_MODULE_INFO("Pocket Arcade", PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);

static const Game *const games[TITLE_GAME_COUNT] = {
    [TITLE_SLITHER] = &coil_game, [TITLE_AGAR] = &mote_game,
    [TITLE_DIEP] = &tank_game, [TITLE_BOARDS] = &board_game, [TITLE_CARDS] = &card_game
};
static const unsigned dpad = PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT;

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
    sceKernelSleepThreadCB();
    return 0;
}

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
        /* Wait for a clean direction, then require a release before another move. */
        if ((held & (held - 1)) != 0 || *dpad_latched) return 0;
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

static void perf_flush_window(void)
{
    if (!log_frames) return;
    enum { TRUNCATION_NOTE_SPACE = 96 };
    char line[240], splits[112] = "";
    if (log_game == &coil_game) {
        snprintf(splits, sizeof(splits), "floor %u spark %u snake %u bots %u hit %u eat %u | ",
                 (unsigned)log_split[0], (unsigned)log_split[1], (unsigned)log_split[2],
                 (unsigned)log_split[3], (unsigned)log_split[4], (unsigned)log_split[5]);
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
    if (game == &coil_game) perf_read_splits(log_split);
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
static void perf_hud(uint32_t step_us, uint32_t draw_us)
{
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
    char text[64];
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
        snprintf(text, sizeof(text), "FLOOR %u SPARK %u SNAKE %u | BOTS %u HIT %u EAT %u",
                 (unsigned)split[0], (unsigned)split[1], (unsigned)split[2],
                 (unsigned)split[3], (unsigned)split[4], (unsigned)split[5]);
        rect(0, HEIGHT - 24, WIDTH, 12, RGB(0, 0, 0));
        label(4, HEIGHT - 22, 1, RGB(0, 255, 255), text);
    }
#endif
}
#endif

static void adjust_title_option(TitleOption option, Difficulty *difficulty, int change)
{
    if (option == TITLE_DIFFICULTY) {
        *difficulty = (*difficulty + DIFFICULTY_COUNT + change) % DIFFICULTY_COUNT;
    } else if (option == TITLE_MUSIC) {
        audio_toggle_music();
    } else {
        audio_toggle_effects();
    }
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

static BoardSetup move_setup_focus(BoardSetup setup, int step, unsigned tab, CardTitle card,
                                   bool two_players, unsigned bots)
{
    if (tab == 2 && card == CARD_COLOR) {
        int next = (int)setup + step;
        if (!bots && next == CARD_SETUP_LEVEL) next += step;
        if (next >= BOARD_SETUP_MODE && next <= CARD_SETUP_SCORING) return next;
        return setup;
    }
    bool second_row = tab == 2 ? card != CARD_SOLITAIRE : !two_players;
    return step > 0 && second_row ? BOARD_SETUP_DIFFICULTY : BOARD_SETUP_MODE;
}

static MenuAction move_menu_focus(MenuAction focus, unsigned direction, bool stats)
{
    int offset = !!(direction & PSP_CTRL_DOWN) - !!(direction & PSP_CTRL_UP);
    if (!offset) return focus;
    do {
        focus = (focus + MENU_ACTION_COUNT + offset) % MENU_ACTION_COUNT;
    } while (!stats && focus == MENU_STATS);
    return focus;
}

int main(void)
{
    int thread = sceKernelCreateThread("Exit thread", callback_thread, 0x11, 0x1000, 0, NULL);
    if (thread >= 0)
        sceKernelStartThread(thread, 0, NULL);
    /* Run at the PSP's full 333MHz instead of the 222MHz default. */
    scePowerSetClockFrequency(333, 333, 166);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    draw_init();
    audio_init();

    const Game *current = NULL;
    TitleGame arena = TITLE_SLITHER;
    BoardTitle board = BOARD_TITLE_CHESS;
    unsigned board_levels[BOARD_TITLE_COUNT] = {5, 5, 5, 5, 5, 5};
    CardTitle card = CARD_SOLITAIRE;
    unsigned card_bots[CARD_TITLE_COUNT] = {0, 0, 2, 2, 2, 2};
    unsigned tab = 0;
    bool confirm_quit = false, two_players = false, card_two_players = false;
    TitleOption options = TITLE_OPTIONS_CLOSED;
    BoardSetup setup = BOARD_SETUP_CLOSED;
    bool setup_two_players = false;
    unsigned setup_level = 5, color_level = 5, setup_color_level = 5;
    bool color_low_score = false, setup_low_score = false;
    Difficulty difficulty = DIFFICULTY_NORMAL;
    MenuAction menu_focus = MENU_PRIMARY;
    bool stick_held = false;
    unsigned dpad_latched = 0;
#ifdef PERF_LOG
    unsigned last_present_vblank = (unsigned)sceDisplayGetVcount();
#endif
    for (;;) {
        Input input = read_input();
        bool launched = false;
        bool paused = current && current->pause_menu_open();
        bool ended = current && current->run_ended();
        bool in_setup = current && current->setup_menu_open && current->setup_menu_open();
        bool returned_to_launcher =
            ((paused || ended || in_setup) && (input.pressed & PSP_CTRL_CIRCLE)) ||
            (ended && (input.pressed & PSP_CTRL_START));
        if (paused || ended) {
            menu_focus = move_menu_focus(menu_focus, menu_dpad_press(input),
                                        paused && !ended && current == &tank_game);
            if ((input.pressed & PSP_CTRL_CROSS) && !returned_to_launcher) {
                if (menu_focus == MENU_PICKER) returned_to_launcher = true;
                else if (menu_focus == MENU_STATS) input.pressed = PSP_CTRL_TRIANGLE;
                else if (paused) input.pressed = PSP_CTRL_START;
            }
        } else {
            menu_focus = MENU_PRIMARY;
        }
        if (returned_to_launcher) {
            audio_music(MUSIC_MENU);
            audio_play(SFX_CANCEL);
            current = NULL;
            stick_held = fabsf(input.analog_x) >= 0.32f || fabsf(input.analog_y) >= 0.32f;
            /* Directions still held from gameplay must not move the pickers. */
            dpad_latched = input.held & dpad;
        } else if (!current) {
            unsigned direction = launcher_direction(input, &stick_held, &dpad_latched);
            const Game *launch = NULL;
            if (confirm_quit) {
                if (input.pressed & PSP_CTRL_CIRCLE) {
                    confirm_quit = false;
                    audio_play(SFX_CANCEL);
                } else if (input.pressed & PSP_CTRL_CROSS) {
#ifdef PERF_LOG
                    perf_save();
#endif
                    break;
                }
            } else if (setup != BOARD_SETUP_CLOSED) {
                if (input.pressed & PSP_CTRL_CIRCLE) {
                    setup = BOARD_SETUP_CLOSED;
                    audio_play(SFX_CANCEL);
                } else if (input.pressed & PSP_CTRL_CROSS) {
                    setup = BOARD_SETUP_CLOSED;
                    if (tab == 2) {
                        card_two_players = setup_two_players;
                        card_bots[card] = setup_level;
                        if (card == CARD_COLOR) {
                            color_level = setup_color_level;
                            color_low_score = setup_low_score;
                        }
                        card_select_game(card, card_two_players ? 2 : 1, setup_level,
                                         setup_color_level, setup_low_score);
                        launch = &card_game;
                    } else {
                        two_players = setup_two_players;
                        board_levels[board] = setup_level;
                        board_select_game(board, setup_level, two_players);
                        launch = &board_game;
                    }
                } else if (direction == PSP_CTRL_UP || direction == PSP_CTRL_DOWN) {
                    int step = direction == PSP_CTRL_DOWN ? 1 : -1;
                    BoardSetup next = move_setup_focus(setup,step,tab,card,setup_two_players,setup_level);
                    if (setup != next) audio_play(SFX_MENU);
                    setup = next;
                } else if (direction == PSP_CTRL_LEFT || direction == PSP_CTRL_RIGHT) {
                    if (setup == BOARD_SETUP_MODE) {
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
            } else if (options == TITLE_OPTIONS_CLOSED && (input.pressed & PSP_CTRL_CIRCLE)) {
                confirm_quit = true;
                audio_play(SFX_MENU);
            } else if (input.pressed & PSP_CTRL_TRIANGLE) {
                options = options == TITLE_OPTIONS_CLOSED ? TITLE_DIFFICULTY : TITLE_OPTIONS_CLOSED;
                audio_play(SFX_MENU);
            } else if (options != TITLE_OPTIONS_CLOSED) {
                if (input.pressed & PSP_CTRL_CIRCLE) {
                    options = TITLE_OPTIONS_CLOSED;
                    audio_play(SFX_CANCEL);
                } else if (direction & (PSP_CTRL_UP | PSP_CTRL_DOWN)) {
                    int offset = direction & PSP_CTRL_UP ? -1 : 1;
                    options = (options + TITLE_OPTION_COUNT + offset) % TITLE_OPTION_COUNT;
                    audio_play(SFX_MENU);
                } else if ((direction & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT)) ||
                           (input.pressed & PSP_CTRL_CROSS)) {
                    adjust_title_option(options, &difficulty,
                                        direction & PSP_CTRL_LEFT ? -1 : 1);
                    audio_play(SFX_MENU);
                }
            } else {
                unsigned previous_tab = tab;
                TitleGame previous_arena = arena;
                BoardTitle previous_board = board;
                CardTitle previous_card = card;
                if (input.pressed & PSP_CTRL_LTRIGGER) { if (tab) --tab; }
                else if (input.pressed & PSP_CTRL_RTRIGGER) { if (tab < 2) ++tab; }
                else if (tab == 2) card = move_card_focus(card, direction);
                else if (tab == 1) board = move_board_focus(board, direction);
                else if (direction == PSP_CTRL_LEFT || direction == PSP_CTRL_RIGHT) {
                    int offset = direction == PSP_CTRL_LEFT ? -1 : 1;
                    int next = (int)arena + offset;
                    if (next >= TITLE_SLITHER && next <= TITLE_DIEP) arena = (TitleGame)next;
                }
                if (tab != previous_tab || arena != previous_arena || board != previous_board || card != previous_card)
                    audio_play(SFX_MENU);
                if (input.pressed & PSP_CTRL_CROSS) {
                    if (tab) {
                        setup = BOARD_SETUP_MODE;
                        setup_two_players = tab == 2 ? card_two_players : two_players;
                        setup_level = tab == 2 ? card_bots[card] : board_levels[board];
                        setup_color_level = color_level;
                        setup_low_score = color_low_score;
                        if (tab == 2 && card == CARD_COLOR && setup_level > (setup_two_players ? 2u : 3u))
                            setup_level = setup_two_players ? 2 : 3;
                        if (tab == 2 && setup_level < minimum_card_bots(card, setup_two_players)) ++setup_level;
                        audio_play(SFX_MENU);
                    } else {
                        launch = games[arena];
                    }
                }
            }
            if (launch) {
                audio_play(SFX_CONFIRM);
                current = launch;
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
        if (current && !launched) current->step(input);
#ifdef PERF_HUD
        uint32_t t1 = sceKernelGetSystemTimeLow();
#endif
        if (current) current->draw(menu_focus);
        else launcher_draw(tab == 2 ? TITLE_CARDS : tab == 1 ? TITLE_BOARDS : arena, board, card, setup_level,
                           difficulty, options, confirm_quit, setup, setup_two_players, setup_color_level, setup_low_score);
#ifdef PERF_HUD
        uint32_t t2 = sceKernelGetSystemTimeLow();
        perf_hud(t1 - t0, t2 - t1);
#endif
        present();
#ifdef PERF_LOG
        unsigned vblank = (unsigned)sceDisplayGetVcount();
        const char *phase = NULL;
        if (current == &coil_game && split_mask == 0xff) phase = coil_perf_phase();
        else if (current && play_marks == 3) phase = "play";
        perf_record(current, phase, t1 - t0, t2 - t1, vblank - last_present_vblank);
        last_present_vblank = vblank;
        if (returned_to_launcher) {
            perf_save();
            last_present_vblank = (unsigned)sceDisplayGetVcount();
        }
#endif
    }
    sceKernelExitGame();
    return 0;
}
