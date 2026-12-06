#ifndef BOARD_SKILL_H
#define BOARD_SKILL_H

/* The lowest tiers very often play a legal move without reading the reply.
 * Higher tiers gradually replace these oversights with tactical search. */
static inline unsigned board_oversight_rate(unsigned level)
{
    static const unsigned rates[] = {83, 63, 40, 23, 10, 3, 0, 0, 0, 0};
    return rates[level - 1];
}

#endif
