#include "arcade.h"
#include <pspdisplay.h>
#include <string.h>

static Color pixels[STRIDE * HEIGHT] __attribute__((aligned(64)));
static unsigned page;

typedef struct {
    uint16_t offset;
    uint8_t width, height;
    int8_t top;
    uint8_t advance;
} UiGlyph;

#include "ui_font_data.h"

typedef struct {
    const UiGlyph *glyphs;
    const uint8_t *coverage;
} UiFont;

static UiFont ui_font(int scale)
{
    if (scale <= 1) return (UiFont){small_glyphs, small_coverage};
    if (scale == 2) return (UiFont){medium_glyphs, medium_coverage};
    return (UiFont){large_glyphs, large_coverage};
}

static unsigned glyph_index(unsigned char c)
{
    return (c >= 32 && c <= 126 ? c : '?') - 32;
}

void draw_init(void)
{
    sceDisplaySetMode(0, WIDTH, HEIGHT);
}

#ifdef PERF_HUD
#include <pspkernel.h>
uint32_t present_copy_us;
#endif

void present(void)
{
    void *vram = (void *)(0x44000000u + page * sizeof(pixels));
#ifdef PERF_HUD
    uint32_t start = sceKernelGetSystemTimeLow();
#endif
    memcpy(vram, pixels, sizeof(pixels));
#ifdef PERF_HUD
    present_copy_us = sceKernelGetSystemTimeLow() - start;
#endif
    sceDisplaySetFrameBuf(vram, STRIDE, PSP_DISPLAY_PIXEL_FORMAT_565, PSP_DISPLAY_SETBUF_NEXTFRAME);
    sceDisplayWaitVblankStart();
    page ^= 1;
}

/* Two RGB565 pixels handled as one word; may_alias keeps -O2 honest. */
typedef uint32_t __attribute__((may_alias)) PixelPair;

/* Fill [x0, x1) of one already-clipped row, two pixels per store. */
static void fill_row(Color *row, int x0, int x1, Color color)
{
    Color *p = row + x0, *end = row + x1;
    if (p < end && ((uintptr_t)p & 2)) *p++ = color;
    PixelPair pair = color | (uint32_t)color << 16;
    PixelPair *w = (PixelPair *)p;
    for (int n = (int)(end - p) / 2; n > 0; --n) *w++ = pair;
    p = (Color *)w;
    if (p < end) *p = color;
}

static void span(int x0, int x1, int y, Color color)
{
    if (y < 0 || y >= HEIGHT || x1 <= 0 || x0 >= WIDTH)
        return;
    if (x0 < 0) x0 = 0;
    if (x1 > WIDTH) x1 = WIDTH;
    fill_row(&pixels[y * STRIDE], x0, x1, color);
}

void rect(int x, int y, int w, int h, Color color)
{
    /* Clip once up front: callers such as grid lines pass mostly offscreen rects. */
    int x1 = x + w > WIDTH ? WIDTH : x + w, y1 = y + h > HEIGHT ? HEIGHT : y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    for (int row = y; row < y1 && x < x1; ++row)
        fill_row(&pixels[row * STRIDE], x, x1, color);
}

void copy_row(int from_y, int to_y, int x0, int x1)
{
    if (x0 < 0) x0 = 0;
    if (x1 > WIDTH) x1 = WIDTH;
    if (x0 < x1)
        memcpy(&pixels[to_y * STRIDE + x0], &pixels[from_y * STRIDE + x0],
               (size_t)(x1 - x0) * sizeof(Color));
}

static Color half_tint(Color pixel, Color half)
{
    return (Color)(((pixel & 0xf7deu) >> 1) + half);
}

void half_tint_rect(int x, int y, int w, int h, Color color)
{
    int right = x + w > WIDTH ? WIDTH : x + w;
    int bottom = y + h > HEIGHT ? HEIGHT : y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    /* Clear the low bit of each RGB565 channel before averaging. Masking a
     * pair with 0xf7def7de also clears bit 16, so no bit crosses between the
     * two pixels on the shift, and neither half can carry into the other. */
    Color half = (color & 0xf7deu) >> 1;
    PixelPair half_pair = half | (uint32_t)half << 16;
    for (int row = y; row < bottom; ++row) {
        Color *p = &pixels[row * STRIDE + x], *end = &pixels[row * STRIDE + right];
        if (p < end && ((uintptr_t)p & 2)) { *p = half_tint(*p, half); ++p; }
        PixelPair *pair = (PixelPair *)p;
        for (int n = (int)(end - p) / 2; n > 0; --n, ++pair)
            *pair = ((*pair & 0xf7def7deu) >> 1) + half_pair;
        p = (Color *)pair;
        if (p < end) *p = half_tint(*p, half);
    }
}

void disk(int x, int y, int radius, Color color)
{
    int width = radius;
    for (int dy = 0; dy <= radius; ++dy) {
        while (width * width + dy * dy > radius * radius)
            --width;
        span(x - width, x + width + 1, y + dy, color);
        if (dy)
            span(x - width, x + width + 1, y - dy, color);
    }
}

void disk_texture(int x, int y, int radius, const Color *texels, int side)
{
    if (radius < 1) return;
    int width = radius;
    int diameter = radius * 2 + 1;
    unsigned step = ((unsigned)side << 16) / diameter;
    for (int dy = 0; dy <= radius; ++dy) {
        while (width * width + dy * dy > radius * radius) --width;
        int left = x - width < 0 ? 0 : x - width;
        int right = x + width >= WIDTH ? WIDTH - 1 : x + width;
        for (int sign = 1; sign >= -1; sign -= 2) {
            int row = y + sign * dy;
            if (row >= 0 && row < HEIGHT) {
                const Color *texture_row = texels + (((radius + sign * dy) * step) >> 16) * side;
                Color *dest = pixels + row * STRIDE;
                unsigned u = (left - x + radius) * step;
                for (int px = left; px <= right; ++px, u += step)
                    dest[px] = texture_row[u >> 16];
            }
            if (dy == 0) break;
        }
    }
}

void tile_span(int x0, int x1, int y, const Color *texture_row, int width,
               int texture_x, unsigned step)
{
    if (x0 < 0) x0 = 0;
    if (x1 > WIDTH) x1 = WIDTH;
    if (x0 >= x1) return;
    int period = width << 16;
    int u = (texture_x + (int)(x0 * step)) % period;
    if (u < 0) u += period;
    Color *row = pixels + y * STRIDE;
    for (int x = x0; x < x1; ++x) {
        row[x] = texture_row[u >> 16];
        u += (int)step;
        if (u >= period) u -= period;
    }
}

void light_disk(int x, int y, int radius, Color light)
{
    int r2 = radius * radius;
    int top = y - radius < 0 ? 0 : y - radius;
    int bottom = y + radius >= HEIGHT ? HEIGHT - 1 : y + radius;
    int left = x - radius < 0 ? 0 : x - radius;
    int right = x + radius >= WIDTH ? WIDTH - 1 : x + radius;
    /* 16.16 fixed point: an integer 256 / (r2 + 1) is zero for radius >= 16. */
    unsigned gain = (256u << 16) / (unsigned)(r2 + 1);
    int half = 0;
    for (int py = top; py <= bottom; ++py) {
        Color *row = pixels + py * STRIDE;
        int dy = py - y;
        /* Visit only the part of this row that lies inside the circle. */
        int inside = r2 - dy * dy;
        while (half * half > inside) --half;
        while ((half + 1) * (half + 1) <= inside) ++half;
        int first = x - half > left ? x - half : left;
        int last = x + half < right ? x + half : right;
        for (int px = first; px <= last; ++px) {
            int dx = px - x;
            int remaining = r2 - dx * dx - dy * dy;
            if (remaining <= 0) continue;
            unsigned amount = ((unsigned)remaining * gain) >> 16;
            amount = (amount * amount) >> 8;
            if (!amount) continue; /* the faint rim adds nothing */
            Color base = row[px];
            unsigned r = (base & 31) + (((light & 31) * amount) >> 8);
            unsigned g = ((base >> 5) & 63) + ((((light >> 5) & 63) * amount) >> 8);
            unsigned b = (base >> 11) + (((light >> 11) * amount) >> 8);
            row[px] = (Color)((r > 31 ? 31 : r) | ((g > 63 ? 63 : g) << 5)
                              | ((b > 31 ? 31 : b) << 11));
        }
    }
}

static Color blend_glyph(Color foreground, Color background, unsigned alpha)
{
    unsigned inverse = 15 - alpha;
    unsigned r = ((foreground & 31) * alpha + (background & 31) * inverse + 7) / 15;
    unsigned g = (((foreground >> 5) & 63) * alpha + ((background >> 5) & 63) * inverse + 7) / 15;
    unsigned b = ((foreground >> 11) * alpha + (background >> 11) * inverse + 7) / 15;
    return (Color)(r | (g << 5) | (b << 11));
}

int label_width(int scale, const char *text)
{
    UiFont font = ui_font(scale);
    int width = 0;
    for (; *text; ++text) width += font.glyphs[glyph_index((unsigned char)*text)].advance;
    return width;
}

void label(int x, int y, int scale, Color color, const char *text)
{
    UiFont font = ui_font(scale);
    for (; *text && x < WIDTH; ++text) {
        const UiGlyph *glyph = &font.glyphs[glyph_index((unsigned char)*text)];
        const uint8_t *mask = font.coverage + glyph->offset;
        int left = x < 0 ? -x : 0;
        int right = x + glyph->width > WIDTH ? WIDTH - x : glyph->width;
        for (int row = 0; row < glyph->height; ++row) {
            int py = y + glyph->top + row;
            if (py < 0 || py >= HEIGHT) continue;
            Color *dest = pixels + py * STRIDE;
            for (int col = left; col < right; ++col) {
                unsigned i = row * glyph->width + col;
                unsigned alpha = i % 2 ? mask[i / 2] & 15 : mask[i / 2] >> 4;
                if (alpha == 15) dest[x + col] = color;
                else if (alpha) dest[x + col] = blend_glyph(color, dest[x + col], alpha);
            }
        }
        x += glyph->advance;
    }
}

static void outline(int x, int y, int w, int h, Color color)
{
    rect(x, y, w, 1, color);
    rect(x, y + h - 1, w, 1, color);
    rect(x, y + 1, 1, h - 2, color);
    rect(x + w - 1, y + 1, 1, h - 2, color);
}

static int button_width(Button button)
{
    if (button == BUTTON_START) return 35;
    if (button == BUTTON_DIRECTION) return 29;
    return 13;
}

int button_icon(int x, int y, Button button, Color color)
{
    static const uint16_t shapes[][11] = {
        [BUTTON_CONFIRM] = {0,0,0x303,0x186,0x0cc,0x078,0x078,0x0cc,0x186,0x303,0},
        [BUTTON_BACK] = {0,0,0x0f8,0x18c,0x306,0x202,0x202,0x306,0x18c,0x0f8,0},
        [BUTTON_STICK] = {0,0x0f8,0x104,0x202,0x272,0x2fa,0x2fa,0x272,0x202,0x104,0x0f8},
        [BUTTON_DPAD] = {0x0f8,0x088,0x088,0x38e,0x202,0x202,0x202,0x38e,0x088,0x088,0x0f8},
        [BUTTON_SQUARE] = {0,0x1fc,0x104,0x104,0x104,0x104,0x104,0x104,0x104,0x1fc,0},
        [BUTTON_TRIANGLE] = {0,0x020,0x020,0x050,0x050,0x088,0x088,0x104,0x104,0x3fe,0}
    };

    if (button == BUTTON_DIRECTION) {
        button_icon(x, y, BUTTON_STICK, color);
        button_icon(x + 16, y, BUTTON_DPAD, color);
    } else if (button == BUTTON_START) {
        outline(x, y, 35, 13, color);
        label(x + 3, y + 3, 1, color, "START");
    } else if (button == BUTTON_R || button == BUTTON_L) {
        outline(x, y, 13, 13, color);
        label(x + 4, y + 3, 1, color, button == BUTTON_R ? "R" : "L");
    } else {
        if (button == BUTTON_CONFIRM) color = RGB(112, 174, 255);
        if (button == BUTTON_BACK) color = RGB(255, 102, 122);
        if (button == BUTTON_SQUARE) color = RGB(243, 146, 218);
        if (button == BUTTON_TRIANGLE) color = RGB(105, 231, 161);

        for (int row = 0; row < 11; ++row)
            for (int col = 0; col < 11; ++col)
                if (shapes[button][row] & (1 << (10 - col)))
                    rect(x + col + 1, y + row + 1, 1, 1, color);
    }
    return button_width(button);
}

void prompt(int x, int y, Button button, Color color, const char *action)
{
    int width = button_icon(x, y, button, color);
    label(x + width + 5, y + 3, 1, color, action);
}

void control_guide(int y, const ControlHint *hints, unsigned count)
{
    int x = 8;
    for (unsigned i = 0; i < count; ++i) {
        int width = 4 + button_width(hints[i].button) + 5 + label_width(1, hints[i].action) + 4;
        half_tint_rect(x, y, width, 17, RGB(12, 13, 15));
        prompt(x + 4, y + 2, hints[i].button, UI_TEXT, hints[i].action);
        x += width + 3;
    }
}

void ui_center(int x, int y, int scale, Color color, const char *text)
{
    int width = label_width(scale, text);
    label(x - width / 2, y, scale, color, text);
}

void ui_card(int x, int y, int width, int height, bool focused)
{
    if (focused) {
        rect(x, y, width, height, UI_BORDER);
        rect(x + 1, y + 1, width - 2, height - 2, UI_FOCUS);
    } else {
        rect(x, y, width, height, UI_CARD);
    }
}

static void menu_action(int y, Button button, const char *text, bool focused)
{
    ui_card(129, y, 222, 34, focused);
    button_icon(140, y + 10, button, UI_MUTED);
    ui_center(WIDTH / 2 + 11, y + 10, 2, UI_TEXT, text);
}

void ui_game_menu(const char *game, const char *title, bool paused, bool stats)
{
    rect(0, 0, WIDTH, HEIGHT, UI_BG);
    ui_center(WIDTH / 2, 30, 1, UI_MUTED, game);
    ui_center(WIDTH / 2, 53, 3, UI_TEXT, title);
    menu_action(108, paused ? BUTTON_START : BUTTON_CONFIRM, paused ? "Resume" : "Retry", true);
    if (stats) menu_action(150, BUTTON_TRIANGLE, "Stat build", false);
    menu_action(stats ? 192 : 150, paused ? BUTTON_BACK : BUTTON_START,
                "Game picker", false);
}

