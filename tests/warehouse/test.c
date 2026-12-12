#include "warehouse_modes.h"
#include "warehouse_view.h"

#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const int dx[] = {0, 1, 0, -1}, dy[] = {1, 0, -1, 0};
static unsigned sparks;
static double geometry;

void gpu_triangles(const DrawTriangleBatch *batches, unsigned n)
{
    assert(n == 2 && batches[0].count > 200 && batches[0].blend == BATCH_SOLID && batches[1].blend == BATCH_ALPHA);
    sparks = batches[1].count;
    geometry = 0;
    for (unsigned i = 0; i < n; ++i)
        for (unsigned k = 0; k < batches[i].count; ++k)
            for (unsigned j = 0; j < 3; ++j) {
                DrawVertex v = batches[i].triangles[k].vertices[j];
                assert(isfinite(v.x) && isfinite(v.y));
                assert(v.x >= 0 && v.x < WIDTH && v.y >= 0 && v.y < HEIGHT);
                geometry += v.x * (j + 1) + v.y;
            }
}

static bool docked(const WarehouseBoard *board)
{
    for (unsigned i = 0; i < board->count; ++i)
        if (board->terrain[board->box[i]] != WAREHOUSE_TARGET) return false;
    return true;
}

enum { QUEUE_MAX = 32768, HASH_MAX = 65536 };
static unsigned keys[HASH_MAX];
static struct { unsigned pushes; WarehouseBoard board; } queue[QUEUE_MAX];

static int reachable(const WarehouseBoard *board, bool visited[WAREHOUSE_CELLS])
{
    int list[WAREHOUSE_CELLS] = {board->player};
    int used = 1, first = board->player;
    visited[board->player] = true;
    for (int i = 0; i < used; ++i) {
        for (unsigned d = 0; d < 4; ++d) {
            int at = puzzle_neighbor(list[i], WAREHOUSE_W, WAREHOUSE_H, dx[d], dy[d]);
            if (at < 0 || visited[at] || board->terrain[at] == WAREHOUSE_WALL || warehouse_box(board, at) >= 0) continue;
            if (at < first) first = at;
            visited[at] = true;
            list[used++] = at;
        }
    }
    return first;
}

static bool mark(WarehouseBoard *board)
{
    bool visited[WAREHOUSE_CELLS] = {false};
    unsigned key = (unsigned)reachable(board, visited);
    /* Sort by cell in the key so physically identical states compare equal. */
    for (unsigned cell = 0; cell < WAREHOUSE_CELLS; ++cell)
        if (warehouse_box(board, (int)cell) >= 0) key = key * 64 + cell;
    ++key;
    unsigned slot = (key * 2654435761u) >> 16;
    while (keys[slot] && keys[slot] != key) slot = (slot + 1) % HASH_MAX;
    if (keys[slot]) return false;
    keys[slot] = key;
    return true;
}

/* Independent breadth-first search over pushes. Walking changes only
 * reachability, so each generated solution is checked with its actual par. */
static unsigned solve(WarehouseBoard board, unsigned limit, bool prune)
{
    bool dead[WAREHOUSE_CELLS];
    warehouse_dead_squares(&board, dead);
    memset(keys, 0, sizeof(keys));
    queue[0].board = board;
    queue[0].pushes = 0;
    assert(mark(&board));
    unsigned used = 1;
    for (unsigned i = 0; i < used; ++i) {
        board = queue[i].board;
        unsigned pushed = queue[i].pushes;
        if (docked(&board)) return pushed;
        if (pushed >= limit) continue;
        bool visited[WAREHOUSE_CELLS] = {false};
        reachable(&board, visited);
        for (unsigned b = 0; b < board.count; ++b)
            for (unsigned d = 0; d < 4; ++d) {
                int behind = puzzle_neighbor(board.box[b], WAREHOUSE_W, WAREHOUSE_H, -dx[d], -dy[d]);
                if (behind < 0 || !visited[behind]) continue;
                WarehouseBoard moved = board;
                moved.player = (uint8_t)behind;
                if (!warehouse_move(&moved, dx[d], dy[d])) continue;
                if (prune && warehouse_stuck(&moved, dead)) continue;
                if (!mark(&moved)) continue;
                assert(used < QUEUE_MAX);
                queue[used].board = moved;
                queue[used++].pushes = pushed + 1;
            }
    }
    return UINT_MAX;
}

static void check_room(WarehouseBoard board, unsigned par)
{
    assert(board.count >= 2 && board.count <= BOX_MAX && !docked(&board));
    bool dead[WAREHOUSE_CELLS];
    warehouse_dead_squares(&board, dead);
    assert(warehouse_stuck(&board, dead) == 0);
    assert(solve(board, par, true) <= par);
}

static void test_levels(void)
{
    WarehouseBoard board, repeat, archive[CRATE_STAGES];
    for (unsigned stage = 0; stage < CRATE_STAGES; ++stage) {
        CrateRun run = {.mode = CRATE_CAMPAIGN, .stage = stage};
        unsigned par = crate_make(&board, &run, PUZZLE_RANDOM, 99);
        assert(crate_make(&repeat, &run, PUZZLE_RANDOM, 100) == par);
        assert(!memcmp(&repeat, &board, sizeof(board)));
        check_room(board, par);
        if (stage < PUZZLE_BUILT_INS)
            assert(solve(board, par, false) == par);
        for (unsigned i = 0; i < stage; ++i) assert(memcmp(&archive[i], &board, sizeof(board)));
        archive[stage] = board;
    }
    for (unsigned mode = CRATE_FREE; mode < CRATE_MODE_COUNT; ++mode)
        for (unsigned seed = 0; seed < 28; ++seed) {
            CrateRun run = {.mode = mode, .boxes = 2 + seed % 2u, .date = 20261212 + seed};
            unsigned par = crate_make(&board, &run, PUZZLE_RANDOM, seed);
            if (mode == CRATE_DAILY) {
                assert(crate_make(&repeat, &run, PUZZLE_RANDOM, seed + 1) == par);
                assert(!memcmp(&board, &repeat, sizeof(board)));
            } else assert(board.count == run.boxes);
            check_room(board, par);
            if (mode == CRATE_TRIAL) assert(crate_push_budget(&run, par) > par);
        }
}

static WarehouseViewport viewport = {72, 49, 36, 29};

static void test_controls_and_effects(void)
{
    WarehouseBoard board;
    warehouse_make(&board, 0, 0, 0, 0);
    WarehouseBoard start = board;
    uint8_t route[WAREHOUSE_CELLS];
    assert(warehouse_tap_route(&board, 19, route) == 4 && board.player == 19);
    WarehouseBoard replay = start;
    for (unsigned i = 0; i < 4; ++i) {
        int step_x = route[i] % WAREHOUSE_W - replay.player % WAREHOUSE_W;
        int step_y = route[i] / WAREHOUSE_W - replay.player / WAREHOUSE_W;
        assert(warehouse_move(&replay, step_x, step_y));
    }
    assert(!memcmp(&board, &replay, sizeof(board)));
    warehouse_view_reset();
    warehouse_view_draw(viewport, &start, 0, NULL, 0);
    double initial = geometry;
    warehouse_view_motion(&start, &board, route, 4);
    for (unsigned i = 0; i < 8; ++i) warehouse_view_step();
    warehouse_view_draw(viewport, &board, 0, NULL, 0);
    assert(geometry != initial && !sparks);

    /* Two left crates forced under the wall can never be pushed upwards. */
    WarehouseBoard blocked = start;
    blocked.box[0] = 10;
    bool dead[WAREHOUSE_CELLS];
    warehouse_dead_squares(&blocked, dead);
    assert(warehouse_stuck(&blocked, dead) & 1);
    assert(solve(blocked, 32, false) == UINT_MAX);

    board.box[0] = 20;
    board.player = 11;
    start = board;
    assert(warehouse_move(&board, 0, 1));
    assert(warehouse_move(&board, 0, 1));
    assert(board.terrain[board.box[0]] == WAREHOUSE_TARGET);
    warehouse_view_motion(&start, &board, NULL, 1);
    warehouse_view_step();
    warehouse_view_draw(viewport, &board, 2, dead, 0);
    assert(sparks > 0);
    warehouse_view_win();
    for (unsigned i = 0; i < 14; ++i) warehouse_view_step();
    warehouse_view_draw(viewport, &board, 2, NULL, 0);
    assert(sparks >= 16);
}

static void test_progress(void)
{
    CrateProfile profile;
    crate_profile_load(&profile);
    assert(!crate_unlocked(&profile) && crate_themes(&profile) == 1);
    CrateRun run = {.mode = CRATE_CAMPAIGN, .elapsed_us = 30000000, .pushes = 4};
    crate_record(&profile, &run, PUZZLE_RANDOM, 9, 4);
    crate_record(&profile, &run, PUZZLE_RANDOM, 11, 4);
    assert(profile.clears == 1 && profile.stars[0] == 3 && crate_unlocked(&profile) == 1);
    run.stage = 1;
    run.assists = 1;
    crate_record(&profile, &run, PUZZLE_RANDOM, 20, 7);
    assert(profile.stars[1] == 2);
    run = (CrateRun){.mode = CRATE_DAILY, .date = 20261212, .elapsed_us = 12000000, .pushes = 6};
    crate_record(&profile, &run, PUZZLE_RANDOM, 20, 7);
    assert(profile.daily_best == 12000000 && crate_themes(&profile) == 2);
    profile.theme = 1;
    assert(crate_profile_save(&profile));
    CrateProfile loaded;
    crate_profile_load(&loaded);
    assert(loaded.theme == 1 && loaded.stars[0] == 3 && loaded.daily_best == 12000000);
    assert(rename("crate.dat", "crate.bak") == 0);
    crate_profile_load(&loaded);
    assert(loaded.theme == 1 && loaded.clears == 3);
}

int main(void)
{
    test_levels();
    test_controls_and_effects();
    test_progress();
    puts("Crate Shift campaign, push budgets, deadlocks, touch routes, rendering and progress passed");
}
