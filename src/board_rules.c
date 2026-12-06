#include "board_rules.h"
#include <stdlib.h>

static const int diagonal[4][2] = {{-1,-1}, {1,-1}, {-1,1}, {1,1}};
static const int straight[4][2] = {{0,-1}, {0,1}, {-1,0}, {1,0}};
static const int knights[8][2] = {{-1,-2}, {1,-2}, {-2,-1}, {2,-1},
                                 {-2,1}, {2,1}, {-1,2}, {1,2}};

static bool inside(int x, int y)
{
    return (unsigned)x < 8 && (unsigned)y < 8;
}

static unsigned castle_right(int side, bool kingside)
{
    return 1u << ((side == BOARD_LIGHT ? 0 : 2) + kingside);
}

void board_start(BoardPosition *p, BoardMode mode)
{
    *p = (BoardPosition){.side = BOARD_LIGHT, .passant = -1, .chain = -1};
    if (mode == BOARD_CHESS) {
        static const Piece row[8] = {ROOK, KNIGHT, BISHOP, QUEEN, KING, BISHOP, KNIGHT, ROOK};
        for (int x = 0; x < 8; ++x) {
            p->squares[x] = -row[x];
            p->squares[8 + x] = -PAWN;
            p->squares[48 + x] = PAWN;
            p->squares[56 + x] = row[x];
        }
        p->castles = 15;
    } else {
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                if ((x + y) & 1) p->squares[y * 8 + x] = y < 3 ? -MAN : y >= 5 ? MAN : EMPTY;
    }
}

static bool attacked(const BoardPosition *p, int square, int by)
{
    int x = square % 8, y = square / 8;
    for (int dx = -1; dx <= 1; dx += 2)
        if (inside(x + dx, y + by) && p->squares[square + by * 8 + dx] == by * PAWN)
            return true;
    for (int i = 0; i < 8; ++i) {
        int nx = x + knights[i][0], ny = y + knights[i][1];
        if (inside(nx, ny) && p->squares[ny * 8 + nx] == by * KNIGHT) return true;
    }
    for (int i = 0; i < 8; ++i) {
        const int *dir = i < 4 ? diagonal[i] : straight[i - 4];
        int nx = x + dir[0], ny = y + dir[1], distance = 1;
        for (; inside(nx, ny); nx += dir[0], ny += dir[1], ++distance) {
            int piece = p->squares[ny * 8 + nx];
            if (!piece) continue;
            int kind = piece * by;
            if (kind == QUEEN || kind == (i < 4 ? BISHOP : ROOK) || (distance == 1 && kind == KING))
                return true;
            break;
        }
    }
    return false;
}

bool board_in_check(const BoardPosition *p, int side)
{
    for (int at = 0; at < BOARD_SQUARES; ++at)
        if (p->squares[at] == side * KING) return attacked(p, at, -side);
    return false;
}

static bool checker_jump(const BoardPosition *p, int from, int dx, int dy)
{
    int x = from % 8, y = from / 8;
    return inside(x + 2 * dx, y + 2 * dy) &&
           p->squares[from + dy * 8 + dx] * p->side < 0 &&
           p->squares[from + 2 * (dy * 8 + dx)] == EMPTY;
}

static bool checker_can_jump(const BoardPosition *p, int from)
{
    bool king = abs(p->squares[from]) == CROWN;
    for (int i = 0; i < 4; ++i) {
        int dx = diagonal[i][0], dy = diagonal[i][1];
        if ((king || dy == -p->side) && checker_jump(p, from, dx, dy)) return true;
    }
    return false;
}

void board_play(BoardPosition *p, BoardMode mode, BoardMove move)
{
    int from = move.from, to = move.to;
    int piece = p->squares[from], taken = p->squares[to], side = p->side;
    p->squares[from] = EMPTY;
    p->squares[to] = move.promote ? side * move.promote : piece;
    p->chain = -1;
    if (mode == BOARD_CHECKERS) {
        if (move.flags & MOVE_JUMP) p->squares[(from + to) / 2] = EMPTY;
        p->quiet = abs(piece) == MAN || (move.flags & MOVE_JUMP) ? 0 : p->quiet + 1;
        if ((move.flags & MOVE_JUMP) && !move.promote && checker_can_jump(p, to)) {
            p->chain = to;
            return;
        }
    } else {
        p->passant = -1;
        if (abs(piece) == PAWN && abs(from - to) == 16) p->passant = (from + to) / 2;
        if (move.flags & MOVE_PASSANT) p->squares[to + 8 * side] = EMPTY;
        if (abs(piece) == KING)
            p->castles &= ~(castle_right(side, false) | castle_right(side, true));
        if (move.flags & MOVE_CASTLE) {
            int corner = (from / 8) * 8 + (to > from ? 7 : 0);
            p->squares[(from + to) / 2] = p->squares[corner];
            p->squares[corner] = EMPTY;
        }
        static const int corners[] = {56, 63, 0, 7};
        for (unsigned i = 0; i < 4; ++i)
            if (from == corners[i] || to == corners[i]) p->castles &= ~(1u << i);
        p->quiet = abs(piece) == PAWN || taken ? 0 : p->quiet + 1;
    }
    p->side = -side;
}

static unsigned checker_moves(const BoardPosition *p, BoardMove *moves, unsigned limit)
{
    unsigned count = 0;
    for (int jump = 1; jump >= 0; --jump) {
        for (int from = 0; from < BOARD_SQUARES; ++from) {
            if (p->squares[from] * p->side <= 0 || (p->chain >= 0 && from != p->chain)) continue;
            bool king = abs(p->squares[from]) == CROWN;
            int x = from % 8, y = from / 8;
            for (int i = 0; i < 4; ++i) {
                int dx = diagonal[i][0], dy = diagonal[i][1];
                if (!king && dy != -p->side) continue;
                int nx = x + (1 + jump) * dx, ny = y + (1 + jump) * dy;
                if (!inside(nx, ny) || p->squares[ny * 8 + nx]) continue;
                if (jump && !checker_jump(p, from, dx, dy)) continue;
                moves[count++] = (BoardMove){from, ny * 8 + nx,
                    !king && ny == (p->side == BOARD_LIGHT ? 0 : 7) ? CROWN : EMPTY,
                    jump ? MOVE_JUMP : 0};
                if (count == limit) return count;
            }
        }
        if (count || p->chain >= 0) break;
    }
    return count;
}

typedef struct {
    const BoardPosition *p;
    BoardMove *moves;
    unsigned count, limit;
    bool tactical;
    int from, king;
} ChessMoves;

static void chess_move(ChessMoves *list, int to, int promote, int flags)
{
    const BoardPosition *p = list->p;
    int kind = p->squares[list->from] * p->side;
    if (list->count == list->limit || p->squares[to] * p->side > 0 ||
        abs(p->squares[to]) == KING || (list->tactical && !p->squares[to] && !promote && !flags)) return;
    BoardMove move = {list->from, to, promote, flags};
    BoardPosition next = *p;
    board_play(&next, BOARD_CHESS, move);
    int king = kind == KING ? to : list->king;
    if (!attacked(&next, king, -p->side))
        list->moves[list->count++] = move;
}

static void pawn_move(ChessMoves *list, int to, int flags)
{
    if (to / 8 == 0 || to / 8 == 7) {
        for (int kind = KNIGHT; kind <= QUEEN; ++kind) chess_move(list, to, kind, flags);
    } else {
        chess_move(list, to, EMPTY, flags);
    }
}

static void king_castles(ChessMoves *list)
{
    const BoardPosition *p = list->p;
    int from = list->from, side = p->side;
    if (from != (side == BOARD_LIGHT ? 60 : 4) || !p->castles || attacked(p, from, -side)) return;
    for (int step = -1; step <= 1; step += 2) {
        if (!(p->castles & castle_right(side, step > 0)) ||
            p->squares[from + (step > 0 ? 3 : -4)] != side * ROOK ||
            p->squares[from + step] || p->squares[from + 2 * step] ||
            (step < 0 && p->squares[from - 3])) continue;
        BoardPosition pass = *p;
        pass.squares[from] = EMPTY;
        pass.squares[from + step] = side * KING;
        if (!attacked(&pass, from + step, -side)) chess_move(list, from + 2 * step, EMPTY, MOVE_CASTLE);
    }
}

static unsigned chess_moves(const BoardPosition *p, BoardMove *moves, unsigned limit, bool tactical)
{
    ChessMoves list = {.p = p, .moves = moves, .limit = limit, .tactical = tactical};
    while (list.king < BOARD_SQUARES && p->squares[list.king] != p->side * KING) ++list.king;
    if (list.king == BOARD_SQUARES) return 0;
    for (int from = 0; from < BOARD_SQUARES && list.count < limit; ++from) {
        int kind = p->squares[from] * p->side;
        if (kind <= 0) continue;
        list.from = from;
        int x = from % 8, y = from / 8;
        if (kind == PAWN) {
            int ny = y - p->side;
            if (!inside(x, ny)) continue;
            int ahead = ny * 8 + x;
            if (!p->squares[ahead]) {
                pawn_move(&list, ahead, 0);
                if (y == (p->side == BOARD_LIGHT ? 6 : 1) && !p->squares[ahead - 8 * p->side])
                    chess_move(&list, ahead - 8 * p->side, EMPTY, 0);
            }
            for (int dx = -1; dx <= 1; dx += 2) {
                if (!inside(x + dx, ny)) continue;
                int to = ahead + dx;
                if (p->squares[to] * p->side < 0) pawn_move(&list, to, 0);
                else if (to == p->passant && p->squares[to + 8 * p->side] == -p->side * PAWN)
                    chess_move(&list, to, EMPTY, MOVE_PASSANT);
            }
        } else if (kind == KNIGHT) {
            for (int i = 0; i < 8; ++i) {
                int nx = x + knights[i][0], ny = y + knights[i][1];
                if (inside(nx, ny)) chess_move(&list, ny * 8 + nx, EMPTY, 0);
            }
        } else {
            for (int i = 0; i < 8; ++i) {
                if ((i < 4 && kind == ROOK) || (i >= 4 && kind == BISHOP)) continue;
                const int *dir = i < 4 ? diagonal[i] : straight[i - 4];
                int nx = x + dir[0], ny = y + dir[1];
                for (; inside(nx, ny); nx += dir[0], ny += dir[1]) {
                    chess_move(&list, ny * 8 + nx, EMPTY, 0);
                    if (p->squares[ny * 8 + nx] || kind == KING) break;
                }
            }
            if (kind == KING && !tactical) king_castles(&list);
        }
    }
    return list.count;
}

unsigned board_moves(const BoardPosition *p, BoardMode mode, BoardMove *moves)
{
    return mode == BOARD_CHESS ? chess_moves(p, moves, BOARD_MOVE_MAX, false)
                               : checker_moves(p, moves, BOARD_MOVE_MAX);
}

unsigned board_tactical_moves(const BoardPosition *p, BoardMove *moves)
{
    return chess_moves(p, moves, BOARD_MOVE_MAX, true);
}

bool board_has_move(const BoardPosition *p, BoardMode mode)
{
    BoardMove move;
    return mode == BOARD_CHESS ? chess_moves(p, &move, 1, false) != 0
                               : checker_moves(p, &move, 1) != 0;
}

bool board_draw_material(const BoardPosition *p)
{
    unsigned minor = 0, bishops = 0, bishop_colors = 0;
    for (int at = 0; at < BOARD_SQUARES; ++at) {
        switch (abs(p->squares[at])) {
        case KING: case EMPTY: break;
        case KNIGHT: ++minor; break;
        case BISHOP: ++minor; ++bishops; bishop_colors |= 1u << ((at / 8 + at % 8) & 1); break;
        default: return false;
        }
    }
    return minor <= 1 || (minor == bishops && bishop_colors != 3);
}

uint64_t board_position_key(const BoardPosition *p)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (int i = 0; i < BOARD_SQUARES; ++i)
        hash = (hash ^ (unsigned)(p->squares[i] + CROWN)) * UINT64_C(1099511628211);
    int passant = -1;
    if (p->passant >= 0) {
        int to = p->passant, from = to + p->side * 8;
        for (int dx = -1; dx <= 1; dx += 2) {
            if (!inside(to % 8 + dx, from / 8) || p->squares[from + dx] != p->side * PAWN) continue;
            BoardPosition next = *p;
            board_play(&next, BOARD_CHESS, (BoardMove){from + dx, to, EMPTY, MOVE_PASSANT});
            if (!board_in_check(&next, p->side)) passant = to;
        }
    }
    return (hash * UINT64_C(1099511628211)) ^
           ((uint64_t)p->castles << 10 | (unsigned)(p->side == BOARD_LIGHT) << 9 |
            (unsigned)(passant + 1) << 1);
}
