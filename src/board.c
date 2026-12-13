#include "celebrate.h"
#include "achievements.h"
#include "board.h"
#include "audio.h"
#include "board_bot.h"
#include "table_match.h"
#ifdef __3DS__
#include "platform_3ds.h"
#endif
#include <math.h>
#include <pspctrl.h>
#include <pspkernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { float x, y, z; } Point3;
typedef struct { float height, radius; } Ring;
typedef enum {
    PLAYING, PLAYER_WON, BOT_WON, DRAW_STALEMATE, DRAW_MATERIAL, DRAW_REPETITION, DRAW_QUIET, DRAW_TIMEOUT
} Result;

/* Turned pieces, marks and shadows are 12-sided: on these screens a piece is
 * at most ~40 pixels tall, where 12 and 16 sides look the same, and chess
 * draws a quarter fewer triangles (on the 3DS, the difference between 45
 * and 60 frames a second). */
enum { HISTORY_SIZE = 128, RING_SIDES = 12 };
enum { CUE_MOVE = 1, CUE_LANDING = 2, CUE_CAPTURE = 4 };
static BoardPosition position;
static BoardMove legal[BOARD_MOVE_MAX], last_move;
static uint64_t history[HISTORY_SIZE];
static unsigned legal_count, history_turn;
static BoardMode mode;
static unsigned bot_level = 5;
static BoardTitle game_choice;
static bool local_players, handoff, flipped;
/* The benchmark sets this: the bots play both sides. */
bool board_autoplay;
static bool recent_squares[BOARD_SQUARES];

static ChessControl next_chess_control;
static ChessClock chess_clock;
static ChessHistory chess_history;
static uint32_t clock_tick;
static bool reviewing;
static unsigned review_ply;

void board_set_chess_control(ChessControl control) { next_chess_control = control; }
void board_sync_chess_clock(void) { clock_tick = sceKernelGetSystemTimeLow(); }

static const ChessSnapshot *review_snapshot(void)
{
    return reviewing ? chess_history_at(&chess_history, review_ply) : NULL;
}

/* Replay of the last move (L): the board as it stood before, then the piece
 * gliding (or dropping) onto its square, then the board as it is now. */
enum { REPLAY_BEFORE = 45, REPLAY_MOVE = 50, REPLAY_AFTER = 45,
       REPLAY_FRAMES = REPLAY_BEFORE + REPLAY_MOVE + REPLAY_AFTER };
static int8_t replay_before[TABLE_MAX], replay_cells[TABLE_MAX];
static int replay_from = -1, replay_to = -1;
static bool replay_ready;
static unsigned replay_t; /* frames into the replay; 0 when not replaying */
/* Warnings for the side to move (when it is a person): pieces an opponent
 * could take for profit, and the king in check. */
static bool threatened[TABLE_MAX];
static int check_square = -1;
static int8_t warned_cells[TABLE_MAX];
static int warned_side;
static bool warnings_valid;

/* Every move of the match as short text, for the move list (Select). */
enum { LOG_MAX = 512 };
static struct { char text[14]; int8_t side; } move_log[LOG_MAX];
static unsigned log_count, log_scroll;
static bool log_open;
#ifdef __3DS__
static int mini_board_tap(void); /* the lower screen's board, near the end */
#endif

static void log_move(int side, const char *text)
{
    if (log_count == LOG_MAX) {
        memmove(move_log, move_log + 1, sizeof(move_log[0]) * (LOG_MAX - 1));
        --log_count;
    }
    snprintf(move_log[log_count].text, sizeof(move_log[0].text), "%s", text);
    move_log[log_count++].side = (int8_t)side;
    log_scroll = 0;
}

/* What the piece meshes show this frame, and pieces in flight if any (the
 * second is a castling rook). */
static const int8_t *shown_cells;
static int float_piece, float_piece2;
static Point3 float_at, float_at2;

/* Move animation: the board as it stood, the mover hopping along an arc to
 * its square, anything taken bursting into sparks as it lands, then (in
 * Reversi) the outflanked discs turning over one after another. */
enum { HOP_FRAMES = BOARD_HOP_FRAMES, FLIP_GAP = 3, FLIP_FRAMES = 10, LIFT_FRAMES = 7,
       SPARK_MAX = 48, RIPPLE_MAX = 4, RIPPLE_FRAMES = 24 };
static int8_t anim_before[TABLE_MAX], anim_cells[TABLE_MAX];
static bool anim_taken[TABLE_MAX];
static uint8_t flip_order[TABLE_MAX];
static int anim_from = -1, anim_to = -1, rook_from = -1, rook_to = -1;
static unsigned anim_t, anim_length;
static float anim_arc;
static bool anim_burst;
/* Per-cell lift and squash this frame: the selected piece raised, and
 * discs part way through turning over. */
static float cell_lift[TABLE_MAX], cell_squash[TABLE_MAX];
/* Chess: how tall each piece stands this frame (squash and stretch), and
 * the same for the pieces in flight. */
static float cell_tall[64], float_tall = 1, float_tall2 = 1;
enum { LAND_FRAMES = 9 };
/* How far along its path a hopping piece is: it leaves at full speed and
 * brakes into its square, so a move reads the instant it is made. */
static float hop_ease(float e) { return e * (2 - e); }
static float lift_amount;
static int lift_square = -1;
static unsigned frame_clock;
/* Sparks are drawn flat on the screen over the board. */
static struct { float x, y, vx, vy; unsigned life, age; Color color; } sparks[SPARK_MAX];
static struct { Point3 at; unsigned age; Color color; } ripples[RIPPLE_MAX];
static void start_move_animation(const int8_t *before, const int8_t *after, int from, int to,
                                 int castle_from, int castle_to);
static void clear_animation(void);
static bool step_chess_clock(void);

BoardTitle board_current_title(void) { return game_choice; }

void board_select_game(BoardTitle game, unsigned level, bool two_players)
{
    game_choice = game;
    bot_level = level;
    local_players = two_players;
}

static bool extended(void) { return game_choice >= BOARD_TITLE_XIANGQI; }
static Result result;
static int cursor, selected, promotion_square, promotion_choice;
static unsigned repeated_direction, repeat_wait, bot_frames;
static bool bot_started, in_check;
static bool paused, overhead, have_last, mesh_dirty;
static uint32_t random_state;
enum { SURFACE_TRIANGLES = 1024, SHADOW_TRIANGLES = 4096, MARK_TRIANGLES = 3200 };
typedef struct {
    DrawTriangle *buffers[2];
    unsigned capacity, count, slot;
} BoardMesh;
static DrawTriangle surface_triangles[2][SURFACE_TRIANGLES] __attribute__((aligned(16)));
static DrawTriangle shadow_triangles[2][SHADOW_TRIANGLES] __attribute__((aligned(16)));
static DrawTriangle mark_triangles[2][MARK_TRIANGLES] __attribute__((aligned(16)));
static DrawTriangle piece_triangles[2][MAX_BOARD_TRIANGLES] __attribute__((aligned(16)));
static BoardMesh surface_mesh = {{surface_triangles[0], surface_triangles[1]}, SURFACE_TRIANGLES, 0, 0};
static BoardMesh shadow_mesh = {{shadow_triangles[0], shadow_triangles[1]}, SHADOW_TRIANGLES, 0, 0};
static BoardMesh mark_mesh = {{mark_triangles[0], mark_triangles[1]}, MARK_TRIANGLES, 0, 0};
static BoardMesh piece_mesh = {{piece_triangles[0], piece_triangles[1]}, MAX_BOARD_TRIANGLES, 0, 0};
enum { GLOW_TRIANGLES = 2400 };
static DrawTriangle glow_triangles[2][GLOW_TRIANGLES] __attribute__((aligned(16)));
static BoardMesh glow_mesh = {{glow_triangles[0], glow_triangles[1]}, GLOW_TRIANGLES, 0, 0};
static BoardMesh *mesh;
static int8_t drawn_cells[TABLE_MAX];
static bool drawn_dead[TABLE_MAX], camera_dirty;
static DrawPoint file_labels[9], rank_labels[10], face_labels[TABLE_MAX];
static const Piece promotions[] = {QUEEN, ROOK, BISHOP, KNIGHT};
static const char *const piece_names[] = {
    "", "Pawn", "Knight", "Bishop", "Rook", "Queen", "King", "Checker", "Crowned checker"
};
static const Color paper = RGB(247, 231, 194);
static const Color gold = RGB(240, 192, 100);
static const Color muted = RGB(181, 166, 141);
static const Color move_color = RGB(115, 216, 185);
static const Color capture_color = RGB(255, 128, 87);

static int chess_value(int piece)
{
    static const int values[] = {0, 1, 3, 3, 5, 9, 100, 1, 2};
    return values[abs(piece)];
}

/* Mark the mover's pieces that the other side could take: undefended ones,
 * and ones a cheaper piece attacks. Only chess and checkers; kings are shown
 * as check instead. */
static void classic_warnings(void)
{
    memset(threatened, 0, sizeof(threatened));
    check_square = -1;
    if (!arcade_options.board_warnings || result != PLAYING || position.chain >= 0) return;
    int side = position.side;
    if (!(local_players || side == BOARD_LIGHT)) return;
    if (in_check)
        for (int at = 0; at < 64; ++at)
            if (position.squares[at] == side * KING) check_square = at;
    BoardPosition other = position;
    other.side = (int8_t)-side;
    other.passant = -1;
    static BoardMove theirs[BOARD_MOVE_MAX], ours[BOARD_MOVE_MAX];
    unsigned count = mode == BOARD_CHESS ? board_tactical_moves(&other, theirs) : board_moves(&other, mode, theirs);
    int cheapest[64];
    for (int at = 0; at < 64; ++at) cheapest[at] = 1000;
    for (unsigned i = 0; i < count; ++i) {
        int victim = theirs[i].to;
        if (theirs[i].flags & MOVE_JUMP) victim = (theirs[i].from + theirs[i].to) / 2;
        int piece = position.squares[victim];
        if (!piece || (piece > 0) != (side > 0) || abs(piece) == KING) continue;
        int value = chess_value(position.squares[theirs[i].from]);
        if (value < cheapest[victim]) cheapest[victim] = value;
    }
    for (int at = 0; at < 64; ++at) {
        if (cheapest[at] == 1000) continue;
        if (mode == BOARD_CHECKERS || cheapest[at] < chess_value(position.squares[at])) {
            threatened[at] = true;
            continue;
        }
        /* defended? turn the piece into an enemy one and see if we could take it */
        BoardPosition test = position;
        test.squares[at] = (int8_t)-test.squares[at];
        test.passant = -1;
        unsigned own = board_tactical_moves(&test, ours);
        bool defended = false;
        for (unsigned i = 0; i < own && !defended; ++i) defended = ours[i].to == at;
        threatened[at] = !defended;
    }
}

static void prepare_turn(void)
{
    legal_count = board_moves(&position, mode, legal);
    in_check = mode == BOARD_CHESS && board_in_check(&position, position.side);
    if (!legal_count) {
        if (mode == BOARD_CHESS && !in_check)
            result = DRAW_STALEMATE;
        else
            result = position.side == BOARD_LIGHT ? BOT_WON : PLAYER_WON;
    } else if (mode == BOARD_CHESS && board_draw_material(&position)) {
        result = DRAW_MATERIAL;
    } else if (position.quiet >= (mode == BOARD_CHESS ? 100u : 80u)) {
        result = DRAW_QUIET;
    }
    classic_warnings();

    if (position.chain < 0 && result == PLAYING) {
        uint64_t key = board_position_key(&position);
        unsigned span = history_turn < position.quiet ? history_turn : position.quiet;
        unsigned matches = 1;
        for (unsigned ago = 1; ago <= span; ++ago)
            if (key == history[(history_turn - ago) % HISTORY_SIZE]) ++matches;
        history[history_turn++ % HISTORY_SIZE] = key;
        if (matches >= 3) result = DRAW_REPETITION;
    }

    bot_started = false;
    bot_frames = 0;
}

static void start_match(void)
{
    celebrate_stop();
    board_start(&position, mode);
    if (mode == BOARD_CHESS) {
        ChessControl control = chess_clock.control; /* retry the same time control */
        chess_clock_start(&chess_clock, control);
        chess_history_start(&chess_history, &position, 0);
        board_sync_chess_clock();
    }
    reviewing = false;
    history_turn = 0;
    cursor = mode == BOARD_CHESS ? 52 : 42;
    selected = promotion_square = -1;
    promotion_choice = 0;
    repeated_direction = repeat_wait = 0;
    result = PLAYING;
    have_last = paused = false;
    replay_ready = false;
    log_count = log_scroll = 0;
    log_open = false;
    replay_t = 0;
    clear_animation();
    memset(recent_squares, 0, sizeof(recent_squares));
    mesh_dirty = true;
    prepare_turn();
}

static void play_move(BoardMove move)
{
    if (mode == BOARD_CHESS && step_chess_clock()) return;
    int previous_side = position.side;
    bool continuation = position.chain >= 0;
    bool capture = position.squares[move.to] || (move.flags & (MOVE_PASSANT | MOVE_JUMP));
    if (!continuation) memset(recent_squares, 0, sizeof(recent_squares));
    int first_square = continuation ? last_move.from : move.from;
    recent_squares[move.from] = recent_squares[move.to] = true;
    if (move.flags & MOVE_JUMP)
        recent_squares[(move.from + move.to) / 2] = true;
    if (move.flags & MOVE_PASSANT)
        recent_squares[move.to + 8 * previous_side] = true;
    if (move.flags & MOVE_CASTLE) {
        bool short_side = move.to > move.from;
        int rook = move.from + (short_side ? 3 : -4);
        recent_squares[rook] = recent_squares[move.from + (short_side ? 1 : -1)] = true;
    }
    if (!continuation) memcpy(replay_before, position.squares, sizeof(position.squares));
    int8_t before[BOARD_SQUARES];
    memcpy(before, position.squares, sizeof(before));
    int castle_from = -1, castle_to = -1;
    if (move.flags & MOVE_CASTLE) {
        bool short_side = move.to > move.from;
        castle_from = move.from + (short_side ? 3 : -4);
        castle_to = move.from + (short_side ? 1 : -1);
    }
    {
        /* short algebraic-style text: piece, from, x or -, to */
        static const char *const letters[] = {"", "", "N", "B", "R", "Q", "K", "", "K"};
        char text[14];
        int piece = abs(position.squares[move.from]);
        if (move.flags & MOVE_CASTLE) {
            snprintf(text, sizeof(text), "%s", move.to > move.from ? "O-O" : "O-O-O");
        } else {
            const char *letter = mode == BOARD_CHESS ? letters[piece] : "";
            snprintf(text, sizeof(text), "%s%c%d%c%c%d", letter, 'a' + move.from % 8, 8 - move.from / 8,
                     capture ? 'x' : '-', 'a' + move.to % 8, 8 - move.to / 8);
            if (move.promote) {
                size_t n = strlen(text);
                snprintf(text + n, sizeof(text) - n, "=%s", letters[move.promote]);
            }
        }
        if (continuation && log_count) {
            /* a further jump in the same turn extends the entry */
            char *entry = move_log[log_count - 1].text;
            size_t n = strlen(entry);
            if (n + 3 < sizeof(move_log[0].text))
                snprintf(entry + n, sizeof(move_log[0].text) - n, "x%c%d", 'a' + move.to % 8, 8 - move.to / 8);
        } else {
            log_move(previous_side, text);
        }
    }
    replay_from = first_square;
    replay_to = move.to;
    replay_ready = true;
    replay_t = 0;
    board_play(&position, mode, move);
    if (mode == BOARD_CHESS) {
        chess_clock_moved(&chess_clock, previous_side);
        chess_history_add(&chess_history, &position, move);
        if (reviewing && review_ply < chess_history.first) review_ply = chess_history.first;
    }
    if (!reviewing) start_move_animation(before, position.squares, move.from, move.to, castle_from, castle_to);
    last_move = move;
    last_move.from = first_square;
    have_last = true;
    if (local_players && position.side != previous_side) handoff = true;
    promotion_square = -1;
    selected = local_players || position.side == BOARD_LIGHT ? position.chain : -1;
    if (selected >= 0) cursor = selected;
    mesh_dirty = true;
    prepare_turn();
    /* the sounds wait for the piece to land */
    SoundEffect touch = mode == BOARD_CHESS ? (capture ? SFX_CHESS_TAKE : SFX_CHESS_MOVE)
                                           : (capture ? SFX_CHECKER_TAKE : SFX_CHECKER_MOVE);
    audio_play_after(touch, BOARD_LAND_MS);
    bool human_move = local_players || previous_side == BOARD_LIGHT;
    if (mode == BOARD_CHESS && human_move && (move.flags & MOVE_CASTLE)) achievement_unlock(ACH_CHESS_CASTLE);
    if (mode == BOARD_CHESS && human_move && move.promote) achievement_unlock(ACH_CHESS_PROMOTE);
    if (result != PLAYING && local_players) achievement_unlock(ACH_BOARD_DUEL);
    /* a win: confetti once the piece has landed */
    if (result == PLAYER_WON || (local_players && result == BOT_WON)) {
        const char *how = mode == BOARD_CHESS ? (in_check ? "Checkmate" : "Victory") : "No moves left for the other side";
        if (!local_players) celebrate_start("You win!", how, HOP_FRAMES + 12);
        else celebrate_start(result == PLAYER_WON ? "Player 1 wins!" : "Player 2 wins!", how, HOP_FRAMES + 12);
    }
    if (result == BOT_WON && !local_players)
        celebrate_lose("You lose!", mode == BOARD_CHESS ? (in_check ? "Checkmate" : "The bot wins") : "No moves left for you",
                       HOP_FRAMES + 12);
    if (result == PLAYER_WON && !local_players) {
        achievement_unlock(mode == BOARD_CHESS ? ACH_CHESS_WIN : ACH_CHECKERS_WIN);
        if (mode == BOARD_CHESS && bot_level >= 8) achievement_unlock(ACH_CHESS_MASTER);
    }
    if (result != PLAYING && !(result == BOT_WON && !local_players)) /* a loss: the card's horn */
        audio_play_after(result == PLAYER_WON || (local_players && result == BOT_WON) ? SFX_BOARD_WIN :
                         result == BOT_WON ? SFX_BOARD_LOSS : SFX_DRAW, BOARD_LAND_MS + 150);
    else if (move.promote)
        audio_play_after(SFX_UPGRADE, BOARD_LAND_MS + 60);
    else if (in_check)
        audio_play_after(SFX_CHECK, BOARD_LAND_MS + 60);
}

static void place_bot_move(void)
{
    ++bot_frames;
    if (legal_count == 1) {
        if (bot_frames >= 12) play_move(legal[0]);
        return;
    }
    uint32_t started = sceKernelGetSystemTimeLow();
    if (!bot_started) {
        random_state = random_state * 1664525u + 1013904223u;
        board_bot_start(&position, mode, legal, legal_count, bot_level, random_state,
                        history, HISTORY_SIZE, history_turn);
        bot_started = true;
    }
    bool finished = false;
    /* Keep rendering and input active even during a long search. */
    for (unsigned i = 0; i < 45 && sceKernelGetSystemTimeLow() - started < 2600; ++i)
        if ((finished = board_bot_work(4))) break;
    if ((finished && bot_frames >= 14) || bot_frames >= 24 + 39 * bot_level)
        play_move(board_bot_best_move());
}

static unsigned cursor_direction(Input input)
{
    const unsigned arrows = PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT;
    unsigned dir = input.held & arrows;
    if (!dir || (dir & (dir - 1))) {
        repeated_direction = 0;
        return 0;
    }
    if (dir != repeated_direction) {
        repeated_direction = dir;
        repeat_wait = 15;
        return dir;
    }
    if (repeat_wait && --repeat_wait == 0) {
        repeat_wait = 5;
        return dir;
    }
    return 0;
}

static bool selectable(int square)
{
    for (unsigned i = 0; i < legal_count; ++i)
        if (legal[i].from == square) return true;
    return false;
}

static void confirm_square(void)
{
    if (selected == cursor && position.chain < 0) {
        selected = -1;
        audio_play(SFX_CANCEL);
        return;
    }
    for (unsigned i = 0; i < legal_count; ++i) {
        BoardMove move = legal[i];
        if (move.from != selected || move.to != cursor) continue;
        if (mode == BOARD_CHESS && move.promote) {
            promotion_square = cursor;
            promotion_choice = 0;
        } else {
            play_move(move);
        }
        return;
    }
    if (selectable(cursor)) {
        selected = cursor;
        audio_play(SFX_PICK_UP);
    } else if (result == PLAYING) {
        audio_play(SFX_KNOCK); /* nothing to do there */
    }
}

static void move_cues(uint8_t cues[BOARD_SQUARES])
{
    if (result != PLAYING || (!local_players && position.side != BOARD_LIGHT) || selected < 0) return;
    for (unsigned i = 0; i < legal_count; ++i) {
        BoardMove move = legal[i];
        if (move.from != selected) continue;
        if (move.flags & MOVE_JUMP) {
            cues[move.to] |= CUE_LANDING;
            cues[(move.from + move.to) / 2] |= CUE_CAPTURE;
        } else if (move.flags & MOVE_PASSANT) {
            cues[move.to] |= CUE_LANDING;
            cues[move.to + 8 * position.side] |= CUE_CAPTURE;
        } else {
            cues[move.to] |= position.squares[move.to] ? CUE_CAPTURE : CUE_MOVE;
        }
    }
}

static bool match_finished(void)
{
    return extended() ? table_view()->result != TABLE_LIVE : result != PLAYING;
}

static bool run_ended(void)
{
    return !handoff && !reviewing && match_finished();
}

static void begin_selected(void)
{
    handoff = flipped = reviewing = false;
    camera_dirty = true;
    if (extended()) {
        paused = false;
        repeated_direction = repeat_wait = 0;
        mesh_dirty = true;
        random_state = random_state * 1664525u + 1013904223u;
        table_match_start((TableGame)(game_choice - BOARD_TITLE_XIANGQI), bot_level,
                          random_state, local_players);
        log_count = log_scroll = 0;
        log_open = false;
        replay_ready = false;
        replay_t = 0;
        clear_animation();
    } else {
        mode = game_choice == BOARD_TITLE_CHESS ? BOARD_CHESS : BOARD_CHECKERS;
        start_match();
        audio_music(mode == BOARD_CHESS ? MUSIC_CHESS : MUSIC_CHECKERS);
    }
}

static void open_game(uint32_t seed, Difficulty value)
{
    (void)value;
    random_state = seed ? seed : 1;
    overhead = false;
    chess_clock.control = next_chess_control;
    begin_selected();
}

static int active_side(void)
{
    return extended() ? table_view()->position.side : position.side;
}

static unsigned board_direction(unsigned direction)
{
    if (!flipped) return direction;
    switch (direction) {
    case PSP_CTRL_UP: return PSP_CTRL_DOWN;
    case PSP_CTRL_DOWN: return PSP_CTRL_UP;
    case PSP_CTRL_LEFT: return PSP_CTRL_RIGHT;
    case PSP_CTRL_RIGHT: return PSP_CTRL_LEFT;
    default: return 0;
    }
}

static bool step_chess_clock(void)
{
    uint32_t now = sceKernelGetSystemTimeLow();
    uint32_t elapsed = now - clock_tick;
    clock_tick = now;
    if (paused || handoff || result != PLAYING || !chess_clock_tick(&chess_clock, position.side, elapsed)) return false;
    int winner = -position.side;
    result = !chess_can_win_on_time(&position, winner) ? DRAW_TIMEOUT :
             winner == BOARD_LIGHT ? PLAYER_WON : BOT_WON;
    selected = promotion_square = -1;
    check_square = -1;
    memset(threatened, 0, sizeof(threatened));
    clear_animation();
    bot_started = log_open = false;
    mesh_dirty = true;
    audio_play(result == DRAW_TIMEOUT ? SFX_DRAW : winner == BOARD_LIGHT || local_players ? SFX_BOARD_WIN : SFX_BOARD_LOSS);
    return true;
}

/* Review reads snapshots only. A bot can finish its turn behind the review,
 * and the live clock keeps running on the actual side to move. */
static bool step_chess_review(Input input)
{
    if (reviewing && (input.pressed & (PSP_CTRL_RTRIGGER | PSP_CTRL_CIRCLE))) {
        reviewing = false;
        repeated_direction = 0;
        audio_play(SFX_CONFIRM);
        return true;
    }
    if (input.pressed & PSP_CTRL_LTRIGGER) {
        unsigned at = reviewing ? review_ply : chess_history.last;
        if (chess_history.ready && at > chess_history.first) {
            review_ply = at - 1;
            reviewing = true;
            log_open = false;
            clear_animation();
            audio_play(SFX_MENU);
        }
        return true;
    }
    if (!reviewing) return false;

    unsigned direction = cursor_direction(input);
    if ((direction & PSP_CTRL_LEFT) && review_ply > chess_history.first) --review_ply;
    if ((direction & PSP_CTRL_RIGHT) && review_ply < chess_history.last) ++review_ply;
    if (review_ply == chess_history.last) {
        reviewing = false;
        repeated_direction = 0;
    }
    return true;
}

static void step(Input input)
{
    if (game_choice == BOARD_TITLE_CHESS) {
        if (step_chess_clock()) return;
        if (!paused && !(input.pressed & PSP_CTRL_START) && step_chess_review(input)) {
            if (reviewing && !handoff && result == PLAYING && !local_players &&
                (position.side == BOARD_DARK || board_autoplay)) place_bot_move();
            return;
        }
        if (reviewing && match_finished()) return;
    }
    if (run_ended()) {
        if (input.pressed & PSP_CTRL_CROSS) begin_selected();
        return;
    }
    if (input.pressed & PSP_CTRL_START) {
        paused = !paused;
        return;
    }
    if (paused) return;
    if (handoff) {
        if (input.pressed & PSP_CTRL_CROSS) {
            handoff = false;
            bool back = active_side() == BOARD_DARK;
            camera_dirty |= flipped != back;
            flipped = back;
            if (extended()) table_reveal_turn();
            else cursor = last_move.to;
            repeat_wait = 0;
            repeated_direction = input.held & (PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT);
            mesh_dirty = true;
            audio_play(SFX_CONFIRM);
        }
        return;
    }
    PERF_PLAY_STEP();

    if (replay_t) {
        /* any button skips the replay; it never eats a move */
        if (++replay_t > REPLAY_FRAMES || (input.pressed & ~PSP_CTRL_LTRIGGER)) replay_t = 0;
        mesh_dirty = true;
        if (replay_t) return;
    }
    if (input.pressed & PSP_CTRL_SELECT) {
        log_open = !log_open;
        log_scroll = 0;
        audio_play(SFX_MENU);
        return;
    }
    if (log_open) {
        unsigned direction = cursor_direction(input);
        unsigned visible = 13;
        if ((direction & PSP_CTRL_UP) && log_scroll + visible < log_count) ++log_scroll;
        if ((direction & PSP_CTRL_DOWN) && log_scroll) --log_scroll;
        if (input.pressed & PSP_CTRL_CIRCLE) { log_open = false; audio_play(SFX_CANCEL); }
        if (!(input.pressed & PSP_CTRL_LTRIGGER)) return;
        log_open = false;
    }
    if (game_choice != BOARD_TITLE_CHESS && (input.pressed & PSP_CTRL_LTRIGGER) && replay_ready) {
        clear_animation();
        replay_t = 1;
        mesh_dirty = true;
        audio_play(SFX_MENU);
        return;
    }

    if (input.pressed & PSP_CTRL_TRIANGLE) {
        overhead = !overhead;
        camera_dirty = true;
        audio_play(SFX_MENU);
    }
#ifdef __3DS__
    /* a tap on the lower screen's board: go there and press A */
    int tapped = mini_board_tap();
    if (tapped >= 0 && (extended() || promotion_square < 0)) { /* the promotion choice is chess's alone */
        if (extended()) table_match_set_cursor(tapped);
        else cursor = tapped;
        input.pressed |= PSP_CTRL_CROSS;
        mesh_dirty = true;
    }
#endif
    /* A bot waits for the last move to finish landing (and, in Reversi,
     * for every disc to turn) before it answers. */
    if (anim_t && !local_players && !match_finished() && (active_side() < 0 || board_autoplay)) return;
    if (extended()) {
        int previous_side = active_side();
        const TableView *view = table_view();
        int8_t before[TABLE_MAX];
        memcpy(before, view->position.cells, sizeof(before));
        bool had_last = view->have_last;
        TableMove previous_last = view->last;
        int mover = view->position.side;
        if (table_match_step(input, board_direction(cursor_direction(input)))) mesh_dirty = true;
        if (view->have_last && (!had_last || memcmp(&previous_last, &view->last, sizeof(TableMove)) ||
                                memcmp(before, view->position.cells, sizeof(before)))) {
            TableGame game = view->game;
            int w = table_width(game), h = table_height(game);
            TableMove m = view->last;
            char text[14];
            if (m.to >= TABLE_MAX) snprintf(text, sizeof(text), "Pass");
            else if (m.from == TABLE_DROP)
                snprintf(text, sizeof(text), "%s*%c%d", table_piece_symbol(game, m.piece ? m.piece : view->position.cells[m.to]),
                         'a' + m.to % w, h - m.to / w);
            else if (m.from >= TABLE_MAX)
                snprintf(text, sizeof(text), "%c%d", 'a' + m.to % w, h - m.to / w);
            else
                snprintf(text, sizeof(text), "%s%c%d%c%c%d",
                         game == XIANGQI || game == SHOGI ? table_piece_symbol(game, before[m.from]) : "",
                         'a' + m.from % w, h - m.from / w, before[m.to] ? 'x' : '-', 'a' + m.to % w, h - m.to / w);
            log_move(mover, text);
        }
        bool moved = view->have_last && view->last.to < TABLE_MAX &&
                     (!had_last || memcmp(&previous_last, &view->last, sizeof(TableMove)) ||
                      memcmp(before, view->position.cells, sizeof(before)));
        if (moved && memcmp(before, view->position.cells, sizeof(before))) {
            start_move_animation(before, view->position.cells,
                                 view->last.from < TABLE_MAX ? view->last.from : -1, view->last.to, -1, -1);
            memcpy(replay_before, before, sizeof(before));
            replay_from = view->last.from < TABLE_MAX ? view->last.from : -1;
            replay_to = view->last.to;
            replay_ready = true;
        }
        if (local_players && active_side() != previous_side) handoff = true;
        return;
    }
    if (!local_players && (position.side == BOARD_DARK || board_autoplay)) {
        place_bot_move();
        return;
    }

    unsigned direction = cursor_direction(input);
    if (promotion_square >= 0) {
        if (direction & PSP_CTRL_LEFT) promotion_choice = (promotion_choice + 3) % 4;
        if (direction & PSP_CTRL_RIGHT) promotion_choice = (promotion_choice + 1) % 4;
        if (input.pressed & PSP_CTRL_CIRCLE) promotion_square = -1;
        if (promotion_square >= 0 && (input.pressed & PSP_CTRL_CROSS)) {
            for (unsigned i = 0; i < legal_count; ++i) {
                BoardMove move = legal[i];
                if (move.from == selected && move.to == promotion_square &&
                    move.promote == promotions[promotion_choice]) {
                    play_move(move);
                    return;
                }
            }
        }
        return;
    }

    direction = board_direction(direction);
    int x = cursor % 8, y = cursor / 8;
    if ((direction & PSP_CTRL_LEFT) && x > 0) --x;
    if ((direction & PSP_CTRL_RIGHT) && x < 7) ++x;
    if ((direction & PSP_CTRL_UP) && y > 0) --y;
    if ((direction & PSP_CTRL_DOWN) && y < 7) ++y;
    int next_cursor = y * 8 + x;
    if (cursor != next_cursor || (input.pressed & (PSP_CTRL_CROSS | PSP_CTRL_CIRCLE))) mesh_dirty = true;
    cursor = next_cursor;
    if ((input.pressed & PSP_CTRL_CIRCLE) && position.chain < 0 && selected >= 0) {
        selected = -1;
        audio_play(SFX_CANCEL);
    }
    if (input.pressed & PSP_CTRL_CROSS) confirm_square();
}

static DrawPoint project(Point3 point)
{
    if (flipped) {
        point.x = -point.x;
        point.z = -point.z;
    }
    bool angled = !extended() && mode == BOARD_CHECKERS && !overhead;
    float x = angled ? point.x * .995f - point.z * .10f : point.x;
    float z = angled ? point.z * .995f + point.x * .10f : point.z;
    float rise = overhead ? .84f : angled ? .68f : .72f;
    float slope = overhead ? .32f : angled ? .60f : .55f;
    float scale = (overhead ? 444.f : angled ? 430.f : 451.f) /
                  (13.0f + z * slope - point.y * rise);
    return (DrawPoint){BOARD_VIEW_W / 2 + 2 + x * scale, 120 - (z * rise + point.y * slope) * scale};
}

static bool visible_face(DrawPoint a, DrawPoint b, DrawPoint c)
{
    return (b.x - a.x) * (c.y - a.y) < (b.y - a.y) * (c.x - a.x);
}

static void colored_triangle(DrawPoint a, DrawPoint b, DrawPoint c, Color ca, Color cb, Color cc)
{
    if (mesh->count < mesh->capacity)
        mesh->buffers[mesh->slot][mesh->count++] = (DrawTriangle){{draw_vertex(a, ca), draw_vertex(b, cb), draw_vertex(c, cc)}};
}

static void triangle(DrawPoint a, DrawPoint b, DrawPoint c, Color color, bool cull)
{
    if (!cull || visible_face(a, b, c)) colored_triangle(a, b, c, color, color, color);
}

static void quad(Point3 a, Point3 b, Point3 c, Point3 d, Color color, bool cull)
{
    DrawPoint pa = project(a), pb = project(b), pc = project(c), pd = project(d);
    triangle(pa, pb, pc, color, cull);
    triangle(pa, pc, pd, color, cull);
}

static void surface(float x0, float z0, float x1, float z1, float y, Color color)
{
    quad((Point3){x0, y, z0}, (Point3){x1, y, z0}, (Point3){x1, y, z1},
         (Point3){x0, y, z1}, color, false);
}

static Color mix(Color a, Color b, float fraction)
{
    int weight = (int)(fraction * 32 + .5f), inverse = 32 - weight;
    unsigned r = ((a & 31) * inverse + (b & 31) * weight + 16) >> 5;
    unsigned g = (((a >> 5 & 63) * inverse + (b >> 5 & 63) * weight + 16) >> 5);
    unsigned blue = ((a >> 11) * inverse + (b >> 11) * weight + 16) >> 5;
    return (Color)(r | g << 5 | blue << 11);
}

static void graded_quad(Point3 a, Point3 b, Point3 c, Point3 d, Color ca, Color cb, Color cc, Color cd,
                        bool cull)
{
    DrawPoint pa = project(a), pb = project(b), pc = project(c), pd = project(d);
    if (!cull || visible_face(pa, pb, pc)) colored_triangle(pa, pb, pc, ca, cb, cc);
    if (!cull || visible_face(pa, pc, pd)) colored_triangle(pa, pc, pd, ca, cc, cd);
}

static void rim(float outer, float inner, float height, Color color)
{
    surface(-outer, -outer, outer, -inner, height, color);
    surface(-outer, inner, outer, outer, height, color);
    surface(-outer, -inner, -inner, inner, height, color);
    surface(inner, -inner, outer, inner, height, color);
}

static const float circle[RING_SIDES][2] = {
    {1,0}, {.866f,.5f}, {.5f,.866f}, {0,1}, {-.5f,.866f}, {-.866f,.5f},
    {-1,0}, {-.866f,-.5f}, {-.5f,-.866f}, {0,-1}, {.5f,-.866f}, {.866f,-.5f}
};
/* Sixteenths of a turn, for the rook's battlements and the queen's coronet,
 * which keep their old proportions. */
static const float sixteenths[16][2] = {
    {1,0}, {.924f,.383f}, {.707f,.707f}, {.383f,.924f}, {0,1},
    {-.383f,.924f}, {-.707f,.707f}, {-.924f,.383f}, {-1,0},
    {-.924f,-.383f}, {-.707f,-.707f}, {-.383f,-.924f}, {0,-1},
    {.383f,-.924f}, {.707f,-.707f}, {.924f,-.383f}
};

/* 1 normally; a disc turning over is drawn narrower, edge-on at 0. */
static float ring_squash = 1;
/* Squash and stretch for a piece being drawn: heights scale by piece_tall
 * about its foot, widths by piece_wide about its axis. */
static float piece_tall = 1, piece_wide = 1;
static Point3 piece_foot;

static Point3 stretched(Point3 p)
{
    if (piece_tall == 1 && piece_wide == 1) return p;
    return (Point3){piece_foot.x + (p.x - piece_foot.x) * piece_wide, piece_foot.y + (p.y - piece_foot.y) * piece_tall,
                    piece_foot.z + (p.z - piece_foot.z) * piece_wide};
}

static Point3 ring_point(Point3 center, Ring ring, unsigned index)
{
    return stretched((Point3){center.x + ring.radius * ring_squash * circle[index][0], center.y + ring.height,
                              center.z + ring.radius * circle[index][1]});
}

/* ---- blended marks: glows, soft shadows, halos ---- */

static void blend_triangle(BoardMesh *layer, DrawPoint a, DrawPoint b, DrawPoint c,
                           Color ca, float aa, Color cb, float ab, Color cc, float ac)
{
    if (layer->count < layer->capacity)
        layer->buffers[layer->slot][layer->count++] = (DrawTriangle){{draw_vertex_alpha(a, ca, aa),
            draw_vertex_alpha(b, cb, ab), draw_vertex_alpha(c, cc, ac)}};
}

/* An ellipse lying on the board at height y, fading from `inner` alpha at
 * the centre to `outer` at the rim. stretch lengthens it along (dx, dz). */
static void glow_disk(BoardMesh *layer, Point3 c, float radius, Color color, float inner, float outer,
                      float dx, float dz, float stretch)
{
    DrawPoint mid = project(c), first = {0, 0}, previous = {0, 0};
    for (unsigned i = 0; i <= RING_SIDES; ++i) {
        unsigned k = i % RING_SIDES;
        float u = circle[k][0], v = circle[k][1];
        float along = u * dx + v * dz;
        float grow = along > 0 ? 1 + stretch * along : 1;
        DrawPoint p = project((Point3){c.x + u * radius * grow, c.y, c.z + v * radius * grow});
        if (i) blend_triangle(layer, mid, previous, p, color, inner, color, outer, color, outer);
        else first = p;
        previous = p;
    }
    (void)first;
}

/* A ring on the board, brightest midway between its edges. */
static void glow_ring(BoardMesh *layer, Point3 c, float inner, float outer, Color color, float alpha)
{
    float middle = (inner + outer) * .5f;
    for (unsigned i = 0; i < RING_SIDES; ++i) {
        unsigned j = (i + 1) % RING_SIDES;
        DrawPoint in_i = project((Point3){c.x + inner * circle[i][0], c.y, c.z + inner * circle[i][1]});
        DrawPoint in_j = project((Point3){c.x + inner * circle[j][0], c.y, c.z + inner * circle[j][1]});
        DrawPoint mid_i = project((Point3){c.x + middle * circle[i][0], c.y, c.z + middle * circle[i][1]});
        DrawPoint mid_j = project((Point3){c.x + middle * circle[j][0], c.y, c.z + middle * circle[j][1]});
        DrawPoint out_i = project((Point3){c.x + outer * circle[i][0], c.y, c.z + outer * circle[i][1]});
        DrawPoint out_j = project((Point3){c.x + outer * circle[j][0], c.y, c.z + outer * circle[j][1]});
        blend_triangle(layer, in_i, mid_i, mid_j, color, 0, color, alpha, color, alpha);
        blend_triangle(layer, in_i, mid_j, in_j, color, 0, color, alpha, color, 0);
        blend_triangle(layer, mid_i, out_i, out_j, color, alpha, color, 0, color, 0);
        blend_triangle(layer, mid_i, out_j, mid_j, color, alpha, color, 0, color, alpha);
    }
}

/* A flat rectangle on the board with one alpha. */
static void blend_rect(BoardMesh *layer, float x0, float z0, float x1, float z1, Color color, float alpha)
{
    DrawPoint a = project((Point3){x0, 0, z0}), b = project((Point3){x1, 0, z0});
    DrawPoint c = project((Point3){x1, 0, z1}), d = project((Point3){x0, 0, z1});
    blend_triangle(layer, a, b, c, color, alpha, color, alpha, color, alpha);
    blend_triangle(layer, a, c, d, color, alpha, color, alpha, color, alpha);
}

/* Corner brackets around a cell of half-size (hx, hz). */
static void corner_brackets(BoardMesh *layer, Point3 c, float hx, float hz, float arm, float t,
                            Color color, float alpha)
{
    for (int sx = -1; sx <= 1; sx += 2) {
        for (int sz = -1; sz <= 1; sz += 2) {
            float x = c.x + sx * hx, z = c.z + sz * hz;
            float x0 = sx < 0 ? x : x - arm, z0 = sz < 0 ? z : z - t;
            blend_rect(layer, x0, z0, x0 + arm, z0 + t, color, alpha);
            x0 = sx < 0 ? x : x - t;
            z0 = sz < 0 ? z + t : z - arm;
            blend_rect(layer, x0, z0, x0 + t, sz < 0 ? z + arm : z - t, color, alpha);
        }
    }
}

/* Where the light comes from: shadows fall away from it, to the right and
 * back of the board as the player sees it. */
static void shadow_direction(float *dx, float *dz)
{
    /* to the right and a little toward the player, where the pieces do
     * not hide it */
    *dx = flipped ? -.93f : .93f;
    *dz = flipped ? .36f : -.36f;
}

/* A shadow blob: dense through most of its body, softening at the rim. */
static void shadow_blob(BoardMesh *layer, Point3 c, float radius, Color color, float alpha,
                        float dx, float dz, float stretch)
{
    DrawPoint mid = project(c), inner_prev = {0, 0}, outer_prev = {0, 0};
    for (unsigned i = 0; i <= RING_SIDES; ++i) {
        unsigned k = i % RING_SIDES;
        float u = circle[k][0], v = circle[k][1];
        float along = u * dx + v * dz;
        float grow = radius * (along > 0 ? 1 + stretch * along : 1);
        DrawPoint in = project((Point3){c.x + u * grow * .55f, c.y, c.z + v * grow * .55f});
        DrawPoint out = project((Point3){c.x + u * grow, c.y, c.z + v * grow});
        if (i) {
            blend_triangle(layer, mid, inner_prev, in, color, alpha, color, alpha * .85f, color, alpha * .85f);
            blend_triangle(layer, inner_prev, outer_prev, out, color, alpha * .85f, color, 0, color, 0);
            blend_triangle(layer, inner_prev, out, in, color, alpha * .85f, color, 0, color, alpha * .85f);
        }
        inner_prev = in;
        outer_prev = out;
    }
}

/* A soft shadow under a piece of the given radius and height: dark and
 * tight at the foot, with a fainter cast shadow trailing away from the
 * light. lift raises the piece, which spreads and fades the shadow. */
static void soft_shadow(BoardMesh *layer, Point3 c, float radius, float height, float lift)
{
    static const Color ink = RGB(18, 10, 4);
    float dx, dz;
    shadow_direction(&dx, &dz);
    float fade = 1 / (1 + lift * 3.2f), spread = 1 + lift * .7f;
    float reach = .1f + .3f * height + lift * .35f;
    Point3 cast = {c.x + dx * reach * .5f, 0, c.z + dz * reach * .5f};
    shadow_blob(layer, cast, radius * 1.02f * spread, ink, .5f * fade, dx, dz, reach * 1.5f);
    /* tall pieces also darken the board right at their foot */
    if (lift < .02f && height > .5f) shadow_blob(layer, (Point3){c.x, 0, c.z}, radius * 1.04f, ink, .38f, 0, 0, 0);
}

/* A chess piece's shadow: the outline of its foot and of its head as the
 * light casts it across the board, joined into one shape (the hull of the
 * two circles), dark near the foot and fading and softening toward the
 * tip, plus a tight dark band where the foot meets the board. */
static void piece_shadow(BoardMesh *layer, Point3 c, float foot, float head, float height, float lift)
{
    static const Color ink = RGB(14, 8, 4);
    float dx, dz;
    shadow_direction(&dx, &dz);
    const float length = .62f;
    float fade = 1 / (1 + lift * 2.6f);
    Point3 a = {c.x + dx * lift * length, 0, c.z + dz * lift * length};
    Point3 b = {a.x + dx * height * length, 0, a.z + dz * height * length};
    float reach = height * length;
    Point3 rim[RING_SIDES], edge[RING_SIDES];
    float alpha[RING_SIDES];
    for (unsigned i = 0; i < RING_SIDES; ++i) {
        float u = circle[i][0], v = circle[i][1];
        float sa = a.x * u + a.z * v + foot, sb = b.x * u + b.z * v + head;
        Point3 p = sa >= sb ? (Point3){a.x + u * foot, 0, a.z + v * foot} : (Point3){b.x + u * head, 0, b.z + v * head};
        float t = reach > 0 ? ((p.x - a.x) * dx + (p.z - a.z) * dz) / (reach + head) : 0;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        float soft = .05f + .16f * t + lift * .2f;
        rim[i] = p;
        edge[i] = (Point3){p.x + u * soft, 0, p.z + v * soft};
        alpha[i] = .5f * fade * (1 - .55f * t);
    }
    Point3 mid = {(a.x + b.x) * .5f, 0, (a.z + b.z) * .5f};
    DrawPoint pm = project(mid);
    float am = .5f * fade * .8f;
    for (unsigned i = 0; i < RING_SIDES; ++i) {
        unsigned j = (i + 1) % RING_SIDES;
        DrawPoint ri = project(rim[i]), rj = project(rim[j]), ei = project(edge[i]), ej = project(edge[j]);
        blend_triangle(layer, pm, ri, rj, ink, am, ink, alpha[i], ink, alpha[j]);
        blend_triangle(layer, ri, ei, ej, ink, alpha[i], ink, 0, ink, 0);
        blend_triangle(layer, ri, ej, rj, ink, alpha[i], ink, 0, ink, alpha[j]);
    }
    /* contact shadow: the board darkens right where the foot stands */
    if (lift < .3f) {
        float strength = .55f * (1 - lift / .3f);
        float inner = foot * .85f, outer = foot * 1.22f;
        for (unsigned i = 0; i < RING_SIDES; ++i) {
            unsigned j = (i + 1) % RING_SIDES;
            DrawPoint ii = project((Point3){c.x + inner * circle[i][0], 0, c.z + inner * circle[i][1]});
            DrawPoint ij = project((Point3){c.x + inner * circle[j][0], 0, c.z + inner * circle[j][1]});
            DrawPoint oi = project((Point3){c.x + outer * circle[i][0], 0, c.z + outer * circle[i][1]});
            DrawPoint oj = project((Point3){c.x + outer * circle[j][0], 0, c.z + outer * circle[j][1]});
            blend_triangle(layer, ii, oi, oj, ink, strength, ink, 0, ink, 0);
            blend_triangle(layer, ii, oj, ij, ink, strength, ink, 0, ink, strength);
        }
    }
}

static void round_top(Point3 center, Ring ring, Color color)
{
    DrawPoint first = project(ring_point(center, ring, 0));
    DrawPoint last = project(ring_point(center, ring, 1));
    const unsigned sides = RING_SIDES;
    for (unsigned i = 2; i < sides; ++i) {
        DrawPoint next = project(ring_point(center, ring, i));
        triangle(first, last, next, color, false);
        last = next;
    }
}

static Color piece_color(int side, unsigned shade)
{
    static const Color ivory[] = {
        RGB(104,80,56), RGB(160,132,100), RGB(212,190,156), RGB(240,228,204), RGB(255,251,240)
    };
    static const Color walnut[] = {
        RGB(24,15,12), RGB(46,30,23), RGB(76,51,37), RGB(116,82,58), RGB(178,140,104)
    };
    static const Color red[] = {
        RGB(55,13,17), RGB(98,22,24), RGB(154,36,32), RGB(194,53,42), RGB(235,108,77)
    };
    static const Color charcoal[] = {
        RGB(21,22,25), RGB(37,40,46), RGB(66,67,73), RGB(99,101,105), RGB(144,145,146)
    };
    if (mode == BOARD_CHECKERS) return side == BOARD_LIGHT ? red[shade] : charcoal[shade];
    return side == BOARD_LIGHT ? ivory[shade] : walnut[shade];
}

static void ring_normal(const Ring *rings, unsigned count, unsigned row, float *radial, float *up)
{
    Ring below = rings[row ? row - 1 : row];
    Ring above = rings[row + 1 < count ? row + 1 : row];
    float dy = above.height - below.height;
    float dr = below.radius - above.radius;
    float length = sqrtf(dy * dy + dr * dr);
    *radial = dy / length;
    *up = dr / length;
}

static float ring_light_toward(float u, float v, float radial, float up)
{
    float across = -.54f * u - .48f * v;
    if (flipped) across = -across;
    float diffuse = fmaxf(0, radial * across + .69f * up);
    return diffuse * (.79f + .21f * diffuse);
}

static float ring_light(unsigned i, float radial, float up)
{
    return ring_light_toward(circle[i][0], circle[i][1], radial, up);
}

static Color turned_color(int side, float light)
{
    /* ivory gets the wider range: deep amber in shade, near white in the light */
    float shade = side == BOARD_LIGHT ? .25f + light * 3.74f : .47f + light * 3.45f;
    unsigned floor = (unsigned)shade;
    return mix(piece_color(side, floor), piece_color(side, floor + 1), shade - floor);
}

static void ring_band(const DrawPoint low[RING_SIDES], const DrawPoint high[RING_SIDES],
                      const Color lower[RING_SIDES], const Color upper[RING_SIDES])
{
    for (unsigned i = 0; i < RING_SIDES; ++i) {
        unsigned j = (i + 1) % RING_SIDES;
        if (visible_face(low[i], low[j], high[j]))
            colored_triangle(low[i], low[j], high[j], lower[i], lower[j], upper[j]);
        if (visible_face(low[i], high[j], high[i]))
            colored_triangle(low[i], high[j], high[i], lower[i], upper[j], upper[i]);
    }
}

static void shaded_top(Point3 center, Ring ring, const Color rim_colors[RING_SIDES], Color fill)
{
    center.y += ring.height;
    DrawPoint mid = project(stretched(center));
    ring.height = 0;
    DrawPoint first = project(ring_point(center, ring, 0));
    DrawPoint previous = first;
    for (unsigned i = 1; i < RING_SIDES; ++i) {
        DrawPoint next = project(ring_point(center, ring, i));
        colored_triangle(mid, previous, next, fill, rim_colors[i - 1], rim_colors[i]);
        previous = next;
    }
    colored_triangle(mid, previous, first, fill, rim_colors[RING_SIDES - 1], rim_colors[0]);
}

/* A turned body's colours depend on its profile, side, the board's
 * orientation and the game, never on where it stands, so each is worked out
 * once and kept: rebuilding the pieces (every frame while one moves) then
 * only has to project points. */
enum { TURNED_ROWS = 18, TURNED_KEPT = 24 };
typedef struct {
    const Ring *rings;
    int8_t side;
    bool flipped;
    uint8_t mode, count;
    Color rows[TURNED_ROWS][RING_SIDES], top[RING_SIDES], fill;
} TurnedColors;

static const TurnedColors *turned_colors(const Ring *rings, unsigned count, int side)
{
    static TurnedColors kept[TURNED_KEPT];
    static unsigned used, next;
    for (unsigned k = 0; k < used; ++k) {
        const TurnedColors *t = &kept[k];
        if (t->rings == rings && t->side == side && t->flipped == flipped && t->mode == (uint8_t)mode &&
            t->count == count)
            return t;
    }
    TurnedColors *t = &kept[used < TURNED_KEPT ? used++ : next++ % TURNED_KEPT];
    *t = (TurnedColors){rings, (int8_t)side, flipped, (uint8_t)mode, (uint8_t)count, {{0}}, {0}, 0};
    for (unsigned row = 0; row < count && row < TURNED_ROWS; ++row) {
        float radial, up;
        ring_normal(rings, count, row, &radial, &up);
        /* the foot sits in its own shade */
        float foot = rings[row].height < .08f ? .42f * (1 - rings[row].height / .08f) : 0;
        for (unsigned i = 0; i < RING_SIDES; ++i) {
            float light = ring_light(i, radial, up);
            /* undersides of collars and the mitre sit in their own shade */
            if (up < -.15f) light *= .62f;
            Color c = turned_color(side, row == 0 ? light * .57f : light);
            /* a tight lacquer highlight where the surface faces the light,
             * with a broader sheen around it */
            float spec = light > .7f ? (light - .7f) / .3f : 0;
            float sheen_amount = light > .5f ? (light - .5f) * 2 : 0;
            Color hot = side == BOARD_LIGHT ? RGB(255,253,244) : RGB(236,206,170);
            if (sheen_amount > 0) c = mix(c, hot, sheen_amount * sheen_amount * .22f);
            if (spec > 0) c = mix(c, hot, spec * spec * .75f);
            /* light from behind catches the outline, so the piece stands off the board */
            float side_on = fabsf(circle[i][0]);
            float rim_light = side_on * side_on * side_on * side_on * (up > -.3f ? 1 : 0);
            /* (ivory is already light: a rim would wash out its shaded side) */
            if (rim_light > .2f && side != BOARD_LIGHT) c = mix(c, RGB(150,112,82), (rim_light - .2f) * .45f);
            if (foot > 0) c = mix(c, piece_color(side, 0), foot);
            t->rows[row][i] = c;
        }
    }
    unsigned last = (count < TURNED_ROWS ? count : TURNED_ROWS) - 1;
    for (unsigned i = 0; i < RING_SIDES; ++i) t->top[i] = mix(t->rows[last][i], piece_color(side, 4), .52f);
    t->fill = mix(piece_color(side, 3), piece_color(side, 4), .74f);
    return t;
}

static void turned(Point3 center, const Ring *rings, unsigned count, int side)
{
    const TurnedColors *colors = turned_colors(rings, count, side);
    if (count > TURNED_ROWS) count = TURNED_ROWS;
    DrawPoint low[RING_SIDES], high[RING_SIDES];
    for (unsigned row = 0; row < count; ++row) {
        for (unsigned i = 0; i < RING_SIDES; ++i) high[i] = project(ring_point(center, rings[row], i));
        if (row) ring_band(low, high, colors->rows[row - 1], colors->rows[row]);
        memcpy(low, high, sizeof(low));
    }
    shaded_top(center, rings[count - 1], colors->top, colors->fill);
}

/* Raised teeth around a rim, part of the turned body: count teeth, each
 * span sixteenths of a turn wide, between radii inner and outer, from y0
 * up to y1. */
static DrawPoint tooth_point(Point3 center, float height, float radius, unsigned i)
{
    return project(stretched((Point3){center.x + radius * ring_squash * sixteenths[i][0], center.y + height,
                                      center.z + radius * sixteenths[i][1]}));
}

static void crenels(Point3 center, unsigned count, unsigned span, float inner, float outer, float y0, float y1, int side)
{
    unsigned step = 16 / count;
    Color top = mix(piece_color(side, 3), piece_color(side, 4), .7f);
    for (unsigned t = 0; t < count; ++t) {
        unsigned first = t * step;
        for (unsigned k = 0; k < span; ++k) {
            unsigned i = (first + k) % 16, j = (i + 1) % 16;
            DrawPoint ob_i = tooth_point(center, y0, outer, i), ob_j = tooth_point(center, y0, outer, j);
            DrawPoint ot_i = tooth_point(center, y1, outer, i), ot_j = tooth_point(center, y1, outer, j);
            DrawPoint ib_i = tooth_point(center, y0, inner, i), ib_j = tooth_point(center, y0, inner, j);
            DrawPoint it_i = tooth_point(center, y1, inner, i), it_j = tooth_point(center, y1, inner, j);
            float ui = sixteenths[i][0], vi = sixteenths[i][1], uj = sixteenths[j][0], vj = sixteenths[j][1];
            Color wall_i = turned_color(side, ring_light_toward(ui, vi, 1, 0));
            Color wall_j = turned_color(side, ring_light_toward(uj, vj, 1, 0));
            Color in_i = turned_color(side, ring_light_toward(ui, vi, -1, 0) * .7f);
            Color in_j = turned_color(side, ring_light_toward(uj, vj, -1, 0) * .7f);
            if (visible_face(ob_i, ob_j, ot_j)) colored_triangle(ob_i, ob_j, ot_j, wall_i, wall_j, wall_j);
            if (visible_face(ob_i, ot_j, ot_i)) colored_triangle(ob_i, ot_j, ot_i, wall_i, wall_j, wall_i);
            if (visible_face(ib_j, ib_i, it_i)) colored_triangle(ib_j, ib_i, it_i, in_j, in_i, in_i);
            if (visible_face(ib_j, it_i, it_j)) colored_triangle(ib_j, it_i, it_j, in_j, in_i, in_j);
            colored_triangle(ot_i, ot_j, it_j, top, top, top);
            colored_triangle(ot_i, it_j, it_i, top, top, top);
        }
        /* the two cut ends of the tooth */
        unsigned ends[2] = {first, (first + span) % 16};
        for (unsigned e = 0; e < 2; ++e) {
            unsigned i = ends[e];
            DrawPoint a = tooth_point(center, y0, inner, i), b = tooth_point(center, y0, outer, i);
            DrawPoint c = tooth_point(center, y1, outer, i), d = tooth_point(center, y1, inner, i);
            Color end = piece_color(side, e ? 2 : 3);
            colored_triangle(a, b, c, end, end, end);
            colored_triangle(a, c, d, end, end, end);
        }
    }
}

static void block(Point3 p, float half_x, float half_z, float height, int side)
{
    float x0 = p.x - half_x, x1 = p.x + half_x, z0 = p.z - half_z, z1 = p.z + half_z;
    float y0 = p.y, y1 = p.y + height;
    Point3 a = stretched((Point3){x0,y0,z0}), b = stretched((Point3){x1,y0,z0});
    Point3 c = stretched((Point3){x1,y0,z1}), d = stretched((Point3){x0,y0,z1});
    Point3 e = stretched((Point3){x0,y1,z0}), f = stretched((Point3){x1,y1,z0});
    Point3 g = stretched((Point3){x1,y1,z1}), h = stretched((Point3){x0,y1,z1});
    /* the near and far faces, whichever way the board faces */
    quad(a, b, f, e, piece_color(side, 2), true);
    quad(c, d, h, g, piece_color(side, 2), true);
    quad(d, a, e, h, piece_color(side, 3), true);
    quad(b, c, g, f, piece_color(side, 1), true);
    quad(e, f, g, h, piece_color(side, 4), false);
}

/* The knight: a carved head in profile (nose toward -x), with flat
 * cheeks, a sharp chamfer round the outline and square-cut sides, every
 * face lit from its own normal. */
static const float knight_outline[][2] = {
    {-.24f,.19f}, {.22f,.19f}, {.25f,.31f}, {.23f,.43f}, {.30f,.54f}, {.32f,.66f},
    {.27f,.78f}, {.18f,.88f}, {.16f,1.0f}, {.10f,.93f}, {.04f,1.01f}, {-.02f,.91f},
    {-.14f,.86f}, {-.26f,.78f}, {-.35f,.68f}, {-.37f,.60f}, {-.31f,.55f}, {-.17f,.55f},
    {-.05f,.60f}, {-.10f,.48f}, {-.17f,.37f}, {-.22f,.27f}
};
enum { KNIGHT_POINTS = sizeof(knight_outline) / sizeof(knight_outline[0]) };

/* The cheek as triangles (ear clipping), worked out once. */
static uint8_t knight_tris[KNIGHT_POINTS - 2][3];
static float knight_inset[KNIGHT_POINTS][2], knight_normal[KNIGHT_POINTS][2];

static float cross2(const float a[2], const float b[2], const float c[2])
{
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
}

static void prepare_knight(void)
{
    static bool ready;
    if (ready) return;
    ready = true;
    const unsigned n = KNIGHT_POINTS;
    float area = 0;
    for (unsigned i = 0; i < n; ++i) {
        unsigned j = (i + 1) % n;
        area += knight_outline[i][0] * knight_outline[j][1] - knight_outline[j][0] * knight_outline[i][1];
    }
    float turn = area > 0 ? 1 : -1;
    /* outward normal of each edge i -> i+1 */
    for (unsigned i = 0; i < n; ++i) {
        unsigned j = (i + 1) % n;
        float ex = knight_outline[j][0] - knight_outline[i][0], ey = knight_outline[j][1] - knight_outline[i][1];
        float l = sqrtf(ex * ex + ey * ey);
        knight_normal[i][0] = turn * ey / l;
        knight_normal[i][1] = -turn * ex / l;
    }
    /* each corner moved in along its two edges' normals: the cheek's outline */
    for (unsigned i = 0; i < n; ++i) {
        unsigned h = (i + n - 1) % n;
        float mx = knight_normal[h][0] + knight_normal[i][0], my = knight_normal[h][1] + knight_normal[i][1];
        float dot = 1 + knight_normal[h][0] * knight_normal[i][0] + knight_normal[h][1] * knight_normal[i][1];
        float d = .03f / fmaxf(dot, .5f);
        knight_inset[i][0] = knight_outline[i][0] - mx * d;
        knight_inset[i][1] = knight_outline[i][1] - my * d;
    }
    uint8_t left[KNIGHT_POINTS];
    unsigned count = n, made = 0;
    for (unsigned i = 0; i < n; ++i) left[i] = (uint8_t)i;
    while (count > 3 && made < n - 2) {
        bool clipped = false;
        for (unsigned k = 0; k < count && !clipped; ++k) {
            const float *a = knight_outline[left[(k + count - 1) % count]], *b = knight_outline[left[k]],
                        *c = knight_outline[left[(k + 1) % count]];
            if (cross2(a, b, c) * turn <= 0) continue; /* a reflex corner */
            bool inside = false;
            for (unsigned m = 0; m < count && !inside; ++m) {
                const float *p = knight_outline[left[m]];
                if (p == a || p == b || p == c) continue;
                inside = cross2(a, b, p) * turn > 0 && cross2(b, c, p) * turn > 0 && cross2(c, a, p) * turn > 0;
            }
            if (inside) continue;
            knight_tris[made][0] = left[(k + count - 1) % count];
            knight_tris[made][1] = left[k];
            knight_tris[made][2] = left[(k + 1) % count];
            ++made;
            for (unsigned m = k; m + 1 < count; ++m) left[m] = left[m + 1];
            --count;
            clipped = true;
        }
        if (!clipped) break;
    }
    if (count == 3 && made < n - 2) {
        knight_tris[made][0] = left[0]; knight_tris[made][1] = left[1]; knight_tris[made][2] = left[2];
    }
}

/* light (a dot product, -1 to 1) to colour for the knight: wrapped so
 * nothing goes black, with only a soft sheen at the top */
static Color knight_shade(int side, float d)
{
    float light = .5f + .5f * d;
    light = .18f + light * light * .78f;
    Color c = turned_color(side, light);
    if (light > .78f) c = mix(c, side == BOARD_LIGHT ? RGB(255,252,240) : RGB(220,186,150), (light - .78f) * 1.6f);
    return c;
}

static void knight(Point3 center, int side)
{
    prepare_knight();
    const unsigned n = KNIGHT_POINTS;
    float face = flipped ? 1 : -1; /* the side toward the player */
    float vy = .6f, vz = flipped ? .8f : -.8f;
    Point3 edge[2][KNIGHT_POINTS], cheek[2][KNIGHT_POINTS];
    for (unsigned i = 0; i < n; ++i) {
        float y = knight_outline[i][1];
        /* the head is narrower than the neck and chest */
        float half = y > .74f ? .1f : y > .5f ? .125f : .145f;
        for (int k = 0; k < 2; ++k) {
            float z = (k ? -face : face);
            edge[k][i] = stretched((Point3){center.x + knight_outline[i][0], center.y + y, center.z + z * half * .72f});
            cheek[k][i] = stretched((Point3){center.x + knight_inset[i][0], center.y + knight_inset[i][1], center.z + z * half});
        }
    }
    /* Knight lighting: soft, like the turned pieces. Each corner takes the
     * average of its two edges' normals, so light runs smoothly round the
     * outline while the edges stay sharp, and the highlight is kept gentle. */
    float corner[KNIGHT_POINTS][2];
    for (unsigned i = 0; i < n; ++i) {
        unsigned h = (i + n - 1) % n;
        float x = knight_normal[h][0] + knight_normal[i][0], y = knight_normal[h][1] + knight_normal[i][1];
        float l = sqrtf(x * x + y * y);
        corner[i][0] = l > .01f ? x / l : knight_normal[i][0];
        corner[i][1] = l > .01f ? y / l : knight_normal[i][1];
    }
    float lx = flipped ? .54f : -.54f, lz = flipped ? .48f : -.48f;
#define KNIGHT_LIGHT(nx, ny, nz) knight_shade(side, (nx) * lx + (ny) * .69f + (nz) * lz)
    Color wall[KNIGHT_POINTS], bevel[KNIGHT_POINTS], flat[KNIGHT_POINTS];
    float cz = face * .75f;
    for (unsigned i = 0; i < n; ++i) {
        wall[i] = KNIGHT_LIGHT(corner[i][0], corner[i][1], 0);
        bevel[i] = KNIGHT_LIGHT(corner[i][0] * .66f, corner[i][1] * .66f, cz);
        /* the cheek: a gentle fall-off from the brow down to the chest */
        float height = (knight_inset[i][1] - .19f) / .82f;
        /* lit like the bright side of a turned piece, so the knight matches the set */
        flat[i] = knight_shade(side, side == BOARD_LIGHT ? .66f + .18f * height : .5f + .2f * height);
    }
#undef KNIGHT_LIGHT
    /* square-cut sides around the outline (not the base, hidden in the foot) */
    for (unsigned i = 1; i < n; ++i) {
        unsigned j = (i + 1) % n;
        if (knight_normal[i][1] * vy < -.05f) continue;
        DrawPoint a = project(edge[0][i]), b = project(edge[0][j]), c = project(edge[1][j]), d = project(edge[1][i]);
        colored_triangle(a, b, c, wall[i], wall[j], wall[j]);
        colored_triangle(a, c, d, wall[i], wall[j], wall[i]);
    }
    /* the chamfers, then the flat cheek, on the side the player sees */
    for (unsigned i = 1; i < n; ++i) {
        unsigned j = (i + 1) % n;
        if (knight_normal[i][1] * .6f * vy + cz * vz < 0) continue;
        DrawPoint a = project(edge[0][i]), b = project(edge[0][j]), c = project(cheek[0][j]), d = project(cheek[0][i]);
        colored_triangle(a, b, c, wall[i], wall[j], bevel[j]);
        colored_triangle(a, c, d, wall[i], bevel[j], bevel[i]);
    }
    for (unsigned t = 0; t < n - 2; ++t) {
        unsigned i = knight_tris[t][0], j = knight_tris[t][1], k = knight_tris[t][2];
        colored_triangle(project(cheek[0][i]), project(cheek[0][j]), project(cheek[0][k]), flat[i], flat[j], flat[k]);
    }
    Color mid = knight_shade(side, .55f);
    /* carved detail: the eye, the nostril, the mouth and a cut along the mane */
    float z = center.z + face * .101f;
    Color ink = piece_color(side, 0);
    DrawPoint eye = project(stretched((Point3){center.x - .13f, center.y + .78f, z}));
    triangle((DrawPoint){eye.x - 1.5f, eye.y}, (DrawPoint){eye.x + 2, eye.y - 1.5f}, (DrawPoint){eye.x + 1.5f, eye.y + 1.5f}, ink, false);
    DrawPoint nose = project(stretched((Point3){center.x - .31f, center.y + .63f, z}));
    triangle((DrawPoint){nose.x - 1, nose.y}, (DrawPoint){nose.x + 1, nose.y - 1}, (DrawPoint){nose.x + 1, nose.y + 1}, ink, false);
    DrawPoint m0 = project(stretched((Point3){center.x - .34f, center.y + .585f, z}));
    DrawPoint m1 = project(stretched((Point3){center.x - .21f, center.y + .57f, z}));
    triangle(m0, m1, (DrawPoint){m1.x, m1.y + 1}, ink, false);
    Point3 a = {center.x + .24f, center.y + .45f, z}, b = {center.x + .14f, center.y + .84f, z};
    for (int k = 0; k < 4; ++k) {
        float f0 = k / 4.f + .04f, f1 = f0 + .13f;
        DrawPoint p = project(stretched((Point3){a.x + (b.x - a.x) * f0 + .03f, a.y + (b.y - a.y) * f0, z}));
        DrawPoint q = project(stretched((Point3){a.x + (b.x - a.x) * f1 - .02f, a.y + (b.y - a.y) * f1 - .02f, z}));
        triangle(p, q, (DrawPoint){q.x + 1, q.y + .5f}, mix(ink, mid, .6f), false);
    }
}

static void miniature(int piece, Point3 center)
{
    int side = piece > 0 ? BOARD_LIGHT : BOARD_DARK;
    /* Turned profiles, foot to crown: a stepped base, a fillet, the stem,
     * a collar (two rings close together) and the head.
     * Rings that lay within a hundredth of a unit (a third of a pixel) of the
     * line through their neighbours were left out: they cost triangles and
     * changed nothing on screen. */
    static const Ring pawn[] = {{0,.31f},{.035f,.35f},{.065f,.345f},{.27f,.13f},{.39f,.10f},{.41f,.165f},{.445f,.165f},{.465f,.11f},{.55f,.178f},{.63f,.172f},{.70f,.125f},{.752f,.02f}};
    static const Ring foot[] = {{0,.33f},{.035f,.37f},{.07f,.365f},{.19f,.245f}};
    static const Ring bishop[] = {{.19f,.245f},{.30f,.17f},{.50f,.12f},{.525f,.215f},{.56f,.215f},{.585f,.13f},{.63f,.18f},{.72f,.215f},{.81f,.195f},{.975f,.06f},{1.0f,.075f},{1.03f,.07f},{1.065f,.01f}};
    static const Ring rook[] = {{.19f,.245f},{.26f,.215f},{.56f,.20f},{.585f,.265f},{.615f,.265f},
                                {.645f,.30f},{.80f,.30f},{.80f,.215f},{.745f,.215f}};
    static const Ring queen[] = {{.19f,.25f},{.27f,.195f},{.55f,.135f},{.575f,.245f},{.61f,.245f},{.635f,.15f},{.69f,.20f},{.80f,.18f},{.95f,.285f},{.99f,.255f},{1.0f,.13f},{1.075f,.07f},{1.125f,.06f},{1.16f,.01f}};
    static const Ring king[] = {{.19f,.26f},{.27f,.205f},{.57f,.14f},{.60f,.27f},{.64f,.27f},{.67f,.16f},
                                {.73f,.22f},{.86f,.20f},{.97f,.30f},{1.0f,.28f},{1.03f,.15f},{1.07f,.10f}};
    static const Ring checker[] = {{0,.377f},{.032f,.414f},{.064f,.414f},{.076f,.397f},
                                   {.097f,.414f},{.131f,.413f},{.172f,.365f}};
    static const Ring crowned[] = {{0,.377f},{.032f,.414f},{.115f,.414f},{.143f,.369f},
                                   {.158f,.373f},{.193f,.413f},{.272f,.413f},{.315f,.365f}};
    int kind = abs(piece);
    if (kind == MAN || kind == CROWN) {
        if (kind == CROWN) {
            turned(center, crowned, sizeof(crowned) / sizeof(*crowned), side);
            center.y += .143f;
        } else {
            turned(center, checker, sizeof(checker) / sizeof(*checker), side);
        }
        round_top(center, (Ring){.179f,.291f}, piece_color(side, 2));
        round_top(center, (Ring){.183f,.216f}, piece_color(side, 3));
        if (kind == CROWN) {
            surface(center.x-.11f,center.z-.035f,center.x+.11f,center.z+.035f,center.y+.188f,
                    piece_color(side, 0));
            surface(center.x-.035f,center.z-.11f,center.x+.035f,center.z+.11f,center.y+.188f,
                    piece_color(side, 0));
        }
        return;
    }
    if (kind == PAWN) {
        turned(center, pawn, sizeof(pawn) / sizeof(*pawn), side);
        return;
    }
    turned(center, foot, sizeof(foot) / sizeof(*foot), side);
    switch (kind) {
    case KNIGHT: knight(center, side); break;
    case BISHOP: {
        turned(center, bishop, sizeof(bishop) / sizeof(*bishop), side);
        /* the mitre's slit */
        DrawPoint a = project(stretched((Point3){center.x - .03f, center.y + .76f, center.z + (flipped ? .205f : -.205f)}));
        DrawPoint b = project(stretched((Point3){center.x + .10f, center.y + .90f, center.z + (flipped ? .11f : -.11f)}));
        triangle(a, b, (DrawPoint){b.x + 1.5f,b.y + 1}, piece_color(side, 0), false);
        triangle(a, (DrawPoint){b.x + 1.5f,b.y + 1}, (DrawPoint){a.x + 1.5f,a.y + 1}, piece_color(side, 0), false);
        break;
    }
    case ROOK:
        turned(center, rook, sizeof(rook) / sizeof(*rook), side);
        /* four battlements rising from the rim around the hollow top */
        crenels(center, 4, 2, .215f, .30f, .80f, .92f, side);
        break;
    case QUEEN:
        turned(center, queen, sizeof(queen) / sizeof(*queen), side);
        /* a coronet of eight points */
        crenels(center, 8, 1, .215f, .27f, .97f, 1.05f, side);
        break;
    case KING:
        turned(center, king, sizeof(king) / sizeof(*king), side);
        block((Point3){center.x,center.y + 1.06f,center.z}, .05f, .05f, .26f, side);
        block((Point3){center.x,center.y + 1.17f,center.z}, .14f, .05f, .06f, side);
        break;
    }
}

static void ring_mark(Point3 center, float inner, float outer, Color color)
{
    const unsigned sides = RING_SIDES;
    for (unsigned i = 0; i < sides; ++i) {
        unsigned j = i + 1 == sides ? 0 : i + 1;
        quad(ring_point(center, (Ring){0,inner}, i), ring_point(center, (Ring){0,outer}, i),
             ring_point(center, (Ring){0,outer}, j), ring_point(center, (Ring){0,inner}, j), color, false);
    }
}

static const Color warn_color = RGB(255, 64, 72);

/* The varnish catches the light toward the far left of the board as the
 * player sees it, and the near edge falls into shade. */
static Color sheen(Color c, float x, float z)
{
    if (flipped) { x = -x; z = -z; }
    float dx = x + 2.4f, dz = z - 2.8f;
    float glow = .2f / (1 + (dx * dx + dz * dz) * .1f);
    float shade = z < -1 ? (-1 - z) * .035f : 0;
    return mix(mix(c, RGB(255,242,214), glow), RGB(30,18,10), shade);
}

/* Board themes from the Options panel: squares, frame, table and the plain
 * boards of the table games. */
typedef struct { Color light, dark, frame, table, go, wood, felt; } ThemeColors;
static const ThemeColors themes[THEME_COUNT] = {
    [THEME_WALNUT] = {RGB(215,184,134), RGB(122,85,58), RGB(173,122,75), RGB(70,46,30),
                      RGB(199,144,78), RGB(199,150,99), RGB(38,119,84)},
    [THEME_MARBLE] = {RGB(228,225,218), RGB(98,106,118), RGB(156,158,164), RGB(46,50,58),
                      RGB(224,206,166), RGB(216,200,174), RGB(42,112,98)},
    [THEME_TOURNAMENT] = {RGB(236,232,204), RGB(88,130,86), RGB(70,98,66), RGB(32,58,40),
                          RGB(214,168,98), RGB(222,184,128), RGB(30,124,80)},
    [THEME_MIDNIGHT] = {RGB(136,148,176), RGB(46,54,82), RGB(60,66,94), RGB(22,26,42),
                        RGB(168,146,118), RGB(160,140,120), RGB(32,82,104)},
};
static int built_theme = -1;

static const ThemeColors *theme(void)
{
    return &themes[arcade_options.board_theme < THEME_COUNT ? arcade_options.board_theme : 0];
}

static Color shade_of(Color c, float dark) { return mix(c, RGB(0,0,0), dark); }

static void wood_square(int at, Color base)
{
    float x = at % 8 - 4, z = 3 - at / 8;
    Color light = RGB(252,224,181), shade = RGB(65,41,28);
    unsigned grain = (unsigned)at * 2654435761u;
    Color near = mix(base, shade, .07f + (grain >> 29) * .009f);
    Color far = mix(base, light, .075f + (grain >> 29) * .009f);
    graded_quad((Point3){x,0,z}, (Point3){x+1,0,z}, (Point3){x+1,0,z+1}, (Point3){x,0,z+1},
                sheen(near, x, z), sheen(base, x + 1, z), sheen(far, x + 1, z + 1),
                sheen(mix(base, light, .07f), x, z + 1), false);
    base = sheen(base, x + .5f, z + .5f);
    far = sheen(far, x + .5f, z + .5f);
    for (unsigned i = 0; i < 5; ++i) {
        grain = grain * 1664525u + 1013904223u;
        float start = .10f + .175f * i + (grain >> 29) * .009f;
        float end = start + ((int)(grain >> 26 & 7) - 3) * .017f;
        float width = .018f + (grain >> 23 & 3) * .009f;
        Color streak = mix(base, i & 1 ? light : shade, .09f + (grain >> 20 & 3) * .027f);
        graded_quad((Point3){x+start,0,z}, (Point3){x+start+width,0,z},
                    (Point3){x+end+width,0,z+1}, (Point3){x+end,0,z+1},
                    streak, mix(streak, base, .38f), mix(streak, far, .55f), mix(streak, far, .42f), false);
    }
}

static Point3 table_center(int at, int w, int h)
{
    return (Point3){(at % w + .5f) * 8 / w - 4, 0, 4 - (at / w + .5f) * 8 / h};
}

static void board_line(Point3 a, Point3 b, float width, Color color)
{
    float dx = b.x - a.x, dz = b.z - a.z;
    float length = sqrtf(dx * dx + dz * dz);
    float x = dz * width / length, z = -dx * width / length;
    quad((Point3){a.x-x,a.y,a.z-z}, (Point3){a.x+x,a.y,a.z+z},
         (Point3){b.x+x,b.y,b.z+z}, (Point3){b.x-x,b.y,b.z-z}, color, false);
}

static void grid_line(Point3 a, Point3 b, float width, Color color)
{
    DrawPoint p = project(a), q = project(b);
    float dx = q.x - p.x, dy = q.y - p.y;
    float scale = (width * .5f) / sqrtf(dx * dx + dy * dy);
    DrawPoint tangent = {dx * scale, dy * scale};
    /* Extend by half the width so ink meets at intersections and outer corners. */
    DrawPoint start = {p.x - tangent.x, p.y - tangent.y};
    DrawPoint end = {q.x + tangent.x, q.y + tangent.y};
    DrawPoint tl = {start.x - tangent.y, start.y + tangent.x};
    DrawPoint tr = {start.x + tangent.y, start.y - tangent.x};
    DrawPoint br = {end.x + tangent.y, end.y - tangent.x};
    DrawPoint bl = {end.x - tangent.y, end.y + tangent.x};
    triangle(tl, tr, br, color, false);
    triangle(tl, br, bl, color, false);
}

static void table_grid(TableGame game, int w, int h)
{
    bool reversi = game == REVERSI;
    Color wood = game == GO ? theme()->go : theme()->wood;
    Color ink = reversi ? RGB(10,61,47) : RGB(79,50,32);
    for (int col = 0; col < w; ++col) {
        float x = -4 + col * 8.f / w, right = -4 + (col + 1) * 8.f / w;
        Color base = reversi ? theme()->felt : mix(wood, ink, (col % 3) * .045f);
        Color near = mix(base, ink, .12f);
        graded_quad((Point3){x,0,-4}, (Point3){right,0,-4}, (Point3){right,0,4},
                    (Point3){x,0,4}, sheen(near, x, -4), sheen(near, right, -4), sheen(base, right, 4),
                    sheen(base, x, 4), false);
        if (!reversi) {
            for (int strand = 1; strand <= 4; ++strand) {
                float mid = x + (right - x) * (.16f * strand + .05f);
                board_line((Point3){mid,0,-4}, (Point3){mid + .09f,0,4},
                           .008f, mix(base, ink, .09f + .04f * (strand % 2)));
            }
        }
    }

    bool squares = game == SHOGI || reversi;
    float left = squares ? -4 : table_center(0,w,h).x;
    float right = -left, far = squares ? 4 : table_center(0,w,h).z;
    for (int row = 0; row <= h - !squares; ++row) {
        float z = squares ? 4 - row * 8.f / h : table_center(row*w,w,h).z;
        grid_line((Point3){left,0,z}, (Point3){right,0,z}, 1.45f, ink);
    }
    for (int col = 0; col <= w - !squares; ++col) {
        float x = squares ? -4 + col * 8.f / w : table_center(col,w,h).x;
        if (game == XIANGQI && col > 0 && col < w - 1) {
            float river = table_center(4*w,w,h).z;
            grid_line((Point3){x,0,-far}, (Point3){x,0,-river}, 1.45f, ink);
            grid_line((Point3){x,0,river}, (Point3){x,0,far}, 1.45f, ink);
        } else {
            grid_line((Point3){x,0,-far}, (Point3){x,0,far}, 1.45f, ink);
        }
    }
    if (game == XIANGQI) {
        for (int start = 0; start <= 7 * w; start += 7 * w) {
            grid_line(table_center(start+3,w,h), table_center(start+2*w+5,w,h), 1.45f, ink);
            grid_line(table_center(start+5,w,h), table_center(start+2*w+3,w,h), 1.45f, ink);
        }
    } else if (game == GO) {
        const int stars[] = {20,24,40,56,60};
        for (unsigned i = 0; i < sizeof(stars)/sizeof(stars[0]); ++i)
            round_top(table_center(stars[i],w,h), (Ring){0,.055f}, ink);
    } else if (game == REVERSI) {
        for (int z = -2; z <= 2; z += 4)
            for (int x = -2; x <= 2; x += 4)
                round_top((Point3){x,0,z}, (Ring){0,.048f}, ink);
    }
}

static void table_disk(Point3 center, float radius, float height, Color base, Color top, bool rounded)
{
    Ring rings[] = {
        {0, radius * .89f}, {height * .37f, radius},
        {height * .73f, radius * (rounded ? .91f : .98f)},
        {height, radius * (rounded ? .63f : .88f)}
    };
    Color lower[RING_SIDES], upper[RING_SIDES];
    DrawPoint low[RING_SIDES], high[RING_SIDES];
    Color specular = mix(top, RGB(255, 248, 232), rounded ? .29f : .11f);
    const unsigned count = sizeof(rings) / sizeof(*rings);
    for (unsigned row = 0; row < count; ++row) {
        float radial, up;
        ring_normal(rings, count, row, &radial, &up);
        for (unsigned i = 0; i < RING_SIDES; ++i) {
            upper[i] = mix(base, specular, .23f * row + .31f * ring_light(i, radial, up));
            high[i] = project(ring_point(center, rings[row], i));
        }
        if (row) ring_band(low, high, lower, upper);
        memcpy(low, high, sizeof(low));
        memcpy(lower, upper, sizeof(lower));
    }
    shaded_top(center, rings[count - 1], upper, specular);
}

static void shogi_tile(Point3 center, int piece)
{
    static const float coordinates[5][2] = {
        {-.32f,-.31f}, {.32f,-.31f}, {.25f,.19f}, {0,.36f}, {-.25f,.19f}
    };
    float scale = abs(piece) == S_KING ? 1 : abs(piece) == S_PAWN ? .83f : .93f;
    float facing = piece > 0 ? 1 : -1;
    Point3 top[5], rim_points[5], bottom[5];
    for (unsigned i = 0; i < 5; ++i) {
        float dx = facing * coordinates[i][0] * scale;
        float dz = facing * coordinates[i][1] * scale;
        top[i] = (Point3){center.x + dx * .92f, center.y + .155f - dz * .15f * facing, center.z + dz * .92f};
        bottom[i] = (Point3){center.x + dx, center.y, center.z + dz};
        rim_points[i] = (Point3){bottom[i].x, top[i].y - .04f, bottom[i].z};
    }
    Color wood = piece > 0 ? RGB(246,209,142) : RGB(207,164,108);
    for (unsigned i = 0; i < 5; ++i) {
        unsigned j = (i + 1) % 5;
        Color shadow = mix(wood,RGB(67,37,25),.59f);
        Color edge = mix(wood,RGB(103,60,30),.31f + (i % 3) * .11f);
        graded_quad(bottom[i],bottom[j],rim_points[j],rim_points[i],shadow,shadow,edge,edge,true);
        graded_quad(rim_points[i],rim_points[j],top[j],top[i],edge,edge,wood,wood,true);
    }
    for (unsigned i = 1; i < 4; ++i) {
        colored_triangle(project(top[0]),project(top[i]),project(top[i+1]),
                         mix(wood,RGB(137,82,40),.26f),wood,
                         mix(wood,RGB(255,233,182),.40f));
    }
    for (int i = 0; i < 4; ++i) {
        float across = -.19f + i * .12f;
        Point3 a = {center.x + facing * across * scale, center.y + .195f, center.z - facing * .243f * scale};
        Point3 b = {center.x + facing * (across + .015f) * scale, center.y + .133f, center.z + facing * .14f * scale};
        board_line(a,b,.006f,mix(wood,RGB(112,67,35),.13f));
    }
}

/* The same warnings for Xiangqi and Shogi, worked out again only when the
 * position changes. */
static void table_warnings(const TableView *view)
{
    if (warnings_valid && warned_side == view->position.side &&
        !memcmp(warned_cells, view->position.cells, sizeof(warned_cells))) return;
    warnings_valid = true;
    warned_side = view->position.side;
    memcpy(warned_cells, view->position.cells, sizeof(warned_cells));
    memset(threatened, 0, sizeof(threatened));
    check_square = -1;
    TableGame game = view->game;
    int side = view->position.side;
    if (!arcade_options.board_warnings || view->result || view->review ||
        (game != XIANGQI && game != SHOGI) || !(local_players || side > 0)) return;
    if (table_in_check(&view->position, game, side)) check_square = view->position.king[side > 0];
    static TablePosition other, test;
    static TableMove theirs[TABLE_MOVES], ours[TABLE_MOVES];
    other = view->position;
    other.side = (int8_t)-side;
    unsigned count = table_moves(&other, game, theirs);
    int w = table_width(game), h = table_height(game);
    for (unsigned i = 0; i < count; ++i) {
        int at = theirs[i].to;
        if (theirs[i].from >= TABLE_MAX || at >= w * h) continue;
        int piece = view->position.cells[at];
        if (!piece || (piece > 0) != (side > 0) || at == view->position.king[side > 0]) continue;
        if (threatened[at]) continue;
        test = view->position;
        test.cells[at] = (int8_t)-piece;
        unsigned own = table_moves(&test, game, ours);
        bool defended = false;
        for (unsigned k = 0; k < own && !defended; ++k) defended = ours[k].from < TABLE_MAX && ours[k].to == at;
        threatened[at] = !defended;
    }
}

static float pulse(float speed, float phase) { return .5f + .5f * sinf(frame_clock * speed + phase); }

/* Ripples spread from where a piece lands. */
/* A fading streak of light behind a piece in flight. */
static void draw_trail(void)
{
    if (!anim_t || anim_t >= HOP_FRAMES || anim_from < 0 || extended()) return;
    Point3 a = {anim_from % 8 - 3.5f, 0, 3.5f - anim_from / 8}, b = {anim_to % 8 - 3.5f, 0, 3.5f - anim_to / 8};
    float now = anim_t / (float)HOP_FRAMES;
    for (int k = 1; k <= 6; ++k) {
        float e = now - k * .05f;
        if (e <= 0) break;
        float s = hop_ease(e), fade = (1 - k / 7.f) * .9f;
        Point3 p = {a.x + (b.x - a.x) * s, anim_arc * 4 * s * (1 - s) + .45f, a.z + (b.z - a.z) * s};
        glow_disk(&glow_mesh, p, .2f - k * .02f, gold, fade, 0, 0, 0, 0);
        /* and its light on the board beneath */
        glow_disk(&glow_mesh, (Point3){p.x, .01f, p.z}, .3f, gold, fade * .35f, 0, 0, 0, 0);
    }
}

static void draw_ripples(void)
{
    for (unsigned i = 0; i < RIPPLE_MAX; ++i) {
        if (!ripples[i].age) continue;
        float f = ripples[i].age / (float)RIPPLE_FRAMES;
        float r = .22f + .5f * (1 - (1 - f) * (1 - f));
        glow_ring(&glow_mesh, ripples[i].at, r - .07f, r + .07f, ripples[i].color, .85f * (1 - f));
        if (++ripples[i].age > RIPPLE_FRAMES) ripples[i].age = 0;
    }
}

/* Where the selected piece may go: a glowing dot for a quiet move, a
 * pulsing ring and target corners for a capture. wave runs outward from
 * the selected piece. unit is the cell size. */
static void move_cue(Point3 p, float hx, float hz, float unit, bool take, float wave)
{
    if (take) {
        glow_ring(&glow_mesh, p, .28f * unit, (.5f + .04f * wave) * unit, capture_color, .5f + .4f * wave);
        float in = (.04f + .04f * wave) * unit;
        corner_brackets(&mark_mesh, p, hx - in, hz - in, .15f * unit, .05f * unit, capture_color, .95f);
    } else {
        glow_disk(&mark_mesh, p, .2f * unit, RGB(20,120,92), .7f, 0, 0, 0, 0);
        glow_disk(&glow_mesh, p, (.25f + .05f * wave) * unit, move_color, .4f + .35f * wave, 0, 0, 0, 0);
        glow_disk(&mark_mesh, p, .085f * unit, RGB(214,255,236), .95f, .55f, 0, 0, 0);
    }
}

static void cursor_mark(Point3 p, float hx, float hz, float unit, Color color, bool live)
{
    float in = (.045f + .035f * pulse(.12f, 0)) * unit;
    blend_rect(&mark_mesh, p.x - hx + in, p.z - hz + in, p.x + hx - in, p.z + hz - in, color, live ? .17f : .08f);
    corner_brackets(&mark_mesh, p, hx - in, hz - in, .21f * unit, .055f * unit, color, 1);
}

static void build_table_marks(void)
{
    const TableView *view = table_view();
    table_warnings(view);
    int w = table_width(view->game), h = table_height(view->game);
    float hx = 4.f / w, hz = 4.f / h, unit = 2 * fminf(hx, hz);
    bool turn = !view->result && (local_players || view->position.side > 0 || view->review);
    bool cues = turn && !anim_t && !replay_t && !view->review;
    float beat = pulse(.11f, 0);
    Point3 from = view->selected >= 0 ? table_center(view->selected, w, h) : (Point3){0, 0, 0};
    mesh = &mark_mesh;
    for (int at = 0; at < w * h; ++at) {
        Point3 p = table_center(at,w,h);
        if (view->have_last && (at == view->last.to || at == view->last.from))
            glow_disk(&mark_mesh, p, .5f * unit, RGB(255,190,84), .55f, 0, 0, 0, 0);
        else if (local_players && view->last_affected[at])
            glow_disk(&mark_mesh, p, .42f * unit, RGB(232,160,80), .35f, 0, 0, 0, 0);
        if (at == check_square) {
            glow_disk(&glow_mesh, p, .66f * unit, warn_color, .45f + .35f * beat, 0, 0, 0, 0);
            glow_ring(&glow_mesh, p, .36f * unit, .52f * unit, warn_color, .9f);
        } else if (threatened[at]) {
            corner_brackets(&mark_mesh, p, hx * .94f, hz * .94f, .17f * unit, .05f * unit, warn_color,
                            .5f + .45f * beat);
        }
        if (cues) {
            float dx = p.x - from.x, dz = p.z - from.z;
            float wave = pulse(.17f, -sqrtf(dx * dx + dz * dz) * 1.2f / unit);
            if (view->hints[at] & TABLE_MARK_TAKE) move_cue(p, hx, hz, unit, true, wave);
            if ((view->hints[at] & TABLE_MARK_MOVE) && (view->game != GO || at == view->cursor))
                move_cue(p, hx, hz, unit, false, wave);
        }
        if (turn && !view->review && at == view->selected)
            glow_disk(&glow_mesh, p, .55f * unit, gold, .4f + .2f * beat, 0, 0, 0, 0);
        if (turn && at == view->cursor) {
            bool intersections = view->game == XIANGQI || view->game == GO;
            float k = intersections ? .97f : 1;
            cursor_mark(p, hx * k, hz * k, unit, view->dead[at] ? capture_color : gold,
                        view->hints[at] != 0 || at == view->selected);
        }
        if (view->dead[at]) {
            board_line((Point3){p.x-.15f,0,p.z-.15f},(Point3){p.x+.15f,0,p.z+.15f},.028f,capture_color);
            board_line((Point3){p.x-.15f,0,p.z+.15f},(Point3){p.x+.15f,0,p.z-.15f},.028f,capture_color);
        }
    }
    draw_ripples();
}

static void draw_table_piece(TableGame game, int piece, Point3 p, float radius);

static void build_table_pieces(void)
{
    const TableView *view = table_view();
    int w = table_width(view->game), h = table_height(view->game);
    float radius = view->game == XIANGQI ? .337f : view->game == REVERSI ? .376f : .319f;
    float height = view->game == XIANGQI ? .2f : view->game == SHOGI ? .16f : .15f;
    const int8_t *cells = shown_cells ? shown_cells : view->position.cells;
    bool dead_shown = !replay_t;
    for (int at = 0; at < w * h; ++at) {
        if (!cells[at] || (dead_shown && view->dead[at])) continue;
        soft_shadow(&shadow_mesh, table_center(at,w,h), radius, height, cell_lift[at]);
    }
    if (float_piece) soft_shadow(&shadow_mesh, (Point3){float_at.x, 0, float_at.z}, radius, height, float_at.y);
    mesh = &piece_mesh;
    for (int i = 0; i < w * h; ++i) {
        int at = flipped ? w * h - 1 - i : i;
        int piece = cells[at];
        if (!piece || (dead_shown && view->dead[at])) continue;
        Point3 p = table_center(at,w,h);
        p.y = cell_lift[at];
        ring_squash = cell_squash[at];
        draw_table_piece(view->game, piece, p, radius);
        ring_squash = 1;
    }
    if (float_piece) draw_table_piece(view->game, float_piece, float_at, radius);
}

static void draw_table_piece(TableGame game, int piece, Point3 p, float radius)
{
    {  /* one piece of a table game, standing at p (p.y lifts it) */
        if (game == SHOGI) {
            shogi_tile(p,piece);
        } else if (game == XIANGQI) {
            table_disk(p,radius,.198f,piece > 0 ? RGB(122,42,29) : RGB(79,51,33),
                       piece > 0 ? RGB(239,190,128) : RGB(226,203,170),false);
            p.y += .199f;
            ring_mark(p,.228f,.247f,piece > 0 ? RGB(160,43,28) : RGB(74,55,41));
        } else {
            bool go = game == GO;
            table_disk(p,radius,go ? .18f : .13f,piece > 0 ? RGB(29,31,34) : RGB(172,164,145),
                       piece > 0 ? RGB(58,65,72) : RGB(248,237,216),go);
        }
    }
}

static void project_board_labels(void)
{
    bool tables = extended();
    TableGame game = table_view()->game;
    int w = tables ? table_width(game) : 8, h = tables ? table_height(game) : 8;
    float edge = tables ? 4.13f : 4.15f;
    if (!flipped) edge = -edge;
    for (int i = 0; i < w; ++i) {
        float x = tables ? table_center(i,w,h).x : i - 3.5f;
        file_labels[i] = project((Point3){x,.03f,edge});
    }
    for (int i = 0; i < h; ++i) {
        float z = tables ? table_center(i*w,w,h).z : 3.5f - i;
        rank_labels[i] = project((Point3){edge,.03f,z});
    }
    if (tables && (game == XIANGQI || game == SHOGI)) {
        for (int at = 0; at < w * h; ++at) {
            Point3 p = table_center(at,w,h);
            p.y = game == XIANGQI ? .20f : .16f;
            face_labels[at] = project(p);
        }
    }
}

static void draw_board_labels(void)
{
    bool tables = extended();
    const TableView *view = table_view();
    int w = tables ? table_width(view->game) : 8, h = tables ? table_height(view->game) : 8;
    for (int i = 0; i < w; ++i) {
        char text[] = {(char)('a' + i),0};
        ui_center((int)file_labels[i].x,(int)file_labels[i].y-4,1,paper,text);
    }
    for (int i = 0; i < h; ++i) {
        int rank = h - i;
        char text[] = {(char)(rank == 10 ? '1' : '0' + rank), rank == 10 ? '0' : 0, 0};
        ui_center((int)rank_labels[i].x,(int)rank_labels[i].y-4,1,paper,text);
    }
    if (tables && (view->game == XIANGQI || view->game == SHOGI)) {
        const int8_t *cells = shown_cells ? shown_cells : view->position.cells;
        for (int at = 0; at <= w * h; ++at) {
            int piece = at < w * h ? cells[at] : float_piece;
            if (!piece) continue;
            DrawPoint face;
            if (at < w * h && cell_lift[at] > 0) {
                Point3 p = table_center(at, w, h);
                p.y = cell_lift[at] + (view->game == XIANGQI ? .20f : .16f);
                face = project(p);
            } else if (at < w * h) {
                face = face_labels[at];
            } else {
                Point3 p = float_at;
                p.y += view->game == XIANGQI ? .20f : .16f;
                face = project(p);
            }
            Color ink = (view->game == XIANGQI && piece > 0) || (view->game == SHOGI && abs(piece) >= S_TOKIN)
                        ? RGB(134,35,26) : RGB(52,34,24);
            ui_center((int)face.x,(int)face.y-4,1,ink,table_piece_symbol(view->game,piece));
        }
    }
}

/* The table the board stands on: lit around the board, dark further out,
 * with the board's own soft shadow on it. */
static void table_top(void)
{
    const float y = -.25f, board = 4.36f, shade = 5.1f, far = 13;
    const Color lit = theme()->table, under = shade_of(lit, .8f), dark = shade_of(lit, .71f);
    const float ring[3] = {board, shade, far};
    const Color colors[3] = {under, lit, dark};
    for (int band = 0; band < 2; ++band) {
        float a = ring[band], b = ring[band + 1];
        Color ca = colors[band], cb = colors[band + 1];
        graded_quad((Point3){-b,y,-b}, (Point3){b,y,-b}, (Point3){a,y,-a}, (Point3){-a,y,-a}, cb, cb, ca, ca, false);
        graded_quad((Point3){-a,y,a}, (Point3){a,y,a}, (Point3){b,y,b}, (Point3){-b,y,b}, ca, ca, cb, cb, false);
        graded_quad((Point3){-b,y,-b}, (Point3){-a,y,-a}, (Point3){-a,y,a}, (Point3){-b,y,b}, cb, ca, ca, cb, false);
        graded_quad((Point3){a,y,-a}, (Point3){b,y,-b}, (Point3){b,y,b}, (Point3){a,y,a}, ca, cb, cb, ca, false);
    }
}

static void board_frame(void)
{
    const float outer = 4.36f, edge = 4.29f;
    table_top();
    const Color frame = theme()->frame;
    float x = flipped ? -outer : outer, face_x = flipped ? -edge : edge;
    float z = -x, face_z = -face_x;
    quad((Point3){-outer,-.25f,z}, (Point3){outer,-.25f,z},
         (Point3){outer,-.07f,z}, (Point3){-outer,-.07f,z}, shade_of(frame, .62f), false);
    quad((Point3){x,-.25f,-outer}, (Point3){x,-.25f,outer},
         (Point3){x,-.07f,outer}, (Point3){x,-.07f,-outer}, shade_of(frame, .69f), false);
    quad((Point3){-outer,-.07f,z}, (Point3){outer,-.07f,z},
         (Point3){edge,0,face_z}, (Point3){-edge,0,face_z}, frame, false);
    quad((Point3){x,-.07f,-outer}, (Point3){x,-.07f,outer},
         (Point3){face_x,0,edge}, (Point3){face_x,0,-edge}, shade_of(frame, .23f), false);
    rim(edge, 4.22f, 0, shade_of(frame, .05f));
    rim(4.22f, 4.045f, 0, shade_of(frame, .37f));
    rim(4.045f, 4.0f, 0, mix(frame, RGB(255,255,255), .25f));
}

static void reset_mesh(BoardMesh *layer)
{
    /* The previous frame may still be reading the current slot. */
    layer->slot ^= 1;
    layer->count = 0;
}

static void build_surface(void)
{
    reset_mesh(&surface_mesh);
    mesh = &surface_mesh;
    built_theme = arcade_options.board_theme;
    board_frame();
    if (extended()) {
        TableGame game = table_view()->game;
        table_grid(game, table_width(game), table_height(game));
        return;
    }
    /* A continuous base prevents dark cracks between quantized tile edges. */
    surface(-4, -4, 4, 4, 0, theme()->light);
    for (int at = 0; at < 64; ++at) {
        bool dark = (at / 8 + at % 8) & 1;
        wood_square(at, dark ? theme()->dark : theme()->light);
    }
}

static void build_classic_marks(void)
{
    const ChessSnapshot *snapshot = review_snapshot();
    bool turn = !snapshot && result == PLAYING && (local_players || position.side == BOARD_LIGHT);
    bool cues_shown = turn && !anim_t && !replay_t;
    uint8_t cues[64] = {0};
    if (cues_shown) move_cues(cues);
    float beat = pulse(.11f, 0);
    Point3 from = selected >= 0 ? (Point3){selected % 8 - 3.5f, 0, 3.5f - selected / 8} : (Point3){0, 0, 0};
    mesh = &mark_mesh;
    for (int at = 0; at < 64; ++at) {
        float x = at % 8 - 4, z = 3 - at / 8;
        Point3 center = {x+.5f,0,z+.5f};
        bool recent = snapshot ? snapshot->from == at || snapshot->to == at :
                      have_last && (local_players ? recent_squares[at] :
                                    (last_move.from == at || last_move.to == at));
        if (recent) blend_rect(&mark_mesh, x + .02f, z + .02f, x + .98f, z + .98f, RGB(255,190,84), .34f);
        if (!snapshot && at == check_square) {
            glow_disk(&glow_mesh, center, .7f, warn_color, .45f + .35f * beat, 0, 0, 0, 0);
            glow_ring(&glow_mesh, center, .36f, .52f, warn_color, .9f);
        } else if (!snapshot && threatened[at]) {
            corner_brackets(&mark_mesh, center, .47f, .47f, .17f, .05f, warn_color, .5f + .45f * beat);
        }
        if (cues[at]) {
            float dx = center.x - from.x, dz = center.z - from.z;
            float wave = pulse(.17f, -sqrtf(dx * dx + dz * dz) * 1.2f);
            if (cues[at] & CUE_CAPTURE) move_cue(center, .5f, .5f, 1, true, wave);
            if (cues[at] & CUE_LANDING) {
                glow_disk(&glow_mesh, center, .25f + .05f * wave, capture_color, .6f + .3f * wave, 0, 0, 0, 0);
                glow_disk(&mark_mesh, center, .085f, RGB(255,226,200), .95f, .55f, 0, 0, 0);
            } else if (cues[at] & CUE_MOVE) {
                move_cue(center, .5f, .5f, 1, false, wave);
            }
        }
        if (turn && at == selected) {
            blend_rect(&mark_mesh, x + .03f, z + .03f, x + .97f, z + .97f, gold, .2f);
            glow_disk(&glow_mesh, center, .55f, gold, .4f + .2f * beat, 0, 0, 0, 0);
        }
        if (turn && at == cursor)
            cursor_mark(center, .5f, .5f, 1, gold, selectable(at) || cues[at] || at == selected);
    }
    draw_trail();
    draw_ripples();
}

static float piece_wide_for(float tall) { return fminf(1.6f, 1 / sqrtf(tall)); }

static float classic_height(int piece)
{
    static const float heights[] = {0, .75f, .98f, 1.04f, .9f, 1.1f, 1.3f, .2f, .36f};
    int kind = abs(piece);
    return kind < 9 ? heights[kind] : 1;
}

static void classic_shadow(int piece, Point3 at, float tall, float lift)
{
    float radius = mode == BOARD_CHESS ? .33f : .4f;
    if (mode != BOARD_CHESS) {
        soft_shadow(&shadow_mesh, at, radius, classic_height(piece), lift);
        return;
    }
    /* the widest part of each piece's head, to shape its cast shadow */
    static const float heads[] = {0, .18f, .2f, .16f, .3f, .28f, .3f};
    int kind = abs(piece);
    float wide = piece_wide_for(tall);
    piece_shadow(&shadow_mesh, at, .36f * wide, (kind < 7 ? heads[kind] : .2f) * wide,
                 classic_height(piece) * tall, lift);
}

static void stretched_miniature(int piece, Point3 at, float tall)
{
    if (tall < .02f) return;
    piece_foot = at;
    piece_tall = tall;
    piece_wide = 1 / sqrtf(tall);
    if (piece_wide > 1.6f) piece_wide = 1.6f;
    miniature(piece, at);
    piece_tall = piece_wide = 1;
}

static void build_classic_pieces(void)
{
    const int8_t *cells = shown_cells ? shown_cells : position.squares;
    for (int at = 0; at < 64; ++at) {
        if (!cells[at]) continue;
        Point3 center = {at % 8 - 3.5f, 0, 3.5f - at / 8};
        if (cell_tall[at] < .02f) continue;
        classic_shadow(cells[at], center, cell_tall[at], cell_lift[at]);
    }
    if (float_piece) classic_shadow(float_piece, (Point3){float_at.x, 0, float_at.z}, float_tall, float_at.y);
    if (float_piece2) classic_shadow(float_piece2, (Point3){float_at2.x, 0, float_at2.z}, float_tall2, float_at2.y);
    mesh = &piece_mesh;
    /* Draw far pieces first in screen order, including the oblique view. */
    for (int i = 0; i < BOARD_SQUARES; ++i) {
        int at = mode == BOARD_CHECKERS && !overhead ? i ^ 7 : i;
        if (flipped) at = BOARD_SQUARES - 1 - at;
        if (cells[at])
            stretched_miniature(cells[at], (Point3){at % 8 - 3.5f, cell_lift[at], 3.5f - at / 8}, cell_tall[at]);
    }
    if (float_piece2) stretched_miniature(float_piece2, float_at2, float_tall2);
    if (float_piece) stretched_miniature(float_piece, float_at, float_tall);
}

/* ---- move animation ---- */

static uint32_t fx_seed = 0x9e3779b9u;
static float fx_random(void)
{
    fx_seed = fx_seed * 1664525u + 1013904223u;
    return (fx_seed >> 8) / 16777216.f;
}

static Point3 cell_point(int at)
{
    if (extended()) {
        TableGame game = table_view()->game;
        return table_center(at, table_width(game), table_height(game));
    }
    return (Point3){at % 8 - 3.5f, 0, 3.5f - at / 8};
}

static void add_ripple(Point3 at, Color color)
{
    unsigned slot = 0;
    for (unsigned i = 0; i < RIPPLE_MAX; ++i) {
        if (!ripples[i].age) { slot = i; break; }
        if (ripples[i].age > ripples[slot].age) slot = i;
    }
    ripples[slot].at = at;
    ripples[slot].age = 1;
    ripples[slot].color = color;
}

/* A taken piece bursts into sparks. */
static void burst(Point3 at, int piece)
{
    DrawPoint p = project((Point3){at.x, .3f, at.z});
    Color hot = piece > 0 ? RGB(255,232,170) : RGB(255,150,86);
    add_ripple(at, capture_color);
    for (unsigned n = 0, i = 0; i < SPARK_MAX && n < 16; ++i) {
        if (sparks[i].life) continue;
        float angle = fx_random() * 6.2832f, speed = .8f + fx_random() * 2.6f;
        sparks[i].x = p.x;
        sparks[i].y = p.y;
        sparks[i].vx = cosf(angle) * speed;
        sparks[i].vy = sinf(angle) * speed * .6f - 1.6f;
        sparks[i].life = 16 + (unsigned)(fx_random() * 16);
        sparks[i].age = 0;
        sparks[i].color = n & 1 ? hot : RGB(255,250,232);
        ++n;
    }
}

static void clear_animation(void)
{
    anim_t = 0;
    lift_amount = 0;
    lift_square = -1;
    memset(sparks, 0, sizeof(sparks));
    memset(ripples, 0, sizeof(ripples));
}

static void start_move_animation(const int8_t *before, const int8_t *after, int from, int to,
                                 int castle_from, int castle_to)
{
    int n = 64;
    if (extended()) {
        TableGame game = table_view()->game;
        n = table_width(game) * table_height(game);
    }
    if (to < 0 || to >= n) return;
    memcpy(anim_before, before, (size_t)n);
    memset(anim_taken, 0, sizeof(anim_taken));
    memset(flip_order, 0, sizeof(flip_order));
    anim_from = from;
    anim_to = to;
    rook_from = castle_from;
    rook_to = castle_to;
    /* outflanked discs turn over nearest first */
    float distance[TABLE_MAX];
    unsigned flips = 0;
    Point3 landing = cell_point(to);
    for (int i = 0; i < n; ++i) {
        if (!before[i]) continue;
        if (i == to) { anim_taken[i] = from >= 0; continue; }
        if (i == from || i == castle_from) continue;
        if (!after[i]) {
            anim_taken[i] = true;
        } else if (after[i] == -before[i]) {
            Point3 p = cell_point(i);
            distance[i] = (p.x - landing.x) * (p.x - landing.x) + (p.z - landing.z) * (p.z - landing.z);
            flip_order[i] = 1;
            ++flips;
        }
    }
    for (int i = 0; i < n; ++i) {
        if (!flip_order[i]) continue;
        unsigned rank = 1;
        for (int j = 0; j < n; ++j)
            if (flip_order[j] && j != i && (distance[j] < distance[i] || (distance[j] == distance[i] && j < i))) ++rank;
        flip_order[i] = (uint8_t)rank;
    }
    if (from >= 0) {
        Point3 a = cell_point(from);
        float dx = a.x - landing.x, dz = a.z - landing.z;
        anim_arc = .3f + .08f * sqrtf(dx * dx + dz * dz);
        if (!extended() && mode == BOARD_CHESS && abs(before[from]) == KNIGHT) anim_arc = .85f;
    }
    anim_length = HOP_FRAMES + (flips ? FLIP_GAP * (flips - 1) + FLIP_FRAMES : 0);
    if (!extended() && from >= 0) anim_length = HOP_FRAMES + LAND_FRAMES;
    anim_t = 1;
    anim_burst = false;
    lift_amount = 0;
    lift_square = -1;
    mesh_dirty = true;
}

/* Chess moves get squash and stretch: the piece crouches, stretches as it
 * leaps, squashes and wobbles as it lands. A taken piece is pressed flat
 * into the board under it rather than vanishing. */
static void chess_flourish(float e, int n)
{
    (void)n;
    if (anim_t < HOP_FRAMES) {
        /* stretched as it leaves, back to size as it comes down */
        float_tall = 1 + .18f * sinf(3.14159f * e) * (1 - e * .5f);
        if (anim_t == 1) add_ripple(cell_point(anim_from), muted);
    } else {
        float f = (anim_t - HOP_FRAMES) / (float)LAND_FRAMES;
        if (f > 1) f = 1;
        /* a damped wobble: squash, overshoot, settle */
        cell_tall[anim_to] = 1 - .26f * (1 - f) * (1 - f) * cosf(f * 9.42f);
    }
    /* the taken piece: crushed from the moment the mover comes down on it */
    if (anim_taken[anim_to]) {
        const unsigned start = HOP_FRAMES * 3 / 5;
        if (anim_t >= start && anim_t < HOP_FRAMES) {
            float g = (anim_t - start) / (float)(HOP_FRAMES - start);
            anim_cells[anim_to] = anim_before[anim_to];
            cell_tall[anim_to] = 1 - g * g * .95f;
        }
    }
}

/* This frame of the move animation: fills anim_cells, the pieces in
 * flight and the per-cell lift. */
static void animate(const int8_t *cells, int n)
{
    float e = anim_t >= HOP_FRAMES ? 1 : anim_t / (float)HOP_FRAMES;
    float s = anim_from >= 0 ? hop_ease(e) : e * e * (3 - 2 * e);
    Point3 to = cell_point(anim_to);
    bool hit = anim_from >= 0 ? s >= .97f : e >= 1;
    if (anim_t < HOP_FRAMES) {
        memcpy(anim_cells, anim_before, (size_t)n);
        if (anim_from >= 0) {
            Point3 from = cell_point(anim_from);
            float_piece = anim_before[anim_from];
            anim_cells[anim_from] = 0;
            float_at = (Point3){from.x + (to.x - from.x) * s, anim_arc * 4 * s * (1 - s),
                                from.z + (to.z - from.z) * s};
        } else {
            /* a placed stone or dropped piece comes down onto its point */
            float_piece = cells[anim_to];
            anim_cells[anim_to] = 0;
            float_at = (Point3){to.x, 1.5f * (1 - s) * (1 - s), to.z};
        }
        if (rook_from >= 0) {
            Point3 a = cell_point(rook_from), b = cell_point(rook_to);
            float_piece2 = anim_before[rook_from];
            anim_cells[rook_from] = 0;
            float_at2 = (Point3){a.x + (b.x - a.x) * s, .3f * 4 * s * (1 - s), a.z + (b.z - a.z) * s};
        }
        if (hit)
            for (int i = 0; i < n; ++i)
                if (anim_taken[i]) anim_cells[i] = 0;
    } else {
        memcpy(anim_cells, cells, (size_t)n);
        if (anim_t == HOP_FRAMES) add_ripple(to, gold);
        for (int i = 0; i < n; ++i) {
            if (!flip_order[i]) continue;
            unsigned start = HOP_FRAMES + FLIP_GAP * (flip_order[i] - 1u);
            if (anim_t < start) { anim_cells[i] = anim_before[i]; continue; }
            if (anim_t >= start + FLIP_FRAMES) continue;
            float f = (anim_t - start) / (float)FLIP_FRAMES;
            if (f < .5f) anim_cells[i] = anim_before[i];
            cell_lift[i] = .45f * sinf(3.14159f * f);
            float c = fabsf(cosf(3.14159f * f));
            cell_squash[i] = c < .08f ? .08f : c;
        }
    }
    if (anim_t < HOP_FRAMES) {
        /* until they land, outflanked discs keep their colour */
        for (int i = 0; i < n; ++i) if (flip_order[i]) anim_cells[i] = anim_before[i];
    }
    if (!extended() && anim_from >= 0) chess_flourish(e, n);
    if (hit && !anim_burst) {
        anim_burst = true;
        for (int i = 0; i < n; ++i)
            if (anim_taken[i]) burst(cell_point(i), anim_before[i]);
    }
    shown_cells = anim_cells;
    if (++anim_t > anim_length) anim_t = 0;
}

static void draw_sparks(void)
{
    for (unsigned i = 0; i < SPARK_MAX; ++i) {
        if (!sparks[i].life) continue;
        float f = sparks[i].age / (float)sparks[i].life;
        int radius = (int)(1.5f + 3 * (1 - f));
        light_disk((int)sparks[i].x, (int)sparks[i].y, radius, mix(RGB(0,0,0), sparks[i].color, 1 - f * f));
        sparks[i].x += sparks[i].vx;
        sparks[i].y += sparks[i].vy;
        sparks[i].vy += .17f;
        sparks[i].vx *= .96f;
        if (++sparks[i].age >= sparks[i].life) sparks[i].life = 0;
    }
}

static void update_board_meshes(void)
{
    const TableView *view = table_view();
    bool tables = extended();
    const int8_t *cells = tables ? view->position.cells : position.squares;
    size_t count = tables ? sizeof(view->position.cells) : sizeof(position.squares);
    int w = tables ? table_width(view->game) : 8, h = tables ? table_height(view->game) : 8;
    static bool was_moving;
    shown_cells = NULL;
    float_piece = float_piece2 = 0;
    for (unsigned i = 0; i < TABLE_MAX; ++i) { cell_lift[i] = 0; cell_squash[i] = 1; }
    for (unsigned i = 0; i < 64; ++i) cell_tall[i] = 1;
    float_tall = float_tall2 = 1;
    bool moving = false;
    const ChessSnapshot *snapshot = review_snapshot();
    if (snapshot) {
        shown_cells = snapshot->squares;
    } else if (replay_t) {
        memcpy(replay_cells, replay_t <= REPLAY_BEFORE + REPLAY_MOVE ? replay_before : cells, count);
        if (replay_t > REPLAY_BEFORE && replay_t <= REPLAY_BEFORE + REPLAY_MOVE) {
            float e = (replay_t - REPLAY_BEFORE) / (float)REPLAY_MOVE;
            e = e * e * (3 - 2 * e);
            Point3 to = cell_point(replay_to);
            if (replay_from >= 0) {
                Point3 from = cell_point(replay_from);
                float_piece = replay_before[replay_from];
                replay_cells[replay_from] = 0;
                float_at = (Point3){from.x + (to.x - from.x) * e, 0.9f * e * (1 - e) * 4 * 0.35f,
                                    from.z + (to.z - from.z) * e};
            } else {
                /* a placement or drop: the piece comes down onto its point */
                float_piece = cells[replay_to];
                float_at = (Point3){to.x, (1 - e) * 1.2f, to.z};
            }
            if (!float_piece) float_piece = cells[replay_to];
        }
        shown_cells = replay_cells;
        /* only the move itself animates; before and after, the pieces stand
         * still, and a change of cells is caught below */
        moving = replay_t > REPLAY_BEFORE && replay_t <= REPLAY_BEFORE + REPLAY_MOVE;
    } else if (anim_t) {
        animate(cells, w * h);
        moving = true;
    }
    /* the selected piece rises off the board, and settles when let go */
    int want = -1;
    if (!snapshot && !anim_t && !replay_t) {
        if (tables) {
            if (!view->result && !view->review && (local_players || view->position.side > 0)) want = view->selected;
        } else if (result == PLAYING && (local_players || position.side == BOARD_LIGHT)) {
            want = selected;
        }
    }
    float old_lift = lift_amount;
    if (want != lift_square) {
        lift_amount -= 1.f / LIFT_FRAMES;
        if (lift_amount <= 0) { lift_amount = 0; lift_square = want; }
    } else if (want >= 0 && lift_amount < 1) {
        lift_amount = fminf(1, lift_amount + 1.f / LIFT_FRAMES);
    }
    if (lift_square >= 0 && lift_square < TABLE_MAX && lift_amount > 0) {
        float e = lift_amount;
        cell_lift[lift_square] = (tables ? .2f : .26f) * e * e * (3 - 2 * e);
    }
    moving |= lift_amount != old_lift;

    if (built_theme != arcade_options.board_theme) camera_dirty = true;
    if (camera_dirty) {
        build_surface();
        project_board_labels();
    }
    const int8_t *drawn = shown_cells ? shown_cells : cells;
    if (camera_dirty || moving || was_moving || memcmp(drawn_cells, drawn, count) ||
        (tables && memcmp(drawn_dead, view->dead, sizeof(drawn_dead)))) {
        reset_mesh(&shadow_mesh);
        reset_mesh(&piece_mesh);
        if (tables) build_table_pieces();
        else build_classic_pieces();
        memcpy(drawn_cells, drawn, count);
        if (tables) memcpy(drawn_dead, view->dead, sizeof(drawn_dead));
    }
    was_moving = moving;
    /* the marks pulse, so they are made afresh every frame */
    reset_mesh(&mark_mesh);
    reset_mesh(&glow_mesh);
    if (tables) build_table_marks();
    else build_classic_marks();
    camera_dirty = mesh_dirty = false;
}

const char *board_title_name(BoardTitle choice)
{
    if (choice >= BOARD_TITLE_XIANGQI) return table_names[choice - BOARD_TITLE_XIANGQI];
    return choice == BOARD_TITLE_CHESS ? "Chess" : "Checkers";
}

static const char *result_text(void)
{
    static const char *const text[] = {
        "", "You win", "Bot wins", "Stalemate", "Insufficient material", "Repeated position", "No progress", "No mating material"
    };
    return text[result];
}

void board_panel_header(const char *game, unsigned level)
{
    char text[16];
    ui_panel(BOARD_PANEL_X, 13, BOARD_PANEL_W, 239);
    int scale = label_width(2, game) <= BOARD_PANEL_INNER ? 2 : 1;
    label(BOARD_PANEL_TEXT, scale == 2 ? 23 : 27, scale, paper, game);
    if (local_players) snprintf(text, sizeof(text), "2 players");
    else snprintf(text, sizeof(text), "Bot level %u", level);
    label(BOARD_PANEL_TEXT, 46, 1, muted, text);
    rect(BOARD_PANEL_TEXT, 62, BOARD_PANEL_INNER, 1, UI_BORDER);
}

void board_panel_detail(int y, Color color, const char *text)
{
    if (label_width(1, text) <= BOARD_PANEL_INNER)
        label(BOARD_PANEL_TEXT, y, 1, color, text);
    else ui_wrap(BOARD_PANEL_TEXT, y, BOARD_PANEL_INNER, 2, color, text);
}

void board_panel_hints(const ControlHint *hints, unsigned count)
{
#ifdef __3DS__
    /* touch buttons along the bottom of the 3DS's lower screen */
    bottom_screen_hints(hints, count);
    return;
#endif
    int top = 247 - (int)count * 17;
    rect(BOARD_PANEL_TEXT, top - 6, BOARD_PANEL_INNER, 1, UI_BORDER);
    for (unsigned i = 0; i < count; ++i) {
        bool primary = i == 0 && hints[i].button == BUTTON_CONFIRM;
        int y = top + (int)i * 17, x = BOARD_PANEL_TEXT - 1;
        Color color = primary ? paper : muted;
        int icon = button_icon(x, y, hints[i].button, color);
        ui_label_fit(x + icon + 5, y + 3, BOARD_PANEL_INNER - icon - 4, color, hints[i].action);
    }
}

void board_panel_result(const char *title, const char *detail, MenuAction focus)
{
    label(BOARD_PANEL_TEXT, 76, 1, gold, title);
    board_panel_detail(98, muted, detail);
    bool chess = game_choice == BOARD_TITLE_CHESS;
    if (chess) {
        int x = BOARD_PANEL_X + 4, width = BOARD_PANEL_W - 8;
        ui_card(x, 130, width, 25, focus == MENU_PRIMARY);
        int icon = button_icon(x + 5, 136, BUTTON_CONFIRM, UI_TEXT);
        ui_label_fit(x + icon + 9, 139, width - icon - 13, UI_TEXT, "Rematch");
    } else {
        ui_action(BOARD_PANEL_X + 4, 135, BOARD_PANEL_W - 8, 25,
                  "Retry", BUTTON_CONFIRM, focus == MENU_PRIMARY);
    }
    ui_action(BOARD_PANEL_X + 4, chess ? 157 : 165, BOARD_PANEL_W - 8, 25,
              "Title", BUTTON_BACK, focus == MENU_PICKER);
}

static bool chess_timed(void)
{
    return game_choice == BOARD_TITLE_CHESS && chess_clock.control.minutes;
}

static void draw_chess_clock(int side, int x, int y, int width, int height)
{
    unsigned seconds = chess_clock_seconds(&chess_clock, side);
    bool active = result == PLAYING && !paused && !handoff && position.side == side;
    char text[16];
    snprintf(text, sizeof(text), "%u:%02u", seconds / 60, seconds % 60);
    ui_card(x, y, width, height, active);
    int mid = y + height / 2;
    disk(x + 12, mid, 5, side == BOARD_LIGHT ? paper : muted);
    if (side == BOARD_DARK) disk(x + 12, mid, 3, RGB(36, 30, 26));
    ui_center(x + (width + 19) / 2, mid - 4, 1, seconds <= 10 ? capture_color : active ? gold : paper, text);
}

static void draw_panel_clocks(int y)
{
    draw_chess_clock(BOARD_LIGHT, BOARD_PANEL_TEXT, y, BOARD_PANEL_INNER, 16);
    draw_chess_clock(BOARD_DARK, BOARD_PANEL_TEXT, y + 18, BOARD_PANEL_INNER, 16);
}

static bool can_review_chess(void)
{
    return game_choice == BOARD_TITLE_CHESS && chess_history.ready && chess_history.last > chess_history.first;
}

static void draw_match_panel(MenuAction focus)
{
    char text[32];
    const int x = BOARD_PANEL_TEXT;
    board_panel_header(board_title_name(game_choice), bot_level);
    if (reviewing) {
        ui_label_fit(x, 76, BOARD_PANEL_INNER, gold, "Move review");
        snprintf(text, sizeof(text), "Position %u / %u", review_ply, (unsigned)chess_history.last);
        ui_label_fit(x, 92, BOARD_PANEL_INNER, paper, text);
        if (chess_timed()) draw_panel_clocks(111);
        board_panel_hints((const ControlHint[]){{BUTTON_DPAD_HORIZONTAL, "Browse"},
                                               {BUTTON_R, "Live"}}, 2);
        return;
    }
    if (result != PLAYING) {
        const char *title = result >= DRAW_STALEMATE ? "Draw" :
                            !local_players ? result_text() :
                            result == PLAYER_WON ? "Player 1 wins" : "Player 2 wins";
        const char *detail = result >= DRAW_STALEMATE ? result_text() :
                             mode == BOARD_CHESS ? (chess_clock.timeout ? "Time expired" : "Checkmate") : "";
        board_panel_result(title, detail, focus);
        if (chess_timed()) draw_panel_clocks(184);
#ifdef __3DS__
        if (game_choice == BOARD_TITLE_CHESS) {
            const ControlHint hints[] = {{BUTTON_CONFIRM, "Rematch"}, {BUTTON_BACK, "Title"}, {BUTTON_L, "Review"}};
            board_panel_hints(hints, can_review_chess() ? 3 : 2);
        }
#else
        /* The result buttons and clocks fill the side panel. Keep the
         * available Review shortcut above the board while at the result. */
        if (can_review_chess()) {
            const int y = 12;
            half_tint_rect(9, y, 90, 19, RGB(12, 13, 15));
            int icon = button_icon(14, y + 3, BUTTON_L, UI_TEXT);
            ui_label_fit(19 + icon, y + 6, 75 - icon, UI_TEXT, "Review");
        }
#endif
        return;
    }

    bool light = position.side == BOARD_LIGHT;
    bool human = local_players || light;
    const char *turn = local_players ? (light ? "Player 1 turn" : "Player 2 turn") :
                       light ? "Your turn" : "Bot thinking";
    label(x, 76, 1, human ? gold : paper, turn);
    if (in_check)
        label(x, 94, 1, capture_color, human ? "In check" : "Bot in check");
    else if (position.chain >= 0) label(x, 94, 1, gold, "Jump again");
    else if (mode == BOARD_CHECKERS && legal_count && (legal[0].flags & MOVE_JUMP))
        label(x, 94, 1, gold, "Must capture");
    else label(x, 94, 1, muted, mode == BOARD_CHESS ? (light ? "Play white" : "Play black") :
                               light ? "Play red" : "Play dark");

    bool timed = chess_timed();
    if (timed) draw_panel_clocks(107);
    if (promotion_square >= 0) {
        int shift = timed ? 26 : 0;
        ui_label_fit(x, 120 + shift, BOARD_PANEL_INNER, paper, "Promote pawn");
        for (int i = 0; i < 4; ++i) {
            int left = x + (i % 2) * 31;
            int top = 136 + shift + (i / 2) * 21;
            static const char *const initials[] = {"Q","R","B","N"};
            ui_card(left, top, 27, 18, i == promotion_choice);
            ui_center(left + 13, top + 4, 1, paper, initials[i]);
        }
        if (!timed) label(x, 181, 1, gold, piece_names[promotions[promotion_choice]]);
#ifdef __3DS__
        board_panel_hints((const ControlHint[]){{BUTTON_CONFIRM, "Promote"}, {BUTTON_BACK, "Cancel"},
                                                {BUTTON_DPAD_HORIZONTAL, "Piece"}}, 3);
#else
        board_panel_hints((const ControlHint[]){{BUTTON_CONFIRM, "Promote"}, {BUTTON_BACK, "Cancel"}}, 2);
#endif
        return;
    }

    int piece = abs(position.squares[cursor]);
    snprintf(text, sizeof(text), "%c%d  %s", 'a' + cursor % 8, 8 - cursor / 8,
             piece == CROWN ? "Crown" : piece_names[piece]);
    if (!timed) board_panel_detail(119, paper, text);
    if (have_last && game_choice != BOARD_TITLE_CHESS) {
        snprintf(text, sizeof(text), "%c%d - %c%d", 'a' + last_move.from % 8,
                 8 - last_move.from / 8, 'a' + last_move.to % 8, 8 - last_move.to / 8);
        label(x, 146, 1, muted, text);
    }
    ControlHint hints[6];
    unsigned count = 0;
    if (human) {
        hints[count++] = (ControlHint){BUTTON_CONFIRM, selected >= 0 ? "Move" : "Select"};
        if (selected >= 0 && position.chain < 0) hints[count++] = (ControlHint){BUTTON_BACK, "Cancel"};
    }
    hints[count++] = (ControlHint){BUTTON_TRIANGLE, "View"};
    hints[count++] = (ControlHint){BUTTON_SELECT, "Moves"};
    if (can_review_chess()) hints[count++] = (ControlHint){BUTTON_L, "Review"};
    hints[count++] = (ControlHint){BUTTON_START, "Menu"};
    board_panel_hints(hints, count);
}

static void draw_handoff(void)
{
    bool second = active_side() == BOARD_DARK;
    const Color blue = RGB(128, 193, 249);
    rect(0, 0, WIDTH, HEIGHT, UI_BG);
    ui_panel(36, 22, 408, 224);
    ui_center(WIDTH / 2, 45, 1, UI_MUTED, board_title_name(game_choice));
    disk(233, 76, 6, blue);
    disk(233, 76, 4, UI_CARD);
    disk(248, 78, 5, blue);
    disk(248, 78, 3, UI_CARD);
    disk(233, 91, 9, blue);
    disk(248, 92, 7, blue);
    disk(233, 92, 6, UI_CARD);
    disk(248, 93, 4, UI_CARD);
    rect(223, 93, 34, 9, UI_CARD);
    const char *title = match_finished() ? "Match complete" :
                        extended() && table_view()->review ? "Review the score" :
                        second ? "Player 2's turn" : "Player 1's turn";
    ui_center(WIDTH / 2, 110, 3, UI_TEXT, title);
    ui_center(WIDTH / 2, 157, 1, UI_MUTED,
              second ? "Pass the " CONSOLE_NAME " to Player 2" : "Pass the " CONSOLE_NAME " to Player 1");
    ui_action(175, 184, 130, 27, "Continue", BUTTON_CONFIRM, true);
    if (chess_timed()) {
        draw_chess_clock(BOARD_LIGHT, WIDTH / 2 - 80, 217, 76, 20);
        draw_chess_clock(BOARD_DARK, WIDTH / 2 + 4, 217, 76, 20);
    }
    if (can_review_chess())
        control_guide(252, (const ControlHint[]){{BUTTON_L, "Review"}, {BUTTON_CONFIRM, "Continue"}}, 2);
}

/* Taken pieces as small chips above the board: the dark side's losses on
 * the left, the light side's on the right, one chip per kind with a count. */
static void draw_captures(void)
{
    bool tables = extended();
    const TableView *view = table_view();
    if (tables && view->game != XIANGQI) return; /* Shogi keeps its hands; Go and Reversi count */
    const int8_t *cells = tables ? view->position.cells : position.squares;
    int cell_count = tables ? 90 : 64;
    static const char *const chess_letters[] = {"", "P", "N", "B", "R", "Q", "K"};
    static const int chess_start[] = {0, 8, 2, 2, 2, 1, 0};
    static const int xiangqi_start[] = {0, 0, 2, 2, 2, 2, 2, 5};
    const char *const *letters = chess_letters;
    const int *start = chess_start;
    int kinds = 6;
    if (tables) {
        static const char *const xiangqi_letters[] = {"", "G", "A", "E", "H", "R", "C", "S"};
        letters = xiangqi_letters;
        start = xiangqi_start;
        kinds = 8;
    }
    for (int side = -1; side <= 1; side += 2) {
        int have[9] = {0};
        for (int at = 0; at < cell_count; ++at)
            if (cells[at] && (cells[at] > 0) == (side > 0)) ++have[abs(cells[at])];
        int taken[9] = {0}, total = 0;
        if (mode == BOARD_CHECKERS && !tables) {
            taken[1] = 12 - have[MAN] - have[CROWN];
            total = taken[1];
        } else {
            int promoted = 0;
            for (int k = 2; k < kinds; ++k) if (have[k] > start[k]) promoted += have[k] - start[k];
            for (int k = 1; k < kinds; ++k) {
                taken[k] = start[k] - have[k] - (k == 1 && !tables ? promoted : 0);
                if (taken[k] < 0) taken[k] = 0;
                total += taken[k];
            }
        }
        if (!total) continue;
        /* chips coloured like the pieces that were lost */
        bool light = side > 0;
        Color fill, ink;
        if (tables) { fill = RGB(236, 210, 170); ink = light ? RGB(170, 40, 28) : RGB(52, 34, 24); }
        else if (mode == BOARD_CHECKERS) { fill = light ? RGB(200, 58, 46) : RGB(44, 44, 48); ink = paper; }
        else { fill = light ? RGB(240, 226, 196) : RGB(58, 52, 50); ink = light ? RGB(52, 40, 30) : paper; }
        char items[9][12];
        int widths[9], width = 0;
        for (int k = 1; k < kinds; ++k) {
            widths[k] = 0;
            if (!taken[k]) continue;
            if (taken[k] > 1) snprintf(items[k], sizeof(items[k]), "%d", taken[k]);
            else items[k][0] = 0;
            widths[k] = 15 + (items[k][0] ? label_width(1, items[k]) + 1 : 0) + 4;
            width += widths[k];
        }
        int x = light ? BOARD_VIEW_W - 8 - width + 4 : 8;
        half_tint_rect(x - 4, 3, width + 2, 18, RGB(6, 8, 10));
        for (int k = 1; k < kinds; ++k) {
            if (!taken[k]) continue;
            disk(x + 7, 12, 7, fill);
            if (mode != BOARD_CHECKERS || tables) ui_center(x + 7, 8, 1, ink, letters[k]);
            if (items[k][0]) label(x + 16, 8, 1, paper, items[k]);
            x += widths[k];
        }
    }
}

/* The move list over the left of the board: newest at the bottom, numbered,
 * with a chip in each side's colour. */
static void draw_move_log(void)
{
    const int x = 10, y = 26, w = 200, row = 13, visible = 13;
    int height = 30 + visible * row + 18;
    half_tint_rect(0, 0, BOARD_VIEW_W, HEIGHT, RGB(4, 6, 9));
    ui_panel(x, y, w, height);
    rect(x + 1, y + 1, w - 2, 3, UI_ACCENT);
    label(x + 10, y + 10, 1, UI_TEXT, "Moves");
    char count[16];
    snprintf(count, sizeof(count), "%u played", log_count);
    label(x + w - 10 - label_width(1, count), y + 10, 1, UI_MUTED, count);
    if (!log_count) ui_center(x + w / 2, y + 60, 1, UI_MUTED, "No moves yet");
    int last = (int)log_count - 1 - (int)log_scroll;
    for (int i = 0; i < visible; ++i) {
        int index = last - (visible - 1 - i);
        if (index < 0) continue;
        int ty = y + 28 + i * row;
        bool newest = index == (int)log_count - 1;
        if (newest) half_tint_rect(x + 4, ty - 2, w - 8, row, RGB(60, 90, 80));
        char number[12];
        snprintf(number, sizeof(number), "%d", index + 1);
        label(x + 34 - label_width(1, number), ty, 1, UI_MUTED, number);
        bool light = move_log[index].side > 0;
        disk(x + 46, ty + 4, 4, light ? RGB(240, 226, 196) : RGB(70, 62, 58));
        label(x + 56, ty, 1, newest ? gold : paper, move_log[index].text);
    }
    int hy = y + height - 16;
    prompt(x + 8, hy, BUTTON_DPAD_VERTICAL, UI_MUTED, "Scroll");
    prompt(x + 82, hy, BUTTON_L, UI_MUTED, game_choice == BOARD_TITLE_CHESS ? "Review" : "Replay");
    prompt(x + 150, hy, BUTTON_BACK, UI_MUTED, "Close");
}

#ifdef __3DS__
/* The 3DS's lower screen: the match panel (laid out for the PSP's right
 * edge, shifted to the left side) and the moves played so far. */
static MenuAction bottom_focus;

static void draw_move_column(int x, int y, int w, int h)
{
    const int row = 11;
    ui_panel(x, y, w, h);
    label(x + 8, y + 7, 1, UI_TEXT, "Moves");
    char text[24];
    snprintf(text, sizeof(text), w >= 120 ? "%u played" : "%u", log_count);
    label(x + w - 8 - label_width(1, text), y + 7, 1, UI_MUTED, text);
    rect(x + 6, y + 20, w - 12, 1, UI_BORDER);
    int visible = (h - 28) / row;
    if (!log_count) ui_center(x + w / 2, y + 40, 1, UI_MUTED, "No moves yet");
    /* newest last, like a score sheet; two columns where there is room */
    int columns = w >= 150 ? 2 : 1, per_column = visible, shown = columns * per_column;
    int active = (int)log_count - 1;
    if (reviewing) active -= (int)(chess_history.last - review_ply);
    int first = active + 1 > shown ? active + 1 - shown : 0;
    for (int index = first; index < (int)log_count && index - first < shown; ++index) {
        int slot = index - first, cx = x + 6 + (slot / per_column) * ((w - 12) / columns);
        int ty = y + 26 + (slot % per_column) * row;
        bool selected_move = index == active;
        snprintf(text, sizeof(text), "%d", index + 1);
        int nx = columns == 1 ? 12 : 22;
        label(cx + nx - label_width(1, text), ty, 1, UI_MUTED, text);
        bool light = move_log[index].side > 0;
        if (extended() && (table_view()->game == GO || table_view()->game == REVERSI)) light = !light; /* first plays black */
        disk(cx + nx + 9, ty + 4, 3, light ? RGB(240, 226, 196) : RGB(70, 62, 58));
        ui_label_fit(cx + nx + 16, ty, (w - 12) / columns - nx - 16,
                     selected_move ? gold : paper, move_log[index].text);
    }
}

/* A flat copy of the board that can be touched: a tap moves the cursor
 * there and presses A, so a piece is picked up with one tap and put down
 * with another. Drawn the way the main view faces. */
static int mini_x, mini_y, mini_cell;

static bool mini_board_live(void)
{
    if (run_ended() || paused || handoff || replay_t || log_open || reviewing) return false;
    return local_players || active_side() == BOARD_LIGHT;
}

static void draw_mini_board(int x, int y, int max_w, int max_h)
{
    bool tables = extended();
    const TableView *view = table_view();
    TableGame game = tables ? view->game : GO;
    int w = tables ? table_width(game) : 8, h = tables ? table_height(game) : 8;
    int cell = max_w / w < max_h / h ? max_w / w : max_h / h;
    if (cell > 18) cell = 18;
    x += (max_w - cell * w) / 2;
    y += (max_h - cell * h) / 2;
    mini_x = x;
    mini_y = y;
    mini_cell = cell;
    const ChessSnapshot *snapshot = review_snapshot();
    const int8_t *cells = snapshot ? snapshot->squares : tables ? view->position.cells : position.squares;
    int cursor_at = snapshot ? -1 : tables ? view->cursor : cursor;
    int picked = snapshot ? -1 : tables ? view->selected : selected;
    bool points = tables && (game == GO || game == XIANGQI); /* played on the lines, not in the squares */
    const ThemeColors *colors = theme();
    Color wood = tables && game == GO ? colors->go : colors->wood;
    Color base = tables ? (game == REVERSI ? colors->felt : wood) : colors->dark;

    rect(x - 3, y - 3, cell * w + 6, cell * h + 6, shade_of(colors->frame, .3f));
    rect(x - 2, y - 2, cell * w + 4, cell * h + 4, colors->frame);
    rect(x, y, cell * w, cell * h, base);
    Color line = shade_of(base, .45f);
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col) {
            int cx = x + col * cell, cy = y + row * cell;
            if (!tables && (row + col) % 2 == 0) rect(cx, cy, cell, cell, colors->light);
            else if (tables && !points) {
                rect(cx, cy, cell, 1, line);
                rect(cx, cy, 1, cell, line);
            }
        }
    }
    if (points) {
        int half = cell / 2;
        for (int row = 0; row < h; ++row) rect(x + half, y + row * cell + half, (w - 1) * cell + 1, 1, line);
        for (int col = 0; col < w; ++col) {
            if (game == XIANGQI && col > 0 && col < w - 1) {
                /* the river splits the files between the fifth and sixth ranks */
                rect(x + col * cell + half, y + half, 1, 4 * cell + 1, line);
                rect(x + col * cell + half, y + 5 * cell + half, 1, 4 * cell + 1, line);
            } else {
                rect(x + col * cell + half, y + half, 1, (h - 1) * cell + 1, line);
            }
        }
    }

    for (int d = 0; d < w * h; ++d) {
        int at = flipped ? w * h - 1 - d : d;
        int cx = x + (d % w) * cell, cy = y + (d / w) * cell;
        int mid_x = cx + cell / 2, mid_y = cy + cell / 2;
        bool last = snapshot ? snapshot->from == at || snapshot->to == at : tables ? view->have_last && (view->last.to == at || view->last.from == at)
                           : have_last && (last_move.to == at || last_move.from == at);
        if (last) half_tint_rect(cx + 1, cy + 1, cell - 2, cell - 2, RGB(250, 214, 90));
        if (at == picked) {
            half_tint_rect(cx + 1, cy + 1, cell - 2, cell - 2, RGB(120, 220, 170));
            half_tint_rect(cx + 1, cy + 1, cell - 2, cell - 2, RGB(120, 220, 170));
        }
        bool target = false;
        if (tables) target = game != GO && (view->hints[at] & TABLE_MARK_MOVE); /* in Go nearly every point is open */
        else for (unsigned i = 0; i < legal_count && picked >= 0; ++i)
            if (legal[i].from == picked && legal[i].to == at) { target = true; break; }

        int piece = cells[at];
        if (piece) {
            int side = piece > 0 ? BOARD_LIGHT : BOARD_DARK;
            int r = cell / 2 - 1;
            if (tables && (game == GO || game == REVERSI)) {
                /* the player who moves first plays black */
                Color stone = side == BOARD_LIGHT ? RGB(26, 26, 30) : RGB(240, 238, 230);
                disk(mid_x, mid_y, r, side == BOARD_LIGHT ? RGB(90, 90, 96) : RGB(150, 146, 136));
                disk(mid_x, mid_y, r - 1, stone);
            } else {
                Color fill = piece_color(side, 3), rim = piece_color(side, side == BOARD_LIGHT ? 1 : 0);
                Color ink = tables && game == XIANGQI ? (side == BOARD_LIGHT ? RGB(178, 34, 30) : RGB(30, 26, 24))
                          : side == BOARD_LIGHT ? RGB(60, 42, 30) : RGB(236, 222, 196);
                if (tables) {
                    /* wooden pieces for both sides, the other side's a shade darker */
                    fill = side == BOARD_LIGHT ? RGB(238, 214, 170) : RGB(200, 168, 120);
                    rim = RGB(120, 84, 50);
                    if (game != XIANGQI) ink = side == BOARD_LIGHT ? RGB(40, 28, 18) : RGB(110, 26, 22);
                }
                disk(mid_x, mid_y, r, rim);
                disk(mid_x, mid_y, r - 1, fill);
                const char *text = "";
                if (tables) text = table_piece_symbol(game, abs(piece));
                else if (abs(piece) == CROWN) text = "K";
                else if (mode == BOARD_CHESS) {
                    static const char *const letters[] = {"", "P", "N", "B", "R", "Q", "K"};
                    text = letters[abs(piece) <= KING ? abs(piece) : 0];
                }
                if (text[0] && !text[1]) ui_center(mid_x, mid_y - 4, 1, ink, text);
                else if (text[0]) {
                    char first[2] = {text[0], 0}; /* two-letter symbols: the first is enough here */
                    ui_center(mid_x, mid_y - 4, 1, ink, first);
                }
            }
        }
        if (target) disk(mid_x, mid_y, piece ? 2 : 3, piece ? capture_color : RGB(70, 190, 140));
        if (at == cursor_at) {
            outline(cx, cy, cell, cell, gold);
            outline(cx + 1, cy + 1, cell - 2, cell - 2, gold);
        }
        if (mini_board_live()) bottom_touch_zone(cx, cy, cell, cell, d);
    }
}

/* The cell tapped this frame, in the board's own numbering, or -1. */
static int mini_board_tap(void)
{
    int d = bottom_touch_tap();
    if (d < 0 || !mini_board_live()) return -1;
    int n = extended() ? table_width(table_view()->game) * table_height(table_view()->game) : 64;
    if (d >= n) return -1;
    return flipped ? n - 1 - d : d;
}

static void board_bottom_panel(int top, int bottom)
{
    /* The panel's title (the game's name) goes under the screen's header,
     * which already shows it; that leaves room for Shogi's hands below. */
    draw_translate(6 - BOARD_PANEL_X, top - 45);
    if (extended()) table_draw_panel(bottom_focus);
    else draw_match_panel(bottom_focus);
    draw_translate(0, 0);
    int left = BOARD_PANEL_W + 12, h = bottom - top - 4;
    int limit = game_choice == BOARD_TITLE_CHESS ? 138 : 150;
    int board_w = h < limit ? h : limit;
    draw_mini_board(left, top + 2, board_w, h);
    int list_x = mini_x + mini_cell * (extended() ? table_width(table_view()->game) : 8) + 8;
    draw_move_column(list_x, top + 2, BOTTOM_W - 6 - list_x, bottom - top - 2);
}
#endif

static void draw_view(MenuAction focus)
{
    if (handoff && !reviewing) {
        draw_handoff();
        return;
    }
    if (!run_ended()) PERF_PLAY_DRAW();
    gpu_begin();
    rect(0, 0, WIDTH, HEIGHT, RGB(12,9,7));
    ++frame_clock;
    update_board_meshes();
    const DrawTriangleBatch layers[] = {
        {surface_mesh.buffers[surface_mesh.slot], surface_mesh.count, BATCH_SOLID},
        {shadow_mesh.buffers[shadow_mesh.slot], shadow_mesh.count, BATCH_ALPHA},
        {mark_mesh.buffers[mark_mesh.slot], mark_mesh.count, BATCH_ALPHA},
        {glow_mesh.buffers[glow_mesh.slot], glow_mesh.count, BATCH_ADD},
        {piece_mesh.buffers[piece_mesh.slot], piece_mesh.count, BATCH_SOLID},
    };
    gpu_triangles_persistent(layers, sizeof(layers) / sizeof(*layers));
    draw_sparks();
    draw_board_labels();
    if (!reviewing) draw_captures();
#ifdef __3DS__
    bottom_focus = focus;
    bottom_screen_panel(board_bottom_panel);
#else
    if (extended()) table_draw_panel(focus);
    else draw_match_panel(focus);
#endif
    if (log_open && !replay_t && !run_ended()) draw_move_log();
    if (replay_t) {
        /* a tag over the board so a replay is never mistaken for play */
        const char *text = replay_t <= REPLAY_BEFORE ? "Replay: before" :
                           replay_t <= REPLAY_BEFORE + REPLAY_MOVE ? "Replay: the move" : "Replay: after";
        int w = label_width(1, text) + 20;
        const int mid = BOARD_VIEW_W / 2;
        half_tint_rect(mid - w / 2, 6, w, 16, RGB(8, 7, 6));
        half_tint_rect(mid - w / 2, 6, w, 16, RGB(8, 7, 6));
        rect(mid - w / 2, 21, w, 1, gold);
        ui_center(mid, 10, 1, gold, text);
    }
}

static void draw(MenuAction focus)
{
    draw_view(focus);
    if (paused) ui_game_menu(board_title_name(game_choice), "Paused", NULL, true, false, focus);
}

static bool pause_menu_open(void) { return paused; }

/* ---- Save states ----
 * The match (position, legal moves, history, move list, result, cursor),
 * the move animation and replay in progress, and for Xiangqi, Go, Shogi and
 * Reversi the match kept by table_match.c. Left out: the meshes and labels
 * (rebuilt), and the bot's search, which starts over after a load. */
static uint8_t shown_kind; /* shown_cells as a number: 0 none, 1 anim_cells, 2 replay_cells */
static const SaveRegion save_regions[] = {
    SAVE_REGION(position), SAVE_REGION(legal), SAVE_REGION(last_move), SAVE_REGION(history),
    SAVE_REGION(legal_count), SAVE_REGION(history_turn), SAVE_REGION(mode), SAVE_REGION(bot_level),
    SAVE_REGION(game_choice), SAVE_REGION(local_players), SAVE_REGION(handoff), SAVE_REGION(flipped),
    SAVE_REGION(recent_squares), SAVE_REGION(replay_before), SAVE_REGION(replay_cells),
    SAVE_REGION(replay_from), SAVE_REGION(replay_to), SAVE_REGION(replay_ready), SAVE_REGION(replay_t),
    SAVE_REGION(threatened), SAVE_REGION(check_square), SAVE_REGION(warned_cells), SAVE_REGION(warned_side),
    SAVE_REGION(warnings_valid), SAVE_REGION(move_log), SAVE_REGION(log_count), SAVE_REGION(log_scroll),
    SAVE_REGION(log_open), SAVE_REGION(shown_kind), SAVE_REGION(float_piece), SAVE_REGION(float_piece2),
    SAVE_REGION(float_at), SAVE_REGION(float_at2), SAVE_REGION(anim_before), SAVE_REGION(anim_cells),
    SAVE_REGION(anim_taken), SAVE_REGION(flip_order), SAVE_REGION(anim_from), SAVE_REGION(anim_to),
    SAVE_REGION(rook_from), SAVE_REGION(rook_to), SAVE_REGION(anim_t), SAVE_REGION(anim_length),
    SAVE_REGION(anim_arc), SAVE_REGION(anim_burst), SAVE_REGION(cell_lift), SAVE_REGION(cell_squash),
    SAVE_REGION(cell_tall), SAVE_REGION(float_tall), SAVE_REGION(float_tall2), SAVE_REGION(lift_amount),
    SAVE_REGION(lift_square), SAVE_REGION(frame_clock), SAVE_REGION(sparks), SAVE_REGION(ripples),
    SAVE_REGION(result), SAVE_REGION(cursor), SAVE_REGION(selected), SAVE_REGION(promotion_square),
    SAVE_REGION(promotion_choice), SAVE_REGION(bot_frames), SAVE_REGION(in_check), SAVE_REGION(paused),
    SAVE_REGION(overhead), SAVE_REGION(have_last), SAVE_REGION(random_state),
};

static const SaveRegion chess_save_regions[] = {SAVE_REGION(chess_history), SAVE_REGION(chess_clock)};

static void save_before_save(void)
{
    shown_kind = shown_cells == anim_cells ? 1 : shown_cells == replay_cells ? 2 : 0;
}

static void save_after_load(void)
{
    shown_cells = shown_kind == 1 ? anim_cells : shown_kind == 2 ? replay_cells : NULL;
    for (unsigned i = 0; i < log_count && i < LOG_MAX; ++i) move_log[i].text[sizeof(move_log[i].text) - 1] = 0;
    if (log_count > LOG_MAX) log_count = LOG_MAX;
    reviewing = false;
    if (game_choice == BOARD_TITLE_CHESS) {
        if (!chess_history.ready) {
            BoardPosition before = position;
            if (replay_ready && log_count) {
                unsigned ply = log_count - 1;
                memcpy(before.squares, replay_before, sizeof(before.squares));
                chess_history_start(&chess_history, &before, ply);
                chess_history_add(&chess_history, &position, last_move);
            } else chess_history_start(&chess_history, &position, log_count);
        }
        replay_t = 0;
        log_open = false;
        board_sync_chess_clock();
    }
    bot_started = false; /* the bot's search is not saved: it thinks again */
    bot_frames = 0;
    repeated_direction = repeat_wait = 0;
    mesh_dirty = camera_dirty = true;
    if (extended()) table_match_after_load();
    else audio_music(mode == BOARD_CHESS ? MUSIC_CHESS : MUSIC_CHECKERS);
}

static void save_describe(char *name, char *detail)
{
    snprintf(name, 24, "%s", board_title_name(game_choice));
    unsigned moves = log_count;
    if (local_players) snprintf(detail, 40, "2 players  Move %u", moves + 1);
    else snprintf(detail, 40, "Bot level %u  Move %u", bot_level, moves + 1);
}

static const SaveHooks save_hooks = {
    .version = 1, .regions = save_regions, .count = sizeof(save_regions) / sizeof(save_regions[0]),
    .before_save = save_before_save, .after_load = save_after_load, .describe = save_describe,
    .extra = table_match_save_regions, .extra_count = TABLE_MATCH_SAVE_REGIONS,
    .appended = chess_save_regions, .appended_count = sizeof(chess_save_regions) / sizeof(chess_save_regions[0]),
};

const Game board_game = {
    "Board games", "Six classic games", open_game, step, draw,
    pause_menu_open, run_ended, NULL, &save_hooks
};
