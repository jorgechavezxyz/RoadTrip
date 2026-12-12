#include "chess_match.h"
#include <string.h>

static const uint8_t minutes[] = {0, 1, 2, 3, 5, 10, 15, 30, 60};
static const uint8_t increments[] = {0, 1, 2, 3, 5, 10, 15, 30};

static const struct { ChessControl control; const char *name; } presets[] = {
    {{0, 0}, "Untimed"},
    {{1, 0}, "Bullet 1+0"},
    {{2, 1}, "Bullet 2+1"},
    {{3, 2}, "Blitz 3+2"},
    {{5, 0}, "Blitz 5+0"},
    {{10, 0}, "Rapid 10+0"},
    {{10, 5}, "Rapid 10+5"},
    {{15, 10}, "Rapid 15+10"},
    {{30, 0}, "Classical 30+0"},
};
enum { PRESET_COUNT = sizeof(presets) / sizeof(presets[0]) };

static int preset_index(ChessControl control)
{
    if (!control.minutes) return 0;
    for (int i = 1; i < PRESET_COUNT; ++i)
        if (presets[i].control.minutes == control.minutes &&
            presets[i].control.increment == control.increment) return i;
    return -1;
}

const char *chess_preset_name(ChessControl control)
{
    int index = preset_index(control);
    return index >= 0 ? presets[index].name : "Custom";
}

ChessControl chess_preset_adjust(ChessControl control, int direction)
{
    int index = preset_index(control);
    if (!direction) return control;
    if (index < 0) index = direction > 0 ? PRESET_COUNT - 1 : 0;
    return presets[(index + (direction > 0 ? 1 : -1) + PRESET_COUNT) % PRESET_COUNT].control;
}

static unsigned choice(const uint8_t *values, unsigned count, uint8_t value)
{
    for (unsigned i = 0; i < count; ++i)
        if (values[i] == value) return i;
    return 0;
}

ChessControl chess_control_valid(ChessControl control)
{
    control.minutes = minutes[choice(minutes, sizeof(minutes), control.minutes)];
    control.increment = increments[choice(increments, sizeof(increments), control.increment)];
    return control;
}

ChessControl chess_control_adjust(ChessControl control, bool increment, int direction)
{
    const uint8_t *values = increment ? increments : minutes;
    int count = increment ? sizeof(increments) : sizeof(minutes);
    uint8_t *value = increment ? &control.increment : &control.minutes;
    int at = (int)choice(values, count, *value);
    *value = values[(at + direction + count) % count];
    return control;
}

void chess_clock_start(ChessClock *clock, ChessControl control)
{
    *clock = (ChessClock){.control = chess_control_valid(control)};
    clock->remaining[0] = clock->remaining[1] = (uint64_t)clock->control.minutes * 60000000u;
}

bool chess_clock_tick(ChessClock *clock, int side, uint32_t elapsed)
{
    if (!clock->control.minutes || clock->timeout) return false;
    uint64_t *time = &clock->remaining[side == BOARD_DARK];
    if (elapsed >= *time) {
        *time = 0;
        clock->timeout = true;
        return true;
    }
    *time -= elapsed;
    return false;
}

void chess_clock_moved(ChessClock *clock, int side)
{
    if (clock->control.minutes && !clock->timeout)
        clock->remaining[side == BOARD_DARK] += (uint64_t)clock->control.increment * 1000000u;
}

unsigned chess_clock_seconds(const ChessClock *clock, int side)
{
    return (unsigned)((clock->remaining[side == BOARD_DARK] + 999999u) / 1000000u);
}

bool chess_can_win_on_time(const BoardPosition *position, int side)
{
    unsigned own = 0, other = 0;
    for (unsigned i = 0; i < BOARD_SQUARES; ++i) {
        int piece = position->squares[i] * side;
        if (piece == EMPTY || piece == KING || piece == -KING) continue;
        if (piece > 0) ++own;
        else ++other;
        if (piece == PAWN || piece == ROOK || piece == QUEEN) return true;
    }
    if (!own || board_draw_material(position)) return false;
    return own > 1 || other > 0;
}

static void snapshot(ChessHistory *history, const BoardPosition *position, int from, int to)
{
    ChessSnapshot *next = &history->positions[history->last % CHESS_REVIEW_CAP];
    memcpy(next->squares, position->squares, sizeof(next->squares));
    next->from = (int8_t)from;
    next->to = (int8_t)to;
}

void chess_history_start(ChessHistory *history, const BoardPosition *position, unsigned ply)
{
    memset(history, 0, sizeof(*history));
    history->first = history->last = ply;
    history->ready = true;
    snapshot(history, position, -1, -1);
}

void chess_history_add(ChessHistory *history, const BoardPosition *position, BoardMove move)
{
    if (++history->last - history->first >= CHESS_REVIEW_CAP) ++history->first;
    snapshot(history, position, move.from, move.to);
}

const ChessSnapshot *chess_history_at(const ChessHistory *history, unsigned ply)
{
    if (!history->ready || ply < history->first || ply > history->last) return NULL;
    return &history->positions[ply % CHESS_REVIEW_CAP];
}
