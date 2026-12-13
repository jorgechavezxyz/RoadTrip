#ifndef LAUNCHER_H
#define LAUNCHER_H

#include "board.h"
#include "cards.h"

typedef enum { TITLE_SLITHER, TITLE_AGAR, TITLE_DIEP, TITLE_BOARDS, TITLE_CARDS, TITLE_BLOCKS, TITLE_RUNNER, TITLE_SLANT, TITLE_COLOR_PATHS, TITLE_MAHJONG, TITLE_CRATE_SHIFT, TITLE_BEDAZZLED, TITLE_GAME_COUNT } TitleGame;
enum { LAUNCHER_PUZZLE_TAB = 3, LAUNCHER_TAB_COUNT, LAUNCHER_PUZZLE_COUNT = 4 };
/* Settings holds only what applies everywhere; each game's own options are on its setup screen. */
typedef enum { TITLE_OPTIONS_CLOSED = -1, TITLE_MUSIC, TITLE_EFFECTS, TITLE_FONT, TITLE_LANGUAGE, TITLE_OPTION_COUNT } TitleOption;
void launcher_draw_initial_settings(bool font_focused);

typedef enum {
    BOARD_SETUP_CLOSED = -1, BOARD_SETUP_MODE, BOARD_SETUP_DIFFICULTY, CARD_SETUP_LEVEL, CARD_SETUP_SCORING,
    SETUP_CARD_SPEED, SETUP_WARNINGS, SETUP_THEME, SETUP_ARENA_LEVEL, SETUP_KILL_FEED, CARD_SETUP_LADDER, SETUP_CHESS_TIME, SETUP_CHESS_INCREMENT, SETUP_CHESS_PRESET
} BoardSetup;
/* Solitaire's mode on its setup screen: the Ladder run (true) or a classic deal. */
#ifdef __3DS__
enum { LAUNCHER_TOUCH_TAB = 10, LAUNCHER_TUTORIAL_TAB = 20, LAUNCHER_TOUCH_OPTION = 30, LAUNCHER_TOUCH_SETUP = 64, LAUNCHER_TOUCH_INITIAL = 120 }; /* touch zones of the lower screen's tabs */
#endif
extern ChessControl launcher_chess_control;
extern uint8_t launcher_sol_mode; /* SolMode, cards.h */

enum { SETUP_MAX_ROWS = 7 };
/* The rows of a game's setup screen, in order. game is the arena game,
 * TITLE_BOARDS or TITLE_CARDS; bots is the card game's bot count. */
unsigned launcher_setup_rows(TitleGame game, BoardTitle board, CardTitle card, bool two_players, unsigned bots,
                             BoardSetup rows[SETUP_MAX_ROWS]);

typedef enum { QUIT_CLOSED, QUIT_FOCUS_CLOSE, QUIT_FOCUS_BACK } QuitPrompt;

/* The corner buttons: focus -1 none, 0 settings, 1 trophies, 2 tutorials. Trophies is
 * the trophy case cursor, or -1 while it is closed. */
void launcher_set_header(int focus, int trophies);
enum { TUTORIAL_COUNT = 18 + LAUNCHER_PUZZLE_COUNT };
void launcher_draw_tutorial(unsigned page);

void launcher_draw(TitleGame game, BoardTitle board, CardTitle card, unsigned setup_value,
                   Difficulty difficulty, TitleOption option, QuitPrompt quit, BoardSetup setup, bool two_players, unsigned card_level, bool low_score);

#endif
