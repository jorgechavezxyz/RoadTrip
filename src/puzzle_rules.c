#include "puzzle_rules.h"

#include <string.h>

static const int dx4[] = {1, 0, -1, 0};
static const int dy4[] = {0, 1, 0, -1};

static uint32_t next_random(uint32_t *seed)
{
    *seed = *seed * 1664525u + 1013904223u;
    return *seed ^ (*seed >> 16);
}

static unsigned choose(uint32_t *seed, unsigned count)
{
    return next_random(seed) % count;
}

int puzzle_neighbor(int cell, int width, int height, int dx, int dy)
{
    if (width <= 0 || height <= 0 || cell < 0 || cell / width >= height) return -1;
    int x = cell % width + dx, y = cell / width + dy;
    return x >= 0 && x < width && y >= 0 && y < height ? y * width + x : -1;
}

static bool adjacent(int first, int second, int width, int height)
{
    for (int d = 0; d < 4; ++d)
        if (puzzle_neighbor(first, width, height, dx4[d], dy4[d]) == second) return true;
    return false;
}

static void reverse(uint8_t *cells, int first, int last)
{
    while (first < last) {
        uint8_t swap = cells[first];
        cells[first++] = cells[last];
        cells[last--] = swap;
    }
}

/* Start with a full serpentine route. Join one end to a nonconsecutive
 * neighbor and reverse the intervening segment to keep a single full route. */
static void pipe_route(uint8_t route[PIPE_CELLS], int side, uint32_t *seed)
{
    int count = side * side;
    for (int i = 0; i < count; ++i) {
        int row = i / side, col = i % side;
        route[i] = (uint8_t)(row * side + (row % 2 ? side - 1 - col : col));
    }
    for (int i = 0; i < 5 * count; ++i) {
        bool at_start = choose(seed, 2) != 0;
        int end = at_start ? 0 : count - 1;
        int dir = (int)choose(seed, 4);
        int next = puzzle_neighbor(route[end], side, side, dx4[dir], dy4[dir]);
        if (next < 0) continue;
        int at = 0;
        while (at < count && route[at] != next) ++at;
        if (at == count) continue;
        if (at_start) reverse(route, 0, at - 1);
        else reverse(route, at + 1, count - 1);
    }
}

static void pipe_endpoints(PipeBoard *board, const uint8_t *route, const uint8_t *lengths)
{
    int at = 0;
    for (unsigned p = 0; p < board->pairs; ++p) {
        board->ends[p][0] = route[at];
        at += lengths[p];
        board->ends[p][1] = route[at - 1];
    }
}

static void pipe_answer(PipeBoard *answer, const PipeBoard *board, const uint8_t *route, const uint8_t *lengths)
{
    if (!answer) return;
    *answer = *board;
    unsigned at = 0;
    for (unsigned pair = 0; pair < board->pairs; ++pair) {
        answer->length[pair] = lengths[pair];
        memcpy(answer->path[pair], route + at, lengths[pair]);
        at += lengths[pair];
    }
}

void pipe_make(PipeBoard *board, PipeBoard *answer, unsigned level, unsigned size, uint32_t seed)
{
    static const uint8_t built_in[][PIPE_CELLS] = {
        {0,1,2,3,4,9,14,19,24,23,22,21,20,15,16,17,18,13,8,7,12,11,10,5,6},
        {0,1,2,3,4,5,11,17,23,29,35,34,33,32,31,30,24,25,26,27,28,22,16,10,9,8,7,6,12,13,14,15,21,20,19,18},
        {0,1,2,3,4,5,6,13,20,27,34,41,48,47,46,45,44,43,42,35,36,37,38,39,40,33,26,19,12,11,10,9,8,7,14,15,16,17,18,25,32,31,30,29,28,21,22,23,24}
    };
    static const uint8_t lengths[][PIPE_PAIRS] = {
        {5, 6, 5, 5, 4}, {5, 5, 7, 7, 5, 7}, {5, 6, 8, 6, 7, 7, 5, 5}
    };
    memset(board, 0, sizeof(*board));
    if (level < PUZZLE_RANDOM) board->side = (uint8_t)(5 + level);
    else board->side = (uint8_t)(size >= 5 && size <= PIPE_SIDE_MAX ? size : 5 + choose(&seed, 3));
    board->pairs = board->side == 7 ? 8 : board->side;
    if (level < PUZZLE_RANDOM) {
        pipe_endpoints(board, built_in[level], lengths[level]);
        pipe_answer(answer, board, built_in[level], lengths[level]);
        return;
    }
    uint8_t route[PIPE_CELLS] = {0}, split[PIPE_PAIRS];
    int side = board->side;
    pipe_route(route, side, &seed);
    /* Try several partitions to avoid trivial pairs with adjacent endpoints. */
    for (int attempt = 0; attempt < 96; ++attempt) {
        unsigned remaining = (unsigned)(side * side), at = 0;
        bool separated = true;
        for (unsigned p = 0; p < board->pairs; ++p) {
            unsigned after = board->pairs - p - 1;
            unsigned min = remaining > 9 * after ? remaining - 9 * after : 3;
            if (min < 3) min = 3;
            unsigned max = remaining - 3 * after;
            if (max > 9) max = 9;
            split[p] = (uint8_t)(min + choose(&seed, max - min + 1));
            separated &= !adjacent(route[at], route[at + split[p] - 1], side, side);
            at += split[p];
            remaining -= split[p];
        }
        if (separated) break;
    }
    pipe_endpoints(board, route, split);
    pipe_answer(answer, board, route, split);
}

int pipe_owner(const PipeBoard *board, int cell, int *position)
{
    for (unsigned p = 0; p < board->pairs; ++p)
        for (unsigned i = 0; i < board->length[p]; ++i)
            if (board->path[p][i] == cell) {
                if (position) *position = (int)i;
                return (int)p;
            }
    return -1;
}

bool pipe_connected(const PipeBoard *board, unsigned pair)
{
    unsigned length = board->length[pair];
    return length > 1 && (board->path[pair][length - 1] == board->ends[pair][0] ||
                          board->path[pair][length - 1] == board->ends[pair][1]);
}

bool pipe_begin(PipeBoard *board, int cell, int *pair)
{
    for (unsigned p = 0; p < board->pairs; ++p)
        if (cell == board->ends[p][0] || cell == board->ends[p][1]) {
            board->length[p] = 1;
            board->path[p][0] = (uint8_t)cell;
            *pair = (int)p;
            return true;
        }
    int at;
    int owner = pipe_owner(board, cell, &at);
    if (owner < 0) return false;
    board->length[owner] = (uint8_t)(at + 1);
    *pair = owner;
    return true;
}

bool pipe_extend(PipeBoard *board, int pair, int cell)
{
    if (pair < 0 || pair >= board->pairs || cell < 0 || cell >= board->side * board->side) return false;
    unsigned length = board->length[pair];
    if (!length || !adjacent(board->path[pair][length - 1], cell, board->side, board->side)) return false;
    int position;
    int owner = pipe_owner(board, cell, &position);
    if (owner == pair) {
        board->length[pair] = (uint8_t)(position + 1);
        return true;
    }
    if (owner >= 0 || pipe_connected(board, (unsigned)pair)) return false;
    for (unsigned p = 0; p < board->pairs; ++p)
        if ((int)p != pair && (cell == board->ends[p][0] || cell == board->ends[p][1])) return false;
    board->path[pair][length] = (uint8_t)cell;
    board->length[pair] = (uint8_t)(length + 1);
    return true;
}

bool tile_free(const TileBoard *board, int cell)
{
    if (cell < 0 || cell >= TILE_CELLS || !board->face[cell]) return false;
    if (cell < TILE_LAYER && board->face[cell + TILE_LAYER]) return false;
    int x = cell % TILE_W;
    return x == 0 || x == TILE_W - 1 || !board->face[cell - 1] || !board->face[cell + 1];
}

bool tile_match(TileBoard *board, int first, int second)
{
    if (first == second || !tile_free(board, first) || !tile_free(board, second) ||
        board->face[first] != board->face[second]) return false;
    board->face[first] = board->face[second] = 0;
    return true;
}

/* Initial boards are horizontally symmetric and have at most 26 pairs. */
static void tile_assign(TileBoard *board, uint32_t seed, bool mirror_only)
{
    int pairs = 0;
    for (int i = 0; i < TILE_CELLS; ++i) pairs += board->face[i] != 0;
    pairs /= 2;
    TileBoard remaining = *board;
    uint8_t faces[26];
    for (int i = 0; i < 26; ++i) faces[i] = (uint8_t)(i + 1);
    for (int i = 25; i > 0; --i) {
        unsigned at = choose(&seed, (unsigned)i + 1);
        uint8_t swap = faces[i];
        faces[i] = faces[at];
        faces[at] = swap;
    }
    /* Symmetry guarantees at least one mirrored pair of exposed tiles.
     * When two mirrored groups are free, cross-pair them for variety and
     * remove both pairs together to preserve symmetry for the next draw. */
    for (int p = 0; p < pairs;) {
        int options[TILE_CELLS / 2], count = 0;
        for (int i = 0; i < TILE_CELLS; ++i)
            if (i % TILE_W < TILE_W / 2 && tile_free(&remaining, i)) options[count++] = i;
        int first = options[choose(&seed, (unsigned)count)];
        int mate = first + TILE_W - 1 - 2 * (first % TILE_W);
        int second = first, other = mate;
        if (count > 1 && !mirror_only) {
            while (second == first) second = options[choose(&seed, (unsigned)count)];
            other = second + TILE_W - 1 - 2 * (second % TILE_W);
        }
        board->face[first] = board->face[other] = faces[p++];
        remaining.face[first] = remaining.face[other] = 0;
        if (second != first) {
            board->face[second] = board->face[mate] = faces[p++];
            remaining.face[second] = remaining.face[mate] = 0;
        }
    }
}

static void tile_build(TileBoard *board, unsigned level, uint32_t seed)
{
    /* Rows specify symmetric widths for the base and upper layer. */
    static const uint8_t shapes[][2][TILE_H] = {
        {{4, 6, 6, 4}, {0, 2, 2, 0}},
        {{6, 8, 8, 6}, {2, 4, 4, 2}},
        {{8, 8, 8, 8}, {4, 6, 6, 4}}
    };
    bool fixed = level < PUZZLE_RANDOM;
    if (fixed) seed = 0x63ea779cu + level;
    for (int z = 0; z < 2; ++z) {
        for (int y = 0; y < TILE_H; ++y) {
            int width = fixed ? shapes[level][z][y] :
                        z == 0 ? 4 + 2 * (int)choose(&seed, 3) : 2 * (int)choose(&seed, 3);
            int row = z * TILE_LAYER + y * TILE_W;
            for (int x = (TILE_W - width) / 2; x < (TILE_W + width) / 2; ++x)
                board->face[row + x] = 1;
        }
    }
    tile_assign(board, seed, false);
}

bool tile_hint(const TileBoard *board, int *first, int *second)
{
    int free_faces[27];
    for (int i = 0; i < 27; ++i) free_faces[i] = -1;
    for (int i = 0; i < TILE_CELLS; ++i) {
        if (!tile_free(board, i)) continue;
        unsigned face = board->face[i];
        if (face >= sizeof(free_faces) / sizeof(free_faces[0])) continue;
        if (free_faces[face] >= 0) {
            *first = free_faces[face];
            *second = i;
            return true;
        }
        free_faces[face] = i;
    }
    return false;
}

void tile_drop(TileBoard *board)
{
    for (int x = 0; x < TILE_W; ++x) {
        int next = (TILE_H - 1) * TILE_W + x;
        for (int at = next; at >= 0; at -= TILE_W)
            if (board->face[at]) {
                unsigned face = board->face[at];
                board->face[at] = 0;
                board->face[next] = (uint8_t)face;
                next -= TILE_W;
            }
    }
}

void tile_build_shape(TileBoard *board, const uint8_t rows[TILE_H * 2], uint32_t seed, bool gravity)
{
    for (int i = 0; i < TILE_CELLS; ++i)
        board->face[i] = (uint8_t)((rows[i / TILE_W] >> (i % TILE_W)) & 1);
    if (gravity) tile_drop(board);
    tile_assign(board, seed, gravity);
}

bool tile_shuffle(TileBoard *board, uint32_t seed)
{
    TileBoard remaining = *board, next = *board;
    int first, second;
    bool changed = false;
    while (tile_hint(&remaining, &first, &second)) {
        bool other_free[TILE_CELLS];
        for (int i = 0; i < TILE_CELLS; ++i) other_free[i] = tile_free(&remaining, i);
        tile_match(&remaining, first, second);
        int a, b;
        if (tile_hint(&remaining, &a, &b) && other_free[a] && other_free[b]) {
            int exchange = choose(&seed, 2) ? a : b;
            uint8_t face = next.face[second];
            next.face[second] = next.face[exchange];
            next.face[exchange] = face;
            tile_match(&remaining, a, b);
            changed = true;
        }
    }
    for (int i = 0; i < TILE_CELLS; ++i)
        if (remaining.face[i]) return false;
    /* If the first two pairs cannot both be exposed together, swap the
     * markings of two remaining pairs without changing their removal order. */
    if (!changed) {
        unsigned a = 0, b = 0;
        for (int i = 0; i < TILE_CELLS; ++i) {
            unsigned face = next.face[i];
            if (!face) continue;
            if (!a) a = face;
            else if (face != a) { b = face; break; }
        }
        if (!b) return false;
        for (int i = 0; i < TILE_CELLS; ++i)
            if (next.face[i] == a) next.face[i] = (uint8_t)b;
            else if (next.face[i] == b) next.face[i] = (uint8_t)a;
    }
    *board = next;
    return true;
}

int warehouse_box(const WarehouseBoard *board, int cell)
{
    for (unsigned box = 0; box < board->count; ++box)
        if (board->box[box] == cell) return (int)box;
    return -1;
}

static bool warehouse_open(const WarehouseBoard *board, int cell)
{
    return cell >= 0 && cell < WAREHOUSE_CELLS && board->terrain[cell] != WAREHOUSE_WALL && warehouse_box(board, cell) < 0;
}

bool warehouse_move(WarehouseBoard *board, int dx, int dy)
{
    if ((dx != 0) == (dy != 0) || dx < -1 || dx > 1 || dy < -1 || dy > 1) return false;
    int next = puzzle_neighbor(board->player, WAREHOUSE_W, WAREHOUSE_H, dx, dy);
    if (next < 0 || board->terrain[next] == WAREHOUSE_WALL) return false;
    int box = warehouse_box(board, next);
    if (box >= 0) {
        int beyond = puzzle_neighbor(next, WAREHOUSE_W, WAREHOUSE_H, dx, dy);
        if (!warehouse_open(board, beyond)) return false;
        board->box[box] = (uint8_t)beyond;
    }
    board->player = (uint8_t)next;
    return true;
}

static void warehouse_parse(WarehouseBoard *board, const char *level)
{
    for (int i = 0; i < WAREHOUSE_CELLS; ++i) {
        char ch = level[i];
        if (ch == '#') board->terrain[i] = WAREHOUSE_WALL;
        else if (ch == '.' || ch == '*') board->terrain[i] = WAREHOUSE_TARGET;
        if (ch == '@') board->player = (uint8_t)i;
        if (ch == '$' || ch == '*') board->box[board->count++] = (uint8_t)i;
    }
}

static void warehouse_distances(const WarehouseBoard *board, uint8_t steps[WAREHOUSE_CELLS], uint8_t *parents)
{
    int queue[WAREHOUSE_CELLS] = {board->player}, count = 1;
    memset(steps, UINT8_MAX, WAREHOUSE_CELLS);
    steps[board->player] = 0;
    for (int i = 0; i < count; ++i)
        for (int d = 0; d < 4; ++d) {
            int next = puzzle_neighbor(queue[i], WAREHOUSE_W, WAREHOUSE_H, dx4[d], dy4[d]);
            if (warehouse_open(board, next) && steps[next] == UINT8_MAX) {
                steps[next] = (uint8_t)(steps[queue[i]] + 1);
                if (parents) parents[next] = (uint8_t)queue[i];
                queue[count++] = next;
            }
        }
}

/* Move to a touched floor square by the shortest crate-free route.
 * Touching an adjacent crate is equivalent to one directional push. */
unsigned warehouse_tap_route(WarehouseBoard *board, int cell, uint8_t route[WAREHOUSE_CELLS])
{
    if (cell < 0 || cell >= WAREHOUSE_CELLS || cell == board->player) return 0;
    if (warehouse_box(board, cell) >= 0) {
        int dx = cell % WAREHOUSE_W - board->player % WAREHOUSE_W;
        int dy = cell / WAREHOUSE_W - board->player / WAREHOUSE_W;
        if (!warehouse_move(board, dx, dy)) return 0;
        if (route) route[0] = board->player;
        return 1;
    }
    if (!warehouse_open(board, cell)) return 0;
    uint8_t steps[WAREHOUSE_CELLS], parents[WAREHOUSE_CELLS];
    warehouse_distances(board, steps, route ? parents : NULL);
    if (steps[cell] == UINT8_MAX) return 0;
    if (route) {
        int at = cell;
        for (unsigned i = steps[cell]; i > 0; --i) {
            route[i - 1] = (uint8_t)at;
            at = parents[at];
        }
    }
    board->player = (uint8_t)cell;
    return steps[cell];
}

unsigned warehouse_tap(WarehouseBoard *board, int cell)
{
    return warehouse_tap_route(board, cell, NULL);
}

void warehouse_dead_squares(const WarehouseBoard *board, bool dead[WAREHOUSE_CELLS])
{
    int queue[WAREHOUSE_CELLS], count = 0;
    for (int cell = 0; cell < WAREHOUSE_CELLS; ++cell) {
        dead[cell] = board->terrain[cell] != WAREHOUSE_TARGET;
        if (!dead[cell]) queue[count++] = cell;
    }
    for (int head = 0; head < count; ++head) {
        for (unsigned dir = 0; dir < 4; ++dir) {
            int from = puzzle_neighbor(queue[head], WAREHOUSE_W, WAREHOUSE_H, dx4[dir], dy4[dir]);
            if (from < 0 || !dead[from] || board->terrain[from] == WAREHOUSE_WALL) continue;
            int stand = puzzle_neighbor(from, WAREHOUSE_W, WAREHOUSE_H, dx4[dir], dy4[dir]);
            if (stand < 0 || board->terrain[stand] == WAREHOUSE_WALL) continue;
            dead[from] = false;
            queue[count++] = from;
        }
    }
}

unsigned warehouse_stuck(const WarehouseBoard *board, const bool dead[WAREHOUSE_CELLS])
{
    unsigned stuck = 0;
    for (unsigned box = 0; box < board->count; ++box)
        if (dead[board->box[box]]) stuck |= 1u << box;
    /* In a full 2x2 of crates and walls, any push would require an
     * occupied destination or a player standing in an occupied square. */
    for (int row = 0; row + 1 < WAREHOUSE_H; ++row) {
        for (int col = 0; col + 1 < WAREHOUSE_W; ++col) {
            int at = row * WAREHOUSE_W + col;
            int cells[] = {at, at + 1, at + WAREHOUSE_W, at + WAREHOUSE_W + 1};
            unsigned boxes = 0, occupied = 0;
            for (int i = 0; i < 4; ++i) {
                int box = warehouse_box(board, cells[i]);
                occupied += box >= 0 || board->terrain[cells[i]] == WAREHOUSE_WALL;
                if (box >= 0 && board->terrain[cells[i]] != WAREHOUSE_TARGET) boxes |= 1u << box;
            }
            if (occupied == 4) stuck |= boxes;
        }
    }
    return stuck;
}

static const char warehouse_levels[][WAREHOUSE_CELLS + 1] = {
    "#########"
    "#       #"
    "# $ # . #"
    "#   @   #"
    "# . # $ #"
    "#       #"
    "#########",

    "#########"
    "#   #   #"
    "# $ . $ #"
    "# #   # #"
    "#   @   #"
    "# .     #"
    "#########",

    "#########"
    "#  .    #"
    "# #$# $ #"
    "#   @   #"
    "# #$#.# #"
    "#   .   #"
    "#########"
};

unsigned warehouse_make(WarehouseBoard *board, unsigned level, uint32_t seed, unsigned boxes, unsigned scramble)
{
    memset(board, 0, sizeof(*board));
    static const uint8_t preset_pushes[] = {4, 7, 6};
    if (level < PUZZLE_RANDOM) {
        warehouse_parse(board, warehouse_levels[level]);
        return preset_pushes[level];
    }
    if (scramble == 0) scramble = 9;
    if (scramble > 32) scramble = 32;
    WarehouseBoard best = {0};
    unsigned best_pushes = 0, best_score = 0;
    for (int attempt = 0; attempt < 24; ++attempt) {
        WarehouseBoard next = {0};
        for (int i = 0; i < WAREHOUSE_CELLS; ++i)
            if (i % WAREHOUSE_W == 0 || i % WAREHOUSE_W == WAREHOUSE_W - 1 ||
                i / WAREHOUSE_W == 0 || i / WAREHOUSE_W == WAREHOUSE_H - 1)
                next.terrain[i] = WAREHOUSE_WALL;
        for (int w = 0; w < 5; ++w) {
            int x = 2 + (int)choose(&seed, WAREHOUSE_W - 4);
            int y = 2 + (int)choose(&seed, WAREHOUSE_H - 4);
            next.terrain[y * WAREHOUSE_W + x] = WAREHOUSE_WALL;
        }
        uint8_t floor[WAREHOUSE_CELLS];
        unsigned count = 0;
        for (int i = 0; i < WAREHOUSE_CELLS; ++i)
            if (next.terrain[i] == WAREHOUSE_FLOOR) floor[count++] = (uint8_t)i;
        next.count = (uint8_t)(boxes == 2 || boxes == 3 ? boxes : 2 + choose(&seed, 2));
        for (unsigned i = 0; i < next.count; ++i) {
            unsigned at = choose(&seed, count);
            next.box[i] = floor[at];
            next.terrain[floor[at]] = WAREHOUSE_TARGET;
            floor[at] = floor[--count];
        }
        next.player = floor[choose(&seed, count)];

        /* From a solved layout, walk to a crate and pull it. Reversing the
         * walk and pulls gives a legal solution using only forward pushes. */
        for (int step = 0; step < 32; ++step) {
            uint8_t steps[WAREHOUSE_CELLS];
            warehouse_distances(&next, steps, NULL);
            int options[BOX_MAX * 4], options_count = 0;
            for (unsigned b = 0; b < next.count; ++b) {
                for (int d = 0; d < 4; ++d) {
                    int beside = puzzle_neighbor(next.box[b], WAREHOUSE_W, WAREHOUSE_H, dx4[d], dy4[d]);
                    if (beside < 0 || steps[beside] == UINT8_MAX) continue;
                    int beyond = puzzle_neighbor(beside, WAREHOUSE_W, WAREHOUSE_H, dx4[d], dy4[d]);
                    if (warehouse_open(&next, beyond)) options[options_count++] = (int)b * 4 + d;
                }
            }
            if (!options_count) break;
            int pull = options[choose(&seed, (unsigned)options_count)];
            int b = pull / 4, d = pull % 4;
            next.box[b] = (uint8_t)puzzle_neighbor(next.box[b], WAREHOUSE_W, WAREHOUSE_H, dx4[d], dy4[d]);
            next.player = (uint8_t)puzzle_neighbor(next.box[b], WAREHOUSE_W, WAREHOUSE_H, dx4[d], dy4[d]);
            unsigned moved = 0, distance = 0;
            for (unsigned i = 0; i < next.count; ++i) {
                int cell = next.box[i], closest = WAREHOUSE_W + WAREHOUSE_H;
                if (next.terrain[cell] != WAREHOUSE_TARGET) ++moved;
                for (int target = 0; target < WAREHOUSE_CELLS; ++target) {
                    if (next.terrain[target] != WAREHOUSE_TARGET) continue;
                    int x = target % WAREHOUSE_W - cell % WAREHOUSE_W;
                    int y = target / WAREHOUSE_W - cell / WAREHOUSE_W;
                    int dist = (x < 0 ? -x : x) + (y < 0 ? -y : y);
                    if (dist < closest) closest = dist;
                }
                distance += (unsigned)closest;
            }
            unsigned pushes = (unsigned)step + 1;
            if (pushes >= scramble && moved == next.count && distance >= next.count + 2u) {
                *board = next;
                return pushes;
            }
            /* Retain a solvable alternative with the requested crate count,
             * even if it misses the full scramble target. */
            unsigned score = moved * 20 + distance;
            if ((boxes == 2 || boxes == 3) && moved && score > best_score) {
                best = next;
                best_score = score;
                best_pushes = pushes;
            }
        }
    }
    if (best_pushes) {
        *board = best;
        return best_pushes;
    }
    /* Fall back to a verified level with the requested number of crates. */
    unsigned fallback = boxes == 2 ? seed % 2 : boxes == 3 ? 2 : seed % PUZZLE_BUILT_INS;
    warehouse_parse(board, warehouse_levels[fallback]);
    return preset_pushes[fallback];
}

void puzzle_build(PuzzleBoard *board, PuzzleKind kind, unsigned level, uint32_t seed)
{
    memset(board, 0, sizeof(*board));
    if (kind == PUZZLE_FLOW) pipe_make(&board->pipe, NULL, level, 0, seed);
    else if (kind == PUZZLE_MAHJONG) tile_build(&board->tile, level, seed);
    else warehouse_make(&board->warehouse, level, seed, 0, 0);
}

bool puzzle_solved(const PuzzleBoard *board, PuzzleKind kind)
{
    if (kind == PUZZLE_FLOW) {
        unsigned used = 0;
        for (unsigned p = 0; p < board->pipe.pairs; ++p) {
            if (!pipe_connected(&board->pipe, p)) return false;
            used += board->pipe.length[p];
        }
        return used == (unsigned)(board->pipe.side * board->pipe.side);
    }
    if (kind == PUZZLE_MAHJONG) {
        for (int i = 0; i < TILE_CELLS; ++i)
            if (board->tile.face[i]) return false;
        return true;
    }
    for (unsigned i = 0; i < board->warehouse.count; ++i)
        if (board->warehouse.terrain[board->warehouse.box[i]] != WAREHOUSE_TARGET) return false;
    return true;
}
