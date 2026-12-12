#ifndef ROADTRIP_GEM_RULES_H
#define ROADTRIP_GEM_RULES_H
#include <stdbool.h>
#include <stdint.h>

enum { GEM_SIDE = 8, GEM_CELLS = GEM_SIDE * GEM_SIDE, GEM_COLORS = 6 };
enum { GEM_PLAIN, GEM_ROW, GEM_COLUMN, GEM_NOVA };
typedef struct { uint8_t color, power; } Gem;
typedef struct { Gem cells[GEM_CELLS]; uint32_t seed; } GemBoard;
typedef enum { GEM_DOWN, GEM_LEFT, GEM_UP, GEM_RIGHT } GemGravity;
typedef struct {
    uint64_t clear;
    uint8_t power[GEM_CELLS];
    unsigned count;
} GemMatches;

bool gem_adjacent(int a, int b);
void gem_swap(GemBoard *board, int a, int b);
void gem_generate(GemBoard *board);
GemMatches gem_matches(const GemBoard *board, int preferred, int other);
/* Search a settled board with no existing matches. */
bool gem_hint(GemBoard *board, int *a, int *b);
/* Offsets in board cells, measured along the gravity axis from the final cell. */
void gem_collapse(GemBoard *board, const GemMatches *matches, GemGravity gravity, uint8_t distance[GEM_CELLS]);
#endif
