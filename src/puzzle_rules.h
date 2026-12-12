#ifndef ROADTRIP_PUZZLE_RULES_H
#define ROADTRIP_PUZZLE_RULES_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { PUZZLE_FLOW, PUZZLE_MAHJONG, PUZZLE_WAREHOUSE, PUZZLE_COUNT } PuzzleKind;

enum {
    PUZZLE_BUILT_INS = 3, PUZZLE_RANDOM = PUZZLE_BUILT_INS,
    PIPE_SIDE_MAX = 7, PIPE_CELLS = PIPE_SIDE_MAX * PIPE_SIDE_MAX, PIPE_PAIRS = 8,
    TILE_W = 8, TILE_H = 4, TILE_LAYER = TILE_W * TILE_H, TILE_CELLS = 2 * TILE_LAYER,
    WAREHOUSE_W = 9, WAREHOUSE_H = 7, WAREHOUSE_CELLS = WAREHOUSE_W * WAREHOUSE_H,
    BOX_MAX = 3
};

typedef struct {
    uint8_t side, pairs;
    uint8_t ends[PIPE_PAIRS][2];
    uint8_t length[PIPE_PAIRS], path[PIPE_PAIRS][PIPE_CELLS];
} PipeBoard;

typedef struct { uint8_t face[TILE_CELLS]; } TileBoard;

typedef enum { WAREHOUSE_FLOOR, WAREHOUSE_WALL, WAREHOUSE_TARGET } WarehouseFloor;
typedef struct {
    uint8_t terrain[WAREHOUSE_CELLS];
    uint8_t player, count, box[BOX_MAX];
} WarehouseBoard;

typedef union {
    PipeBoard pipe;
    TileBoard tile;
    WarehouseBoard warehouse;
} PuzzleBoard;

void puzzle_build(PuzzleBoard *board, PuzzleKind kind, unsigned level, uint32_t seed);
int puzzle_neighbor(int cell, int width, int height, int dx, int dy);
bool puzzle_solved(const PuzzleBoard *board, PuzzleKind kind);
/* Supply a separate answer board to retain a complete solution for hints. */
void pipe_make(PipeBoard *board, PipeBoard *answer, unsigned level, unsigned size, uint32_t seed);
int pipe_owner(const PipeBoard *board, int cell, int *position);
bool pipe_begin(PipeBoard *board, int cell, int *pair);
bool pipe_extend(PipeBoard *board, int pair, int cell);
bool pipe_connected(const PipeBoard *board, unsigned pair);
bool tile_free(const TileBoard *board, int cell);
bool tile_match(TileBoard *board, int first, int second);
bool tile_hint(const TileBoard *board, int *first, int *second);
bool tile_shuffle(TileBoard *board, uint32_t seed);
void tile_drop(TileBoard *board);
void tile_build_shape(TileBoard *board, const uint8_t rows[TILE_H * 2], uint32_t seed, bool gravity);
bool warehouse_move(WarehouseBoard *board, int dx, int dy);
unsigned warehouse_tap(WarehouseBoard *board, int cell);
unsigned warehouse_tap_route(WarehouseBoard *board, int cell, uint8_t route[WAREHOUSE_CELLS]);
/* Non-goal squares from which no crate can reach any goal, even with the other crates removed. */
void warehouse_dead_squares(const WarehouseBoard *board, bool dead[WAREHOUSE_CELLS]);
unsigned warehouse_stuck(const WarehouseBoard *board, const bool dead[WAREHOUSE_CELLS]);
/* Returns a push count for a known solution or a conservative preset bound. */
unsigned warehouse_make(WarehouseBoard *board, unsigned level, uint32_t seed, unsigned boxes, unsigned scramble);
int warehouse_box(const WarehouseBoard *board, int cell);

#endif
