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

/* The arena leaderboard shared by every .io game: the top rows, and the
 * player's own place underneath when they are outside them. */
typedef struct {
    const char *name;
    unsigned score;
    Color color;
    bool you;
} RankEntry;
enum { RANK_BOARD_W = 146 };
void rank_board(int x, int y, const char *title, const RankEntry *rows, unsigned count,
                unsigned you_rank, unsigned you_score, Color you_color);
/* A translucent HUD backing, rounded at the corners. */
void hud_panel(int x, int y, int w, int h);

/* Kill feed: a few short lines ("You ate Hornet") that fade after a few
 * seconds. Pushes are ignored while the option is off. Draw once a frame. */
void feed_reset(void);
void feed_push(Color color, const char *format, ...) __attribute__((format(printf, 2, 3)));
void feed_draw(int x, int y);

#endif
