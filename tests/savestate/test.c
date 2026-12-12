/* The save state slots, run in a scratch folder: tests/savestate/run.sh. */
#include "savestate.h"
#include <stdio.h>
#include <string.h>

static int failures, checks;
#define CHECK(cond) do { ++checks; if (!(cond)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #cond); } } while (0)

bool save_clock(uint16_t *year, uint8_t *month, uint8_t *day, uint8_t *hour, uint8_t *minute)
{
    *year = 2026; *month = 12; *day = 9; *hour = 14; *minute = 31;
    return true;
}

/* A pretend game: a few variables of different kinds. */
static struct { int x, y; float speed; char name[8]; } player;
static unsigned score;
static uint8_t board[64];
static const SaveRegion regions[] = {SAVE_REGION(player), SAVE_REGION(score), SAVE_REGION(board)};
static unsigned described;
static void describe(char *name, char *detail)
{
    ++described;
    snprintf(name, 24, "Test game");
    snprintf(detail, 40, "Score %u", score);
}
static SaveHooks hooks = {.version = 3, .regions = regions, .count = 3, .describe = describe};

/* the same game, a version later, with a bigger board */
static uint8_t big_board[81];
static const SaveRegion regions_v4[] = {SAVE_REGION(player), SAVE_REGION(score), SAVE_REGION(big_board)};
static SaveHooks hooks_v4 = {.version = 4, .regions = regions_v4, .count = 3};
static SaveHooks hooks_same_size = {.version = 3, .regions = regions_v4, .count = 2}; /* drops a region */

/* a second game with an extra list */
static double other_a[10];
static int other_b;
static const SaveRegion other_regions[] = {SAVE_REGION(other_a)};
static const SaveRegion other_extra[] = {SAVE_REGION(other_b)};
static SaveHooks other = {.version = 1, .regions = other_regions, .count = 1, .extra = other_extra, .extra_count = 1};

static void fill(unsigned seed)
{
    player.x = (int)seed; player.y = -(int)seed; player.speed = seed * 0.5f;
    snprintf(player.name, sizeof(player.name), "p%u", seed);
    score = seed * 100;
    for (unsigned i = 0; i < 64; ++i) board[i] = (uint8_t)(seed + i);
}

static void corrupt(const char *path, long at)
{
    FILE *f = fopen(path, "r+b");
    fseek(f, at, SEEK_SET);
    int c = fgetc(f);
    fseek(f, at, SEEK_SET);
    fputc(c ^ 0x5a, f);
    fclose(f);
}

static void truncate_file(const char *path, long keep)
{
    FILE *f = fopen(path, "rb");
    static char data[4096];
    size_t n = fread(data, 1, sizeof(data), f);
    fclose(f);
    f = fopen(path, "wb");
    fwrite(data, 1, (size_t)keep < n ? (size_t)keep : n, f);
    fclose(f);
}

int main(void)
{
    SlotInfo slots[SAVE_SLOTS];
    save_slots_scan(slots);
    for (int i = 0; i < SAVE_SLOTS; ++i) CHECK(slots[i].status == SLOT_EMPTY);

    /* save, change everything, load: back exactly */
    fill(7);
    CHECK(save_slot_write(1, 5, &hooks));
    CHECK(described == 1);
    fill(9);
    CHECK(save_slot_read(1, &hooks));
    CHECK(player.x == 7 && player.y == -7 && player.speed == 3.5f && !strcmp(player.name, "p7"));
    CHECK(score == 700 && board[63] == (uint8_t)(7 + 63));

    save_slots_scan(slots);
    CHECK(slots[0].status == SLOT_EMPTY && slots[2].status == SLOT_EMPTY);
    CHECK(slots[1].status == SLOT_OK && slots[1].game == 5);
    CHECK(!strcmp(slots[1].name, "Test game") && !strcmp(slots[1].detail, "Score 700"));
    char date[24];
    save_slot_date(&slots[1], date, sizeof(date));
    CHECK(!strcmp(date, "9 Dec 14:31"));
    save_slot_check(&slots[1], &hooks);
    CHECK(slots[1].status == SLOT_OK);

    /* a later version of the game refuses it, and leaves its state alone */
    SlotInfo copy = slots[1];
    save_slot_check(&copy, &hooks_v4);
    CHECK(copy.status == SLOT_OUTDATED);
    copy = slots[1];
    save_slot_check(&copy, &hooks_same_size);
    CHECK(copy.status == SLOT_OUTDATED);
    fill(11);
    CHECK(!save_slot_verify(1, &hooks_v4) && !save_slot_read(1, &hooks_v4));
    CHECK(!save_slot_read(1, &hooks_same_size));
    CHECK(score == 1100 && player.x == 11);

    /* three slots in all: newer saves get higher stamps */
    CHECK(save_slot_write(0, 2, &other));
    other_b = 42;
    other_a[9] = 1.25;
    CHECK(save_slot_write(2, 3, &other));
    save_slots_scan(slots);
    CHECK(slots[0].stamp < slots[2].stamp && slots[1].stamp < slots[0].stamp);
    other_b = 0;
    other_a[9] = 0;
    CHECK(save_slot_read(2, &other) && other_b == 42 && other_a[9] == 1.25);
    CHECK(!save_slot_read(2, &hooks)); /* another game's layout */

    /* A new tail can be added after both original region lists. */
    int tail = 99;
    const SaveRegion appended[] = {SAVE_REGION(tail)};
    SaveHooks extended = other;
    extended.appended = appended;
    extended.appended_count = 1;
    save_slot_check(&slots[2], &extended);
    CHECK(slots[2].status == SLOT_OK);
    CHECK(save_slot_read(2, &extended) && tail == 0 && other_b == 42);
    tail = 73;
    CHECK(save_slot_write(2, 3, &extended));
    tail = other_b = 0;
    CHECK(save_slot_read(2, &extended) && tail == 73 && other_b == 42);

    /* overwrite a slot with another game */
    fill(3);
    CHECK(save_slot_write(2, 5, &hooks));
    save_slots_scan(slots);
    CHECK(slots[2].game == 5 && slots[2].stamp > slots[0].stamp);

    /* Losing power between the two PSP renames leaves the prior save. */
    CHECK(rename("state3.sav", "state3.bak") == 0);
    save_slots_scan(slots);
    CHECK(slots[2].status == SLOT_OK && slots[2].game == 5);
    fill(4);
    CHECK(save_slot_read(2, &hooks) && score == 300);
    CHECK(save_slot_write(2, 5, &hooks));
    CHECK(rename("state3.sav", "state3.bak") == 0);
    save_slot_delete(2);
    save_slots_scan(slots);
    CHECK(slots[2].status == SLOT_EMPTY);
    CHECK(save_slot_write(2, 5, &hooks));

    /* a flipped byte in the payload fails the checksum; state untouched */
    corrupt("state3.sav", 200);
    fill(4);
    CHECK(!save_slot_verify(2, &hooks) && !save_slot_read(2, &hooks));
    CHECK(score == 400);

    /* cut short: refused */
    CHECK(save_slot_write(2, 5, &hooks));
    truncate_file("state3.sav", 150);
    CHECK(!save_slot_read(2, &hooks));
    truncate_file("state3.sav", 20); /* not even a header: damaged */
    save_slots_scan(slots);
    CHECK(slots[2].status == SLOT_DAMAGED);

    /* an unknown header format reads as outdated */
    CHECK(save_slot_write(2, 5, &hooks));
    corrupt("state3.sav", 4); /* the format number */
    save_slots_scan(slots);
    CHECK(slots[2].status == SLOT_OUTDATED);
    CHECK(!save_slot_read(2, &hooks));

    /* delete */
    save_slot_delete(2);
    save_slot_delete(0);
    save_slots_scan(slots);
    CHECK(slots[0].status == SLOT_EMPTY && slots[2].status == SLOT_EMPTY && slots[1].status == SLOT_OK);
    CHECK(!save_slot_write(3, 0, &hooks)); /* only three slots */

    /* after an update: outdated slots are deleted and named, the rest kept */
    CHECK(save_slot_write(0, 5, &hooks));    /* game 5, version 3: still current */
    CHECK(save_slot_write(1, 2, &other));    /* game 2: its state changed below */
    CHECK(save_slot_write(2, 5, &hooks));
    corrupt("state3.sav", 140);              /* a bad body: loadable-looking, left alone */
    const SaveHooks *now[6] = {NULL, NULL, &hooks_v4, NULL, NULL, &hooks};
    char names[SAVE_SLOTS][24];
    save_slots_scan(slots);
    char was[24];
    memcpy(was, slots[1].name, sizeof(was));
    unsigned gone = save_slots_prune(now, 6, names);
    save_slots_scan(slots);
    CHECK(gone == 1);
    CHECK(gone == 1 && !strcmp(names[0], was));
    CHECK(slots[0].status == SLOT_OK && slots[1].status == SLOT_EMPTY && slots[2].status != SLOT_EMPTY);
    /* a game no longer in the list counts as outdated too */
    gone = save_slots_prune(now, 3, names);
    save_slots_scan(slots);
    CHECK(gone == 2 && slots[0].status == SLOT_EMPTY && slots[2].status == SLOT_EMPTY); /* both were game 5's */
    CHECK(save_slots_prune(now, 6, names) == 0);

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
