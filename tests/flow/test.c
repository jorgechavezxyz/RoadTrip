#include "flow_modes.h"
#include "flow_view.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static unsigned opaque, effects, labels;
static double frame;

void ui_center(int x, int y, int scale, Color color, const char *word)
{
    (void)color;
    assert(x > 0 && x < WIDTH && y > 0 && y < HEIGHT);
    assert(scale == 2 && word[0] >= '1' && word[0] <= '8' && !word[1]);
    ++labels;
}

void gpu_triangles(const DrawTriangleBatch *batches, unsigned count)
{
    assert(count == 2 && batches[0].blend == BATCH_SOLID && batches[1].blend == BATCH_ALPHA);
    opaque = batches[0].count;
    effects = batches[1].count;
    frame = 0;
    for (unsigned n = 0; n < count; ++n)
        for (unsigned i = 0; i < batches[n].count; ++i)
            for (unsigned v = 0; v < 3; ++v) {
                DrawVertex p = batches[n].triangles[i].vertices[v];
                assert(isfinite(p.x) && isfinite(p.y));
                assert(p.x >= -20 && p.x < WIDTH + 20 && p.y >= -20 && p.y < HEIGHT + 20);
                frame += p.x * (v + 1) + p.y;
            }
}

static void copy_pair(PipeBoard *board, const PipeBoard *answer, unsigned pair)
{
    int active;
    assert(pipe_begin(board, answer->ends[pair][0], &active));
    assert(active == (int)pair);
    for (unsigned i = 1; i < answer->length[pair]; ++i)
        assert(pipe_extend(board, active, answer->path[pair][i]));
    assert(pipe_connected(board, pair));
}

static void solve(PipeBoard board, const PipeBoard *answer)
{
    assert(board.side == answer->side && board.pairs == answer->pairs);
    assert(!memcmp(board.ends, answer->ends, sizeof(board.ends)));
    for (unsigned pair = 0; pair < board.pairs; ++pair) {
        assert(flow_hint_pair(&board, answer, -1) == (int)pair);
        copy_pair(&board, answer, pair);
    }
    PuzzleBoard complete = {.pipe = board};
    assert(puzzle_solved(&complete, PUZZLE_FLOW));
    assert(flow_hint_pair(&board, answer, -1) == -1);
}

static void test_generation(void)
{
    PipeBoard board, answer, repeat, other;
    uint8_t stages[FLOW_STAGES][PIPE_PAIRS][2];
    for (unsigned mode = 0; mode < FLOW_MODE_COUNT; ++mode) {
        for (unsigned i = 0; i < 90; ++i) {
            FlowRun run = {.mode = mode, .round = i % FLOW_STAGES, .date = 20261211 + i, .size = i % 4 ? 5 + i % 3 : 0};
            unsigned level = mode == FLOW_CLASSIC ? i % (PUZZLE_RANDOM + 1) : PUZZLE_RANDOM;
            flow_generate(&board, &answer, &run, level, i);
            flow_generate(&repeat, &other, &run, level, i);
            assert(!memcmp(&board, &repeat, sizeof(board)) && !memcmp(&answer, &other, sizeof(answer)));
            if (mode == FLOW_CAMPAIGN && i < FLOW_STAGES) {
                assert(board.side == 5 + i / 10);
                memcpy(stages[i], board.ends, sizeof(board.ends));
                for (unsigned prior = 0; prior < i; ++prior)
                    assert(memcmp(stages[i], stages[prior], sizeof(board.ends)));
            }
            if (mode == FLOW_DAILY || mode == FLOW_CAMPAIGN) {
                flow_generate(&repeat, &other, &run, level, i + 1);
                assert(!memcmp(&board, &repeat, sizeof(board)));
            }
            if (mode == FLOW_PRECISION)
                assert(flow_move_limit(&run, board.side * board.side) > (unsigned)(board.side * board.side));
            if (mode == FLOW_TIME) assert(flow_time_limit(&run, board.side) >= 60);
            solve(board, &answer);
        }
    }
    for (unsigned level = 0; level <= PUZZLE_RANDOM; ++level) {
        PuzzleBoard legacy;
        puzzle_build(&legacy, PUZZLE_FLOW, level, 9999);
        flow_generate(&board, &answer, &(FlowRun){0}, level, 9999);
        assert(!memcmp(&board, &legacy.pipe, sizeof(board)));
    }
}

static void test_progress(void)
{
    FlowProfile profile;
    flow_load(&profile);
    assert(flow_unlocked_stage(&profile) == 0 && flow_unlocked_palettes(&profile) == 1);
    FlowRun run = {.mode = FLOW_CAMPAIGN, .elapsed_us = 32000000};
    flow_record(&profile, &run, 25, 25, 3);
    flow_record(&profile, &run, 25, 25, 4);
    assert(flow_unlocked_stage(&profile) == 1 && profile.stars[0] == 3 && profile.clears == 1);
    run.round = 1;
    run.hints = 2;
    flow_record(&profile, &run, 25, 34, 8);
    assert(profile.stars[1] == 1 && profile.clears == 2);
    run = (FlowRun){.mode = FLOW_DAILY, .date = 20261211, .elapsed_us = 16000000};
    flow_record(&profile, &run, 25, 27, 5);
    run.elapsed_us = 15000000;
    flow_record(&profile, &run, 25, 27, 6);
    assert(profile.daily_best_us == 15000000 && profile.clears == 3 && flow_unlocked_palettes(&profile) == 2);
    run = (FlowRun){.mode = FLOW_ENDLESS, .round = 4};
    flow_record(&profile, &run, 36, 36, 58);
    assert(profile.best_endless == 5);
    profile.palette = 1;
    assert(flow_save(&profile));
    FlowProfile loaded;
    flow_load(&loaded);
    assert(!memcmp(&profile, &loaded, sizeof(profile)));
    assert(rename("paths.dat", "paths.bak") == 0);
    flow_load(&loaded);
    assert(loaded.palette == 1 && loaded.clears == profile.clears);
}

static void render(const PipeBoard *board, const PipeBoard *answer, int hint)
{
    labels = 0;
    int side = board->side;
    flow_view_draw((FlowViewport){(WIDTH - side * 29) / 2, (HEIGHT - side * 27) / 2,
                                 29, 27}, board, answer, 0, -1, hint, 0);
    assert(labels == board->pairs * 2u && opaque > 100);
}

static void test_render(void)
{
    PipeBoard board, answer;
    pipe_make(&board, &answer, PUZZLE_RANDOM, 7, 89);
    flow_view_deal();
    render(&board, &answer, -1);
    double deal = frame;
    for (unsigned i = 0; i < 50; ++i) flow_view_step();
    render(&board, &answer, -1);
    assert(frame != deal && effects == 0);
    render(&board, &answer, 0);
    assert(effects >= 6);
    copy_pair(&board, &answer, 0);
    flow_view_connect(0);
    flow_view_step();
    render(&board, &answer, -1);
    assert(effects > 30);
    for (unsigned i = 0; i < 50; ++i) flow_view_step();
    render(&board, &answer, -1);
    assert(effects > 0 && effects < 30); /* only the traveling pulse remains */
    flow_view_win();
    for (unsigned i = 0; i < 13; ++i) flow_view_step();
    render(&board, &answer, -1);
    assert(effects > 30);
}

int main(void)
{
    test_generation();
    test_progress();
    test_render();
    puts("Color Paths boards, hints, progression, and 3D animation checks passed");
}
