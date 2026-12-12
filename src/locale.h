#ifndef ROADTRIP_LOCALE_H
#define ROADTRIP_LOCALE_H

#include "arcade.h"

typedef enum {
    LANG_UNSET, LANG_ENGLISH, LANG_CHINESE, LANG_HINDI, LANG_SPANISH, LANG_ARABIC, LANG_COUNT
} Language;

extern Language ui_language;
extern const char *const language_names[LANG_COUNT];

typedef struct {
    uint16_t glyph;
    int16_t x, y;
} LocalGlyph;

typedef struct {
    uint32_t offset;
    uint16_t u, v;
    uint8_t page, width, height;
} LocalMask;

enum { LOCAL_TEXT_MAX = 256, LOCAL_ATLAS_MAX_PAGES = 8, LOCAL_ATLAS_W = 512, LOCAL_ATLAS_H = 256 };

/* Coordinates and width are in units of 1/16 of a pixel at the base size. */
int locale_layout(const char *text, LocalGlyph *out, unsigned *count);
const LocalMask *locale_masks(unsigned *count, const uint8_t **coverage);
unsigned locale_atlas_pages(void);
float locale_scale(int scale);
float locale_squeeze(int scale, int layout_width, int natural_width);
void locale_draw_layout(int x, int y, int scale, Color color, float squeeze,
                        const LocalGlyph *glyphs, unsigned count);
int locale_wrapped(int x, int y, int width, int lines, Color color, const char *text);

#endif
