/* Solitaire Ladder's rules, run on their own. Build and run with
 * tests/sol_run/run.sh. Part one checks rules one by one; part two plays
 * whole deals with a simple bot and prints what it scores per pass, next
 * to the targets in src/sol_run.c. */
#include "sol_run.h"
#include "card_rules.h"
#include <stdio.h>
#include <string.h>

static int failures, checks;
#define CHECK(cond) do { ++checks; if (!(cond)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #cond); } } while (0)

static unsigned card(int rank, int suit) { return (unsigned)(suit * 13 + rank - 1); }

static void rule_checks(void)
{
    Ladder run;
    ladder_begin(&run, 42);
    CHECK(run.phase == LADDER_PLAY && run.tier == 0 && run.deal == 0);
    CHECK(run.passes_left == LADDER_PASSES && run.marks == LADDER_START_MARKS);
    CHECK(run.target == ladder_target(0, 0) && run.heat == 1 && run.pips == 0);

    /* pips: face value, aces 11, faces 10; a streak of a suit adds heat */
    LadderGain g = ladder_card_home(&run, card(1, 0));
    CHECK(g.pips == 11 && g.heat == 0);
    g = ladder_card_home(&run, card(2, 0));
    CHECK(g.pips == 2 && g.heat == 1);
    g = ladder_card_home(&run, card(12, 1));
    CHECK(g.pips == 10 && g.heat == 0);
    /* a card that comes back off its pile and goes home again pays nothing */
    g = ladder_card_home(&run, card(2, 0));
    CHECK(g.pips == 0 && g.heat == 0);
    g = ladder_flip(&run);
    CHECK(g.heat == 1);
    g = ladder_column_cleared(&run, 3);
    CHECK(g.heat == 2);
    g = ladder_column_cleared(&run, 3);
    CHECK(g.heat == 0); /* once per column per deal */
    g = ladder_group_move(&run, 4);
    CHECK(g.heat == 0); /* only with Long Rope */
    CHECK(run.pips == 23 && run.heat == 1 + 1 + 1 + 2);
    CHECK(ladder_tally(&run) == 23u * 5);

    /* cash-ins: a pass each; short of the target after the last, the run is lost */
    uint32_t banked = ladder_cash_in(&run, false);
    CHECK(banked == 115 && run.score == 115 && run.passes_left == 2);
    CHECK(run.pips == 0 && run.heat == 1 && run.last_suit == -1);
    CHECK(run.phase == LADDER_PLAY); /* target 120 */
    ladder_cash_in(&run, false);
    ladder_cash_in(&run, false);
    CHECK(run.phase == LADDER_LOST);
    CHECK(ladder_cash_in(&run, false) == 0);

    /* clearing a deal: payout, the stall, buying, selling, rerolling */
    ladder_begin(&run, 7);
    for (int r = 1; r <= 13; ++r) ladder_card_home(&run, card(r, 2));
    for (int i = 0; i < 6; ++i) ladder_flip(&run);
    ladder_cash_in(&run, false);
    CHECK(run.phase == LADDER_CLEARED);
    CHECK(run.earned_base == 3 && run.earned_passes == 2 && run.earned_interest == 0);
    ladder_open_shop(&run);
    CHECK(run.phase == LADDER_SHOP && run.marks == LADDER_START_MARKS + 5);
    CHECK(run.offers[0] != run.offers[1] && run.offers[0] < TRINKET_COUNT && run.offers[1] < TRINKET_COUNT);
    CHECK(run.offers[2] >= OFFER_POLISH && run.offers[2] < OFFER_POLISH + 4);
    unsigned polish_suit = run.offers[2] - OFFER_POLISH;
    unsigned marks = run.marks;
    CHECK(ladder_buy(&run, 2));
    CHECK(run.polish[polish_suit] == 1 && run.marks == marks - 3 && run.offers[2] == OFFER_EMPTY);
    CHECK(!ladder_buy(&run, 2));
    run.marks = 50;
    unsigned bought = run.offers[0];
    CHECK(ladder_buy(&run, 0) && run.trinkets[0] == bought && ladder_owns(&run, bought));
    unsigned before = run.marks;
    CHECK(ladder_reroll(&run) && run.marks == before - 2 && ladder_reroll_cost(&run) == 3);
    for (unsigned i = 0; i < LADDER_OFFERS - 1; ++i) CHECK(run.offers[i] != bought);
    before = run.marks;
    CHECK(ladder_sell(&run, 0) && run.marks == before + ladder_sell_price(bought) && !ladder_owns(&run, bought));
    /* five slots at most */
    for (unsigned t = 1; t <= 5; ++t) run.trinkets[t - 1] = (uint8_t)t;
    run.offers[0] = TRINKET_LENS;
    CHECK(!ladder_buy(&run, 0));
    memset(run.trinkets, 0, sizeof(run.trinkets));

    /* trinkets */
    run.trinkets[0] = TRINKET_SPARE;
    run.trinkets[1] = TRINKET_KINDLING;
    run.trinkets[2] = TRINKET_LENS;
    ladder_next_deal(&run);
    CHECK(run.phase == LADDER_PLAY && run.deal == 1 && run.passes_left == LADDER_PASSES + 1);
    CHECK(run.target == ladder_target(0, 1) && run.heat == 3);
    ladder_card_home(&run, card(10, 3));
    CHECK(run.pips == 10 + 5u * run.polish[3]);
    CHECK(ladder_tally(&run) == (uint32_t)run.pips * 3 * 3 / 2);

    /* keepers: the Mute silences a suit, the Miser takes a pass */
    ladder_begin(&run, 99);
    run.deal = 1;
    run.keeper = KEEPER_MUTE;
    run.mute_suit = 1;
    run.phase = LADDER_SHOP;
    ladder_next_deal(&run);
    CHECK(run.deal == 2 && ladder_card_home(&run, card(9, 1)).pips == 0);
    CHECK(ladder_card_home(&run, card(9, 0)).pips == 9);
    run.deal = 1;
    run.keeper = KEEPER_MISER;
    ladder_next_deal(&run);
    CHECK(run.passes_left == LADDER_PASSES - 1);

    /* the top of the ladder */
    run.tier = LADDER_TIERS - 1;
    run.deal = LADDER_DEALS - 1;
    ladder_next_deal(&run);
    CHECK(run.phase == LADDER_WON);

    /* a sweep ends the deal either way */
    ladder_begin(&run, 5);
    ladder_cash_in(&run, true);
    CHECK(run.phase == LADDER_LOST);
}

/* ---- a simple player ---- */

static bool flips_card(const Solitaire *sol, int pile, int index)
{
    return pile >= SOL_TABLEAU && index > 0 && index == sol->hidden[pile - SOL_TABLEAU];
}

typedef struct { int hold_back; } Style;

/* One move, best first; false when nothing is worth doing but the stock. */
static bool bot_move(Solitaire *sol, Ladder *run, const Style *style)
{
    /* home from the waste and the columns (a careful player holds low
     * cards back early in a pass to build heat first) */
    for (int from = SOL_WASTE; from < SOL_PILES; ++from) {
        if (from >= SOL_FOUNDATION && from < SOL_TABLEAU) continue;
        CardPile *p = &sol->piles[from];
        if (!p->count) continue;
        unsigned c = p->cards[p->count - 1];
        int to = SOL_FOUNDATION + card_suit(c);
        Solitaire trial = *sol;
        if (!solitaire_move(&trial, from, p->count - 1, to)) continue;
        if (style->hold_back && run->heat < 3 && sol->piles[SOL_STOCK].count > 6 &&
            !flips_card(sol, from, p->count - 1)) continue;
        int hidden_before = from >= SOL_TABLEAU ? sol->hidden[from - SOL_TABLEAU] : 0;
        solitaire_move(sol, from, p->count - 1, to);
        ladder_card_home(run, c);
        if (from >= SOL_TABLEAU) {
            if (sol->hidden[from - SOL_TABLEAU] < hidden_before) ladder_flip(run);
            if (!sol->piles[from].count) ladder_column_cleared(run, (unsigned)(from - SOL_TABLEAU));
        }
        return true;
    }
    /* column to column, when it turns a card or empties a column for a king */
    for (int from = SOL_TABLEAU; from < SOL_PILES; ++from) {
        int hidden = sol->hidden[from - SOL_TABLEAU];
        CardPile *p = &sol->piles[from];
        if (!p->count) continue;
        for (int to = SOL_TABLEAU; to < SOL_PILES; ++to) {
            if (to == from) continue;
            if (!sol->piles[to].count && hidden == 0) continue; /* king to empty column: pointless */
            Solitaire trial = *sol;
            if (!solitaire_move(&trial, from, hidden, to)) continue;
            unsigned n = (unsigned)(p->count - hidden);
            solitaire_move(sol, from, hidden, to);
            if (hidden) {
                ladder_flip(run);
                ladder_group_move(run, n);
            } else {
                ladder_column_cleared(run, (unsigned)(from - SOL_TABLEAU));
            }
            return true;
        }
    }
    /* waste to a column */
    CardPile *waste = &sol->piles[SOL_WASTE];
    if (waste->count)
        for (int to = SOL_TABLEAU; to < SOL_PILES; ++to)
            if (solitaire_move(sol, SOL_WASTE, waste->count - 1, to)) return true;
    return false;
}

/* Play one deal of the run; true if it was cleared. */
static bool play_deal(Ladder *run, uint32_t seed, const Style *style, uint32_t pass_scores[8])
{
    CardRound round;
    card_round_start(&round, CARD_SOLITAIRE, 1, 0, seed);
    Solitaire *sol = &round.solitaire;
    unsigned pass = 0, guard = 0;
    while (run->phase == LADDER_PLAY && ++guard < 5000) {
        if (solitaire_won(sol)) {
            uint32_t v = ladder_cash_in(run, true);
            if (pass < 8) pass_scores[pass++] = v;
            break;
        }
        if (bot_move(sol, run, style)) continue;
        if (sol->piles[SOL_STOCK].count) { solitaire_stock(sol); continue; }
        /* the stock is spent: cash in, and turn it over if passes remain */
        uint32_t v = ladder_cash_in(run, false);
        if (pass < 8) pass_scores[pass++] = v;
        if (run->phase == LADDER_PLAY) solitaire_stock(sol);
    }
    return run->phase == LADDER_CLEARED;
}

static void simulate(const Style *style, const char *name)
{
    enum { RUNS = 4000 };
    unsigned reached[LADDER_TIERS * LADDER_DEALS + 1] = {0};
    uint64_t pass_sum[LADDER_PASSES + 2] = {0};
    unsigned pass_n[LADDER_PASSES + 2] = {0}, swept = 0, deals = 0;
    uint32_t deal_scores[RUNS];
    for (unsigned r = 0; r < RUNS; ++r) {
        Ladder run;
        ladder_begin(&run, r * 7919u + 1);
        unsigned cleared = 0;
        for (;;) {
            uint32_t passes[8] = {0};
            bool ok = play_deal(&run, r * 104729u + cleared * 31u + 17u, style, passes);
            if (cleared == 0) deal_scores[r] = run.score;
            ++deals;
            for (unsigned i = 0; i < LADDER_PASSES + 2; ++i) if (passes[i]) { pass_sum[i] += passes[i]; ++pass_n[i]; }
            swept += run.swept;
            if (!ok) break;
            ++cleared;
            ladder_open_shop(&run);
            /* spend greedily: the first trinket it can afford, then polish */
            for (unsigned i = 0; i < LADDER_OFFERS; ++i) ladder_buy(&run, i);
            ladder_next_deal(&run);
            if (run.phase == LADDER_WON) break;
        }
        ++reached[cleared];
    }
    /* first-deal score spread */
    unsigned below = 0;
    for (unsigned r = 0; r < RUNS; ++r) below += deal_scores[r] < ladder_target(0, 0);
    printf("%s bot, %u runs: first deal under target %u%%, sweeps %u of %u deals\n", name, RUNS,
           below * 100 / RUNS, swept, deals);
    printf("  average banked per pass:");
    for (unsigned i = 0; i < LADDER_PASSES + 1; ++i)
        printf(" %llu", pass_n[i] ? (unsigned long long)(pass_sum[i] / pass_n[i]) : 0ull);
    printf("\n  deals cleared per run:");
    unsigned cumulative = RUNS;
    for (unsigned i = 0; i <= LADDER_TIERS * LADDER_DEALS && cumulative; ++i) {
        printf(" %u:%u%%", i, cumulative * 100 / RUNS);
        cumulative -= reached[i];
    }
    printf("\n");
}

int main(int argc, char **argv)
{
    (void)argv;
    rule_checks();
    printf("%d checks, %d failures\n", checks, failures);
    if (argc > 1 || !failures) {
        Style greedy = {0}, careful = {1};
        simulate(&greedy, "greedy");
        simulate(&careful, "careful");
        printf("targets:");
        for (unsigned t = 0; t < LADDER_TIERS; ++t) printf(" %u/%u/%u", ladder_target(t, 0), ladder_target(t, 1), ladder_target(t, 2));
        printf("\n");
    }
    return failures ? 1 : 0;
}
