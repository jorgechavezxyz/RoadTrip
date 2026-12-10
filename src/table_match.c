#include "celebrate.h"
#include "achievements.h"
#include "table_match.h"
#include "board.h"
#include "audio.h"
#include "table_bot.h"
#include <pspctrl.h>
#include <pspkernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const table_names[TABLE_COUNT] = {"Xiangqi","Go","Shogi","Reversi"};
static const char *const xiangqi_pieces[] = {"","General","Advisor","Elephant","Horse","Chariot","Cannon","Soldier"};
static const char *const xiangqi_symbols[] = {"","G","A","E","H","R","C","S"};
static const char *const shogi_pieces[] = {
    "","King","Pawn","Lance","Knight","Silver","Gold","Bishop","Rook",
    "Tokin","Promoted lance","Promoted knight","Promoted silver","Horse","Dragon"
};
static const char *const shogi_symbols[] = {"","K","P","L","N","S","G","B","R","+P","+L","+N","+S","H","D"};

static TableView view;
static TableMove choices[TABLE_MOVES], promotions[2];
static TableRecord history[TABLE_HISTORY];
static GoHistory go_history;
static int review_score[2];
static bool review_limit, in_check;
static unsigned choice_count, history_count, bot_frames;
static bool bot_started, local_players;
static uint32_t random_state;
static const Color paper = RGB(247,231,194), gold = RGB(240,192,100), muted = RGB(184,174,154);

const TableView *table_view(void) { return &view; }

const char *table_piece_name(TableGame game, int piece)
{
    int kind = abs(piece);
    if (game == XIANGQI) return xiangqi_pieces[kind];
    if (game == SHOGI) return shogi_pieces[kind];
    return piece > 0 ? "Black" : piece < 0 ? "White" : "";
}

const char *table_piece_symbol(TableGame game, int piece)
{
    return game == XIANGQI ? xiangqi_symbols[abs(piece)] : shogi_symbols[abs(piece)];
}

static bool placement(void) { return view.game == GO || view.game == REVERSI; }

static void finish(unsigned result, const char *message)
{
    view.result = result;
    memset(view.hints, 0, sizeof(view.hints));
    snprintf(view.detail,sizeof(view.detail),"%s",message);
    static const Achievement wins[TABLE_COUNT] = {ACH_XIANGQI_WIN, ACH_GO_WIN, ACH_SHOGI_WIN, ACH_REVERSI_WIN};
    if (result == TABLE_WIN && !local_players) celebrate_start("You win!", message, BOARD_HOP_FRAMES + 12);
    else if (local_players && result != TABLE_DRAW)
        celebrate_start(result == TABLE_WIN ? "Player 1 wins!" : "Player 2 wins!", message, BOARD_HOP_FRAMES + 12);
    if (result == TABLE_LOSS && !local_players) celebrate_lose("You lose!", message, BOARD_HOP_FRAMES + 12);
    if (local_players) achievement_unlock(ACH_BOARD_DUEL);
    else if (result == TABLE_WIN) achievement_unlock(wins[view.game]);
    if (!(result == TABLE_LOSS && !local_players)) /* a loss: the card's horn */
    audio_play_after(result == TABLE_WIN || (local_players && result == TABLE_LOSS) ? SFX_BOARD_WIN :
                     result == TABLE_LOSS ? SFX_BOARD_LOSS : SFX_DRAW, BOARD_LAND_MS + 150);
}

static void refresh_hints(void)
{
    memset(view.hints,0,sizeof(view.hints));
    if ((!local_players && view.position.side < 0) || view.result || view.review) return;
    for (unsigned i = 0; i < choice_count; ++i) {
        TableMove move = choices[i];
        if (move.to == TABLE_PASS) continue;
        if (placement() || (view.drop && move.from == TABLE_DROP && move.piece == view.drop) ||
            (!view.drop && move.from == view.selected)) {
            view.hints[move.to] = view.position.cells[move.to] ? TABLE_MARK_TAKE : TABLE_MARK_MOVE;
        }
    }
    if (placement() && view.hints[view.cursor]) {
        if (view.game == REVERSI) {
            uint8_t flips[64];
            unsigned count = table_reversi_flips(&view.position,view.cursor,flips);
            for (unsigned i = 0; i < count; ++i) view.hints[flips[i]] = TABLE_MARK_TAKE;
        } else {
            TablePosition next = view.position;
            table_apply(&next,GO,(TableMove){TABLE_PLACE,view.cursor,0,0});
            for (int i = 0; i < 81; ++i)
                if (view.position.cells[i] && !next.cells[i]) view.hints[i] = TABLE_MARK_TAKE;
        }
    }
}

static void go_total(int score[2])
{
    table_go_score(&view.position,view.review || view.result ? view.dead : NULL,score);
}

static void score_match(void)
{
    int score[2] = {0};
    char detail[40];
    if (view.game == GO) {
        go_total(score);
        snprintf(detail,sizeof(detail),"%d.%d to %d.%d",score[1]/2,(score[1]%2)*5,
                 score[0]/2,(score[0]%2)*5);
    } else {
        for (int i = 0; i < 64; ++i)
            if (view.position.cells[i]) ++score[view.position.cells[i] > 0];
        snprintf(detail,sizeof(detail),"%d to %d",score[1],score[0]);
    }
    view.review = false;
    finish(score[1] > score[0] ? TABLE_WIN : score[1] < score[0] ? TABLE_LOSS : TABLE_DRAW,detail);
}

static bool repetition(uint64_t key, bool current_check)
{
    unsigned matches = 1, first = history_count;
    unsigned target = view.game == SHOGI ? 4 : 3;
    for (unsigned i = history_count; i > 0; --i) {
        if (history[i-1].key != key) continue;
        if (++matches == target) { first = i-1; break; }
    }
    if (matches < target) return false;
    bool continuous[2] = {true,true}, seen[2] = {false,false};
    for (unsigned i = first + 1; i <= history_count; ++i) {
        int mover = i == history_count ? -view.position.side : history[i].mover;
        bool check = i == history_count ? current_check : history[i].check;
        unsigned side = mover > 0;
        seen[side] = true;
        continuous[side] &= check;
    }
    if (seen[0] && seen[1] && continuous[0] != continuous[1]) {
        finish(continuous[1] ? TABLE_LOSS : TABLE_WIN,"Perpetual check");
    } else {
        finish(TABLE_DRAW,"Repetition");
    }
    return true;
}

static bool reversi_finished(void)
{
    if (choice_count != 1 || choices[0].to != TABLE_PASS) return false;
    uint64_t moves[2];
    table_reversi_mobility(&view.position, moves);
    return !moves[view.position.side < 0];
}

static void prepare_turn(void)
{
    bot_started = false;
    bot_frames = 0;
    choice_count = view.game == GO ? table_go_moves(&view.position, &go_history, choices) :
                   table_moves(&view.position, view.game, choices);
    refresh_hints();
}

void table_match_start(TableGame game, unsigned level, uint32_t seed, bool two_players)
{
    random_state = seed ? seed : 1;
    celebrate_stop();
    local_players = two_players;
    view = (TableView){.game = game, .level = level, .selected = -1};
    table_start(&view.position, game);
    int w = table_width(view.game), h = table_height(view.game);
    view.cursor = placement() ? (h/2)*w + w/2 : (h-2)*w + w/2;
    history_count = 1;
    history[0] = (TableRecord){.key = table_key(&view.position,view.game)};
    in_check = false;
    review_limit = false;
    if (game == GO) {
        memset(&go_history, 0, sizeof(go_history));
        table_go_history_add(&go_history, view.position.hash);
    }
    prepare_turn();
    audio_music(view.game == XIANGQI ? MUSIC_XIANGQI : view.game == GO ? MUSIC_GO :
                view.game == SHOGI ? MUSIC_SHOGI : MUSIC_REVERSI);
}

void table_reveal_turn(void)
{
    if (view.have_last && view.last.to != TABLE_PASS)
        view.cursor = view.last.to;
    refresh_hints();
}

static void play(TableMove move)
{
    TablePosition before = view.position;
    bool take = !placement() && before.cells[move.to];
    if (!table_apply(&view.position,view.game,move)) return;
    memset(view.last_affected, 0, sizeof(view.last_affected));
    if (placement() && move.to != TABLE_PASS) {
        int squares = table_width(view.game) * table_height(view.game);
        for (int i = 0; i < squares; ++i) {
            if (i == move.to || before.cells[i] == view.position.cells[i]) continue;
            view.last_affected[i] = true;
            take |= view.game == GO;
        }
    }
    view.last = move;
    view.have_last = true;
    view.selected = -1;
    view.drop = 0;
    view.promotion = false;
    /* each game's own pieces, heard as the piece lands */
    SoundEffect touch = view.game == GO ? (take ? SFX_GO_CAPTURE : SFX_GO_PLACE) :
                        view.game == REVERSI ? SFX_REVERSI_PLACE :
                        view.game == SHOGI ? (take ? SFX_SHOGI_TAKE : SFX_SHOGI_MOVE) :
                        (take ? SFX_XIANGQI_TAKE : SFX_XIANGQI_MOVE);
    if (move.to == TABLE_PASS) audio_play(SFX_MENU);
    else audio_play_after(touch, BOARD_LAND_MS);
    in_check = table_in_check(&view.position,view.game,view.position.side);
    uint64_t key = table_key(&view.position,view.game);
    if (!placement() && repetition(key, in_check)) return;
    if (move.to != TABLE_PASS) {
        if (history_count == TABLE_HISTORY) {
            memmove(history,history+1,(TABLE_HISTORY-1)*sizeof(*history));
            --history_count;
        }
        history[history_count++] = (TableRecord){key,-view.position.side,in_check};
        if (view.game == GO) table_go_history_add(&go_history, key);
    }
    review_limit = view.game == GO && history_count >= TABLE_HISTORY;
    if (view.position.passes >= 2 || review_limit) {
        if (view.game == GO) {
            view.review = true;
            go_total(review_score);
        } else {
            score_match();
        }
        return;
    }
    prepare_turn();
    if (view.game == REVERSI && reversi_finished()) {
        score_match();
    } else if (!choice_count && !placement()) {
        finish(view.position.side < 0 ? TABLE_WIN : TABLE_LOSS,in_check ? "Checkmate" : "No legal move");
    } else if (view.game == XIANGQI && view.position.quiet >= 120) {
        finish(TABLE_DRAW,"120 quiet plies");
    } else if (in_check) {
        audio_play_after(SFX_CHECK, BOARD_LAND_MS + 60);
    } else if (move.promote) {
        audio_play_after(SFX_UPGRADE, BOARD_LAND_MS + 60);
    }
}

static bool bot_step(void)
{
    ++bot_frames;
    if (choice_count == 1) {
        if (bot_frames < (view.game == XIANGQI ? 6u : 12u)) return false;
        play(choices[0]);
        return true;
    }
    uint32_t started = sceKernelGetSystemTimeLow();
    if (!bot_started) {
        random_state = random_state * 1664525u + 1013904223u;
        table_bot_start(&view.position,view.game,choices,choice_count,history,history_count,
                        view.level,random_state,view.game == GO ? &go_history : NULL);
        bot_started = true;
    }
    bool finished = false;
    unsigned maximum = view.game == GO ? 9 : 144;
    for (unsigned i = 0; i < maximum && sceKernelGetSystemTimeLow() - started < 2600; ++i)
        if ((finished = table_bot_work())) break;
    unsigned delay = 13, deadline = 36 + 48 * view.level;
    if (view.game == XIANGQI) {
        delay = 6;
        deadline = 20 + view.level * view.level;
        if (view.level > 6) deadline += 30 * (view.level - 6);
    }
    if ((finished && bot_frames >= delay) || bot_frames >= deadline) {
        play(table_bot_move());
        return true;
    }
    return false;
}

static void choose_square(void)
{
    if (view.selected == view.cursor && !view.drop) {
        view.selected = -1;
        audio_play(SFX_CANCEL);
        return;
    }
    bool found = false;
    for (unsigned i = 0; i < choice_count; ++i) {
        TableMove move = choices[i];
        if (move.to != view.cursor) continue;
        if (placement() || (view.drop && move.from == TABLE_DROP && move.piece == view.drop)) {
            play(move);
            return;
        }
        if (!view.drop && move.from == view.selected) {
            if (found) {
                promotions[1] = move;
                view.promotion = true;
                return;
            }
            promotions[0] = move;
            found = true;
        }
    }
    if (found) {
        play(promotions[0]);
    } else if (!placement() && view.position.cells[view.cursor] * view.position.side > 0) {
        view.selected = view.cursor;
        view.drop = 0;
        audio_play(SFX_PICK_UP);
    }
}

bool table_match_step(Input input, unsigned direction)
{
    if (view.result) return false;
    if (!local_players && (view.position.side < 0 || board_autoplay) && !view.review) return bot_step();
    if (view.promotion) {
        unsigned choice = input.pressed & (PSP_CTRL_CROSS | PSP_CTRL_CIRCLE);
        if (!choice) return false;
        play(promotions[(choice & PSP_CTRL_CROSS) != 0]);
        return true;
    }
    int w = table_width(view.game), h = table_height(view.game), old = view.cursor;
    int x = old % w, y = old / w;
    if ((direction & PSP_CTRL_UP) && y > 0) --y;
    if ((direction & PSP_CTRL_DOWN) && y + 1 < h) ++y;
    if ((direction & PSP_CTRL_LEFT) && x > 0) --x;
    if ((direction & PSP_CTRL_RIGHT) && x + 1 < w) ++x;
    view.cursor = y * w + x;
    if (view.review) {
        if (input.pressed & PSP_CTRL_SQUARE) score_match();
        else if ((input.pressed & PSP_CTRL_CIRCLE) && !review_limit) {
            view.review = false;
            view.position.passes = 0;
            memset(view.dead,0,sizeof(view.dead));
            prepare_turn();
        } else if ((input.pressed & PSP_CTRL_CROSS) && view.position.cells[view.cursor]) {
            unsigned liberties;
            uint8_t group[TABLE_MAX];
            unsigned n = table_go_group(&view.position,view.cursor,group,&liberties);
            bool mark = !view.dead[view.cursor];
            for (unsigned i = 0; i < n; ++i) view.dead[group[i]] = mark;
            go_total(review_score);
            audio_play(SFX_PICK_UP);
        }
        return old != view.cursor || input.pressed != 0;
    }
    int old_selected = view.selected, old_drop = view.drop;
    if (input.pressed & PSP_CTRL_CIRCLE) {
        view.selected = -1;
        view.drop = 0;
        audio_play(SFX_CANCEL);
    } else if (input.pressed & PSP_CTRL_SQUARE) {
        if (view.game == GO || (view.game == REVERSI && choices[0].to == TABLE_PASS)) {
            play((TableMove){TABLE_PASS,TABLE_PASS,0,0});
        } else if (view.game == SHOGI) {
            bool found = false;
            for (int offset = 1; offset <= 7; ++offset) {
                int kind = S_PAWN + ((view.drop ? view.drop - S_PAWN : 6) + offset) % 7;
                for (unsigned i = 0; i < choice_count; ++i)
                    if (choices[i].from == TABLE_DROP && choices[i].piece == kind) { found = true; break; }
                if (found) { view.drop = kind; view.selected = -1; audio_play(SFX_PICK_UP); break; }
            }
        }
    } else if (input.pressed & PSP_CTRL_CROSS) {
        if (view.game == REVERSI && choices[0].to == TABLE_PASS) {
            play(choices[0]);
        } else {
            choose_square();
        }
    }
    bool changed = old != view.cursor || (input.pressed & (PSP_CTRL_CROSS | PSP_CTRL_CIRCLE | PSP_CTRL_SQUARE));
    if (placement() ? old != view.cursor : old_selected != view.selected || old_drop != view.drop)
        refresh_hints();
    return changed;
}

void table_draw_panel(MenuAction focus)
{
    const int x = BOARD_PANEL_TEXT;
    char line[40];
    board_panel_header(table_names[view.game], view.level);

    if (view.result) {
        const char *result = view.result == TABLE_DRAW ? "Draw" :
            local_players ? (view.result == TABLE_WIN ? "Player 1 wins" : "Player 2 wins") :
            view.result == TABLE_WIN ? "You win" : "Bot wins";
        board_panel_result(result, view.detail, focus);
        return;
    }
    if (view.review) {
        label(x,78,1,gold,"Score");
        if (review_limit || local_players) label(x,93,1,muted,review_limit ? "Move limit" : "Both passed");
        snprintf(line,sizeof(line),"Black %d.%d",review_score[1]/2,(review_score[1]%2)*5);
        label(x,110,1,paper,line);
        snprintf(line,sizeof(line),"White %d.%d",review_score[0]/2,(review_score[0]%2)*5);
        label(x,124,1,paper,line);
        ControlHint hints[3] = {{BUTTON_CONFIRM, "Mark dead"}, {BUTTON_SQUARE, "Finish"},
                                {BUTTON_BACK, "Resume"}};
        board_panel_hints(hints, review_limit ? 2 : 3);
        return;
    }
    bool first = view.position.side > 0;
    bool human = local_players || first;
    const char *turn = local_players ? (first ? "Player 1 turn" : "Player 2 turn") :
                       first ? "Your turn" : "Bot thinking";
    label(x,76,1,human ? gold : paper,turn);
    if (view.promotion) label(x,99,1,gold,"Promote?");
    else if (in_check)
        label(x,99,1,RGB(255,134,91),human ? "In check" : "Bot in check");
    else if (human && view.game == REVERSI && choices[0].to == TABLE_PASS) label(x,99,1,gold,"Must pass");
    else if (view.have_last && view.last.to == TABLE_PASS) label(x,99,1,muted,"Last: pass");
    else if (local_players && view.have_last) {
        int w = table_width(view.game), h = table_height(view.game);
        int from = view.last.from, to = view.last.to;
        if (from == TABLE_DROP || from == TABLE_PLACE)
            snprintf(line,sizeof(line),"%s %c%d",from == TABLE_DROP ? "Drop" : "Last", 'a'+to%w,h-to/w);
        else
            snprintf(line,sizeof(line),"%c%d - %c%d",'a'+from%w,h-from/w,'a'+to%w,h-to/w);
        label(x,99,1,muted,line);
    } else if (view.game == GO && !local_players) label(x,99,1,muted,"7.5 komi");
    else {
        const char *side = view.game == XIANGQI ? (first ? "Play red" : "Play dark") :
                           view.game == SHOGI ? (first ? "Sente" : "Gote") :
                           first ? "Play black" : "Play white";
        label(x,99,1,muted,side);
    }

    int piece = view.position.cells[view.cursor];
    if (view.drop) {
        snprintf(line,sizeof(line),"Drop %s",table_piece_name(view.game,view.drop));
        board_panel_detail(117,gold,line);
    } else {
        int w = table_width(view.game);
        snprintf(line,sizeof(line),"%c%d",'a'+view.cursor%w,table_height(view.game)-view.cursor/w);
        label(x,113,1,paper,line);
        board_panel_detail(126,muted,table_piece_name(view.game,piece));
    }
    if (view.game == SHOGI) {
        unsigned hand_side = !local_players || view.position.side > 0;
        for (int row = 0; row < 2; ++row) {
            char hand[20] = "";
            unsigned offset = 0;
            int first = row ? S_GOLD : S_PAWN;
            int last = row ? S_ROOK : S_SILVER;
            for (int kind = first; kind <= last; ++kind) {
                unsigned count = view.position.hands[hand_side][kind];
                if (count)
                    offset += snprintf(hand + offset, sizeof(hand) - offset, "%s%u ",
                                       table_piece_symbol(SHOGI, kind), count);
            }
            if (offset) label(x, 153 + row * 11, 1, gold, hand);
        }
    } else if (view.game == REVERSI) {
        unsigned black = 0, white = 0;
        for (int i = 0; i < 64; ++i) {
            black += view.position.cells[i] > 0;
            white += view.position.cells[i] < 0;
        }
        snprintf(line,sizeof(line),"B %u   W %u",black,white);
        label(x,148,1,muted,line);
    }
    if (view.promotion) {
        board_panel_hints((const ControlHint[]){{BUTTON_CONFIRM, "Promote"}, {BUTTON_BACK, "Keep"}}, 2);
        return;
    }
    ControlHint hints[5];
    unsigned count = 0;
    if (human) {
        const char *action = placement() ? "Place" : view.selected >= 0 ? "Move" : view.drop ? "Drop" : "Select";
        if (view.game == REVERSI && choices[0].to == TABLE_PASS) action = "Pass";
        hints[count++] = (ControlHint){BUTTON_CONFIRM, action};
        if (view.game == GO) hints[count++] = (ControlHint){BUTTON_SQUARE, "Pass"};
        if (view.game == SHOGI) hints[count++] = (ControlHint){BUTTON_SQUARE, "Hand"};
        if (view.game == XIANGQI && view.selected >= 0) hints[count++] = (ControlHint){BUTTON_BACK, "Back"};
    }
    hints[count++] = (ControlHint){BUTTON_TRIANGLE, "View"};
    hints[count++] = (ControlHint){BUTTON_SELECT, "Moves"};
    /* Shogi's hands need the room: its pause hint gives way */
    if (count < 4 || view.game != SHOGI) hints[count++] = (ControlHint){BUTTON_START, "Menu"};
    board_panel_hints(hints, count);
}

/* ---- Save states ---- */
const SaveRegion table_match_save_regions[TABLE_MATCH_SAVE_REGIONS] = {
    SAVE_REGION(view), SAVE_REGION(choices), SAVE_REGION(promotions), SAVE_REGION(history),
    SAVE_REGION(go_history), SAVE_REGION(review_score), SAVE_REGION(review_limit), SAVE_REGION(in_check),
    SAVE_REGION(choice_count), SAVE_REGION(history_count), SAVE_REGION(bot_frames), SAVE_REGION(bot_started),
    SAVE_REGION(local_players), SAVE_REGION(random_state),
};

void table_match_after_load(void)
{
    bot_started = false; /* the bot's search state is not saved: it thinks again */
    bot_frames = 0;
    view.detail[sizeof(view.detail) - 1] = 0;
    audio_music(view.game == XIANGQI ? MUSIC_XIANGQI : view.game == GO ? MUSIC_GO :
                view.game == SHOGI ? MUSIC_SHOGI : MUSIC_REVERSI);
}

#ifdef __3DS__
void table_match_set_cursor(int at)
{
    if (at < 0 || at >= table_width(view.game) * table_height(view.game)) return;
    view.cursor = at;
    if (placement()) refresh_hints();
}
#endif
