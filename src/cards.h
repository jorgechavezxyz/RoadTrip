#ifndef CARDS_H
#define CARDS_H

#include "arcade.h"
#include "card_rules.h"

extern const Game card_game;
const char *card_title_name(CardTitle title);
void card_select_game(CardTitle title, unsigned humans, unsigned bots, unsigned level, bool low_score);

#endif
