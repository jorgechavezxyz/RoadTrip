#ifndef CARD_RULES_H
#define CARD_RULES_H

#include <stdbool.h>
#include <stdint.h>

enum { CARD_DECK = 52, COLOR_DECK = 116, CARD_SEATS = 6, SOL_PILES = 13, SOL_STOCK = 0, SOL_WASTE = 1,
       SOL_FOUNDATION = 2, SOL_TABLEAU = 6 };
typedef enum { CARD_SOLITAIRE, CARD_21, CARD_FISH, CARD_POKER, CARD_COLOR, CARD_CHEAT, CARD_TITLE_COUNT } CardTitle;
typedef struct { uint8_t cards[COLOR_DECK], count; } CardPile;
typedef struct {
    CardPile piles[SOL_PILES];
    uint8_t hidden[7];
} Solitaire;
typedef enum { COLOR_NORMAL, COLOR_START_WILD, COLOR_DRAW_FOUR } ColorPhase;
enum { COLOR_SKIP = 10, COLOR_REVERSE, COLOR_DRAW_TWO, COLOR_SHIFT, COLOR_WILD, COLOR_WILD_FOUR };
typedef struct {
    ColorPhase phase;
    int drawn, missed;
    unsigned dealer, offender, evidence_count, difficulty;
    bool illegal, announce;
} ColorState;
typedef struct {
    CardPile deck, hands[CARD_SEATS], dealer, discard;
    Solitaire solitaire;
    ColorState match_color;
    uint32_t random;
    unsigned seats, humans, turn;
    unsigned books[CARD_SEATS];
    unsigned winners;
    int direction, color;
    unsigned passes, claim_rank, last_rank, last_count, last_seat;
    bool bluff;
    bool finished;
} CardRound;

int card_rank(unsigned card);
int card_suit(unsigned card);
int card_21_total(const CardPile *hand);
uint32_t card_poker_value(const CardPile *hand);
void card_color_next_round(CardRound *round, uint32_t seed);
void card_round_start(CardRound *round, CardTitle game, unsigned humans, unsigned bots, uint32_t seed);
bool card_21_play(CardRound *round, bool hit);
bool card_fish_can_ask(const CardRound *round, unsigned target);
bool card_fish_ask(CardRound *round, unsigned target, int rank);
void card_fish_bot(CardRound *round);
bool card_poker_draw(CardRound *round, unsigned mask);
unsigned card_poker_bot_mask(const CardPile *hand);
int color_kind(unsigned card);
int color_suit(unsigned card);
unsigned color_points(const CardPile *hand);
bool card_color_can_catch(const CardRound *round);
bool card_color_catch(CardRound *round);
bool card_color_resolve(CardRound *round, bool challenge);
bool card_color_keep(CardRound *round);
bool card_color_legal(const CardRound *round, unsigned index);
bool card_color_play(CardRound *round, int index, unsigned color);
void card_color_bot(CardRound *round);
bool card_cheat_pending_win(const CardRound *round);
bool card_cheat_play(CardRound *round, uint64_t marked);
bool card_cheat_challenge(CardRound *round);
void card_cheat_bot(CardRound *round);
bool solitaire_stock(Solitaire *sol);
/* Turn up n cards at once (Draw Three); an empty stock turns the waste over. */
bool solitaire_stock_n(Solitaire *sol, unsigned n);
/* Whether solitaire_move would succeed, without making the move. */
bool solitaire_can_move(const Solitaire *sol, int from, int index, int to);
bool solitaire_move(Solitaire *sol, int from, int index, int to);
bool solitaire_won(const Solitaire *sol);

#endif
