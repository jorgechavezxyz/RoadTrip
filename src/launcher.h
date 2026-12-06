#ifndef LAUNCHER_H
#define LAUNCHER_H

#include "board.h"
#include "cards.h"

typedef enum { TITLE_SLITHER, TITLE_AGAR, TITLE_DIEP, TITLE_BOARDS, TITLE_CARDS, TITLE_GAME_COUNT } TitleGame;
typedef enum {
    TITLE_OPTIONS_CLOSED = -1, TITLE_DIFFICULTY, TITLE_MUSIC, TITLE_EFFECTS, TITLE_OPTION_COUNT
} TitleOption;

typedef enum { BOARD_SETUP_CLOSED = -1, BOARD_SETUP_MODE, BOARD_SETUP_DIFFICULTY, CARD_SETUP_LEVEL, CARD_SETUP_SCORING } BoardSetup;

void launcher_draw(TitleGame game, BoardTitle board, CardTitle card, unsigned setup_value,
                   Difficulty difficulty, TitleOption option, bool confirm_quit, BoardSetup setup, bool two_players, unsigned card_level, bool low_score);

#endif
