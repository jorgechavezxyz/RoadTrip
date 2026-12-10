#include "sol_run.h"
#include "card_rules.h"
#include <stdio.h>
#include <string.h>

/* ---- the climb ---- */

/* Targets for the Low deal of each tier; the High deal asks 1.5x, the
 * Keeper deal 2x. Tuned with tests/sol_run: its plain greedy bot, buying
 * whatever it can afford, clears the first deal 93% of the time, about half
 * its runs reach tier 3, and it almost never climbs the whole ladder. */
static const uint32_t tier_target[LADDER_TIERS] = {200, 350, 600, 1000, 1700, 2800, 4600, 7500};

uint32_t ladder_target(unsigned tier, unsigned deal)
{
    uint32_t base = tier_target[tier < LADDER_TIERS ? tier : LADDER_TIERS - 1];
    return deal == 0 ? base : deal == 1 ? base * 3 / 2 : base * 2;
}

static uint32_t next_random(Ladder *run)
{
    uint32_t x = run->rng ? run->rng : 0x9e3779b9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return run->rng = x;
}

static unsigned roll(Ladder *run, unsigned n) { return n ? next_random(run) % n : 0; }

bool ladder_owns(const Ladder *run, unsigned trinket)
{
    for (unsigned i = 0; i < LADDER_SLOTS; ++i)
        if (run->trinkets[i] == trinket && trinket != TRINKET_NONE) return true;
    return false;
}

unsigned ladder_trinket_count(const Ladder *run)
{
    unsigned n = 0;
    for (unsigned i = 0; i < LADDER_SLOTS; ++i) n += run->trinkets[i] != TRINKET_NONE;
    return n;
}

static void new_pass(Ladder *run)
{
    run->pips = 0;
    run->heat = ladder_owns(run, TRINKET_KINDLING) ? 3 : 1;
    run->last_suit = -1;
}

static void deal_begin(Ladder *run)
{
    run->phase = LADDER_PLAY;
    run->target = ladder_target(run->tier, run->deal);
    run->score = 0;
    run->last_cash = 0;
    run->swept = false;
    run->scored = 0;
    run->cleared_columns = 0;
    unsigned passes = LADDER_PASSES + (ladder_owns(run, TRINKET_SPARE) ? 1 : 0);
    if (run->deal == 2 && run->keeper == KEEPER_MISER) --passes;
    run->passes_total = run->passes_left = (uint8_t)passes;
    new_pass(run);
}

static void tier_begin(Ladder *run)
{
    run->keeper = (uint8_t)roll(run, KEEPER_COUNT);
    run->mute_suit = (uint8_t)roll(run, 4);
}

void ladder_begin(Ladder *run, uint32_t seed)
{
    memset(run, 0, sizeof(*run));
    run->rng = seed ? seed : 1;
    for (unsigned i = 0; i < 4; ++i) next_random(run);
    run->marks = LADDER_START_MARKS;
    for (unsigned i = 0; i < LADDER_OFFERS; ++i) run->offers[i] = OFFER_EMPTY;
    tier_begin(run);
    deal_begin(run);
}

void ladder_next_deal(Ladder *run)
{
    if (++run->deal == LADDER_DEALS) {
        run->deal = 0;
        if (++run->tier == LADDER_TIERS) {
            run->tier = LADDER_TIERS - 1;
            run->deal = LADDER_DEALS - 1;
            run->phase = LADDER_WON;
            return;
        }
        tier_begin(run);
    }
    deal_begin(run);
}

/* ---- scoring ---- */

static bool keeper(const Ladder *run, Keeper which) { return run->deal == 2 && run->keeper == which; }
static bool red_suit(int suit) { return suit == 1 || suit == 2; }

static LadderGain add(Ladder *run, unsigned pips, unsigned heat)
{
    if (run->phase != LADDER_PLAY) return (LadderGain){0, 0};
    unsigned p = run->pips + pips, h = run->heat + heat;
    run->pips = (uint16_t)(p > 60000 ? 60000 : p);
    run->heat = (uint16_t)(h > 60000 ? 60000 : h);
    return (LadderGain){(uint16_t)pips, (uint16_t)heat};
}

LadderGain ladder_card_home(Ladder *run, unsigned card)
{
    if (run->phase != LADDER_PLAY || card >= CARD_DECK) return (LadderGain){0, 0};
    uint64_t bit = UINT64_C(1) << card;
    int rank = card_rank(card), suit = card_suit(card);
    unsigned pips = 0, heat = 0;
    bool streak = run->last_suit == suit;
    run->last_suit = (int8_t)suit;
    if (run->scored & bit) return (LadderGain){0, 0}; /* back home again: paid already */
    run->scored |= bit;
    if (!(keeper(run, KEEPER_MUTE) && suit == run->mute_suit)) {
        pips = rank == 1 ? 11 : rank > 10 ? 10 : (unsigned)rank;
        pips += 5u * run->polish[suit];
        if (ladder_owns(run, TRINKET_CROWN) && rank > 10) pips += 15;
        if (ladder_owns(run, TRINKET_EVENS) && rank % 2 == 0) pips += 8;
        if (ladder_owns(run, TRINKET_ODDS) && rank % 2 == 1) pips += 8;
        if (keeper(run, KEEPER_TOLL)) pips /= 2;
    }
    if (streak && !keeper(run, KEEPER_TIDE)) heat += ladder_owns(run, TRINKET_ECHO) ? 2 : 1;
    if (ladder_owns(run, red_suit(suit) ? TRINKET_EMBER : TRINKET_COAL)) heat += 1;
    if (ladder_owns(run, TRINKET_BELL) && rank == 1) heat += 3;
    return add(run, pips, heat);
}

LadderGain ladder_flip(Ladder *run)
{
    if (keeper(run, KEEPER_FOG)) return (LadderGain){0, 0};
    return add(run, 0, 1 + (ladder_owns(run, TRINKET_LANTERN) ? 1 : 0));
}

LadderGain ladder_group_move(Ladder *run, unsigned cards)
{
    if (cards < 3 || !ladder_owns(run, TRINKET_ROPE)) return (LadderGain){0, 0};
    return add(run, 0, 2);
}

LadderGain ladder_column_cleared(Ladder *run, unsigned column)
{
    if (column >= 7 || (run->cleared_columns >> column & 1) || run->phase != LADDER_PLAY)
        return (LadderGain){0, 0};
    run->cleared_columns |= (uint8_t)(1u << column);
    return add(run, 0, 2 + (ladder_owns(run, TRINKET_SHOVEL) ? 3 : 0));
}

bool ladder_last_pass(const Ladder *run) { return run->passes_left <= 1; }

uint32_t ladder_tally(const Ladder *run)
{
    uint32_t heat = run->heat;
    if (ladder_owns(run, TRINKET_LAST_CALL) && ladder_last_pass(run)) heat *= 2;
    uint32_t value = (uint32_t)run->pips * heat;
    if (ladder_owns(run, TRINKET_LENS)) value = value * 3 / 2;
    return value;
}

static void pay_out(Ladder *run)
{
    run->earned_base = (uint8_t)(3 + run->deal);
    run->earned_passes = run->passes_left;
    unsigned interest = run->marks / 5;
    run->earned_interest = (uint8_t)(interest > 5 ? 5 : interest);
    run->earned_bonus = (uint8_t)((ladder_owns(run, TRINKET_PIGGY) ? 2 : 0) + (run->swept ? 3 : 0));
}

uint32_t ladder_cash_in(Ladder *run, bool all_home)
{
    if (run->phase != LADDER_PLAY || !run->passes_left) return 0;
    uint32_t value = ladder_tally(run);
    run->score += value;
    run->total_score += value;
    run->last_cash = value;
    if (value > run->best_cash) run->best_cash = value;
    --run->passes_left;
    new_pass(run);
    if (all_home) run->swept = true;
    if (run->score >= run->target) {
        run->phase = LADDER_CLEARED;
        pay_out(run);
    } else if (!run->passes_left || all_home) {
        run->phase = LADDER_LOST;
    }
    return value;
}

/* ---- the stall ---- */

static const uint8_t trinket_price[TRINKET_COUNT] = {
    [TRINKET_EMBER] = 5, [TRINKET_COAL] = 5, [TRINKET_LANTERN] = 5, [TRINKET_CROWN] = 4,
    [TRINKET_BELL] = 4, [TRINKET_ROPE] = 4, [TRINKET_SHOVEL] = 4, [TRINKET_LAST_CALL] = 6,
    [TRINKET_EVENS] = 5, [TRINKET_ODDS] = 5, [TRINKET_SPARE] = 7, [TRINKET_LENS] = 8,
    [TRINKET_PIGGY] = 4, [TRINKET_ECHO] = 5, [TRINKET_KINDLING] = 6,
};

unsigned ladder_offer_price(const Ladder *run, unsigned kind)
{
    if (kind >= OFFER_POLISH && kind < OFFER_POLISH + 4) return 3u + run->polish[kind - OFFER_POLISH];
    return kind < TRINKET_COUNT ? trinket_price[kind] : 0;
}

unsigned ladder_sell_price(unsigned trinket)
{
    unsigned price = trinket < TRINKET_COUNT ? trinket_price[trinket] / 2u : 0;
    return price ? price : 1;
}

static bool offered(const Ladder *run, unsigned kind)
{
    for (unsigned i = 0; i < LADDER_OFFERS; ++i)
        if (run->offers[i] == kind) return true;
    return false;
}

static void stock(Ladder *run)
{
    for (unsigned i = 0; i < LADDER_OFFERS; ++i) run->offers[i] = OFFER_EMPTY;
    /* two trinkets the run does not hold, then polish for a suit */
    for (unsigned i = 0; i < LADDER_OFFERS - 1; ++i) {
        unsigned free_kinds = 0;
        uint8_t kinds[TRINKET_COUNT];
        for (unsigned t = TRINKET_NONE + 1; t < TRINKET_COUNT; ++t)
            if (!ladder_owns(run, t) && !offered(run, t)) kinds[free_kinds++] = (uint8_t)t;
        if (free_kinds) run->offers[i] = kinds[roll(run, free_kinds)];
    }
    run->offers[LADDER_OFFERS - 1] = (uint8_t)(OFFER_POLISH + roll(run, 4));
}

void ladder_open_shop(Ladder *run)
{
    if (run->phase != LADDER_CLEARED) return;
    unsigned marks = run->marks + run->earned_base + run->earned_passes + run->earned_interest + run->earned_bonus;
    run->marks = (uint16_t)(marks > 999 ? 999 : marks);
    run->rerolls = 0;
    run->cursor = 0;
    run->phase = LADDER_SHOP;
    stock(run);
}

bool ladder_buy(Ladder *run, unsigned offer)
{
    if (run->phase != LADDER_SHOP || offer >= LADDER_OFFERS) return false;
    unsigned kind = run->offers[offer], price = ladder_offer_price(run, kind);
    if (kind == OFFER_EMPTY || run->marks < price) return false;
    if (kind >= OFFER_POLISH) {
        if (run->polish[kind - OFFER_POLISH] >= 9) return false;
        ++run->polish[kind - OFFER_POLISH];
    } else {
        unsigned slot = 0;
        while (slot < LADDER_SLOTS && run->trinkets[slot] != TRINKET_NONE) ++slot;
        if (slot == LADDER_SLOTS) return false;
        run->trinkets[slot] = (uint8_t)kind;
    }
    run->marks = (uint16_t)(run->marks - price);
    run->offers[offer] = OFFER_EMPTY;
    return true;
}

bool ladder_sell(Ladder *run, unsigned slot)
{
    if (run->phase != LADDER_SHOP || slot >= LADDER_SLOTS || run->trinkets[slot] == TRINKET_NONE) return false;
    run->marks = (uint16_t)(run->marks + ladder_sell_price(run->trinkets[slot]));
    /* close the gap, so the slots stay in the order they were bought */
    for (unsigned i = slot; i + 1 < LADDER_SLOTS; ++i) run->trinkets[i] = run->trinkets[i + 1];
    run->trinkets[LADDER_SLOTS - 1] = TRINKET_NONE;
    return true;
}

unsigned ladder_reroll_cost(const Ladder *run) { return 2u + run->rerolls; }

bool ladder_reroll(Ladder *run)
{
    unsigned cost = ladder_reroll_cost(run);
    if (run->phase != LADDER_SHOP || run->marks < cost) return false;
    run->marks = (uint16_t)(run->marks - cost);
    ++run->rerolls;
    stock(run);
    return true;
}

/* ---- words ---- */

static const char *const trinket_names[TRINKET_COUNT] = {
    "", "Ember Thread", "Coal Thread", "Lantern", "Paper Crown", "Ace Bell", "Long Rope",
    "Shovel", "Last Call", "Even Keel", "Odd Socks", "Spare Deck", "Lens", "Piggy Bank",
    "Echo", "Kindling",
};
static const char *const trinket_texts[TRINKET_COUNT] = {
    "",
    "Red cards home: +1 heat",
    "Black cards home: +1 heat",
    "Turning a hidden card: +1 more heat",
    "J, Q, K home: +15 pips",
    "Aces home: +3 heat",
    "Moving 3+ cards to turn a card: +2 heat",
    "Emptying a column: +3 more heat",
    "Last pass of a deal: heat x2",
    "2, 4, 6, 8, 10, Q home: +8 pips",
    "A, 3, 5, 7, 9, J, K home: +8 pips",
    "One more pass every deal",
    "Every cash-in: x1.5",
    "+2 marks for each deal cleared",
    "Suit streaks: double heat",
    "Every pass starts at 3 heat",
};

const char *ladder_trinket_name(unsigned t) { return t < TRINKET_COUNT ? trinket_names[t] : ""; }
const char *ladder_trinket_text(unsigned t) { return t < TRINKET_COUNT ? trinket_texts[t] : ""; }

static const char *const keeper_names[KEEPER_COUNT] = {
    "The Miser", "The Mute", "The Fog", "The Toll", "The Tide",
};

const char *ladder_keeper_name(unsigned k) { return k < KEEPER_COUNT ? keeper_names[k] : ""; }

const char *ladder_suit_name(unsigned suit)
{
    static const char *const names[4] = {"Spades", "Hearts", "Diamonds", "Clubs"};
    return names[suit & 3];
}

const char *ladder_keeper_text(const Ladder *run)
{
    static char text[40];
    switch (run->keeper) {
    case KEEPER_MISER: return "One pass fewer";
    case KEEPER_MUTE: snprintf(text, sizeof(text), "%s score no pips", ladder_suit_name(run->mute_suit)); return text;
    case KEEPER_FOG: return "Turning cards gives no heat";
    case KEEPER_TOLL: return "Every card's pips are halved";
    case KEEPER_TIDE: return "Suit streaks give no heat";
    default: return "";
    }
}

const char *ladder_deal_name(const Ladder *run)
{
    return run->deal == 0 ? "Low deal" : run->deal == 1 ? "High deal" : ladder_keeper_name(run->keeper);
}
