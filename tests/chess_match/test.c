#include "chess_match.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_clock(void)
{
    ChessClock clock;
    chess_clock_start(&clock, (ChessControl){1, 2});
    assert(chess_clock_seconds(&clock, BOARD_LIGHT) == 60);
    assert(!chess_clock_tick(&clock, BOARD_LIGHT, 1830000));
    assert(chess_clock_seconds(&clock, BOARD_LIGHT) == 59);
    assert(chess_clock_seconds(&clock, BOARD_DARK) == 60);
    chess_clock_moved(&clock, BOARD_LIGHT);
    assert(chess_clock_seconds(&clock, BOARD_LIGHT) == 61);
    assert(!chess_clock_tick(&clock, BOARD_DARK, 59999999));
    assert(chess_clock_seconds(&clock, BOARD_DARK) == 1);
    assert(chess_clock_tick(&clock, BOARD_DARK, 1));
    chess_clock_moved(&clock, BOARD_DARK);
    assert(chess_clock_seconds(&clock, BOARD_DARK) == 0);
    assert(clock.timeout);
    chess_clock_start(&clock, (ChessControl){0, 2});
    chess_clock_moved(&clock, BOARD_LIGHT);
    assert(!chess_clock_tick(&clock, BOARD_LIGHT, 60000000));
    assert(chess_clock_seconds(&clock, BOARD_LIGHT) == 0);
    assert(chess_control_adjust((ChessControl){60, 30}, false, 1).minutes == 0);
    assert(chess_control_adjust((ChessControl){0, 0}, true, -1).increment == 30);
    ChessControl preset = chess_preset_adjust((ChessControl){10, 0}, 1);
    assert(preset.minutes == 10 && preset.increment == 5);
    assert(!strcmp(chess_preset_name(preset), "Rapid 10+5"));
    assert(!strcmp(chess_preset_name((ChessControl){10, 2}), "Custom"));
    assert(chess_preset_adjust((ChessControl){10, 2}, -1).minutes == 30);
    assert(chess_preset_adjust((ChessControl){30, 0}, 1).minutes == 0);
    ChessControl cycle = {0, 0};
    for (unsigned i = 0; i < 9; ++i) {
        ChessControl next = chess_preset_adjust(cycle, 1);
        ChessControl prev = chess_preset_adjust(next, -1);
        assert(prev.minutes == cycle.minutes && prev.increment == cycle.increment);
        chess_clock_start(&clock, next);
        assert(clock.control.minutes == next.minutes && clock.control.increment == next.increment);
        assert(chess_clock_seconds(&clock, BOARD_LIGHT) == next.minutes * 60u &&
               chess_clock_seconds(&clock, BOARD_DARK) == next.minutes * 60u);
        assert((i == 8) == (next.minutes == 0));
        cycle = next;
    }
}

static void test_review(void)
{
    static ChessHistory history;
    BoardPosition position;
    board_start(&position, BOARD_CHESS);
    chess_history_start(&history, &position, 0);
    BoardMove first = {52, 36, EMPTY, 0}; /* e2-e4 */
    board_play(&position, BOARD_CHESS, first);
    chess_history_add(&history, &position, first);
    BoardMove second = {12, 28, EMPTY, 0}; /* e7-e5 */
    board_play(&position, BOARD_CHESS, second);
    chess_history_add(&history, &position, second);
    BoardPosition live = position;
    assert(chess_history_at(&history, 0)->squares[52] == PAWN);
    assert(chess_history_at(&history, 0)->from == -1);
    assert(chess_history_at(&history, 1)->from == 52);
    assert(chess_history_at(&history, 1)->squares[36] == PAWN);
    assert(chess_history_at(&history, 1)->squares[28] == EMPTY);
    assert(chess_history_at(&history, 2)->squares[28] == -PAWN);
    assert(memcmp(&position, &live, sizeof(position)) == 0);
    for (unsigned i = 0; i < CHESS_REVIEW_CAP; ++i)
        chess_history_add(&history, &position, second);
    assert(history.last - history.first + 1 == CHESS_REVIEW_CAP);
    assert(chess_history_at(&history, 0) == NULL);
    assert(chess_history_at(&history, history.first));
}

static void test_timeout_material(void)
{
    BoardPosition position = {.squares = {KING, -KING}};
    position.squares[2] = -ROOK;
    assert(!chess_can_win_on_time(&position, BOARD_LIGHT));
    assert(chess_can_win_on_time(&position, BOARD_DARK));
    position.squares[2] = BISHOP;
    assert(!chess_can_win_on_time(&position, BOARD_LIGHT));
}

int main(void)
{
    test_clock();
    test_review();
    test_timeout_material();
    puts("Chess clock and history checks passed");
}
