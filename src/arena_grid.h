#ifndef ARENA_GRID_H
#define ARENA_GRID_H

#include <stdint.h>
#include <string.h>

enum { GRID_SIDE = 48, GRID_CELL = 128 };
typedef struct { int16_t next, prev, bucket; } GridLink;
typedef struct {
    int16_t heads[GRID_SIDE * GRID_SIDE];
    GridLink *links;
    int origin;
} ArenaGrid;

static inline void grid_reset(ArenaGrid *grid, GridLink *links, unsigned count, int origin)
{
    memset(grid->heads, -1, sizeof(grid->heads));
    memset(links, -1, count * sizeof(*links));
    grid->links = links;
    grid->origin = origin;
}

static inline int grid_axis(const ArenaGrid *grid, float world)
{
    int cell = ((int)world - grid->origin) / GRID_CELL;
    return cell < 0 ? 0 : cell >= GRID_SIDE ? GRID_SIDE - 1 : cell;
}

static inline void grid_place(ArenaGrid *grid, unsigned id, float x, float y)
{
    GridLink *link = &grid->links[id];
    int bucket = grid_axis(grid, y) * GRID_SIDE + grid_axis(grid, x);
    if (link->bucket == bucket) return;
    if (link->bucket >= 0) {
        if (link->prev >= 0) grid->links[link->prev].next = link->next;
        else grid->heads[link->bucket] = link->next;
        if (link->next >= 0) grid->links[link->next].prev = link->prev;
    }
    link->bucket = (int16_t)bucket;
    link->prev = -1;
    link->next = grid->heads[bucket];
    if (link->next >= 0) grid->links[link->next].prev = (int16_t)id;
    grid->heads[bucket] = (int16_t)id;
}

typedef struct {
    const ArenaGrid *grid;
    int row, last_row, first_col, col, last_col, next;
} GridQuery;

static inline GridQuery grid_query(const ArenaGrid *grid, float x, float y, float rx, float ry)
{
    int first = grid_axis(grid, x - rx);
    return (GridQuery){grid, grid_axis(grid, y - ry), grid_axis(grid, y + ry),
                       first, first, grid_axis(grid, x + rx), -1};
}

static inline int grid_next(GridQuery *query)
{
    while (query->next < 0) {
        if (query->row > query->last_row) return -1;
        query->next = query->grid->heads[query->row * GRID_SIDE + query->col];
        if (++query->col > query->last_col) {
            query->col = query->first_col;
            ++query->row;
        }
    }
    int id = query->next;
    query->next = query->grid->links[id].next;
    return id;
}

#endif
