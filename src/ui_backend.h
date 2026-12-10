#ifndef UI_BACKEND_H
#define UI_BACKEND_H
/* What ui.c needs from a drawing back end besides arcade.h. */
#include "arcade.h"

/* Draw one mask from ui_icon_data.h at (x, y), top left, tinted. */
void icon_layer(int x, int y, unsigned id, Color color);

#endif
