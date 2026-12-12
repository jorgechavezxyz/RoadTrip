#include "mahjong_modes.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned solve(TileBoard board, bool gravity)
{
    int a, b;
    unsigned cleared = 0;
    while (tile_hint(&board, &a, &b)) {
        assert(a != b && board.face[a] == board.face[b]);
        assert(tile_match(&board, a, b));
        if (gravity) tile_drop(&board);
        ++cleared;
    }
    for (int i = 0; i < TILE_CELLS; ++i) assert(!board.face[i]);
    return cleared;
}

static void test_levels(void)
{
    TileBoard last_shape[MJ_SHAPES];
    for (unsigned mode = 0; mode < MJ_MODE_COUNT; ++mode) {
        for (unsigned layout = 0; layout < MJ_LAYOUT_COUNT; ++layout) {
            for (unsigned seed = 0; seed < 40; ++seed) {
                MahjongRun run = {.mode = mode, .layout = layout, .stage = seed % MJ_ADVENTURE_LEVELS};
                TileBoard first, again;
                mahjong_build(&first, &run, seed);
                mahjong_build(&again, &run, seed);
                assert(memcmp(&first, &again, sizeof(first)) == 0);
                unsigned pairs = solve(first, mode == MJ_GRAVITY);
                assert(pairs >= 5 && pairs <= 26);
                if (mode == MJ_MINI) assert(pairs <= 7);
                if (mode == MJ_CLASSIC && layout < MJ_SHAPES && seed == 0)
                    last_shape[layout] = first;
                int a, b;
                if (mode != MJ_GRAVITY) {
                    assert(tile_hint(&again, &a, &b));
                    tile_match(&again, a, b);
                    if (tile_shuffle(&again, seed))
                        assert(solve(again, false) == pairs - 1);
                }
            }
        }
    }
    for (unsigned a = 0; a < MJ_SHAPES; ++a)
        for (unsigned b = a + 1; b < MJ_SHAPES; ++b) {
            unsigned difference = 0;
            for (int i = 0; i < TILE_CELLS; ++i)
                difference += !last_shape[a].face[i] != !last_shape[b].face[i];
            assert(difference);
        }
    for (unsigned stage = 0; stage < MJ_ADVENTURE_LEVELS; ++stage) {
        MahjongRun run = {.mode = MJ_ADVENTURE, .stage = stage};
        TileBoard first, second;
        mahjong_build(&first, &run, 0);
        mahjong_build(&second, &run, 1);
        assert(!memcmp(&first, &second, sizeof(first)));
        assert(solve(first, false) >= 8);
    }
}

static void test_layout_library(void)
{
    uint8_t presets[MJ_LAYOUT_COUNT][TILE_H * 2];
    bool seen[MJ_LAYOUT_COUNT] = {false};
    unsigned layouts = 0;
    for (unsigned i = 0; i < MJ_LAYOUT_COUNT; ++i) {
        if (!mahjong_layout_rows(i, presets[i])) {
            assert(i == MJ_RANDOM);
            continue;
        }
        ++layouts;
        assert(mahjong_layout_name(i)[0] != 0);
        for (int row = 0; row < TILE_H; ++row)
            assert((presets[i][row + TILE_H] & presets[i][row]) == presets[i][row + TILE_H]);
        for (unsigned other = 0; other < i; ++other)
            if (other != MJ_RANDOM) assert(memcmp(presets[i], presets[other], TILE_H * 2) != 0);
    }
    assert(layouts == 60);

    MahjongRun modern = {.mode = MJ_CLASSIC, .layout = MJ_RANDOM, .format = 2};
    MahjongRun legacy = {.mode = MJ_CLASSIC, .layout = MJ_RANDOM, .format = 1};
    for (uint32_t seed = 0; seed < 4096; ++seed) {
        unsigned pick = mahjong_layout_for_seed(&modern, seed);
        assert(pick != MJ_RANDOM && pick < MJ_LAYOUT_COUNT);
        seen[pick] = true;
        assert(mahjong_layout_for_seed(&legacy, seed) < MJ_SHAPES);
    }
    for (unsigned i = 0; i < MJ_LAYOUT_COUNT; ++i) assert(i == MJ_RANDOM || seen[i]);
}

static void test_profile(void)
{
    MahjongProfile saved, restored;
    mahjong_profile_load(&saved);
    assert(saved.sets == 1 && saved.backgrounds == 1);
    MahjongRun run = {.mode = MJ_ADVENTURE};
    assert(mahjong_adventure_unlocked(&saved) == 0);
    unsigned earned = mahjong_reward(&saved, &run, 55, 12);
    assert(earned && saved.clears == 1 && saved.coins == earned);
    assert(saved.stars[0] == 3 && mahjong_adventure_unlocked(&saved) == 1);
    assert(!mahjong_reward(&saved, &run, 55, 12) && saved.coins == earned);
    assert(saved.feats & MJ_PERFECT);
    run.mode = MJ_DAILY;
    run.daily_stamp = 20261211;
    assert(mahjong_reward(&saved, &run, 412, 12));
    assert(!mahjong_reward(&saved, &run, 413, 12));
    run.mode = MJ_TIME;
    run.elapsed_us = 119999999;
    assert(!mahjong_timed_out(&run));
    ++run.elapsed_us;
    assert(mahjong_timed_out(&run));
    run.cleared = 1;
    assert(!mahjong_timed_out(&run));

    saved.sets |= 2;
    saved.skin = 1;
    saved.clears = 8;
    saved.title = 1;
    run = (MahjongRun){.mode = MJ_CLASSIC, .format = 2, .layout = MJ_NEW_LAYOUT};
    assert(mahjong_reward(&saved, &run, 97, 9));
    assert(saved.layout_stars[MJ_NEW_LAYOUT] == 3);
    assert(mahjong_profile_save(&saved));
    mahjong_profile_load(&restored);
    assert(restored.coins == saved.coins && restored.skin == 1 && restored.clears == saved.clears);
    assert(restored.layout_stars[MJ_NEW_LAYOUT] == 3 && restored.title == 1);
    assert(rename("mahjong.dat", "mahjong.bak") == 0);
    mahjong_profile_load(&restored);
    assert(restored.coins == saved.coins && restored.skin == 1);

    FILE *file = fopen("mahjong.dat", "wb");
    assert(file);
    uint32_t legacy_version = 0x4d4a0001u;
    saved.title = UINT8_MAX; /* This was padding in v1. */
    assert(fwrite(&legacy_version, sizeof(legacy_version), 1, file) == 1);
    assert(fwrite(&saved, 196, 1, file) == 1);
    assert(fclose(file) == 0);
    mahjong_profile_load(&restored);
    assert(restored.coins == saved.coins && restored.skin == 1 && restored.title == 1);
    assert(restored.layout_stars[MJ_NEW_LAYOUT] == 0);
}

int main(void)
{
    test_layout_library();
    test_levels();
    test_profile();
    puts("Mahjong layout, gravity, shuffle, timer, rewards and profile checks passed");
}
