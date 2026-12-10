#include "savestate.h"
#include <stdio.h>
#include <string.h>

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

static uint32_t fnv(uint32_t hash, const void *data, uint32_t size)
{
    const uint8_t *bytes = data;
    for (uint32_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 16777619u;
    return hash;
}

static unsigned region_count(const SaveHooks *hooks) { return hooks->count + hooks->extra_count; }
static const SaveRegion *region(const SaveHooks *hooks, unsigned i)
{
    return i < hooks->count ? &hooks->regions[i] : &hooks->extra[i - hooks->count];
}

static uint32_t layout_of(const SaveHooks *hooks, uint32_t *payload)
{
    unsigned count = region_count(hooks);
    uint32_t hash = fnv(2166136261u, &count, sizeof(count)), total = 0;
    for (unsigned i = 0; i < count; ++i) {
        hash = fnv(hash, &region(hooks, i)->size, sizeof(region(hooks, i)->size));
        total += region(hooks, i)->size;
    }
    *payload = total;
    return hash;
}

static bool read_header(FILE *file, SlotHeader *header)
{
    memset(header, 0, sizeof(*header));
    return fread(header, sizeof(*header), 1, file) == 1 && header->magic == SLOT_MAGIC;
}

void save_slots_scan(SlotInfo slots[SAVE_SLOTS])
{
    for (unsigned i = 0; i < SAVE_SLOTS; ++i) {
        SlotInfo *info = &slots[i];
        memset(info, 0, sizeof(*info));
        char path[16];
        slot_path(i, path);
        FILE *file = fopen(path, "rb");
        if (!file) continue;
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
        }
        fclose(file);
    }
}

void save_slot_check(SlotInfo *slot, const SaveHooks *hooks)
{
    if (slot->status != SLOT_OK) return;
    uint32_t payload, layout = hooks ? layout_of(hooks, &payload) : 0;
    if (!hooks || slot->game_version != hooks->version || slot->layout != layout || slot->payload != payload)
        slot->status = SLOT_OUTDATED;
}

bool save_slot_write(unsigned slot, unsigned game_index, const SaveHooks *hooks)
{
    if (slot >= SAVE_SLOTS || !hooks) return false;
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
    header.layout = layout_of(hooks, &header.payload);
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
    remove(path); /* the PSP will not rename over a file that exists */
    if (rename(temp, path) != 0) {
        remove(temp);
        return false;
    }
    return true;
}

/* Open a slot and check everything that can be checked without touching
 * the game: header, version, layout, length and checksum. */
static FILE *open_checked(unsigned slot, const SaveHooks *hooks)
{
    if (slot >= SAVE_SLOTS || !hooks) return NULL;
    char path[16];
    slot_path(slot, path);
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    SlotHeader header;
    uint32_t payload, layout = layout_of(hooks, &payload);
    bool ok = read_header(file, &header) && header.format == SAVE_FORMAT &&
              header.game_version == hooks->version && header.layout == layout && header.payload == payload;
    if (ok) {
        static uint8_t chunk[4096];
        uint32_t sum = 2166136261u, left = payload;
        while (ok && left) {
            uint32_t n = left < sizeof(chunk) ? left : (uint32_t)sizeof(chunk);
            ok = fread(chunk, 1, n, file) == n;
            sum = fnv(sum, chunk, n);
            left -= n;
        }
        ok = ok && sum == header.checksum && fgetc(file) == EOF;
    }
    if (ok) ok = fseek(file, (long)sizeof(SlotHeader), SEEK_SET) == 0;
    if (!ok) {
        fclose(file);
        return NULL;
    }
    return file;
}

bool save_slot_verify(unsigned slot, const SaveHooks *hooks)
{
    FILE *file = open_checked(slot, hooks);
    if (file) fclose(file);
    return file != NULL;
}

bool save_slot_read(unsigned slot, const SaveHooks *hooks)
{
    FILE *file = open_checked(slot, hooks);
    if (!file) return false;
    bool ok = true;
    for (unsigned i = 0; ok && i < region_count(hooks); ++i)
        ok = fread(region(hooks, i)->data, 1, region(hooks, i)->size, file) == region(hooks, i)->size;
    fclose(file);
    return ok;
}

unsigned save_slots_prune(const SaveHooks *const *hooks, unsigned game_count, char names[SAVE_SLOTS][24])
{
    SlotInfo slots[SAVE_SLOTS];
    save_slots_scan(slots);
    unsigned deleted = 0;
    for (unsigned i = 0; i < SAVE_SLOTS; ++i) {
        SlotInfo *slot = &slots[i];
        if (slot->status == SLOT_OK)
            save_slot_check(slot, slot->game < game_count ? hooks[slot->game] : NULL);
        if (slot->status != SLOT_OUTDATED) continue;
        memcpy(names[deleted], slot->name, 24);
        names[deleted][23] = 0;
        ++deleted;
        save_slot_delete(i);
    }
    return deleted;
}

void save_slot_delete(unsigned slot)
{
    if (slot >= SAVE_SLOTS) return;
    char path[16];
    slot_path(slot, path);
    remove(path);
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
