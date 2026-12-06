#ifndef TABLE_RULES_H
#define TABLE_RULES_H

#include <stdbool.h>
#include <stdint.h>

enum { TABLE_MAX = 90, TABLE_MOVES = 640, TABLE_HISTORY = 768, GO_HISTORY_SLOTS = 2048,
       TABLE_PASS = 255, TABLE_DROP = 254, TABLE_PLACE = 253, TABLE_KOMI_HALF = 15 };
typedef enum { XIANGQI, GO, SHOGI, REVERSI, TABLE_COUNT } TableGame;
enum { X_KING = 1, X_ADVISOR, X_ELEPHANT, X_HORSE, X_ROOK, X_CANNON, X_PAWN };
enum { S_KING = 1, S_PAWN, S_LANCE, S_KNIGHT, S_SILVER, S_GOLD, S_BISHOP, S_ROOK,
       S_TOKIN, S_PRO_LANCE, S_PRO_KNIGHT, S_PRO_SILVER, S_HORSE, S_DRAGON };

typedef struct { uint8_t from, to, promote, piece; } TableMove;
typedef struct {
    int8_t cells[TABLE_MAX], side, king[2];
    uint8_t hands[2][9], passes;
    uint16_t quiet;
    uint64_t hash;
} TablePosition;

typedef struct {
    uint64_t key;
    int8_t mover;
    bool check;
} TableRecord;

/* At most TABLE_HISTORY keys are inserted, so probing always finds a free slot. */
typedef struct {
    uint64_t keys[GO_HISTORY_SLOTS];
    bool empty_board_seen;
} GoHistory;

void table_go_history_add(GoHistory *history, uint64_t key);
bool table_go_history_contains(const GoHistory *history, uint64_t key);
int table_width(TableGame game);
int table_height(TableGame game);
void table_start(TablePosition *p, TableGame game);
unsigned table_moves(const TablePosition *p, TableGame game, TableMove out[TABLE_MOVES]);
unsigned table_go_moves(const TablePosition *p, const GoHistory *history,
                        TableMove out[TABLE_MOVES]);
bool table_royal_has_move(const TablePosition *p, TableGame game);
bool table_apply(TablePosition *p, TableGame game, TableMove move);
bool table_in_check(const TablePosition *p, TableGame game, int side);
uint64_t table_key(const TablePosition *p, TableGame game);
void table_go_score(const TablePosition *p, const bool *dead, int half_points[2]);
unsigned table_go_group(const TablePosition *p, int at, uint8_t members[TABLE_MAX], unsigned *liberties);
void table_reversi_mobility(const TablePosition *p, uint64_t moves[2]);
unsigned table_reversi_flips(const TablePosition *p, int to, uint8_t flips[64]);
int table_royal_material(TableGame game, int piece);
bool table_equal_move(TableMove a, TableMove b);

#endif
