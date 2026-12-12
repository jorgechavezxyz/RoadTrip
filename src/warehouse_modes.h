#ifndef ROADTRIP_WAREHOUSE_MODES_H
#define ROADTRIP_WAREHOUSE_MODES_H

#include "puzzle_rules.h"

typedef enum {
    CRATE_CLASSIC, CRATE_CAMPAIGN, CRATE_FREE, CRATE_DAILY, CRATE_TRIAL, CRATE_RUSH, CRATE_MODE_COUNT
} CrateMode;

enum { CRATE_STAGES = 24, CRATE_THEMES = 3 };

typedef struct {
    uint32_t elapsed_us, date;
    uint16_t stage, pushes, spent;
    uint8_t mode, boxes, assists, finished, format;
} CrateRun;

typedef struct {
    uint32_t daily_date, daily_best, clears, recent[12];
    uint16_t best_pushes[CRATE_MODE_COUNT];
    uint8_t stars[CRATE_STAGES], theme, next_recent;
} CrateProfile;

extern const char *const crate_mode_names[CRATE_MODE_COUNT];
extern const char *const crate_mode_help[CRATE_MODE_COUNT];
extern const char *const crate_theme_names[CRATE_THEMES];

unsigned crate_make(WarehouseBoard *board, const CrateRun *run, unsigned level, uint32_t seed);
unsigned crate_unlocked(const CrateProfile *profile);
unsigned crate_themes(const CrateProfile *profile);
unsigned crate_stars(const CrateRun *run, unsigned par);
unsigned crate_push_budget(const CrateRun *run, unsigned par);
unsigned crate_time_budget(const CrateRun *run, unsigned boxes);
void crate_record(CrateProfile *profile, const CrateRun *run, unsigned level, uint32_t seed, unsigned par);
void crate_profile_load(CrateProfile *profile);
bool crate_profile_save(const CrateProfile *profile);

#endif
