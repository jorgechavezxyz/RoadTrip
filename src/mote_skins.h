#ifndef MOTE_SKINS_H
#define MOTE_SKINS_H

#include "arcade.h"

enum { MOTE_SKIN_COUNT = 9 };
extern const char *const mote_skin_names[MOTE_SKIN_COUNT];
void prepare_mote_skins(void);
void draw_mote_skin(int x, int y, int r, int skin, Color fill, Color rim);

#endif
