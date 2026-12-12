#ifndef BOARD_H
#define BOARD_H

#include "arcade.h"
#include "chess_match.h"

typedef enum {
    BOARD_TITLE_CHESS, BOARD_TITLE_CHECKERS, BOARD_TITLE_XIANGQI,
    BOARD_TITLE_GO, BOARD_TITLE_SHOGI, BOARD_TITLE_REVERSI, BOARD_TITLE_COUNT
} BoardTitle;

/* A moved piece takes BOARD_HOP_FRAMES to land; its sound waits as long. */
enum { BOARD_HOP_FRAMES = 11, BOARD_LAND_MS = BOARD_HOP_FRAMES * 1000 / 60 };
/* The board's share of the screen: left of the side panel on the PSP, all of
 * it on the 3DS, where the panel is on the lower screen. */
#ifdef __3DS__
enum { BOARD_VIEW_W = 480 };
#else
enum { BOARD_VIEW_W = 392 };
#endif
enum { BOARD_PANEL_X = 392, BOARD_PANEL_W = 84, BOARD_PANEL_TEXT = 400, BOARD_PANEL_INNER = 70 };

const char *board_title_name(BoardTitle choice);
void board_select_game(BoardTitle game, unsigned level, bool two_players);
void board_set_chess_control(ChessControl control);
void board_sync_chess_clock(void);
/* Set by the benchmark: the bots play both sides. */
extern bool board_autoplay;
/* The game being played (after a load, the one that was loaded). */
BoardTitle board_current_title(void);
void board_panel_header(const char *game, unsigned level);
void board_panel_detail(int y, Color color, const char *text);
void board_panel_result(const char *title, const char *detail, MenuAction focus);
/* Button hints stacked evenly at the foot of the side panel. */
void board_panel_hints(const ControlHint *hints, unsigned count);

#endif
