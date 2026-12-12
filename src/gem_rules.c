#include "gem_rules.h"
#include <stdlib.h>
#include <string.h>

static uint32_t random_value(GemBoard *board)
{
    uint32_t x = board->seed ? board->seed : 0x87b168e3u;
    x ^= x << 13;
    x ^= x >> 17;
    return board->seed = x ^ (x << 5);
}

static uint64_t bit(int at) { return UINT64_C(1) << at; }

bool gem_adjacent(int a, int b)
{
    return (unsigned)a < GEM_CELLS && (unsigned)b < GEM_CELLS &&
           abs(a % GEM_SIDE - b % GEM_SIDE) + abs(a / GEM_SIDE - b / GEM_SIDE) == 1;
}

void gem_swap(GemBoard *board, int a, int b)
{
    Gem first = board->cells[a];
    board->cells[a] = board->cells[b];
    board->cells[b] = first;
}

GemMatches gem_matches(const GemBoard *board, int preferred, int other)
{
    GemMatches out = {0};
    uint64_t horizontal = 0, vertical = 0, processed = 0;
    for (int axis = 0; axis < 2; ++axis) {
        int stride = axis ? GEM_SIDE : 1;
        for (int line = 0; line < GEM_SIDE; ++line) {
            int base = line * (axis ? 1 : GEM_SIDE);
            for (int start = 0, end; start < GEM_SIDE; start = end) {
                int first = base + start * stride;
                unsigned color = board->cells[first].color;
                end = start + 1;
                while (end < GEM_SIDE && board->cells[base + end * stride].color == color) ++end;
                if (!color || end - start < 3) continue;
                uint64_t run = 0;
                for (int i = start; i < end; ++i) run |= bit(base + i * stride);
                if (axis) vertical |= run;
                else horizontal |= run;
                if (end - start >= 4) {
                    int target = -1;
                    if ((unsigned)preferred < GEM_CELLS && (run & bit(preferred)) && !board->cells[preferred].power)
                        target = preferred;
                    else if ((unsigned)other < GEM_CELLS && (run & bit(other)) && !board->cells[other].power)
                        target = other;
                    else for (int i = start; i < end; ++i) {
                        int candidate = base + i * stride;
                        if (!board->cells[candidate].power) { target = candidate; break; }
                    }
                    if (target >= 0) {
                        unsigned power = end - start >= 5 ? GEM_NOVA : axis ? GEM_COLUMN : GEM_ROW;
                        if (out.power[target] && out.power[target] != power) power = GEM_NOVA;
                        out.power[target] = (uint8_t)power;
                    }
                }
            }
        }
    }
    out.clear = horizontal | vertical;
    uint64_t crossing = horizontal & vertical;
    while (crossing) {
        int at = __builtin_ctzll(crossing);
        if (!board->cells[at].power) out.power[at] = GEM_NOVA;
        crossing &= crossing - 1;
    }
    while (out.clear & ~processed) {
        int at = __builtin_ctzll(out.clear & ~processed);
        processed |= bit(at);
        unsigned power = board->cells[at].power;
        for (int i = 0; power && i < GEM_SIDE; ++i) {
            if (power == GEM_ROW || power == GEM_NOVA) out.clear |= bit(at / GEM_SIDE * GEM_SIDE + i);
            if (power == GEM_COLUMN || power == GEM_NOVA) out.clear |= bit(at % GEM_SIDE + i * GEM_SIDE);
        }
    }
    out.count = __builtin_popcountll(out.clear);
    return out;
}

/* On a settled board only the two swapped cells can start a new match. */
static bool matches_at(const GemBoard *board, int at)
{
    unsigned color = board->cells[at].color;
    if (!color) return false;
    for (int axis = 0; axis < 2; ++axis) {
        int stride = axis ? GEM_SIDE : 1;
        int pos = axis ? at / GEM_SIDE : at % GEM_SIDE;
        int count = 1;
        for (int i = pos - 1, cell = at - stride; i >= 0 && board->cells[cell].color == color; --i, cell -= stride)
            ++count;
        for (int i = pos + 1, cell = at + stride; i < GEM_SIDE && board->cells[cell].color == color; ++i, cell += stride)
            ++count;
        if (count >= 3) return true;
    }
    return false;
}

bool gem_hint(GemBoard *board, int *a, int *b)
{
    for (int at = 0; at < GEM_CELLS; ++at) {
        for (int axis = 0; axis < 2; ++axis) {
            int next = at + (axis ? GEM_SIDE : 1);
            if (!gem_adjacent(at, next) || board->cells[at].color == board->cells[next].color) continue;
            gem_swap(board, at, next);
            bool valid = matches_at(board, at) || matches_at(board, next);
            gem_swap(board, at, next);
            if (valid) {
                if (a) *a = at;
                if (b) *b = next;
                return true;
            }
        }
    }
    return false;
}

void gem_generate(GemBoard *board)
{
    for (unsigned tries = 0; tries < 20; ++tries) {
        for (int at = 0; at < GEM_CELLS; ++at) {
            unsigned color = 1 + random_value(board) % GEM_COLORS;
            while ((at % GEM_SIDE >= 2 && board->cells[at-1].color == color && board->cells[at-2].color == color) ||
                   (at >= 2 * GEM_SIDE && board->cells[at-GEM_SIDE].color == color && board->cells[at-2*GEM_SIDE].color == color))
                color = color % GEM_COLORS + 1;
            board->cells[at] = (Gem){(uint8_t)color, GEM_PLAIN};
        }
        if (gem_hint(board, NULL, NULL)) return;
    }
    /* Match-free fallback with a guaranteed swap between cells 1 and 9. */
    for (int i = 0; i < GEM_CELLS; ++i)
        board->cells[i] = (Gem){(uint8_t)(1 + (i % GEM_SIDE + i / GEM_SIDE * 2) % GEM_COLORS), GEM_PLAIN};
    board->cells[0].color = board->cells[2].color = board->cells[9].color;
}

static int lane_cell(GemGravity gravity, int lane, int depth)
{
    switch (gravity) {
    case GEM_LEFT: return lane * GEM_SIDE + depth;
    case GEM_UP: return depth * GEM_SIDE + lane;
    case GEM_RIGHT: return lane * GEM_SIDE + GEM_SIDE - 1 - depth;
    default: return (GEM_SIDE - 1 - depth) * GEM_SIDE + lane;
    }
}

void gem_collapse(GemBoard *board, const GemMatches *matches, GemGravity gravity, uint8_t distance[GEM_CELLS])
{
    for (int lane = 0; lane < GEM_SIDE; ++lane) {
        int write = 0;
        for (int read = 0; read < GEM_SIDE; ++read) {
            int at = lane_cell(gravity, lane, read);
            Gem gem = board->cells[at];
            if (matches->clear & bit(at)) {
                if (!matches->power[at]) continue;
                gem.power = matches->power[at];
            }
            int to = lane_cell(gravity, lane, write);
            board->cells[to] = gem;
            distance[to] = (uint8_t)(read - write);
            ++write;
        }
        int missing = GEM_SIDE - write;
        while (write < GEM_SIDE) {
            int to = lane_cell(gravity, lane, write++);
            board->cells[to] = (Gem){(uint8_t)(1 + random_value(board) % GEM_COLORS), GEM_PLAIN};
            distance[to] = (uint8_t)missing;
        }
    }
}
