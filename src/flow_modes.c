#include "flow_modes.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

const char *const flow_mode_names[FLOW_MODE_COUNT] = {
    "Classic", "Zen", "Time Attack", "Endless", "Daily Puzzle", "Campaign", "Precision"
};
const char *const flow_mode_help[FLOW_MODE_COUNT] = {
    "Play the three original boards or generate one.",
    "Choose a grid size and play at your own pace.",
    "Fill the grid before time runs out.",
    "Clear boards in a row as the grids get larger.",
    "Today's grid uses your console's date.",
    "Earn stars across 30 stages.",
    "Clear the board with a limited number of moves."
};
const char *const flow_palette_names[FLOW_PALETTES] = {"Neon", "Dusk", "Deep Sea"};

static uint32_t mix(uint32_t seed)
{
    seed ^= seed >> 16;
    seed *= 0x7feb352du;
    seed ^= seed >> 15;
    return seed;
}

unsigned flow_unlocked_stage(const FlowProfile *profile)
{
    unsigned level = 0;
    while (level + 1 < FLOW_STAGES && profile->stars[level]) ++level;
    return level;
}

unsigned flow_unlocked_palettes(const FlowProfile *profile)
{
    return 1u + (profile->clears >= 3) + (profile->clears >= 10);
}

unsigned flow_stars(const FlowRun *run, unsigned cells, unsigned moves)
{
    if (run->hints >= 2 || moves > cells + cells / 2) return 1;
    if (run->hints || run->undos || moves > cells + cells / 4) return 2;
    return 3;
}

unsigned flow_time_limit(const FlowRun *run, unsigned side)
{
    return run->mode == FLOW_TIME ? 60 + (side - 5) * 30 : 0;
}

unsigned flow_move_limit(const FlowRun *run, unsigned cells)
{
    return run->mode == FLOW_PRECISION ? cells + cells / 3 : 0;
}

uint32_t flow_board_seed(const FlowRun *run, uint32_t seed)
{
    if (run->mode == FLOW_DAILY) return mix(run->date ^ 0x5f0f1a29u);
    if (run->mode == FLOW_CAMPAIGN) return mix(0xa2408e85u + run->round);
    return seed;
}

void flow_generate(PipeBoard *board, PipeBoard *answer, const FlowRun *run, unsigned level, uint32_t seed)
{
    unsigned size = run->size;
    if (run->mode == FLOW_CAMPAIGN) {
        size = 5 + run->round / 10;
        level = run->round == 0 ? 0 : PUZZLE_RANDOM;
    } else if (run->mode == FLOW_ENDLESS) {
        size = 5 + (run->round >= 3) + (run->round >= 7);
    }
    pipe_make(board, answer, level, size, flow_board_seed(run, seed));
}

static bool matches_route(const PipeBoard *board, const PipeBoard *answer, unsigned pair)
{
    unsigned n = answer->length[pair];
    if (board->length[pair] != n) return false;
    bool reverse = board->path[pair][0] != answer->path[pair][0];
    for (unsigned i = 0; i < n; ++i)
        if (board->path[pair][i] != answer->path[pair][reverse ? n - 1 - i : i]) return false;
    return true;
}

int flow_hint_pair(const PipeBoard *board, const PipeBoard *answer, int active)
{
    if (active >= 0 && active < board->pairs && !pipe_connected(board, (unsigned)active)) return active;
    for (unsigned p = 0; p < board->pairs; ++p)
        if (!pipe_connected(board, p)) return (int)p;
    for (unsigned p = 0; p < board->pairs; ++p)
        if (!matches_route(board, answer, p)) return (int)p;
    return -1;
}

void flow_record(FlowProfile *profile, const FlowRun *run, unsigned cells, unsigned moves, uint32_t seed)
{
    uint32_t time = run->elapsed_us ? run->elapsed_us : 1;
    uint32_t *best = &profile->best_us[run->mode];
    if (!*best || time < *best) *best = time;
    if (run->mode == FLOW_CAMPAIGN) {
        unsigned stars = flow_stars(run, cells, moves);
        if (stars > profile->stars[run->round]) profile->stars[run->round] = (uint8_t)stars;
    }
    if (run->mode == FLOW_ENDLESS && run->round + 1u > profile->best_endless)
        profile->best_endless = (uint16_t)(run->round + 1u);
    if (run->mode == FLOW_DAILY && run->date >= profile->daily_date) {
        if (run->date != profile->daily_date || !profile->daily_best_us || time < profile->daily_best_us)
            profile->daily_best_us = time;
        profile->daily_date = run->date;
    }
    uint32_t key = mix(flow_board_seed(run, seed) ^ ((run->mode + 1u) * 0x17d645e1u));
    if (!key) key = 1;
    for (unsigned i = 0; i < sizeof(profile->recent) / sizeof(profile->recent[0]); ++i)
        if (profile->recent[i] == key) return;
    profile->recent[profile->next_recent] = key;
    profile->next_recent = (profile->next_recent + 1) % (sizeof(profile->recent) / sizeof(profile->recent[0]));
    if (profile->clears < UINT32_MAX) ++profile->clears;
}

enum { FLOW_PROFILE_MAGIC = 0x46500001u };

static bool read_profile(const char *path, FlowProfile *profile)
{
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    uint32_t magic;
    FlowProfile data;
    bool ok = fread(&magic, sizeof(magic), 1, file) == 1 && magic == FLOW_PROFILE_MAGIC &&
              fread(&data, sizeof(data), 1, file) == 1;
    fclose(file);
    if (ok) *profile = data;
    return ok;
}

void flow_load(FlowProfile *profile)
{
    memset(profile, 0, sizeof(*profile));
    if (!read_profile("paths.dat", profile)) read_profile("paths.bak", profile);
    if (profile->palette >= flow_unlocked_palettes(profile)) profile->palette = 0;
    if (profile->next_recent >= sizeof(profile->recent) / sizeof(profile->recent[0])) profile->next_recent = 0;
}

bool flow_save(const FlowProfile *profile)
{
    const char *path = "paths.dat", *backup = "paths.bak", *temp = "paths.tmp";
    FILE *file = fopen(temp, "wb");
    if (!file) return false;
    const uint32_t magic = FLOW_PROFILE_MAGIC;
    bool ok = fwrite(&magic, sizeof(magic), 1, file) == 1 && fwrite(profile, sizeof(*profile), 1, file) == 1;
    ok = fclose(file) == 0 && ok;
    if (ok && rename(temp, path) == 0) { remove(backup); return true; }
    if (ok && (remove(backup) == 0 || errno == ENOENT) && rename(path, backup) == 0) {
        if (rename(temp, path) == 0) { remove(backup); return true; }
        rename(backup, path);
    }
    remove(temp);
    return false;
}
