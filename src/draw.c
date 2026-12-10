#include "arcade.h"
#include "celebrate.h"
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
#include "ui_icon_data.h"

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
/* Filter magnified disks this frame (off at the start of every frame). */
static bool filter_disks;

/* Textures live in video memory after the two frames, in the GPU's swizzled
 * layout, where it reads them several times faster than from main memory. */
static unsigned vram_used = 2 * FRAME_BYTES;
static uint32_t texture_scratch[64 * 64] __attribute__((aligned(16)));
static const void *disk_mask, *glow_mask, *white, *atlas;
static uint16_t glyph_u[3][95], glyph_v[3][95];
enum { ICON_ATLAS_W = 256, ICON_ATLAS_H = 128 };
static const void *icon_atlas;
static uint16_t icon_u[ICON_COUNT], icon_v[ICON_COUNT];

static unsigned icon_alpha(const UiIconMask *m, unsigned i)
{
    const uint8_t *p = ui_icon_coverage + m->offset;
    return i % 2 ? p[i / 2] & 15 : p[i / 2] >> 4;
}

/* Shelf-pack the icon masks, white with coverage as alpha. False if they do not fit. */
static bool build_icon_atlas(uint16_t *texels)
{
    int x = 0, y = 0, shelf = 0;
    memset(texels, 0, ICON_ATLAS_W * ICON_ATLAS_H * sizeof(*texels));
    for (unsigned id = 0; id < ICON_COUNT; ++id) {
        const UiIconMask *m = &ui_icon_masks[id];
        if (x + m->width > ICON_ATLAS_W) { x = 0; y += shelf; shelf = 0; }
        if (y + m->height > ICON_ATLAS_H) return false;
        icon_u[id] = (uint16_t)x;
        icon_v[id] = (uint16_t)y;
        for (int row = 0; row < m->height; ++row)
            for (int col = 0; col < m->width; ++col)
                texels[(y + row) * ICON_ATLAS_W + x + col] =
                    (uint16_t)(icon_alpha(m, (unsigned)(row * m->width + col)) << 12 | 0x0fff);
        x += m->width + 1;
        if (m->height + 1 > shelf) shelf = m->height + 1;
    }
    return true;
}

/* Solid sprites cover what their texture's alpha keeps, blended ones mix by
 * it, and glows add light. */
typedef enum { MODE_SOLID, MODE_BLEND, MODE_GLOW, MODE_UNSET } GpuMode;
typedef struct { const void *texels; int psm, width, height; bool smooth; const void *clut; } GpuTexture;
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
    if (build_icon_atlas(pixels)) icon_atlas = upload(pixels, ICON_ATLAS_W * 2, ICON_ATLAS_H);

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

const void *make_indexed_texture(const uint8_t *indices, int width, int height)
{
    if (!indices || ((uintptr_t)indices & 15) || width < 16 || width > 512 ||
        height < 8 || height > 512 || (width & (width - 1)) ||
        (height & (height - 1))) return NULL;
    return upload(indices, (unsigned)width, (unsigned)height);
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
    filter_disks = false;
    gpu_open = true;
}

static void gpu_use(GpuTexture texture, GpuMode mode)
{
    if (texture.texels != gpu_texture.texels || texture.smooth != gpu_texture.smooth) {
        gpu_flush();
        gpu_texture = texture;
        if (texture.clut) {
            sceGuClutMode(GU_PSM_8888, 0, 0xff, 0);
            sceGuClutLoad(256 / 8, texture.clut);
        }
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
    /* Each batch adds a few commands: stop short of overflowing the list. */
    if (!gpu_open || !count || sceGuCheckList() > LIST_BYTES - 1024 - 64 * (int)count) return;
    gpu_use((GpuTexture){white, GU_PSM_4444, WHITE_SIZE, WHITE_SIZE, false, NULL}, MODE_SOLID);
    gpu_flush();
    sceGuDisable(GU_TEXTURE_2D);
    sceGuShadeModel(GU_SMOOTH);
    unsigned blend = BATCH_SOLID;
    for (unsigned i = 0; i < count; ++i) {
        if (!batches[i].count) continue;
        if (batches[i].blend != blend) {
            blend = batches[i].blend;
            if (blend == BATCH_SOLID) {
                sceGuDisable(GU_BLEND);
                sceGuAlphaFunc(GU_GREATER, 0x7f, 0xff);
            } else {
                sceGuEnable(GU_BLEND);
                sceGuAlphaFunc(GU_GREATER, 0, 0xff);
                sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, blend == BATCH_ADD ? GU_FIX : GU_ONE_MINUS_SRC_ALPHA,
                               0, 0xffffff);
            }
        }
        sceGuDrawArray(GU_TRIANGLES, GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D,
                       (int)(batches[i].count * 3), 0, batches[i].triangles);
    }
    if (blend != BATCH_SOLID) {
        /* leave the state as gpu_use() set it for solid drawing */
        sceGuDisable(GU_BLEND);
        sceGuAlphaFunc(GU_GREATER, 0x7f, 0xff);
    }
    sceGuEnable(GU_TEXTURE_2D);
    sceGuShadeModel(GU_FLAT);
}

void gpu_textured_quads(const void *texture, int width, int height,
                        const DrawTexturedQuad *quads, unsigned count)
{
    if (!gpu_open || !texture || !count || count > (MAX_VERTICES - gpu_used) / 6 ||
        sceGuCheckList() > LIST_BYTES - 1024) return;
    gpu_use((GpuTexture){texture, GU_PSM_5650, width, height, true, NULL}, MODE_SOLID);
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

static ScePspFMatrix4 scene_matrix(const float m[16])
{
    ScePspFMatrix4 out;
    memcpy(&out, m, sizeof(out));
    return out;
}

void gpu_scene_begin(const float projection[16], const float view[16])
{
    if (!gpu_open) return;
    gpu_flush();
    ScePspFMatrix4 p = scene_matrix(projection), v = scene_matrix(view);
    static const float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    ScePspFMatrix4 m = scene_matrix(identity);
    sceGuSetMatrix(GU_PROJECTION, &p);
    sceGuSetMatrix(GU_VIEW, &v);
    sceGuSetMatrix(GU_MODEL, &m);
    sceGuDepthRange(65535, 0);
    sceGuTexScale(1.0f, 1.0f);
    sceGuTexOffset(0.0f, 0.0f);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuShadeModel(GU_SMOOTH);
}

void gpu_scene_triangles(SceneTexture texture, SceneBlend blend, const SceneVertex *vertices, unsigned count)
{
    if (!gpu_open || !texture.texels || !count || count > MAX_VERTICES - gpu_used ||
        sceGuCheckList() > LIST_BYTES - 1024) return;
    gpu_use((GpuTexture){texture.texels, texture.clut ? GU_PSM_T8 : GU_PSM_5650, texture.width,
                         texture.height, true, texture.clut},
            blend == SCENE_ADD ? MODE_GLOW : blend == SCENE_BLEND ? MODE_BLEND : MODE_SOLID);
    gpu_flush();
    _Static_assert(sizeof(SceneVertex) == sizeof(GpuVertex), "scene vertices match the pool");
    memcpy(&gpu_vertices[gpu_used], vertices, count * sizeof(*vertices));
    sceGuDrawArray(GU_TRIANGLES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D,
                   (int)count, 0, &gpu_vertices[gpu_used]);
    gpu_used += count;
    gpu_drawn = gpu_used;
}

void gpu_scene_end(void)
{
    if (!gpu_open) return;
    gpu_flush();
    sceGuShadeModel(GU_FLAT);
    sceGuDisable(GU_CLIP_PLANES);
}

/* Cover the pixels of a disk of the given radius centred on pixel (x, y) with
 * the current texture, whose inscribed circle lands on a radius of reach. */
static void gpu_disk_sprite(int x, int y, int radius, float reach, int side, uint32_t color)
{
    float half = side * 0.5f * (radius + 0.5f) / reach;
    gpu_sprite(x - radius, y - radius, x + radius + 1, y + radius + 1,
               side * 0.5f - half, side * 0.5f - half, side * 0.5f + half, side * 0.5f + half, color);
}

void gpu_filter_disks(bool on) { filter_disks = on; }

void disk_image(int x, int y, int radius, const void *image, int side)
{
    if (!gpu_open || !image || radius < 1) return;
    gpu_use((GpuTexture){image, GU_PSM_5551, side, side, filter_disks && radius > side * 5 / 8, NULL}, MODE_SOLID);
    gpu_disk_sprite(x, y, radius, radius + 0.3f, side, 0xffffffffu);
}

void texture_rect(int x0, int y0, int x1, int y1, const void *texture, int width, int height,
                  float u0, float v0, float u1, float v1)
{
    if (!gpu_open || !texture) return;
    gpu_use((GpuTexture){texture, GU_PSM_5650, width, height, false, NULL}, MODE_SOLID);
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
        gpu_use((GpuTexture){white, GU_PSM_4444, WHITE_SIZE, WHITE_SIZE, false, NULL}, MODE_SOLID);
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
        gpu_use((GpuTexture){white, GU_PSM_4444, WHITE_SIZE, WHITE_SIZE, false, NULL}, MODE_BLEND);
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
        /* Magnified, nearest sampling shows stair steps. Filtered,
         * the mask's alpha ramps across the edge and the alpha test cuts a smooth circle. */
        gpu_use((GpuTexture){disk_mask, GU_PSM_5551, MASK_SIZE, MASK_SIZE, filter_disks && radius > MASK_SIZE * 5 / 8, NULL}, MODE_SOLID);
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
        gpu_use((GpuTexture){glow_mask, GU_PSM_8888, GLOW_SIZE, GLOW_SIZE, true, NULL}, MODE_GLOW);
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
        gpu_use((GpuTexture){atlas, GU_PSM_4444, ATLAS_W, ATLAS_H, false, NULL}, MODE_BLEND);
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

/* ---- Button prompt icons ----
 * Each icon is a stack of antialiased masks from ui_icon_data.h (made by
 * tools/make_ui_icons.swift), tinted here: a dark disc with a rim and a
 * coloured symbol for the face buttons, and likewise for the rest. */

#define ICON(large, name) ((large) ? ICON_L_##name : ICON_S_##name)

static const Color icon_rim = RGB(104, 114, 130), icon_fill = RGB(32, 37, 46), icon_ink = RGB(232, 236, 242);

static void icon_layer(int x, int y, unsigned id, Color color)
{
    const UiIconMask *m = &ui_icon_masks[id];
    if (gpu_open) {
        if (!icon_atlas) return;
        gpu_use((GpuTexture){icon_atlas, GU_PSM_4444, ICON_ATLAS_W, ICON_ATLAS_H, false, NULL}, MODE_BLEND);
        gpu_sprite(x, y, x + m->width, y + m->height, icon_u[id], icon_v[id],
                   icon_u[id] + m->width, icon_v[id] + m->height, gpu_color(color));
        return;
    }
    for (int row = 0; row < m->height; ++row) {
        int py = y + row;
        if (py < 0 || py >= HEIGHT) continue;
        Color *dest = pixels + py * STRIDE;
        for (int col = 0; col < m->width; ++col) {
            int px = x + col;
            if (px < 0 || px >= WIDTH) continue;
            unsigned alpha = icon_alpha(m, (unsigned)(row * m->width + col));
            if (alpha == 15) dest[px] = color;
            else if (alpha) dest[px] = blend_glyph(color, dest[px], alpha);
        }
    }
}

static int button_width_sized(Button button, bool large)
{
    if (button == BUTTON_START) return ui_icon_masks[ICON_S_PILL_RIM].width;
    if (button == BUTTON_SELECT) return label_width(1, "SELECT") + 4;
    if (button == BUTTON_R || button == BUTTON_L) return ui_icon_masks[ICON(large, SHOULDER_RIM)].width;
    int side = ui_icon_masks[ICON(large, FACE_RIM)].width;
    if (button == BUTTON_DIRECTION) return side * 2 + 3;
    return side;
}

int button_width(Button button) { return button_width_sized(button, false); }

/* Draw a button at (x, y), top left; returns its width. */
static int draw_button(int x, int y, Button button, bool large)
{
    static const Color symbols[] = {
        [BUTTON_CONFIRM] = RGB(126, 180, 255), [BUTTON_BACK] = RGB(255, 112, 128),
        [BUTTON_SQUARE] = RGB(240, 152, 214), [BUTTON_TRIANGLE] = RGB(102, 224, 166),
    };
    switch (button) {
    case BUTTON_CONFIRM: case BUTTON_BACK: case BUTTON_SQUARE: case BUTTON_TRIANGLE: {
        unsigned symbol = button == BUTTON_CONFIRM ? ICON(large, CROSS) : button == BUTTON_BACK ? ICON(large, CIRCLE) :
                          button == BUTTON_SQUARE ? ICON(large, SQUARE) : ICON(large, TRIANGLE);
        icon_layer(x, y, ICON(large, FACE_RIM), icon_rim);
        icon_layer(x, y, ICON(large, FACE_FILL), icon_fill);
        icon_layer(x, y, symbol, symbols[button]);
        break;
    }
    case BUTTON_START: {
        int w = ui_icon_masks[ICON_S_PILL_RIM].width, h = ui_icon_masks[ICON_S_PILL_RIM].height;
        if (large) y += (ui_icon_masks[ICON_L_FACE_RIM].height - h) / 2;
        icon_layer(x, y, ICON_S_PILL_RIM, icon_rim);
        icon_layer(x, y, ICON_S_PILL_FILL, icon_fill);
        label(x + (w - label_width(1, "START")) / 2, y + 3, 1, icon_ink, "START");
        return w;
    }
    case BUTTON_SELECT: {
        /* a pill like START's, drawn to fit the longer word */
        int w = label_width(1, "SELECT") + 4, h = ui_icon_masks[ICON_S_PILL_RIM].height;
        if (large) y += (ui_icon_masks[ICON_L_FACE_RIM].height - h) / 2;
        rect(x + 2, y, w - 4, h, icon_rim);
        rect(x, y + 2, w, h - 4, icon_rim);
        rect(x + 1, y + 1, w - 2, h - 2, icon_rim);
        rect(x + 2, y + 1, w - 4, h - 2, icon_fill);
        rect(x + 1, y + 2, w - 2, h - 4, icon_fill);
        label(x + 2, y + 3, 1, icon_ink, "SELECT");
        return w;
    }
    case BUTTON_L: case BUTTON_R:
        icon_layer(x, y, ICON(large, SHOULDER_RIM), icon_rim);
        icon_layer(x, y, ICON(large, SHOULDER_FILL), icon_fill);
        icon_layer(x, y, button == BUTTON_L ? ICON(large, LETTER_L) : ICON(large, LETTER_R), icon_ink);
        break;
    case BUTTON_STICK:
        icon_layer(x, y, ICON(large, STICK), RGB(58, 66, 78));
        icon_layer(x, y, ICON(large, STICK_CAP), RGB(178, 186, 200));
        break;
    case BUTTON_DIRECTION: {
        int side = draw_button(x, y, BUTTON_STICK, large);
        draw_button(x + side + 3, y, BUTTON_DPAD, large);
        break;
    }
    default: {
        /* the d-pad, with the arms in use lit */
        static const unsigned arms[] = {1, 2, 4, 8, 3, 12};
        unsigned lit = button >= BUTTON_DPAD_LEFT ? arms[button - BUTTON_DPAD_LEFT] : 0;
        icon_layer(x, y, ICON(large, DPAD), lit ? RGB(84, 94, 110) : RGB(196, 203, 214));
        for (unsigned i = 0; i < 4; ++i)
            if (lit & (1u << i)) icon_layer(x, y, ICON(large, ARM_LEFT) + i, icon_ink);
        if (large) icon_layer(x, y, ICON_L_DPAD_MARKS, RGB(30, 34, 42));
        break;
    }
    }
    return button_width_sized(button, large);
}

int button_icon(int x, int y, Button button, Color color)
{
    (void)color; /* buttons keep their own colours */
    return draw_button(x, y, button, false);
}

void prompt(int x, int y, Button button, Color color, const char *action)
{
    int width = button_icon(x, y, button, color);
    label(x + width + 5, y + 3, 1, color, action);
}

enum { GUIDE_GAP = 5, GUIDE_SPACING = 17 };

void control_guide(int y, const ControlHint *hints, unsigned count)
{
    int width = -GUIDE_SPACING;
    for (unsigned i = 0; i < count; ++i)
        width += button_width(hints[i].button) + GUIDE_GAP + label_width(1, hints[i].action) + GUIDE_SPACING;
    int x = (WIDTH - width) / 2;
    rect(16, y - 7, WIDTH - 32, 1, UI_BORDER);
    for (unsigned i = 0; i < count; ++i) {
        prompt(x, y, hints[i].button, UI_TEXT, hints[i].action);
        x += button_width(hints[i].button) + GUIDE_GAP + label_width(1, hints[i].action) + GUIDE_SPACING;
    }
}

void gameplay_guide(int y, const ControlHint *hints, unsigned count)
{
    int width = 6;
    for (unsigned i = 0; i < count; ++i)
        width += button_width(hints[i].button) + label_width(1, hints[i].action) + 7;
    width += 4 * (int)count;
    half_tint_rect(9, y, width - 2, 18, RGB(12, 13, 15));
    half_tint_rect(8, y + 1, 1, 16, RGB(12, 13, 15));
    half_tint_rect(width + 7, y + 1, 1, 16, RGB(12, 13, 15));
    int x = 13;
    for (unsigned i = 0; i < count; ++i) {
        int icon = button_icon(x, y + 2, hints[i].button, UI_TEXT);
        label(x + icon + 4, y + 5, 1, UI_TEXT, hints[i].action);
        x += icon + label_width(1, hints[i].action) + 11;
    }
}

/* Segmented L / R tabs, centred on the screen. */
void ui_tabs(int y, int tab_width, const char *const *names, unsigned count, unsigned active)
{
    const int h = 21, x0 = (WIDTH - tab_width * (int)count) / 2;
    const Color well = RGB(13, 20, 29), lit = RGB(56, 92, 124), edge = RGB(178, 219, 249);
    rect(x0 + 1, y, tab_width * (int)count - 2, h, well);
    rect(x0, y + 1, tab_width * (int)count, h - 2, well);
    for (unsigned i = 0; i < count; ++i) {
        int x = x0 + (int)i * tab_width;
        if (i == active) {
            rect(x + 3, y + 2, tab_width - 6, h - 4, lit);
            rect(x + 2, y + 3, tab_width - 4, h - 6, lit);
            rect(x + 8, y + h - 3, tab_width - 16, 1, edge);
        } else if (i && i != active + 1) {
            rect(x, y + 6, 1, h - 12, RGB(72, 98, 123));
        }
        ui_center(x + tab_width / 2, y + 6, 1, i == active ? UI_TEXT : UI_MUTED, names[i]);
    }
    button_icon(x0 - 25, y + 3, BUTTON_L, UI_MUTED);
    button_icon(x0 + tab_width * (int)count + 6, y + 3, BUTTON_R, UI_MUTED);
}

void ui_center(int x, int y, int scale, Color color, const char *text)
{
    int width = label_width(scale, text);
    label(x - width / 2, y, scale, color, text);
}

/* A raised panel: a soft shadow below, a fine frame and a lit top edge. */
void ui_panel(int x, int y, int width, int height)
{
    half_tint_rect(x + 3, y + height, width - 4, 3, RGB(0, 0, 0));
    half_tint_rect(x + width, y + 3, 3, height - 2, RGB(0, 0, 0));
    rect(x + 1, y, width - 2, height, UI_BORDER);
    rect(x, y + 1, width, height - 2, UI_BORDER);
    rect(x + 1, y + 1, width - 2, height - 2, UI_CARD);
    rect(x + 3, y + 1, width - 6, 1, RGB(88, 104, 112));
}

/* A row or tile. Focused: lit fill, accent bar on the left and a bright frame,
 * so the choice is clear at a glance even on a dim screen. */
void ui_card(int x, int y, int width, int height, bool focused)
{
    if (focused) {
        rect(x + 1, y, width - 2, height, UI_ACCENT);
        rect(x, y + 1, width, height - 2, UI_ACCENT);
        rect(x + 1, y + 1, width - 2, height - 2, UI_FOCUS);
        rect(x + 1, y + 1, 4, height - 2, UI_ACCENT);
        rect(x + 6, y + 1, width - 8, 1, RGB(74, 96, 100));
    } else {
        rect(x + 1, y, width - 2, height, RGB(24, 30, 36));
        rect(x, y + 1, width, height - 2, RGB(24, 30, 36));
        rect(x + 2, y + height - 1, width - 4, 1, RGB(40, 49, 56));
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
    int text_y = y + (height - (large ? 16 : 8)) / 2;
    if (focused) label(x + 10, text_y + (large ? 4 : 0), 1, UI_ACCENT, ">");
    label(x + (focused ? 20 : 12), text_y, large ? 2 : 1, focused ? UI_TEXT : UI_MUTED, text);
    int icon_w = button_width_sized(button, large), icon_h = large ? 24 : 14;
    draw_button(badge_x + badge_width - icon_w, badge_y + (badge_height - icon_h) / 2, button, large);
}

/* Drawn over the frozen game: the scene stays visible, darkened, behind a
 * centred panel. `detail` is an optional line such as the run's score. */
const char *ui_menu_primary;
bool ui_menu_restart;
bool ui_menu_save;

void ui_game_menu(const char *game, const char *title, const char *detail, bool paused, bool stats,
                  MenuAction focus)
{
    /* a win or loss card comes first; the end menu waits until it has gone */
    if (!paused && celebrate_card_pending()) return;
    const int x = 117, width = 246, row_h = 32, row_gap = 6;
    bool save = paused && ui_menu_save;
    int rows = 1 + (stats ? 1 : 0) + (!paused && ui_menu_restart ? 1 : 0) + (save ? 1 : 0) + 1;
    /* a detail may carry a second line after a newline (a run summary) */
    char first[64] = "";
    const char *second = NULL;
    if (detail) {
        const char *cut = strchr(detail, '\n');
        size_t length = cut ? (size_t)(cut - detail) : strlen(detail);
        if (length >= sizeof(first)) length = sizeof(first) - 1;
        memcpy(first, detail, length);
        first[length] = 0;
        if (cut) second = cut + 1;
    }
    int header = detail ? (second ? 80 : 66) : 52;
    int height = header + rows * (row_h + row_gap) + 8;
    int y = (240 - height) / 2;
    if (y < 4) y = 4;
    /* darken the game strongly, so the menu is the only thing that reads */
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(4, 6, 9));
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(4, 6, 9));
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(4, 6, 9));
    ui_panel(x - 12, y, width + 24, height);
    /* header: the game in small accent capitals, the state large */
    rect(x - 11, y + 1, width + 22, 3, UI_ACCENT);
    ui_center(WIDTH / 2, y + 11, 1, UI_ACCENT, game);
    ui_center(WIDTH / 2, y + 24, 2, UI_TEXT, title);
    if (detail) ui_center(WIDTH / 2, y + 47, 1, RGB(236, 200, 112), first);
    if (second) ui_center(WIDTH / 2, y + 61, 1, UI_MUTED, second);
    rect(x + 10, y + header - 7, width - 20, 1, UI_BORDER);
    int row = y + header;
    /* After a run ends: respawn into the same arena, or start a fresh one. */
    ui_action(x, row, width, row_h, paused ? "Resume" : ui_menu_primary ? ui_menu_primary : "Respawn",
              paused ? BUTTON_START : BUTTON_CONFIRM, focus == MENU_PRIMARY);
    row += row_h + row_gap;
    if (stats) {
        ui_action(x, row, width, row_h, "Stat build", BUTTON_TRIANGLE, focus == MENU_STATS);
        row += row_h + row_gap;
    }
    if (!paused && ui_menu_restart) {
        ui_action(x, row, width, row_h, "New match", BUTTON_SQUARE, focus == MENU_RESTART);
        row += row_h + row_gap;
    }
    if (save) {
        ui_action(x, row, width, row_h, "Save or load", BUTTON_SELECT, focus == MENU_SAVE);
        row += row_h + row_gap;
    }
    ui_action(x, row, width, row_h, UI_RETURN_TO_TITLE, BUTTON_BACK, focus == MENU_PICKER);
    rect(0, 240, WIDTH, HEIGHT - 240, UI_BG);
    control_guide(246, (const ControlHint[]){
        {BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_CONFIRM, "Select"}
    }, 2);
}
