#include "table_rules.h"
#include <stdlib.h>
#include <string.h>

static const int orthogonal[4][2] = {{-1,0},{1,0},{0,-1},{0,1}};
static const int directions[8][2] = {{-1,0},{1,0},{0,-1},{0,1},{-1,-1},{1,-1},{-1,1},{1,1}};

int table_width(TableGame game) { return game == REVERSI ? 8 : 9; }
int table_height(TableGame game) { return game == XIANGQI ? 10 : table_width(game); }

static bool inside(int x, int y, int w, int h)
{
    return (unsigned)x < (unsigned)w && (unsigned)y < (unsigned)h;
}

static uint64_t stone_key(int at, int side)
{
    /* A stateless Zobrist generator. The board hash is updated only when stones change. */
    uint32_t a = (uint32_t)(at * 2 + (side > 0)) + UINT32_C(0x9e3779b9);
    a = (a ^ (a >> 16)) * UINT32_C(0x21f0aaad);
    a = (a ^ (a >> 15)) * UINT32_C(0x735a2d97);
    uint32_t b = a * UINT32_C(0x9e3779b9);
    return (uint64_t)(a ^ (a >> 15)) << 32 | (b ^ b >> 11);
}

bool table_equal_move(TableMove a, TableMove b)
{
    return a.from == b.from && a.to == b.to && a.promote == b.promote && a.piece == b.piece;
}

void table_start(TablePosition *p, TableGame game)
{
    *p = (TablePosition){.side = 1, .king = {-1,-1}};
    if (game == REVERSI) {
        p->cells[27] = p->cells[36] = -1;
        p->cells[28] = p->cells[35] = 1;
    } else if (game == XIANGQI) {
        static const int8_t back[] = {X_ROOK,X_HORSE,X_ELEPHANT,X_ADVISOR,X_KING,
                                      X_ADVISOR,X_ELEPHANT,X_HORSE,X_ROOK};
        for (int x = 0; x < 9; ++x) {
            p->cells[x] = -back[x];
            p->cells[81 + x] = back[x];
            if (x % 2 == 0) {
                p->cells[27 + x] = -X_PAWN;
                p->cells[54 + x] = X_PAWN;
            }
        }
        p->cells[19] = p->cells[25] = -X_CANNON;
        p->cells[64] = p->cells[70] = X_CANNON;
        p->king[0] = 4;
        p->king[1] = 85;
    } else if (game == SHOGI) {
        static const int8_t back[] = {S_LANCE,S_KNIGHT,S_SILVER,S_GOLD,S_KING,
                                      S_GOLD,S_SILVER,S_KNIGHT,S_LANCE};
        for (int x = 0; x < 9; ++x) {
            p->cells[x] = -back[x];
            p->cells[72 + x] = back[x];
            p->cells[18 + x] = -S_PAWN;
            p->cells[54 + x] = S_PAWN;
        }
        p->cells[10] = -S_ROOK;
        p->cells[16] = -S_BISHOP;
        p->cells[64] = S_BISHOP;
        p->cells[70] = S_ROOK;
        p->king[0] = 4;
        p->king[1] = 76;
    }
}

static int intervening(const TablePosition *p, int from, int to, int step)
{
    int count = 0;
    for (int at = from + step; at != to; at += step) count += p->cells[at] != 0;
    return count;
}

static bool palace(int x, int y, int side)
{
    return x >= 3 && x <= 5 && (side > 0 ? y >= 7 : y <= 2);
}

static bool reaches(const TablePosition *p, TableGame game, int from, int to, int side)
{
    if (from == to) return false;
    int dx = to % 9 - from % 9, dy = to / 9 - from / 9;
    int ax = abs(dx), ay = abs(dy), advance = -dy * side;
    int kind = abs(p->cells[from]);
    int step = (dx > 0) - (dx < 0) + 9 * ((dy > 0) - (dy < 0));
    if (game == XIANGQI) {
        int x = to % 9, y = to / 9;
        switch (kind) {
        case X_KING:
            if (p->cells[to] == -side * X_KING && !dx && !intervening(p,from,to,step))
                return true;
            return ax + ay == 1 && palace(x,y,side);
        case X_ADVISOR: return ax == 1 && ay == 1 && palace(x,y,side);
        case X_ELEPHANT:
            return ax == 2 && ay == 2 && (side > 0 ? y >= 5 : y <= 4) &&
                   !p->cells[(from + to) / 2];
        case X_HORSE:
            return ax * ay == 2 &&
                   !p->cells[from + (ax == 2 ? dx / 2 : dy / 2 * 9)];
        case X_ROOK: return (!dx || !dy) && !intervening(p,from,to,step);
        case X_CANNON:
            return (!dx || !dy) && intervening(p,from,to,step) == (p->cells[to] != 0);
        case X_PAWN:
            return (advance == 1 && !dx) ||
                   (!dy && ax == 1 && (side > 0 ? from / 9 <= 4 : from / 9 >= 5));
        default: return false;
        }
    }
    switch (kind) {
    case S_KING: return ax <= 1 && ay <= 1;
    case S_PAWN: return !dx && advance == 1;
    case S_LANCE: return !dx && advance > 0 && !intervening(p,from,to,step);
    case S_KNIGHT: return ax == 1 && advance == 2;
    case S_SILVER: return (advance == 1 && ax <= 1) || (advance == -1 && ax == 1);
    case S_GOLD: case S_TOKIN: case S_PRO_LANCE: case S_PRO_KNIGHT: case S_PRO_SILVER:
        return (advance == 1 && ax <= 1) || (advance == -1 && !dx) || (!dy && ax == 1);
    case S_HORSE:
        if (ax + ay == 1) return true;
        /* fall through */
    case S_BISHOP: return ax == ay && !intervening(p,from,to,step);
    case S_DRAGON:
        if (ax == 1 && ay == 1) return true;
        /* fall through */
    case S_ROOK: return (!dx || !dy) && !intervening(p,from,to,step);
    default: return false;
    }
}

bool table_in_check(const TablePosition *p, TableGame game, int side)
{
    int king = p->king[side > 0];
    if (king < 0 || game == GO || game == REVERSI) return false;
    bool xiangqi = game == XIANGQI;
    int w = 9, h = table_height(game), x = king % w, y = king / w;
    /* Leapers and step pieces only attack within two squares of the king. */
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            if (!inside(x + dx,y + dy,w,h)) continue;
            int from = king + dy*w + dx, kind = -side * p->cells[from];
            if (kind <= 0) continue;
            if (xiangqi ? kind == X_ROOK || kind == X_CANNON :
                          kind == S_LANCE || kind == S_BISHOP || kind == S_ROOK) continue;
            if (reaches(p,game,from,king,-side)) return true;
        }
    }
    for (int d = 0; d < (xiangqi ? 4 : 8); ++d) {
        int dx = directions[d][0], dy = directions[d][1], occupied = 0;
        for (int nx = x + dx, ny = y + dy; inside(nx,ny,w,h); nx += dx, ny += dy) {
            int from = ny*w + nx, piece = p->cells[from];
            if (!piece) continue;
            int kind = -side * piece;
            if (!xiangqi) {
                if (kind > 0 && reaches(p,game,from,king,-side)) return true;
                break;
            }
            if (++occupied == 2) {
                if (kind == X_CANNON) return true;
                break;
            }
            if (kind == X_ROOK || (kind == X_KING && !dx)) return true;
        }
    }
    return false;
}

static int demote(int kind)
{
    if (kind >= S_TOKIN && kind <= S_PRO_SILVER) return kind - S_TOKIN + S_PAWN;
    if (kind == S_HORSE) return S_BISHOP;
    if (kind == S_DRAGON) return S_ROOK;
    return kind;
}

static int promotion(int kind)
{
    if (kind >= S_PAWN && kind <= S_SILVER) return kind - S_PAWN + S_TOKIN;
    if (kind == S_BISHOP) return S_HORSE;
    if (kind == S_ROOK) return S_DRAGON;
    return 0;
}

static int distance_to_end(int at, int side)
{
    return side > 0 ? at / 9 : 8 - at / 9;
}

static bool dead_rank(int kind, int at, int side)
{
    int left = distance_to_end(at, side);
    return ((kind == S_PAWN || kind == S_LANCE) && !left) ||
           (kind == S_KNIGHT && left < 2);
}

static void royal_apply(TablePosition *p, TableGame game, TableMove move)
{
    int side = p->side, taken = p->cells[move.to], piece = move.piece;
    if (move.from == TABLE_DROP) {
        --p->hands[side > 0][piece];
    } else {
        p->cells[move.from] = 0;
        if (piece == 1) p->king[side > 0] = move.to;
        if (game == SHOGI && taken) ++p->hands[side > 0][demote(abs(taken))];
    }
    bool advancing_soldier = game == XIANGQI && piece == X_PAWN && move.from / 9 != move.to / 9;
    p->quiet = taken || advancing_soldier ? 0 : p->quiet + 1;
    p->cells[move.to] = side * (move.promote ? move.promote : piece);
    p->side = -side;
}

static unsigned royal_moves(const TablePosition *p, TableGame game, TableMove *out,
                             unsigned limit, bool drops)
{
    unsigned count = 0;
    int side = p->side, squares = table_height(game) * 9;
    for (int from = 0; from < squares; ++from) {
        int piece = p->cells[from] * side;
        if (piece <= 0) continue;
        bool xiangqi = game == XIANGQI;
        bool rays = xiangqi ? piece == X_ROOK || piece == X_CANNON :
                    piece == S_LANCE || piece == S_BISHOP || piece == S_ROOK ||
                    piece == S_HORSE || piece == S_DRAGON;
        int span = (xiangqi ? piece == X_ELEPHANT || piece == X_HORSE : piece == S_KNIGHT) ? 2 : 1;
        int x = from % 9, y = from / 9;
        int y0 = rays || y < span ? 0 : y - span;
        int y1 = rays || y + span >= squares / 9 ? squares / 9 - 1 : y + span;
        int x0 = rays || x < span ? 0 : x - span;
        int x1 = rays || x + span > 8 ? 8 : x + span;
        int promote = xiangqi ? 0 : promotion(piece);
        for (int row = y0; row <= y1; ++row) {
            /* Rooks and cannons can only move on their rank or file. */
            int first = xiangqi && rays && row != y ? x : x0;
            int last = xiangqi && rays && row != y ? x : x1;
            for (int col = first; col <= last; ++col) {
                int to = row * 9 + col;
                if (p->cells[to] * side > 0 || p->cells[to] == -side ||
                    !reaches(p, game, from, to, side)) continue;
                TableMove move = {from,to,0,piece};
                TablePosition next = *p;
                royal_apply(&next,game,move);
                if (table_in_check(&next,game,side)) continue;
                bool required = promote && dead_rank(piece,to,side);
                if (!required) {
                    out[count++] = move;
                    if (count == limit) return count;
                }
                if (promote && (distance_to_end(from,side) < 3 || distance_to_end(to,side) < 3)) {
                    move.promote = promote;
                    out[count++] = move;
                    if (count == limit) return count;
                }
            }
        }
    }
    if (game != SHOGI || !drops) return count;
    unsigned pawn_files = 0;
    for (int at = 0; at < squares; ++at)
        if (p->cells[at] == side * S_PAWN) pawn_files |= 1u << (at % 9);
    for (int kind = S_PAWN; kind <= S_ROOK; ++kind) {
        if (!p->hands[side > 0][kind]) continue;
        for (int to = 0; to < squares; ++to) {
            if (p->cells[to] || dead_rank(kind,to,side) ||
                (kind == S_PAWN && (pawn_files & (1u << (to % 9))))) continue;
            TableMove move = {TABLE_DROP,to,0,kind};
            TablePosition next = *p;
            royal_apply(&next,game,move);
            if (table_in_check(&next,game,side)) continue;
            if (kind == S_PAWN && next.king[side < 0] == to - 9 * side) {
                /* A contact pawn check can only be answered by a board move. */
                TableMove reply;
                if (!royal_moves(&next,game,&reply,1,false)) continue;
            }
            out[count++] = move;
            if (count == limit) return count;
        }
    }
    return count;
}

bool table_royal_has_move(const TablePosition *p, TableGame game)
{
    TableMove move;
    return royal_moves(p, game, &move, 1, true) != 0;
}

static void reversi_discs(const TablePosition *p, uint64_t discs[2])
{
    discs[0] = discs[1] = 0;
    for (unsigned at = 0; at < 64; ++at)
        if (p->cells[at]) discs[p->cells[at] > 0] |= UINT64_C(1) << at;
}

static uint64_t reversi_targets(uint64_t own, uint64_t foe)
{
    uint64_t result = 0;
    /* Mask the edge files on rays that also change column. */
    const uint64_t edges = UINT64_C(0x7e7e7e7e7e7e7e7e);
    static const unsigned shifts[] = {1, 7, 8, 9};
    for (unsigned i = 0; i < sizeof(shifts) / sizeof(shifts[0]); ++i) {
        unsigned shift = shifts[i];
        uint64_t across = shift == 8 ? foe : foe & edges;
        uint64_t forward = across & (own << shift);
        uint64_t backward = across & (own >> shift);
        for (unsigned step = 0; step < 5; ++step) {
            forward |= across & (forward << shift);
            backward |= across & (backward >> shift);
        }
        result |= (forward << shift) | (backward >> shift);
    }
    return result & ~(own | foe);
}

void table_reversi_mobility(const TablePosition *p, uint64_t moves[2])
{
    uint64_t discs[2];
    reversi_discs(p, discs);
    moves[0] = reversi_targets(discs[0], discs[1]);
    moves[1] = reversi_targets(discs[1], discs[0]);
}

unsigned table_reversi_flips(const TablePosition *p, int to, uint8_t flips[64])
{
    if ((unsigned)to >= 64 || p->cells[to]) return 0;
    unsigned count = 0;
    const int w = 8, side = p->side;
    for (int i = 0; i < 8; ++i) {
        int dx = directions[i][0], dy = directions[i][1];
        int x = to % w + dx, y = to / w + dy, run = 0;
        while (inside(x,y,w,w) && p->cells[y * w + x] == -side) {
            ++run;
            x += dx;
            y += dy;
        }
        if (run && inside(x,y,w,w) && p->cells[y * w + x] == side) {
            for (int j = run; j > 0; --j)
                if (flips) flips[count + run - j] = (y - j * dy) * w + x - j * dx;
            count += (unsigned)run;
        }
    }
    return count;
}

unsigned table_go_group(const TablePosition *p, int at, uint8_t members[TABLE_MAX], unsigned *liberties)
{
    bool seen[TABLE_MAX] = {false};
    int color = p->cells[at];
    unsigned count = 1;
    *liberties = 0;
    members[0] = at;
    seen[at] = true;
    for (unsigned i = 0; i < count; ++i) {
        int cell = members[i];
        for (int d = 0; d < 4; ++d) {
            int x = cell % 9 + orthogonal[d][0], y = cell / 9 + orthogonal[d][1];
            int neighbor = y * 9 + x;
            if (!inside(x,y,9,9) || seen[neighbor]) continue;
            seen[neighbor] = true;
            if (p->cells[neighbor] == color) members[count++] = neighbor;
            else if (!p->cells[neighbor]) ++*liberties;
        }
    }
    return count;
}

static bool go_apply(TablePosition *p, int to)
{
    if ((unsigned)to >= 81 || p->cells[to]) return false;
    int side = p->side;
    p->cells[to] = side;
    p->hash ^= stone_key(to,side);
    int foes[4];
    unsigned foe_count = 0;
    bool has_liberty = false;
    for (int i = 0; i < 4; ++i) {
        int x = to % 9 + orthogonal[i][0], y = to / 9 + orthogonal[i][1];
        if (!inside(x,y,9,9)) continue;
        int neighbor = y * 9 + x;
        if (!p->cells[neighbor]) has_liberty = true;
        else if (p->cells[neighbor] == -side) foes[foe_count++] = neighbor;
    }
    for (unsigned i = 0; i < foe_count; ++i) {
        if (foes[i] < 0) continue;
        uint8_t members[TABLE_MAX];
        unsigned liberties, count = table_go_group(p,foes[i],members,&liberties);
        for (unsigned n = 0; n < count; ++n) {
            int member = members[n];
            for (unsigned j = i + 1; j < foe_count; ++j)
                if (foes[j] == member) foes[j] = -1;
            if (!liberties) {
                p->cells[member] = 0;
                p->hash ^= stone_key(member,-side);
            }
        }
        has_liberty |= !liberties;
    }
    if (has_liberty) return true;
    uint8_t group[TABLE_MAX];
    unsigned liberties;
    table_go_group(p,to,group,&liberties);
    return liberties != 0;
}

static unsigned go_history_slot(const GoHistory *history, uint64_t key)
{
    unsigned slot = ((uint32_t)key ^ (uint32_t)(key >> 32)) & (GO_HISTORY_SLOTS - 1);
    while (history->keys[slot] && history->keys[slot] != key)
        slot = (slot + 1) & (GO_HISTORY_SLOTS - 1);
    return slot;
}

void table_go_history_add(GoHistory *history, uint64_t key)
{
    if (!key) history->empty_board_seen = true;
    else history->keys[go_history_slot(history, key)] = key;
}

bool table_go_history_contains(const GoHistory *history, uint64_t key)
{
    if (!history) return false;
    return !key ? history->empty_board_seen : history->keys[go_history_slot(history, key)] == key;
}

unsigned table_go_moves(const TablePosition *p, const GoHistory *history,
                        TableMove out[TABLE_MOVES])
{
    if (p->passes >= 2) return 0;
    unsigned moves = 0;
    for (int at = 0; at < 81; ++at) {
        if (p->cells[at]) continue;
        TablePosition next = *p;
        if (go_apply(&next, at) && !table_go_history_contains(history, next.hash))
            out[moves++] = (TableMove){TABLE_PLACE,at,0,0};
    }
    out[moves++] = (TableMove){TABLE_PASS,TABLE_PASS,0,0};
    return moves;
}

unsigned table_moves(const TablePosition *p, TableGame game, TableMove out[TABLE_MOVES])
{
    if (game == XIANGQI || game == SHOGI) return royal_moves(p,game,out,TABLE_MOVES,true);
    if (game == GO) return table_go_moves(p, NULL, out);
    if (p->passes >= 2) return 0;
    unsigned count = 0;
    uint64_t discs[2];
    reversi_discs(p, discs);
    unsigned side = p->side > 0;
    uint64_t targets = reversi_targets(discs[side], discs[side ^ 1]);
    while (targets) {
        int at = __builtin_ctzll(targets);
        out[count++] = (TableMove){TABLE_PLACE,at,0,0};
        targets &= targets - 1;
    }
    if (!count) out[count++] = (TableMove){TABLE_PASS,TABLE_PASS,0,0};
    return count;
}

bool table_apply(TablePosition *p, TableGame game, TableMove move)
{
    if (game == XIANGQI || game == SHOGI) royal_apply(p,game,move);
    else if (move.to == TABLE_PASS) {
        ++p->passes;
        p->side = -p->side;
    } else if (game == REVERSI) {
        uint8_t flips[64];
        unsigned count = table_reversi_flips(p,move.to,flips);
        if (!count) return false;
        for (unsigned i = 0; i < count; ++i) p->cells[flips[i]] = p->side;
        p->cells[move.to] = p->side;
        p->passes = 0;
        p->side = -p->side;
    } else {
        TablePosition next = *p;
        if (!go_apply(&next,move.to)) return false;
        next.passes = 0;
        next.side = -p->side;
        *p = next;
    }
    return true;
}

uint64_t table_key(const TablePosition *p, TableGame game)
{
    if (game == GO) return p->hash;
    uint64_t hash = UINT64_C(14695981039346656037);
    int size = table_width(game) * table_height(game);
    for (int i = 0; i < size; ++i) hash = (hash ^ (unsigned)(p->cells[i] + 16)) * UINT64_C(1099511628211);
    if (game == SHOGI) {
        for (unsigned s = 0; s < 2; ++s)
            for (int kind = S_PAWN; kind <= S_ROOK; ++kind)
                hash = (hash ^ p->hands[s][kind]) * UINT64_C(1099511628211);
    }
    return (hash ^ (unsigned)(p->side > 0)) * UINT64_C(1099511628211) ^ p->passes;
}

void table_go_score(const TablePosition *p, const bool *dead, int half_points[2])
{
    bool seen[81] = {false};
    half_points[0] = TABLE_KOMI_HALF;
    half_points[1] = 0;
    for (int at = 0; at < 81; ++at) {
        if (seen[at]) continue;
        if (p->cells[at] && (!dead || !dead[at])) {
            half_points[p->cells[at] > 0] += 2;
            continue;
        }
        uint8_t region[81] = {at};
        unsigned count = 1, colors = 0;
        seen[at] = true;
        for (unsigned i = 0; i < count; ++i) {
            int cell = region[i];
            for (int d = 0; d < 4; ++d) {
                int x = cell % 9 + orthogonal[d][0], y = cell / 9 + orthogonal[d][1];
                int neighbor = y * 9 + x;
                if (!inside(x,y,9,9) || seen[neighbor]) continue;
                int piece = p->cells[neighbor];
                if (piece && (!dead || !dead[neighbor])) {
                    colors |= piece > 0 ? 2u : 1u;
                } else {
                    seen[neighbor] = true;
                    region[count++] = neighbor;
                }
            }
        }
        if (colors == 1 || colors == 2) half_points[colors == 2] += count * 2;
    }
}

int table_royal_material(TableGame game, int piece)
{
    static const int x[] = {0,0,120,120,310,650,335,80};
    static const int s[] = {0,0,100,280,330,440,490,760,935,510,515,530,540,1110,1260};
    return game == XIANGQI ? x[abs(piece)] : s[abs(piece)];
}
