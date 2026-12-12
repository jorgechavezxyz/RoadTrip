#ifndef ROADTRIP_FLOW_VIEW_H
#define ROADTRIP_FLOW_VIEW_H

#include "arcade.h"
#include "puzzle_rules.h"

typedef struct { int x, y, cell_w, cell_h; } FlowViewport;

Color flow_color(unsigned palette, unsigned pair);
void flow_view_deal(void);
void flow_view_clear(void);
void flow_view_step(void);
void flow_view_connect(unsigned pair);
void flow_view_win(void);
void flow_view_draw(FlowViewport bounds, const PipeBoard *board, const PipeBoard *answer,
                    int cursor, int selected, int hint, unsigned palette);

#endif
