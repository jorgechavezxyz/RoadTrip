#include "arcade.h"
#include <pspdisplay.h>
#include <pspge.h>
#include <pspgu.h>
#include <psputils.h>
#include <string.h>

enum { FRAME_BYTES = STRIDE * HEIGHT * sizeof(Color) };
/* The CPU draws here, and present() has the GPU copy it to video memory. The
 * CPU never writes video memory itself, which emulators may not notice. */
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

/* GPU frames. Between gpu_begin() and present(), drawing calls only record
 * sprites, and the GPU draws them straight into the next frame. The CPU
 * records each frame while the GPU is still drawing the one before. */
enum {
    MASK_SIZE = 64, GLOW_SIZE = 32, WHITE_SIZE = 8, ATLAS_W = 512, ATLAS_H = 256,
    LIST_BYTES = 256 * 1024, MAX_VERTICES = 12288, VRAM_BYTES = 2 * 1024 * 1024
};

typedef struct { float u, v; uint32_t color; float x, y, z; } GpuVertex;

/* Sprites are recorded into a call list, which the GPU only reads once it is
 * complete and flushed from the CPU's cache. Recording a direct list instead
 * would hand every draw call to the GPU through the kernel, which costs more
 * than drawing on the CPU. There are two of each, so one can be recorded
 * while the GPU works through the other. The short direct lists that run them
 * are written through the uncached view of their memory, since the GPU starts
 * reading those while they are being written. */
#define UNCACHED(p) ((void *)((uintptr_t)(p) | 0x40000000u))
static unsigned gpu_lists[2][LIST_BYTES / 4] __attribute__((aligned(16)));
static GpuVertex gpu_pools[2][MAX_VERTICES] __attribute__((aligned(16)));
static unsigned gpu_direct[1024] __attribute__((aligned(16)));
static unsigned gpu_buffer, gpu_used, gpu_drawn;
static GpuVertex *gpu_vertices;
/* gpu_pending: a frame has gone to the GPU but is not on screen yet. */
static bool gpu_open, gpu_pending;

/* Textures live in video memory after the two frames, in the GPU's swizzled
 * layout, where it reads them several times faster than from main memory. */
static unsigned vram_used = 2 * FRAME_BYTES;
static uint32_t texture_scratch[64 * 64] __attribute__((aligned(16)));
static const void *disk_mask, *glow_mask, *white, *atlas;
static uint16_t glyph_u[3][95], glyph_v[3][95];

/* Solid sprites cover what their texture's alpha keeps, blended ones mix by
 * it, and glows add light. */
typedef enum { MODE_SOLID, MODE_BLEND, MODE_GLOW, MODE_UNSET } GpuMode;
typedef struct { const void *texels; int psm, width, height; bool smooth; } GpuTexture;
static GpuTexture gpu_texture;
static GpuMode gpu_mode;

#ifdef PERF_HUD
#include <pspkernel.h>
uint32_t present_us;
static volatile uint32_t gpu_kicked, gpu_finished;
static void gpu_finish_callback(int id)
{
    (void)id;
    gpu_finished = sceKernelGetSystemTimeLow();
}
#endif

static bool inside_circle(int x, int y, int side)
{
    int dx = 2 * x + 1 - side, dy = 2 * y + 1 - side;
    return dx * dx + dy * dy <= side * side;
}

static uint32_t gpu_color(Color color)
{
    unsigned r = color & 31, g = (color >> 5) & 63, b = color >> 11;
    return 0xff000000u | (b << 3 | b >> 2) << 16 | (g << 2 | g >> 4) << 8 | (r << 3 | r >> 2);
}

static void gpu_target(void)
{
    sceGuDrawBufferList(GU_PSM_5650, (void *)(page * FRAME_BYTES), STRIDE);
}

/* Copy a texture into video memory, swizzled: 16 bytes by 8 rows per block.
 * Rows are a multiple of 16 bytes and the height a multiple of 8. */
static const void *upload(const void *texels, unsigned row_bytes, unsigned height)
{
    if (row_bytes * height > VRAM_BYTES - vram_used) return NULL;
    char *vram = (char *)sceGeEdramGetAddr() + vram_used;
    uint32_t *out = UNCACHED(vram);
    const uint32_t *in = texels;
    unsigned row_words = row_bytes / 4;
    for (unsigned y = 0; y < height; ++y)
        for (unsigned x = 0; x < row_words; x += 4) {
            uint32_t *block = out + ((y / 8) * (row_words / 4) + x / 4) * 32 + (y % 8) * 4;
            for (int i = 0; i < 4; ++i) block[i] = in[y * row_words + x + i];
        }
    vram_used += row_bytes * height;
    return vram;
}

static void build_atlas(uint16_t *texels)
{
    int x = 0, y = 0, shelf = 0;
    memset(texels, 0, ATLAS_W * ATLAS_H * sizeof(*texels));
    for (int scale = 1; scale <= 3; ++scale) {
        UiFont font = ui_font(scale);
        for (int g = 0; g < 95; ++g) {
            const UiGlyph *glyph = &font.glyphs[g];
            const uint8_t *mask = font.coverage + glyph->offset;
            if (x + glyph->width > ATLAS_W) { x = 0; y += shelf; shelf = 0; }
            glyph_u[scale - 1][g] = (uint16_t)x;
            glyph_v[scale - 1][g] = (uint16_t)y;
            for (int row = 0; row < glyph->height; ++row) {
                for (int col = 0; col < glyph->width; ++col) {
                    unsigned i = row * glyph->width + col;
                    unsigned alpha = i % 2 ? mask[i / 2] & 15 : mask[i / 2] >> 4;
                    texels[(y + row) * ATLAS_W + x + col] = (uint16_t)(alpha << 12 | 0x0fff);
                }
            }
            x += glyph->width + 1;
            if (glyph->height + 1 > shelf) shelf = glyph->height + 1;
        }
    }
}

void draw_init(void)
{
    sceDisplaySetMode(0, WIDTH, HEIGHT);
    uint16_t *mask = (uint16_t *)texture_scratch;
    for (int y = 0; y < MASK_SIZE; ++y)
        for (int x = 0; x < MASK_SIZE; ++x)
            mask[y * MASK_SIZE + x] = inside_circle(x, y, MASK_SIZE) ? 0xffff : 0x7fff;
    disk_mask = upload(mask, MASK_SIZE * 2, MASK_SIZE);
    for (int y = 0; y < GLOW_SIZE; ++y) {
        for (int x = 0; x < GLOW_SIZE; ++x) {
            int dx = 2 * x + 1 - GLOW_SIZE, dy = 2 * y + 1 - GLOW_SIZE;
            float fade = 1.0f - (float)(dx * dx + dy * dy) / (GLOW_SIZE * GLOW_SIZE);
            unsigned alpha = fade > 0 ? (unsigned)(255 * fade * fade) : 0;
            texture_scratch[y * GLOW_SIZE + x] = alpha << 24 | 0xffffff;
        }
    }
    glow_mask = upload(texture_scratch, GLOW_SIZE * 4, GLOW_SIZE);
    for (int i = 0; i < WHITE_SIZE * WHITE_SIZE; ++i) mask[i] = 0xffff;
    white = upload(mask, WHITE_SIZE * 2, WHITE_SIZE);
    /* The frame buffer is free until the first frame: build the atlas there. */
    build_atlas(pixels);
    atlas = upload(pixels, ATLAS_W * 2, ATLAS_H);

    sceGuInit();
#ifdef PERF_HUD
    sceGuSetCallback(GU_CALLBACK_FINISH, gpu_finish_callback);
#endif
    sceGuStart(GU_DIRECT, UNCACHED(gpu_direct));
    sceGuDrawBuffer(GU_PSM_5650, (void *)0, STRIDE);
    sceGuOffset(2048 - WIDTH / 2, 2048 - HEIGHT / 2);
    sceGuViewport(2048, 2048, WIDTH, HEIGHT);
    sceGuScissor(0, 0, WIDTH, HEIGHT);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDepthMask(GU_TRUE);
    sceGuShadeModel(GU_FLAT);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    /* Disk textures leave a transparent border, so repeating is harmless. */
    sceGuTexWrap(GU_REPEAT, GU_REPEAT);
    sceGuEnable(GU_ALPHA_TEST);
    sceGuFinish();
    sceGuSync(0, 0);
}

const void *make_disk_image(const Color *texels, int side)
{
    if (!texels || side < 8 || side > MASK_SIZE || (side & (side - 1))) return NULL;
    uint16_t *image = (uint16_t *)texture_scratch;
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            Color c = texels[y * side + x];
            image[y * side + x] = (uint16_t)((c & 31) | ((c >> 6) & 31) << 5 | (c >> 11) << 10
                                             | inside_circle(x, y, side) << 15);
        }
    }
    return upload(image, (unsigned)side * 2, (unsigned)side);
}

const void *make_texture(const Color *texels, int width, int height)
{
    if (!texels || ((uintptr_t)texels & 3) || width < 8 || width > 512 ||
        height < 8 || height > 512 || (width & (width - 1)) ||
        (height & (height - 1))) return NULL;
    return upload(texels, (unsigned)width * 2, (unsigned)height);
}

static void gpu_flush(void)
{
    if (gpu_used == gpu_drawn) return;
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                   (int)(gpu_used - gpu_drawn), 0, &gpu_vertices[gpu_drawn]);
    gpu_drawn = gpu_used;
}

void gpu_begin(void)
{
    sceGuStart(GU_CALL, gpu_lists[gpu_buffer]);
    gpu_target();
    gpu_vertices = gpu_pools[gpu_buffer];
    gpu_used = gpu_drawn = 0;
    gpu_texture.texels = 0;
    gpu_mode = MODE_UNSET;
    gpu_open = true;
}

static void gpu_use(GpuTexture texture, GpuMode mode)
{
    if (texture.texels != gpu_texture.texels) {
        gpu_flush();
        gpu_texture = texture;
        sceGuTexMode(texture.psm, 0, 0, 1);
        sceGuTexImage(0, texture.width, texture.height, texture.width, texture.texels);
        sceGuTexFilter(texture.smooth ? GU_LINEAR : GU_NEAREST, texture.smooth ? GU_LINEAR : GU_NEAREST);
    }
    if (mode != gpu_mode) {
        gpu_flush();
        gpu_mode = mode;
        sceGuAlphaFunc(GU_GREATER, mode == MODE_SOLID ? 0x7f : 0, 0xff);
        if (mode == MODE_SOLID) {
            sceGuDisable(GU_BLEND);
        } else {
            sceGuEnable(GU_BLEND);
            sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, mode == MODE_GLOW ? GU_FIX : GU_ONE_MINUS_SRC_ALPHA,
                           0, 0xffffff);
        }
    }
}

/* Draw [x0, x1) x [y0, y1) with texture coordinates running from (u0, v0) to
 * (u1, v1), in texels, clipped to the screen. */
static void gpu_sprite(float x0, float y0, float x1, float y1,
                       float u0, float v0, float u1, float v1, uint32_t color)
{
    if (x0 < 0) { u0 -= x0 * (u1 - u0) / (x1 - x0); x0 = 0; }
    if (y0 < 0) { v0 -= y0 * (v1 - v0) / (y1 - y0); y0 = 0; }
    if (x1 > WIDTH) { u1 -= (x1 - WIDTH) * (u1 - u0) / (x1 - x0); x1 = WIDTH; }
    if (y1 > HEIGHT) { v1 -= (y1 - HEIGHT) * (v1 - v0) / (y1 - y0); y1 = HEIGHT; }
    /* A frame that runs out of room drops what does not fit. */
    if (!(x0 < x1 && y0 < y1) || gpu_used + 2 > MAX_VERTICES
        || sceGuCheckList() > LIST_BYTES - 1024)
        return;
    GpuVertex *v = &gpu_vertices[gpu_used];
    v[0] = (GpuVertex){u0, v0, color, x0, y0, 0};
    v[1] = (GpuVertex){u1, v1, color, x1, y1, 0};
    gpu_used += 2;
}

void gpu_triangles(const DrawTriangleBatch *batches, unsigned count)
{
    if (!gpu_open || !count) return;
    gpu_use((GpuTexture){white, GU_PSM_4444, WHITE_SIZE, WHITE_SIZE, false}, MODE_SOLID);
    gpu_flush();
    sceGuDisable(GU_TEXTURE_2D);
    sceGuShadeModel(GU_SMOOTH);
    for (unsigned i = 0; i < count; ++i) {
        if (!batches[i].count) continue;
        sceGuDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                       (int)(batches[i].count * 3), 0, batches[i].triangles);
    }
    sceGuEnable(GU_TEXTURE_2D);
    sceGuShadeModel(GU_FLAT);
}

void gpu_textured_quads(const void *texture, int width, int height,
                        const DrawTexturedQuad *quads, unsigned count)
{
    if (!gpu_open || !texture || !count || count > (MAX_VERTICES - gpu_used) / 6 ||
        sceGuCheckList() > LIST_BYTES - 1024) return;
    gpu_use((GpuTexture){texture, GU_PSM_5650, width, height, true}, MODE_SOLID);
    gpu_flush();
    unsigned first = gpu_used;
    static const uint8_t corners[] = {0, 1, 2, 0, 2, 3};
    for (unsigned i = 0; i < count; ++i) {
        const DrawTexturedQuad *quad = &quads[i];
        for (unsigned j = 0; j < 6; ++j) {
            unsigned k = corners[j];
            float u = quad->u + (k == 1 || k == 2 ? quad->width - .5f : .5f);
            float v = quad->v + (k >= 2 ? quad->height - .5f : .5f);
            DrawPoint p = quad->corners[k];
            gpu_vertices[gpu_used++] = (GpuVertex){u, v, 0xffffffff, p.x, p.y, 0};
        }
    }
    sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                   (int)(gpu_used - first), 0, &gpu_vertices[first]);
    gpu_drawn = gpu_used;
}

/* Cover the pixels of a disk of the given radius centred on pixel (x, y) with
 * the current texture, whose inscribed circle lands on a radius of reach. */
static void gpu_disk_sprite(int x, int y, int radius, float reach, int side, uint32_t color)
{
    float half = side * 0.5f * (radius + 0.5f) / reach;
    gpu_sprite(x - radius, y - radius, x + radius + 1, y + radius + 1,
               side * 0.5f - half, side * 0.5f - half, side * 0.5f + half, side * 0.5f + half, color);
}

void disk_image(int x, int y, int radius, const void *image, int side)
{
    if (!gpu_open || !image || radius < 1) return;
    gpu_use((GpuTexture){image, GU_PSM_5551, side, side, false}, MODE_SOLID);
    gpu_disk_sprite(x, y, radius, radius + 0.3f, side, 0xffffffffu);
}

void texture_rect(int x0, int y0, int x1, int y1, const void *texture, int width, int height,
                  float u0, float v0, float u1, float v1)
{
    if (!gpu_open || !texture) return;
    gpu_use((GpuTexture){texture, GU_PSM_5650, width, height, false}, MODE_SOLID);
    gpu_sprite(x0, y0, x1, y1, u0, v0, u1, v1, 0xffffffffu);
}

static void show(unsigned shown_page)
{
    sceDisplaySetFrameBuf((void *)(0x44000000u + shown_page * FRAME_BYTES), STRIDE,
                          PSP_DISPLAY_PIXEL_FORMAT_565, PSP_DISPLAY_SETBUF_NEXTFRAME);
}

/* Wait for the frame the GPU is drawing and show it from the next vblank. */
static void gpu_wait(void)
{
    if (!gpu_pending) return;
    sceGuSync(0, 0);
#ifdef PERF_HUD
    present_us = gpu_finished - gpu_kicked;
#endif
    show(page ^ 1);
    gpu_pending = false;
}

void present(void)
{
    if (gpu_open) {
        gpu_flush();
        sceGuFinish();
        sceKernelDcacheWritebackAll();
        gpu_open = false;
        gpu_wait();
        sceDisplayWaitVblankStart();
        /* The page this frame was recorded for left the screen at that vblank. */
        sceGuStart(GU_DIRECT, UNCACHED(gpu_direct));
        sceGuCallList(gpu_lists[gpu_buffer]);
#ifdef PERF_HUD
        gpu_kicked = sceKernelGetSystemTimeLow();
#endif
        sceGuFinish();
        gpu_pending = true;
        gpu_buffer ^= 1;
        page ^= 1;
        return;
    }
    if (gpu_pending) {
        gpu_wait();
        sceDisplayWaitVblankStart();
    }
#ifdef PERF_HUD
    uint32_t start = sceKernelGetSystemTimeLow();
#endif
    sceKernelDcacheWritebackAll();
    sceGuStart(GU_DIRECT, UNCACHED(gpu_direct));
    gpu_target();
    sceGuCopyImage(GU_PSM_5650, 0, 0, WIDTH, HEIGHT, STRIDE, pixels, 0, 0, STRIDE,
                   (char *)sceGeEdramGetAddr() + page * FRAME_BYTES);
    sceGuFinish();
    sceGuSync(0, 0);
#ifdef PERF_HUD
    present_us = sceKernelGetSystemTimeLow() - start;
#endif
    show(page);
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
    if (gpu_open) {
        gpu_use((GpuTexture){white, GU_PSM_4444, WHITE_SIZE, WHITE_SIZE, false}, MODE_SOLID);
        gpu_sprite(x, y, x + w, y + h, 0, 0, 1, 1, gpu_color(color));
        return;
    }
    /* Clip once up front: callers such as grid lines pass mostly offscreen rects. */
    int x1 = x + w > WIDTH ? WIDTH : x + w, y1 = y + h > HEIGHT ? HEIGHT : y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    for (int row = y; row < y1 && x < x1; ++row)
        fill_row(&pixels[row * STRIDE], x, x1, color);
}

void blit_cpu_image(int x, int y, int w, int h, const Color *source)
{
    if (gpu_open || x < 0 || y < 0 || w <= 0 || h <= 0 ||
        w > WIDTH - x || h > HEIGHT - y) return;
    for (int row = 0; row < h; ++row)
        memcpy(&pixels[(y + row) * STRIDE + x], &source[row * w], (size_t)w * sizeof(Color));
}

static Color half_tint(Color pixel, Color half)
{
    return (Color)(((pixel & 0xf7deu) >> 1) + half);
}

void half_tint_rect(int x, int y, int w, int h, Color color)
{
    if (gpu_open) {
        gpu_use((GpuTexture){white, GU_PSM_4444, WHITE_SIZE, WHITE_SIZE, false}, MODE_BLEND);
        gpu_sprite(x, y, x + w, y + h, 0, 0, 1, 1, (gpu_color(color) & 0xffffff) | 0x80000000u);
        return;
    }
    int right = x + w > WIDTH ? WIDTH : x + w;
    int bottom = y + h > HEIGHT ? HEIGHT : y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= right || y >= bottom) return;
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
    if (gpu_open) {
        if (radius < 0) return;
        gpu_use((GpuTexture){disk_mask, GU_PSM_5551, MASK_SIZE, MASK_SIZE, false}, MODE_SOLID);
        gpu_disk_sprite(x, y, radius, radius + 0.3f, MASK_SIZE, gpu_color(color));
        return;
    }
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

void light_disk(int x, int y, int radius, Color light)
{
    if (gpu_open) {
        if (radius < 1) return;
        gpu_use((GpuTexture){glow_mask, GU_PSM_8888, GLOW_SIZE, GLOW_SIZE, true}, MODE_GLOW);
        gpu_disk_sprite(x, y, radius, (float)radius, GLOW_SIZE, gpu_color(light));
        return;
    }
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
    if (gpu_open) {
        int f = scale <= 1 ? 0 : scale == 2 ? 1 : 2;
        uint32_t tint = gpu_color(color);
        gpu_use((GpuTexture){atlas, GU_PSM_4444, ATLAS_W, ATLAS_H, false}, MODE_BLEND);
        for (; *text; ++text) {
            unsigned g = glyph_index((unsigned char)*text);
            const UiGlyph *glyph = &font.glyphs[g];
            int top = y + glyph->top, u = glyph_u[f][g], v = glyph_v[f][g];
            if (glyph->width && glyph->height)
                gpu_sprite(x, top, x + glyph->width, top + glyph->height,
                           u, v, u + glyph->width, v + glyph->height, tint);
            x += glyph->advance;
        }
        return;
    }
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

void outline(int x, int y, int w, int h, Color color)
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

static void button_symbol(int x, int y, Button button, Color color, int scale)
{
    static const uint16_t shapes[][11] = {
        [BUTTON_CONFIRM] = {0,0,0x303,0x186,0x0cc,0x078,0x078,0x0cc,0x186,0x303,0},
        [BUTTON_BACK] = {0,0,0x0f8,0x18c,0x306,0x202,0x202,0x306,0x18c,0x0f8,0},
        [BUTTON_STICK] = {0,0x0f8,0x104,0x202,0x272,0x2fa,0x2fa,0x272,0x202,0x104,0x0f8},
        [BUTTON_DPAD] = {0x0f8,0x088,0x088,0x38e,0x202,0x202,0x202,0x38e,0x088,0x088,0x0f8},
        [BUTTON_SQUARE] = {0,0x1fc,0x104,0x104,0x104,0x104,0x104,0x104,0x104,0x1fc,0},
        [BUTTON_TRIANGLE] = {0,0x020,0x020,0x050,0x050,0x088,0x088,0x104,0x104,0x3fe,0}
    };

    unsigned arms = 0;
    if (button >= BUTTON_DPAD_LEFT) {
        static const unsigned directions[] = {1, 2, 4, 8, 3, 12};
        arms = directions[button - BUTTON_DPAD_LEFT];
        button = BUTTON_DPAD;
    }
    if (button == BUTTON_DPAD) {
        Color highlight = RGB(112,174,255);
        if (arms & 1) rect(x + scale, y + 4 * scale, 3 * scale, 3 * scale, highlight);
        if (arms & 2) rect(x + 7 * scale, y + 4 * scale, 3 * scale, 3 * scale, highlight);
        if (arms & 4) rect(x + 4 * scale, y + scale, 3 * scale, 3 * scale, highlight);
        if (arms & 8) rect(x + 4 * scale, y + 7 * scale, 3 * scale, 3 * scale, highlight);
    }

    if (button == BUTTON_CONFIRM) color = RGB(112, 174, 255);
    if (button == BUTTON_BACK) color = RGB(255, 102, 122);
    if (button == BUTTON_SQUARE) color = RGB(243, 146, 218);
    if (button == BUTTON_TRIANGLE) color = RGB(105, 231, 161);

    for (int row = 0; row < 11; ++row)
        for (int col = 0; col < 11; ++col)
            if (shapes[button][row] & (1 << (10 - col)))
                rect(x + col * scale, y + row * scale, scale, scale, color);
}

int button_icon(int x, int y, Button button, Color color)
{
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
        button_symbol(x + 1, y + 1, button, color, 1);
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
    int width = 0;
    for (unsigned i = 0; i < count; ++i)
        width += button_width(hints[i].button) + 5 + label_width(1, hints[i].action) + 18;
    int x = (WIDTH - width + 18) / 2;
    rect(16, y - 6, WIDTH - 32, 1, UI_BORDER);
    for (unsigned i = 0; i < count; ++i) {
        prompt(x, y, hints[i].button, UI_MUTED, hints[i].action);
        x += button_width(hints[i].button) + 5 + label_width(1, hints[i].action) + 18;
    }
}

void gameplay_guide(int y, const ControlHint *hints, unsigned count)
{
    int width = 6;
    for (unsigned i = 0; i < count; ++i)
        width += button_width(hints[i].button) + label_width(1, hints[i].action) + 7;
    half_tint_rect(8, y, width, 15, RGB(12, 13, 15));
    int x = 12;
    for (unsigned i = 0; i < count; ++i) {
        int icon = button_icon(x, y + 1, hints[i].button, UI_TEXT);
        label(x + icon + 2, y + 4, 1, UI_TEXT, hints[i].action);
        x += icon + label_width(1, hints[i].action) + 7;
    }
}

void ui_center(int x, int y, int scale, Color color, const char *text)
{
    int width = label_width(scale, text);
    label(x - width / 2, y, scale, color, text);
}

void ui_panel(int x, int y, int width, int height)
{
    rect(x + 1, y, width - 2, height, UI_CARD);
    rect(x, y + 1, width, height - 2, UI_CARD);
    rect(x + 2, y, width - 4, 1, UI_BORDER);
}

void ui_card(int x, int y, int width, int height, bool focused)
{
    Color fill = focused ? UI_FOCUS : UI_CARD;
    rect(x + 1, y, width - 2, height, fill);
    rect(x, y + 1, width, height - 2, fill);
    if (focused) {
        rect(x + 2, y, width - 4, 1, UI_BORDER);
        rect(x + 1, y + 2, 2, height - 4, UI_ACCENT);
    }
}

void ui_action(int x, int y, int width, int height, const char *text, Button button, bool focused)
{
    bool large = height >= 32;
    int badge_width = large ? 44 : 21;
    int badge_height = large ? 26 : 19;
    int badge_x = x + width - badge_width - 8;
    int badge_y = y + (height - badge_height) / 2;
    ui_card(x, y, width, height, focused);
    label(x + 10, y + (height - (large ? 16 : 8)) / 2, large ? 2 : 1,
          focused ? UI_TEXT : UI_MUTED, text);
    rect(badge_x, badge_y, badge_width, badge_height, UI_BG);
    if (large && button != BUTTON_START) {
        int glyph_y = badge_y + (badge_height - 22) / 2;
        if (button == BUTTON_CONFIRM) --glyph_y;
        button_symbol(badge_x + (badge_width - 22) / 2, glyph_y, button, UI_TEXT, 2);
    } else {
        button_icon(badge_x + (badge_width - button_width(button)) / 2,
                    badge_y + (badge_height - 13) / 2, button, UI_TEXT);
    }
}

void ui_game_menu(const char *game, const char *title, bool paused, bool stats, MenuAction focus)
{
    const int x = 115, width = 250;
    rect(0, 0, WIDTH, HEIGHT, UI_BG);
    ui_center(WIDTH / 2, 27, 1, UI_MUTED, game);
    ui_center(WIDTH / 2, 44, 3, UI_TEXT, title);
    rect(WIDTH / 2 - 12, 84, 24, 2, UI_ACCENT);
    ui_action(x, 103, width, 34, paused ? "Resume" : "Retry",
              paused ? BUTTON_START : BUTTON_CONFIRM, focus == MENU_PRIMARY);
    if (stats) ui_action(x, 142, width, 34, "Stat build", BUTTON_TRIANGLE, focus == MENU_STATS);
    ui_action(x, stats ? 181 : 142, width, 34, UI_RETURN_TO_TITLE,
              BUTTON_BACK, focus == MENU_PICKER);
    control_guide(237, (const ControlHint[]){
        {BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_CONFIRM, "Select"}
    }, 2);
}
