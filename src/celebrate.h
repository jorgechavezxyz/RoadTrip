#ifndef CELEBRATE_H
#define CELEBRATE_H

#include <stdbool.h>

/* A win: confetti falling from the top of the screen and a large win card
 * that pops in, holds, then folds away while the confetti keeps falling.
 * Starts after delay_frames (so it can wait for a piece to land). */
void celebrate_start(const char *headline, const char *detail, unsigned delay_frames);
/* fold the win card away early; the confetti finishes falling */
void celebrate_dismiss(void);
/* clear everything at once (leaving a game, starting a new one) */
void celebrate_stop(void);
bool celebrate_card_shown(void);
/* drawn over the game, once per frame */
void celebrate_draw(void);

#endif
