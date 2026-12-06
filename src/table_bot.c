#include "table_bot.h"
#include "board_skill.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { LIMIT = 30000, MATE = 28000, STACK = 24, CACHE = 4096, GO_CHOICES = 16 };
typedef struct { uint64_t key; TableMove move; int16_t score; uint8_t depth, bound; } Entry;
typedef struct {
    TablePosition p;
    TableMove moves[TABLE_MOVES], active, best_move;
    int16_t priority[TABLE_MOVES];
    uint64_t key;
    int alpha, beta, original_alpha, best;
    unsigned depth, next, count;
    bool expanded, tactical, save, found, scout, check;
} Node;

typedef struct {
    TableMove move;
    int prior, value;
    unsigned visits;
} Candidate;

typedef struct { TablePosition p; uint64_t seen[40]; unsigned turns, limit, choice; int last; bool active; } Playout;

static Entry cache[CACHE];
static Node stack[STACK];
static TableMove roots[TABLE_MOVES], best_move;
static Candidate choices[GO_CHOICES];
static Playout rollout;
static unsigned root_count, level, depth_limit, depth, top, nodes, budget, explored, choice_count;
static unsigned completed_depth, go_next_root, go_stones;
static int root_scores[TABLE_MOVES];
static const unsigned tactical_noise[] = {340,220,125,70,27,0,0,0,0,0};
static TableGame game;
static bool done;
static uint32_t random_state;
static const TableRecord *played;
static const GoHistory *earlier_go_positions;
static unsigned played_count;
static const int go_dirs[][2] = {{-1,0},{1,0},{0,-1},{0,1}};

static uint32_t next_random(void)
{
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    return random_state ^= random_state << 5;
}

static int min(int a, int b) { return a < b ? a : b; }
static int max(int a, int b) { return a > b ? a : b; }

static int reversi_eval(const TablePosition *p, bool final)
{
    static const int8_t squares[64] = {
        85,-29,12,5,5,12,-29,85, -29,-47,-5,-4,-4,-5,-47,-29,
        12,-5,7,3,3,7,-5,12, 5,-4,3,1,1,3,-4,5,
        5,-4,3,1,1,3,-4,5, 12,-5,7,3,3,7,-5,12,
        -29,-47,-5,-4,-4,-5,-47,-29, 85,-29,12,5,5,12,-29,85
    };
    int occupied = 0, material = 0, weight = 0, frontier = 0, stable = 0;
    uint64_t targets[2];
    table_reversi_mobility(p, targets);
    final |= !(targets[0] | targets[1]);
    for (int i = 0; i < 64; ++i) {
        int side = p->cells[i];
        if (!side) continue;
        ++occupied;
        material += side;
        int positional = squares[i];
        if (positional < -5) {
            int corner = (i % 8 < 4 ? 0 : 7) + (i / 8 < 4 ? 0 : 56);
            if (p->cells[corner]) positional = p->cells[corner] == side ? 13 : -10;
        }
        weight += side * positional;
        int x = i % 8, y = i / 8;
        if ((x && !p->cells[i-1]) || (x < 7 && !p->cells[i+1]) ||
            (y && !p->cells[i-8]) || (y < 7 && !p->cells[i+8])) frontier -= side;
    }
    if (final) return material == 0 ? 0 : p->side * (material * 25 + (material > 0 ? 21000 : -21000));
    int mobility = __builtin_popcountll(targets[p->side > 0]) -
                   __builtin_popcountll(targets[p->side < 0]);
    static const uint8_t corners[] = {0,7,56,63};
    for (int i = 0; i < 4; ++i) {
        int corner = corners[i], side = p->cells[corner];
        if (!side) continue;
        int x = corner % 8 ? -1 : 1, y = corner / 8 ? -8 : 8;
        for (int j = 1; j < 8 && p->cells[corner+j*x] == side; ++j) stable += side;
        for (int j = 1; j < 8 && p->cells[corner+j*y] == side; ++j) stable += side;
    }
    int count_weight = occupied > 51 ? 6 + (occupied - 51) * 3 : occupied > 41 ? 4 : -3;
    return p->side * (weight + frontier * 8 + stable * 18 + material * count_weight) + mobility * 15;
}

static int royal_open_rays(const TablePosition *p, int at, int side, int height,
                           const int dirs[4][2])
{
    int score = 0;
    for (unsigned d = 0; d < 4; ++d) {
        int dx = dirs[d][0], dy = dirs[d][1];
        int x = at % 9 + dx, y = at / 9 + dy;
        while ((unsigned)x < 9 && (unsigned)y < (unsigned)height) {
            int piece = p->cells[y * 9 + x] * side;
            if (piece) {
                score += piece < 0;
                break;
            }
            score += 2;
            x += dx;
            y += dy;
        }
    }
    return score;
}

static int royal_eval(const TablePosition *p)
{
    static const int diagonals[4][2] = {{1,1},{1,-1},{-1,1},{-1,-1}};
    int height = table_height(game);
    int score = 0, total = 9 * height;
    for (int i = 0; i < total; ++i) {
        int piece = p->cells[i];
        if (!piece) continue;
        int side = piece > 0 ? 1 : -1, kind = abs(piece), x = i % 9, y = i / 9;
        int advance = side > 0 ? height - 1 - y : y;
        int center = 4 - abs(x - 4);
        int king = p->king[side < 0];
        int near = king >= 0 ? 13 - abs(x - king % 9) - abs(y - king / 9) : 0;
        int enemy_king = p->king[side > 0];
        int attack_distance = abs(x - enemy_king % 9) + abs(y - enemy_king / 9);
        int value = table_royal_material(game,piece);
        if (game == XIANGQI) {
            if (kind == X_PAWN) value += 8 * advance + (advance >= 5 ? 22 + 6 * center : 0);
            else if (kind == X_HORSE) {
                value += center * 8 + 5 * min(advance, 4);
                for (int d = 0; d < 4; ++d) {
                    int nx = x + go_dirs[d][0], ny = y + go_dirs[d][1];
                    if ((unsigned)nx < 9 && (unsigned)ny < 10 && p->cells[ny*9+nx])
                        value -= 6;
                }
            }
            else if (kind == X_ROOK || kind == X_CANNON) {
                value += 4 * center + near * 2 + 7 * max(0, 6 - attack_distance);
                if (level >= 7) value += royal_open_rays(p, i, side, height, go_dirs);
            }
            else if (kind == X_KING) value += 8 * (2 - advance);
            else if (kind == X_ADVISOR || kind == X_ELEPHANT) value += 5 * max(near - 8, 0);
        } else {
            if (kind == S_KING) {
                value += abs(x - 4) * 9 - advance * 7;
                for (int dx = -1; dx <= 1; ++dx) {
                    int nx = x + dx, ny = y - side;
                    if ((unsigned)nx >= 9 || (unsigned)ny >= 9) continue;
                    int guard = p->cells[ny * 9 + nx] * side;
                    if (guard == S_GOLD || guard == S_SILVER || guard == S_PAWN) value += 18;
                    if (guard < 0) value -= 23;
                }
            } else if (kind == S_PAWN || kind == S_LANCE || kind == S_KNIGHT) {
                value += (advance * advance) / 2 + center * 3;
            } else {
                value += 3 * center;
                if (kind == S_GOLD || kind == S_SILVER) value += 7 * max(0, near - 9);
                if (kind == S_BISHOP || kind == S_HORSE || kind == S_ROOK || kind == S_DRAGON) {
                    value += 9 * max(0, 7 - attack_distance);
                    if (level >= 7)
                        value += royal_open_rays(p, i, side, height,
                                                  kind == S_BISHOP || kind == S_HORSE ? diagonals : go_dirs);
                }
            }
        }
        score += side * value;
    }
    if (game == SHOGI)
        for (int kind = S_PAWN; kind <= S_ROOK; ++kind)
            score += (p->hands[1][kind] - p->hands[0][kind]) * table_royal_material(game,kind) * 11 / 10;
    return score * p->side;
}

static int move_priority(const TablePosition *p, TableMove move, TableMove preferred)
{
    if (table_equal_move(move, preferred)) return 28000;
    if (move.to == TABLE_PASS) return -600;
    int x = move.to % table_width(game), y = move.to / table_width(game);
    if (game == REVERSI) {
        bool edge_x = x == 0 || x == 7, edge_y = y == 0 || y == 7;
        return (edge_x && edge_y ? 3100 : edge_x || edge_y ? 70 : 0) -
               (x == 1 || x == 6 ? 30 : 0) - (y == 1 || y == 6 ? 30 : 0);
    }
    int take = abs(p->cells[move.to]);
    int value = (take ? 6000 + 5 * table_royal_material(game,take) -
                            table_royal_material(game,move.piece) : 0) +
                (move.promote ? 500 + table_royal_material(game,move.promote) -
                                      table_royal_material(game,move.piece) : 0);
    return value + 4 - abs(x - 4);
}

static void begin(Node *n, const TablePosition *p, unsigned d, int alpha, int beta)
{
    n->p = *p;
    n->depth = d;
    n->alpha = n->original_alpha = alpha;
    n->beta = beta;
    n->expanded = n->tactical = n->found = n->scout = false;
    n->save = true;
    n->count = n->next = 0;
    n->best = -LIMIT;
}

static uint64_t cache_key(const Node *n)
{
    if (game != XIANGQI) return n->key;
    return n->key ^ ((uint64_t)n->p.quiet * UINT64_C(0x9e3779b97f4a7c15));
}

static Entry *entry_for(uint64_t key)
{
    return &cache[((unsigned)key ^ (unsigned)(key >> 32)) & (CACHE - 1)];
}

static int mate_offset(int value, int ply)
{
    if (value > MATE - STACK) return value + ply;
    if (value < -MATE + STACK) return value - ply;
    return value;
}

static unsigned child_depth(const Node *parent)
{
    return parent->depth && parent->active.to != TABLE_PASS ? parent->depth - 1 : parent->depth;
}

static void finish(int score)
{
    Node *n = &stack[top];
    if (top && n->save && n->found && n->depth) {
        uint64_t key = cache_key(n);
        Entry *entry = entry_for(key);
        if (entry->key != key || entry->depth <= n->depth)
            *entry = (Entry){key,n->best_move,mate_offset(score, (int)top),n->depth,
                             score <= n->original_alpha ? 1 : score >= n->beta ? 2 : 0};
    }
    if (!top) {
        if (n->found) best_move = n->best_move;
        completed_depth = depth;
        if (++depth <= depth_limit && abs(score) < MATE - STACK) {
            begin(n,&n->p,depth,-LIMIT,LIMIT);
        } else {
            done = true;
        }
        return;
    }
    Node *parent = &stack[--top];
    if (!n->save) parent->save = false;
    score = -score;
    if (parent->scout && score > parent->alpha && score < parent->beta) {
        parent->scout = false;
        begin(&stack[++top], &n->p, child_depth(parent), -parent->beta, -parent->alpha);
        return;
    }
    if (!top && tactical_noise[level - 1] && abs(score) < MATE - STACK) {
        for (unsigned i = 0; i < root_count; ++i)
            if (table_equal_move(parent->active, roots[i])) { score += root_scores[i]; break; }
    }
    if (score > parent->best) {
        parent->best = score;
        parent->best_move = parent->active;
        parent->found = true;
    }
    if ((top || !tactical_noise[level - 1]) && score > parent->alpha) parent->alpha = score;
}

/* The root already appears at the end of the played history. */
static TableRecord search_record(unsigned index)
{
    if (index < played_count) return played[index];
    const Node *n = &stack[index - played_count + 1];
    return (TableRecord){n->key, -n->p.side, n->check};
}

static bool repetition_score(const Node *n, int *score)
{
    unsigned current = played_count + top - 1;
    unsigned available = game == XIANGQI ? (unsigned)min((int)current,n->p.quiet) : current;
    unsigned matches = 1, target = game == XIANGQI ? 3 : 4;
    for (unsigned ago = 2; ago <= available; ago += 2) {
        if (search_record(current - ago).key != n->key || ++matches < target) continue;
        bool continuous[2] = {true, true};
        for (unsigned i = current - ago + 1; i <= current; ++i) {
            TableRecord record = search_record(i);
            continuous[record.mover > 0] &= record.check;
        }
        *score = 0;
        if (continuous[0] != continuous[1])
            *score = continuous[n->p.side > 0] ? -MATE + (int)top : MATE - (int)top;
        return true;
    }
    return false;
}

static void expand(Node *n)
{
    ++nodes;
    n->key = table_key(&n->p, game);
    n->check = game != REVERSI && table_in_check(&n->p, game, n->p.side);
    int score = 0;
    if (top && game != REVERSI &&
        (repetition_score(n, &score) || (game == XIANGQI && n->p.quiet >= 120))) {
        n->save = false;
        finish(table_royal_has_move(&n->p, game) ? score : -MATE + (int)top);
        return;
    }
    if (game == REVERSI && (!n->depth || n->p.passes >= 2)) {
        finish(reversi_eval(&n->p,n->p.passes >= 2));
        return;
    }
    n->tactical = !n->depth && game != REVERSI;
    if (n->tactical && top >= depth + (level >= 8 ? 4u : level >= 5 ? 2u : 0u)) {
        finish(!table_royal_has_move(&n->p, game) ? -MATE + (int)top : royal_eval(&n->p));
        return;
    }
    TableMove preferred = !top ? best_move : (TableMove){0};
    uint64_t key = cache_key(n);
    const Entry *entry = entry_for(key);
    if (top && entry->depth && entry->key == key) {
        preferred = entry->move;
        int value = mate_offset(entry->score,-(int)top);
        if (n->depth && entry->depth >= n->depth &&
            (!entry->bound || (entry->bound == 1 && value <= n->alpha) ||
                              (entry->bound == 2 && value >= n->beta))) {
            finish(value);
            return;
        }
    }
    if (!top) {
        n->count = root_count;
        memcpy(n->moves,roots,root_count * sizeof(*roots));
    } else {
        n->count = table_moves(&n->p,game,n->moves);
    }
    if (!n->count) {
        finish(game == REVERSI ? reversi_eval(&n->p,true) : -MATE + (int)top);
        return;
    }
    if (top + 1 >= STACK) {
        finish(game == REVERSI ? reversi_eval(&n->p,false) : royal_eval(&n->p));
        return;
    }
    if (n->tactical && !n->check) {
        n->best = royal_eval(&n->p);
        if (n->best >= n->beta) { finish(n->best); return; }
        n->alpha = max(n->alpha,n->best);
        unsigned kept = 0;
        for (unsigned i = 0; i < n->count; ++i) {
            TableMove move = n->moves[i];
            bool forcing = n->p.cells[move.to] || move.promote;
            if (!forcing && level >= 8 && top == depth && move.from == TABLE_DROP) {
                int king = n->p.king[n->p.side < 0];
                if (abs(move.to % 9 - king % 9) <= 2 && abs(move.to / 9 - king / 9) <= 2) {
                    TablePosition next = n->p;
                    table_apply(&next, game, move);
                    forcing = table_in_check(&next, game, next.side);
                }
            }
            if (forcing) n->moves[kept++] = move;
        }
        n->count = kept;
    }
    for (unsigned i = 0; i < n->count; ++i)
        n->priority[i] = move_priority(&n->p,n->moves[i],preferred);
    n->expanded = true;
}

static void visit(Node *n)
{
    unsigned at = n->next++, best = at;
    for (unsigned i = n->next; i < n->count; ++i)
        if (n->priority[i] > n->priority[best]) best = i;
    n->active = n->moves[best];
    n->moves[best] = n->moves[at];
    n->priority[best] = n->priority[at];
    TablePosition p = n->p;
    table_apply(&p,game,n->active);
    int alpha = n->alpha, beta = n->beta;
    if (!top && tactical_noise[level - 1]) { alpha = -LIMIT; beta = LIMIT; }
    n->scout = level >= 7 && n->depth && n->next > 1 && alpha > -LIMIT && alpha + 1 < beta;
    if (n->scout) beta = alpha + 1;
    begin(&stack[++top], &p, child_depth(n), -beta, -alpha);
}

static bool go_eye(const TablePosition *p, int at)
{
    int x = at % 9, y = at / 9, enemies = 0, offboard = 0;
    for (int dy = -1; dy <= 1; dy += 2) {
        for (int dx = -1; dx <= 1; dx += 2) {
            int nx = x + dx, ny = y + dy;
            if ((unsigned)nx >= 9 || (unsigned)ny >= 9) ++offboard;
            else enemies += p->cells[ny * 9 + nx] == -p->side;
        }
    }
    return enemies <= (offboard ? 0 : 1);
}

static int go_heuristic(const TablePosition *p, int at, const TablePosition *after)
{
    int side = p->side, x = at % 9, y = at / 9;
    int edge = min(min(x, 8-x), min(y, 8-y));
    int near_friend = 0, near_foe = 0, empty = 0, total_friend = 0;
    int captures = 0, rescue = 0, pressure = 0;
    uint8_t group[TABLE_MAX];
    bool counted[TABLE_MAX] = {false};
    unsigned libs;
    for (int d = 0; d < 4; ++d) {
        int nx = x + go_dirs[d][0], ny = y + go_dirs[d][1];
        if ((unsigned)nx >= 9 || (unsigned)ny >= 9) continue;
        int cell = ny * 9 + nx, piece = p->cells[cell] * side;
        if (piece == 0) { ++empty; continue; }
        near_friend += piece > 0;
        near_foe += piece < 0;
        if (counted[cell]) continue;

        unsigned size = table_go_group(p,cell,group,&libs);
        for (unsigned i = 0; i < size; ++i) counted[group[i]] = true;
        if (piece > 0) {
            if (libs == 1) rescue += min(5,size);
        } else if (!after->cells[cell]) {
            captures += size;
        } else {
            size = table_go_group(after,cell,group,&libs);
            if (libs == 1) pressure += min(4,size);
        }
    }
    if (!near_foe && near_friend && !empty && go_eye(p,at)) return -250;
    unsigned size = table_go_group(after,at,group,&libs);
    if (libs == 1) return captures * 18 - 35 - (int)size * (level >= 7 ? 21 : 13);
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx) {
            if (abs(dx)+abs(dy) > 3 || (unsigned)(x+dx) >= 9 || (unsigned)(y+dy) >= 9) continue;
            if (p->cells[at+dy*9+dx] == side) ++total_friend;
        }
    int score = captures * 43 + rescue * 21 + pressure * 15 + near_foe * 7 + near_friend * 6;
    score += edge == 2 ? 21 : edge == 1 ? 12 : edge == 0 ? 0 : 14;
    score -= total_friend > 3 ? (total_friend - 3) * 7 : 0;
    return score + min(6,libs) * 3;
}

static void go_rank_roots(void)
{
    const TablePosition *p = &stack[0].p;
    unsigned width = 4 + level;
    unsigned end = (unsigned)min((int)root_count, (int)go_next_root + 4);
    for (; go_next_root < end; ++go_next_root) {
        TableMove move = roots[go_next_root];
        int score = -75;
        if (move.to != TABLE_PASS) {
            TablePosition next = *p;
            table_apply(&next,game,move);
            score = go_heuristic(p,move.to,&next);
            if (go_stones < 8 && (move.to % 9 == 2 || move.to % 9 == 6) &&
                (move.to / 9 == 2 || move.to / 9 == 6)) score += 15;
        } else if (p->passes) {
            int points[2];
            table_go_score(p,NULL,points);
            int margin = points[p->side > 0] - points[p->side < 0];
            if (margin > 0 && go_stones >= 32) score = 32 + min(50, margin * 2);
        }
        if (level < 6) {
            unsigned noise = tactical_noise[level - 1] / 3;
            score += (int)(next_random() % (2 * noise + 1)) - (int)noise;
        }
        unsigned at = choice_count;
        if (at == width && score <= choices[at - 1].prior) continue;
        if (at == width) --at;
        else ++choice_count;
        while (at && choices[at-1].prior < score) { choices[at] = choices[at-1]; --at; }
        choices[at] = (Candidate){.move = move,.prior = score};
    }
    best_move = choices[0].move;
    if (level <= 3 && go_next_root == root_count) done = true;
}

static int go_value(const TablePosition *p, int side)
{
    int points[2];
    table_go_score(p,NULL,points);
    int value = points[side > 0] - points[side < 0];
    if (p->passes >= 2) return max(-105,min(105,value));
    int contact = 0, influence = 0, stones = 0;
    bool seen[81] = {false};
    for (int i = 0; i < 81; ++i) {
        if (!p->cells[i]) {
            int x = i % 9, y = i / 9, local = 0;
            for (int d = 0; d < 4; ++d) {
                int nx = x + go_dirs[d][0], ny = y + go_dirs[d][1];
                if ((unsigned)nx < 9 && (unsigned)ny < 9) local += p->cells[ny * 9 + nx];
            }
            influence += local > 0 ? 1 : local < 0 ? -1 : 0;
            continue;
        }
        ++stones;
        if (seen[i]) continue;
        uint8_t group[TABLE_MAX];
        unsigned libs, count = table_go_group(p,i,group,&libs);
        for (unsigned j = 0; j < count; ++j) seen[group[j]] = true;
        if (libs < 3) contact -= p->cells[i] * side * (int)count * (libs == 1 ? 3 : 1);
    }
    if (stones < 45)
        value = value * (stones + 12) / 58 + side * influence / 2;
    return max(-105,min(105,value + contact));
}

static void go_consider(int at, bool tried[81], TablePosition *next, int *best, int *best_at)
{
    if (at < 0 || at >= 81 || tried[at] || rollout.p.cells[at]) return;
    tried[at] = true;
    TablePosition position = rollout.p;
    if (!table_apply(&position, GO, (TableMove){TABLE_PLACE,at,0,0}) ||
        table_go_history_contains(earlier_go_positions, position.hash)) return;
    for (unsigned i = 0; i < rollout.turns + 2; ++i)
        if (rollout.seen[i] == position.hash) return;
    unsigned noise = level >= 8 ? 24 : 64;
    int score = go_heuristic(&rollout.p, at, &position) +
                (int)(next_random() % noise) - (int)noise / 2;
    if (score > *best) {
        *best = score;
        *next = position;
        *best_at = at;
    }
}

static void go_local_replies(bool tried[81], TablePosition *next, int *best, int *best_at)
{
    bool seen[81] = {false};
    int x = rollout.last % 9, y = rollout.last / 9;
    for (int offset = -1; offset < 4; ++offset) {
        int nx = x + (offset < 0 ? 0 : go_dirs[offset][0]);
        int ny = y + (offset < 0 ? 0 : go_dirs[offset][1]);
        if ((unsigned)nx >= 9 || (unsigned)ny >= 9) continue;
        int at = ny * 9 + nx;
        if (!rollout.p.cells[at]) {
            go_consider(at, tried, next, best, best_at);
            continue;
        }
        if (seen[at]) continue;
        uint8_t members[TABLE_MAX];
        unsigned liberties, n = table_go_group(&rollout.p, at, members, &liberties);
        for (unsigned i = 0; i < n; ++i) seen[members[i]] = true;
        if (liberties > 2) continue;
        for (unsigned i = 0; i < n; ++i)
            for (int d = 0; d < 4; ++d) {
                int ax = members[i] % 9 + go_dirs[d][0], ay = members[i] / 9 + go_dirs[d][1];
                if ((unsigned)ax < 9 && (unsigned)ay < 9) go_consider(ay * 9 + ax, tried, next, best, best_at);
            }
    }
}

static void go_work(void)
{
    if (!rollout.active) {
        int best = -200000;
        unsigned choice = 0;
        float root_visits = sqrtf((float)explored + 1);
        for (unsigned i = 0; i < choice_count; ++i) {
            Candidate *c = &choices[i];
            float policy = max(9, 42 - (choices[0].prior - c->prior) / 2);
            int score = c->prior / 8 + (c->visits ? c->value / (int)c->visits : 0) +
                        (int)(policy * root_visits / (1 + c->visits));
            if (!c->visits) score += 160;
            if (score > best) { best = score; choice = i; }
        }
        rollout = (Playout){.p = stack[0].p,.choice = choice,.limit = 6 + 2 * level,
                            .last = choices[choice].move.to,.active = true};
        table_apply(&rollout.p,GO,choices[choice].move);
        rollout.seen[0] = stack[0].p.hash;
        rollout.seen[1] = rollout.p.hash;
    }
    if (rollout.turns >= rollout.limit || rollout.p.passes >= 2) {
        Candidate *tested = &choices[rollout.choice];
        tested->value += go_value(&rollout.p,stack[0].p.side);
        ++tested->visits;
        ++explored;
        rollout.active = false;
        if (explored < choice_count) return;
        int best = -200000;
        for (unsigned i = 0; i < choice_count; ++i) {
            const Candidate *c = &choices[i];
            if (!c->visits) continue;
            int score = c->value / (int)c->visits + c->prior / 4;
            if (score > best) { best = score; best_move = c->move; }
        }
        if (explored >= 6 + level * level) done = true;
        return;
    }

    unsigned start = next_random() % 81;
    TablePosition next = rollout.p;
    TableMove pass = {TABLE_PASS,TABLE_PASS,0,0};
    table_apply(&next,GO,pass);
    int best = rollout.p.passes && level >= 7 ? -15 : -65;
    bool tried[81] = {false};
    int best_at = TABLE_PASS;
    if (level >= 7 && rollout.last < 81) go_local_replies(tried, &next, &best, &best_at);
    for (unsigned i = 0, sampled = 0; i < 81 && sampled < 6 + level / 2; ++i) {
        int at = (start + i * 31u) % 81;
        if (rollout.p.cells[at] || tried[at]) continue;
        ++sampled;
        go_consider(at, tried, &next, &best, &best_at);
    }
    rollout.last = best_at;
    rollout.p = next;
    rollout.seen[++rollout.turns + 1] = next.hash;
}

void table_bot_start(const TablePosition *p, TableGame selected_game, const TableMove *legal, unsigned count,
                     const TableRecord *history, unsigned history_count, unsigned strength, uint32_t seed,
                     const GoHistory *go_history)
{
    game = selected_game;
    level = max(1,min(10,strength));
    played = history;
    played_count = history_count;
    earlier_go_positions = go_history;
    random_state = seed ? seed : 1;
    done = count <= 1;
    root_count = count;
    if (count) best_move = legal[0];
    if (done) return;
    unsigned oversight = board_oversight_rate(level);
    if (oversight && next_random() % 100 < oversight) {
        unsigned n = count;
        if (game == GO && legal[n - 1].to == TABLE_PASS) --n;
        best_move = legal[next_random() % n];
        done = true;
        return;
    }
    memcpy(roots,legal,count * sizeof(*legal));
    if (game == GO) {
        stack[0].p = *p;
        explored = 0;
        rollout.active = false;
        choice_count = go_next_root = go_stones = 0;
        for (int i = 0; i < 81; ++i) go_stones += p->cells[i] != 0;
        return;
    }
    memset(cache,0,sizeof(cache));
    static const unsigned royal_depth[] = {1,1,1,2,2,3,4,5,6,8};
    static const unsigned reversi_depth[] = {1,1,2,3,4,5,7,9,12,15};
    depth_limit = (game == REVERSI ? reversi_depth : royal_depth)[level - 1];
    if (game == REVERSI && level >= 8) {
        int empty = 0;
        for (int i = 0; i < 64; ++i) empty += !p->cells[i];
        if (empty <= 13) depth_limit = (unsigned)empty;
    }
    static const unsigned royal_budget[] = {85,140,240,450,800,1400,2500,4400,7200,11500};
    static const unsigned reversi_budget[] = {80,150,300,650,1400,3000,7700,17000,38000,82000};
    budget = (game == REVERSI ? reversi_budget : royal_budget)[level - 1];
    top = nodes = completed_depth = 0;
    depth = 1;
    unsigned noise = tactical_noise[level - 1];
    if (game == REVERSI) noise = noise * 2 / 3;
    for (unsigned i = 0; i < count; ++i)
        root_scores[i] = noise ? (int)(next_random() % (2 * noise + 1)) - (int)noise : 0;
    unsigned favorite = 0;
    for (unsigned i = 1; i < count; ++i)
        if (move_priority(p,roots[i],(TableMove){0}) > move_priority(p,roots[favorite],(TableMove){0}))
            favorite = i;
    best_move = roots[favorite];
    begin(stack,p,depth,-LIMIT,LIMIT);
}

bool table_bot_work(void)
{
    if (done) return true;
    if (game == GO) {
        if (go_next_root < root_count) go_rank_roots();
        else go_work();
        return done;
    }
    unsigned batch = game == REVERSI ? 8 : 1;
    while (batch-- && !done) {
        Node *n = &stack[top];
        if (!n->expanded) expand(n);
        else if (n->next >= n->count || n->alpha >= n->beta) finish(n->best);
        else visit(n);
        if (nodes >= budget) {
            if (!completed_depth && stack[0].found) best_move = stack[0].best_move;
            done = true;
        }
    }
    return done;
}

TableMove table_bot_move(void) { return best_move; }
