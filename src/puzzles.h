#ifndef ROADTRIP_PUZZLES_H
#define ROADTRIP_PUZZLES_H

#include "arcade.h"
#include "puzzle_rules.h"

extern const Game puzzle_games[PUZZLE_COUNT];

#ifdef BENCH
void puzzle_bench_warehouse(void);
void puzzle_bench_flow(void);
void puzzle_bench_mahjong(void);
#endif

#endif
