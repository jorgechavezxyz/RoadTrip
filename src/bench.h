#ifndef BENCH_H
#define BENCH_H
/* The benchmark build (-DBENCH=ON): on boot it plays every game by itself,
 * each in its heaviest situation, times every frame and writes bench.txt. */
#include "arcade.h"

#ifdef BENCH
/* Called first in each frame, with the buttons read: replaces them with the
 * benchmark's own, and returns the game to run (it starts each game itself).
 * NULL once the run is over and its results are up. */
const Game *bench_frame(Input *input, const Game *current);
/* Times inside the frame: 0 before the game steps, 1 after it, 2 after it draws. */
void bench_mark(unsigned point);
/* The benchmark's line over the game, or its results screen. */
void bench_draw_overlay(void);
bool bench_results_open(void);
void bench_draw_results(void);
#define BENCH_RESULTS_OPEN() bench_results_open()
#else
#define BENCH_RESULTS_OPEN() false
#define bench_draw_results() ((void)0)
#endif
#endif
