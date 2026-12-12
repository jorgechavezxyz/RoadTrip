#include "puzzle_rules.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static const int dx[] = {1, 0, -1, 0}, dy[] = {0, 1, 0, -1};

static void check_tiles(PuzzleBoard puzzle)
{
    unsigned before = 0;
    for (int i = 0; i < TILE_CELLS; ++i) before += puzzle.tile.face[i] != 0;
    assert(before >= 16 && before % 2 == 0);
    while (!puzzle_solved(&puzzle, PUZZLE_MAHJONG)) {
        bool removed = false;
        for (int first = 0; first < TILE_CELLS && !removed; ++first)
            for (int second = first + 1; second < TILE_CELLS && !removed; ++second)
                removed = tile_match(&puzzle.tile, first, second);
        assert(removed);
    }
}

enum { SEARCH_SIZE = 1 << 17 };
static uint32_t keys[SEARCH_SIZE];
static WarehouseBoard queue[SEARCH_SIZE];

static bool enqueue(WarehouseBoard next, unsigned *count)
{
    uint8_t boxes[BOX_MAX];
    memcpy(boxes, next.box, sizeof(boxes));
    for (unsigned i = 0; i < next.count; ++i)
        for (unsigned j = i + 1; j < next.count; ++j)
            if (boxes[j] < boxes[i]) {
                uint8_t swap = boxes[j];
                boxes[j] = boxes[i];
                boxes[i] = swap;
            }
    uint32_t id = next.player;
    for (unsigned i = 0; i < next.count; ++i) id = (id << 6) | boxes[i];
    ++id;
    unsigned slot = (id * 2654435761u) >> 15;
    while (keys[slot] && keys[slot] != id) slot = (slot + 1) % SEARCH_SIZE;
    if (keys[slot]) return false;
    assert(*count < SEARCH_SIZE - 1);
    keys[slot] = id;
    queue[(*count)++] = next;
    return true;
}

static bool solve_warehouse(PuzzleBoard puzzle)
{
    memset(keys, 0, sizeof(keys));
    unsigned count = 0;
    enqueue(puzzle.warehouse, &count);
    for (unsigned at = 0; at < count; ++at) {
        puzzle.warehouse = queue[at];
        if (puzzle_solved(&puzzle, PUZZLE_WAREHOUSE)) return true;
        for (int d = 0; d < 4; ++d) {
            WarehouseBoard next = queue[at];
            if (warehouse_move(&next, dx[d], dy[d])) enqueue(next, &count);
        }
    }
    return false;
}

static unsigned search_budget;
static bool solve_pipe(PuzzleBoard puzzle, unsigned pair)
{
    PipeBoard *board = &puzzle.pipe;
    if (!search_budget) return false;
    --search_budget;
    if (pair == board->pairs) return puzzle_solved(&puzzle, PUZZLE_FLOW);
    if (!board->length[pair]) {
        int active;
        assert(pipe_begin(board, board->ends[pair][0], &active) && active == (int)pair);
    }
    if (pipe_connected(board, pair)) return solve_pipe(puzzle, pair + 1);
    int tail = board->path[pair][board->length[pair] - 1];
    for (int d = 0; d < 4; ++d) {
        int next = puzzle_neighbor(tail, board->side, board->side, dx[d], dy[d]);
        if (next < 0 || pipe_owner(board, next, NULL) >= 0) continue;
        PuzzleBoard move = puzzle;
        if (pipe_extend(&move.pipe, (int)pair, next) && solve_pipe(move, pair)) return true;
    }
    return false;
}

static void check_pipe(PuzzleBoard puzzle)
{
    bool reserved[PIPE_CELLS] = {false};
    const PipeBoard *pipe = &puzzle.pipe;
    assert(pipe->side >= 5 && pipe->side <= PIPE_SIDE_MAX);
    for (unsigned pair = 0; pair < pipe->pairs; ++pair)
        for (unsigned i = 0; i < 2; ++i) {
            int end = pipe->ends[pair][i];
            assert(end < pipe->side * pipe->side && !reserved[end]);
            reserved[end] = true;
        }
}

static void check_warehouse_touch(void)
{
    PuzzleBoard puzzle;
    puzzle_build(&puzzle, PUZZLE_WAREHOUSE, 0, 0);
    WarehouseBoard *board = &puzzle.warehouse;
    const int crate = 2 * WAREHOUSE_W + 2;
    assert(warehouse_tap(board, crate) == 0); /* distant crate */
    assert(warehouse_tap(board, crate - 1) == 4);
    assert(board->player == crate - 1 && warehouse_box(board, crate) >= 0);
    assert(warehouse_tap(board, crate) == 1); /* adjacent crate */
    assert(board->player == crate && warehouse_box(board, crate + 1) >= 0);
    assert(warehouse_tap(board, crate + 1) == 0); /* wall behind crate */
    assert(warehouse_tap(board, crate + 2) == 0); /* wall */
    assert(warehouse_tap(board, -1) == 0 && board->player == crate);
}

int main(void)
{
    check_warehouse_touch();
    PuzzleBoard built_warehouse[PUZZLE_BUILT_INS];
    unsigned new_warehouses = 0;
    for (unsigned kind = 0; kind < PUZZLE_COUNT; ++kind) {
        for (unsigned level = 0; level <= PUZZLE_RANDOM; ++level) {
            unsigned seeds = level < PUZZLE_RANDOM ? 1 : 128;
            for (unsigned seed = 0; seed < seeds; ++seed) {
                PuzzleBoard puzzle, repeat;
                puzzle_build(&puzzle, (PuzzleKind)kind, level, seed);
                puzzle_build(&repeat, (PuzzleKind)kind, level, seed);
                assert(!memcmp(&repeat, &puzzle, sizeof(puzzle)));
                assert(!puzzle_solved(&puzzle, (PuzzleKind)kind));
                if (kind == PUZZLE_FLOW) {
                    check_pipe(puzzle);
                    if (level < PUZZLE_RANDOM || seed < 12) {
                        search_budget = 4000000;
                        if (!solve_pipe(puzzle, 0)) {
                            fprintf(stderr, "Path search failed at level %u seed %u, remaining budget %u\n",
                                    level, seed, search_budget);
                            return 1;
                        }
                    }
                } else if (kind == PUZZLE_MAHJONG) check_tiles(puzzle);
                else {
                    if (level < PUZZLE_RANDOM) built_warehouse[level] = puzzle;
                    else {
                        bool distinct = true;
                        for (int i = 0; i < PUZZLE_BUILT_INS; ++i)
                            distinct &= memcmp(&puzzle, &built_warehouse[i], sizeof(puzzle)) != 0;
                        new_warehouses += distinct;
                    }
                    if (!solve_warehouse(puzzle)) {
                        fprintf(stderr, "Warehouse has no solution at level %u seed %u\n", level, seed);
                        return 1;
                    }
                }
            }
        }
    }
    assert(new_warehouses >= 120);
    puts("Puzzle rule, generation and solvability checks passed");
}
