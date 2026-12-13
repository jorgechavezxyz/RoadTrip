#include "savestate.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define SLOT_MAGIC 0x56535452u /* "RTSV" */

/* The file: this header, then each region's bytes in order. */
typedef struct {
    uint32_t magic;        /* written last, so a cut-short write never looks valid */
    uint16_t format;       /* SAVE_FORMAT: the layout of this header */
    uint16_t game_version; /* the game's SaveHooks version */
    uint8_t game, month, day, hour, minute, pad[3];
    uint16_t year, pad2;
    uint32_t stamp;
    uint32_t layout;       /* region count and sizes, hashed */
    uint32_t payload;      /* bytes after the header */
    uint32_t checksum;     /* of those bytes */
    char name[24], detail[40];
} SlotHeader;

static void slot_path(unsigned slot, char path[16])
{
    snprintf(path, 16, "state%u.sav", slot + 1);
}

static void slot_backup_path(unsigned slot, char path[16])
{
    snprintf(path, 16, "state%u.bak", slot + 1);
}

static uint32_t fnv(uint32_t hash, const void *data, uint32_t size)
{
    const uint8_t *bytes = data;
    for (uint32_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 16777619u;
    return hash;
}

static unsigned base_region_count(const SaveHooks *hooks) { return hooks->count + hooks->extra_count; }
static unsigned region_count(const SaveHooks *hooks) { return base_region_count(hooks) + hooks->appended_count; }
static const SaveRegion *region(const SaveHooks *hooks, unsigned i)
{
    if (i < hooks->count) return &hooks->regions[i];
    if (i < base_region_count(hooks)) return &hooks->extra[i - hooks->count];
    return &hooks->appended[i - base_region_count(hooks)];
}

static uint32_t layout_of(const SaveHooks *hooks, unsigned count, uint32_t *payload)
{
    uint32_t hash = fnv(2166136261u, &count, sizeof(count)), total = 0;
    for (unsigned i = 0; i < count; ++i) {
        hash = fnv(hash, &region(hooks, i)->size, sizeof(region(hooks, i)->size));
        total += region(hooks, i)->size;
    }
    *payload = total;
    return hash;
}

static bool match_layout(const SaveHooks *hooks, uint32_t saved_layout, uint32_t saved_size, unsigned *count)
{
    for (unsigned n = region_count(hooks); ; --n) {
        uint32_t size;
        if (layout_of(hooks, n, &size) == saved_layout && size == saved_size) {
            *count = n;
            return true;
        }
        if (n == base_region_count(hooks)) return false;
    }
}

static const SaveHooks *find_layout(const SaveHooks *hooks, unsigned version,
                                    uint32_t layout, uint32_t size, unsigned *count)
{
    for (const SaveHooks *entry = hooks; entry; entry = entry->legacy)
        if (entry->version == version && (entry == hooks || entry->migrate) &&
            match_layout(entry, layout, size, count)) return entry;
    return NULL;
}

static bool read_header(FILE *file, SlotHeader *header)
{
    memset(header, 0, sizeof(*header));
    return fread(header, sizeof(*header), 1, file) == 1 && header->magic == SLOT_MAGIC;
}

static bool read_payload(FILE *file, const SlotHeader *header, uint8_t *payload)
{
    uint8_t chunk[4096];
    uint32_t sum = 2166136261u, left = header->payload;
    while (left) {
        uint32_t n = left < sizeof(chunk) ? left : (uint32_t)sizeof(chunk);
        uint8_t *dest = payload ? payload + (header->payload - left) : chunk;
        if (fread(dest, 1, n, file) != n) return false;
        sum = fnv(sum, dest, n);
        left -= n;
    }
    return sum == header->checksum && fgetc(file) == EOF && !ferror(file);
}

static bool intact_slot_file(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    SlotHeader header;
    bool ok = read_header(file, &header) && header.format == SAVE_FORMAT &&
              read_payload(file, &header, NULL);
    fclose(file);
    return ok;
}

/* Normally the primary is the only file. When an interrupted update
 * leaves a backup too, choose the same physical save for the slot list and
 * the loader. Preserve a primary with an unknown format for a newer build. */
static FILE *open_slot(unsigned slot)
{
    char path[16];
    slot_path(slot, path);
    FILE *primary = fopen(path, "rb");
    if (!primary && errno != ENOENT) return NULL;

    slot_backup_path(slot, path);
    FILE *backup = fopen(path, "rb");
    if (!primary) return backup;
    if (!backup) return primary;

    SlotHeader header;
    bool use_primary = read_header(primary, &header) &&
                       (header.format != SAVE_FORMAT || read_payload(primary, &header, NULL));
    if (!use_primary && read_header(backup, &header) && header.format == SAVE_FORMAT &&
        read_payload(backup, &header, NULL) && fseek(backup, 0, SEEK_SET) == 0) {
        fclose(primary);
        return backup;
    }

    fclose(backup);
    if (fseek(primary, 0, SEEK_SET) == 0) return primary;
    int error = errno;
    fclose(primary);
    errno = error;
    return NULL;
}

void save_slots_scan(SlotInfo slots[SAVE_SLOTS])
{
    for (unsigned i = 0; i < SAVE_SLOTS; ++i) {
        SlotInfo *info = &slots[i];
        memset(info, 0, sizeof(*info));
        FILE *file = open_slot(i);
        if (!file) {
            if (errno != ENOENT) {
                info->status = SLOT_DAMAGED;
                snprintf(info->name, sizeof(info->name), "Damaged save");
            }
            continue;
        }
        SlotHeader header;
        if (!read_header(file, &header)) {
            info->status = SLOT_DAMAGED;
            snprintf(info->name, sizeof(info->name), "Damaged save");
        } else {
            info->status = header.format == SAVE_FORMAT ? SLOT_OK : SLOT_OUTDATED;
            info->game = header.game;
            memcpy(info->name, header.name, sizeof(info->name));
            memcpy(info->detail, header.detail, sizeof(info->detail));
            info->name[sizeof(info->name) - 1] = info->detail[sizeof(info->detail) - 1] = 0;
            info->year = header.year;
            info->month = header.month;
            info->day = header.day;
            info->hour = header.hour;
            info->minute = header.minute;
            info->stamp = header.stamp;
            info->game_version = header.game_version;
            info->layout = header.layout;
            info->payload = header.payload;
            if (info->status == SLOT_OK) {
                long length = fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
                if (length < (long)sizeof(header) ||
                    (uint64_t)(length - (long)sizeof(header)) != header.payload)
                    info->status = SLOT_DAMAGED;
            }
        }
        fclose(file);
    }
}

void save_slot_check(SlotInfo *slot, const SaveHooks *hooks)
{
    if (slot->status != SLOT_OK) return;
    unsigned count;
    if (!find_layout(hooks, slot->game_version, slot->layout, slot->payload, &count))
        slot->status = SLOT_OUTDATED;
}

/* Install a completed temporary file. PSP filesystems may require moving
 * the old primary out of the way first. */
static bool replace_file(const char *path, const char *temp, const char *backup, bool primary_valid)
{
    bool replaced = rename(temp, path) == 0;
    if (!replaced) {
        struct stat st;
        if (stat(path, &st) == 0 && S_ISREG(st.st_mode)) {
            if (primary_valid) {
                if ((remove(backup) == 0 || errno == ENOENT) && rename(path, backup) == 0) {
                    replaced = rename(temp, path) == 0;
                    if (!replaced) rename(backup, path);
                }
            } else if (remove(path) == 0) {
                /* A recovered backup may be the only good copy. */
                replaced = rename(temp, path) == 0;
            }
        }
    }
    remove(replaced ? backup : temp);
    return replaced;
}

bool save_write_record(const char *path, const char *temp, const char *backup,
                       const void *record, size_t size, bool primary_valid)
{
    FILE *file = fopen(temp, "wb");
    if (!file) return false;
    bool ok = fwrite(record, 1, size, file) == size;
    ok = fclose(file) == 0 && ok;
    if (!ok) {
        remove(temp);
        return false;
    }
    return replace_file(path, temp, backup, primary_valid);
}

bool save_slot_write(unsigned slot, unsigned game_index, const SaveHooks *hooks)
{
    if (slot >= SAVE_SLOTS || game_index > UINT8_MAX || !hooks) return false;
    if (hooks->before_save) hooks->before_save();
    SlotInfo slots[SAVE_SLOTS];
    save_slots_scan(slots);
    uint32_t stamp = 0;
    for (unsigned i = 0; i < SAVE_SLOTS; ++i)
        if (slots[i].stamp > stamp) stamp = slots[i].stamp;
    SlotHeader header;
    memset(&header, 0, sizeof(header));
    header.format = SAVE_FORMAT;
    header.game_version = hooks->version;
    header.game = (uint8_t)game_index;
    header.stamp = stamp + 1;
    header.layout = layout_of(hooks, region_count(hooks), &header.payload);
    if (!save_clock(&header.year, &header.month, &header.day, &header.hour, &header.minute))
        header.year = 0;
    if (hooks->describe) hooks->describe(header.name, header.detail);
    header.name[sizeof(header.name) - 1] = header.detail[sizeof(header.detail) - 1] = 0;
    uint32_t sum = 2166136261u;
    for (unsigned i = 0; i < region_count(hooks); ++i)
        sum = fnv(sum, region(hooks, i)->data, region(hooks, i)->size);
    header.checksum = sum;

    /* Written to a temporary file first: if the card fills up or is pulled
     * out part way, the save already in the slot survives. */
    char path[16], temp[16];
    slot_path(slot, path);
    snprintf(temp, sizeof(temp), "state%u.tmp", slot + 1);
    FILE *file = fopen(temp, "wb");
    if (!file) return false;
    bool ok = fwrite(&header, sizeof(header), 1, file) == 1;
    for (unsigned i = 0; ok && i < region_count(hooks); ++i)
        ok = fwrite(region(hooks, i)->data, 1, region(hooks, i)->size, file) == region(hooks, i)->size;
    if (ok) {
        header.magic = SLOT_MAGIC;
        ok = fseek(file, 0, SEEK_SET) == 0 && fwrite(&header.magic, sizeof(header.magic), 1, file) == 1;
    }
    ok = fclose(file) == 0 && ok;
    if (!ok) {
        remove(temp);
        return false;
    }
    char backup[16];
    slot_backup_path(slot, backup);
    /* A backup left by an interrupted replacement may be the only good copy.
     * Check checksums independently if a backup is present. */
    bool primary_valid = !intact_slot_file(backup) || intact_slot_file(path);
    return replace_file(path, temp, backup, primary_valid);
}

/* Open a slot and check everything that can be checked without touching
 * the game: header, version, layout, length and checksum. */
static FILE *open_checked(unsigned slot, const SaveHooks *hooks, unsigned *count, const SaveHooks **layout,
                          int expected_game, uint8_t **payload)
{
    if (slot >= SAVE_SLOTS || !hooks) return NULL;
    FILE *file = open_slot(slot);
    if (!file) return NULL;
    SlotHeader header;
    *layout = NULL;
    if (read_header(file, &header) && header.format == SAVE_FORMAT &&
        (expected_game < 0 || header.game == expected_game))
        *layout = find_layout(hooks, header.game_version, header.layout, header.payload, count);
    bool ok = *layout != NULL;
    if (ok && payload) {
        *payload = malloc(header.payload ? header.payload : 1);
        ok = *payload != NULL;
    }
    if (ok) ok = read_payload(file, &header, payload ? *payload : NULL);
    if (!ok) {
        fclose(file);
        return NULL;
    }
    return file;
}

bool save_slot_verify(unsigned slot, const SaveHooks *hooks)
{
    unsigned count;
    const SaveHooks *layout;
    FILE *file = open_checked(slot, hooks, &count, &layout, -1, NULL);
    if (!file) return false;
    fclose(file);
    return true;
}

bool save_slot_restore(unsigned slot, int expected_game, const SaveHooks *hooks,
                       void (*prepare)(void *), void *context)
{
    unsigned count;
    const SaveHooks *layout;
    uint8_t *payload = NULL;
    FILE *file = open_checked(slot, hooks, &count, &layout, expected_game, &payload);
    if (!file) {
        free(payload);
        return false;
    }
    fclose(file);
    if (prepare) prepare(context);
    const uint8_t *next = payload;
    for (unsigned i = 0; i < count; ++i) {
        const SaveRegion *part = region(layout, i);
        memcpy(part->data, next, part->size);
        next += part->size;
    }
    for (unsigned i = count; i < region_count(layout); ++i)
        memset(region(layout, i)->data, 0, region(layout, i)->size);
    free(payload);
    if (layout != hooks) layout->migrate();
    return true;
}

bool save_slot_read(unsigned slot, const SaveHooks *hooks)
{
    return save_slot_restore(slot, -1, hooks, NULL, NULL);
}

bool save_slot_delete(unsigned slot)
{
    if (slot >= SAVE_SLOTS) return false;
    char path[16];
    slot_backup_path(slot, path);
    if (remove(path) != 0 && errno != ENOENT) return false;
    slot_path(slot, path);
    return remove(path) == 0 || errno == ENOENT;
}

void save_slot_date(const SlotInfo *slot, char *text, unsigned size)
{
    static const char *const months[] = {"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
    if (!slot->year || slot->month < 1 || slot->month > 12) {
        if (size) *text = 0;
        return;
    }
    snprintf(text, size, "%u %s %02u:%02u", slot->day, months[slot->month - 1], slot->hour, slot->minute);
}
