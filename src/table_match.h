#ifndef TABLE_MATCH_H
#define TABLE_MATCH_H

#include "arcade.h"
#include "table_rules.h"

enum { TABLE_LIVE, TABLE_WIN, TABLE_LOSS, TABLE_DRAW };
enum { TABLE_MARK_MOVE = 1, TABLE_MARK_TAKE = 2 };
typedef struct {
    TablePosition position;
    TableMove last;
    TableGame game;
    unsigned level, result;
    int cursor, selected, drop;
    bool have_last, review, promotion;
    bool dead[TABLE_MAX], last_affected[TABLE_MAX];
    uint8_t hints[TABLE_MAX];
    char detail[40];
} TableView;

extern const char *const table_names[TABLE_COUNT];
const char *table_piece_name(TableGame game, int piece);
const char *table_piece_symbol(TableGame game, int piece);
const TableView *table_view(void);
void table_match_start(TableGame game, unsigned level, uint32_t seed, bool two_players);
void table_reveal_turn(void);
bool table_match_step(Input input, unsigned direction);
void table_draw_panel(MenuAction focus);
#ifdef __3DS__
/* Put the cursor on a cell (a tap on the 3DS's lower screen). */
void table_match_set_cursor(int at);
#endif
/* Save states: this match's state, saved after board.c's own (see SaveHooks). */
enum { TABLE_MATCH_SAVE_REGIONS = 14 };
extern const SaveRegion table_match_save_regions[TABLE_MATCH_SAVE_REGIONS];
/* After a load: the bot starts its search again, and the music. */
void table_match_after_load(void);

#endif
