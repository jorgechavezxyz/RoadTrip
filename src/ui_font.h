#ifndef UI_FONT_H
#define UI_FONT_H

#include "arcade.h"

typedef struct {
    uint16_t offset;
    uint8_t width, height;
    int8_t top;
    uint8_t advance;
} UiGlyph;

#include "ui_font_data.h"
#include "ui_font_dyslexic_data.h"

typedef struct { const UiGlyph *glyphs; const uint8_t *coverage; } UiFont;

enum { FONT_FACES = 2, FONT_SIZES = 3, FONT_GLYPHS = 95 };

static const UiFont ui_fonts[FONT_FACES][FONT_SIZES] = {
    {{small_glyphs, small_coverage}, {medium_glyphs, medium_coverage}, {large_glyphs, large_coverage}},
    {{dyslexic_small_glyphs, dyslexic_small_coverage},
     {dyslexic_medium_glyphs, dyslexic_medium_coverage},
     {dyslexic_large_glyphs, dyslexic_large_coverage}},
};

static inline unsigned font_size_index(int scale) { return scale <= 1 ? 0 : scale == 2 ? 1 : 2; }
static inline unsigned glyph_index(unsigned char c) { return (c >= 32 && c <= 126 ? c : '?') - 32; }

static inline int label_face_width(UiFontFace face, int scale, const char *text)
{
    const UiGlyph *glyphs = ui_fonts[face == UI_FONT_DYSLEXIC][font_size_index(scale)].glyphs;
    int width = 0;
    for (; *text; ++text) width += glyphs[glyph_index((unsigned char)*text)].advance;
    return width;
}

#endif
