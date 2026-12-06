#ifndef BOARD_RULES_H
#define BOARD_RULES_H

#include <stdbool.h>
#include <stdint.h>

enum { BOARD_SQUARES = 64, BOARD_MOVE_MAX = 256 };
enum { BOARD_LIGHT = 1, BOARD_DARK = -1 };
typedef enum { BOARD_CHESS, BOARD_CHECKERS } BoardMode;
typedef enum { EMPTY, PAWN, KNIGHT, BISHOP, ROOK, QUEEN, KING, MAN, CROWN } Piece;
enum { MOVE_PASSANT = 1, MOVE_CASTLE = 2, MOVE_JUMP = 4 };

typedef struct {
    uint8_t from, to, promote, flags;
} BoardMove;

typedef struct {
    int8_t squares[BOARD_SQUARES];
    int8_t side, passant, chain;
    uint8_t castles;
    unsigned quiet;
} BoardPosition;

void board_start(BoardPosition *position, BoardMode mode);
unsigned board_moves(const BoardPosition *position, BoardMode mode, BoardMove *moves);
unsigned board_tactical_moves(const BoardPosition *position, BoardMove *moves);
bool board_has_move(const BoardPosition *position, BoardMode mode);
void board_play(BoardPosition *position, BoardMode mode, BoardMove move);
bool board_in_check(const BoardPosition *position, int side);
bool board_draw_material(const BoardPosition *position);
uint64_t board_position_key(const BoardPosition *position);

#endif
