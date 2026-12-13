/* The save state slots, run in a scratch folder: tests/savestate/run.sh. */
#include "achievements.h"
#include "arcade.h"
#include "audio.h"
#include "savestate.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static int failures, checks;
#define CHECK(cond) do { ++checks; if (!(cond)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #cond); } } while (0)

static bool block_replacement;
static unsigned attempted_replacements;

/* Simulate a PSP-style overwrite refusal followed by a failed installation. */
int test_slot_rename(const char *from, const char *to)
{
    if (block_replacement && !strcmp(from, "state3.tmp") && !strcmp(to, "state3.sav")) {
        errno = ++attempted_replacements == 1 ? EEXIST : EIO;
        return -1;
    }
    return rename(from, to);
}

bool save_clock(uint16_t *year, uint8_t *month, uint8_t *day, uint8_t *hour, uint8_t *minute)
{
    *year = 2026; *month = 12; *day = 9; *hour = 14; *minute = 31;
    return true;
}

static unsigned trophy_chimes;

void audio_play(SoundEffect effect) { if (effect == SFX_TROPHY) ++trophy_chimes; }
void rect(int x, int y, int w, int h, Color color) { (void)x; (void)y; (void)w; (void)h; (void)color; }
void label(int x, int y, int scale, Color color, const char *str)
{
    (void)x; (void)y; (void)scale; (void)color; (void)str;
}

static void check_trophies(void)
{
    /* An earlier update could write the action before writing its milestone.
     * High unused trophy bits and future game bits must not affect progress. */
    uint32_t interrupted[] = {0x50414131u, (1u << 20) - 1, UINT32_MAX, UINT32_MAX, 1u << 31};
    CHECK(save_write_record("achievements.dat", "achievements.tmp", "achievements.bak",
                            interrupted, sizeof(interrupted), false));
    achievements_load();
    CHECK(achievement_unlocked(ACH_COLLECTOR));
    CHECK(achievement_unlocked(ACH_ARCADE_TOUR));
    CHECK(achievement_unlocked(ACH_CARD_SHARK));
    CHECK(achievements_unlocked_count() == 23 && trophy_chimes == 0);
    FILE *file = fopen("achievements.dat", "rb");
    uint32_t fixed[5] = {0};
    CHECK(file && fread(fixed, sizeof(fixed), 1, file) == 1);
    if (file) fclose(file);
    CHECK((fixed[1] >> ACH_COLLECTOR & 1u) && fixed[4] == interrupted[4]);

    interrupted[1] = 0;
    interrupted[2] = interrupted[3] = interrupted[4] = 0;
    CHECK(save_write_record("achievements.dat", "achievements.tmp", "achievements.bak",
                            interrupted, sizeof(interrupted), true));
    achievements_load();
    for (unsigned slot = 0; slot < ACH_GAME_SLOTS; ++slot) achievement_game_played(slot);
    CHECK(achievement_unlocked(ACH_ARCADE_TOUR) && trophy_chimes == 1);
    for (unsigned title = 0; title < 6; ++title) achievement_card_won(title);
    CHECK(achievement_unlocked(ACH_CARD_SHARK) && achievements_unlocked_count() == 7);
    achievements_load();
    CHECK(achievement_unlocked(ACH_ARCADE_TOUR) && achievement_unlocked(ACH_CARD_SHARK));
}

/* A pretend game: a few variables of different kinds. */
static struct { int x, y; float speed; char name[8]; } player;
static unsigned score;
static uint8_t board[64];
static const SaveRegion regions[] = {SAVE_REGION(player), SAVE_REGION(score), SAVE_REGION(board)};
static unsigned described;

static void prepare(void *context)
{
    ++*(unsigned *)context;
    score = 0;
}

static void describe(char *name, char *detail)
{
    ++described;
    snprintf(name, 24, "Test game");
    snprintf(detail, 40, "Score %u", score);
}
static SaveHooks hooks = {.version = 3, .regions = regions, .count = 3, .describe = describe};

/* the same game, a version later, with a bigger board */
static uint8_t big_board[81];
static void expand_board(void)
{
    memset(big_board, 0, sizeof(big_board));
    memcpy(big_board, board, sizeof(board));
}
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
    int later = 89;
    const SaveRegion two_tails[] = {SAVE_REGION(tail), SAVE_REGION(later)};
    SaveHooks latest = extended;
    latest.appended = two_tails;
    latest.appended_count = 2;
    tail = 0;
    CHECK(save_slot_read(2, &latest) && tail == 73 && later == 0);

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
    CHECK(save_slot_delete(2));
    save_slots_scan(slots);
    CHECK(slots[2].status == SLOT_EMPTY);
    CHECK(save_slot_write(2, 5, &hooks));

    /* A same-length corrupted primary must not be moved over a valid backup. */
    fill(8);
    CHECK(save_slot_write(2, 5, &hooks));
    CHECK(rename("state3.sav", "held.sav") == 0);
    fill(9);
    CHECK(save_slot_write(2, 5, &hooks));
    CHECK(rename("held.sav", "state3.bak") == 0);
    save_slots_scan(slots);
    CHECK(slots[2].status == SLOT_OK && !strcmp(slots[2].detail, "Score 900"));
    CHECK(save_slot_read(2, &hooks) && score == 900);
    corrupt("state3.sav", 200);
    save_slots_scan(slots);
    CHECK(slots[2].status == SLOT_OK && !strcmp(slots[2].detail, "Score 800"));
    CHECK(save_slot_read(2, &hooks) && score == 800);
    block_replacement = true;
    CHECK(!save_slot_write(2, 5, &hooks) && attempted_replacements == 2);
    block_replacement = false;
    CHECK(save_slot_read(2, &hooks) && score == 800);
    CHECK(save_slot_write(2, 5, &hooks));

    /* a flipped byte in the payload fails the checksum; state untouched */
    corrupt("state3.sav", 200);
    fill(4);
    CHECK(!save_slot_verify(2, &hooks) && !save_slot_read(2, &hooks));
    CHECK(score == 400);

    /* cut short: refused */
    CHECK(save_slot_write(2, 5, &hooks));
    truncate_file("state3.sav", 150);
    save_slots_scan(slots);
    CHECK(slots[2].status == SLOT_DAMAGED);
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
    CHECK(save_slot_delete(2));
    CHECK(save_slot_delete(0));
    save_slots_scan(slots);
    CHECK(slots[0].status == SLOT_EMPTY && slots[2].status == SLOT_EMPTY && slots[1].status == SLOT_OK);
    CHECK(!save_slot_write(3, 0, &hooks)); /* only three slots */
    CHECK(!save_slot_write(0, 256, &hooks));
    CHECK(!save_slot_delete(3));
    /* A directory that cannot be removed must not report a deletion. */
    CHECK(mkdir("state1.sav", 0700) == 0);
    FILE *blocked = fopen("state1.sav/entry", "wb");
    CHECK(blocked != NULL);
    if (blocked) fclose(blocked);
    CHECK(!save_slot_delete(0));
    CHECK(remove("state1.sav/entry") == 0 && save_slot_delete(0));

    /* An incompatible save stays on disk and can still load with its original layout. */
    fill(5);
    CHECK(save_slot_write(0, 5, &hooks));
    save_slots_scan(slots);
    save_slot_check(&slots[0], &hooks_v4);
    CHECK(slots[0].status == SLOT_OUTDATED);
    CHECK(!save_slot_read(0, &hooks_v4));
    CHECK(save_slot_read(0, &hooks) && score == 500);

    /* Register a previous schema and migrate it without rewriting the slot. */
    SaveHooks previous = hooks;
    previous.migrate = expand_board;
    SaveHooks current = hooks_v4;
    current.legacy = &previous;
    save_slots_scan(slots);
    save_slot_check(&slots[0], &current);
    CHECK(slots[0].status == SLOT_OK && save_slot_verify(0, &current));
    memset(big_board, 99, sizeof(big_board));
    CHECK(save_slot_read(0, &current) && big_board[0] == 5 &&
          big_board[63] == 68 && big_board[64] == 0);
    CHECK(save_slot_verify(0, &hooks));
    unsigned prepared = 0;
    CHECK(!save_slot_restore(0, 2, &current, prepare, &prepared) && prepared == 0);
    CHECK(save_slot_restore(0, 5, &current, prepare, &prepared) && prepared == 1 && score == 500);
    corrupt("state1.sav", 140);
    big_board[0] = 99;
    CHECK(!save_slot_restore(0, 5, &current, prepare, &prepared) && prepared == 1 && big_board[0] == 99);

    /* Transactional writes for settings and other small records. */
    const char *path = "record.dat", *temp = "record.tmp", *backup = "record.bak";
    CHECK(save_write_record(path, temp, backup, "abc", 3, false));
    CHECK(mkdir(temp, 0700) == 0);
    CHECK(!save_write_record(path, temp, backup, "xyz", 3, true));
    FILE *record = fopen(path, "rb");
    char saved[3];
    CHECK(record && fread(saved, 1, sizeof(saved), record) == sizeof(saved) &&
          !memcmp(saved, "abc", sizeof(saved)));
    if (record) fclose(record);
    CHECK(remove(temp) == 0);
    CHECK(rename(path, backup) == 0 && mkdir(path, 0700) == 0);
    CHECK(!save_write_record(path, temp, backup, "xyz", 3, false));
    record = fopen(backup, "rb");
    CHECK(record && fread(saved, 1, sizeof(saved), record) == sizeof(saved) &&
          !memcmp(saved, "abc", sizeof(saved)));
    if (record) fclose(record);
    CHECK(remove(path) == 0);
    CHECK(save_write_record(path, temp, backup, "xyz", 3, false));
    record = fopen(backup, "rb");
    CHECK(!record);
    if (record) fclose(record);

    check_trophies();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
