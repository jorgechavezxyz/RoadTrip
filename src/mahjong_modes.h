#ifndef ROADTRIP_MAHJONG_MODES_H
#define ROADTRIP_MAHJONG_MODES_H

#include "puzzle_rules.h"

typedef enum {
    MJ_CLASSIC, MJ_ZEN, MJ_TIME, MJ_ENDLESS, MJ_CHALLENGE,
    MJ_MEMORY, MJ_GRAVITY, MJ_MINI, MJ_ADVENTURE, MJ_DAILY, MJ_MODE_COUNT
} MahjongMode;

enum {
    MJ_SHAPES = 6, MJ_RANDOM = MJ_SHAPES, MJ_NEW_LAYOUT = MJ_RANDOM + 1,
    MJ_MOTIFS = 18, MJ_VERSIONS = 3, MJ_LAYOUT_COUNT = MJ_NEW_LAYOUT + MJ_MOTIFS * MJ_VERSIONS,
    MJ_LAYOUT_PAGE_SIZE = 8,
    MJ_ADVENTURE_LEVELS = 48, MJ_SKINS = 3, MJ_MUSIC = 3,
    MJ_HINT_LIMIT = 3, MJ_SHUFFLE_LIMIT = 1, MJ_UNDO_LIMIT = 2
};

typedef struct {
    uint32_t elapsed_us, daily_stamp;
    uint16_t stage;
    uint8_t mode, layout, hints, undos, shuffles, cleared, format;
} MahjongRun;

typedef struct {
    uint32_t best_seconds[MJ_MODE_COUNT], best_score[MJ_MODE_COUNT];
    uint32_t coins, clears, daily_stamp;
    uint32_t rewarded[12];
    uint8_t stars[MJ_ADVENTURE_LEVELS];
    uint8_t sets, backgrounds, skin, background, music, next_reward;
    uint8_t feats;
    uint8_t title;
    uint8_t layout_stars[MJ_LAYOUT_COUNT];
} MahjongProfile;

enum { MJ_FIRST_CLEAR = 1, MJ_PERFECT = 2, MJ_TEN_CLEARS = 4, MJ_DAILY_CLEAR = 8 };

extern const char *const mahjong_mode_names[MJ_MODE_COUNT];
extern const char *const mahjong_mode_help[MJ_MODE_COUNT];
/* Preset IDs are stored in saves. The Random entry retains its original ID. */
const char *mahjong_layout_name(unsigned layout);
unsigned mahjong_layout_variant(unsigned layout);
bool mahjong_layout_rows(unsigned layout, uint8_t rows[TILE_H * 2]);
unsigned mahjong_layout_for_seed(const MahjongRun *run, uint32_t seed);
unsigned mahjong_titles_unlocked(const MahjongProfile *profile);

bool mahjong_choose_layout(unsigned mode);
bool mahjong_timed_out(const MahjongRun *run);
unsigned mahjong_time_limit(const MahjongRun *run);
void mahjong_build(TileBoard *board, const MahjongRun *run, uint32_t seed);
unsigned mahjong_adventure_unlocked(const MahjongProfile *profile);
unsigned mahjong_music_unlocked(const MahjongProfile *profile);
unsigned mahjong_stars(const MahjongRun *run, unsigned pairs);
unsigned mahjong_reward(MahjongProfile *profile, const MahjongRun *run, uint32_t seed, unsigned pairs);
void mahjong_profile_load(MahjongProfile *profile);
bool mahjong_profile_save(const MahjongProfile *profile);

#endif
