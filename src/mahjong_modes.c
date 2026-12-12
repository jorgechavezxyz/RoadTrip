#include "mahjong_modes.h"

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

const char *const mahjong_mode_names[MJ_MODE_COUNT] = {
    "Classic", "Zen", "Time Attack", "Endless", "Challenge",
    "Memory", "Gravity", "Mini Mahjong", "Adventure", "Daily Puzzle"
};
const char *const mahjong_mode_help[MJ_MODE_COUNT] = {
    "Clear all pairs on a traditional board.",
    "Take your time with unlimited hints and undo.",
    "Clear the board before the clock runs out.",
    "A new board follows each clear.",
    "Three hints, one shuffle and two undos.",
    "Memorize the tiles before they turn over.",
    "Tiles fall towards the bottom after each match.",
    "Small boards for a quick puzzle.",
    "Clear stages to unlock harder boards.",
    "The same board for everyone today."
};
static const char *const original_names[MJ_NEW_LAYOUT] = {
    "Turtle", "Pyramid", "Diamond", "Butterfly", "Cross", "Fortress", "Random layout"
};

/* Left/right pairs of columns, from the inner two to the outer two. */
static const uint8_t wings[] = {0x18, 0x24, 0x42, 0x81};
static const uint8_t shapes[MJ_SHAPES][TILE_H * 2] = {
    {0x18, 0x7e, 0xff, 0x66, 0, 0x3c, 0x3c, 0},
    {0x18, 0x3c, 0x7e, 0xff, 0, 0x18, 0x3c, 0x3c},
    {0x18, 0x7e, 0xff, 0x3c, 0, 0x3c, 0x7e, 0x18},
    {0xe7, 0x7e, 0x7e, 0xe7, 0x42, 0x24, 0x24, 0x42},
    {0x18, 0xff, 0xff, 0x18, 0x18, 0x3c, 0x3c, 0x18},
    {0xe7, 0xff, 0xff, 0xe7, 0x42, 0x66, 0x66, 0x42}
};

typedef struct { const char *name; uint8_t rows[TILE_H]; } Motif;
static const Motif motifs[MJ_MOTIFS] = {
    {"Owl",       {0x66, 0xff, 0x7e, 0x24}},
    {"Cat",       {0x66, 0x7e, 0x7e, 0x3c}},
    {"Fox",       {0x42, 0x66, 0x7e, 0x18}},
    {"Crab",      {0x81, 0xe7, 0x7e, 0x66}},
    {"Frog",      {0x66, 0x3c, 0x7e, 0xc3}},
    {"Beetle",    {0x24, 0x7e, 0x7e, 0x66}},
    {"Letter A",  {0x18, 0x24, 0x3c, 0x66}},
    {"Letter H",  {0x66, 0x66, 0x7e, 0x66}},
    {"Letter M",  {0xc3, 0xa5, 0x99, 0x81}},
    {"Letter O",  {0x3c, 0x66, 0x66, 0x3c}},
    {"Letter T",  {0x7e, 0x18, 0x18, 0x18}},
    {"Letter X",  {0xc3, 0x66, 0x3c, 0x66}},
    {"Hourglass", {0xff, 0x3c, 0x18, 0xff}},
    {"Crown",     {0xa5, 0xff, 0x7e, 0x3c}},
    {"Chevron",   {0x18, 0x3c, 0x66, 0xc3}},
    {"Hexagon",   {0x3c, 0x7e, 0x7e, 0x3c}},
    {"Ring",      {0x7e, 0xc3, 0xc3, 0x7e}},
    {"Spire",     {0x18, 0x18, 0x3c, 0x7e}}
};

const char *mahjong_layout_name(unsigned layout)
{
    if (layout >= MJ_LAYOUT_COUNT) return original_names[MJ_RANDOM];
    return layout < MJ_NEW_LAYOUT ? original_names[layout] : motifs[(layout - MJ_NEW_LAYOUT) / MJ_VERSIONS].name;
}

unsigned mahjong_layout_variant(unsigned layout)
{
    return layout < MJ_NEW_LAYOUT || layout >= MJ_LAYOUT_COUNT ? 0 : (layout - MJ_NEW_LAYOUT) % MJ_VERSIONS + 1;
}

bool mahjong_layout_rows(unsigned layout, uint8_t rows[TILE_H * 2])
{
    if (layout < MJ_SHAPES) {
        memcpy(rows, shapes[layout], TILE_H * 2);
        return true;
    }
    if (layout < MJ_NEW_LAYOUT || layout >= MJ_LAYOUT_COUNT) return false;
    const Motif *motif = &motifs[(layout - MJ_NEW_LAYOUT) / MJ_VERSIONS];
    memcpy(rows, motif->rows, TILE_H);
    memset(rows + TILE_H, 0, TILE_H);
    unsigned allowance = (mahjong_layout_variant(layout) - 1) * 4;
    static const unsigned row_order[] = {1, 2, 0, 3};
    for (unsigned column = 0; column < sizeof(wings) && allowance; ++column) {
        for (unsigned order = 0; order < TILE_H && allowance; ++order) {
            unsigned row = row_order[order];
            if ((rows[row] & wings[column]) == wings[column]) {
                rows[row + TILE_H] |= wings[column];
                --allowance;
            }
        }
    }
    return true;
}

bool mahjong_choose_layout(unsigned mode)
{
    return mode == MJ_CLASSIC || mode == MJ_ZEN || mode == MJ_TIME || mode == MJ_CHALLENGE || mode == MJ_MEMORY;
}

unsigned mahjong_time_limit(const MahjongRun *run)
{
    return run->mode == MJ_TIME ? 120u : 0u;
}

bool mahjong_timed_out(const MahjongRun *run)
{
    unsigned limit = mahjong_time_limit(run);
    return limit && !run->cleared && run->elapsed_us >= limit * 1000000u;
}

static uint32_t mix(uint32_t seed)
{
    seed ^= seed >> 16;
    seed *= 0x7feb352du;
    seed ^= seed >> 15;
    return seed ^ (seed >> 16);
}

unsigned mahjong_layout_for_seed(const MahjongRun *run, uint32_t seed)
{
    if (run->mode == MJ_ADVENTURE) return run->stage % MJ_SHAPES;
    if (run->layout != MJ_RANDOM && run->layout < MJ_LAYOUT_COUNT) return run->layout;
    /* Older saves must recreate their original random board on Retry. */
    unsigned index = mix(seed) % (run->format >= 2 ? MJ_LAYOUT_COUNT - 1 : MJ_SHAPES);
    return index >= MJ_RANDOM ? index + 1 : index;
}

void mahjong_build(TileBoard *board, const MahjongRun *run, uint32_t seed)
{
    unsigned index = mahjong_layout_for_seed(run, seed);
    uint8_t rows[TILE_H * 2];
    mahjong_layout_rows(index, rows);

    if (run->mode == MJ_MINI) {
        memset(rows, 0, sizeof(rows));
        rows[1] = wings[0] | wings[1];
        rows[2] = (seed & 1) ? wings[0] | wings[1] : wings[0] | wings[1] | wings[2];
        rows[3] = (seed & 2) ? wings[0] | wings[1] : wings[0];
    } else if (run->mode == MJ_GRAVITY) {
        memset(rows + TILE_H, 0, TILE_H);
    } else if (run->mode == MJ_ADVENTURE) {
        /* Unlock the upper layer a pair at a time as chapters advance.
         * Later chapters add supported pairs around the six silhouettes. */
        unsigned chapter = run->stage / MJ_SHAPES;
        uint8_t upper[TILE_H];
        memcpy(upper, rows + TILE_H, TILE_H);
        memset(rows + TILE_H, 0, TILE_H);
        unsigned allowance = 1 + chapter;
        for (unsigned order = 0; order < 4 * TILE_H && allowance; ++order) {
            unsigned row = (order + index + chapter) % TILE_H;
            uint8_t pair = wings[order / TILE_H];
            if ((rows[row] & pair) != pair || (chapter < 4 && (upper[row] & pair) != pair)) continue;
            rows[TILE_H + row] |= pair;
            --allowance;
        }
        seed = mix(0x8a37e111u + run->stage);
    }
    tile_build_shape(board, rows, seed, run->mode == MJ_GRAVITY);
}

unsigned mahjong_adventure_unlocked(const MahjongProfile *profile)
{
    unsigned n = 0;
    while (n + 1 < MJ_ADVENTURE_LEVELS && profile->stars[n]) ++n;
    return n;
}

unsigned mahjong_titles_unlocked(const MahjongProfile *profile)
{
    return 1u + (profile->clears >= 5u) + (profile->clears >= 15u);
}

unsigned mahjong_music_unlocked(const MahjongProfile *profile)
{
    return 1u + (profile->clears >= 5) + (profile->clears >= 15);
}

unsigned mahjong_stars(const MahjongRun *run, unsigned pairs)
{
    unsigned used = run->hints + run->shuffles + run->undos;
    return used >= 4 ? 1u : (used != 0 || run->elapsed_us > pairs * 10000000u) ? 2u : 3u;
}

unsigned mahjong_reward(MahjongProfile *profile, const MahjongRun *run, uint32_t seed, unsigned pairs)
{
    unsigned seconds = (run->elapsed_us + 999999) / 1000000;
    unsigned stars = mahjong_stars(run, pairs);
    unsigned score = pairs * (20 + 5 * stars) + (seconds < pairs * 10 ? pairs * 10 - seconds : 0);
    unsigned mode = run->mode;
    if (!profile->best_seconds[mode] || seconds < profile->best_seconds[mode])
        profile->best_seconds[mode] = seconds ? seconds : 1;
    if (score > profile->best_score[mode]) profile->best_score[mode] = score;
    if (mode == MJ_ADVENTURE) {
        if (profile->stars[run->stage] < stars) profile->stars[run->stage] = (uint8_t)stars;
    } else if (run->format >= 2 && mode != MJ_MINI && mode != MJ_GRAVITY) {
        unsigned layout = mahjong_layout_for_seed(run, seed);
        if (profile->layout_stars[layout] < stars) profile->layout_stars[layout] = (uint8_t)stars;
    }
    profile->feats |= MJ_FIRST_CLEAR;
    if (stars == 3) profile->feats |= MJ_PERFECT;
    if (mode == MJ_DAILY) {
        profile->feats |= MJ_DAILY_CLEAR;
        if (run->daily_stamp <= profile->daily_stamp) return 0;
        profile->daily_stamp = run->daily_stamp;
    }
    uint32_t code = mix(seed ^ (0x9e3779b9u * (mode + 1)) ^ run->stage);
    if (!code) code = 1;
    for (unsigned i = 0; i < sizeof(profile->rewarded) / sizeof(profile->rewarded[0]); ++i)
        if (profile->rewarded[i] == code) return 0;
    profile->rewarded[profile->next_reward] = code;
    profile->next_reward = (profile->next_reward + 1) % (sizeof(profile->rewarded) / sizeof(profile->rewarded[0]));
    if (profile->clears < UINT32_MAX) ++profile->clears;
    if (profile->clears >= 10) profile->feats |= MJ_TEN_CLEARS;
    unsigned coins = 2 + stars * 2 + pairs / 5;
    if (profile->coins <= UINT32_MAX - coins) profile->coins += coins;
    return coins;
}

#define PROFILE_VERSION_1 0x4d4a0001u
#define PROFILE_VERSION   0x4d4a0002u

/* The new title selection uses v1's final padding byte; ignore it when
 * reading the old prefix. Stars for the layout library follow that prefix. */
enum { PROFILE_V1_BYTES = 196 };
typedef char MahjongProfilePrefix[offsetof(MahjongProfile, layout_stars) == PROFILE_V1_BYTES ? 1 : -1];

static bool read_profile(const char *path, MahjongProfile *profile)
{
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    MahjongProfile data = {0};
    uint32_t version;
    bool valid = fread(&version, sizeof(version), 1, file) == 1;
    if (valid && version == PROFILE_VERSION)
        valid = fread(&data, sizeof(data), 1, file) == 1;
    else if (valid && version == PROFILE_VERSION_1) {
        valid = fread(&data, PROFILE_V1_BYTES, 1, file) == 1;
        data.title = (uint8_t)(mahjong_titles_unlocked(&data) - 1);
    } else valid = false;
    fclose(file);
    if (valid) *profile = data;
    return valid;
}

void mahjong_profile_load(MahjongProfile *profile)
{
    memset(profile, 0, sizeof(*profile));
    if (!read_profile("mahjong.dat", profile)) read_profile("mahjong.bak", profile);
    profile->sets |= 1;
    profile->backgrounds |= 1;
    if (profile->next_reward >= sizeof(profile->rewarded) / sizeof(profile->rewarded[0])) profile->next_reward = 0;
    if (profile->skin >= MJ_SKINS || !(profile->sets & (1u << profile->skin))) profile->skin = 0;
    if (profile->background >= MJ_SKINS || !(profile->backgrounds & (1u << profile->background))) profile->background = 0;
    if (profile->music >= mahjong_music_unlocked(profile)) profile->music = 0;
    if (profile->title >= mahjong_titles_unlocked(profile)) profile->title = 0;
}

bool mahjong_profile_save(const MahjongProfile *profile)
{
    const char *path = "mahjong.dat", *backup = "mahjong.bak", *temp = "mahjong.tmp";
    FILE *file = fopen(temp, "wb");
    if (!file) return false;
    const uint32_t version = PROFILE_VERSION;
    bool valid = fwrite(&version, sizeof(version), 1, file) == 1 &&
                 fwrite(profile, sizeof(*profile), 1, file) == 1;
    valid = fclose(file) == 0 && valid;
    if (valid && rename(temp, path) == 0) { remove(backup); return true; }
    if (valid && (remove(backup) == 0 || errno == ENOENT) && rename(path, backup) == 0) {
        if (rename(temp, path) == 0) { remove(backup); return true; }
        rename(backup, path);
    }
    remove(temp);
    return false;
}
