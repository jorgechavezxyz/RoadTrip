#ifndef ROADTRIP_WAREHOUSE_VIEW_H
#define ROADTRIP_WAREHOUSE_VIEW_H

#include "arcade.h"
#include "puzzle_rules.h"

typedef struct { int x, y, cell_w, cell_h; } WarehouseViewport;

Color warehouse_floor_color(unsigned theme, bool alternate);
Color warehouse_wall_color(unsigned theme);
void warehouse_view_reset(void);
void warehouse_view_step(void);
void warehouse_view_motion(const WarehouseBoard *before, const WarehouseBoard *after,
                           const uint8_t *route, unsigned steps);
void warehouse_view_win(void);
void warehouse_view_draw(WarehouseViewport viewport, const WarehouseBoard *board, unsigned theme,
                         const bool *dead, unsigned stuck);

#endif
