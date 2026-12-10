#ifndef CARDS_H
#define CARDS_H

#include "arcade.h"
#include "card_rules.h"

extern const Game card_game;
const char *card_title_name(CardTitle title);
void card_select_game(CardTitle title, unsigned humans, unsigned bots, unsigned level, bool low_score);
/* Solitaire's ways to play. The numbers are kept in settings.dat: Ladder
 * stays 1, as it was when the setting was a plain on/off. */
typedef enum { SOL_MODE_CLASSIC, SOL_MODE_LADDER, SOL_MODE_DRAW3, SOL_MODE_DAILY, SOL_MODE_BLITZ, SOL_MODE_COUNT } SolMode;
void card_select_sol_mode(SolMode mode);
const char *card_sol_mode_name(SolMode mode);
/* A line or two on how the mode plays, for the setup screen. */
const char *card_sol_mode_about(SolMode mode);
/* The game being played (after a load, the one that was loaded) and Solitaire's mode. */
CardTitle card_current_title(void);
SolMode card_current_sol_mode(void);

#endif
