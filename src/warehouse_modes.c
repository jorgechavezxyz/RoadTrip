#include "warehouse_modes.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

const char *const crate_mode_names[CRATE_MODE_COUNT] = {
    "Classic", "Campaign", "Free Play", "Daily Puzzle", "Push Trial", "Shift Rush"
};

const char *const crate_mode_help[CRATE_MODE_COUNT] = {
    "Play the original rooms or try a random delivery.",
    "Unlock 24 rooms and earn stars along the way.",
    "Choose your crate count and play at your own pace.",
    "A new warehouse based on today's date.",
    "Make every push count. Undo will not restore the budget.",
    "Deliver every crate before your shift ends."
};

const char *const crate_theme_names[CRATE_THEMES] = {"Foundry", "Cold Storage", "Night Shift"};

static uint32_t mix(uint32_t n)
{
    n ^= n >> 16;
    n *= 0x7feb352du;
    n ^= n >> 15;
    n *= 0x846ca68bu;
    return n ^ (n >> 16);
}

static uint32_t level_seed(const CrateRun *run, unsigned level, uint32_t seed)
{
    if (run->mode == CRATE_DAILY) return mix(run->date ^ 0x918e6bbdu);
    if (run->mode == CRATE_CAMPAIGN) return mix(0x4d69e39fu + run->stage);
    if (level < PUZZLE_RANDOM) return mix(0x38a4d370u + level);
    return seed;
}

unsigned crate_make(WarehouseBoard *board, const CrateRun *run, unsigned level, uint32_t seed)
{
    unsigned boxes = run->boxes, scramble = 0;
    if (run->mode == CRATE_CAMPAIGN) {
        level = run->stage < PUZZLE_BUILT_INS ? run->stage : PUZZLE_RANDOM;
        boxes = run->stage < 11 ? 2 : 3;
        scramble = 8 + run->stage / 2;
    } else if (run->mode == CRATE_DAILY) {
        boxes = 2 + (run->date & 1u);
        scramble = 17;
    } else if (run->mode == CRATE_TRIAL || run->mode == CRATE_RUSH) {
        scramble = 13;
    }
    return warehouse_make(board, level, level_seed(run, level, seed), boxes, scramble);
}

unsigned crate_unlocked(const CrateProfile *profile)
{
    unsigned i = 0;
    while (i + 1 < CRATE_STAGES && profile->stars[i]) ++i;
    return i;
}

unsigned crate_themes(const CrateProfile *profile)
{
    return 1u + (profile->clears >= 3) + (profile->clears >= 10);
}

unsigned crate_stars(const CrateRun *run, unsigned par)
{
    if (!run->assists && run->pushes <= par) return 3;
    if (run->assists <= 2 && run->pushes <= par + 5) return 2;
    return 1;
}

unsigned crate_push_budget(const CrateRun *run, unsigned par)
{
    return run->mode == CRATE_TRIAL ? par + 2 : 0;
}

unsigned crate_time_budget(const CrateRun *run, unsigned boxes)
{
    return run->mode == CRATE_RUSH ? (boxes >= 3 ? 120 : 90) : 0;
}

void crate_record(CrateProfile *profile, const CrateRun *run, unsigned level, uint32_t seed, unsigned par)
{
    uint16_t *best = &profile->best_pushes[run->mode];
    if (!*best || run->pushes < *best) *best = run->pushes;
    if (run->mode == CRATE_CAMPAIGN) {
        unsigned stars = crate_stars(run, par);
        if (stars > profile->stars[run->stage]) profile->stars[run->stage] = (uint8_t)stars;
    }
    if (run->mode == CRATE_DAILY && run->date >= profile->daily_date) {
        uint32_t time = run->elapsed_us ? run->elapsed_us : 1;
        if (run->date != profile->daily_date || !profile->daily_best || time < profile->daily_best)
            profile->daily_best = time;
        profile->daily_date = run->date;
    }
    uint32_t key = mix(level_seed(run, level, seed) ^ ((run->mode + 1u) * 0x638fd76bu)) | 1u;
    for (unsigned i = 0; i < sizeof(profile->recent) / sizeof(profile->recent[0]); ++i)
        if (profile->recent[i] == key) return;
    profile->recent[profile->next_recent] = key;
    profile->next_recent = (profile->next_recent + 1) % (sizeof(profile->recent) / sizeof(profile->recent[0]));
    if (profile->clears < UINT32_MAX) ++profile->clears;
}

enum { CRATE_PROFILE_MAGIC = 0x43520001u };

static bool read_profile(const char *path, CrateProfile *profile)
{
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    uint32_t magic;
    CrateProfile data;
    bool ok = fread(&magic, sizeof(magic), 1, file) == 1 && magic == CRATE_PROFILE_MAGIC &&
              fread(&data, sizeof(data), 1, file) == 1;
    fclose(file);
    if (ok) *profile = data;
    return ok;
}

void crate_profile_load(CrateProfile *profile)
{
    memset(profile, 0, sizeof(*profile));
    if (!read_profile("crate.dat", profile)) read_profile("crate.bak", profile);
    if (profile->theme >= crate_themes(profile)) profile->theme = 0;
    if (profile->next_recent >= sizeof(profile->recent) / sizeof(profile->recent[0])) profile->next_recent = 0;
}

bool crate_profile_save(const CrateProfile *profile)
{
    const char *path = "crate.dat", *backup = "crate.bak", *temp = "crate.tmp";
    FILE *file = fopen(temp, "wb");
    if (!file) return false;
    const uint32_t magic = CRATE_PROFILE_MAGIC;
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
