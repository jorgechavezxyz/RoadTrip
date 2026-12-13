#include "locale.h"
#include "celebrate.h"
#include "achievements.h"
#include "cards.h"
#include "audio.h"
#include <pspctrl.h>
#ifdef __3DS__
#include "platform_3ds.h"
#endif
#include <stdio.h>
#include <math.h>

#include "card_table.h"
#include "sol_run.h"
#include "savestate.h"
#include <string.h>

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
/* Solitaire flourishes: held cards float over the cursor (hover is where
 * they are, eased each frame), shake when a drop is refused, and once every
 * card is face up with the stock gone the rest go home by themselves. A win
 * throws the cards into a turning wheel; cards reaching home give off sparks. */
static Vec3 sol_hover;
static bool sol_hovering, sol_auto;
static unsigned sol_shake, sol_auto_wait, sol_frame, sol_victory;
typedef struct { float x, y, vx, vy; uint8_t life, max, kind; Color color; } Spark;
enum { SPARKS = 72, BURSTS = 6 };
static Spark sparks[SPARKS];
typedef struct { Vec3 at; unsigned delay; int suit; bool live; } Burst;
static Burst bursts[BURSTS];
static bool paused, handoff;
static uint32_t seed;
static const char *notice;
static char fish_notice[40];
/* Solitaire Ladder (sol_run.h): the run, a line about the last thing that
 * scored, and whether an empty cash-in has been asked for once already. */
static uint8_t sol_mode; /* SolMode */
static Ladder ladder;
static char ladder_pop[40];
static unsigned ladder_pop_t;
static bool cash_confirm;
static bool ladder_on(void) { return sol_mode == SOL_MODE_LADDER && title == CARD_SOLITAIRE; }
static bool sol_timed(void) { return sol_mode == SOL_MODE_BLITZ && title == CARD_SOLITAIRE; }

/* ---- Solitaire's helpers: undo, hints, the clock, combos ----
 * Undo keeps the last UNDO_MAX layouts in a ring. A hint picks a useful
 * move, puts the cursor on it and lights its source and destination.
 * Cards sent home close together build a combo; a card turned face up
 * flashes. Blitz gives three minutes and scores what got done. */
enum { UNDO_MAX = 40, BLITZ_FRAMES = 180 * 60, HINT_FRAMES = 150, COMBO_FRAMES = 150, FLASHES = 4 };
typedef struct { Solitaire sol; uint16_t moves; } SolUndo;
static SolUndo undo_ring[UNDO_MAX];
static uint8_t undo_count, undo_next;
static uint16_t sol_moves, hint_t, combo_t, combo_pop_t;
static uint32_t sol_time; /* frames played this deal */
static uint32_t sol_deal_day; /* calendar date that seeded a Daily Deal */
static int8_t hint_from = -1, hint_to = -1, hint_index;
static uint8_t combo;
typedef struct { Vec3 at; uint8_t t; } Flash;
static Flash flashes[FLASHES];
static bool stuck_said, stats_recorded, redeal_asked;

/* Lifetime records, in solitaire.dat: Classic, Draw Three, Daily Deal, Blitz. */
typedef struct {
    uint32_t magic;
    uint16_t played[4], won[4], best_moves[4];
    uint32_t best_time[4]; /* seconds; 0 none yet */
    uint32_t best_blitz, daily_day, daily_time;
    uint16_t daily_moves, pad;
} SolStats;
#define SOL_STATS_MAGIC 0x534f4c31u /* "SOL1" */
static SolStats sol_stats;
static bool sol_stats_loaded;

static int stat_slot(void)
{
    switch (sol_mode) {
    case SOL_MODE_CLASSIC: return 0;
    case SOL_MODE_DRAW3: return 1;
    case SOL_MODE_DAILY: return 2;
    case SOL_MODE_BLITZ: return 3;
    default: return -1;
    }
}

static bool read_sol_stats(const char *path, SolStats *stats, bool *damaged)
{
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    SolStats got;
    bool ok = fread(&got, sizeof(got), 1, file) == 1 && got.magic == SOL_STATS_MAGIC;
    if (damaged) *damaged = !ok && !ferror(file);
    if (ok && stats) *stats = got;
    fclose(file);
    return ok;
}

static void sol_stats_load(void)
{
    if (sol_stats_loaded) return;
    sol_stats_loaded = true;
    if (!read_sol_stats("solitaire.dat", &sol_stats, NULL))
        read_sol_stats("solitaire.bak", &sol_stats, NULL);
    sol_stats.magic = SOL_STATS_MAGIC;
}

static void sol_stats_save(void)
{
    bool damaged = false;
    read_sol_stats("solitaire.dat", NULL, &damaged);
    save_write_record("solitaire.dat", "solitaire.tmp", "solitaire.bak", &sol_stats, sizeof(sol_stats), !damaged);
}

/* Today as YYYYMMDD, or 0 if the clock can't be read. */
static uint32_t sol_today(void)
{
    uint16_t year;
    uint8_t month, day, hour, minute;
    if (!save_clock(&year, &month, &day, &hour, &minute)) return 0;
    return year * 10000u + month * 100u + day;
}

static unsigned sol_home_count(void)
{
    unsigned home = 0;
    for (int i = 0; i < 4; ++i) home += match.solitaire.piles[SOL_FOUNDATION + i].count;
    return home;
}

/* Blitz: 10 a card home, 5 a hidden card turned up (21 start hidden). */
static unsigned blitz_score(void)
{
    unsigned hidden = 0;
    for (int c = 0; c < 7; ++c) hidden += match.solitaire.hidden[c];
    return sol_home_count() * 10 + (21 - hidden) * 5;
}

static void clock_text(char *out, size_t size, uint32_t seconds)
{
    snprintf(out, size, "%lu:%02lu", (unsigned long)(seconds / 60), (unsigned long)(seconds % 60));
}
enum { LADDER_PANEL_X = 362 }; /* the run's panel; the cards fit left of it */
/* Go Fish: which seat made the book of each rank, and how many books each seat has been given. */
static int8_t book_owner[13];
static unsigned books_seen[CARD_SEATS];

const char *card_title_name(CardTitle game) { return titles[game]; }

void card_select_sol_mode(SolMode mode) { sol_mode = (uint8_t)(mode < SOL_MODE_COUNT ? mode : SOL_MODE_CLASSIC); }
CardTitle card_current_title(void) { return title; }
SolMode card_current_sol_mode(void) { return (SolMode)sol_mode; }

const char *card_sol_mode_name(SolMode mode)
{
    static const char *const names[SOL_MODE_COUNT] = {"Classic", "Ladder run", "Draw Three", "Daily Deal", "Blitz"};
    return names[mode < SOL_MODE_COUNT ? mode : 0];
}

const char *card_sol_mode_about(SolMode mode)
{
    switch (mode) {
    case SOL_MODE_DRAW3: return "The stock turns up three cards at a time; only the top one plays. Harder, and more to plan.";
    case SOL_MODE_DAILY: return "One deal a day, the same all day long. Beat your best time and moves on it.";
    case SOL_MODE_BLITZ: return "Three minutes on the clock. 10 points a card home, 5 a card turned up, and a bonus for time left.";
    case SOL_MODE_LADDER: return "";
    default: return "Draw one card at a time. " TRIANGLE_NAME " undoes, R gives a hint.";
    }
}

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

static void new_round(bool next, bool record_play)
{
    sol_deal_day = 0;
    seed = seed * 1664525u + 1013904223u;
    if (next && title == CARD_COLOR && !match_winners) card_color_next_round(&match,seed);
    else if (title == CARD_SOLITAIRE && sol_mode == SOL_MODE_DAILY) {
        sol_deal_day = sol_today();
        card_round_start(&match, title, humans, bots, (sol_deal_day ? sol_deal_day : 1) * 2654435761u ^ 0x7f4a7c15u);
    } else card_round_start(&match,title,ladder_on() || sol_timed() ? 1 : humans,bots,seed);
    undo_count = undo_next = 0;
    sol_moves = hint_t = combo_t = combo_pop_t = 0;
    sol_time = 0;
    hint_from = hint_to = -1;
    combo = 0;
    memset(flashes, 0, sizeof(flashes));
    stuck_said = stats_recorded = false;
    if (record_play && title == CARD_SOLITAIRE && stat_slot() >= 0) {
        sol_stats_load();
        if (sol_stats.played[stat_slot()] < UINT16_MAX) ++sol_stats.played[stat_slot()];
        sol_stats_save();
    }
    /* a new run, unless this deal is the next one of a run going on */
    if (ladder_on() && (!next || ladder.phase == LADDER_LOST || ladder.phase == LADDER_WON))
        ladder_begin(&ladder, seed ^ 0x5bd1e995u);
    ladder_pop_t = 0;
    cash_confirm = false;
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
    sol_hovering = sol_auto = false;
    sol_shake = sol_auto_wait = sol_victory = 0;
    for (unsigned i = 0; i < SPARKS; ++i) sparks[i].life = 0;
    for (unsigned i = 0; i < BURSTS; ++i) bursts[i].live = false;
    notice = "";
    for (unsigned i = 0; i < 13; ++i) book_owner[i] = -1;
    for (unsigned i = 0; i < CARD_SEATS; ++i) books_seen[i] = 0;
    gathering = false;
    celebrate_stop();
    reset_table();
    audio_music(title == CARD_SOLITAIRE ? MUSIC_SOLITAIRE : title == CARD_FISH ? MUSIC_FISH :
                title == CARD_COLOR ? MUSIC_PARTY : title == CARD_CHEAT ? MUSIC_SNEAK : MUSIC_CASINO);
    /* the table shuffles the deck, with its own sound, before it deals */
}

static void start(uint32_t random_seed, Difficulty difficulty)
{
    (void)difficulty;
    seed = random_seed;
    new_round(false, true);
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

enum { SOL_COLUMNS = 7 };
static Vec3 sol_spot(int pile, int index);

/* Sparks where a card lands home, once it has had time to fly there. */
static void sol_burst(int pile)
{
    const CardPile *home = &match.solitaire.piles[pile];
    for (unsigned i = 0; i < BURSTS; ++i)
        if (!bursts[i].live) {
            bursts[i] = (Burst){sol_spot(pile, home->count ? home->count - 1 : 0),
                                arcade_options.fast_cards ? 10 : 20, pile - SOL_FOUNDATION, true};
            return;
        }
}

static void ladder_cash(bool all_home);

static void sol_won_check(void)
{
    Solitaire *sol = &match.solitaire;
    if (!solitaire_won(sol)) return;
    if (ladder_on()) {
        sol_auto = false;
        ladder_cash(true); /* the last tally, with the sweep bonus */
        return;
    }
    match.finished = true;
    match.winners = (1u << match.humans) - 1;
    sol_auto = false;
    sol_victory = 0;
    achievement_card_won(CARD_SOLITAIRE);
    int slot = stat_slot();
    uint32_t seconds = sol_time / 60;
    if (slot >= 0 && !stats_recorded) {
        stats_recorded = true;
        sol_stats_load();
        if (slot == 3) {
            unsigned score = blitz_score() + (BLITZ_FRAMES - (sol_time < BLITZ_FRAMES ? sol_time : BLITZ_FRAMES)) / 60 * 5;
            if (score > sol_stats.best_blitz) sol_stats.best_blitz = score;
        } else {
            if (!sol_stats.best_time[slot] || seconds < sol_stats.best_time[slot]) sol_stats.best_time[slot] = seconds ? seconds : 1;
            if (!sol_stats.best_moves[slot] || sol_moves < sol_stats.best_moves[slot]) sol_stats.best_moves[slot] = sol_moves;
        }
        if (sol_stats.won[slot] < UINT16_MAX) ++sol_stats.won[slot];
        if (slot == 2 && sol_deal_day && sol_deal_day == sol_today()) {
            if (sol_stats.daily_day != sol_deal_day) {
                sol_stats.daily_day = sol_deal_day;
                sol_stats.daily_time = 0;
                sol_stats.daily_moves = 0;
            }
            if (!sol_stats.daily_time || seconds < sol_stats.daily_time) sol_stats.daily_time = seconds ? seconds : 1;
            if (!sol_stats.daily_moves || sol_moves < sol_stats.daily_moves) sol_stats.daily_moves = sol_moves;
        }
        sol_stats_save();
    }
    char line[40], clock[12];
    clock_text(clock, sizeof(clock), seconds);
    if (slot == 3) snprintf(line, sizeof(line), "Cleared with %lu s to spare", (unsigned long)((BLITZ_FRAMES - sol_time) / 60));
    else snprintf(line, sizeof(line), "%s and %u moves", clock, sol_moves);
    static char won_line[40];
    snprintf(won_line, sizeof(won_line), "%s", line);
    celebrate_start("You win!", won_line, 30);
    audio_play(SFX_CASCADE);
}

/* Blitz: the clock ran out before every card got home. */
static void blitz_over(void)
{
    match.finished = true;
    match.winners = 1;
    sol_auto = false;
    sol_from = -1;
    unsigned score = blitz_score();
    if (!stats_recorded) {
        stats_recorded = true;
        sol_stats_load();
        bool best = score > sol_stats.best_blitz;
        if (best) sol_stats.best_blitz = score;
        sol_stats_save();
        static char line[40];
        snprintf(line, sizeof(line), "%u points%s", score, best ? ": a new best" : "");
        celebrate_start("Time's up!", line, 20);
    }
    audio_play(SFX_BOARD_WIN);
}

/* ---- Solitaire Ladder ---- */

static void ladder_say(LadderGain gain)
{
    if (!gain.pips && !gain.heat) return;
    if (gain.pips && gain.heat) snprintf(ladder_pop, sizeof(ladder_pop), "+%u pips  +%u heat", gain.pips, gain.heat);
    else if (gain.pips) snprintf(ladder_pop, sizeof(ladder_pop), "+%u pips", gain.pips);
    else snprintf(ladder_pop, sizeof(ladder_pop), "+%u heat", gain.heat);
    ladder_pop_t = 70;
}

static LadderGain gain_add(LadderGain a, LadderGain b) { return (LadderGain){(uint16_t)(a.pips + b.pips), (uint16_t)(a.heat + b.heat)}; }

/* What a move just made is worth, from the layout before it. */
typedef struct { uint8_t counts[SOL_PILES], hidden[7]; } SolSnapshot;

static SolSnapshot sol_snapshot(void)
{
    SolSnapshot shot;
    for (int p = 0; p < SOL_PILES; ++p) shot.counts[p] = match.solitaire.piles[p].count;
    memcpy(shot.hidden, match.solitaire.hidden, sizeof(shot.hidden));
    return shot;
}

static void ladder_score_move(const SolSnapshot *before, int home_card)
{
    if (!ladder_on() || ladder.phase != LADDER_PLAY) return;
    const Solitaire *sol = &match.solitaire;
    LadderGain gain = {0, 0};
    if (home_card >= 0) gain = gain_add(gain, ladder_card_home(&ladder, (unsigned)home_card));
    for (int c = 0; c < 7; ++c) {
        int pile = SOL_TABLEAU + c;
        unsigned flipped = before->hidden[c] > sol->hidden[c] ? before->hidden[c] - sol->hidden[c] : 0;
        for (unsigned i = 0; i < flipped; ++i) gain = gain_add(gain, ladder_flip(&ladder));
        /* cards moved off this column together to turn the one beneath */
        if (flipped && before->counts[pile] > sol->piles[pile].count)
            gain = gain_add(gain, ladder_group_move(&ladder, before->counts[pile] - sol->piles[pile].count));
        if (before->counts[pile] && !sol->piles[pile].count)
            gain = gain_add(gain, ladder_column_cleared(&ladder, (unsigned)c));
    }
    ladder_say(gain);
}

/* Bank the tally (Triangle, turning the stock over, or a sweep). */
static void ladder_cash(bool all_home)
{
    if (!ladder_on() || ladder.phase != LADDER_PLAY) return;
    uint32_t banked = ladder_cash_in(&ladder, all_home);
    snprintf(ladder_pop, sizeof(ladder_pop), "Cashed in %lu", (unsigned long)banked);
    ladder_pop_t = 110;
    cash_confirm = false;
    sol_from = -1;
    notice = "";
    audio_play(SFX_CHIPS);
    if (ladder.phase == LADDER_CLEARED) {
        audio_play_after(SFX_BOARD_WIN, 250);
    } else if (ladder.phase == LADDER_LOST) {
        match.finished = true;
        match.winners = 0;
        sol_auto = false;
        celebrate_lose("Run over", "Short of the target", 10);
    } else if (ladder_last_pass(&ladder)) {
        notice = "Last pass: cash in with " TRIANGLE_NAME " when you are done";
    }
}

/* Would moving the held cards onto pile `to` be allowed? */
static bool sol_can_drop(int to)
{
    if (sol_from < 0) return false;
    return solitaire_can_move(&match.solitaire, sol_from, sol_pick, to);
}

/* Every card face up and nothing left to draw: the rest is a formality, so
 * the lowest card left goes home every few frames. With every column a run
 * built down in alternate colours, the lowest card is always on top of one. */
static bool sol_auto_step(void)
{
    Solitaire *sol = &match.solitaire;
    if (!sol_auto) {
        if (sol->piles[SOL_STOCK].count || sol->piles[SOL_WASTE].count || solitaire_won(sol)) return false;
        for (int c = 0; c < SOL_COLUMNS; ++c) if (sol->hidden[c]) return false;
        sol_auto = true;
        sol_from = -1;
        sol_auto_wait = 20;
        notice = "Sending every card home";
        audio_play(SFX_CONFIRM);
    }
    if (sol_auto_wait) { --sol_auto_wait; return true; }
    int best = -1, best_rank = 99;
    for (int c = 0; c < SOL_COLUMNS; ++c) {
        const CardPile *pile = &sol->piles[SOL_TABLEAU + c];
        if (pile->count && card_rank(pile->cards[pile->count - 1]) < best_rank) {
            best = SOL_TABLEAU + c;
            best_rank = card_rank(pile->cards[pile->count - 1]);
        }
    }
    if (best < 0) return true;
    const CardPile *pile = &sol->piles[best];
    int home = SOL_FOUNDATION + card_suit(pile->cards[pile->count - 1]);
    SolSnapshot before = sol_snapshot();
    int card = pile->cards[pile->count - 1];
    if (solitaire_move(sol, best, pile->count - 1, home)) {
        ladder_score_move(&before, card);
        sol_pile = home;
        sol_index = 0;
        sound_move(SFX_FOUNDATION);
        sol_burst(home);
        sol_won_check();
    }
    sol_auto_wait = arcade_options.fast_cards ? 4 : 7;
    return true;
}

/* ---- hints ---- */

typedef struct { int from, index, to; } SolMove; /* from < 0: none; from == SOL_STOCK: draw */

static bool foundation_ready(const Solitaire *sol, unsigned card)
{
    return card_rank(card) == sol->piles[SOL_FOUNDATION + card_suit(card)].count + 1;
}

/* A tableau spot for the cards from `index` of pile `from`: a real column
 * first, an empty one only for a king that isn't already at the bottom. */
static int tableau_spot(const Solitaire *sol, int from, int index)
{
    int empty = -1;
    for (int c = 0; c < SOL_COLUMNS; ++c) {
        int to = SOL_TABLEAU + c;
        if (to == from || !solitaire_can_move(sol, from, index, to)) continue;
        if (sol->piles[to].count) return to;
        if (empty < 0 && !(from >= SOL_TABLEAU && index == 0)) empty = to;
    }
    return empty;
}

static SolMove sol_find_hint(void)
{
    const Solitaire *sol = &match.solitaire;
    /* 1. anything that can go home */
    for (int p = SOL_WASTE; p < SOL_PILES; ++p) {
        if (p >= SOL_FOUNDATION && p < SOL_TABLEAU) continue;
        const CardPile *pile = &sol->piles[p];
        if (!pile->count) continue;
        int top = pile->count - 1;
        if (foundation_ready(sol, pile->cards[top]))
            return (SolMove){p, top, SOL_FOUNDATION + card_suit(pile->cards[top])};
    }
    /* 2. a whole face-up run moved to turn the card under it */
    for (int c = 0; c < SOL_COLUMNS; ++c) {
        int p = SOL_TABLEAU + c, index = sol->hidden[c];
        if (!sol->piles[p].count || index == 0) continue;
        int to = tableau_spot(sol, p, index);
        if (to >= 0) return (SolMove){p, index, to};
    }
    /* 3. the waste card onto the tableau */
    if (sol->piles[SOL_WASTE].count) {
        int top = sol->piles[SOL_WASTE].count - 1, to = tableau_spot(sol, SOL_WASTE, top);
        if (to >= 0) return (SolMove){SOL_WASTE, top, to};
    }
    /* 4. part of a run moved so the card above it can go home */
    for (int c = 0; c < SOL_COLUMNS; ++c) {
        int p = SOL_TABLEAU + c;
        const CardPile *pile = &sol->piles[p];
        for (int i = sol->hidden[c] + 1; i < pile->count; ++i) {
            if (!foundation_ready(sol, pile->cards[i - 1])) continue;
            int to = tableau_spot(sol, p, i);
            if (to >= 0) return (SolMove){p, i, to};
        }
    }
    /* 5. a king run into an empty column, from under hidden cards */
    /* (covered by 2), so: the stock, if a card in it could be played */
    const CardPile *stock = &sol->piles[SOL_STOCK], *waste = &sol->piles[SOL_WASTE];
    for (int k = 0; k < stock->count + waste->count; ++k) {
        unsigned card = k < stock->count ? stock->cards[k] : waste->cards[k - stock->count];
        if (foundation_ready(sol, card)) return (SolMove){SOL_STOCK, 0, -1};
        for (int c = 0; c < SOL_COLUMNS; ++c) {
            const CardPile *col = &sol->piles[SOL_TABLEAU + c];
            if (!col->count ? card_rank(card) == 13 :
                ((card_suit(card) == 1 || card_suit(card) == 2) != (card_suit(col->cards[col->count - 1]) == 1 ||
                                                                    card_suit(col->cards[col->count - 1]) == 2) &&
                 card_rank(card) + 1 == card_rank(col->cards[col->count - 1])))
                return (SolMove){SOL_STOCK, 0, -1};
        }
    }
    return (SolMove){-1, 0, -1};
}

static void card_name(char *out, size_t size, unsigned card)
{
    snprintf(out, size, "%s of %s", ranks[card_rank(card) - 1], ladder_suit_name((unsigned)card_suit(card)));
}

static void sol_hint(void)
{
    static char text[64];
    SolMove m = sol_find_hint();
    hint_t = HINT_FRAMES;
    hint_from = (int8_t)m.from;
    hint_index = (int8_t)m.index;
    hint_to = (int8_t)m.to;
    sol_from = -1;
    if (m.from < 0) {
        notice = "No moves left: " TRIANGLE_NAME " undoes, Select deals again";
        audio_play(SFX_DENIED);
        hint_t = 0;
        return;
    }
    if (m.from == SOL_STOCK) {
        notice = "Hint: turn over the stock";
        sol_pile = SOL_STOCK;
        sol_index = 0;
        audio_play(SFX_MENU);
        return;
    }
    const Solitaire *sol = &match.solitaire;
    char what[24], onto[24];
    card_name(what, sizeof(what), sol->piles[m.from].cards[m.index]);
    if (m.to < SOL_TABLEAU) snprintf(text, sizeof(text), "Hint: %s home", what);
    else if (!sol->piles[m.to].count) snprintf(text, sizeof(text), "Hint: %s to the gap", what);
    else {
        card_name(onto, sizeof(onto), sol->piles[m.to].cards[sol->piles[m.to].count - 1]);
        snprintf(text, sizeof(text), "Hint: %s on %s", what, onto);
    }
    notice = text;
    sol_pile = m.from;
    sol_index = m.index;
    audio_play(SFX_MENU);
}

/* ---- undo ---- */

static void undo_push(const Solitaire *before, uint16_t moves)
{
    undo_ring[undo_next] = (SolUndo){*before, moves};
    undo_next = (uint8_t)((undo_next + 1) % UNDO_MAX);
    if (undo_count < UNDO_MAX) ++undo_count;
}

static void sol_undo(void)
{
    if (!undo_count) {
        notice = "Nothing to undo";
        audio_play(SFX_DENIED);
        return;
    }
    undo_next = (uint8_t)((undo_next + UNDO_MAX - 1) % UNDO_MAX);
    --undo_count;
    match.solitaire = undo_ring[undo_next].sol;
    sol_moves = undo_ring[undo_next].moves;
    sol_from = -1;
    if (sol_index > sol_top_index(sol_pile)) sol_index = sol_top_index(sol_pile);
    if (sol_pile >= SOL_TABLEAU && sol_index < match.solitaire.hidden[sol_pile - SOL_TABLEAU])
        sol_index = sol_top_index(sol_pile);
    hint_t = 0;
    combo = 0;
    combo_t = 0;
    stuck_said = false;
    notice = "Undone";
    audio_play(SFX_CARD_PLAY);
}

static void add_flash(Vec3 at)
{
    unsigned slot = 0;
    for (unsigned i = 0; i < FLASHES; ++i) if (flashes[i].t < flashes[slot].t) slot = i;
    flashes[slot] = (Flash){at, 18};
}

static void sol_step(Input input, unsigned direction)
{
    bool extras = !ladder_on();
    if (extras && !match.finished) {
        ++sol_time;
        if (sol_timed()) {
            if (sol_time >= BLITZ_FRAMES) { blitz_over(); return; }
            uint32_t left = BLITZ_FRAMES - sol_time;
            if (left <= 10 * 60 && left % 60 == 0) audio_play(SFX_MENU); /* the last ten seconds tick */
        }
    }
    if (hint_t) --hint_t;
    if (combo_t && !--combo_t) combo = 0;
    if (combo_pop_t) --combo_pop_t;
    for (unsigned i = 0; i < FLASHES; ++i) if (flashes[i].t) --flashes[i].t;
    if (sol_auto_step()) return;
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
    if (sol_pile != old_pile || direction) hint_t = hint_t > 20 ? 20 : hint_t; /* a hint fades once you move on */
    if (input.pressed & PSP_CTRL_CIRCLE) {
        sol_from = -1;
        notice = "";
        return;
    }
    if (extras && (input.pressed & PSP_CTRL_TRIANGLE)) { redeal_asked = false; sol_undo(); return; }
    if (extras && (input.pressed & PSP_CTRL_SELECT)) {
        /* Select twice: give up on this deal and shuffle up a new one */
        if (!redeal_asked) {
            redeal_asked = true;
            notice = sol_mode == SOL_MODE_DAILY ? "Select again to restart today's deal" : "Select again for a new deal";
            audio_play(SFX_MENU);
        } else {
            redeal_asked = false;
            sol_from = -1;
            gathering = true;
            table_gather(stock_pose());
            audio_play(SFX_CARD_SHUFFLE);
        }
        return;
    }
    if (input.pressed & (PSP_CTRL_CROSS | PSP_CTRL_SQUARE | PSP_CTRL_RTRIGGER)) redeal_asked = false;
    if (extras && (input.pressed & PSP_CTRL_RTRIGGER)) { sol_hint(); return; }
    if (ladder_on() && (input.pressed & PSP_CTRL_TRIANGLE)) {
        if (!ladder.pips && !cash_confirm) {
            cash_confirm = true;
            notice = "Nothing to cash in: " TRIANGLE_NAME " again spends the pass";
            audio_play(SFX_DENIED);
        } else {
            ladder_cash(false);
        }
        return;
    }
    if (!(input.pressed & (PSP_CTRL_CROSS | PSP_CTRL_SQUARE))) return;
    SolSnapshot snapshot = sol_snapshot();
    Solitaire layout_before = *sol;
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
        /* Quick move: home if it can go, else the best spot on the tableau
         * for the card under the cursor and everything on it */
        int index = sol_top_index(sol_pile);
        CardPile *pile = &sol->piles[sol_pile];
        bool top = sol_pile < SOL_TABLEAU || sol_index >= index;
        if (sol_pile >= SOL_WASTE && pile->count && top)
            moved = solitaire_move(sol, sol_pile, index, SOL_FOUNDATION + card_suit(pile->cards[index]));
        if (!moved && extras && sol_pile >= SOL_WASTE && pile->count) {
            int from_index = sol_pile >= SOL_TABLEAU ? sol_index : index;
            int to = tableau_spot(sol, sol_pile, from_index);
            if (to >= 0) {
                pending.card = pile->cards[from_index];
                moved = solitaire_move(sol, sol_pile, from_index, to);
                if (moved) sol_pile = to;
            }
        }
        if (!moved && sol_pile >= SOL_WASTE && pile->count && extras) {
            notice = "That card has nowhere to go";
            audio_play(SFX_DENIED);
        }
    } else if (sol_from >= 0) {
        moved = solitaire_move(sol, sol_from, sol_pick, sol_pile);
        notice = moved ? "" : "Choose a legal destination or cancel";
        if (!moved && sol_pile != sol_from) {
            sol_shake = 18;
            audio_play(SFX_DENIED);
        }
    } else if (sol_pile == SOL_STOCK) {
        if (ladder_on() && !sol->piles[SOL_STOCK].count) {
            /* turning the stock over ends the pass: the tally is cashed in */
            if (!sol->piles[SOL_WASTE].count) {
                notice = "The stock is spent: " TRIANGLE_NAME " cashes in";
                audio_play(SFX_DENIED);
                return;
            }
            ladder_cash(false);
            if (ladder.phase != LADDER_PLAY) return;
        }
        moved = sol_mode == SOL_MODE_DRAW3 ? solitaire_stock_n(sol, 3) : solitaire_stock(sol);
    } else if (sol->piles[sol_pile].count) {
        if (sol_pile < SOL_TABLEAU || sol_index >= sol->hidden[sol_pile-SOL_TABLEAU]) {
            sol_from = sol_pile;
            sol_pick = sol_index;
            notice = "Choose a destination";
            audio_play(SFX_PICK_UP);
        }
    }
    if (moved) {
        if (extras) undo_push(&layout_before, sol_moves);
        ++sol_moves;
        hint_t = 0;
        stuck_said = false;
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
        if (hidden_after < hidden_before) {
            audio_play_after(SFX_CARD_FLIP, 140);
            for (int c = 0; c < SOL_COLUMNS; ++c)
                if (sol->hidden[c] < snapshot.hidden[c]) add_flash(sol_spot(SOL_TABLEAU + c, sol->hidden[c]));
        }
        if (home_after > home_before && extras) {
            combo = combo_t ? (uint8_t)(combo + 1) : 1;
            combo_t = COMBO_FRAMES;
            if (combo >= 2) {
                combo_pop_t = 60;
                if (combo >= 3) audio_play_after(SFX_CHIPS, 120);
            }
        }
        if (home_after > home_before)
            for (int i = 0; i < 4; ++i)
                if (sol->piles[SOL_FOUNDATION + i].count && pending.card >= 0 &&
                    sol->piles[SOL_FOUNDATION + i].cards[sol->piles[SOL_FOUNDATION + i].count - 1] == (unsigned)pending.card)
                    sol_burst(SOL_FOUNDATION + i);
        if (ladder_on())
            ladder_score_move(&snapshot, home_after > home_before ? pending.card : -1);
        sol_won_check();
        /* nothing left to do: say so once, rather than let the player hunt */
        if (!match.finished && extras && !stuck_said && sol_find_hint().from < 0) {
            stuck_said = true;
            notice = "No moves left: " TRIANGLE_NAME " undoes, Select deals again";
        }
        if (match.finished) {
        } else if (match.humans == 2) {
            unsigned before = match.turn;
            match.turn = 1 - match.turn;
            turn_changed(before);
        }
    }
}

/* The stall's cursor: 0-2 the offers, 3 reroll, 4 next deal, 5-9 the trinkets held. */
enum { STALL_REROLL = LADDER_OFFERS, STALL_NEXT, STALL_HELD };

static void ladder_menu_step(Input input, unsigned direction)
{
    if (ladder.phase == LADDER_CLEARED) {
        if (!(input.pressed & PSP_CTRL_CROSS)) return;
        if (ladder.tier == LADDER_TIERS - 1 && ladder.deal == LADDER_DEALS - 1) {
            ladder_next_deal(&ladder); /* off the top: the run is won */
            match.finished = true;
            match.winners = 1;
            achievement_card_won(CARD_SOLITAIRE);
            celebrate_start("Ladder climbed!", "Every tier beaten", 30);
            audio_play(SFX_CASCADE);
            return;
        }
        ladder_open_shop(&ladder);
        notice = "";
        audio_play(SFX_CONFIRM);
        return;
    }
    unsigned at = ladder.cursor, row = at < STALL_REROLL ? 0 : at < STALL_HELD ? 1 : 2;
    if (direction == PSP_CTRL_LEFT && at != 0 && at != STALL_REROLL && at != STALL_HELD) --at;
    if (direction == PSP_CTRL_RIGHT && at != LADDER_OFFERS - 1 && at != STALL_NEXT && at != STALL_HELD + LADDER_SLOTS - 1) ++at;
    if (direction == PSP_CTRL_DOWN && row < 2)
        at = row == 0 ? (at >= 2 ? STALL_NEXT : STALL_REROLL) : STALL_HELD + (at == STALL_NEXT ? 3 : 1);
    if (direction == PSP_CTRL_UP && row > 0)
        at = row == 2 ? (at - STALL_HELD >= 3 ? STALL_NEXT : STALL_REROLL) : (at == STALL_NEXT ? 2 : 0);
    if (at != ladder.cursor) {
        ladder.cursor = (uint8_t)at;
        notice = "";
        audio_play(SFX_MENU);
    }
    if (input.pressed & PSP_CTRL_CROSS) {
        if (at < LADDER_OFFERS) {
            unsigned kind = ladder.offers[at];
            if (kind == OFFER_EMPTY) notice = "Sold out";
            else if (ladder.marks < ladder_offer_price(&ladder, kind)) notice = "Not enough marks";
            else if (kind < TRINKET_COUNT && ladder_trinket_count(&ladder) == LADDER_SLOTS)
                notice = "Every trinket slot is full: sell one first (" SQUARE_NAME ")";
            if (ladder_buy(&ladder, at)) {
                notice = "";
                audio_play(SFX_CHIPS);
            } else {
                audio_play(SFX_DENIED);
            }
        } else if (at == STALL_REROLL) {
            if (ladder_reroll(&ladder)) audio_play(SFX_CARD_SHUFFLE);
            else { notice = "Not enough marks"; audio_play(SFX_DENIED); }
        } else if (at == STALL_NEXT) {
            ladder_next_deal(&ladder);
            notice = "";
            /* sweep the cards back onto the deck, then deal again */
            gathering = true;
            table_gather(stock_pose());
            audio_play(SFX_CARD_SHUFFLE);
        }
    } else if ((input.pressed & PSP_CTRL_SQUARE) && at >= STALL_HELD) {
        if (ladder_sell(&ladder, at - STALL_HELD)) audio_play(SFX_CHIPS);
        else audio_play(SFX_DENIED);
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
        if (!table_gathering()) new_round(true, true);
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
    if (ladder_on() && (ladder.phase == LADDER_CLEARED || ladder.phase == LADDER_SHOP)) {
        if (!table_busy() || ladder.phase == LADDER_SHOP) ladder_menu_step(input, menu_dpad_press(input));
        return;
    }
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

static const float sol_column_step = 1.12f, sol_top_z = -2.3f, sol_tableau_z = -0.62f;

static Vec3 sol_spot(int pile, int index)
{
    const Solitaire *sol = &match.solitaire;
    if (pile < SOL_TABLEAU) {
        int column = pile < SOL_FOUNDATION ? pile : pile + 1;
        float x = sol_column_step * (column - 3);
        /* Draw Three: the top three of the waste fan out to the right */
        if (pile == SOL_WASTE && sol_mode == SOL_MODE_DRAW3) {
            int count = sol->piles[SOL_WASTE].count, first = count > 3 ? count - 3 : 0;
            if (index > first) x += 0.3f * (index - first);
        }
        return vec(x, 0.006f + 0.008f * index, sol_top_z);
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

/* The win: kings first, the cards leap off the suit piles one after another,
 * turning over in the air, into a wheel that turns and ripples. */
static void place_victory(void)
{
    const Solitaire *sol = &match.solitaire;
    unsigned t = ++sol_victory;
    const float radius = 3.3f, centre_z = -0.7f, spin = 0.011f;
    /* The camera centres what it frames, so frame as much empty table again
     * below the wheel: the wheel then fills the top half, above the results panel. */
    float span = (2 * radius + 2.0f) * 0.62f;
    table_fit_overhead(-radius - 0.9f, radius + 0.9f, centre_z - radius - 1.0f, centre_z + radius + 1.0f + span,
                       4, 25, WIDTH - 4, 238);
    for (int f = 0; f < 4; ++f) {
        const CardPile *home = &sol->piles[SOL_FOUNDATION + f];
        for (int i = 0; i < home->count; ++i) {
            unsigned card = home->cards[i];
            int launch = (13 - card_rank(card)) * 4 + f, start = 40 + launch * 3;
            Vec3 from = sol_spot(SOL_FOUNDATION + f, i);
            float angle = launch * 2 * pi / CARD_DECK + t * spin;
            Vec3 ring = vec(radius * sinf(angle), 0.45f + 0.22f * sinf(t * 0.07f + launch * 0.48f),
                            centre_z + radius * cosf(angle));
            float yaw = angle + pi;
            if ((int)t < start) {
                table_place(card, flat(from, 0, true), table_order(from) + 0.01f * i,
                            i + 1 < home->count ? TABLE_NO_SHADOW : 0, 0);
                continue;
            }
            float u = fminf((t - start) / 42.f, 1), e = u * u * (3 - 2 * u);
            Vec3 p = vadd(from, vmul(vec(ring.x - from.x, ring.y - from.y, ring.z - from.z), e));
            p.y += 2.4f * 4 * e * (1 - e);
            CardPose pose = flat(p, yaw * e, true);
            pose.flip = 2 * pi * e; /* one somersault on the way */
            if (u >= 1) pose.roll = 0.18f * sinf(t * 0.05f + launch);
            table_place(card, pose, table_order(p) + p.y * 30, TABLE_INSTANT, 0);
        }
    }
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
    ++sol_frame;
    if (match.finished && solitaire_won(sol)) { place_victory(); return; }
    table_fit_overhead(-side, side, sol_top_z - half_h - 0.08f, bottom + half_h + 0.08f, 4, 25,
                       ladder_on() ? LADDER_PANEL_X - 4 : WIDTH - 4, 238);
    /* held cards float over the pile under the cursor */
    bool holding = sol_from >= 0 && !initial_deal;
    Vec3 hover_to = {0, 0, 0};
    if (holding) {
        const CardPile *dest = &sol->piles[sol_pile];
        if (sol_pile == sol_from) hover_to = sol_spot(sol_from, sol_pick);
        else hover_to = sol_spot(sol_pile, dest->count ? dest->count - (sol_pile >= SOL_TABLEAU ? 0 : 1) : 0);
        if (sol_pile >= SOL_TABLEAU && dest->count && sol_pile != sol_from) hover_to.z += 0.12f;
        hover_to.y = 0.75f + 0.06f * sinf(sol_frame * 0.09f);
        if (sol_shake) {
            hover_to.x += 0.16f * sinf(sol_shake * 1.4f) * sol_shake / 18.f;
            --sol_shake;
        }
        if (!sol_hovering) { sol_hover = sol_spot(sol_from, sol_pick); sol_hovering = true; }
        sol_hover = vadd(sol_hover, vmul(vec(hover_to.x - sol_hover.x, hover_to.y - sol_hover.y,
                                             hover_to.z - sol_hover.z), 0.28f));
    } else {
        sol_hovering = false;
        sol_shake = 0;
    }
    for (int p = 0; p < SOL_PILES; ++p) {
        bool target = holding && p != sol_from && sol_can_drop(p);
        if (target && !sol->piles[p].count) table_target_slot(sol_spot(p, 0), 0, 1);
        if (hint_t && !holding && p == hint_to && !sol->piles[p].count) table_target_slot(sol_spot(p, 0), 0, 1);
        if (hint_t && !holding && p == SOL_STOCK && hint_from == SOL_STOCK && !sol->piles[p].count)
            table_target_slot(sol_spot(p, 0), 0, 1);
        const CardPile *pile = &sol->piles[p];
        bool tableau = p >= SOL_TABLEAU;
        if (!pile->count && !target) table_slot(sol_spot(p, 0), 0, 1);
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
            if (target && i == pile->count - 1) flags |= TABLE_TARGET;
            /* a hint: its cards glow, its destination pulses */
            if (hint_t && !holding) {
                if (p == hint_from && i >= hint_index && hint_from != SOL_STOCK) flags |= TABLE_GLOW;
                if (p == hint_from && hint_from == SOL_STOCK && i == pile->count - 1) flags |= TABLE_TARGET;
                if (p == hint_to && i == pile->count - 1) flags |= TABLE_TARGET;
            }
            Vec3 spot = sol_spot(p, i);
            if (on_cursor && sol_from < 0 && !initial_deal) spot.y += 0.08f;
            if (holding && p == sol_from && i >= sol_pick) {
                /* carried: a fanned run hanging under the cursor, tipped a touch */
                int k = i - sol_pick;
                Vec3 at = vec(sol_hover.x, sol_hover.y + 0.012f * k, sol_hover.z + 0.4f * k);
                CardPose pose = flat(at, 0.05f * sinf(sol_frame * 0.07f), true);
                pose.tilt = 0.12f;
                table_place(pile->cards[i], pose, 400 + 0.01f * k, TABLE_MARK | TABLE_INSTANT, 0);
                continue;
            }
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
    /* In a Ladder run the notice sits where the title is: show one or the other. */
    if (!ladder_on() || !notice || !*notice)
    {
        char head[32];
        if (title == CARD_SOLITAIRE && sol_mode == SOL_MODE_DAILY) {
            uint32_t day = sol_today();
            snprintf(head, sizeof(head), "Daily Deal %lu/%lu", (unsigned long)(day / 100 % 100), (unsigned long)(day % 100));
        } else if (title == CARD_SOLITAIRE && !ladder_on() && sol_mode != SOL_MODE_CLASSIC) {
            snprintf(head, sizeof(head), "%s", card_sol_mode_name((SolMode)sol_mode));
        } else {
            snprintf(head, sizeof(head), "%s", ladder_on() ? "Solitaire Ladder" : titles[title]);
        }
        label(10, 5, 1, ivory, head);
    }
    if (title != CARD_SOLITAIRE) {
        const char *action = look_around ? "Your seat" : "Table view";
        int w = button_width(BUTTON_L) + 5 + label_width(1, action);
        prompt(WIDTH - 10 - w, 3, BUTTON_L, look_around ? gold : UI_MUTED, action);
    }
}

static void draw_sparks(void)
{
    static const Color suit_glow[4] = {RGB(150, 200, 255), RGB(255, 140, 150), RGB(255, 170, 120), RGB(170, 255, 200)};
    uint32_t r = sol_frame * 2654435761u;
    for (unsigned b = 0; b < BURSTS; ++b) {
        Burst *burst = &bursts[b];
        if (!burst->live) continue;
        if (burst->delay) { --burst->delay; continue; }
        burst->live = false;
        float x, y;
        if (!table_project(burst->at, &x, &y)) continue;
        for (unsigned n = 0, i = 0; i < SPARKS && n < 16; ++i) {
            if (sparks[i].life) continue;
            r = r * 1664525u + 1013904223u;
            float a = n * 2 * pi / 16 + (r >> 24) / 255.f * 0.4f, v = 1.6f + (r >> 16 & 255) / 255.f * 2.2f;
            sparks[i] = (Spark){x, y, cosf(a) * v, sinf(a) * v - 1.2f, 0, 0, (uint8_t)(n & 1),
                                n % 3 ? suit_glow[burst->suit] : gold};
            sparks[i].life = sparks[i].max = (uint8_t)(20 + (r >> 8 & 15));
            ++n;
        }
    }
    for (unsigned i = 0; i < SPARKS; ++i) {
        Spark *s = &sparks[i];
        if (!s->life) continue;
        s->x += s->vx;
        s->y += s->vy;
        s->vy += 0.12f;
        s->vx *= 0.96f;
        --s->life;
        int x = (int)s->x, y = (int)s->y, big = s->life * 3 > s->max * 2 ? 2 : 1;
        if (s->kind) { /* a little twinkling cross */
            rect(x - big, y, 2 * big + 1, 1, s->color);
            rect(x, y - big, 1, 2 * big + 1, s->color);
        } else {
            rect(x - big / 2, y - big / 2, big + 1, big + 1, s->life > 4 ? s->color : RGB(255, 240, 200));
        }
    }
}

/* ---- Solitaire Ladder: the run's panel, the payout and the stall ---- */

static const Color brass = RGB(236, 186, 84), ember = RGB(255, 138, 76), panel_ink = RGB(14, 19, 22);

/* Text over several lines, broken at spaces. */
static void wrap_label(int x, int y, int width, int lines, Color color, const char *text)
{
    if (locale_wrapped(x, y, width, lines, color, text) >= 0) return;
    char line[64];
    for (int used = 0; *text && used < lines; ++used) {
        int length = 0, fit = 0;
        while (text[length] && length < (int)sizeof(line) - 1) {
            line[length] = text[length];
            line[length + 1] = 0;
            if (label_width(1, line) > width) break;
            ++length;
            if (!text[length] || text[length] == ' ') fit = length;
        }
        if (!fit) fit = length ? length : 1;
        snprintf(line, sizeof(line), "%.*s", fit, text);
        label(x, y + used * 11, 1, color, line);
        text += fit;
        while (*text == ' ') ++text;
    }
}

/* A mark: a small brass lozenge. */
static void mark_icon(int x, int y)
{
    for (int r = 0; r < 7; ++r) {
        int half = r < 4 ? r : 6 - r;
        rect(x + 3 - half, y + r, 2 * half + 1, 1, r < 3 ? RGB(255, 226, 150) : brass);
    }
}

static int marks_label(int x, int y, Color color, unsigned amount)
{
    char text[12];
    snprintf(text, sizeof(text), "%u", amount);
    mark_icon(x, y);
    label(x + 10, y, 1, color, text);
    return 10 + label_width(1, text);
}

/* A trinket's badge: an enamel tile in its colour with its initials. */
static void trinket_badge(int x, int y, int size, unsigned trinket)
{
    static const Color tones[TRINKET_COUNT] = {
        RGB(60, 66, 70), RGB(214, 64, 58), RGB(92, 96, 108), RGB(236, 196, 70), RGB(226, 176, 52),
        RGB(196, 150, 96), RGB(150, 118, 80), RGB(130, 150, 166), RGB(150, 92, 204), RGB(64, 176, 160),
        RGB(236, 126, 58), RGB(72, 132, 224), RGB(96, 210, 232), RGB(236, 132, 170), RGB(176, 120, 236),
        RGB(244, 100, 48),
    };
    static const char *const marks[TRINKET_COUNT] = {
        "", "Em", "Co", "La", "Cr", "Be", "Ro", "Sh", "LC", "Ev", "Od", "Sp", "Le", "Pi", "Ec", "Ki",
    };
    Color tone = tones[trinket < TRINKET_COUNT ? trinket : 0];
    rect(x + 1, y, size - 2, size, panel_ink);
    rect(x, y + 1, size, size - 2, panel_ink);
    rect(x + 2, y + 1, size - 4, size - 2, tone);
    rect(x + 1, y + 2, size - 2, size - 4, tone);
    rect(x + 3, y + 2, size - 6, 1, RGB(255, 255, 255));
    if (trinket != TRINKET_NONE && trinket < TRINKET_COUNT) {
        const char *text = marks[trinket];
        label(x + (size - label_width(1, text)) / 2, y + (size - 8) / 2 + 1, 1, panel_ink, text);
    }
}

static void comma_number(char *out, size_t size, uint32_t value)
{
    if (value >= 1000000) snprintf(out, size, "%lu,%03lu,%03lu", (unsigned long)(value / 1000000),
                                   (unsigned long)(value / 1000 % 1000), (unsigned long)(value % 1000));
    else if (value >= 1000) snprintf(out, size, "%lu,%03lu", (unsigned long)(value / 1000), (unsigned long)(value % 1000));
    else snprintf(out, size, "%lu", (unsigned long)value);
}

static void hud_row(int x, int y, int w, const char *name, Color color, uint32_t value)
{
    char text[16];
    comma_number(text, sizeof(text), value);
    label(x, y, 1, UI_MUTED, name);
    label(x + w - label_width(1, text), y, 1, color, text);
}


/* The run's panel, right of the cards. */
static void draw_ladder_hud(void)
{
    const int x = LADDER_PANEL_X, w = WIDTH - 4 - x, ix = x + 8, iw = w - 16;
    ui_panel(x, 25, w, 212);
    char text[40];
    snprintf(text, sizeof(text), "TIER %u/%u", ladder.tier + 1, LADDER_TIERS);
    label(ix, 32, 1, brass, text);
    for (unsigned d = 0; d < LADDER_DEALS; ++d)
        rect(ix + iw - 22 + (int)d * 8, 33, 6, 6, d < ladder.deal ? brass : d == ladder.deal ? ivory : UI_BORDER);
    label(ix, 44, 1, ladder.deal == 2 ? ember : ivory, ladder_deal_name(&ladder));
    hud_row(ix, 60, iw, "Target", ivory, ladder.target);
    hud_row(ix, 72, iw, "Score", mint, ladder.score);
    rect(ix, 84, iw, 4, panel_ink);
    uint32_t done = ladder.target ? (ladder.score >= ladder.target ? (uint32_t)iw : ladder.score * (uint32_t)iw / ladder.target) : 0;
    rect(ix, 84, (int)done, 4, mint);
    /* projected: the tally on top of the score, a lighter stretch */
    uint32_t tally = ladder_tally(&ladder), projected = ladder.score + tally;
    uint32_t reach = ladder.target ? (projected >= ladder.target ? (uint32_t)iw : projected * (uint32_t)iw / ladder.target) : 0;
    if (reach > done) half_tint_rect(ix + (int)done, 84, (int)(reach - done), 4, brass);

    /* the tally: pips and heat side by side */
    int bw = (iw - 10) / 2, by = 96;
    for (int b = 0; b < 2; ++b) {
        int bx = ix + b * (bw + 10);
        rect(bx, by, bw, 34, panel_ink);
        rect(bx, by, bw, 2, b ? ember : RGB(120, 180, 255));
        ui_center(bx + bw / 2, by + 5, 1, UI_MUTED, b ? "HEAT" : "PIPS");
        snprintf(text, sizeof(text), "%u", b ? ladder.heat : ladder.pips);
        ui_center(bx + bw / 2, by + 16, label_width(2, text) <= bw - 4 ? 2 : 1, b ? ember : RGB(150, 200, 255), text);
    }
    label(ix + bw + 2, by + 16, 1, UI_MUTED, "x");
    if (ladder_pop_t) {
        --ladder_pop_t;
        ui_center(x + w / 2, by + 39, 1, brass, ladder_pop);
    } else {
        char value[16];
        comma_number(value, sizeof(value), tally);
        snprintf(text, sizeof(text), "= %s", value);
        ui_center(x + w / 2, by + 39, 1, ivory, text);
    }
    /* passes left, as pips of light */
    label(ix, 150, 1, UI_MUTED, "Passes");
    for (unsigned p = 0; p < ladder.passes_total; ++p) {
        int px = ix + iw - 7 - (int)(ladder.passes_total - 1 - p) * 10;
        bool left = p < ladder.passes_left;
        rect(px, 150, 7, 7, left ? (ladder_last_pass(&ladder) ? ember : mint) : panel_ink);
    }
    label(ix, 164, 1, UI_MUTED, "Marks");
    char amount[8];
    snprintf(amount, sizeof(amount), "%u", ladder.marks);
    marks_label(ix + iw - 10 - label_width(1, amount), 164, brass, ladder.marks);
    for (unsigned i = 0; i < LADDER_SLOTS; ++i) {
        int bx = ix + (int)i * ((iw - 2) / LADDER_SLOTS);
        if (ladder.trinkets[i] != TRINKET_NONE) trinket_badge(bx, 178, 18, ladder.trinkets[i]);
        else { rect(bx + 1, 179, 16, 16, panel_ink); }
    }
    if (ladder.deal == 2) wrap_label(ix, 204, iw, 3, ember, ladder_keeper_text(&ladder));
    else wrap_label(ix, 204, iw, 3, UI_MUTED, ladder_last_pass(&ladder) ? "Last pass: " TRIANGLE_NAME " ends it" :
                                                TRIANGLE_NAME " or turning the stock cashes in");
}

/* Over the table once the target is reached: what the deal paid. */
static void draw_ladder_cleared(void)
{
    const int x = 60, w = 292, y = 52, h = 158;
    half_tint_rect(0, 22, LADDER_PANEL_X - 2, 216, RGB(4, 6, 9));
    ui_panel(x, y, w, h);
    rect(x + 1, y + 1, w - 2, 3, brass);
    bool top = ladder.tier == LADDER_TIERS - 1 && ladder.deal == LADDER_DEALS - 1;
    ui_center(x + w / 2, y + 12, 2, ivory, top ? "Top of the ladder!" : ladder.swept ? "Clean sweep!" : "Deal cleared!");
    char score[16], target[16], text[48];
    comma_number(score, sizeof(score), ladder.score);
    comma_number(target, sizeof(target), ladder.target);
    snprintf(text, sizeof(text), "%s of %s", score, target);
    ui_center(x + w / 2, y + 34, 1, mint, text);
    const char *names[] = {"Deal reward", "Passes left", "Interest (1 per 5 held)", "Bonuses"};
    unsigned values[] = {ladder.earned_base, ladder.earned_passes, ladder.earned_interest, ladder.earned_bonus};
    int row = y + 52;
    unsigned total = 0;
    for (int i = 0; i < 4; ++i) {
        if (i == 3 && !values[i]) continue;
        label(x + 24, row, 1, UI_MUTED, names[i]);
        snprintf(text, sizeof(text), "+%u", values[i]);
        marks_label(x + w - 44, row, ivory, values[i]);
        total += values[i];
        row += 13;
    }
    rect(x + 24, row + 1, w - 48, 1, UI_BORDER);
    label(x + 24, row + 6, 1, ivory, "Marks earned");
    marks_label(x + w - 44, row + 6, brass, total);
    ui_action(x + 40, y + h - 32, w - 80, 24, top ? "Finish the climb" : "To the Trinket Stall", BUTTON_CONFIRM, true);
}

static void draw_ladder_stall(void)
{
    gpu_begin();
    rect(0, 0, WIDTH, HEIGHT, RGB(15, 20, 19));
    for (int y = 0; y < 240; y += 8) rect(0, y, WIDTH, 1, RGB(19, 26, 24)); /* a faint woven backdrop */
    rect(0, 0, WIDTH, 26, RGB(10, 13, 13));
    label(14, 5, 2, ivory, "Trinket Stall");
    const char *unit = ladder.marks == 1 ? "mark" : "marks";
    int right = WIDTH - 14 - label_width(1, unit);
    char amount[8];
    snprintf(amount, sizeof(amount), "%u", ladder.marks);
    marks_label(right - 16 - label_width(1, amount), 9, brass, ladder.marks);
    label(right, 9, 1, UI_MUTED, unit);
    /* what comes next */
    Ladder next = ladder;
    ladder_next_deal(&next);
    char text[64], target[16];
    comma_number(target, sizeof(target), next.target);
    snprintf(text, sizeof(text), "Next: tier %u, %s, target %s", next.tier + 1, ladder_deal_name(&next), target);
    label(14, 32, 1, UI_MUTED, text);
    if (next.deal == 2) label(14, 43, 1, ember, ladder_keeper_text(&next));
    /* suit polish levels, top right */
    for (int s = 0; s < 4; ++s) {
        int sx = WIDTH - 118 + s * 26;
        suit_icon(sx, 36, s, s == 1 || s == 2 ? RGB(240, 110, 120) : ivory);
        snprintf(text, sizeof(text), "%u", ladder.polish[s]);
        label(sx + 7, 32, 1, ladder.polish[s] ? brass : UI_MUTED, text);
    }
    /* the three offers */
    for (unsigned i = 0; i < LADDER_OFFERS; ++i) {
        int x = 14 + (int)i * 152, y = 56, w = 144, h = 96;
        unsigned kind = ladder.offers[i];
        bool focused = ladder.cursor == i;
        ui_card(x, y, w, h, focused);
        if (kind == OFFER_EMPTY) {
            ui_center(x + w / 2, y + h / 2 - 4, 1, UI_MUTED, "Sold");
            continue;
        }
        const char *name, *about;
        char polish_name[24], polish_about[64];
        if (kind >= OFFER_POLISH) {
            unsigned suit = kind - OFFER_POLISH;
            suit_icon(x + 17, y + 15, (int)suit, suit == 1 || suit == 2 ? RGB(240, 110, 120) : ivory);
            snprintf(polish_name, sizeof(polish_name), "%s polish", ladder_suit_name(suit));
            snprintf(polish_about, sizeof(polish_about), "Level %u: every %s card home +5 more pips",
                     ladder.polish[suit] + 1, ladder_suit_name(suit));
            name = polish_name;
            about = polish_about;
        } else {
            trinket_badge(x + 8, y + 7, 18, kind);
            name = ladder_trinket_name(kind);
            about = ladder_trinket_text(kind);
        }
        label(x + 32, y + 12, 1, focused ? ivory : UI_TEXT, name);
        wrap_label(x + 10, y + 34, w - 20, 3, UI_MUTED, about);
        unsigned price = ladder_offer_price(&ladder, kind);
        snprintf(text, sizeof(text), "%u", price);
        marks_label(x + w - 20 - label_width(1, text), y + h - 16, ladder.marks >= price ? brass : RGB(160, 110, 90), price);
        label(x + 10, y + h - 16, 1, focused ? UI_ACCENT : UI_MUTED, focused ? "Buy" : "");
    }
    snprintf(text, sizeof(text), "Reroll offers (%u marks)", ladder_reroll_cost(&ladder));
    ui_action(14, 158, 220, 24, text, BUTTON_CONFIRM, ladder.cursor == STALL_REROLL);
    ui_action(246, 158, 220, 24, "Next deal", BUTTON_CONFIRM, ladder.cursor == STALL_NEXT);
    label(14, 189, 1, UI_MUTED, "Your trinkets");
    snprintf(text, sizeof(text), "%u of %u slots", ladder_trinket_count(&ladder), LADDER_SLOTS);
    label(WIDTH - 14 - label_width(1, text), 189, 1, UI_MUTED, text);
    for (unsigned i = 0; i < LADDER_SLOTS; ++i) {
        int x = 14 + (int)i * 91, y = 200;
        unsigned held = ladder.trinkets[i];
        bool focused = ladder.cursor == STALL_HELD + i;
        ui_card(x, y, 88, 30, focused);
        if (held == TRINKET_NONE) { ui_center(x + 44, y + 11, 1, RGB(90, 100, 104), "empty"); continue; }
        trinket_badge(x + 6, y + 7, 16, held);
        const char *name = ladder_trinket_name(held);
        int one_line = label_width(1, name) <= 58; /* centre short names, wrap long ones */
        wrap_label(x + 26, one_line ? y + 11 : y + 5, 58, 2, focused ? ivory : UI_MUTED, name);
    }
    /* a line about the focused thing, or what just went wrong */
    const char *line = notice && *notice ? notice : "";
    if (!*line && ladder.cursor >= STALL_HELD) {
        unsigned held = ladder.trinkets[ladder.cursor - STALL_HELD];
        if (held != TRINKET_NONE) {
            snprintf(text, sizeof(text), "%s  (sells for %u)", ladder_trinket_text(held), ladder_sell_price(held));
            line = text;
        }
    }
    if (HINT_STRIP_SHOWN) half_tint_rect(0, 240, WIDTH, HEIGHT - 240, RGB(6, 8, 8));
    ui_center(WIDTH / 2, 233, 1, notice && *notice ? ember : ivory, line);
    control_guide(250, (const ControlHint[]){
        {BUTTON_DPAD, "Choose"}, {BUTTON_CONFIRM, "Buy / select"}, {BUTTON_SQUARE, "Sell"}, {BUTTON_START, "Pause"}
    }, 4);
}

#ifdef __3DS__
/* Two boxes on the 3DS's lower screen, each a label over a large value. */
static void stat_box(int x, int y, int w, const char *name, const char *value, Color color)
{
    bottom_box(x, y, w, 50);
    ui_center(x + w / 2, y + 9, 1, UI_MUTED, name);
    ui_center(x + w / 2, y + 24, 2, color, value);
}

static void solitaire_bottom_panel(int top, int bottom)
{
    (void)bottom;
    char a[24], b[24];
    int y = top + 8;
    if (match.humans == 2) {
        seat_name(match.turn, a);
        ui_center(BOTTOM_W / 2, y + 6, 2, gold, a);
        snprintf(b, sizeof(b), "%u moves", sol_moves);
        ui_center(BOTTOM_W / 2, y + 30, 1, mint, b);
    } else if (sol_timed()) {
        uint32_t left = sol_time < BLITZ_FRAMES ? (BLITZ_FRAMES - sol_time + 59) / 60 : 0;
        clock_text(a, sizeof(a), left);
        snprintf(b, sizeof(b), "%u", blitz_score());
        stat_box(16, y, 136, "Time left", a, left <= 20 ? red_ink : gold);
        stat_box(168, y, 136, "Points", b, mint);
    } else {
        snprintf(a, sizeof(a), "%u", sol_moves);
        clock_text(b, sizeof(b), sol_time / 60);
        stat_box(16, y, 136, "Moves", a, mint);
        stat_box(168, y, 136, "Time", b, gold);
    }
    if (notice[0]) ui_center(BOTTOM_W / 2, y + 66, 1, hint_t ? gold : UI_TEXT, notice);
}
#endif

#ifndef __3DS__
/* The top bar's right side: the turn in a two-player game, else moves and
 * time. (On the 3DS they are large on the lower screen instead.) */
static void draw_solitaire_stats(void)
{
    char text[40];
    if (match.humans == 2) {
        seat_name(match.turn, text);
        label(WIDTH - 10 - label_width(1, text), 5, 1, gold, text);
    } else if (sol_timed()) {
        uint32_t left = sol_time < BLITZ_FRAMES ? (BLITZ_FRAMES - sol_time + 59) / 60 : 0;
        char clock[12];
        clock_text(clock, sizeof(clock), left);
        bool hurry = left <= 20, blink = hurry && (sol_time / 15) % 2;
        int w = label_width(2, clock);
        label(WIDTH - 10 - w, 3, 2, blink ? RGB(255, 120, 110) : hurry ? red_ink : gold, clock);
        snprintf(text, sizeof(text), "%u pts", blitz_score());
        label(WIDTH - 18 - w - label_width(1, text), 7, 1, mint, text);
    } else {
        char clock[12];
        clock_text(clock, sizeof(clock), sol_time / 60);
        snprintf(text, sizeof(text), "%u moves  %s", sol_moves, clock);
        label(WIDTH - 10 - label_width(1, text), 5, 1, mint, text);
    }
}
#endif

static void draw_solitaire(void)
{
    draw_sparks();
    if (ladder_on()) {
        draw_ladder_hud();
        ui_center(LADDER_PANEL_X / 2, 5, 1, ivory, notice);
        if (HINT_STRIP_SHOWN) half_tint_rect(0, 240, WIDTH, HEIGHT - 240, RGB(10, 8, 6));
        if (ladder.phase == LADDER_CLEARED) {
            if (!table_busy()) draw_ladder_cleared();
            return;
        }
        control_guide(245, (const ControlHint[]){
            {BUTTON_DPAD,"Browse"}, {BUTTON_CONFIRM,"Select"}, {BUTTON_SQUARE,"To suit pile"},
            {BUTTON_TRIANGLE,"Cash in"}, {BUTTON_START,"Pause"}
        }, 5);
        return;
    }
    /* a turned card flashes: a frame of light that grows off it */
    for (unsigned i = 0; i < FLASHES; ++i) {
        if (!flashes[i].t) continue;
        float grow = (18 - flashes[i].t) * 0.025f, hw = 0.5f + grow, hh = table_card_height() * 0.5f + grow;
        float x0, y0, x1, y1;
        Vec3 at = flashes[i].at;
        if (!table_project(vec(at.x - hw, at.y, at.z - hh), &x0, &y0) ||
            !table_project(vec(at.x + hw, at.y, at.z + hh), &x1, &y1)) continue;
        Color c = flashes[i].t > 9 ? RGB(255, 250, 230) : gold;
        outline((int)x0, (int)y0, (int)(x1 - x0), (int)(y1 - y0), c);
        if (flashes[i].t > 6) outline((int)x0 - 1, (int)y0 - 1, (int)(x1 - x0) + 2, (int)(y1 - y0) + 2, c);
    }
#ifdef __3DS__
    bottom_screen_panel(solitaire_bottom_panel);
#else
    draw_solitaire_stats();
#endif
    ui_center(WIDTH/2, 5, 1, hint_t ? gold : ivory, notice);
    /* a combo: cards sent home one after another */
    if (combo_pop_t && combo >= 2) {
        char pop[20];
        snprintf(pop, sizeof(pop), "Combo x%u!", combo);
        int rise = (60 - combo_pop_t) / 3, scale = combo_pop_t > 52 ? 3 : 2;
        Color c = combo >= 4 ? RGB(255, 140, 120) : combo >= 3 ? RGB(255, 220, 120) : ivory;
        ui_center(WIDTH / 2 + 2, 30 - rise + 2, scale, RGB(20, 12, 8), pop);
        ui_center(WIDTH / 2, 30 - rise, scale, c, pop);
    }
    if (HINT_STRIP_SHOWN) half_tint_rect(0, 240, WIDTH, HEIGHT - 240, RGB(10, 8, 6));
    if (sol_from >= 0)
        control_guide(245, (const ControlHint[]){
            {BUTTON_DPAD,"Choose spot"}, {BUTTON_CONFIRM,"Place"}, {BUTTON_BACK,"Cancel"}, {BUTTON_START,"Pause"}
        }, 4);
    else
        control_guide(245, (const ControlHint[]){
            {BUTTON_CONFIRM,"Select"}, {BUTTON_SQUARE,"Quick move"}, {BUTTON_TRIANGLE,"Undo"},
            {BUTTON_R,"Hint"}, {BUTTON_START,"Pause"}
        }, 5);
}

#ifdef __3DS__
/* The 3DS's lower screen in a card game: the table's message, then every
 * seat with its cards (or sets) and whose turn it is. */
static void turn_bottom_panel(int top, int bottom)
{
    unsigned seat = resolve_turn ? flight.seat : match.turn;
    bool human = seat < match.humans && seat == viewer;
    ui_center(BOTTOM_W / 2, top + 8, 1, gold, human || resolve_turn ? notice : "Bot thinking");
    int row_h = 20, y = top + 26;
    int rows = (int)match.seats, room = (bottom - y) / row_h;
    if (rows > room) rows = room;
    for (int i = 0; i < rows; ++i) {
        char name[18], text[24];
        seat_name((unsigned)i, name);
        bool active = (unsigned)i == seat && !match.finished;
        int ry = y + i * row_h;
        if (active) {
            rect(12, ry, BOTTOM_W - 24, row_h - 2, UI_FOCUS);
            rect(12, ry, 3, row_h - 2, gold);
        }
        label(22, ry + 5, 1, active ? UI_TEXT : (unsigned)i == viewer ? mint : UI_MUTED, name);
        if (title == CARD_FISH) snprintf(text, sizeof(text), "%u cards  %u sets", match.hands[i].count, match.books[i]);
        else snprintf(text, sizeof(text), "%u cards", match.hands[i].count);
        label(BOTTOM_W - 20 - label_width(1, text), ry + 5, 1, active ? gold : UI_MUTED, text);
    }
}
#endif

static void draw_turn(void)
{
#ifdef __3DS__
    bottom_screen_panel(turn_bottom_panel);
#endif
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

    if (HINT_STRIP_SHOWN) half_tint_rect(0, 240, WIDTH, HEIGHT - 240, RGB(10, 8, 6));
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
    unsigned rows = title == CARD_SOLITAIRE ? 2 : match.seats;
    int height = 57 + (int)rows * 18 + 52, top = 236 - height, dy = top - 21;
    ui_panel(53, top, 374, height);
    rect(55, top, 370, 2, UI_ACCENT);
    ui_center(240, 34 + dy, 2, ivory, ladder_on() ? (ladder.phase == LADDER_WON ? "Ladder climbed!" : "Run over") :
              title == CARD_SOLITAIRE ? (sol_timed() ? "Blitz over" : "Solitaire complete") :
              match_winners ? "Match complete" : "Round complete");
    if (title == CARD_SOLITAIRE && !ladder_on()) {
        char line[64], clock[12], best[12];
        int slot = stat_slot();
        sol_stats_load();
        if (sol_timed()) {
            snprintf(line, sizeof(line), "%u points   %u cards home", blitz_score(), sol_home_count());
            ui_center(240, 66 + dy, 1, gold, line);
            snprintf(line, sizeof(line), "Best %lu points", (unsigned long)sol_stats.best_blitz);
        } else {
            clock_text(clock, sizeof(clock), sol_time / 60);
            snprintf(line, sizeof(line), "Time %s   %u moves", clock, sol_moves);
            ui_center(240, 66 + dy, 1, gold, line);
            bool daily_record = sol_stats.daily_day == sol_today();
            uint32_t bt = slot == 2 ? (daily_record ? sol_stats.daily_time : 0) : sol_stats.best_time[slot];
            unsigned bm = slot == 2 ? (daily_record ? sol_stats.daily_moves : 0) : sol_stats.best_moves[slot];
            clock_text(best, sizeof(best), bt);
            snprintf(line, sizeof(line), "%s %s, %u moves   Won %u of %u", slot == 2 ? "Today's best" : "Best",
                     bt ? best : "-", bm, sol_stats.won[slot], sol_stats.played[slot]);
        }
        ui_center(240, 84 + dy, 1, mint, line);
    }
    if (ladder_on()) {
        char line[64], total[16], best[16];
        comma_number(total, sizeof(total), ladder.total_score);
        comma_number(best, sizeof(best), ladder.best_cash);
        if (ladder.phase == LADDER_WON) snprintf(line, sizeof(line), "All %u tiers beaten", LADDER_TIERS);
        else {
            char score[16], target[16];
            comma_number(score, sizeof(score), ladder.score);
            comma_number(target, sizeof(target), ladder.target);
            snprintf(line, sizeof(line), "Tier %u, %s: %s of %s", ladder.tier + 1, ladder_deal_name(&ladder), score, target);
        }
        ui_center(240, 66 + dy, 1, gold, line);
        snprintf(line, sizeof(line), "Run total %s   Best cash-in %s", total, best);
        ui_center(240, 84 + dy, 1, mint, line);
    }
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
    ui_action(91, buttons, 139, 30, ladder_on() ? "New run" :
              title == CARD_SOLITAIRE ? (sol_mode == SOL_MODE_DAILY ? "Play again" : "New deal") :
              match_winners ? "New match" : "Next round",
              BUTTON_CONFIRM, focus == MENU_PRIMARY);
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
        ui_center(240,131,1,mint,"Pass the " CONSOLE_NAME " before you continue");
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
    if (gathering || table_shuffling()) { draw_table(); return; }
    if (match.finished && !resolve_turn) { draw_results(focus); return; }
    PERF_PLAY_DRAW();
    if (ladder_on() && ladder.phase == LADDER_SHOP) { draw_ladder_stall(); return; }
    draw_table();
    if (title == CARD_SOLITAIRE) draw_solitaire();
    else draw_turn();
}

static void draw(MenuAction focus)
{
    draw_view(focus);
    if (paused) ui_game_menu(ladder_on() ? "Solitaire Ladder" : titles[title], "Paused", NULL, true, false, focus);
}

static bool pause_open(void) { return paused; }
static bool ended(void) { return match.finished && !resolve_turn; }

/* ---- Save states ----
 * The round (every pile), the turn and its animation, the solitaire cursor
 * and flourishes, a Ladder run, and the table's card poses (card_table.c).
 * The notice is a pointer: its text is copied into saved_notice. */
static char saved_notice[72];
static const SaveRegion save_regions[] = {
    SAVE_REGION(title), SAVE_REGION(match), SAVE_REGION(humans), SAVE_REGION(bots), SAVE_REGION(viewer),
    SAVE_REGION(cursor), SAVE_REGION(target), SAVE_REGION(wait), SAVE_REGION(animation),
    SAVE_REGION(wild_color), SAVE_REGION(color_level), SAVE_REGION(color_scores), SAVE_REGION(match_winners),
    SAVE_REGION(low_score_rules), SAVE_REGION(reveal_challenge), SAVE_REGION(choose_wild),
    SAVE_REGION(resolve_turn), SAVE_REGION(discards), SAVE_REGION(flight), SAVE_REGION(initial_deal),
    SAVE_REGION(exchange_mask), SAVE_REGION(call_frames), SAVE_REGION(call_skip_focus), SAVE_REGION(sol_pile),
    SAVE_REGION(sol_index), SAVE_REGION(sol_from), SAVE_REGION(sol_pick), SAVE_REGION(sol_hover),
    SAVE_REGION(sol_hovering), SAVE_REGION(sol_auto), SAVE_REGION(sol_shake), SAVE_REGION(sol_auto_wait),
    SAVE_REGION(sol_frame), SAVE_REGION(sol_victory), SAVE_REGION(sparks), SAVE_REGION(bursts),
    SAVE_REGION(paused), SAVE_REGION(handoff), SAVE_REGION(seed), SAVE_REGION(fish_notice),
    SAVE_REGION(book_owner), SAVE_REGION(books_seen), SAVE_REGION(look_around), SAVE_REGION(gathering),
    SAVE_REGION(sol_mode), SAVE_REGION(ladder), SAVE_REGION(ladder_pop), SAVE_REGION(ladder_pop_t),
    SAVE_REGION(cash_confirm), SAVE_REGION(saved_notice),
    SAVE_REGION(undo_ring), SAVE_REGION(undo_count), SAVE_REGION(undo_next), SAVE_REGION(sol_moves),
    SAVE_REGION(hint_t), SAVE_REGION(combo_t), SAVE_REGION(combo_pop_t), SAVE_REGION(sol_time),
    SAVE_REGION(hint_from), SAVE_REGION(hint_to), SAVE_REGION(hint_index), SAVE_REGION(combo),
    SAVE_REGION(flashes), SAVE_REGION(stuck_said), SAVE_REGION(stats_recorded),
};

static void save_before_save(void)
{
    snprintf(saved_notice, sizeof(saved_notice), "%s", notice ? notice : "");
}

static void save_before_load(void)
{
    /* Set up the table without counting the placeholder as a played deal. */
    card_select_game(CARD_SOLITAIRE, 1, 0, 1, false);
    seed = 1;
    new_round(false, false);
}

static void save_after_load(void)
{
    saved_notice[sizeof(saved_notice) - 1] = 0;
    fish_notice[sizeof(fish_notice) - 1] = 0;
    ladder_pop[sizeof(ladder_pop) - 1] = 0;
    notice = saved_notice;
    if (title >= CARD_TITLE_COUNT) title = CARD_SOLITAIRE;
    if (sol_mode >= SOL_MODE_COUNT) sol_mode = SOL_MODE_CLASSIC;
    if (undo_count > UNDO_MAX) undo_count = 0;
    if (undo_next >= UNDO_MAX) undo_next = 0;
    table_after_load();
    audio_music(title == CARD_SOLITAIRE ? MUSIC_SOLITAIRE : title == CARD_FISH ? MUSIC_FISH :
                title == CARD_COLOR ? MUSIC_PARTY : title == CARD_CHEAT ? MUSIC_SNEAK : MUSIC_CASINO);
}

static void save_describe(char *name, char *detail)
{
    if (title == CARD_SOLITAIRE && !ladder_on() && sol_mode != SOL_MODE_CLASSIC)
        snprintf(name, 24, "Solitaire %s", card_sol_mode_name((SolMode)sol_mode));
    else snprintf(name, 24, "%s", ladder_on() ? "Solitaire Ladder" : titles[title]);
    if (ladder_on() && (ladder.phase == LADDER_CLEARED || ladder.phase == LADDER_SHOP)) {
        snprintf(detail, 40, "Tier %u  %s cleared  %u marks", ladder.tier + 1, ladder_deal_name(&ladder),
                 (unsigned)ladder.marks);
    } else if (ladder_on()) {
        snprintf(detail, 40, "Tier %u  %s  %lu/%lu", ladder.tier + 1, ladder_deal_name(&ladder),
                 (unsigned long)ladder.score, (unsigned long)ladder.target);
    } else if (title == CARD_SOLITAIRE) {
        char clock[12];
        clock_text(clock, sizeof(clock), sol_time / 60);
        snprintf(detail, 40, "%u/52 home  %u moves  %s", sol_home_count(), sol_moves, clock);
    } else if (title == CARD_COLOR) {
        snprintf(detail, 40, "%u players  Score %u", match.seats, color_scores[0]);
    } else if (title == CARD_21) {
        snprintf(detail, 40, "%u cards in hand", match.hands[0].count);
    } else {
        snprintf(detail, 40, "%u players  %u cards in hand", match.seats, match.hands[0].count);
    }
}

static const SaveRegion appended[] = {SAVE_REGION(sol_deal_day)};

static const SaveHooks save_hooks = {
    .version = 2, .regions = save_regions, .count = sizeof(save_regions) / sizeof(save_regions[0]),
    .before_save = save_before_save, .before_load = save_before_load, .after_load = save_after_load,
    .describe = save_describe, .extra = card_table_save_regions, .extra_count = CARD_TABLE_SAVE_REGIONS,
    .appended = appended, .appended_count = sizeof(appended) / sizeof(appended[0]),
};

const Game card_game = {"Card games", "Six card games", start, step, draw, pause_open, ended, NULL, &save_hooks};
