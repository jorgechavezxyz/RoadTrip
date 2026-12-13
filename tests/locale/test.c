#include "locale.h"
#include <assert.h>
#include <stdio.h>

UiFontFace ui_font_preference = UI_FONT_NORMAL;

void locale_draw_layout(int x, int y, int scale, Color color, float squeeze,
                        const LocalGlyph *glyphs, unsigned count)
{
    (void)x; (void)y; (void)scale; (void)color; (void)squeeze; (void)glyphs;
    assert(count);
}

int main(void)
{
    static const char *const samples[] = {
        "Choose a language and reading font", "Settings", "Language", "Slant",
        "Game over", "Score 47  Best 59", "Level 8 / 10", "High score  128",
        "Tutorials", "Next", "Rematch", "Rapid 10+5", "Clock preset",
        "Could not delete save", "Incompatible save version", "This version can't load the save",
        "score 7  seed deadbeef", "score 7  seed 0000cafe",
        "Grid: 75%", "Hint: Move this card to a different pile home",
        "Select a piece, then a legal destination. Checkmate wins. Set a clock preset before play and use Rematch to play again with the same settings.",
    };
    const uint8_t *coverage;
    unsigned masks_count;
    const LocalMask *masks = locale_masks(&masks_count, &coverage);
    assert(masks_count && coverage && locale_atlas_pages() <= LOCAL_ATLAS_MAX_PAGES);
    assert(locale_layout("Settings", NULL, NULL) == -1);
    for (Language language = LANG_CHINESE; language < LANG_COUNT; ++language) {
        ui_language = language;
        assert(locale_layout("score +  seed 0000cafe", NULL, NULL) == -1);
        for (unsigned i = 0; i < sizeof(samples) / sizeof(*samples); ++i) {
            if (i == 3) continue; /* Slant keeps its original name. */
            LocalGlyph run[LOCAL_TEXT_MAX];
            unsigned count;
            assert(locale_layout(samples[i], run, &count) > 0 && count > 0);
            for (unsigned j = 0; j < count; ++j) {
                assert(run[j].glyph < masks_count);
                const LocalMask *m = &masks[run[j].glyph];
                assert(m->page < locale_atlas_pages());
                assert(m->u + m->width < LOCAL_ATLAS_W && m->v + m->height < LOCAL_ATLAS_H);
            }
        }
    }
    ui_language = LANG_SPANISH;
    LocalGlyph normal[LOCAL_TEXT_MAX], dyslexic[LOCAL_TEXT_MAX];
    unsigned count;
    assert(locale_layout("Language", normal, &count) > 0 && count > 0);
    ui_font_preference = UI_FONT_DYSLEXIC;
    assert(locale_layout("Language", dyslexic, &count) > 0 && count > 0);
    assert(normal[0].glyph != dyslexic[0].glyph);
    assert(locale_wrapped(0, 0, 110, 3, UI_TEXT, "Roll down a track through a neon city.") >= 1);
    puts("Locale layout checks passed");
}
