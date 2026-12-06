#ifndef BOARD_H
#define BOARD_H

#include "arcade.h"

typedef enum {
    BOARD_TITLE_CHESS, BOARD_TITLE_CHECKERS, BOARD_TITLE_XIANGQI,
    BOARD_TITLE_GO, BOARD_TITLE_SHOGI, BOARD_TITLE_REVERSI, BOARD_TITLE_COUNT
} BoardTitle;

enum { BOARD_PANEL_X = 396, BOARD_PANEL_W = 78, BOARD_PANEL_TEXT = 403, BOARD_PANEL_INNER = 64 };

const char *board_title_name(BoardTitle choice);
void board_select_game(BoardTitle game, unsigned level, bool two_players);
void board_panel_header(const char *game, unsigned level);
void board_panel_detail(int y, Color color, const char *text);
void board_panel_result(const char *title, const char *detail, MenuAction focus);

#endif
