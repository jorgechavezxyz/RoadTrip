#ifndef SLANT_H
#define SLANT_H

#include "arcade.h"

/* Slant: steer a globe ball down an endless track through a neon wireframe city. */
extern const Game slant_game;
enum { SLANT_COVER_W = 140, SLANT_COVER_H = 70 };
const Color *slant_cover(void);

#endif
