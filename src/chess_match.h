#ifndef CHESS_MATCH_H
#define CHESS_MATCH_H

#include "board_rules.h"

enum { CHESS_REVIEW_CAP = 513 };

typedef struct { uint8_t minutes, increment; } ChessControl;

typedef struct {
    int8_t squares[BOARD_SQUARES];
    int8_t from, to;
} ChessSnapshot;

typedef struct {
    uint64_t remaining[2]; /* microseconds, white then black */
    ChessControl control;
    bool timeout;
} ChessClock;

typedef struct {
    ChessSnapshot positions[CHESS_REVIEW_CAP];
    uint32_t first, last;
    bool ready;
} ChessHistory;

const char *chess_preset_name(ChessControl control);
ChessControl chess_preset_adjust(ChessControl control, int direction);
ChessControl chess_control_valid(ChessControl control);
ChessControl chess_control_adjust(ChessControl control, bool increment, int direction);
void chess_clock_start(ChessClock *clock, ChessControl control);
bool chess_clock_tick(ChessClock *clock, int side, uint32_t elapsed);
void chess_clock_moved(ChessClock *clock, int side);
unsigned chess_clock_seconds(const ChessClock *clock, int side);
bool chess_can_win_on_time(const BoardPosition *position, int side);
void chess_history_start(ChessHistory *history, const BoardPosition *position, unsigned ply);
void chess_history_add(ChessHistory *history, const BoardPosition *position, BoardMove move);
const ChessSnapshot *chess_history_at(const ChessHistory *history, unsigned ply);

#endif
