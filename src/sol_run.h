#ifndef SOL_RUN_H
#define SOL_RUN_H

#include <stdbool.h>
#include <stdint.h>

/* Solitaire Ladder: a roguelike run of Klondike deals.
 *
 * A run climbs LADDER_TIERS tiers of three deals each: a Low deal, a High
 * deal and a Keeper deal with a twist to its rules. Every deal is a fresh
 * Klondike layout with a score target and a few passes through the stock.
 *
 * During a pass, play builds a tally of Pips x Heat. Cards sent home add
 * pips (their face value); turning a hidden card over, sending home two of
 * a suit in a row and emptying a column add heat. Cashing in (Triangle, or
 * turning the stock over) banks Pips x Heat into the deal's score, spends a
 * pass and starts a new tally. Reach the target and the deal is cleared:
 * Marks are paid out and the Trinket Stall opens, where Marks buy trinkets
 * (rules that bend scoring in your favour) and suit polish. Run out of
 * passes short of the target and the run is over.
 *
 * Pure rules: no drawing, sound or pad, so tests/sol_run builds it on a
 * computer. Plain data with no pointers, so it is saved byte for byte. */

enum { LADDER_TIERS = 8, LADDER_DEALS = 3, LADDER_SLOTS = 5, LADDER_OFFERS = 3, LADDER_PASSES = 3,
       LADDER_START_MARKS = 4 };

typedef enum {
    TRINKET_NONE,
    TRINKET_EMBER,     /* red cards home: +1 heat */
    TRINKET_COAL,      /* black cards home: +1 heat */
    TRINKET_LANTERN,   /* hidden cards turned over: +1 more heat */
    TRINKET_CROWN,     /* J, Q, K home: +15 pips */
    TRINKET_BELL,      /* aces home: +3 heat */
    TRINKET_ROPE,      /* moving 3 or more cards together: +2 heat */
    TRINKET_SHOVEL,    /* emptying a column: +3 more heat */
    TRINKET_LAST_CALL, /* the last pass of a deal: heat x2 */
    TRINKET_EVENS,     /* even cards home: +8 pips */
    TRINKET_ODDS,      /* odd cards home (A counts 1): +8 pips */
    TRINKET_SPARE,     /* one more pass every deal */
    TRINKET_LENS,      /* every cash-in: heat x1.5 */
    TRINKET_PIGGY,     /* +2 marks for each deal cleared */
    TRINKET_ECHO,      /* suit streaks give double heat */
    TRINKET_KINDLING,  /* every pass starts at 3 heat, not 1 */
    TRINKET_COUNT
} Trinket;

typedef enum { KEEPER_MISER, KEEPER_MUTE, KEEPER_FOG, KEEPER_TOLL, KEEPER_TIDE, KEEPER_COUNT } Keeper;

typedef enum {
    LADDER_PLAY,    /* a deal is being played */
    LADDER_CLEARED, /* target reached: the payout is shown */
    LADDER_SHOP,    /* the Trinket Stall, between deals */
    LADDER_LOST,    /* out of passes short of the target */
    LADDER_WON,     /* every tier climbed */
} LadderPhase;

/* An offer in the stall: a trinket, or polish for a suit. */
enum { OFFER_POLISH = 100, OFFER_EMPTY = 255 };

typedef struct {
    uint8_t phase, tier, deal, keeper, mute_suit;
    uint8_t passes_left, passes_total;
    int8_t last_suit;        /* suit of the last card home this pass, -1 none */
    uint16_t pips, heat;     /* the current tally */
    uint16_t marks;
    uint32_t target, score;  /* this deal */
    uint32_t last_cash, best_cash, total_score;
    uint8_t trinkets[LADDER_SLOTS]; /* TRINKET_NONE for an empty slot */
    uint8_t polish[4];       /* suit levels: +5 pips per level for each card home */
    uint8_t offers[LADDER_OFFERS];
    uint8_t rerolls;         /* this visit to the stall */
    uint8_t cursor;          /* the stall's cursor, see ladder_shop_* in cards.c */
    bool swept;              /* the deal just cleared sent every card home */
    uint8_t cleared_columns; /* columns already paid for emptying this deal, a bit each */
    uint64_t scored;         /* cards already paid for going home this deal, a bit each:
                                a card taken back off its suit pile scores once */
    uint8_t earned_base, earned_passes, earned_interest, earned_bonus;
    uint32_t rng;
} Ladder;

/* What one event added to the tally, for the little pop-ups. */
typedef struct { uint16_t pips, heat; } LadderGain;

void ladder_begin(Ladder *run, uint32_t seed);
/* After a deal is cleared and the stall closed: the next deal or tier.
 * Sets LADDER_WON past the last tier. */
void ladder_next_deal(Ladder *run);

/* Scoring events, all during LADDER_PLAY. card: 0-51 (card_rank, card_suit). */
LadderGain ladder_card_home(Ladder *run, unsigned card);
LadderGain ladder_flip(Ladder *run);
/* A move of `cards` cards together that turned a hidden card over. */
LadderGain ladder_group_move(Ladder *run, unsigned cards);
/* A tableau column (0-6) emptied; each pays once a deal. */
LadderGain ladder_column_cleared(Ladder *run, unsigned column);
/* What cashing in now would bank, multipliers included. */
uint32_t ladder_tally(const Ladder *run);
/* Bank the tally and spend a pass. all_home: every card reached its suit
 * pile (a sweep: the deal ends with a bonus). Moves to LADDER_CLEARED or
 * LADDER_LOST when the deal is decided. Returns what was banked. */
uint32_t ladder_cash_in(Ladder *run, bool all_home);
bool ladder_last_pass(const Ladder *run);

/* The stall. ladder_open_shop pays the marks out and stocks it. */
void ladder_open_shop(Ladder *run);
unsigned ladder_offer_price(const Ladder *run, unsigned offer_kind);
bool ladder_buy(Ladder *run, unsigned offer);
unsigned ladder_sell_price(unsigned trinket);
bool ladder_sell(Ladder *run, unsigned slot);
unsigned ladder_reroll_cost(const Ladder *run);
bool ladder_reroll(Ladder *run);
bool ladder_owns(const Ladder *run, unsigned trinket);
unsigned ladder_trinket_count(const Ladder *run);

/* Words for the screen. */
const char *ladder_trinket_name(unsigned trinket);
const char *ladder_trinket_text(unsigned trinket);
const char *ladder_keeper_name(unsigned keeper);
/* The keeper's rule, e.g. "Hearts score no pips" (static buffer). */
const char *ladder_keeper_text(const Ladder *run);
const char *ladder_deal_name(const Ladder *run);
const char *ladder_suit_name(unsigned suit);
uint32_t ladder_target(unsigned tier, unsigned deal);

#endif
