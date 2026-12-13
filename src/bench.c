/* The benchmark build: every game in turn, played by the program itself in
 * its heaviest situation, every frame timed. Build it with -DBENCH=ON (see
 * tools/bench_build.sh); the normal build leaves all of this out. */
#include "bench.h"

#ifdef BENCH
#include "audio.h"
#include "blocks.h"
#include "board.h"
#include "cards.h"
#include "celebrate.h"
#include "runner.h"
#include "puzzles.h"
#include "gem_game.h"
#include "slant.h"
#include <math.h>
#include <pspctrl.h>
#include <pspkernel.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#ifdef __3DS__
#include <3ds.h>
#include "platform_3ds.h"
#endif

#ifndef BENCH_SECONDS
#define BENCH_SECONDS 20
#endif

typedef enum { RUN_ARENA, RUN_RUNNER, RUN_BLOCKS, RUN_BOARD, RUN_CARD, RUN_PUZZLE } RunKind;

typedef struct {
    const char *name, *stress;
    const Game *game;
    RunKind kind;
    int title; /* BoardTitle or CardTitle */
} Entry;

static const Entry entries[] = {
    {"Slither", "every snake full length, then all burst", &coil_game, RUN_ARENA, 0},
    {"Agar", "352 cells on screen, then 3 giants", &mote_game, RUN_ARENA, 0},
    {"Diep", "every tank firing, shots live out their range", &tank_game, RUN_ARENA, 0},
    {"Voidrun", "a run, jumping", &runner_game, RUN_RUNNER, 0},
    {"Slant", "a run, steering through hazards", &slant_game, RUN_RUNNER, 0},
    {"Blockburst", "placing pieces, clearing lines", &blocks_game, RUN_BLOCKS, 0},
    {"Chess", "bots on both sides, level 10", &board_game, RUN_BOARD, BOARD_TITLE_CHESS},
    {"Checkers", "bots on both sides, level 10", &board_game, RUN_BOARD, BOARD_TITLE_CHECKERS},
    {"Xiangqi", "bots on both sides, level 10", &board_game, RUN_BOARD, BOARD_TITLE_XIANGQI},
    {"Go", "bots on both sides, level 10", &board_game, RUN_BOARD, BOARD_TITLE_GO},
    {"Shogi", "bots on both sides, level 10", &board_game, RUN_BOARD, BOARD_TITLE_SHOGI},
    {"Reversi", "bots on both sides, level 10", &board_game, RUN_BOARD, BOARD_TITLE_REVERSI},
    {"Solitaire", "random moves", &card_game, RUN_CARD, CARD_SOLITAIRE},
    {"21", "4 bots, random plays", &card_game, RUN_CARD, CARD_21},
    {"Go Fish", "4 bots, random plays", &card_game, RUN_CARD, CARD_FISH},
    {"Poker", "4 bots, random plays", &card_game, RUN_CARD, CARD_POKER},
    {"UNO", "3 bots, random plays", &card_game, RUN_CARD, CARD_COLOR},
    {"Cheat", "4 bots, random plays", &card_game, RUN_CARD, CARD_CHEAT},
    {"Color Paths", "7 by 7 grid, random moves", &puzzle_games[PUZZLE_FLOW], RUN_PUZZLE, 0},
    {"Mahjong Match", "3D table, random moves", &puzzle_games[PUZZLE_MAHJONG], RUN_PUZZLE, 0},
    {"Crate Shift", "three crates, random moves", &puzzle_games[PUZZLE_WAREHOUSE], RUN_PUZZLE, 0},
    {"Bedazzled", "faceted gems and swaps", &gem_game, RUN_PUZZLE, 0},
};
enum { ENTRIES = sizeof(entries) / sizeof(entries[0]) };

/* Frame times go into 1 ms buckets, for the 99th percentile. */
enum { BUCKETS = 101, FRAME_US = 16667 };

typedef struct {
    unsigned frames, slow, missed;
    uint64_t frame_sum, step_sum, draw_sum;
    uint32_t frame_peak, step_peak, draw_peak;
    uint32_t measured_us;
    uint16_t histogram[BUCKETS];
    bool done;
} Score;

static Score results[ENTRIES];
/* the game being measured, second by second */
enum { MAX_SECONDS = 120 };
_Static_assert(BENCH_SECONDS >= 1 && BENCH_SECONDS <= MAX_SECONDS, "BENCH_SECONDS must be between 1 and 120");
static struct { unsigned frames, slow; uint32_t worst, step, draw; } seconds[MAX_SECONDS];
static unsigned entry, entry_frames, play_frames;
static uint32_t entry_started, last_frame, marks[3];
static bool running = true, results_open, recording, was_recording;
static uint32_t rng = 0x2545f491u;

static uint32_t now(void) { return sceKernelGetSystemTimeLow(); }

static uint32_t random_bits(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static void run_begin(void);

static const Game *launch(unsigned index)
{
    const Entry *e = &entries[index];
    audio_cancel_pending();
    celebrate_stop();
    board_autoplay = e->kind == RUN_BOARD;
    if (e->kind == RUN_BOARD) board_select_game((BoardTitle)e->title, 10, false);
    if (e->kind == RUN_CARD) {
        CardTitle title = (CardTitle)e->title;
        card_select_sol_mode(SOL_MODE_CLASSIC);
        card_select_game(title, 1, title == CARD_SOLITAIRE ? 0 : title == CARD_COLOR ? 3 : 4, 10, false);
    }
    e->game->start(0x5eed0000u + index, DIFFICULTY_HARD);
    if (e->game == &puzzle_games[PUZZLE_WAREHOUSE]) puzzle_bench_warehouse();
    if (e->game == &puzzle_games[PUZZLE_FLOW]) puzzle_bench_flow();
    if (e->game == &puzzle_games[PUZZLE_MAHJONG]) puzzle_bench_mahjong();
    entry = index;
    entry_frames = play_frames = 0;
    entry_started = now();
    memset(&results[index], 0, sizeof(results[index]));
    memset(seconds, 0, sizeof(seconds));
    if (index == 0) run_begin();
    return e->game;
}

static unsigned percentile(const Score *r, unsigned per_mille)
{
    unsigned want = (r->frames * per_mille + 999) / 1000, seen = 0;
    for (unsigned i = 0; i < BUCKETS; ++i)
        if ((seen += r->histogram[i]) >= want) return i;
    return BUCKETS - 1;
}

static const char *device_name(void)
{
#ifdef __3DS__
    bool fast = false;
    APT_CheckNew3DS(&fast);
    return fast ? "New 3DS" : "Old 3DS";
#else
    return "PSP";
#endif
}

/* Results are written as the run goes, one game at a time, so a crash or a
 * freeze part way still leaves everything before it on the card:
 *   bench.txt          one line a game (each run appended under a header)
 *   bench_seconds.csv  every game second by second, to find where it slowed */
static unsigned run_number;

static void game_line(FILE *out, unsigned i, const char *note)
{
    const Score *r = &results[i];
    if (!r->frames) {
        fprintf(out, "%-11s   (not measured: %s)\n", entries[i].name, note ? note : "never reached play");
        return;
    }
    fprintf(out, "%-11s %6.1f %7.2f %7u %7.1f %6.1f %5.1f/%-5.1f %5.1f/%-5.1f  %s%s%s\n", entries[i].name,
            r->frames * 1e6 / (double)r->measured_us, r->frame_sum / 1000.0 / r->frames,
            percentile(r, 990), r->frame_peak / 1000.0, 100.0 * r->slow / r->frames,
            r->step_sum / 1000.0 / r->frames, r->step_peak / 1000.0,
            r->draw_sum / 1000.0 / r->frames, r->draw_peak / 1000.0, entries[i].stress,
            note ? "  -- " : "", note ? note : "");
}

static void run_begin(void)
{
    time_t when = time(NULL);
    char stamp[32] = "";
    struct tm *local = localtime(&when);
    if (local) strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M", local);
    run_number = (unsigned)when;
    FILE *out = fopen("bench.txt", "a");
    if (out) {
        fprintf(out, "== Roadtrip benchmark, run %u, %s, on %s, %u s a game\n", run_number, stamp, device_name(),
                BENCH_SECONDS);
        fprintf(out, "%-11s %6s %7s %7s %7s %6s %11s %11s  %s\n", "game", "fps", "avg ms", "p99 ms",
                "worst", "slow%", "step avg/max", "draw avg/max", "stress");
        fclose(out);
    }
    FILE *csv = fopen("bench_seconds.csv", "r");
    bool fresh = !csv;
    if (csv) fclose(csv);
    csv = fopen("bench_seconds.csv", "a");
    if (csv) {
        if (fresh) fprintf(csv, "run,device,game,second,frames,worst_ms,slow_frames,step_avg_ms,draw_avg_ms\n");
        fclose(csv);
    }
}

static void game_done(unsigned i, const char *note)
{
    FILE *out = fopen("bench.txt", "a");
    if (out) {
        game_line(out, i, note);
        fclose(out);
    }
    FILE *csv = fopen("bench_seconds.csv", "a");
    if (!csv) return;
    for (unsigned s = 0; s < MAX_SECONDS && seconds[s].frames; ++s)
        fprintf(csv, "%u,%s,%s,%u,%u,%.1f,%u,%.2f,%.2f\n", run_number, device_name(), entries[i].name, s + 1,
                seconds[s].frames, seconds[s].worst / 1000.0, seconds[s].slow,
                seconds[s].step / 1000.0 / seconds[s].frames, seconds[s].draw / 1000.0 / seconds[s].frames);
    fclose(csv);
}

static void finish(bool stopped)
{
    if (stopped) game_done(entry, "stopped here");
    FILE *out = fopen("bench.txt", "a");
    if (out) {
        fprintf(out, stopped ? "(stopped early with Start+Select)\n\n" : "(complete)\n\n");
        fclose(out);
    }
    board_autoplay = false;
    running = false;
    results_open = true;
    audio_cancel_pending();
    celebrate_stop();
    audio_music(MUSIC_MENU);
}

/* The buttons for this frame of play. */
static Input play_input(const Entry *e, unsigned t)
{
    Input in = {0};
    unsigned measured = BENCH_SECONDS * 60;
    switch (e->kind) {
    case RUN_ARENA: {
        /* steer in a slow circle; Select switches the stress tests (Agar has two) */
        float a = t * 0.012f;
        in.x = in.analog_x = cosf(a);
        in.y = in.analog_y = sinf(a);
        if ((t / 90) % 3 == 0) in.held |= PSP_CTRL_CROSS;
        if (t == 30) in.pressed |= PSP_CTRL_SELECT;
        if (e->game == &mote_game && t == 30 + measured / 2) in.pressed |= PSP_CTRL_SELECT;
        if (e->game == &coil_game && t == 30 + measured * 3 / 4) in.pressed |= PSP_CTRL_SELECT;
        if (e->game == &tank_game) in.held |= PSP_CTRL_RTRIGGER;
        break;
    }
    case RUN_RUNNER:
        if (random_bits() % 40 == 0) in.pressed |= PSP_CTRL_CROSS;
        if ((t / 20) % 4 == 0) in.held |= PSP_CTRL_CROSS;
        in.analog_x = sinf(t * 0.03f);
        if (in.analog_x > 0.5f) in.held |= PSP_CTRL_RIGHT;
        else if (in.analog_x < -0.5f) in.held |= PSP_CTRL_LEFT;
        break;
    case RUN_BLOCKS:
        if (t % 6 == 0) {
            static const unsigned dirs[] = {PSP_CTRL_UP, PSP_CTRL_DOWN, PSP_CTRL_LEFT, PSP_CTRL_RIGHT};
            in.pressed |= dirs[random_bits() % 4];
        }
        if (t % 24 == 12) in.pressed |= PSP_CTRL_CROSS;
        if (t % 120 == 60) in.pressed |= PSP_CTRL_RTRIGGER;
        break;
    case RUN_BOARD:
        /* the bots play; turn the camera now and then */
        if (t % 240 == 120) in.pressed |= PSP_CTRL_LTRIGGER;
        break;
    case RUN_PUZZLE:
        if (t % 8 == 0) {
            static const unsigned keys[] = {PSP_CTRL_LEFT, PSP_CTRL_RIGHT, PSP_CTRL_UP, PSP_CTRL_DOWN,
                                            PSP_CTRL_CROSS, PSP_CTRL_SQUARE};
            in.pressed |= keys[random_bits() % (sizeof(keys) / sizeof(keys[0]))];
        }
        break;
    case RUN_CARD:
        if (t % 8 == 0) {
            static const unsigned keys[] = {PSP_CTRL_LEFT, PSP_CTRL_RIGHT, PSP_CTRL_UP, PSP_CTRL_DOWN,
                                            PSP_CTRL_CROSS, PSP_CTRL_CROSS, PSP_CTRL_SQUARE,
                                            PSP_CTRL_TRIANGLE, PSP_CTRL_RTRIGGER};
            in.pressed |= keys[random_bits() % (sizeof(keys) / sizeof(keys[0]))];
        }
        break;
    }
    in.held |= in.pressed;
    return in;
}

static void record(uint32_t frame_us)
{
    Score *r = &results[entry];
    uint32_t step = marks[1] - marks[0], draw = marks[2] - marks[1];
    unsigned second = r->measured_us / 1000000u;
    if (second < MAX_SECONDS) {
        ++seconds[second].frames;
        seconds[second].step += step;
        seconds[second].draw += draw;
        if (frame_us > seconds[second].worst) seconds[second].worst = frame_us;
        if (frame_us > FRAME_US * 3 / 2) ++seconds[second].slow;
    }
    ++r->frames;
    r->frame_sum += frame_us;
    r->step_sum += step;
    r->draw_sum += draw;
    if (frame_us > r->frame_peak) r->frame_peak = frame_us;
    if (step > r->step_peak) r->step_peak = step;
    if (draw > r->draw_peak) r->draw_peak = draw;
    r->measured_us += frame_us;
    if (frame_us > FRAME_US * 3 / 2) {
        ++r->slow;
        r->missed += (frame_us + FRAME_US / 2) / FRAME_US - 1;
    }
    unsigned bucket = frame_us / 1000;
    if (bucket >= BUCKETS) bucket = BUCKETS - 1;
    if (r->histogram[bucket] < 0xffff) ++r->histogram[bucket];
}

const Game *bench_frame(Input *input, const Game *current)
{
    uint32_t t = now();
    uint32_t frame_us = last_frame ? t - last_frame : 0;
    last_frame = t;
    if (was_recording && frame_us) record(frame_us);
    was_recording = recording = false;
    marks[0] = marks[1] = marks[2] = t;

    if (results_open) {
        /* Start runs it again; any other button goes on to the games */
        if (input->pressed & PSP_CTRL_START) {
            results_open = false;
            running = true;
            *input = (Input){0};
            return launch(0);
        }
        if (input->pressed & (PSP_CTRL_CROSS | PSP_CTRL_CIRCLE)) results_open = false;
        *input = (Input){0};
        return NULL;
    }
    if (!running) return current;
    /* holding Start and Select together stops the run */
    if ((input->held & (PSP_CTRL_START | PSP_CTRL_SELECT)) == (PSP_CTRL_START | PSP_CTRL_SELECT)) {
        finish(true);
        *input = (Input){0};
        return NULL;
    }
    if (current != entries[entry].game) current = launch(entry);

    const Entry *e = &entries[entry];
    ++entry_frames;
    Input in = {0};
    bool setup = current->setup_menu_open && current->setup_menu_open();
    bool paused = current->pause_menu_open && current->pause_menu_open();
    bool ended = current->run_ended && current->run_ended();
    if (setup || paused || ended) {
        /* through menus with A (play, respawn, play again), Start to resume */
        if (setup && e->kind == RUN_PUZZLE && (entry_frames == 2 || entry_frames == 4))
            in.pressed = PSP_CTRL_DOWN;
        else if (entry_frames % 20 == 0) in.pressed = paused && !ended ? PSP_CTRL_START : PSP_CTRL_CROSS;
        in.held = in.pressed;
    } else {
        in = play_input(e, play_frames++);
        /* the first second of play settles; then the clock runs */
        recording = play_frames > 60;
    }
    was_recording = recording;
    *input = in;

    const Score *r = &results[entry];
    bool measured_enough = r->measured_us >= BENCH_SECONDS * 1000000u;
    /* signed: a game started this frame started after t was read */
    bool stuck = (int32_t)(t - entry_started) > (int32_t)((BENCH_SECONDS + 20) * 1000000u);
    if (measured_enough || stuck) {
        results[entry].done = measured_enough;
        game_done(entry, measured_enough ? NULL : "stuck in a menu: skipped");
        if (entry + 1 >= ENTRIES) {
            finish(false);
            *input = (Input){0};
            return NULL;
        }
        was_recording = false;
        *input = (Input){0};
        return launch(entry + 1);
    }
    return current;
}

void bench_mark(unsigned point)
{
    if (point < 3) marks[point] = now();
}

void bench_draw_overlay(void)
{
    if (!running) return;
    char text[96];
    const Score *r = &results[entry];
    unsigned left = r->measured_us >= BENCH_SECONDS * 1000000u ? 0 :
                    BENCH_SECONDS - r->measured_us / 1000000u;
    snprintf(text, sizeof(text), "Benchmark %u/%u  %s  %us left   Start+Select: stop",
             entry + 1, (unsigned)ENTRIES, entries[entry].name, left);
    half_tint_rect(0, HEIGHT - 14, WIDTH, 14, RGB(0, 0, 0));
    label(6, HEIGHT - 11, 1, RGB(255, 214, 96), text);
}

bool bench_results_open(void) { return results_open; }

#ifdef __3DS__
static void results_bottom_panel(int top, int bottom)
{
    (void)bottom;
    unsigned worst = 0, total = 0, slow = 0;
    double lowest = 1e9;
    for (unsigned i = 0; i < ENTRIES; ++i) {
        const Score *r = &results[i];
        if (!r->frames) continue;
        total += r->frames;
        slow += r->slow;
        double fps = r->frames * 1e6 / (double)r->measured_us;
        if (fps < lowest) { lowest = fps; worst = i; }
    }
    char text[64];
    ui_center(BOTTOM_W / 2, top + 10, 2, UI_TEXT, device_name());
    if (total) {
        snprintf(text, sizeof(text), "Slowest: %s, %.1f fps", entries[worst].name, lowest);
        ui_center(BOTTOM_W / 2, top + 40, 1, RGB(255, 214, 96), text);
        snprintf(text, sizeof(text), "%.1f%% of all frames over 25 ms", 100.0 * slow / total);
        ui_center(BOTTOM_W / 2, top + 58, 1, UI_MUTED, text);
    }
    ui_center(BOTTOM_W / 2, top + 84, 1, UI_MUTED, "Saved in sdmc:/3ds/Roadtrip-bench/");
}
#endif

void bench_draw_results(void)
{
    rect(0, 0, WIDTH, HEIGHT, RGB(14, 20, 24));
    char text[96];
    snprintf(text, sizeof(text), "Benchmark: %s, %u s a game", device_name(), BENCH_SECONDS);
    label(8, 4, 1, UI_TEXT, text);
    enum { TABLE_TOP = 34, TABLE_BOTTOM = HEIGHT - (HINT_STRIP_SHOWN ? 18 : 2) };
    const int row_h = (TABLE_BOTTOM - TABLE_TOP) / ENTRIES;
    static const int cols[] = {8, 96, 150, 200, 252, 300, 362};
    static const char *const heads[] = {"Game", "FPS", "p99 ms", "Worst", "Slow %", "Step ms", "Draw ms", ""};
    for (int c = 0; c < 7; ++c) label(cols[c], 20, 1, UI_MUTED, heads[c]);
    for (unsigned i = 0; i < ENTRIES; ++i) {
        const Score *r = &results[i];
        int y = TABLE_TOP + (int)i * row_h;
        if (i % 2) half_tint_rect(4, y - 1, WIDTH - 8, row_h, RGB(40, 52, 60));
        ui_label_fit(cols[0], y, cols[1] - cols[0] - 5, UI_TEXT, entries[i].name);
        if (!r->frames) {
            ui_label_fit(cols[1], y, cols[2] - cols[1] - 5, UI_MUTED, "not measured");
            continue;
        }
        double fps = r->frames * 1e6 / (double)r->measured_us;
        double slow = 100.0 * r->slow / r->frames;
        Color mood = fps >= 58 ? RGB(130, 230, 160) : fps >= 45 ? RGB(255, 214, 96) : RGB(255, 120, 110);
        snprintf(text, sizeof(text), "%.1f", fps);
        label(cols[1], y, 1, mood, text);
        snprintf(text, sizeof(text), "%u", percentile(r, 990));
        label(cols[2], y, 1, UI_TEXT, text);
        snprintf(text, sizeof(text), "%.0f", r->frame_peak / 1000.0);
        label(cols[3], y, 1, UI_TEXT, text);
        snprintf(text, sizeof(text), "%.1f", slow);
        label(cols[4], y, 1, slow > 5 ? RGB(255, 120, 110) : UI_TEXT, text);
        snprintf(text, sizeof(text), "%.1f/%.0f", r->step_sum / 1000.0 / r->frames, r->step_peak / 1000.0);
        label(cols[5], y, 1, UI_TEXT, text);
        snprintf(text, sizeof(text), "%.1f/%.0f", r->draw_sum / 1000.0 / r->frames, r->draw_peak / 1000.0);
        label(cols[6], y, 1, UI_TEXT, text);
    }
#ifdef __3DS__
    static const ControlHint hints[] = {{BUTTON_START, "Run again"}, {BUTTON_CONFIRM, "To the games"}};
    bottom_screen_hints(hints, 2);
    bottom_screen_panel(results_bottom_panel);
#else
    label(8, HEIGHT - 12, 1, UI_MUTED, "Saved to bench.txt, bench_seconds.csv   START: run again   X: to the games");
#endif
}
#endif
