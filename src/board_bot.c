#include "board_bot.h"
#include "board_skill.h"
#include <stdlib.h>
#include <string.h>

enum { MATE = 28000, INFINITY_SCORE = 30000, SEARCH_PLY = 32, CACHE_COUNT = 8192 };
typedef enum { EXACT, LOWER_BOUND, UPPER_BOUND } Bound;

typedef struct {
    uint32_t node_limit;
    uint8_t chess_depth, checker_depth, quiet_depth;
    uint16_t noise;
} Strength;

static const Strength strengths[BOARD_LEVEL_MAX] = {
    {    90, 1,  1, 0, 380}, {   180, 1,  1, 0, 250},
    {   320, 1,  2, 1, 150}, {   680, 2,  3, 1,  85},
    {  1550, 2,  4, 2,  40}, {  4100, 3,  6, 3,  15},
    {  9500, 4,  8, 4,   0}, { 19000, 6, 10, 4,   0},
    { 38000, 7, 13, 5,   0}, { 72000, 9, 17, 6,   0}
};

typedef struct {
    uint64_t key;
    BoardMove move;
    int16_t score;
    uint16_t stamp;
    uint8_t depth, bound;
} CacheEntry;

typedef struct {
    BoardPosition position;
    BoardMove moves[BOARD_MOVE_MAX], active, best_move;
    int16_t priorities[BOARD_MOVE_MAX];
    uint64_t key;
    int alpha, beta, initial_alpha, best, selected_score;
    unsigned count, next, depth, qleft;
    bool initialized, has_best, cacheable, scout;
} SearchFrame;

static CacheEntry cache[CACHE_COUNT];
static SearchFrame stack[SEARCH_PLY];
static BoardMove killers[SEARCH_PLY][2];
static int16_t move_history[2][64][64], root_noise[64][64];
static uint16_t stamp;
static const uint64_t *played;
static unsigned played_size, played_turn;
static unsigned top, target_depth, root_depth, completed_depth, nodes;
static unsigned noise_strength;
static bool search_deeply;
static uint32_t node_limit, random_state;
static BoardMode mode;
static BoardMove root_moves[BOARD_MOVE_MAX], decision;
static unsigned root_count;
static bool done;
static const int values[] = {0, 100, 320, 335, 510, 960, 0, 100, 185};

static unsigned random_number(void)
{
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

static unsigned side_index(int side) { return side == BOARD_LIGHT; }

static bool same_move(BoardMove a, BoardMove b)
{
    return a.from == b.from && a.to == b.to && a.promote == b.promote;
}

static int center_score(int x, int y)
{
    return 14 - abs(2 * x - 7) - abs(2 * y - 7);
}

static int evaluate_checkers(const BoardPosition *p)
{
    int balance = 0, material = 0, units = 0;
    int pieces[2] = {0}, kings[2] = {0};
    for (int at = 0; at < 64; ++at) {
        int piece = p->squares[at];
        if (!piece) continue;
        int side = piece > 0 ? BOARD_LIGHT : BOARD_DARK;
        int x = at % 8, y = at / 8, advance = side > 0 ? 7 - y : y;
        int kind = abs(piece), score = center_score(x, y) * (kind == CROWN ? 2 : 1);
        unsigned owner = side_index(side);
        ++pieces[owner];
        kings[owner] += kind == CROWN;
        int mobility = 0, support = 0;
        for (int dx = -1; dx <= 1; dx += 2) {
            if ((unsigned)(x + dx) >= 8) continue;
            if ((unsigned)(y - side) < 8 && !p->squares[at - 8 * side + dx]) ++mobility;
            if ((unsigned)(y + side) < 8) {
                int neighbor = p->squares[at + 8 * side + dx] * side;
                if (neighbor > 0) ++support;
                if (!neighbor && kind == CROWN) ++mobility;
            }
        }
        if (kind == MAN) {
            static const int advancement[] = {7, 0, 4, 8, 13, 20, 36, 0};
            score += advancement[advance] + support * 5;
            if (search_deeply && advance >= 3) {
                bool clear = true;
                for (int rank = y - side; (unsigned)rank < 8 && clear; rank -= side) {
                    int span = abs(rank - y);
                    for (int file = x - span; file <= x + span; ++file)
                        if ((unsigned)file < 8 && p->squares[rank * 8 + file] * side < 0)
                            clear = false;
                }
                if (clear) score += 10 + advance * 2;
            }
        }
        score += mobility * 5 - (mobility == 0 ? 9 : 0);
        balance += side * score;
        material += side * values[kind];
        ++units;
    }
    /* A material advantage becomes more valuable as pieces are traded. */
    balance += material + material * (24 - units) / 48;
    if (search_deeply && units <= 10 && material) {
        int side = material > 0 ? BOARD_LIGHT : BOARD_DARK;
        unsigned own = side_index(side), foe = own ^ 1;
        if (kings[own] && pieces[own] > pieces[foe]) {
            int separation = 0;
            for (int at = 0; at < 64; ++at) {
                if (p->squares[at] * side >= 0) continue;
                int nearest = 8;
                for (int from = 0; from < 64; ++from)
                    if (p->squares[from] == side * CROWN) {
                        int x = abs(at % 8 - from % 8), y = abs(at / 8 - from / 8);
                        int distance = x > y ? x : y;
                        if (distance < nearest) nearest = distance;
                    }
                separation += nearest;
            }
            balance -= side * 3 * separation;
        }
    }
    return p->side * balance;
}

static int chess_activity(const BoardPosition *p, int at, int kind, int side, int king)
{
    static const int rays[8][2] = {
        {1,0},{-1,0},{0,1},{0,-1},{1,1},{-1,1},{-1,-1},{1,-1}
    };
    static const int hops[8][2] = {
        {2,1},{2,-1},{-2,1},{-2,-1},{1,2},{1,-2},{-1,2},{-1,-2}
    };
    int mobility = 0, pressure = 0;
    int x = at % 8, y = at / 8;
    for (int dir = kind == BISHOP ? 4 : 0; dir < (kind == ROOK ? 4 : 8); ++dir) {
        const int *step = kind == KNIGHT ? hops[dir] : rays[dir];
        int nx = x + step[0], ny = y + step[1];
        while ((unsigned)nx < 8 && (unsigned)ny < 8) {
            int piece = p->squares[ny * 8 + nx];
            if (piece * side > 0) break;
            ++mobility;
            pressure += abs(nx - king % 8) <= 1 && abs(ny - king / 8) <= 1;
            if (piece || kind == KNIGHT) break;
            nx += step[0];
            ny += step[1];
        }
    }
    return mobility * (kind == QUEEN ? 1 : 2) + pressure * (kind == QUEEN ? 7 : 5);
}

static int evaluate_chess(const BoardPosition *p)
{
    int pawns[2][8] = {{0}}, front[2][8] = {{0}}, bishops[2] = {0};
    int kings[2] = {0}, phase = 0, material = 0, position = 0;
    for (int at = 0; at < 64; ++at) {
        int piece = p->squares[at], kind = abs(piece);
        if (!piece) continue;
        int side = piece > 0 ? BOARD_LIGHT : BOARD_DARK;
        unsigned own = side_index(side);
        int x = at % 8, y = at / 8;
        if (kind == PAWN) {
            ++pawns[own][x];
            /* Record the pawn closest to home, including blockers behind its front pawn. */
            int rank = side > 0 ? 8 - y : y + 1;
            if (!front[own][x] || rank < front[own][x]) front[own][x] = rank;
        } else if (kind == KING) {
            kings[own] = at;
        } else {
            if (kind == BISHOP) ++bishops[own];
            phase += kind == QUEEN ? 4 : kind == ROOK ? 2 : 1;
        }
        material += side * values[kind];
    }
    if (phase > 24) phase = 24;
    for (int at = 0; at < 64; ++at) {
        int piece = p->squares[at], kind = abs(piece);
        if (!piece) continue;
        int side = piece > 0 ? BOARD_LIGHT : BOARD_DARK;
        unsigned own = side_index(side), enemy = own ^ 1;
        int x = at % 8, y = at / 8, advance = side > 0 ? 7 - y : y;
        int center = center_score(x, y), score = 0;
        switch (kind) {
        case PAWN: {
            score = center * 2 + advance * 4;
            if (advance == 1 && (x == 3 || x == 4)) score -= 14;
            if (pawns[own][x] > 1) score -= 13;
            bool isolated = true, passed = true;
            for (int file = x - 1; file <= x + 1; ++file) {
                if ((unsigned)file >= 8) continue;
                if (file != x && pawns[own][file]) isolated = false;
                if (front[enemy][file] && 8 - front[enemy][file] > advance) passed = false;
            }
            if (isolated) score -= 13;
            if (passed) score += (3 + (24 - phase) / 5) * advance * advance / 4;
            for (int dx = -1; dx <= 1; dx += 2)
                if ((unsigned)(x + dx) < 8 && (unsigned)(y + side) < 8 &&
                    p->squares[at + 8 * side + dx] == side * PAWN) score += 7;
            break;
        }
        case KNIGHT: score = 5 * center - (advance == 0 ? 12 : 0); break;
        case BISHOP: score = 3 * center + (bishops[own] > 1 ? 13 : 0) - (advance == 0 ? 10 : 0); break;
        case ROOK:
            score = center + (advance == 6 ? 17 : 0);
            if (!pawns[own][x]) score += pawns[enemy][x] ? 10 : 19;
            break;
        case QUEEN: score = 2 * center - (advance > 1 ? phase : 0); break;
        case KING: {
            int shelter = advance == 0 && (x == 2 || x == 6) ? 26 : -2 * center - 6 * advance;
            if ((unsigned)(y - side) < 8)
                for (int file = x - 1; file <= x + 1; ++file)
                    if ((unsigned)file < 8 && p->squares[(y - side) * 8 + file] == side * PAWN)
                        shelter += 8;
            int ending = 4 * center;
            if (material * side > 450) {
                int target = kings[enemy];
                ending += 37 - 4 * (abs(x - target % 8) + abs(y - target / 8));
                ending += (14 - center_score(target % 8, target / 8)) * 5;
            }
            score = (shelter * phase + ending * (24 - phase)) / 24;
            break;
        }
        default: break;
        }
        if (search_deeply && kind >= KNIGHT && kind <= QUEEN)
            score += chess_activity(p, at, kind, side, kings[enemy]);
        position += side * score;
    }
    return p->side * (material + position);
}

static int evaluate(const BoardPosition *p)
{
    return mode == BOARD_CHESS ? evaluate_chess(p) : evaluate_checkers(p);
}

static bool tactical(const BoardPosition *p, BoardMove move)
{
    return p->squares[move.to] || move.promote || (move.flags & (MOVE_PASSANT | MOVE_JUMP));
}

static int priority(const BoardPosition *p, BoardMove move, BoardMove preferred, unsigned ply)
{
    if (same_move(move, preferred)) return 28000;
    int attacker = abs(p->squares[move.from]), taken = abs(p->squares[move.to]);
    if (move.flags & MOVE_PASSANT) taken = PAWN;
    if (move.flags & MOVE_JUMP) taken = abs(p->squares[(move.from + move.to) / 2]);
    if (move.promote || taken) return 13000 + 7 * values[taken] - values[attacker] + values[move.promote];
    if (same_move(move, killers[ply][0])) return 10000;
    if (same_move(move, killers[ply][1])) return 9000;
    return move_history[side_index(p->side)][move.from][move.to] +
           2 * center_score(move.to % 8, move.to / 8) + (move.flags & MOVE_CASTLE ? 18 : 0);
}

static uint64_t cache_key(const SearchFrame *frame)
{
    return frame->key ^ ((uint64_t)(frame->position.quiet + 1) << 43) ^
           ((uint64_t)(frame->position.chain + 1) << 29);
}

static CacheEntry *cache_entry(uint64_t key)
{
    return &cache[((uint32_t)key ^ (uint32_t)(key >> 32)) & (CACHE_COUNT - 1)];
}

static int distance_score(int score, int ply)
{
    if (score > MATE - SEARCH_PLY) return score + ply;
    if (score < -MATE + SEARCH_PLY) return score - ply;
    return score;
}

static bool repeated(const SearchFrame *frame)
{
    if (frame->position.chain >= 0 || frame->position.quiet < 4) return false;
    unsigned left = frame->position.quiet, matches = 1;
    for (unsigned i = top; i > 1 && left; --i) {
        const SearchFrame *ancestor = &stack[i - 1];
        if (ancestor->position.chain >= 0) continue;
        if (ancestor->key == frame->key && ++matches == 3) return true;
        --left;
    }
    for (unsigned ago = 1; ago <= left && ago <= played_turn && ago <= played_size; ++ago)
        if (played[(played_turn - ago) % played_size] == frame->key && ++matches == 3) return true;
    return false;
}

static void begin_frame(SearchFrame *frame, BoardPosition position, unsigned depth,
                        unsigned qleft, int alpha, int beta)
{
    frame->position = position;
    frame->depth = depth;
    frame->qleft = qleft;
    frame->initial_alpha = frame->alpha = alpha;
    frame->beta = beta;
    frame->best = frame->selected_score = -INFINITY_SCORE;
    frame->initialized = frame->has_best = false;
    frame->cacheable = true;
    frame->count = frame->next = 0;
}

static void finish_frame(int score, bool save)
{
    SearchFrame *frame = &stack[top];
    if (save && frame->depth && frame->has_best && frame->cacheable) {
        uint64_t key = cache_key(frame);
        CacheEntry *entry = cache_entry(key);
        if (entry->stamp != stamp || entry->depth <= frame->depth || entry->key == key) {
            *entry = (CacheEntry){.key = key, .move = frame->best_move,
                .score = distance_score(score, (int)top), .stamp = stamp, .depth = frame->depth,
                .bound = score <= frame->initial_alpha ? UPPER_BOUND : score >= frame->beta ? LOWER_BOUND : EXACT};
        }
    }
    if (!top) {
        if (frame->has_best) decision = frame->best_move;
        completed_depth = root_depth;
        if (!frame->has_best || root_depth >= target_depth || abs(score) >= MATE - SEARCH_PLY) {
            done = true;
        } else {
            ++root_depth;
            begin_frame(frame, frame->position, root_depth, frame->qleft, -INFINITY_SCORE, INFINITY_SCORE);
        }
        return;
    }

    SearchFrame *parent = &stack[--top];
    if (parent->position.side != frame->position.side) score = -score;
    if (!frame->cacheable) parent->cacheable = false;
    BoardMove move = parent->active;
    /* A scout that beats alpha inside the window needs an exact re-search. */
    if (parent->scout && score > parent->alpha && score < parent->beta) {
        parent->scout = false;
        unsigned d = parent->depth && parent->position.side != frame->position.side ?
                     parent->depth - 1 : parent->depth;
        begin_frame(&stack[++top], frame->position, d, parent->qleft,
                    -parent->beta, -parent->alpha);
        return;
    }
    int choice = score;
    if (!top && noise_strength && abs(score) < MATE - SEARCH_PLY)
        choice += root_noise[move.from][move.to];
    if (choice > parent->selected_score) {
        parent->has_best = true;
        parent->selected_score = choice;
        parent->best_move = move;
        parent->best = score;
    }
    if (score > parent->alpha && (top || !noise_strength)) parent->alpha = score;
    if (parent->alpha < parent->beta || tactical(&parent->position, move) || !parent->depth) return;

    if (!same_move(killers[top][0], move)) {
        killers[top][1] = killers[top][0];
        killers[top][0] = move;
    }
    int16_t *history = &move_history[side_index(parent->position.side)][move.from][move.to];
    if (*history < 6000) *history += parent->depth * parent->depth;
}

static void expand_frame(SearchFrame *frame)
{
    ++nodes;
    frame->key = board_position_key(&frame->position);
    bool quiet = !frame->depth && frame->position.chain < 0;
    bool check = mode == BOARD_CHESS && board_in_check(&frame->position, frame->position.side);
    if (top && (repeated(frame) || frame->position.quiet >= (mode == BOARD_CHESS ? 100u : 80u) ||
                (mode == BOARD_CHESS && board_draw_material(&frame->position)))) {
        frame->cacheable = false;
        bool can_lose = mode == BOARD_CHECKERS || check;
        int score = can_lose && !board_has_move(&frame->position, mode) ? -MATE + (int)top : 0;
        finish_frame(score, false);
        return;
    }

    BoardMove preferred = !top ? decision : (BoardMove){0};
    uint64_t key = cache_key(frame);
    const CacheEntry *entry = cache_entry(key);
    if (top && entry->stamp == stamp && entry->key == key) {
        preferred = entry->move;
        int score = distance_score(entry->score, -(int)top);
        if (frame->depth && entry->depth >= frame->depth && (entry->bound == EXACT ||
            (entry->bound == LOWER_BOUND && score >= frame->beta) ||
            (entry->bound == UPPER_BOUND && score <= frame->alpha))) {
            finish_frame(score, false);
            return;
        }
    }
    if (quiet && mode == BOARD_CHESS && !frame->qleft) {
        int score = board_has_move(&frame->position, mode) ? evaluate(&frame->position)
                                                           : check ? -MATE + (int)top : 0;
        finish_frame(score, false);
        return;
    }
    if (quiet && mode == BOARD_CHESS && !check) {
        frame->count = board_tactical_moves(&frame->position, frame->moves);
        if (!frame->count) {
            int score = board_has_move(&frame->position, mode) ? evaluate(&frame->position) : 0;
            finish_frame(score, false);
            return;
        }
        frame->best = frame->selected_score = evaluate(&frame->position);
        if (frame->best > frame->alpha) frame->alpha = frame->best;
        if (frame->alpha >= frame->beta) {
            finish_frame(frame->best, false);
            return;
        }
    } else {
        if (top) {
            frame->count = board_moves(&frame->position, mode, frame->moves);
        } else {
            frame->count = root_count;
            memcpy(frame->moves, root_moves, root_count * sizeof(*root_moves));
        }
        if (!frame->count) {
            finish_frame(mode == BOARD_CHECKERS || check ? -MATE + (int)top : 0, false);
            return;
        }
    }
    if ((quiet && mode == BOARD_CHECKERS && !(frame->moves[0].flags & MOVE_JUMP)) ||
        top + 1 == SEARCH_PLY) {
        finish_frame(evaluate(&frame->position), false);
        return;
    }
    for (unsigned i = 0; i < frame->count; ++i)
        frame->priorities[i] = priority(&frame->position, frame->moves[i], preferred, top);
    frame->initialized = true;
}

static void visit_move(SearchFrame *frame)
{
    unsigned best = frame->next++;
    for (unsigned i = frame->next; i < frame->count; ++i)
        if (frame->priorities[i] > frame->priorities[best]) best = i;
    unsigned at = frame->next - 1;
    BoardMove move = frame->moves[best];
    frame->moves[best] = frame->moves[at];
    frame->priorities[best] = frame->priorities[at];
    frame->active = move;

    BoardPosition next = frame->position;
    board_play(&next, mode, move);
    bool passed = frame->position.side != next.side;
    unsigned depth = frame->depth && passed ? frame->depth - 1 : frame->depth;
    unsigned qleft = !frame->depth && frame->qleft && passed ? frame->qleft - 1 : frame->qleft;
    int alpha = frame->alpha, beta = frame->beta;
    if (!top && noise_strength) { alpha = -INFINITY_SCORE; beta = INFINITY_SCORE; }
    frame->scout = search_deeply && passed && frame->depth && frame->next > 1 &&
                   frame->alpha > -INFINITY_SCORE && frame->alpha + 1 < beta;
    if (frame->scout) beta = alpha + 1;
    begin_frame(&stack[++top], next, depth, qleft, passed ? -beta : alpha, passed ? -alpha : beta);
}

void board_bot_start(const BoardPosition *position, BoardMode selected_mode,
                     const BoardMove *legal, unsigned count, unsigned level, uint32_t seed,
                     const uint64_t *history, unsigned history_size, unsigned history_turn)
{
    if (level < BOARD_LEVEL_MIN) level = BOARD_LEVEL_MIN;
    if (level > BOARD_LEVEL_MAX) level = BOARD_LEVEL_MAX;
    const Strength *strength = &strengths[level - 1];
    mode = selected_mode;
    target_depth = mode == BOARD_CHESS ? strength->chess_depth : strength->checker_depth;
    noise_strength = strength->noise;
    node_limit = strength->node_limit;
    search_deeply = level >= 7;
    played = history;
    played_size = history_size;
    played_turn = history_turn;
    random_state = seed ? seed : 1;
    root_count = count;
    done = count <= 1;
    decision = count ? legal[0] : (BoardMove){0};
    top = completed_depth = nodes = 0;
    if (done) return;
    unsigned oversight = board_oversight_rate(level);
    if (oversight && random_number() % 100 < oversight) {
        decision = legal[random_number() % count];
        done = true;
        return;
    }
    if (++stamp == 0) { memset(cache, 0, sizeof(cache)); ++stamp; }
    memset(killers, 0, sizeof(killers));
    memset(move_history, 0, sizeof(move_history));
    memcpy(root_moves, legal, count * sizeof(*root_moves));
    int best = -INFINITY_SCORE;
    uint64_t assigned[BOARD_SQUARES] = {0};
    for (unsigned i = 0; i < count; ++i) {
        BoardMove move = root_moves[i];
        uint64_t destination = UINT64_C(1) << move.to;
        if (!(assigned[move.from] & destination)) {
            root_noise[move.from][move.to] = noise_strength ?
                (int)(random_number() % (2 * noise_strength + 1)) - (int)noise_strength : 0;
            assigned[move.from] |= destination;
        }
        int favor = priority(position, move, (BoardMove){0}, 0) + root_noise[move.from][move.to];
        if (favor > best) { best = favor; decision = move; }
    }
    root_depth = 1;
    begin_frame(&stack[0], *position, root_depth, strength->quiet_depth, -INFINITY_SCORE, INFINITY_SCORE);
}

bool board_bot_work(unsigned work)
{
    while (work-- && !done) {
        SearchFrame *frame = &stack[top];
        if (!frame->initialized) expand_frame(frame);
        else if (frame->next >= frame->count || frame->alpha >= frame->beta)
            finish_frame(frame->best, top != 0);
        else visit_move(frame);
        if (nodes >= node_limit) {
            if (!completed_depth && stack[0].has_best) decision = stack[0].best_move;
            done = true;
        }
    }
    return done;
}

BoardMove board_bot_best_move(void) { return decision; }
unsigned board_bot_depth(void) { return completed_depth; }
