#ifndef SAVESTATE_H
#define SAVESTATE_H

#include "arcade.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Save states: three slots shared by every game, one file each next to the
 * EBOOT (state1.sav to state3.sav). A slot holds a header that the slot
 * list shows (game, progress, date) and the game's regions (see SaveHooks
 * in arcade.h), checked by size, layout and checksum before anything is
 * read back. Earlier versions can load through compatible layouts or migrations. */
enum { SAVE_SLOTS = 3, SAVE_FORMAT = 1 };

typedef enum {
    SLOT_EMPTY,    /* no file */
    SLOT_OK,       /* loadable */
    SLOT_OUTDATED, /* made by another version of the game: can only be overwritten or deleted */
    SLOT_DAMAGED,  /* unreadable or cut short */
} SlotStatus;

typedef struct {
    SlotStatus status;
    uint8_t game;           /* TitleGame */
    char name[24], detail[40];
    uint16_t year;          /* 0 when the clock could not be read */
    uint8_t month, day, hour, minute;
    uint32_t stamp;         /* orders slots by age: higher is newer */
    uint16_t game_version;
    uint32_t layout, payload;
} SlotInfo;

/* Read the headers of all three slots. */
void save_slots_scan(SlotInfo slots[SAVE_SLOTS]);
/* A loadable slot made with another version of that game's state becomes
 * SLOT_OUTDATED (header only; save_slot_read checks the rest). */
void save_slot_check(SlotInfo *slot, const SaveHooks *hooks);
/* Write a complete small record and preserve the original during replacement.
 * If the primary failed validation, leave an existing backup in place until success. */
bool save_write_record(const char *path, const char *temp, const char *backup,
                       const void *record, size_t size, bool primary_valid);
/* Write the game's state into a slot. False if storage refused the write. */
bool save_slot_write(unsigned slot, unsigned game_index, const SaveHooks *hooks);
/* Check a slot against the game's hooks, then read its regions back.
 * Nothing is changed unless the whole file checks out. */
bool save_slot_verify(unsigned slot, const SaveHooks *hooks);
bool save_slot_read(unsigned slot, const SaveHooks *hooks);
/* Prepare the game only after staging and validating the complete payload.
 * A negative expected_game lets callers inspect independent test layouts. */
bool save_slot_restore(unsigned slot, int expected_game, const SaveHooks *hooks,
                       void (*prepare)(void *), void *context);
bool save_slot_delete(unsigned slot);
/* "9 Dec 14:31", or "" without a date. */
void save_slot_date(const SlotInfo *slot, char *text, unsigned size);

/* Provided by the platform: the local time, false if unknown. */
bool save_clock(uint16_t *year, uint8_t *month, uint8_t *day, uint8_t *hour, uint8_t *minute);

#endif
