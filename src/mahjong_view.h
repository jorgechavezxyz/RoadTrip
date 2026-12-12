#ifndef ROADTRIP_MAHJONG_VIEW_H
#define ROADTRIP_MAHJONG_VIEW_H

#include "puzzle_rules.h"

typedef struct {
    int x, y, cell_w, cell_h;
} MahjongViewport;

void mahjong_view_deal(void);
void mahjong_view_clear(void);
void mahjong_view_step(void);
void mahjong_view_drop(const TileBoard *before, const TileBoard *after);
void mahjong_view_match(int first, int second, unsigned face);
void mahjong_view_draw(MahjongViewport area, const TileBoard *board, int cursor, int selected,
                      int hint_first, int hint_second, bool hidden, unsigned style, unsigned cloth);

#endif
