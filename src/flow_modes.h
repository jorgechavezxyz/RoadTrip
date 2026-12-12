#ifndef ROADTRIP_FLOW_MODES_H
#define ROADTRIP_FLOW_MODES_H

#include "puzzle_rules.h"

typedef enum { FLOW_CLASSIC, FLOW_ZEN, FLOW_TIME, FLOW_ENDLESS, FLOW_DAILY,
               FLOW_CAMPAIGN, FLOW_PRECISION, FLOW_MODE_COUNT } FlowMode;
enum { FLOW_STAGES = 30, FLOW_PALETTES = 3 };

typedef struct {
    uint32_t elapsed_us, date;
    uint16_t round, spent;
    uint8_t mode, size, hints, undos, finished, format;
} FlowRun;

typedef struct {
    uint32_t best_us[FLOW_MODE_COUNT], daily_date, daily_best_us, clears;
    uint32_t recent[8];
    uint16_t best_endless;
    uint8_t stars[FLOW_STAGES];
    uint8_t palette, next_recent;
} FlowProfile;

extern const char *const flow_mode_names[FLOW_MODE_COUNT];
extern const char *const flow_mode_help[FLOW_MODE_COUNT];
extern const char *const flow_palette_names[FLOW_PALETTES];

unsigned flow_unlocked_stage(const FlowProfile *profile);
unsigned flow_unlocked_palettes(const FlowProfile *profile);
unsigned flow_stars(const FlowRun *run, unsigned cells, unsigned moves);
unsigned flow_time_limit(const FlowRun *run, unsigned side);
unsigned flow_move_limit(const FlowRun *run, unsigned cells);
uint32_t flow_board_seed(const FlowRun *run, uint32_t seed);
void flow_generate(PipeBoard *board, PipeBoard *answer, const FlowRun *run, unsigned level, uint32_t seed);
int flow_hint_pair(const PipeBoard *board, const PipeBoard *answer, int active);
void flow_record(FlowProfile *profile, const FlowRun *run, unsigned cells, unsigned moves, uint32_t seed);
void flow_load(FlowProfile *profile);
bool flow_save(const FlowProfile *profile);

#endif
