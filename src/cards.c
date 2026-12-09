#include "celebrate.h"
#include "achievements.h"
#include "cards.h"
#include "audio.h"
#include <pspctrl.h>
#include <stdio.h>
#include <math.h>

#include "card_table.h"

static const Color ivory = RGB(249,239,210), ink = RGB(32,38,48), red_ink = RGB(178,42,56);
static const Color gold = RGB(246,195,98), mint = RGB(157,218,188);
static const char *const titles[] = {"Solitaire", "21", "Go Fish", "Poker", "UNO", "Cheat"};
static const char *const ranks[] = {"A","2","3","4","5","6","7","8","9","10","J","Q","K"};
static const char *const poker_hands[] = {"High card", "One pair", "Two pair", "Three of a kind",
    "Straight", "Flush", "Full house", "Four of a kind", "Straight flush"};

static const char *const color_names[] = {"Red", "Yellow", "Green", "Blue"};
static const Color suit_colors[] = {
    RGB(246,130,147), RGB(255,222,114), RGB(133,233,160), RGB(134,192,255)
};
static const char *const card_actions[] = {"Skip", "Reverse", "Draw two", "Shift", "Wild", "Wild draw four"};

static CardTitle title;
static CardRound match;
static unsigned humans, bots, viewer, cursor, target, wait, animation, wild_color;
static unsigned color_level, color_scores[CARD_SEATS], match_winners;
static bool low_score_rules, reveal_challenge, choose_wild, resolve_turn;
static uint64_t discards;
/* Card moves are paced by the table (card_table.c); these are minimums.
 * Bots pause long enough to follow what they do. */
enum { FLIGHT_FRAMES = 28, BOT_THINK_FRAMES = 66 };
typedef struct {
    int card;
    int played;
    unsigned seat;
} CardFlight;
static CardFlight flight;
static unsigned initial_deal, exchange_mask, call_frames;
static bool call_skip_focus; /* the "Continue" button is highlighted, not "Call UNO" */
enum { CALL_FRAMES = 150 };
static int sol_pile, sol_index, sol_from, sol_pick;
static bool paused, handoff;
static uint32_t seed;
static const char *notice;
static char fish_notice[40];
/* Go Fish: which seat made the book of each rank, and how many books each seat has been given. */
static int8_t book_owner[13];
static unsigned books_seen[CARD_SEATS];

const char *card_title_name(CardTitle game) { return titles[game]; }

void card_select_game(CardTitle game, unsigned players, unsigned opponents, unsigned level, bool low_score)
{
    title = game;
    humans = players;
    bots = opponents;
    color_level = level;
    low_score_rules = low_score;
    match_winners = 0;
    for (unsigned i = 0; i < CARD_SEATS; ++i) color_scores[i] = 0;
}

static void seat_name(unsigned seat, char name[18])
{
    snprintf(name, 18, "%s %u", seat < match.humans ? "Player" : "Bot",
             seat < match.humans ? seat + 1 : seat - match.humans + 1);
}

static void sound_move(SoundEffect sound)
{
    animation = arcade_options.fast_cards ? FLIGHT_FRAMES / 2 : FLIGHT_FRAMES;
    audio_play(sound);
}

static void fish_target(int direction);
static void reset_table(void);
/* L: look down on the whole table, every card laid flat, then L again to
 * return to the seat. Play carries on meanwhile; only the viewer waits. */
static bool look_around;
/* Replay: the cards are flying back into the deck before the next deal. */
static bool gathering;
static CardPose stock_pose(void);

static void new_round(bool next)
{
    seed = seed * 1664525u + 1013904223u;
    if (next && title == CARD_COLOR && !match_winners) card_color_next_round(&match,seed);
    else card_round_start(&match,title,humans,bots,seed);
    if (match_winners) {
        match_winners = 0;
        for (unsigned i = 0; i < CARD_SEATS; ++i) color_scores[i] = 0;
    }
    paused = reveal_challenge = choose_wild = resolve_turn = false;
    match.match_color.difficulty = color_level;
    handoff = match.humans == 2 && match.turn == 1;
    viewer = cursor = discards = wait = animation = exchange_mask = wild_color = call_frames = 0;
    target = match.turn;
    if (title == CARD_FISH) fish_target(1);
    initial_deal = 1;
    flight.card = flight.played = -1;
    wild_color = match.color;
    sol_pile = SOL_STOCK;
    sol_index = 0;
    sol_from = -1;
    notice = "";
    for (unsigned i = 0; i < 13; ++i) book_owner[i] = -1;
    for (unsigned i = 0; i < CARD_SEATS; ++i) books_seen[i] = 0;
    gathering = false;
    celebrate_stop();
    reset_table();
    audio_music(title == CARD_SOLITAIRE ? MUSIC_SOLITAIRE : title == CARD_FISH ? MUSIC_FISH :
                title == CARD_COLOR ? MUSIC_PARTY : title == CARD_CHEAT ? MUSIC_SNEAK : MUSIC_CASINO);
    audio_play(SFX_CARD_SHUFFLE);
}

static void start(uint32_t random_seed, Difficulty difficulty)
{
    (void)difficulty;
    seed = random_seed;
    new_round(false);
}

static void fish_target(int direction)
{
    for (unsigned i = 0; i < match.seats; ++i) {
        target = ((int)target + (int)match.seats + direction) % (int)match.seats;
        if (card_fish_can_ask(&match,target)) return;
    }
}

static void turn_changed(unsigned before)
{
    if (match.finished) {
        if (title == CARD_COLOR) {
            unsigned points = 0, boundary = low_score_rules ? ~0u : 0;
            bool match_over = false;
            for (unsigned i = 0; i < match.seats; ++i) {
                unsigned held = color_points(&match.hands[i]);
                points += held;
                if (low_score_rules) color_scores[i] += held;
            }
            for (unsigned i = 0; i < match.seats; ++i) {
                if (!low_score_rules && (match.winners & (1u << i)))
                    color_scores[i] += points - color_points(&match.hands[i]);
                unsigned score = color_scores[i];
                match_over |= score >= 500;
                if (low_score_rules ? score < boundary : score > boundary) boundary = score;
            }
            if (match_over)
                for (unsigned i = 0; i < match.seats; ++i)
                    if (color_scores[i] == boundary) match_winners |= 1u << i;
        }
        bool human_won = match.winners & ((1u << match.humans) - 1);
        if (human_won && match.seats > match.humans) achievement_card_won(title);
        if (human_won) {
            char head[24];
            if (match.humans == 2 && __builtin_popcount(match.winners & 3) == 1)
                snprintf(head, sizeof(head), "Player %u wins!", match.winners & 1 ? 1u : 2u);
            else
                snprintf(head, sizeof(head), "You win!");
            celebrate_start(head, title == CARD_COLOR && !match_winners ? "Round won" : titles[title], 10);
        }
        /* 21: matching the dealer is a push, neither won nor lost */
        bool push = false;
        if (title == CARD_21 && !human_won)
            for (unsigned i = 0; i < match.humans; ++i) {
                int total = card_21_total(&match.hands[i]);
                push |= total <= 21 && total == card_21_total(&match.dealer);
            }
        if (human_won) audio_play(SFX_BOARD_WIN);
        else if (push) audio_play(SFX_DRAW);
        else celebrate_lose("You lose!", title == CARD_COLOR && !match_winners ? "Round lost" : titles[title], 10);
        return;
    }
    if (before == match.turn) {
        if (title == CARD_FISH && !card_fish_can_ask(&match,target)) fish_target(1);
        return;
    }
    wait = cursor = discards = 0;
    target = match.turn;
    if (title == CARD_FISH) fish_target(1);
    wild_color = match.color;
    if (match.turn < match.humans && match.turn != viewer) {
        handoff = true;
        notice = "";
    }
    /* against bots, a soft chime says it is your move again */
    if (match.turn < match.humans && before >= match.humans) audio_play_after(SFX_YOUR_TURN, 120);
}

static int sol_top_index(int pile)
{
    int n = match.solitaire.piles[pile].count;
    return n ? n - 1 : 0;
}

static bool hand_cursor_shown(void);

static void sol_step(Input input, unsigned direction)
{
    Solitaire *sol = &match.solitaire;
    int old_pile = sol_pile;
    if (direction == PSP_CTRL_LEFT && sol_pile != SOL_STOCK && sol_pile != SOL_TABLEAU) --sol_pile;
    if (direction == PSP_CTRL_RIGHT && sol_pile != SOL_TABLEAU-1 && sol_pile < SOL_PILES-1) ++sol_pile;
    if (direction == PSP_CTRL_UP) {
        if (sol_pile >= SOL_TABLEAU && sol_index > sol->hidden[sol_pile-SOL_TABLEAU] && sol_from < 0)
            --sol_index;
        else if (sol_pile >= SOL_TABLEAU) {
            sol_pile -= SOL_TABLEAU;
            if (sol_pile >= SOL_TABLEAU) sol_pile = SOL_TABLEAU - 1;
        }
    }
    if (direction == PSP_CTRL_DOWN) {
        if (sol_pile < SOL_TABLEAU) sol_pile += SOL_TABLEAU;
        else if (sol_index < sol_top_index(sol_pile)) ++sol_index;
    }
    if (sol_pile != old_pile) sol_index = sol_top_index(sol_pile);
    if (input.pressed & PSP_CTRL_CIRCLE) {
        sol_from = -1;
        notice = "";
        return;
    }
    if (!(input.pressed & (PSP_CTRL_CROSS | PSP_CTRL_SQUARE))) return;
    bool moved = false;
    int source = sol_pile, index = sol_top_index(sol_pile);
    if (!(input.pressed & PSP_CTRL_SQUARE) && sol_from >= 0) {
        source = sol_from;
        index = sol_pick;
    }
    unsigned hidden_before = 0, stock_before = sol->piles[SOL_STOCK].count, home_before = 0;
    for (int i = 0; i < 7; ++i) hidden_before += sol->hidden[i];
    for (int i = 0; i < 4; ++i) home_before += sol->piles[SOL_FOUNDATION + i].count;
    const CardPile *origin = &sol->piles[source];
    CardFlight pending = {.card = origin->count ? origin->cards[index] : -1, .played = -1};
    if (input.pressed & PSP_CTRL_SQUARE) {
        int index = sol_top_index(sol_pile);
        CardPile *pile = &sol->piles[sol_pile];
        if (sol_pile >= SOL_WASTE && pile->count)
            moved = solitaire_move(sol, sol_pile, index, SOL_FOUNDATION + card_suit(pile->cards[index]));
    } else if (sol_from >= 0) {
        moved = solitaire_move(sol, sol_from, sol_pick, sol_pile);
        notice = moved ? "" : "Choose a legal destination or cancel";
    } else if (sol_pile == SOL_STOCK) {
        moved = solitaire_stock(sol);
    } else if (sol->piles[sol_pile].count) {
        if (sol_pile < SOL_TABLEAU || sol_index >= sol->hidden[sol_pile-SOL_TABLEAU]) {
            sol_from = sol_pile;
            sol_pick = sol_index;
            notice = "Choose a destination";
            audio_play(SFX_PICK_UP);
        }
    }
    if (moved) {
        flight = pending;
        sol_from = -1;
        sol_index = sol_top_index(sol_pile);
        notice = "";
        unsigned hidden_after = 0, home_after = 0;
        for (int i = 0; i < 7; ++i) hidden_after += sol->hidden[i];
        for (int i = 0; i < 4; ++i) home_after += sol->piles[SOL_FOUNDATION + i].count;
        /* the stock recycled is a shuffle, a stock draw a flick, a card home a ping */
        sound_move(sol->piles[SOL_STOCK].count > stock_before ? SFX_CARD_SHUFFLE :
                   sol->piles[SOL_STOCK].count < stock_before ? SFX_CARD_DEAL :
                   home_after > home_before ? SFX_FOUNDATION : SFX_CARD_PLAY);
        if (hidden_after < hidden_before) audio_play_after(SFX_CARD_FLIP, 140);
        if (solitaire_won(sol)) {
            match.finished = true;
            match.winners = (1u << match.humans) - 1;
            achievement_card_won(CARD_SOLITAIRE);
            celebrate_start("You win!", "Every card is home", 30);
            audio_play(SFX_CASCADE);
        } else if (match.humans == 2) {
            unsigned before = match.turn;
            match.turn = 1 - match.turn;
            turn_changed(before);
        }
    }
}

static void finish_animation(void)
{
    exchange_mask = 0;
    resolve_turn = false;
    if (title == CARD_COLOR && flight.played >= 0 && flight.seat < match.humans &&
        match.match_color.missed == (int)flight.seat) {
        call_frames = CALL_FRAMES;
        call_skip_focus = false;
        return;
    }
    turn_changed(flight.seat);
}

static void step(Input input)
{
    if (gathering) {
        if (!table_gathering()) new_round(true);
        return;
    }
    if (match.finished && !resolve_turn) {
        if (input.pressed & PSP_CTRL_CROSS) {
            /* sweep every card back onto the deck, then deal again */
            celebrate_dismiss();
            gathering = true;
            table_gather(stock_pose());
            audio_play(SFX_CARD_SHUFFLE);
        }
        return;
    }
    if (input.pressed & PSP_CTRL_START) { paused = !paused; return; }
    if (paused) return;
    if ((input.pressed & PSP_CTRL_LTRIGGER) && title != CARD_SOLITAIRE && !handoff && !call_frames &&
        !reveal_challenge) {
        look_around = !look_around;
        table_set_view(look_around ? TABLE_VIEW_OVERHEAD : TABLE_VIEW_SEATED);
        audio_play(SFX_MENU);
    }
    if (look_around) input = (Input){0};
    if (handoff) {
        if (input.pressed & PSP_CTRL_CROSS) {
            viewer = match.turn;
            handoff = false;
            audio_play(SFX_CONFIRM);
        }
        return;
    }
    if (reveal_challenge) {
        if (input.pressed & PSP_CTRL_CROSS) {
            reveal_challenge = false;
            unsigned before = match.turn;
            notice = match.match_color.illegal ? "Challenge won. The other player draws four." :
                                               "Challenge lost. Take six cards.";
            card_color_resolve(&match,true);
            flight = (CardFlight){.card = -1, .played = -1, .seat = before};
            sound_move(SFX_CHALLENGE);
            resolve_turn = true;
        }
        return;
    }
    if (call_frames) {
        unsigned direction = menu_dpad_press(input);
        if (direction & (PSP_CTRL_UP | PSP_CTRL_DOWN)) {
            bool next = (direction & PSP_CTRL_DOWN) != 0;
            if (next != call_skip_focus) audio_play(SFX_MENU);
            call_skip_focus = next;
        }
        if ((input.pressed & PSP_CTRL_TRIANGLE) ||
            ((input.pressed & PSP_CTRL_CROSS) && !call_skip_focus)) {
            match.match_color.missed = -1;
            notice = "UNO!";
            audio_play(SFX_CALL_OUT);
            call_frames = 1;
        } else if (input.pressed & (PSP_CTRL_CROSS | PSP_CTRL_CIRCLE)) {
            call_frames = 1;
        }
        if (--call_frames == 0) turn_changed(flight.seat);
        return;
    }
    PERF_PLAY_STEP();
    /* Wait for the deal, and for a turn's cards to land, before going on. */
    if (initial_deal) {
        if (table_busy()) return;
        initial_deal = 0;
    }
    unsigned direction = menu_dpad_press(input);
    if (hand_cursor_shown()) {
        /* Browsing the hand never waits for animations or bots. On the
         * viewer's own turn in UNO it pauses while a colour or a drawn card
         * is being decided. */
        const CardPile *own = &match.hands[viewer];
        const ColorState *color = &match.match_color;
        bool browse = match.turn != viewer || resolve_turn || title != CARD_COLOR ||
                      (color->phase == COLOR_NORMAL && !choose_wild && color->drawn < 0);
        if (cursor >= own->count) cursor = own->count - 1;
        unsigned old = cursor;
        if (browse && direction == PSP_CTRL_LEFT && cursor) --cursor;
        if (browse && direction == PSP_CTRL_RIGHT && cursor + 1 < own->count) ++cursor;
        if (cursor != old) audio_play(SFX_MENU);
    }
    if (animation) {
        if (animation > 1) --animation;
        else if (!table_busy()) animation = 0;
        if (!animation && resolve_turn) {
            finish_animation();
            return;
        }
    }
    if (resolve_turn) return;
    if (title == CARD_SOLITAIRE) { sol_step(input, direction); return; }

    unsigned before = match.turn;
    CardPile *hand = &match.hands[before];
    /* hands worth an achievement, looked at whenever a player is to move */
    if (before < match.humans && !match.finished) {
        if (title == CARD_21 && hand->count == 2 && card_21_total(hand) == 21) achievement_unlock(ACH_BLACKJACK);
        if (title == CARD_POKER && hand->count == 5 && (card_poker_value(hand) >> 20) >= 5) achievement_unlock(ACH_POKER_FLUSH);
    }
    unsigned old_cards = hand->count, old_deck = match.deck.count, exchange = 0;
    unsigned old_discard = match.discard.count, old_books = 0;
    for (unsigned i = 0; i < match.seats; ++i) old_books += match.books[i];
    int old_total = title == CARD_21 ? card_21_total(hand) : 0;
    int old_top = old_discard ? match.discard.cards[old_discard - 1] : -1;
    bool moved = false;
    if (before >= match.humans) {
        if (++wait < (arcade_options.fast_cards ? BOT_THINK_FRAMES / 2 : BOT_THINK_FRAMES)) return;
        wait = 0;
        if (title == CARD_21) moved = card_21_play(&match, match.deck.count && card_21_total(hand) < 17);
        if (title == CARD_POKER) {
            exchange = card_poker_bot_mask(hand);
            moved = card_poker_draw(&match,exchange);
        }
        if (title == CARD_FISH) { card_fish_bot(&match); moved = true; }
        if (title == CARD_COLOR) { card_color_bot(&match); moved = true; }
        if (title == CARD_CHEAT) { card_cheat_bot(&match); moved = true; }
        notice = title == CARD_21 ? (hand->count > old_cards ? "Bot hits" : "Bot stands") :
                 title == CARD_POKER ? "Bot exchanges cards" :
                 title == CARD_FISH ? "Bot asks for cards" :
                 title == CARD_CHEAT ? "Bot makes a claim or challenge" :
                 hand->count < old_cards ? "Bot plays a card" :
                 hand->count > old_cards ? "Bot draws" : "Bot finishes turn";
    } else if (title == CARD_21) {
        if (input.pressed & PSP_CTRL_CROSS) moved = card_21_play(&match, true);
        else if (input.pressed & PSP_CTRL_SQUARE) moved = card_21_play(&match, false);
    } else {
        if (title == CARD_FISH) {
            if (direction == PSP_CTRL_UP) fish_target(-1);
            if (direction == PSP_CTRL_DOWN) fish_target(1);
            if (input.pressed & PSP_CTRL_CROSS) {
                int rank = card_rank(hand->cards[cursor]);
                unsigned old_count = match.hands[target].count;
                moved = card_fish_ask(&match, target, rank);
                if (moved) {
                    snprintf(fish_notice, sizeof(fish_notice), "%s %s",
                             match.hands[target].count < old_count ? "Collected" : "Go fish for",
                             ranks[rank - 1]);
                    notice = fish_notice;

                }
            }
        } else if (title == CARD_COLOR) {
            ColorState *color = &match.match_color;
            if (direction == PSP_CTRL_UP) wild_color = (wild_color + 3) % 4;
            if (direction == PSP_CTRL_DOWN) wild_color = (wild_color + 1) % 4;
            if (choose_wild || color->phase == COLOR_START_WILD) {
                if ((input.pressed & PSP_CTRL_CIRCLE) && choose_wild) {
                    choose_wild = false;
                    notice = "";
                } else if (input.pressed & PSP_CTRL_CROSS) {
                    moved = card_color_play(&match,cursor,wild_color);
                    if (moved) choose_wild = false;
                    notice = moved ? "" : "Choose a different color for Shift";
                }
            } else if ((input.pressed & PSP_CTRL_CIRCLE) && card_color_catch(&match)) {
                notice = "Missed UNO! The other player draws two.";
                moved = true;
            } else if (color->phase == COLOR_DRAW_FOUR) {
                if (input.pressed & PSP_CTRL_TRIANGLE) reveal_challenge = true;
                else if (input.pressed & (PSP_CTRL_CROSS | PSP_CTRL_SQUARE)) {
                    moved = card_color_resolve(&match,false);
                    notice = "Four cards drawn";
                }
            } else if (input.pressed & PSP_CTRL_TRIANGLE) {
                if (hand->count == 2) {
                    color->announce = true;
                    notice = "UNO!";
                    audio_play(SFX_CALL_OUT);
                }
            } else if (input.pressed & PSP_CTRL_CROSS) {
                if (card_color_legal(&match,cursor)) {
                    if (color_kind(hand->cards[cursor]) >= COLOR_SHIFT) {
                        choose_wild = true;
                        if (color_kind(hand->cards[cursor]) == COLOR_SHIFT)
                            wild_color = (match.color + 1) % 4;
                        notice = "";
                    } else {
                        moved = card_color_play(&match,cursor,wild_color);
                        notice = moved && color->missed < 0 && hand->count == 1 ? "UNO!" : "";
                    }
                } else {
                    notice = "Match the active color, number, or symbol";
                    audio_play(SFX_DENIED);
                }
            } else if (input.pressed & PSP_CTRL_SQUARE) {
                moved = card_color_play(&match,-1,wild_color);
                if (color->drawn >= 0) cursor = color->drawn;
                notice = color->drawn >= 0 ? "Play the drawn card or keep it" : "";
            }
        } else {
            bool cheat = title == CARD_CHEAT;
            bool pending = cheat && card_cheat_pending_win(&match);
            if (cheat && input.pressed & PSP_CTRL_TRIANGLE) {
                bool bluff = match.bluff;
                moved = card_cheat_challenge(&match);
                if (moved) {
                    notice = bluff ? "Bluff caught. The last player takes the pile." :
                                     "Honest claim. You take the pile.";
                    discards = 0;
                }
            } else if ((input.pressed & PSP_CTRL_CROSS) && !pending) {
                uint64_t bit = UINT64_C(1) << cursor;
                if ((discards & bit) || __builtin_popcountll(discards) < (cheat ? 4 : 3)) {
                    discards ^= bit;
                    audio_play(SFX_PICK_UP);
                }
            }
            if (cheat && !moved && (input.pressed & PSP_CTRL_SQUARE)) {
                moved = card_cheat_play(&match,pending ? 0 : discards);
                if (moved) discards = 0;
            }
            if (!cheat && (input.pressed & PSP_CTRL_SQUARE)) {
                moved = card_poker_draw(&match, discards);
                if (moved) exchange = discards;
            }
        }
    }
    if (moved) {
        if (!match.finished && match.turn == before && cursor >= hand->count)
            cursor = hand->count ? hand->count - 1 : 0;
        flight = (CardFlight){.card = -1, .played = -1, .seat = before};
        if (hand->count > old_cards) flight.card = hand->cards[hand->count - 1];
        if (title == CARD_COLOR && match.discard.count) {
            int top = match.discard.cards[match.discard.count - 1];
            if (top != old_top) flight.played = top;
        }
        /* cards drawn flick off the deck; otherwise a card is slapped down,
         * or in 21 and poker a player stands with a knock of chips */
        bool drew = match.deck.count < old_deck || exchange;
        sound_move(drew ? SFX_CARD_DEAL :
                   title == CARD_21 || title == CARD_POKER ? SFX_CHIPS :
                   title == CARD_CHEAT && match.discard.count < old_discard ? SFX_CHALLENGE : SFX_CARD_PLAY);
        unsigned new_books = 0;
        for (unsigned i = 0; i < match.seats; ++i) new_books += match.books[i];
        if (title == CARD_FISH && new_books > old_books) audio_play_after(SFX_BOOK, 220);
        if (title == CARD_21 && old_total <= 21 && card_21_total(hand) > 21) audio_play_after(SFX_BUST, 200);
        if (flight.played >= 0) {
            int kind = color_kind((unsigned)flight.played);
            if (kind == COLOR_SKIP || kind == COLOR_REVERSE || kind == COLOR_DRAW_TWO || kind == COLOR_WILD_FOUR)
                audio_play_after(SFX_ACTION, 150);
        }
        if (exchange) {
            exchange_mask = exchange;
            discards = 0;
        }
        resolve_turn = true;
    }
}

static void suit_icon(int x, int y, int suit, Color color)
{
    static const uint16_t shapes[4][9] = {
        {0x010,0x038,0x07c,0x0fe,0x1ff,0x1ef,0x010,0x038,0x07c},
        {0x06c,0x0fe,0x1ff,0x1ff,0x0fe,0x07c,0x038,0x010,0},
        {0x010,0x038,0x07c,0x0fe,0x1ff,0x0fe,0x07c,0x038,0x010},
        {0x038,0x038,0x010,0x0d6,0x1ff,0x0d6,0x010,0x038,0x07c}
    };
    for (int row = 0; row < 9; ++row) {
        unsigned pixels = shapes[suit][row];
        for (int col = 0; col < 9;) {
            int start = col;
            while (col < 9 && (pixels & (1u << col))) ++col;
            if (col > start) rect(x - 4 + start, y - 4 + row, col - start, 1, color);
            if (col < 9) ++col;
        }
    }
}

/* ---- The table: where each card rests, in world units (see card_table.h) ---- */

static const float pi = 3.14159265f;

static Vec3 vec(float x, float y, float z) { return (Vec3){x, y, z}; }
static Vec3 vadd(Vec3 a, Vec3 b) { return vec(a.x + b.x, a.y + b.y, a.z + b.z); }
static Vec3 vmul(Vec3 a, float s) { return vec(a.x * s, a.y * s, a.z * s); }

static CardPose flat(Vec3 p, float yaw, bool face_up) { return (CardPose){p, 0, yaw, 0, face_up ? 0 : pi, 1}; }
/* Cards lying on the table centre (deck, discard, dealer) are drawn larger
 * than the hand would suggest, so they read from the far side of the table. */
static const float pile_size = 1.5f;
static CardPose pile_pose(Vec3 p, float yaw, bool face_up)
{
    CardPose pose = flat(p, yaw, face_up);
    if (title != CARD_SOLITAIRE) pose.size = pile_size;
    return pose;
}

static const float dealer_z = -1.8f; /* 21: the dealer's cards, across the table */
static const Vec3 deck_spot = {-2.5f, 0, 0.4f}, pile_spot = {0.15f, 0, 0.2f}, muck_spot = {2.6f, 0, 0.4f};

static unsigned relative_seat(unsigned seat) { return (seat + match.seats - viewer) % match.seats; }

/* The viewer sits at angle 0, nearest the screen; the others spread round
 * the far side in turn order, starting on the left. */
static float seat_angle(unsigned seat)
{
    unsigned r = relative_seat(seat), others = match.seats - 1;
    if (!r) return 0;
    if (others == 1) return pi;
    float span = others == 2 ? 2.3f : 2.7f;
    return pi + span * 0.5f - span * (float)(r - 1) / (float)(others - 1);
}

static Vec3 seat_point(unsigned seat, float radius, float y)
{
    float a = seat_angle(seat);
    return vec(radius * sinf(a), y, radius * cosf(a));
}

/* Solitaire: stock, waste and foundations along the top, tableau below.
 * Columns sit close together; the overhead camera then zooms to fit. */
enum { SOL_COLUMNS = 7 };
static const float sol_column_step = 1.12f, sol_top_z = -2.3f, sol_tableau_z = -0.62f;

static Vec3 sol_spot(int pile, int index)
{
    const Solitaire *sol = &match.solitaire;
    if (pile < SOL_TABLEAU) {
        int column = pile < SOL_FOUNDATION ? pile : pile + 1;
        return vec(sol_column_step * (column - 3), 0.006f + 0.008f * index, sol_top_z);
    }
    int column = pile - SOL_TABLEAU, hidden = sol->hidden[column], count = sol->piles[pile].count;
    float closed = 0.18f, open = 0.4f, length = 0;
    for (int i = 0; i + 1 < count; ++i) length += i < hidden ? closed : open;
    float squeeze = length > 4.4f ? 4.4f / length : 1;
    float z = sol_tableau_z;
    for (int i = 0; i < index; ++i) z += (i < hidden ? closed : open) * squeeze;
    return vec(sol_column_step * (column - 3), 0.006f + 0.008f * index, z);
}

static CardPose stock_pose(void)
{
    return pile_pose(title == CARD_SOLITAIRE ? sol_spot(SOL_STOCK, 0) : deck_spot, 0, false);
}

static void reset_table(void)
{
    look_around = false;
    table_reset(title == CARD_COLOR ? TABLE_DECK_COLOR : TABLE_DECK_STANDARD,
                title == CARD_SOLITAIRE ? TABLE_VIEW_OVERHEAD : TABLE_VIEW_SEATED, stock_pose());
    unsigned dealt = 0;
    for (unsigned i = 0; i < match.seats; ++i) dealt += match.hands[i].count;
    if (title == CARD_SOLITAIRE) dealt = 28;
    /* the whole deal takes about three seconds, however many cards it is */
    unsigned gap = dealt ? (arcade_options.fast_cards ? 90 : 170) / dealt : 6;
    unsigned least = arcade_options.fast_cards ? 2 : 3;
    table_set_deal_gap(gap < least ? least : gap > 8 ? 8 : gap);
}

/* A pile lying on the table. Only the top few cards are drawn. */
static void place_pile(const CardPile *pile, Vec3 spot, bool face_up, bool messy, unsigned visible)
{
    float order = table_order(spot), step = pile->count > 30 ? 0.36f / pile->count : 0.012f;
    unsigned first = pile->count > visible ? pile->count - visible : 0;
    /* in the table view a face-up pile fans out its last few plays */
    bool fan = look_around && face_up && messy;
    unsigned fanned = pile->count < 5 ? pile->count : 5;
    for (unsigned k = 0; k < pile->count; ++k) {
        unsigned card = pile->cards[k];
        uint32_t h = (card + 1) * 2654435761u;
        Vec3 p = vec(spot.x, 0.012f + k * step, spot.z);
        float yaw = 0;
        unsigned back = pile->count - 1 - k; /* 0 is the top card */
        if (fan && back < fanned) {
            p.x -= 0.62f * back;
            p.z -= 0.4f * back;
        } else if (messy) {
            yaw = ((h >> 8 & 255) / 255.f - .5f) * 0.6f;
            p.x += ((h >> 16 & 255) / 255.f - .5f) * 0.3f;
            p.z += ((h >> 24) / 255.f - .5f) * 0.24f;
        }
        unsigned flags = (k < first ? TABLE_HIDDEN : 0) | (k != first ? TABLE_NO_SHADOW : 0);
        table_place(card, pile_pose(p, yaw, face_up), order + k * 0.01f, flags, 0);
    }
}

/* After the deal, the viewer can look through their hand at any time, while
 * bots play too; only acting waits for their turn. */
static bool hand_cursor_shown(void)
{
    return viewer < match.humans && !handoff && !initial_deal && !match.finished && title != CARD_21 &&
           title != CARD_SOLITAIRE && match.hands[viewer].count &&
           !(title == CARD_CHEAT && card_cheat_pending_win(&match));
}

/* A hand held up in a fan: the viewer's faces the camera, the others' show
 * their backs. */
static void place_hand(unsigned seat)
{
    const CardPile *hand = &match.hands[seat];
    unsigned n = hand->count;
    bool mine = seat == viewer;
    CardPose base;
    float spacing, curve;
    if (look_around) {
        /* laid flat on the table: the viewer's face up, the others face down */
        base = mine ? (CardPose){vec(0, 0.01f, 3.35f), 0, 0, 0, 0, 1.15f}
                    : (CardPose){seat_point(seat, 3.7f, 0.01f), 0, seat_angle(seat), 0, pi, 1};
        spacing = n > 1 ? fminf(mine ? 0.95f : 0.3f, (mine ? 7.6f : 2.4f) / (n - 1)) : 0;
        curve = 0;
    } else if (mine) {
        base = (CardPose){vec(0, 3.0f, 6.45f), 0.9f, 0, 0, 0, 1};
        spacing = n > 1 ? fminf(0.56f, 5.0f / (n - 1)) : 0;
        curve = 0.07f;
    } else {
        base = (CardPose){seat_point(seat, 5.5f, 0.82f), 1.2f, seat_angle(seat), 0, 0, 1};
        spacing = n > 1 ? fminf(0.3f, 2.4f / (n - 1)) : 0;
        curve = 0.16f;
    }
    Vec3 right, up, facing;
    table_axes(&base, &right, &up, &facing);
    float order = table_order(base.pos);
    bool cursor_shown = mine && hand_cursor_shown() && !look_around;
    bool lift_playable = cursor_shown && title == CARD_COLOR && match.turn == viewer && !resolve_turn &&
                         !choose_wild && match.match_color.phase == COLOR_NORMAL && match.match_color.drawn < 0;
    for (unsigned i = 0; i < n; ++i) {
        float x = (i - (n - 1) * 0.5f) * spacing, raise = -x * x * curve * 0.3f;
        unsigned flags = 0;
        if (cursor_shown && i == cursor) { raise += 0.3f; flags |= TABLE_GLOW; }
        /* UNO: the cards that can be played now stand a little proud of the rest */
        if (lift_playable && card_color_legal(&match, i)) raise += 0.22f;
        if (mine && (title == CARD_POKER || title == CARD_CHEAT) && (discards & (UINT64_C(1) << i))) {
            raise += 0.26f;
            flags |= TABLE_MARK;
        }
        CardPose pose = base;
        pose.roll = -x * curve;
        pose.pos = vadd(vadd(base.pos, vmul(right, x)), vadd(vmul(up, raise), vmul(facing, 0.006f * i)));
        /* The highlighted card comes to the front of the fan, so it can be read. */
        float front = flags & TABLE_GLOW ? 0.5f : 0;
        table_place(hand->cards[i], pose, order + (mine ? 0.01f : -0.01f) * i + front, flags,
                    i * match.seats + relative_seat(seat));
    }
}

/* Go Fish books: sets of four laid face up in front of whoever made them. */

static void place_books(bool located[])
{
    bool present[13] = {false};
    const CardPile *piles[CARD_SEATS + 1];
    unsigned count = 0;
    piles[count++] = &match.deck;
    for (unsigned i = 0; i < match.seats; ++i) piles[count++] = &match.hands[i];
    for (unsigned p = 0; p < count; ++p)
        for (unsigned k = 0; k < piles[p]->count; ++k) present[card_rank(piles[p]->cards[k]) - 1] = true;
    unsigned shown[CARD_SEATS] = {0};
    for (unsigned rank = 0; rank < 13; ++rank) {
        if (present[rank]) continue;
        if (book_owner[rank] < 0) {
            for (unsigned s = 0; s < match.seats; ++s)
                if (match.books[s] > books_seen[s]) { book_owner[rank] = (int8_t)s; ++books_seen[s]; break; }
            if (book_owner[rank] < 0) continue;
        }
        unsigned seat = (unsigned)book_owner[rank], index = shown[seat]++;
        bool mine = seat == viewer;
        CardPose base = flat(mine ? vec(-3.1f + 0.75f * index, 0.01f, 3.7f) : seat_point(seat, 3.6f, 0.01f),
                             seat_angle(seat), true);
        Vec3 right, up, facing;
        table_axes(&base, &right, &up, &facing);
        if (!mine) base.pos = vadd(base.pos, vmul(right, (index - 1.5f) * 0.55f));
        for (unsigned suit = 0; suit < 4; ++suit) {
            unsigned card = suit * 13 + rank;
            CardPose pose = base;
            pose.pos = vadd(base.pos, vadd(vmul(right, 0.09f * suit), vec(0, 0.008f * suit, 0)));
            table_place(card, pose, table_order(base.pos) + 0.01f * suit, suit ? TABLE_NO_SHADOW : 0, 0);
            located[card] = true;
        }
    }
}

static void mark_located(const CardPile *pile, bool located[])
{
    for (unsigned k = 0; k < pile->count; ++k) located[pile->cards[k]] = true;
}

static void place_solitaire(void)
{
    const Solitaire *sol = &match.solitaire;
    /* frame the layout: the longest column sets how far the camera pulls back,
     * but never less than a few cards so it does not pump on every move */
    float half_w = 0.5f, half_h = table_card_height() * 0.5f;
    float bottom = sol_tableau_z + 1.6f;
    for (int c = 0; c < SOL_COLUMNS; ++c) {
        int count = sol->piles[SOL_TABLEAU + c].count;
        if (count) bottom = fmaxf(bottom, sol_spot(SOL_TABLEAU + c, count - 1).z);
    }
    float side = sol_column_step * 3 + half_w + 0.08f;
    table_fit_overhead(-side, side, sol_top_z - half_h - 0.08f, bottom + half_h + 0.08f, 4, 25, WIDTH - 4, 238);
    for (int p = 0; p < SOL_PILES; ++p) {
        const CardPile *pile = &sol->piles[p];
        bool tableau = p >= SOL_TABLEAU;
        if (!pile->count) table_slot(sol_spot(p, 0), 0, 1);
        float order = table_order(sol_spot(p, 0));
        unsigned visible_from = tableau ? 0 : pile->count > 3 ? pile->count - 3 : 0;
        for (int i = 0; i < pile->count; ++i) {
            bool face = p != SOL_STOCK && (!tableau || i >= sol->hidden[p - SOL_TABLEAU]);
            unsigned flags = (unsigned)i < visible_from ? TABLE_HIDDEN : 0;
            if (i > 0 && !tableau) flags |= TABLE_NO_SHADOW;
            bool on_cursor = sol_pile == p && (tableau ? sol_index == i : i == pile->count - 1);
            if (on_cursor && !initial_deal) flags |= TABLE_GLOW;
            if (sol_from == p && i >= sol_pick) flags |= TABLE_MARK;
            unsigned slot = 0;
            if (tableau) {
                /* dealt row by row, as at a real table */
                int column = p - SOL_TABLEAU, before = 0;
                for (int row = 0; row < i; ++row) before += 7 - row;
                slot = (unsigned)(before + column - i);
            }
            Vec3 spot = sol_spot(p, i);
            if (on_cursor && sol_from < 0 && !initial_deal) spot.y += 0.08f;
            table_place(pile->cards[i], flat(spot, 0, face), order + 0.01f * i, flags, slot);
        }
    }
}

static void place_cards(void)
{
    table_begin();
    if (title == CARD_SOLITAIRE) { place_solitaire(); return; }
    if (look_around) table_fit_overhead(-4.7f, 4.7f, -3.4f, 4.25f, 4, 24, WIDTH - 4, 238);
    bool located[TABLE_MAX_CARDS] = {false};
    unsigned deck_cards = title == CARD_COLOR ? COLOR_DECK : CARD_DECK;
    for (unsigned i = 0; i < match.seats; ++i) {
        place_hand(i);
        mark_located(&match.hands[i], located);
    }
    if (match.deck.count) place_pile(&match.deck, deck_spot, false, false, 6);
    else if (title != CARD_CHEAT) table_slot(deck_spot, 0, pile_size);
    mark_located(&match.deck, located);
    if (title == CARD_COLOR || title == CARD_CHEAT) {
        place_pile(&match.discard, pile_spot, title == CARD_COLOR, true, 7);
        if (!match.discard.count) table_slot(pile_spot, 0, pile_size);
        mark_located(&match.discard, located);
    }
    if (title == CARD_21) {
        /* The dealer's hand is across the table, where a flat card shows
         * barely half its height on the PSP's screen: larger, and propped
         * up towards the player like cards on a stand. Many cards overlap. */
        const CardPile *dealer = &match.dealer;
        const float size = 1.8f, tilt = 0.55f, lift = 0.5f * size * table_card_height() * sinf(tilt);
        float spacing = dealer->count > 1 ? fminf(size * 1.08f, 7.2f / (dealer->count - 1)) : 0;
        for (unsigned i = 0; i < dealer->count; ++i) {
            Vec3 p = vec((i - (dealer->count - 1) * 0.5f) * spacing, 0.012f + lift, dealer_z);
            CardPose pose = flat(p, 0, i == 0 || match.finished);
            pose.tilt = tilt;
            pose.size = size;
            table_place(dealer->cards[i], pose, table_order(p) + i * 0.01f, 0, 0);
        }
        mark_located(dealer, located);
    }
    if (title == CARD_FISH) place_books(located);
    /* anything else is out of play: exchanged poker cards and the like */
    CardPile muck = {.count = 0};
    for (unsigned card = 0; card < deck_cards; ++card)
        if (!located[card] && !(title == CARD_COLOR && color_kind(card) == COLOR_SHIFT))
            muck.cards[muck.count++] = (uint8_t)card;
    place_pile(&muck, muck_spot, false, true, 6);
}

/* ---- 2D labels over the table ---- */

static void pill(int x, int y, Color color, const char *text)
{
    if (!text || !*text) return;
    /* a dark, softly rounded tag: the corner pixels are left out */
    int w = label_width(1, text) + 16, left = x - w / 2, top = y - 4;
    Color shade = RGB(8, 7, 6);
    half_tint_rect(left + 1, top, w - 2, 1, shade);
    half_tint_rect(left, top + 1, w, 14, shade);
    half_tint_rect(left + 1, top + 15, w - 2, 1, shade);
    half_tint_rect(left + 1, top + 1, w - 2, 14, shade); /* twice: solid enough to read over cards */
    rect(left + 3, top + 15, w - 6, 1, color); /* a thin underline in the text colour */
    ui_center(x, y, 1, color, text);
}

static void seat_label(unsigned seat, const char *detail, Color color)
{
    float x, y;
    if (!table_project(seat_point(seat, 5.5f, 1.7f), &x, &y)) return;
    char name[18];
    seat_name(seat, name);
    pill((int)x, (int)y - (detail ? 30 : 16), color, name);
    if (detail) pill((int)x, (int)y - 15, mint, detail);
}

static void spot_label(Vec3 spot, int dy, Color color, const char *text)
{
    float x, y;
    if (table_project(spot, &x, &y)) pill((int)x, (int)y + dy, color, text);
}

static void draw_table(void)
{
    if (!gathering) place_cards();
    gpu_begin();
    table_draw();
    half_tint_rect(0, 0, WIDTH, 22, RGB(10, 8, 6));
    label(10, 5, 1, ivory, titles[title]);
    if (title != CARD_SOLITAIRE) {
        const char *action = look_around ? "Your seat" : "Table view";
        int w = button_width(BUTTON_L) + 5 + label_width(1, action);
        prompt(WIDTH - 10 - w, 3, BUTTON_L, look_around ? gold : UI_MUTED, action);
    }
}

static void draw_solitaire(void)
{
    if (match.humans == 2) {
        char text[18];
        seat_name(match.turn, text);
        label(WIDTH - 10 - label_width(1, text), 5, 1, gold, text);
    }
    ui_center(WIDTH/2, 5, 1, ivory, notice);
    half_tint_rect(0, 240, WIDTH, HEIGHT - 240, RGB(10, 8, 6));
    control_guide(245, (const ControlHint[]){
        {BUTTON_DPAD,"Browse"}, {BUTTON_CONFIRM,"Select"}, {BUTTON_SQUARE,"To suit pile"},
        {BUTTON_BACK,"Cancel"}, {BUTTON_START,"Pause"}
    }, 5);
}

static void draw_turn(void)
{
    unsigned seat = resolve_turn ? flight.seat : match.turn;
    bool human = seat < match.humans && seat == viewer;
    char name[18], text[44];
    for (unsigned i = 0; i < match.seats; ++i) {
        if (i == viewer) continue;
        const char *detail = NULL;
        if (title == CARD_FISH) { snprintf(text,sizeof(text),"%u sets",match.books[i]); detail = text; }
        else if (title == CARD_COLOR || title == CARD_CHEAT) {
            snprintf(text,sizeof(text),"%u left",match.hands[i].count);
            detail = text;
        }
        bool active = i == seat && !match.finished;
        seat_label(i, detail, active || (title == CARD_FISH && target == i && human) ? gold : ivory);
    }
    if (match.deck.count) {
        snprintf(text, sizeof(text), "%u", match.deck.count);
        spot_label(vec(deck_spot.x - 1.15f, 0, deck_spot.z), -4, mint, text);
    }
    if (title == CARD_21) {
        /* what the dealer shows: the face-up card until the reveal, then the total */
        const CardPile *dealer = &match.dealer;
        int total = card_21_total(&match.dealer);
        if (!dealer->count) snprintf(text, sizeof(text), "Dealer");
        else if (match.finished) snprintf(text, sizeof(text), "Dealer %d%s", total, total > 21 ? "  Bust" : "");
        else {
            /* the card's value too, where it isn't printed on it: A, J, Q, K */
            int rank = card_rank(dealer->cards[0]);
            if (rank == 1) snprintf(text, sizeof(text), "Dealer shows A  (11)");
            else if (rank > 10) snprintf(text, sizeof(text), "Dealer shows %s  (10)", ranks[rank - 1]);
            else snprintf(text, sizeof(text), "Dealer shows %d", rank);
        }
        spot_label(vec(0, 0, dealer_z + 0.9f), 6, match.finished ? gold : mint, text);
    }
    if (title == CARD_COLOR) {
        snprintf(text,sizeof(text),"%s  %s",color_names[match.color], match.direction > 0 ? ">" : "<");
        spot_label(vec(pile_spot.x + 1.9f, 0, pile_spot.z), 0, suit_colors[match.color], text);
    } else if (title == CARD_CHEAT) {
        if (match.last_count) {
            seat_name(match.last_seat,name);
            snprintf(text,sizeof(text),"%s: %u x %s",name,match.last_count,ranks[match.last_rank-1]);
            spot_label(vec(pile_spot.x, 0, pile_spot.z - 1.4f), 0, mint, text);
        }
        /* the rank due now, always in view, and how many of it the viewer holds */
        if (!match.finished) {
            snprintf(text,sizeof(text),"Now: %s",ranks[match.claim_rank-1]);
            spot_label(vec(pile_spot.x + 2.1f, 0, pile_spot.z), -6, gold, text);
            unsigned held = 0;
            const CardPile *mine = &match.hands[viewer];
            for (unsigned i = 0; i < mine->count; ++i) held += card_rank(mine->cards[i]) == (int)match.claim_rank;
            snprintf(text,sizeof(text),"You hold %u",held);
            spot_label(vec(pile_spot.x + 2.1f, 0, pile_spot.z), 11, held ? mint : ivory, text);
        }
    }

    /* what the viewer's hand amounts to */
    const CardPile *hand = &match.hands[viewer];
    text[0] = 0;
    if (title == CARD_21) {
        snprintf(text, sizeof(text), "Total %d", card_21_total(hand));
    } else if (!human) {
    } else if (title == CARD_FISH) {
        if (hand->count) {
            seat_name(target,name);
            unsigned index = cursor < hand->count ? cursor : (unsigned)hand->count - 1;
            snprintf(text,sizeof(text),"Ask %s for %s   |   %u sets",
                     name,ranks[card_rank(hand->cards[index])-1],match.books[seat]);
        }
    } else if (title == CARD_COLOR) {
        if (hand->count) {
            const ColorState *state = &match.match_color;
            unsigned index = cursor < hand->count ? cursor : (unsigned)hand->count - 1;
            unsigned card = hand->cards[index];
            int kind = color_kind(card);
            if (state->phase == COLOR_DRAW_FOUR)
                snprintf(text,sizeof(text),"Wild draw four: accept or challenge");
            else if (state->phase == COLOR_START_WILD || choose_wild)
                snprintf(text,sizeof(text),"%s: %s",
                         state->phase == COLOR_START_WILD ? "Starting color" : card_actions[kind-COLOR_SKIP],
                         color_names[wild_color]);
            else if (kind >= COLOR_WILD)
                snprintf(text,sizeof(text),"%s",card_actions[kind-COLOR_SKIP]);
            else if (kind >= COLOR_SKIP)
                snprintf(text,sizeof(text),"%s %s",color_names[color_suit(card)],card_actions[kind-COLOR_SKIP]);
            else
                snprintf(text,sizeof(text),"%s %d",color_names[color_suit(card)],kind);
        }
    } else if (title == CARD_CHEAT) {
        if (card_cheat_pending_win(&match)) snprintf(text,sizeof(text),"Final claim. Accept or challenge.");
        else snprintf(text,sizeof(text),"Claim %s   |   %d / 4 marked",ranks[match.claim_rank-1],
                      __builtin_popcountll(discards));
    } else {
        snprintf(text, sizeof(text), "%s   |   %d / 3 selected",
                 poker_hands[card_poker_value(hand) >> 20], __builtin_popcountll(discards));
    }
    Color info = ivory;
    if (title == CARD_COLOR && human && hand->count) {
        unsigned index = cursor < hand->count ? cursor : (unsigned)hand->count - 1;
        info = card_color_legal(&match,index) || choose_wild ? gold : mint;
    }
    pill(WIDTH/2, 28, info, text);
    /* status sits in the top bar, clear of the (now larger) hand */
    ui_center(WIDTH/2, 5, 1, mint, human || resolve_turn ? notice : "Bot thinking");

    half_tint_rect(0, 240, WIDTH, HEIGHT - 240, RGB(10, 8, 6));
    if (look_around) {
        control_guide(245,(const ControlHint[]){{BUTTON_L,"Back to your seat"},{BUTTON_START,"Pause"}},2);
        return;
    }
    if (resolve_turn || initial_deal || !human) {
        control_guide(245,(const ControlHint[]){{BUTTON_START,"Pause"}},1);
        return;
    }
    if (title == CARD_21)
        control_guide(245, (const ControlHint[]){{BUTTON_CONFIRM,"Hit"}, {BUTTON_SQUARE,"Stand"},
                      {BUTTON_START,"Pause"}}, 3);
    else if (title == CARD_FISH)
        control_guide(245, (const ControlHint[]){{BUTTON_DPAD_HORIZONTAL,"Card"},
                      {BUTTON_DPAD_VERTICAL,"Seat"}, {BUTTON_CONFIRM,"Ask"}, {BUTTON_START,"Pause"}}, 4);
    else if (title == CARD_COLOR) {
        const ColorState *state = &match.match_color;
        if (choose_wild)
            control_guide(245,(const ControlHint[]){{BUTTON_DPAD_VERTICAL,"Color"},
                          {BUTTON_CONFIRM,"Play"}, {BUTTON_BACK,"Cancel"}},3);
        else if (state->phase == COLOR_DRAW_FOUR)
            control_guide(245,(const ControlHint[]){{BUTTON_CONFIRM,"Take four"},
                          {BUTTON_TRIANGLE,"Challenge"}, {BUTTON_START,"Pause"}, {BUTTON_BACK,"Catch"}},
                          card_color_can_catch(&match) ? 4 : 3);
        else if (state->phase == COLOR_START_WILD)
            control_guide(245,(const ControlHint[]){{BUTTON_DPAD_VERTICAL,"Color"},
                          {BUTTON_CONFIRM,"Confirm"}, {BUTTON_START,"Pause"}},3);
        else if (state->drawn >= 0)
            control_guide(245,(const ControlHint[]){{BUTTON_CONFIRM,"Play drawn card"},
                          {BUTTON_SQUARE,"Keep it"}, {BUTTON_START,"Pause"}},3);
        else if (card_color_can_catch(&match))
            control_guide(245,(const ControlHint[]){{BUTTON_DPAD_HORIZONTAL,"Card"},
                          {BUTTON_CONFIRM,"Play"}, {BUTTON_SQUARE,"Draw"},
                          {BUTTON_BACK,"Catch"}, {BUTTON_START,"Pause"}},5);
        else
            control_guide(245,(const ControlHint[]){{BUTTON_DPAD_HORIZONTAL,"Card"},
                          {BUTTON_CONFIRM,"Play"}, {BUTTON_SQUARE,"Draw"},
                          {BUTTON_TRIANGLE,"Call UNO"}, {BUTTON_START,"Pause"}},5);
    }
    else if (title == CARD_CHEAT)
        control_guide(245, (const ControlHint[]){{BUTTON_DPAD_HORIZONTAL,"Card"}, {BUTTON_CONFIRM,"Mark"},
                      {BUTTON_SQUARE,card_cheat_pending_win(&match) ? "Accept" : "Claim"},
                      {BUTTON_TRIANGLE,"Challenge"}, {BUTTON_START,"Pause"}}, 5);
    else
        control_guide(245, (const ControlHint[]){{BUTTON_DPAD_HORIZONTAL,"Card"},
                      {BUTTON_CONFIRM,"Mark"}, {BUTTON_SQUARE,"Draw / keep"}, {BUTTON_START,"Pause"}}, 4);
}

static void draw_results(MenuAction focus)
{
    draw_table();
    if (celebrate_card_pending()) return; /* the win or loss card first */
    /* Dim the table only lightly and sit the panel low, so the final cards
     * (the dealer's hand, the last play) stay in view above it. */
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(4, 6, 9));
    unsigned rows = title == CARD_SOLITAIRE ? 0 : match.seats;
    int height = 57 + (int)rows * 18 + 52, top = 236 - height, dy = top - 21;
    ui_panel(53, top, 374, height);
    rect(55, top, 370, 2, UI_ACCENT);
    ui_center(240, 34 + dy, 2, ivory, title == CARD_SOLITAIRE ? "Solitaire complete" :
              match_winners ? "Match complete" : "Round complete");
    if (title == CARD_21) {
        char dealer[36];
        int total = card_21_total(&match.dealer);
        snprintf(dealer, sizeof(dealer), "Dealer %d%s", total, total > 21 ? "  Bust" : "");
        ui_center(240, 63 + dy, 1, gold, dealer);
    }
    for (unsigned i = 0; title != CARD_SOLITAIRE && i < match.seats; ++i) {
        char name[18], detail[38];
        seat_name(i, name);
        bool won = (match_winners ? match_winners : match.winners) & (1u << i);
        if (title == CARD_FISH) snprintf(detail, sizeof(detail), "%u sets%s", match.books[i], won ? "  Win" : "");
        else if (title == CARD_POKER) snprintf(detail, sizeof(detail), "%s%s",
                 poker_hands[card_poker_value(&match.hands[i]) >> 20], won ? "  Win" : "");
        else if (title == CARD_COLOR)
            snprintf(detail,sizeof(detail),"%u / 500%s",color_scores[i],won ? "  Win" : "");
        else if (title == CARD_CHEAT)
            snprintf(detail,sizeof(detail),"%u left%s",match.hands[i].count,won ? "  Win" : "");
        else {
            int total = card_21_total(&match.hands[i]), dealer = card_21_total(&match.dealer);
            snprintf(detail, sizeof(detail), "%d  %s", total, total > 21 ? "Bust" :
                     won ? "Win" : total == dealer ? "Tie" : "Loss");
        }
        int y = 78 + dy + (int)i*18;
        if (won) half_tint_rect(74, y - 4, 332, 16, RGB(120, 96, 40));
        label(86,y,1,ivory,name);
        if (title == CARD_POKER) {
            for (unsigned n = 0; n < 5; ++n) {
                unsigned card = match.hands[i].cards[n];
                int suit = card_suit(card), x = 139 + 23*n;
                Color color = suit == 1 || suit == 2 ? red_ink : ink;
                rect(x, y - 2, 21, 13, ivory);
                label(x + 1, y, 1, color, ranks[card_rank(card) - 1]);
                suit_icon(x + 15, y + 4, suit, color);
            }
        }
        label(403-label_width(1,detail),y,1,won ? gold : mint,detail);
    }
    int buttons = 78 + dy + (int)rows * 18 + 10;
    ui_action(91, buttons, 139, 30, match_winners ? "New match" : "Next round", BUTTON_CONFIRM, focus == MENU_PRIMARY);
    ui_action(249, buttons, 139, 30, "Title", BUTTON_BACK, focus == MENU_PICKER);
    control_guide(246, (const ControlHint[]){
        {BUTTON_DPAD_HORIZONTAL, "Choose"}, {BUTTON_CONFIRM, "Select"}
    }, 2);
}

static void draw_challenge(void)
{
    static const char *const marks[] = {"0","1","2","3","4","5","6","7","8","9","S","R","+2","Sh","W","+4"};
    const CardPile *hand = &match.hands[match.match_color.offender];
    gpu_begin();
    rect(0,0,WIDTH,HEIGHT,UI_BG);
    ui_panel(40,28,400,207);
    ui_center(240,38,2,ivory,"Challenge");
    ui_center(240,66,1,mint,match.match_color.illegal ? "Matching color found" : "No matching color");
    /* A catch may have added cards after the contested play. */
    for (unsigned i = 0; i < match.match_color.evidence_count; ++i) {
        unsigned card = hand->cards[i];
        int suit = color_suit(card);
        ui_center(60 + 30*(i%13),84 + 13*(i/13),1,suit < 0 ? ivory : suit_colors[suit],
                  marks[color_kind(card)]);
    }
    ui_action(165,205,150,24,"Resolve",BUTTON_CONFIRM,true);
}

static void draw_view(MenuAction focus)
{
    if (handoff) {
        char name[18], heading[32];
        seat_name(match.turn, name);
        snprintf(heading, sizeof(heading), "%s's turn", name);
        gpu_begin();
        rect(0,0,WIDTH,HEIGHT,UI_BG);
        ui_panel(42,34,396,204);
        ui_center(240,55,1,mint,titles[title]);
        ui_center(240,93,2,ivory,heading);
        ui_center(240,131,1,mint,"Pass the PSP before you continue");
        ui_action(169,169,142,29,"Continue",BUTTON_CONFIRM,true);
        return;
    }
    if (call_frames) {
        /* Over the table, with a bar showing how long is left to call. */
        draw_table();
        half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(4, 6, 9));
        ui_panel(90, 56, 300, 160);
        ui_center(240, 70, 2, ivory, "One card left!");
        ui_center(240, 92, 1, mint, "Call it before time runs out");
        rect(110, 108, 260, 4, UI_BORDER);
        rect(110, 108, 260 * call_frames / CALL_FRAMES, 4, call_frames < CALL_FRAMES / 3 ? red_ink : gold);
        ui_action(110, 124, 260, 32, "Call UNO", BUTTON_TRIANGLE, !call_skip_focus);
        ui_action(110, 164, 260, 32, "Don't call", BUTTON_BACK, call_skip_focus);
        control_guide(246, (const ControlHint[]){
            {BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_CONFIRM, "Select"}
        }, 2);
        return;
    }
    if (reveal_challenge) { draw_challenge(); return; }
    if (gathering) { draw_table(); return; }
    if (match.finished && !resolve_turn) { draw_results(focus); return; }
    PERF_PLAY_DRAW();
    draw_table();
    if (title == CARD_SOLITAIRE) draw_solitaire();
    else draw_turn();
}

static void draw(MenuAction focus)
{
    draw_view(focus);
    if (paused) ui_game_menu(titles[title], "Paused", NULL, true, false, focus);
}

static bool pause_open(void) { return paused; }
static bool ended(void) { return match.finished && !resolve_turn; }

const Game card_game = {"Card games", "Six card games", start, step, draw, pause_open, ended, NULL};
