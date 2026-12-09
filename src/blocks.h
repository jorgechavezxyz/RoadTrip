#ifndef BLOCKS_H
#define BLOCKS_H

#include "arcade.h"

extern const Game blocks_game;
enum { BLOCKS_COVER_W = 140, BLOCKS_COVER_H = 70 };
/* The launcher cover, made on first use. */
const Color *blocks_cover(void);

#endif
