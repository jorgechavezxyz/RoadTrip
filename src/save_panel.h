#ifndef SAVE_PANEL_H
#define SAVE_PANEL_H

#include "arcade.h"
#include "savestate.h"

/* The save state panel: three slots shared by every game. From a pause
 * menu it saves the game being played (or loads any slot); from the title
 * screen it loads or deletes. Loading leaves the save in its slot. */
typedef enum { PANEL_STAY, PANEL_CLOSED, PANEL_LOAD } PanelResult;

/* games: every game by TitleGame index, to check each slot can still load.
 * playing: the game to save (TitleGame index), or -1 on the title screen. */
void save_panel_open(const Game *const *games, unsigned game_count, int playing);
bool save_panel_is_open(void);
/* direction: one D-pad press (PSP_CTRL_UP...). On PANEL_LOAD, *slot is the
 * slot to load and *game its TitleGame. */
PanelResult save_panel_step(Input input, unsigned direction, unsigned *slot, unsigned *game);
/* Shown after a load that failed the full check (damaged after all). */
void save_panel_message(const char *text);
void save_panel_draw(void);
/* A box on its own over the title screen: a heading, up to three lines and
 * OK. Used after an update deleted save states the new build can't load. */
void save_panel_notice(const char *heading, const char *const lines[3]);

#endif
