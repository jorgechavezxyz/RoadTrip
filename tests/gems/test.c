#include "gem_rules.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_matches(void)
{
    GemBoard board = {0};
    for (int i = 0; i < 4; ++i) board.cells[i].color = 1;
    GemMatches matches = gem_matches(&board, 3, -1);
    assert(matches.count == 4 && matches.power[3] == GEM_ROW);
    board.cells[4].color = 1;
    matches = gem_matches(&board, 3, -1);
    assert(matches.count == 5 && matches.power[3] == GEM_NOVA);

    board.cells[3].power = GEM_COLUMN;
    board.cells[11] = (Gem){2, GEM_ROW};
    matches = gem_matches(&board, 3, -1);
    assert(matches.count == 5 + 7 + 7 && !matches.power[3]);
    assert(matches.clear & (UINT64_C(1) << 15));
}

static void test_gravity(void)
{
    const int entry[] = {0, 7, 56, 0};
    const int end[] = {56, 0, 0, 7};
    for (unsigned g = GEM_DOWN; g <= GEM_RIGHT; ++g) {
        GemBoard board = {0};
        board.cells[entry[g]] = (Gem){4, GEM_ROW};
        GemMatches matches = {.clear = ~(UINT64_C(1) << entry[g])};
        uint8_t distance[GEM_CELLS];
        gem_collapse(&board, &matches, (GemGravity)g, distance);
        assert(board.cells[end[g]].color == 4 && board.cells[end[g]].power == GEM_ROW);
        assert(distance[end[g]] == 7);
        for (int at = 0; at < GEM_CELLS; ++at) {
            assert(board.cells[at].color > 0 && board.cells[at].color <= GEM_COLORS);
            assert(distance[at] <= GEM_SIDE);
        }
    }
}

/* A whole-board search serves as a reference for the local hint scan. */
static bool reference_hint(GemBoard *board, int *a, int *b)
{
    for (int cell = 0; cell < GEM_CELLS; ++cell) {
        for (int stride = 1; stride <= GEM_SIDE; stride += GEM_SIDE - 1) {
            int next = cell + stride;
            if (!gem_adjacent(cell, next) || board->cells[cell].color == board->cells[next].color)
                continue;
            gem_swap(board, cell, next);
            bool matched = gem_matches(board, -1, -1).count > 0;
            gem_swap(board, cell, next);
            if (matched) {
                *a = cell;
                *b = next;
                return true;
            }
        }
    }
    return false;
}

int main(void)
{
    assert(!gem_adjacent(-1, 0) && !gem_adjacent(7, 8) && !gem_adjacent(7, 64));
    assert(gem_adjacent(0, 1) && gem_adjacent(1, 9));
    test_matches();
    test_gravity();
    for (uint32_t seed = 0; seed < 500; ++seed) {
        GemBoard a = {.seed = seed}, b = a;
        gem_generate(&a);
        gem_generate(&b);
        assert(!memcmp(&a, &b, sizeof(a)));
        assert(!gem_matches(&a, -1, -1).count);
        int x, y;
        assert(gem_hint(&a, &x, &y) && gem_adjacent(x, y));
        int expected_a, expected_b;
        assert(reference_hint(&b, &expected_a, &expected_b));
        assert(x == expected_a && y == expected_b);
        assert(!memcmp(&a, &b, sizeof(a)));
        gem_swap(&a, x, y);
        assert(gem_matches(&a, y, x).count >= 3);
        gem_swap(&a, x, y);
        assert(!memcmp(&a, &b, sizeof(a)));
    }
    puts("Bedazzled generation, matches, power chains, and all gravity directions passed");
}
