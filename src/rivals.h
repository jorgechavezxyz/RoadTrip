#ifndef RIVALS_H
#define RIVALS_H

#include "arcade.h"

typedef enum {
    RIVAL_BALANCED, RIVAL_BRAWLER, RIVAL_DUELIST, RIVAL_AMBUSHER,
    RIVAL_SNIPER, RIVAL_RAMMER, RIVAL_FORAGER, RIVAL_EVASIVE,
    RIVAL_SCAVENGER, RIVAL_GUARDIAN, RIVAL_TRICKSTER, RIVAL_WANDERER,
    RIVAL_STYLE_COUNT
} RivalStyle;

typedef struct {
    float attack;     /* Interest in pursuing opponents. */
    float caution;    /* Clearance and willingness to retreat. */
    float focus;      /* How long the bot keeps a good decision. */
    float spacing;    /* Preferred distance in a fight. */
} RivalProfile;

typedef struct {
    char name[24];
    RivalStyle style;
} Rival;

void rival_roster(Rival *roster, unsigned count, uint32_t seed);
const RivalProfile *rival_profile(const Rival *rival);
void rival_rank_row(int x, int y, int right, unsigned rank, const char *name,
                    unsigned score, Color color);

#endif
