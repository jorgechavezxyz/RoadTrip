#include "locale.h"
#include <string.h>

typedef struct { uint32_t start; uint16_t count, width; int8_t argument; } LocalPart;
typedef struct { uint32_t start; uint8_t count; } LocalRun;
typedef struct { const char *key; LocalRun runs[5]; } LocalMessage;
typedef struct { const char *start; size_t length; } Argument;

#include "locales/data.h"

Language ui_language = LANG_ENGLISH;
const char *const language_names[LANG_COUNT] = {
    "", "English", "Mandarin Chinese", "Hindi", "Spanish", "Standard Arabic",
};

const LocalMask *locale_masks(unsigned *count, const uint8_t **alpha)
{
    *count = sizeof(masks) / sizeof(*masks);
    *alpha = coverage;
    return masks;
}

unsigned locale_atlas_pages(void) { return LOCAL_GENERATED_PAGES; }

float locale_scale(int scale)
{
    return scale <= 1 ? 1.0f : scale == 2 ? 1.55f : 2.35f;
}

float locale_squeeze(int scale, int layout_width, int natural_width)
{
    float natural = natural_width * locale_scale(scale) / 16;
    int limit = layout_width > 38 ? layout_width : 38;
    return natural > limit ? limit / natural : 1.0f;
}

static const LocalMessage *find_message(const char *text)
{
    size_t left = 0, right = sizeof(messages) / sizeof(*messages);
    while (left < right) {
        size_t mid = left + (right - left) / 2;
        int cmp = strcmp(text, messages[mid].key);
        if (cmp == 0) return &messages[mid];
        if (cmp < 0) right = mid;
        else left = mid + 1;
    }
    return NULL;
}

static bool match(const char *pattern, const char *text, Argument *args, unsigned index)
{
    while (*pattern && *pattern != '%') {
        if (*pattern++ != *text++) return false;
    }
    if (!*pattern) return !*text;
    if (index == 16) return false;

    ++pattern;
    if (*pattern == '%') {
        if (*text != '%') return false;
        args[index] = (Argument){text, 1};
        return match(pattern + 1, text + 1, args, index + 1);
    }
    pattern += strspn(pattern, "-+ #0.123456789hljztL");
    if (!*pattern || !strchr("diuoxXfFeEgGaAsc", *pattern)) return false;

    size_t max = 0, min = 0;
    if (*pattern == 'c') {
        if (!*text) return false;
        min = max = 1;
    }
    else if (*pattern == 's') max = strlen(text);
    else {
        const char *digits = "0123456789";
        if (strchr("xX", *pattern)) {
            digits = "0123456789abcdefABCDEF";
            max = strspn(text, digits);
        } else if (strchr("fFeEgGaA", *pattern)) {
            max = strspn(text, "+-0123456789.eE");
        } else {
            size_t sign = *text == '+' || *text == '-' ? 1 : 0;
            max = sign + strspn(text + sign, digits);
        }
        /* Look for a digit inside this argument, not later in the line. */
        min = strcspn(text, digits) + 1;
        if (min > max) return false;
    }
    ++pattern;
    /* A trailing conversion must consume the entire remainder. */
    if (!*pattern) {
        if (text[max]) return false;
        args[index] = (Argument){text, max};
        return true;
    }
    for (size_t n = min; n <= max; ++n) {
        if (*pattern && *pattern != '%' && *pattern != text[n]) continue;
        args[index] = (Argument){text, n};
        if (match(pattern, text + n, args, index + 1)) return true;
    }
    return false;
}

static int append_part(const LocalPart *part, int x, LocalGlyph *out, unsigned *used)
{
    if (out) {
        for (unsigned j = 0; j < part->count && *used < LOCAL_TEXT_MAX; ++j) {
            LocalGlyph glyph = positions[part->start + j];
            glyph.x += (int16_t)x;
            out[(*used)++] = glyph;
        }
    }
    return part->width;
}

static int append_run(LocalRun run, unsigned lang, const Argument *args, int x,
                      LocalGlyph *out, unsigned *used)
{
    int width = 0;
    for (unsigned i = 0; i < run.count; ++i) {
        const LocalPart *part = &parts[run.start + i];
        if (part->argument < 0) {
            width += append_part(part, x + width, out, used);
            continue;
        }
        const Argument *arg = &args[part->argument];
        char word[96];
        if (arg->length && arg->length < sizeof(word)) {
            memcpy(word, arg->start, arg->length);
            word[arg->length] = 0;
            const LocalMessage *message = find_message(word);
            if (message && message->runs[lang].count && !strchr(word, '%')) {
                width += append_run(message->runs[lang], lang, args, x + width, out, used);
                continue;
            }
        }
        for (size_t j = 0; j < arg->length; ++j) {
            unsigned char c = (unsigned char)arg->start[j];
            if (c < 32 || c > 126) c = '?';
            width += append_part(&parts[ascii_starts[lang] + c - 32], x + width, out, used);
        }
    }
    return width;
}

int locale_layout(const char *text, LocalGlyph *out, unsigned *count)
{
    if (count) *count = 0;
    if (ui_language < LANG_CHINESE || ui_language >= LANG_COUNT) return -1;
    unsigned lang = (unsigned)ui_language - LANG_CHINESE;
    if (ui_language == LANG_SPANISH && ui_font_preference == UI_FONT_DYSLEXIC) lang = 4;
    Argument args[16] = {{0}};
    const LocalMessage *message = find_message(text);
    if (!message && *text) {
        /* Formatted strings already exist in save files and game state.
         * Match their English templates at display time to keep those formats intact. */
        for (unsigned i = 0; i < sizeof(pattern_ids) / sizeof(*pattern_ids); ++i) {
            const LocalMessage *entry = &messages[pattern_ids[i]];
            if (entry->key[0] != '%' && entry->key[0] != text[0]) continue;
            if (entry->runs[lang].count && match(entry->key, text, args, 0)) {
                message = entry;
                break;
            }
        }
    }
    if (!message || !message->runs[lang].count) return -1;
    unsigned used = 0;
    int width = append_run(message->runs[lang], lang, args, 0, out, &used);
    if (count) *count = used;
    return width;
}

int locale_wrapped(int x, int y, int width, int lines, Color color, const char *text)
{
    LocalGlyph glyphs[LOCAL_TEXT_MAX];
    unsigned count;
    int length = locale_layout(text, glyphs, &count);
    if (length < 0) return -1;

    unsigned starts[LOCAL_TEXT_MAX + 1] = {0}, rows = 0;
    int max = width * 16;
    while (starts[rows] < count && (int)rows < lines) {
        unsigned begin = starts[rows], end = begin + 1, word_end = 0;
        while (end < count && glyphs[end].x - glyphs[begin].x < max - 14 * 16) {
            if (glyphs[end].x - glyphs[end - 1].x >= 7 * 16) word_end = end;
            ++end;
        }
        if (end < count && (int)rows + 1 < lines && word_end && ui_language != LANG_CHINESE) end = word_end;
        if ((int)rows + 1 == lines) end = count;
        starts[++rows] = end;
    }

    for (unsigned row = 0; row < rows; ++row) {
        unsigned logical = ui_language == LANG_ARABIC ? rows - row - 1 : row;
        unsigned start = starts[logical], end = starts[logical + 1];
        int left = glyphs[start].x;
        int extent = end == count ? length - left : glyphs[end].x - left;
        for (unsigned i = start; i < end; ++i) glyphs[i].x -= (int16_t)left;
        float shrink = extent > max ? (float)max / extent : 1;
        locale_draw_layout(x, y + (int)row * 12, 1, color, shrink, glyphs + start, end - start);
    }
    return (int)rows;
}
