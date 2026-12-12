#include "card_rules.h"
#include <string.h>

int card_rank(unsigned card) { return card % 13 + 1; }
int card_suit(unsigned card) { return card / 13; }

static unsigned random_index(CardRound *round, unsigned limit)
{
    uint32_t n = round->random;
    n ^= n << 13;
    n ^= n >> 17;
    round->random = n ^ (n << 5);
    return round->random % limit;
}

static unsigned take(CardPile *pile) { return pile->cards[--pile->count]; }
static void put(CardPile *pile, unsigned card) { pile->cards[pile->count++] = card; }
static void deal(CardPile *from, CardPile *to) { put(to, take(from)); }
static int top(const CardPile *pile) { return pile->cards[pile->count - 1]; }

static void shuffle(CardRound *round)
{
    CardPile *deck = &round->deck;
    for (unsigned remaining = deck->count; remaining > 1; --remaining) {
        unsigned i = remaining - 1;
        unsigned j = random_index(round, remaining);
        uint8_t save = deck->cards[j];
        deck->cards[j] = deck->cards[i];
        deck->cards[i] = save;
    }
}

static void rank_winners(CardRound *round, const uint32_t values[CARD_SEATS])
{
    uint32_t best = 0;
    for (unsigned seat = 0; seat < round->seats; ++seat) {
        if (values[seat] > best) { best = values[seat]; round->winners = 0; }
        if (values[seat] == best) round->winners |= 1u << seat;
    }
    round->finished = true;
}

int card_21_total(const CardPile *hand)
{
    int total = 0;
    bool ace = false;
    for (unsigned i = 0; i < hand->count; ++i) {
        int rank = card_rank(hand->cards[i]);
        total += rank >= 10 ? 10 : rank;
        ace |= rank == 1;
    }
    return total + (ace && total <= 11 ? 10 : 0);
}

bool card_21_play(CardRound *round, bool hit)
{
    if (round->finished || (hit && !round->deck.count)) return false;
    CardPile *hand = &round->hands[round->turn];
    if (hit) {
        deal(&round->deck, hand);
        if (card_21_total(hand) < 21 && round->deck.count) return true;
    }
    if (round->turn + 1 < round->seats) {
        ++round->turn;
        return true;
    }
    int dealer = card_21_total(&round->dealer);
    while (dealer < 17 && round->deck.count) {
        deal(&round->deck, &round->dealer);
        dealer = card_21_total(&round->dealer);
    }
    for (unsigned i = 0; i < round->seats; ++i) {
        int value = card_21_total(&round->hands[i]);
        if (value <= 21 && (dealer > 21 || value > dealer)) round->winners |= 1u << i;
    }
    round->finished = true;
    return true;
}

static void fish_books(CardRound *round, unsigned seat)
{
    CardPile *hand = &round->hands[seat];
    unsigned counts[14] = {0}, kept = 0;
    for (unsigned i = 0; i < hand->count; ++i) ++counts[card_rank(hand->cards[i])];
    for (int rank = 1; rank <= 13; ++rank) round->books[seat] += counts[rank] == 4;
    for (unsigned i = 0; i < hand->count; ++i)
        if (counts[card_rank(hand->cards[i])] != 4) hand->cards[kept++] = hand->cards[i];
    hand->count = kept;
}

static void fish_ready(CardRound *round)
{
    for (unsigned n = 0; n < round->seats; ++n) {
        unsigned seat = round->turn;
        CardPile *hand = &round->hands[seat];
        if (!hand->count && round->deck.count) deal(&round->deck, hand);
        if (hand->count) {
            for (unsigned other = 0; other < round->seats; ++other)
                if (other != seat && (round->hands[other].count || round->deck.count)) return;
        }
        round->turn = (seat + 1) % round->seats;
    }
    uint32_t books[CARD_SEATS] = {0};
    for (unsigned seat = 0; seat < round->seats; ++seat) books[seat] = round->books[seat];
    rank_winners(round, books);
}

bool card_fish_can_ask(const CardRound *round, unsigned target)
{
    return !round->finished && target < round->seats && target != round->turn &&
           (round->deck.count || round->hands[target].count);
}

bool card_fish_ask(CardRound *round, unsigned target, int rank)
{
    unsigned seat = round->turn;
    if (!card_fish_can_ask(round,target) || rank < 1 || rank > 13) return false;
    CardPile *hand = &round->hands[seat], *other = &round->hands[target];
    bool owns_rank = false;
    for (unsigned i = 0; i < hand->count; ++i) owns_rank |= card_rank(hand->cards[i]) == rank;
    if (!owns_rank) return false;
    int kept = 0;
    for (unsigned i = 0; i < other->count; ++i) {
        unsigned card = other->cards[i];
        if (card_rank(card) == rank) put(hand, card);
        else other->cards[kept++] = card;
    }
    bool again = kept != other->count;
    other->count = kept;
    if (!again && round->deck.count) {
        unsigned card = take(&round->deck);
        put(hand, card);
        again = card_rank(card) == rank;
    }
    fish_books(round, seat);
    if (!again) round->turn = (seat + 1) % round->seats;
    fish_ready(round);
    return true;
}

void card_fish_bot(CardRound *round)
{
    CardPile *hand = &round->hands[round->turn];
    unsigned targets[CARD_SEATS], count = 0;
    for (unsigned seat = 0; seat < round->seats; ++seat)
        if (card_fish_can_ask(round,seat)) targets[count++] = seat;
    if (count && hand->count)
        card_fish_ask(round,targets[random_index(round,count)],
                      card_rank(hand->cards[random_index(round,hand->count)]));
}

uint32_t card_poker_value(const CardPile *hand)
{
    unsigned counts[15] = {0}, order[5], n = 0, straight = 0, pairs = 0, group = 0;
    bool flush = true;
    for (unsigned i = 0; i < 5; ++i) {
        int rank = card_rank(hand->cards[i]);
        ++counts[rank == 1 ? 14 : rank];
        flush &= card_suit(hand->cards[i]) == card_suit(hand->cards[0]);
    }
    for (int high = 14; high >= 5; --high) {
        bool run = true;
        for (int r = high; r > high - 5; --r) run &= counts[r == 1 ? 14 : r] > 0;
        if (run) { straight = high; break; }
    }
    for (unsigned copies = 4; copies; --copies) {
        for (int rank = 14; rank >= 2; --rank) {
            if (counts[rank] != copies) continue;
            if (copies == 2) ++pairs;
            if (copies > group) group = copies;
            for (unsigned i = 0; i < copies; ++i) order[n++] = rank;
        }
    }
    unsigned category = flush && straight ? 8 : group == 4 ? 7 : group == 3 && pairs ? 6 :
                        flush ? 5 : straight ? 4 : group == 3 ? 3 : pairs == 2 ? 2 : pairs;
    uint32_t value = category;
    if (straight && (category == 4 || category == 8)) return (value << 20) | (straight << 16);
    for (unsigned i = 0; i < 5; ++i) value = (value << 4) | order[i];
    return value;
}

bool card_poker_draw(CardRound *round, unsigned mask)
{
    if (round->finished || (mask & ~31u)) return false;
    unsigned count = __builtin_popcount(mask);
    if (count > 3 || count > round->deck.count) return false;
    CardPile *hand = &round->hands[round->turn];
    for (unsigned i = 0; i < 5; ++i)
        if (mask & (1u << i)) hand->cards[i] = take(&round->deck);
    if (round->turn + 1 == round->seats) {
        uint32_t values[CARD_SEATS] = {0};
        for (unsigned i = 0; i < round->seats; ++i) values[i] = card_poker_value(&round->hands[i]);
        rank_winners(round, values);
    } else {
        ++round->turn;
    }
    return true;
}

unsigned card_poker_bot_mask(const CardPile *hand)
{
    unsigned category = card_poker_value(hand) >> 20;
    if (category >= 4) return 0;
    unsigned counts[14] = {0}, suits[4] = {0}, mask = 0;
    int high[2] = {-1, -1};
    for (unsigned i = 0; i < 5; ++i) {
        int rank = card_rank(hand->cards[i]);
        ++counts[rank];
        ++suits[card_suit(hand->cards[i])];
        int value = rank == 1 ? 14 : rank;
        if (high[0] < 0 || value > (card_rank(hand->cards[high[0]]) == 1 ? 14 : card_rank(hand->cards[high[0]]))) {
            high[1] = high[0];
            high[0] = i;
        } else if (high[1] < 0 || value > (card_rank(hand->cards[high[1]]) == 1 ? 14 : card_rank(hand->cards[high[1]]))) {
            high[1] = i;
        }
    }
    for (unsigned i = 0; i < 5; ++i) {
        unsigned card = hand->cards[i];
        bool keep = category ? counts[card_rank(card)] > 1 :
                    (int)i == high[0] || (int)i == high[1];
        for (unsigned suit = 0; !category && suit < 4; ++suit)
            if (suits[suit] == 4) keep = card_suit(card) == (int)suit;
        if (!keep) mask |= 1u << i;
    }
    return mask;
}

bool solitaire_stock(Solitaire *sol)
{
    CardPile *stock = &sol->piles[SOL_STOCK], *waste = &sol->piles[SOL_WASTE];
    if (!stock->count) {
        if (!waste->count) return false;
        while (waste->count) deal(waste, stock);
    } else {
        deal(stock, waste);
    }
    return true;
}

bool solitaire_stock_n(Solitaire *sol, unsigned n)
{
    CardPile *stock = &sol->piles[SOL_STOCK], *waste = &sol->piles[SOL_WASTE];
    if (!stock->count) return solitaire_stock(sol);
    for (unsigned i = 0; i < n && stock->count; ++i) deal(stock, waste);
    return true;
}

static void next_seat(CardRound *round)
{
    round->turn = ((int)round->turn + (int)round->seats + round->direction) % (int)round->seats;
}

static void finish_seat(CardRound *round, unsigned seat)
{
    round->winners = 1u << seat;
    round->finished = true;
}

static bool color_draw(CardRound *round, CardPile *hand)
{
    if (!round->deck.count && round->discard.count > 1) {
        unsigned last = take(&round->discard);
        round->deck = round->discard;
        round->discard.count = 1;
        round->discard.cards[0] = last;
        shuffle(round);
    }
    if (!round->deck.count) return false;
    deal(&round->deck, hand);
    return true;
}

int color_kind(unsigned card)
{
    if (card >= 112) return COLOR_WILD_FOUR;
    if (card >= 108) return COLOR_WILD;
    int face = card % 27;
    return face ? (face + 1) / 2 : 0;
}

int color_suit(unsigned card) { return card < 108 ? (int)(card / 27) : -1; }

unsigned color_points(const CardPile *hand)
{
    unsigned points = 0;
    for (unsigned i = 0; i < hand->count; ++i) {
        int kind = color_kind(hand->cards[i]);
        points += kind < COLOR_SKIP ? kind : kind < COLOR_WILD ? 20 : 50;
    }
    return points;
}

static void draw_penalty(CardRound *round, unsigned seat, unsigned count)
{
    while (count-- && color_draw(round,&round->hands[seat])) {}
}

bool card_color_can_catch(const CardRound *round)
{
    int offender = round->match_color.missed;
    return !round->finished && offender >= 0 && offender != (int)round->turn;
}

bool card_color_catch(CardRound *round)
{
    int offender = round->match_color.missed;
    if (!card_color_can_catch(round)) return false;
    round->match_color.missed = -1;
    draw_penalty(round,offender,2);
    return true;
}

bool card_color_legal(const CardRound *round, unsigned index)
{
    const CardPile *hand = &round->hands[round->turn];
    const ColorState *state = &round->match_color;
    if (round->finished || state->phase != COLOR_NORMAL || index >= hand->count ||
        (state->drawn >= 0 && index != (unsigned)state->drawn)) return false;
    unsigned card = hand->cards[index];
    int kind = color_kind(card);
    return kind >= COLOR_WILD || color_suit(card) == round->color ||
           kind == color_kind(top(&round->discard));
}

static void color_end_turn(CardRound *round)
{
    round->match_color.drawn = -1;
    round->match_color.announce = false;
    next_seat(round);
}

bool card_color_keep(CardRound *round)
{
    if (round->finished || round->match_color.phase != COLOR_NORMAL || round->match_color.drawn < 0)
        return false;
    color_end_turn(round);
    return true;
}

bool card_color_resolve(CardRound *round, bool challenge)
{
    ColorState *state = &round->match_color;
    if (round->finished || state->phase != COLOR_DRAW_FOUR) return false;
    if (challenge && state->illegal) {
        draw_penalty(round,state->offender,4);
    } else {
        draw_penalty(round,round->turn,challenge ? 6 : 4);
        color_end_turn(round);
    }
    state->phase = COLOR_NORMAL;
    state->missed = -1;
    if (!round->hands[state->offender].count) finish_seat(round,state->offender);
    return true;
}

bool card_color_play(CardRound *round, int index, unsigned color)
{
    ColorState *state = &round->match_color;
    if (round->finished || color >= 4 || state->phase == COLOR_DRAW_FOUR) return false;
    if (state->phase == COLOR_START_WILD) {
        round->color = color;
        state->phase = COLOR_NORMAL;
        return true;
    }
    CardPile *hand = &round->hands[round->turn];
    if (index == -1) {
        if (state->drawn >= 0) return card_color_keep(round);
        state->missed = -1;
        if (color_draw(round,hand)) {
            round->passes = 0;
            state->drawn = hand->count - 1;
            if (!card_color_legal(round,state->drawn)) color_end_turn(round);
        } else if (++round->passes >= round->seats) {
            unsigned fewest = COLOR_DECK;
            for (unsigned i = 0; i < round->seats; ++i) {
                unsigned left = round->hands[i].count;
                if (left < fewest) { fewest = left; round->winners = 0; }
                if (left == fewest) round->winners |= 1u << i;
            }
            round->finished = true;
        } else color_end_turn(round);
        return true;
    }
    if (index < 0 || !card_color_legal(round,index)) return false;
    unsigned who = round->turn, card = hand->cards[index];
    int kind = color_kind(card);
    if (kind == COLOR_SHIFT && color == (unsigned)round->color) return false;
    --hand->count;
    memmove(&hand->cards[index],&hand->cards[index+1],hand->count - (unsigned)index);
    put(&round->discard,card);
    state->missed = hand->count == 1 && !state->announce ? (int)who : -1;
    state->drawn = -1;
    state->announce = false;
    round->passes = 0;
    if (kind == COLOR_WILD_FOUR) {
        state->phase = COLOR_DRAW_FOUR;
        state->offender = who;
        state->evidence_count = hand->count;
        state->illegal = false;
        for (unsigned i = 0; i < hand->count; ++i) state->illegal |= color_suit(hand->cards[i]) == round->color;
    }
    round->color = kind >= COLOR_SHIFT ? (int)color : color_suit(card);
    if (kind == COLOR_REVERSE) round->direction = -round->direction;
    next_seat(round);
    if (kind == COLOR_DRAW_TWO) draw_penalty(round,round->turn,2);
    if (kind == COLOR_SKIP || kind == COLOR_DRAW_TWO || (kind == COLOR_REVERSE && round->seats == 2))
        next_seat(round);
    if (!hand->count && kind != COLOR_WILD_FOUR) finish_seat(round,who);
    return true;
}

void card_color_bot(CardRound *round)
{
    const CardPile *hand = &round->hands[round->turn];
    ColorState *state = &round->match_color;
    unsigned level = state->difficulty;
    if (state->missed >= 0 && random_index(round,10) < level) card_color_catch(round);
    if (state->phase == COLOR_DRAW_FOUR) {
        unsigned left = round->hands[state->offender].count;
        card_color_resolve(round,random_index(round,100) < (level >= 6 ? 28 + left * 2 : 18));
        return;
    }
    unsigned colors[4] = {0};
    for (unsigned i = 0; i < hand->count; ++i) {
        int color = color_suit(hand->cards[i]);
        if (color >= 0) ++colors[color];
    }
    unsigned best = random_index(round,4);
    if (level > 3)
        for (unsigned i = 0; i < 4; ++i)
            if (colors[i] > colors[best]) best = i;
    if (state->phase == COLOR_START_WILD) { card_color_play(round,0,best); return; }
    int choice = -1, score = -1;
    for (unsigned i = 0; i < hand->count; ++i) {
        if (!card_color_legal(round,i)) continue;
        unsigned card = hand->cards[i];
        int kind = color_kind(card), color = color_suit(card);
        if (kind == COLOR_WILD_FOUR && colors[round->color] && random_index(round,100) >= 12)
            continue;
        int value = random_index(round, level <= 3 ? 30 : 6);
        if (color >= 0) value += 3 + colors[color] + (kind >= COLOR_SKIP ? level : 0);
        if (value > score) { score = value; choice = i; }
    }
    state->announce = random_index(round,10) < level + 2;
    if (choice >= 0 && color_kind(hand->cards[choice]) == COLOR_SHIFT && best == (unsigned)round->color)
        best = (best + 1) % 4;
    if (choice < 0 && state->drawn >= 0) card_color_keep(round);
    else card_color_play(round,choice,best);
}

static void color_open(CardRound *round, bool new_match)
{
    ColorState *state = &round->match_color;
    unsigned highest = 0, ties = 0;
    for (unsigned i = 0; new_match && i < round->seats; ++i) {
        unsigned value = color_kind(round->deck.cards[i]);
        if (value >= COLOR_SKIP) value = 0;
        if (value > highest) { highest = value; ties = 0; }
        if (value == highest && random_index(round,++ties) == 0) state->dealer = i;
    }
    if (new_match) shuffle(round);
    for (unsigned card = 0; card < 7; ++card)
        for (unsigned seat = 0; seat < round->seats; ++seat)
            deal(&round->deck,&round->hands[(state->dealer+seat+1)%round->seats]);
    while (color_kind(top(&round->deck)) == COLOR_WILD_FOUR) {
        unsigned wild = take(&round->deck);
        memmove(&round->deck.cards[1],round->deck.cards,round->deck.count);
        round->deck.cards[0] = wild;
        ++round->deck.count;
    }
    deal(&round->deck,&round->discard);
    unsigned card = top(&round->discard);
    int kind = color_kind(card);
    round->color = kind < COLOR_WILD ? color_suit(card) : 0;
    round->turn = state->dealer;
    if (kind == COLOR_REVERSE) round->direction = -1;
    else next_seat(round);
    if (kind == COLOR_DRAW_TWO) draw_penalty(round,round->turn,2);
    if (kind == COLOR_SKIP || kind == COLOR_DRAW_TWO) next_seat(round);
    if (kind == COLOR_WILD) state->phase = COLOR_START_WILD;
    state->drawn = state->missed = -1;
    state->difficulty = 5;
}

bool card_cheat_pending_win(const CardRound *round)
{
    return round->last_count && !round->hands[round->last_seat].count;
}

bool card_cheat_play(CardRound *round, uint64_t marked)
{
    if (round->finished) return false;
    if (card_cheat_pending_win(round)) {
        if (marked) return false;
        finish_seat(round,round->last_seat);
        return true;
    }
    CardPile *hand = &round->hands[round->turn];
    unsigned count = __builtin_popcountll(marked);
    if (!count || count > 4 || (marked >> hand->count)) return false;
    unsigned kept = 0;
    round->bluff = false;
    round->last_rank = round->claim_rank;
    round->last_count = count;
    round->last_seat = round->turn;
    for (unsigned i = 0; i < hand->count; ++i) {
        unsigned card = hand->cards[i];
        if (marked & (UINT64_C(1) << i)) {
            put(&round->discard,card);
            round->bluff |= card_rank(card) != (int)round->last_rank;
        } else hand->cards[kept++] = card;
    }
    hand->count = kept;
    round->claim_rank = round->claim_rank % 13 + 1;
    next_seat(round);
    return true;
}

bool card_cheat_challenge(CardRound *round)
{
    if (round->finished || !round->last_count) return false;
    unsigned loser = round->bluff ? round->last_seat : round->turn;
    while (round->discard.count) deal(&round->discard,&round->hands[loser]);
    if (card_cheat_pending_win(round)) finish_seat(round,round->last_seat);
    round->last_count = 0;
    return true;
}

void card_cheat_bot(CardRound *round)
{
    if (round->finished) return;
    const CardPile *hand = &round->hands[round->turn];
    unsigned seen = 0;
    for (unsigned i = 0; i < hand->count; ++i)
        seen += card_rank(hand->cards[i]) == (int)round->last_rank;
    if (round->last_count && (seen + round->last_count > 4 ||
        random_index(round,100) < (card_cheat_pending_win(round) ? 75u : 12u))) {
        card_cheat_challenge(round);
        return;
    }
    if (card_cheat_pending_win(round)) { card_cheat_play(round,0); return; }
    if (!hand->count) return;
    uint64_t marked = 0;
    for (unsigned i = 0; i < hand->count; ++i)
        if (card_rank(hand->cards[i]) == (int)round->claim_rank)
            marked |= UINT64_C(1) << i;
    if (!marked) marked = UINT64_C(1) << random_index(round,hand->count);
    card_cheat_play(round,marked);
}

static bool red(unsigned card) { return card_suit(card) == 1 || card_suit(card) == 2; }

bool solitaire_can_move(const Solitaire *sol, int from, int index, int to)
{
    if (from < SOL_WASTE || from >= SOL_PILES || to < SOL_FOUNDATION ||
        to >= SOL_PILES || from == to) return false;
    const CardPile *source = &sol->piles[from], *target = &sol->piles[to];
    if (index < 0 || index >= source->count) return false;
    unsigned n = source->count - index, card = source->cards[index];
    if (from < SOL_TABLEAU && n != 1) return false;
    if (from >= SOL_TABLEAU && index < sol->hidden[from - SOL_TABLEAU]) return false;
    if (to < SOL_TABLEAU)
        return n == 1 && card_suit(card) == to - SOL_FOUNDATION && card_rank(card) == target->count + 1;
    if (!target->count) return card_rank(card) == 13;
    return red(card) != red(top(target)) && card_rank(card) + 1 == card_rank(top(target));
}

bool solitaire_move(Solitaire *sol, int from, int index, int to)
{
    if (!solitaire_can_move(sol, from, index, to)) return false;
    CardPile *source = &sol->piles[from], *target = &sol->piles[to];
    unsigned n = source->count - index;
    memcpy(&target->cards[target->count], &source->cards[index], n);
    target->count += n;
    source->count = index;
    if (from >= SOL_TABLEAU && source->count && source->count == sol->hidden[from - SOL_TABLEAU])
        --sol->hidden[from - SOL_TABLEAU];
    return true;
}

bool solitaire_won(const Solitaire *sol)
{
    unsigned count = 0;
    for (int i = SOL_FOUNDATION; i < SOL_TABLEAU; ++i) count += sol->piles[i].count;
    return count == CARD_DECK;
}

static void start_round(CardRound *round, CardTitle game, unsigned humans, unsigned bots, uint32_t seed, int dealer)
{
    memset(round, 0, sizeof(*round));
    round->humans = humans == 2 ? 2 : 1;
    round->seats = round->humans + (bots > 4 ? 4 : bots);
    round->random = seed ? seed : 1;
    /* The colour deck is the usual 108: the colour-shift ids stay unused. */
    round->deck.count = 0;
    for (unsigned i = 0; i < (game == CARD_COLOR ? COLOR_DECK : CARD_DECK); ++i)
        if (game != CARD_COLOR || color_kind(i) != COLOR_SHIFT) round->deck.cards[round->deck.count++] = (uint8_t)i;
    shuffle(round);
    round->direction = 1;
    round->claim_rank = 1;
    if (game == CARD_COLOR) {
        if (round->seats > 4) round->seats = 4;
        if (round->seats < 2) round->seats = 2;
        round->match_color.dealer = dealer < 0 ? 0 : (unsigned)dealer;
        color_open(round,dealer < 0);
        return;
    }
    if (game == CARD_SOLITAIRE) {
        round->seats = round->humans;
        for (unsigned i = 0; i < 7; ++i) {
            for (unsigned j = 0; j <= i; ++j) deal(&round->deck, &round->solitaire.piles[SOL_TABLEAU+i]);
            round->solitaire.hidden[i] = i;
        }
        round->solitaire.piles[SOL_STOCK] = round->deck;
        round->deck.count = 0;
        return;
    }
    if (game != CARD_21 && round->seats < 2) round->seats = 2;
    if (game == CARD_CHEAT) {
        unsigned seat = 0;
        while (round->deck.count) {
            deal(&round->deck,&round->hands[seat]);
            seat = (seat + 1) % round->seats;
        }
        return;
    }
    unsigned dealt = game == CARD_21 ? 2 : (game == CARD_FISH && round->seats == 2) ? 7 : 5;
    for (unsigned card = 0; card < dealt; ++card)
        for (unsigned seat = 0; seat < round->seats; ++seat) deal(&round->deck, &round->hands[seat]);
    if (game == CARD_21) {
        deal(&round->deck, &round->dealer);
        deal(&round->deck, &round->dealer);
    } else if (game == CARD_FISH) {
        for (unsigned seat = 0; seat < round->seats; ++seat) fish_books(round, seat);
        fish_ready(round);
    }
}

void card_round_start(CardRound *round, CardTitle game, unsigned humans, unsigned bots, uint32_t seed)
{
    start_round(round,game,humans,bots,seed,-1);
}

void card_color_next_round(CardRound *round, uint32_t seed)
{
    unsigned dealer = (round->match_color.dealer + 1) % round->seats;
    start_round(round,CARD_COLOR,round->humans,round->seats - round->humans,seed,(int)dealer);
}
