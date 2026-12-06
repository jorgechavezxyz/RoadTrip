#include "cards.h"
#include "audio.h"
#include <pspctrl.h>
#include <stdio.h>
#include <math.h>

#include "card_texture_art.h"
#include "color_match_art.h"

static const Color wood = RGB(92,58,38), felt = RGB(26,94,77), dark_felt = RGB(18,68,59);
static const Color ivory = RGB(249,239,210), ink = RGB(32,38,48), red_ink = RGB(178,42,56);
static const Color gold = RGB(246,195,98), mint = RGB(157,218,188), back = RGB(45,95,114);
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
enum { DEAL_FRAMES = 60, FLIGHT_FRAMES = 28, BOT_THINK_FRAMES = 48 };
typedef struct {
    int card;
    int played;
    DrawPoint from;
    unsigned seat;
} CardFlight;
static CardFlight flight;
static unsigned initial_deal, exchange_mask, call_frames;
static int sol_pile, sol_index, sol_from, sol_pick;
static bool paused, handoff;
static uint32_t seed;
static const char *notice;
static char fish_notice[40];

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
    animation = FLIGHT_FRAMES;
    audio_play(sound);
}

static void fish_target(int direction);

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
    initial_deal = DEAL_FRAMES;
    flight.card = flight.played = -1;
    wild_color = match.color;
    sol_pile = SOL_STOCK;
    sol_index = 0;
    sol_from = -1;
    notice = "";
    audio_music(MUSIC_CHECKERS);
    audio_play(SFX_CARD_DRAW);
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
        audio_play(match.winners & ((1u << match.humans) - 1) ? SFX_BOARD_WIN : SFX_BOARD_LOSS);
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
}

static int sol_top_index(int pile)
{
    int n = match.solitaire.piles[pile].count;
    return n ? n - 1 : 0;
}

static DrawPoint sol_origin(const Solitaire *sol, int pile, int card)
{
    if (pile < SOL_TABLEAU) {
        float x = pile < 2 ? 44 + 57*pile : 205 + 57*(pile - 2);
        return (DrawPoint){x,51};
    }
    int count = sol->piles[pile].count;
    int gap = count > 9 ? 75 / (count - 1) : 9;
    if (gap < 5) gap = 5;
    return (DrawPoint){36 + 59*(pile - SOL_TABLEAU),108 + card*gap};
}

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
    const CardPile *origin = &sol->piles[source];
    CardFlight pending = {.card = origin->count ? origin->cards[index] : -1,
                          .from = sol_origin(sol, source,index)};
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
        sound_move(SFX_WOOD_MOVE);
        if (solitaire_won(sol)) {
            match.finished = true;
            match.winners = (1u << match.humans) - 1;
            audio_play(SFX_BOARD_WIN);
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
        call_frames = 120;
        return;
    }
    turn_changed(flight.seat);
}

static void step(Input input)
{
    if (match.finished && !resolve_turn) {
        if (input.pressed & PSP_CTRL_CROSS) new_round(true);
        return;
    }
    if (input.pressed & PSP_CTRL_START) { paused = !paused; return; }
    if (paused) return;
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
            flight = (CardFlight){.card = -1, .played = -1, .seat = before, .from = {52,116}};
            sound_move(SFX_WOOD_MOVE);
            resolve_turn = true;
        }
        return;
    }
    if (call_frames) {
        if (input.pressed & PSP_CTRL_TRIANGLE) {
            match.match_color.missed = -1;
            notice = "UNO!";
            audio_play(SFX_CONFIRM);
            call_frames = 1;
        } else if (input.pressed & PSP_CTRL_CROSS) {
            call_frames = 1;
        }
        if (--call_frames == 0) turn_changed(flight.seat);
        return;
    }
    PERF_PLAY_STEP();
    if (initial_deal) { --initial_deal; return; }
    if (animation && --animation == 0 && resolve_turn) {
        finish_animation();
        return;
    }
    if (resolve_turn) return;
    unsigned direction = menu_dpad_press(input);
    if (title == CARD_SOLITAIRE) { sol_step(input, direction); return; }

    unsigned before = match.turn;
    CardPile *hand = &match.hands[before];
    unsigned old_cards = hand->count, old_deck = match.deck.count, exchange = 0;
    unsigned old_discard = match.discard.count;
    int old_top = old_discard ? match.discard.cards[old_discard - 1] : -1;
    int source_seat = -1;
    bool moved = false;
    if (before >= match.humans) {
        if (++wait < BOT_THINK_FRAMES) return;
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
        bool choose_card = title != CARD_COLOR ||
                           (match.match_color.phase == COLOR_NORMAL && !choose_wild &&
                            match.match_color.drawn < 0);
        if (choose_card && direction == PSP_CTRL_LEFT && cursor) --cursor;
        if (choose_card && direction == PSP_CTRL_RIGHT && cursor + 1 < hand->count) ++cursor;
        if (title == CARD_FISH) {
            if (direction == PSP_CTRL_UP) fish_target(-1);
            if (direction == PSP_CTRL_DOWN) fish_target(1);
            if (input.pressed & PSP_CTRL_CROSS) {
                int rank = card_rank(hand->cards[cursor]);
                unsigned old_count = match.hands[target].count;
                source_seat = target;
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
                    audio_play(SFX_CONFIRM);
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
        flight = (CardFlight){.card = -1, .played = -1, .seat = before, .from = {52,116}};
        if (hand->count > old_cards) flight.card = hand->cards[hand->count - 1];
        if (title == CARD_COLOR && match.discard.count) {
            int top = match.discard.cards[match.discard.count - 1];
            if (top != old_top) flight.played = top;
        }
        if (source_seat >= 0 && old_deck == match.deck.count)
            flight.from = (DrawPoint){49 + 57*source_seat,78};
        sound_move(match.deck.count < old_deck || exchange ? SFX_CARD_DRAW : SFX_WOOD_MOVE);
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

enum { UNO_ATLAS = 512, UNO_TILE = 64, STANDARD_ATLAS_W = 512, STANDARD_ATLAS_H = 256,
       STANDARD_TILE_W = 48, STANDARD_TILE_H = 42, CARD_BACK = COLOR_DECK,
       CARD_SHADOW, CARD_FOCUS, CARD_EDGE, MAX_CARD_QUADS = 4 * CARD_DECK + 32 };
static const void *card_atlas, *color_atlas;
static DrawTexturedQuad card_quads[MAX_CARD_QUADS];
static unsigned card_quad_count;

static void card_quad(const DrawPoint corners[4], int face, float dx, float dy, float expand)
{
    if (card_quad_count >= MAX_CARD_QUADS) return;
    DrawTexturedQuad *quad = &card_quads[card_quad_count++];
    int tile;
    if (title == CARD_COLOR) {
        if (face >= CARD_BACK) tile = face - CARD_BACK + 58;
        else if (color_suit(face) < 0) tile = 56 + color_kind(face) - COLOR_WILD;
        else tile = color_suit(face) * (COLOR_SHIFT + 1) + color_kind(face);
    } else {
        tile = face < CARD_DECK ? face : face - CARD_BACK + 52;
    }
    int columns = title == CARD_COLOR ? 8 : 10;
    quad->width = title == CARD_COLOR ? UNO_TILE : STANDARD_TILE_W;
    quad->height = title == CARD_COLOR ? UNO_TILE : STANDARD_TILE_H;
    quad->u = (tile % columns) * quad->width;
    quad->v = (tile / columns) * quad->height;
    for (unsigned i = 0; i < 4; ++i) {
        quad->corners[i] = (DrawPoint){
            corners[i].x + dx + (i == 0 || i == 3 ? -expand : expand),
            corners[i].y + dy + (i < 2 ? -expand : expand),
        };
    }
}

/* Rotate the card in its own plane, then project its pitch using a
 * perspective divide. The four corners move independently during a flip. */
static void render_card(float x, float y, int w, int h, int card, bool active,
                        float yaw, float pitch, float lift)
{
    float cx = x + w*.5f, cy = y + h*.5f - lift;
    float a = cosf(yaw), b = sinf(yaw), c = cosf(pitch), d = sinf(pitch);
    float facing = c < 0 ? -c : c;
    DrawPoint points[4];
    for (int i = 0; i < 4; ++i) {
        float sx = (i == 0 || i == 3 ? -.5f : .5f)*w;
        float sy = (i < 2 ? -.5f : .5f)*h;
        float depth = sy*d;
        float scale = 116.f/(116.f + depth);
        points[i] = (DrawPoint){cx + (sx*a - sy*facing*b)*scale,
                                cy + (sx*b + sy*facing*a)*scale};
    }
    card_quad(points,CARD_SHADOW, 2 + lift*.25f, 3 + lift, 0);
    if (active) card_quad(points,CARD_FOCUS,0,0,2);
    card_quad(points,CARD_EDGE,0,1.5f,0);
    card_quad(points,card < 0 || c < 0 ? CARD_BACK : card,0,0,0);
}

static void draw_card(int x, int y, int w, int h, int card, bool active)
{
    render_card(x,y,w,h,card,active,0,.12f,0);
}

static void fly_card(DrawPoint from, DrawPoint to, int w, int h, int card, bool active,
                     float yaw, float pitch, int elapsed, bool flip)
{
    if (elapsed < 0) return;
    float t = elapsed >= FLIGHT_FRAMES ? 1.f : elapsed/(float)FLIGHT_FRAMES;
    float ease = t * t * (3 - 2*t);
    float arc = 4 * t * (1 - t);
    render_card(from.x + (to.x - from.x)*ease, from.y + (to.y - from.y)*ease, w,h,card,active,
                yaw + .27f*arc, pitch + (flip ? (1-ease)*3.02f : .46f*arc), 22*arc);
}

static void flush_cards(void)
{
    bool color = title == CARD_COLOR;
    gpu_textured_quads(color ? color_atlas : card_atlas, color ? UNO_ATLAS : STANDARD_ATLAS_W,
                       color ? UNO_ATLAS : STANDARD_ATLAS_H,
                       card_quads, card_quad_count);
    card_quad_count = 0;
}

static DrawTriangle table_mesh[12] __attribute__((aligned(16)));
static unsigned table_triangles;

static void table_quad(DrawPoint a, DrawPoint b, DrawPoint c, DrawPoint d, Color near, Color far)
{
    table_mesh[table_triangles++] = (DrawTriangle){{draw_vertex(a,far),draw_vertex(b,far),draw_vertex(c,near)}};
    table_mesh[table_triangles++] = (DrawTriangle){{draw_vertex(a,far),draw_vertex(c,near),draw_vertex(d,near)}};
}

static void draw_table(void)
{
    if (title == CARD_COLOR) {
        if (!color_atlas) color_atlas = make_texture(match_texels,UNO_ATLAS,UNO_ATLAS);
    } else if (!card_atlas) card_atlas = make_texture(card_texels,STANDARD_ATLAS_W,STANDARD_ATLAS_H);
    card_quad_count = 0;
    gpu_begin();
    rect(0, 0, WIDTH, HEIGHT, UI_BG);
    if (!table_triangles) {
        table_quad((DrawPoint){52,35},(DrawPoint){428,35},(DrawPoint){477,231},(DrawPoint){3,231},
                   RGB(129,83,49), wood);
        table_quad((DrawPoint){3,231},(DrawPoint){477,231},(DrawPoint){470,243},(DrawPoint){10,243},
                   RGB(56,37,29), wood);
        table_quad((DrawPoint){62,40},(DrawPoint){418,40},(DrawPoint){461,223},(DrawPoint){19,223},
                   felt,dark_felt);
    }
    DrawTriangleBatch batch = {table_mesh, table_triangles};
    gpu_triangles(&batch, 1);
    label(18, 11, 2, ivory, titles[title]);
}

static void draw_map(void)
{
    static const int positions[CARD_SEATS][2] = {{33,53},{9,36},{10,15},{33,5},{56,15},{57,36}};
    ui_panel(395, 70, 74, 75);
    outline(411, 91, 42, 32, back);
    for (unsigned i = 0; i < match.seats; ++i) {
        int x = 398 + positions[i][0], y = 75 + positions[i][1];
        disk(x, y, 6, i == match.turn && !match.finished ? gold : i < match.humans ? mint : back);
        char number[2] = {(char)('1' + i),0};
        ui_center(x, y - 4, 1, i < match.humans || i == match.turn ? ink : ivory, number);
    }
    ui_center(432, 101, 1, mint, "Seats");
}

static void draw_pile_slot(int x, int y, int w, int h, bool active)
{
    outline(x, y, w, h, active ? gold : mint);
}

static void draw_solitaire(void)
{
    const Solitaire *sol = &match.solitaire;
    for (int i = 0; i < SOL_TABLEAU; ++i) {
        DrawPoint to = sol_origin(sol,i,0);
        int x = to.x;
        const CardPile *pile = &sol->piles[i];
        bool active = sol_pile == i || sol_from == i;
        if (pile->count) {
            int card = i ? pile->cards[pile->count - 1] : -1;
            if (animation && card >= 0 && card == flight.card)
                fly_card(flight.from,to,36,43,card,active,0,.12f,FLIGHT_FRAMES-animation,flight.from.x == 44);
            else draw_card(x,51,36,43,card,active);
        } else draw_pile_slot(x, 51, 36, 43, active);
        if (i >= SOL_FOUNDATION && !pile->count) suit_icon(x + 18, 73, i - SOL_FOUNDATION, mint);
    }
    for (int col = 0; col < 7; ++col) {
        int pile_id = SOL_TABLEAU + col, x = 36 + col * 59;
        const CardPile *pile = &sol->piles[pile_id];
        if (!pile->count) draw_pile_slot(x, 108, 36, 38, sol_pile == pile_id);
        for (int i = 0; i < pile->count; ++i) {
            bool selected = (sol_pile == pile_id && sol_index == i) || (sol_from == pile_id && sol_pick == i);
            DrawPoint to = sol_origin(sol,pile_id,i);
            int card = i < sol->hidden[col] ? -1 : pile->cards[i];
            if (initial_deal)
                fly_card((DrawPoint){44,51},to,36,35,card,selected,0,.12f,
                         DEAL_FRAMES-(int)initial_deal-2*(i+col),card >= 0);
            else if (animation && card >= 0 && card == flight.card)
                fly_card(flight.from,to,36,35,card,selected,0,.12f,FLIGHT_FRAMES-animation,false);
            else draw_card(to.x,to.y,36,35,card,selected);
        }
    }
    flush_cards();
    if (match.humans == 2) {
        char text[18];
        seat_name(match.turn, text);
        label(390, 15, 1, gold, text);
    }
    ui_center(WIDTH/2, 231, 1, ivory, notice);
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
    seat_name(seat, name);
    ui_center(240, 47, 1, gold, name);
    for (unsigned i = 0; i < match.seats; ++i) {
        if (i == viewer) continue;
        int x = 49 + 57*i, y = title == CARD_COLOR ? 58 : 66;
        seat_name(i, name);
        label(x, y, 1, title == CARD_FISH && target == i && human ? gold : ivory, name);
        unsigned count = match.hands[i].count;
        unsigned fan = count < 5 ? count : 5;
        for (unsigned c = 0; c < fan; ++c) {
            DrawPoint to = {x + c*6,y + 12};
            float yaw = ((int)c - 2)*.14f;
            if (initial_deal)
                fly_card((DrawPoint){52,116},to,14,22,-1,false,yaw,.42f,
                         DEAL_FRAMES-(int)initial_deal-(int)(3*c+i),false);
            else if (animation && flight.seat == i &&
                     ((flight.card >= 0 && c+1 == fan) || (exchange_mask & (1u << c))))
                fly_card(flight.from,to,14,22,-1,false,yaw,.42f,FLIGHT_FRAMES-animation,false);
            else render_card(to.x,to.y,14,22,-1,false,yaw,.42f,0);
        }
        if (title == CARD_FISH || title == CARD_COLOR || title == CARD_CHEAT) {
            if (title == CARD_FISH) snprintf(text,sizeof(text),"%u sets",match.books[i]);
            else snprintf(text,sizeof(text),"%u left",match.hands[i].count);
            label(x,y+40,1,mint,text);
        }
    }
    draw_map();
    if (match.deck.count) {
        draw_card(52, 116, 28, 35, -1, false);
        snprintf(text, sizeof(text), "%u", match.deck.count);
        ui_center(66, 156, 1, mint, text);
    }
    if (title == CARD_21) {
        label(182, 109, 1, mint, "Dealer");
        draw_card(221, 100, 31, 43, match.dealer.cards[0], false);
        draw_card(256, 100, 31, 43, -1, false);
    }
    if (title == CARD_COLOR || title == CARD_CHEAT) {
        const CardPile *pile = &match.discard;
        if (pile->count) {
            int card = title == CARD_COLOR ? pile->cards[pile->count-1] : -1;
            if (animation && flight.played >= 0 && card == flight.played) {
                DrawPoint from = flight.seat == viewer ? (DrawPoint){205,169} :
                    (DrawPoint){49 + 57 * flight.seat,72};
                fly_card(from,(DrawPoint){220,98},39,50,card,false,.13f,.37f,
                         FLIGHT_FRAMES-animation,flight.seat != viewer);
            } else render_card(220,98,39,50,card,false,.13f,.37f,0);
        } else draw_pile_slot(222,101,34,44,false);
        if (title == CARD_COLOR) {
            snprintf(text,sizeof(text),"%s  %s",color_names[match.color],
                     match.direction > 0 ? ">" : "<");
            label(267,113,1,suit_colors[match.color],text);
        } else if (match.last_count) {
            seat_name(match.last_seat,name);
            snprintf(text,sizeof(text),"%s: %u x %s",name,match.last_count,ranks[match.last_rank-1]);
            label(265,113,1,mint,text);
        }
    }
    if (human) {
        const CardPile *hand = &match.hands[seat];
        enum { HAND_W = 49, HAND_H = 62 };
        bool pending = title == CARD_CHEAT && card_cheat_pending_win(&match);
        unsigned start = cursor > 6 ? cursor - 6 : 0;
        if (start > hand->count) start = hand->count;
        unsigned shown = hand->count - start;
        if (shown > 12) shown = 12;
        int spacing = shown > 10 ? 34 : shown > 8 ? 39 : 49;
        int left = 240 - (spacing * ((int)shown - 1) + HAND_W) / 2;
        int focus = -1;
        for (unsigned pass = 0; pass < shown + 1; ++pass) {
            if (pass == shown && focus < 0) break;
            unsigned i = pass == shown ? (unsigned)focus : pass;
            unsigned index = start + i;
            bool selected = !pending && title != CARD_21 && index == cursor;
            if (selected && pass < shown) { focus = i; continue; }
            int delta = (int)i * 2 - (int)shown + 1;
            int y = 166 + (delta * delta) / 22;
            if (selected) y -= 6;
            if ((title == CARD_POKER || title == CARD_CHEAT) &&
                (discards & (UINT64_C(1) << index))) y -= 8;
            DrawPoint to = {left + i*spacing,y};
            int card = hand->cards[index];
            float yaw = delta * (shown >= 8 ? .012f : .031f);
            if (initial_deal)
                fly_card((DrawPoint){52,116},to,HAND_W,HAND_H,card,selected,yaw,.17f,
                         DEAL_FRAMES-(int)initial_deal-2*(int)i,true);
            else if (animation && flight.seat == seat &&
                     (card == flight.card || (exchange_mask && (exchange_mask & (1u << index)))))
                fly_card(flight.from,to,HAND_W,HAND_H,card,selected,yaw,.17f,FLIGHT_FRAMES-animation,true);
            else render_card(to.x,to.y,HAND_W,HAND_H,card,selected,yaw,.17f,0);
        }
        if (title == CARD_21) {
            snprintf(text, sizeof(text), "Total %d", card_21_total(hand));
            ui_center(240,147,1,ivory,text);
        } else if (title == CARD_FISH) {
            if (hand->count) {
                seat_name(target,name);
                unsigned index = cursor < hand->count ? cursor : (unsigned)hand->count - 1;
                snprintf(text,sizeof(text),"Ask %s for %s   |   %u sets",
                         name,ranks[card_rank(hand->cards[index])-1],match.books[seat]);
                ui_center(240,147,1,ivory,text);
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
                    snprintf(text,sizeof(text),"%s %s",color_names[color_suit(card)],
                             card_actions[kind-COLOR_SKIP]);
                else
                    snprintf(text,sizeof(text),"%s %d",color_names[color_suit(card)],kind);
                ui_center(240,147,1,card_color_legal(&match,index) || choose_wild ? gold : mint,text);
            }
        } else if (title == CARD_CHEAT) {
            if (pending)
                snprintf(text,sizeof(text),"Final claim. Accept or challenge.");
            else
                snprintf(text,sizeof(text),"Claim %s   |   %d / 4 marked",ranks[match.claim_rank-1],
                         __builtin_popcountll(discards));
            ui_center(240,147,1,gold,text);
        } else {
            snprintf(text, sizeof(text), "%s   |   %d / 3 selected",
                     poker_hands[card_poker_value(hand) >> 20], __builtin_popcountll(discards));
            ui_center(240,147,1,ivory,text);
        }
    }
    flush_cards();
    ui_center(WIDTH/2,231,1,mint,human || resolve_turn ? notice : "Bot thinking");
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
    gpu_begin();
    rect(0,0,WIDTH,HEIGHT,UI_BG);
    ui_panel(53, 21, 374, 227);
    ui_center(240, 34, 2, ivory, title == CARD_SOLITAIRE ? "Solitaire complete" :
              match_winners ? "Match complete" : "Round complete");
    if (title == CARD_21) {
        char dealer[36];
        int total = card_21_total(&match.dealer);
        snprintf(dealer, sizeof(dealer), "Dealer %d%s", total, total > 21 ? "  Bust" : "");
        ui_center(240, 63, 1, gold, dealer);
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
        int y = 78 + i*18;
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
    ui_action(91, 196, 139, 30, match_winners ? "New match" : "Next round", BUTTON_CONFIRM, focus == MENU_PRIMARY);
    ui_action(249, 196, 139, 30, "Title", BUTTON_BACK, focus == MENU_PICKER);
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

static void draw(MenuAction focus)
{
    if (paused) { ui_game_menu(titles[title],"Paused",true,false,focus); return; }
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
        gpu_begin();
        rect(0,0,WIDTH,HEIGHT,UI_BG);
        ui_panel(63,60,354,155);
        ui_center(240,81,2,ivory,"One card left");
        ui_action(101,125,278,29,"Call UNO",BUTTON_TRIANGLE,true);
        ui_action(101,167,278,29,"Continue",BUTTON_CONFIRM,false);
        return;
    }
    if (reveal_challenge) { draw_challenge(); return; }
    if (match.finished && !resolve_turn) { draw_results(focus); return; }
    PERF_PLAY_DRAW();
    draw_table();
    if (title == CARD_SOLITAIRE) draw_solitaire();
    else draw_turn();
}

static bool pause_open(void) { return paused; }
static bool ended(void) { return match.finished && !resolve_turn; }

const Game card_game = {"Card games", "Six card games", start, step, draw, pause_open, ended, NULL};
