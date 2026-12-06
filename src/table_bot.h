#ifndef TABLE_BOT_H
#define TABLE_BOT_H

#include "table_rules.h"

void table_bot_start(const TablePosition *p, TableGame game, const TableMove *legal, unsigned count,
                     const TableRecord *history, unsigned history_count, unsigned level, uint32_t seed,
                     const GoHistory *go_history);
bool table_bot_work(void);
TableMove table_bot_move(void);

#endif
