#ifndef ACHIEVEMENTS_H
#define ACHIEVEMENTS_H

#include <stdbool.h>

/* Achievements across every game, saved in achievements.dat next to the
 * EBOOT. Games report what happened; unlocking one shows a banner over
 * whatever is on screen and plays a chime. */
typedef enum {
    ACH_SLITHER_FIRST, ACH_SLITHER_LONG, ACH_SLITHER_TOP, ACH_SLITHER_FIVE,
    ACH_AGAR_FIRST, ACH_AGAR_BIG, ACH_AGAR_TOP, ACH_AGAR_FIVE,
    ACH_DIEP_FIRST, ACH_DIEP_MAX, ACH_DIEP_TOP, ACH_DIEP_FIVE,
    ACH_CHESS_WIN, ACH_CHESS_MASTER, ACH_CHESS_CASTLE, ACH_CHESS_PROMOTE,
    ACH_CHECKERS_WIN, ACH_XIANGQI_WIN, ACH_GO_WIN, ACH_SHOGI_WIN, ACH_REVERSI_WIN, ACH_BOARD_DUEL,
    ACH_SOLITAIRE_WIN, ACH_BLACKJACK, ACH_POKER_FLUSH, ACH_POKER_WIN, ACH_FISH_WIN, ACH_COLOR_WIN,
    ACH_CHEAT_WIN, ACH_CARD_SHARK,
    ACH_ARCADE_TOUR, ACH_COLLECTOR,
    ACH_BLOCKS_FIRST, ACH_BLOCKS_COMBO, ACH_BLOCKS_SCORE,
    ACH_RUN_FIRST, ACH_RUN_ALL, ACH_RUN_WALLS, ACH_RUN_LONG, ACH_RUN_CELLS,
    ACH_COUNT
} Achievement;

/* The 17 games, for "play every game": arenas 0-2, boards 3-8, cards 9-14,
 * Blockburst 15, Voidrun 16, Slant 17. */
enum { ACH_GAME_SLOTS = 21, ACH_PUZZLE_SLOT = 18, ACH_SLANT_SLOT = 17, ACH_BOARD_SLOT = 3, ACH_CARD_SLOT = 9, ACH_BLOCKS_SLOT = 15, ACH_RUNNER_SLOT = 16 };

typedef struct {
    const char *name, *detail, *game;
} AchievementInfo;

void achievements_load(void);
void achievement_unlock(Achievement id);
bool achievement_unlocked(Achievement id);
unsigned achievements_unlocked_count(void);
const AchievementInfo *achievement_info(Achievement id);
void achievement_game_played(unsigned slot);
/* card game index (CardTitle) won against bots */
void achievement_card_won(unsigned title);
/* the unlock banner, drawn last each frame */
void achievements_draw_banner(void);
/* a 14x14 trophy cup, or a padlock while locked */
void achievement_icon(int x, int y, bool unlocked);

#endif
