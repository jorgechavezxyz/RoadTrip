#ifndef BOARD_BOT_H
#define BOARD_BOT_H

#include "board_rules.h"

enum { BOARD_LEVEL_MIN = 1, BOARD_LEVEL_MAX = 10 };

void board_bot_start(const BoardPosition *position, BoardMode mode,
                     const BoardMove *legal, unsigned count, unsigned level, uint32_t seed,
                     const uint64_t *history, unsigned history_size, unsigned history_turn);
bool board_bot_work(unsigned work);
BoardMove board_bot_best_move(void);
unsigned board_bot_depth(void);

#endif
