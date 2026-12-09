#ifndef RUNNER_H
#define RUNNER_H

#include "arcade.h"

extern const Game runner_game;
enum { RUNNER_COVER_W = 140, RUNNER_COVER_H = 70 };
/* The launcher cover, drawn on first use. */
const Color *runner_cover(void);

#endif
