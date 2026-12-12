#include "arcade.h"
#include "ui_backend.h"
#include <malloc.h>
#include <math.h>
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

#include "ui_font.h"
#include "locale.h"
#include "ui_icon_data.h"

/* GPU frames. Between gpu_begin() and present(), drawing calls only record
 * sprites, and the GPU draws them straight into the next frame. The CPU
 * records each frame while the GPU is still drawing the one before. */
enum {
    MASK_SIZE = 64, GLOW_SIZE = 32, WHITE_SIZE = 8, ATLAS_W = 512, ATLAS_H = 256,
    LIST_BYTES = 256 * 1024, MAX_VERTICES = 12288, VRAM_BYTES = 2 * 1024 * 1024,
    MAX_TRANSIENT_TRIANGLES = 5500 /* the Mahjong mesh is the largest transient mesh */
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
static DrawTriangle gpu_triangle_pools[2][MAX_TRANSIENT_TRIANGLES] __attribute__((aligned(16)));
static unsigned gpu_buffer, gpu_used, gpu_drawn, gpu_triangles_used;
static GpuVertex *gpu_vertices;
/* gpu_pending: a frame has gone to the GPU but is not on screen yet. */
static bool gpu_open, gpu_pending;
/* Filter magnified disks this frame (off at the start of every frame). */
static bool filter_disks;

/* Textures live in video memory after the two frames, in the GPU's swizzled
 * layout, where it reads them several times faster than from main memory. */
static unsigned vram_used = 2 * FRAME_BYTES;
static uint32_t texture_scratch[64 * 64] __attribute__((aligned(16)));
static const void *locale_atlas[LOCAL_ATLAS_MAX_PAGES];
static const void *disk_mask, *glow_mask, *white, *atlas[FONT_FACES];
/* Keep the second atlas in RAM so the game textures retain their VRAM budget. */
static uint32_t dyslexic_atlas[ATLAS_W * ATLAS_H / 2] __attribute__((aligned(64)));
static uint16_t glyph_u[FONT_FACES][FONT_SIZES][FONT_GLYPHS];
static uint16_t glyph_v[FONT_FACES][FONT_SIZES][FONT_GLYPHS];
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
static void swizzle_copy(uint32_t *out, const void *texels, unsigned row_bytes, unsigned height)
{
    const uint32_t *in = texels;
    unsigned row_words = row_bytes / 4;
    for (unsigned y = 0; y < height; ++y)
        for (unsigned x = 0; x < row_words; x += 4) {
            uint32_t *block = out + ((y / 8) * (row_words / 4) + x / 4) * 32 + (y % 8) * 4;
            for (int i = 0; i < 4; ++i) block[i] = in[y * row_words + x + i];
        }
}

static const void *upload(const void *texels, unsigned row_bytes, unsigned height)
{
    if (row_bytes * height > VRAM_BYTES - vram_used) return NULL;
    char *vram = (char *)sceGeEdramGetAddr() + vram_used;
    swizzle_copy(UNCACHED(vram), texels, row_bytes, height);
    vram_used += row_bytes * height;
    return vram;
}

static bool build_atlas(uint16_t *texels, unsigned face)
{
    int x = 0, y = 0, shelf = 0;
    memset(texels, 0, ATLAS_W * ATLAS_H * sizeof(*texels));
    for (unsigned scale = 0; scale < FONT_SIZES; ++scale) {
        UiFont font = ui_fonts[face][scale];
        for (unsigned g = 0; g < FONT_GLYPHS; ++g) {
            const UiGlyph *glyph = &font.glyphs[g];
            const uint8_t *mask = font.coverage + glyph->offset;
            if (x + glyph->width > ATLAS_W) { x = 0; y += shelf; shelf = 0; }
            if (y + glyph->height > ATLAS_H) return false;
            glyph_u[face][scale][g] = (uint16_t)x;
            glyph_v[face][scale][g] = (uint16_t)y;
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
    return true;
}

static void build_locale_atlas(void)
{
    unsigned count;
    const uint8_t *coverage;
    const LocalMask *masks = locale_masks(&count, &coverage);
    unsigned pages = locale_atlas_pages();
    if (pages > LOCAL_ATLAS_MAX_PAGES) return;
    for (unsigned page = 0; page < pages; ++page) {
        memset(pixels, 0, LOCAL_ATLAS_W * LOCAL_ATLAS_H * sizeof(Color));
        for (unsigned i = 0; i < count; ++i) {
            const LocalMask *m = &masks[i];
            if (m->page != page) continue;
            for (unsigned y = 0; y < m->height; ++y)
                for (unsigned x = 0; x < m->width; ++x) {
                    unsigned texel = y * m->width + x;
                    unsigned packed = coverage[m->offset + texel / 2];
                    unsigned alpha = texel % 2 ? packed & 15 : packed >> 4;
                    pixels[(y + m->v) * LOCAL_ATLAS_W + x + m->u] = (uint16_t)(alpha << 12 | 0x0fff);
                }
        }
        size_t size = LOCAL_ATLAS_W * LOCAL_ATLAS_H * sizeof(Color);
        uint32_t *swizzled = memalign(64, size);
        if (!swizzled) return;
        swizzle_copy(swizzled, pixels, LOCAL_ATLAS_W * 2, LOCAL_ATLAS_H);
        sceKernelDcacheWritebackRange(swizzled, size);
        locale_atlas[page] = swizzled;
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
    if (build_atlas(pixels, 0)) atlas[0] = upload(pixels, ATLAS_W * 2, ATLAS_H);
    if (build_atlas(pixels, 1)) {
        swizzle_copy(dyslexic_atlas, pixels, ATLAS_W * 2, ATLAS_H);
        sceKernelDcacheWritebackRange(dyslexic_atlas, sizeof(dyslexic_atlas));
        atlas[1] = dyslexic_atlas;
    }
    if (build_icon_atlas(pixels)) icon_atlas = upload(pixels, ICON_ATLAS_W * 2, ICON_ATLAS_H);

    build_locale_atlas();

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
    gpu_used = gpu_drawn = gpu_triangles_used = 0;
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

/* The PSP launcher also draws opaque, flat-color triangle meshes into its CPU frame. */
static void cpu_solid_triangles(const DrawTriangleBatch *batches, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) {
        if (batches[i].blend != BATCH_SOLID) continue;
        for (unsigned t = 0; t < batches[i].count; ++t) {
            const DrawVertex *v = batches[i].triangles[t].vertices;
            uint32_t rgba = v[0].color;
            Color color = RGB(rgba & 255, rgba >> 8 & 255, rgba >> 16 & 255);
            int x0 = (int)fmaxf(0, floorf(fminf(v[0].x, fminf(v[1].x, v[2].x))));
            int y0 = (int)fmaxf(0, floorf(fminf(v[0].y, fminf(v[1].y, v[2].y))));
            int x1 = (int)fminf(WIDTH, ceilf(fmaxf(v[0].x, fmaxf(v[1].x, v[2].x))));
            int y1 = (int)fminf(HEIGHT, ceilf(fmaxf(v[0].y, fmaxf(v[1].y, v[2].y))));
            float ax = v[1].x - v[0].x, ay = v[1].y - v[0].y;
            float bx = v[2].x - v[0].x, by = v[2].y - v[0].y;
            float area = ax * by - ay * bx;
            if (area == 0) continue;
            float sign = area > 0 ? 1 : -1;
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x) {
                    float dx = x + .5f - v[0].x, dy = y + .5f - v[0].y;
                    float a = sign * (ax * dy - ay * dx);
                    float b = sign * (dx * by - dy * bx);
                    if (a >= 0 && b >= 0 && a + b <= sign * area)
                        pixels[y * STRIDE + x] = color;
                }
        }
    }
}

static void submit_triangles(const DrawTriangleBatch *batches, unsigned count, bool persistent)
{
    /* Each batch adds a few commands: stop short of overflowing the list. */
    if (!gpu_open) {
        cpu_solid_triangles(batches, count);
        return;
    }
    if (!count || count > (LIST_BYTES - 1024) / 64 ||
        sceGuCheckList() > LIST_BYTES - 1024 - 64 * (int)count) return;
    gpu_use((GpuTexture){white, GU_PSM_4444, WHITE_SIZE, WHITE_SIZE, false, NULL}, MODE_SOLID);
    gpu_flush();
    sceGuDisable(GU_TEXTURE_2D);
    sceGuShadeModel(GU_SMOOTH);
    unsigned blend = BATCH_SOLID;
    for (unsigned i = 0; i < count; ++i) {
        unsigned triangles = batches[i].count;
        if (!triangles || triangles > UINT16_MAX / 3) continue;
        const DrawTriangle *vertices = batches[i].triangles;
        if (!persistent) {
            if (triangles > MAX_TRANSIENT_TRIANGLES - gpu_triangles_used) continue;
            DrawTriangle *copy = &gpu_triangle_pools[gpu_buffer][gpu_triangles_used];
            memcpy(copy, vertices, triangles * sizeof(*copy));
            vertices = copy;
            gpu_triangles_used += triangles;
        }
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
                       (int)(triangles * 3), 0, vertices);
    }
    if (blend != BATCH_SOLID) {
        /* leave the state as gpu_use() set it for solid drawing */
        sceGuDisable(GU_BLEND);
        sceGuAlphaFunc(GU_GREATER, 0x7f, 0xff);
    }
    sceGuEnable(GU_TEXTURE_2D);
    sceGuShadeModel(GU_FLAT);
}

void gpu_triangles(const DrawTriangleBatch *batches, unsigned count)
{
    submit_triangles(batches, count, false);
}

void gpu_triangles_persistent(const DrawTriangleBatch *batches, unsigned count)
{
    submit_triangles(batches, count, true);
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

void locale_draw_layout(int x, int y, int scale, Color color, float squeeze,
                        const LocalGlyph *glyphs, unsigned count)
{
    unsigned masks_count;
    const uint8_t *coverage;
    const LocalMask *masks = locale_masks(&masks_count, &coverage);
    float sy = locale_scale(scale), sx = sy * squeeze;
    uint32_t tint = gpu_color(color);
    for (unsigned i = 0; i < count; ++i) {
        const LocalMask *m = &masks[glyphs[i].glyph];
        float left = x + glyphs[i].x * sx / 16, top = y + glyphs[i].y * sy / 16;
        float right = left + m->width * sx, bottom = top + m->height * sy;
        if (gpu_open) {
            if (!locale_atlas[m->page]) continue;
            gpu_use((GpuTexture){locale_atlas[m->page], GU_PSM_4444,
                                LOCAL_ATLAS_W, LOCAL_ATLAS_H, false, NULL}, MODE_BLEND);
            gpu_sprite(left, top, right, bottom, m->u, m->v, m->u + m->width, m->v + m->height, tint);
            continue;
        }
        int y0 = (int)ceilf(top - .5f), y1 = (int)ceilf(bottom - .5f);
        int x0 = (int)ceilf(left - .5f), x1 = (int)ceilf(right - .5f);
        if (y0 < 0) y0 = 0;
        if (x0 < 0) x0 = 0;
        if (y1 > HEIGHT) y1 = HEIGHT;
        if (x1 > WIDTH) x1 = WIDTH;
        for (int py = y0; py < y1; ++py)
            for (int px = x0; px < x1; ++px) {
                int col = (int)((px + .5f - left) / sx), row = (int)((py + .5f - top) / sy);
                if (col >= m->width || row >= m->height) continue;
                unsigned texel = (unsigned)(row * m->width + col);
                unsigned packed = coverage[m->offset + texel / 2];
                unsigned alpha = texel % 2 ? packed & 15 : packed >> 4;
                if (alpha) {
                    Color *pixel = &pixels[py * STRIDE + px];
                    *pixel = blend_glyph(color, *pixel, alpha);
                }
            }
    }
}

int plain_label_width(int scale, const char *text)
{
    return label_face_width(UI_FONT_NORMAL, scale, text);
}

int label_width(int scale, const char *text)
{
    int width = label_face_width(ui_font_preference, scale, text);
    int localized = locale_layout(text, NULL, NULL);
    if (localized < 0) return width;
    return (int)(localized * locale_scale(scale) * locale_squeeze(scale, width, localized) / 16 + .5f);
}

void label(int x, int y, int scale, Color color, const char *text)
{
    LocalGlyph glyphs[LOCAL_TEXT_MAX];
    unsigned count;
    int width = locale_layout(text, glyphs, &count);
    if (width < 0) {
        label_face(ui_font_preference, x, y, scale, color, text);
        return;
    }
    locale_draw_layout(x, y, scale, color,
                       locale_squeeze(scale, label_face_width(ui_font_preference, scale, text), width), glyphs, count);
}

void label_face(UiFontFace face, int x, int y, int scale, Color color, const char *text)
{
    unsigned face_index = face == UI_FONT_DYSLEXIC;
    unsigned size_index = font_size_index(scale);
    UiFont font = ui_fonts[face_index][size_index];
    if (gpu_open) {
        if (!atlas[face_index]) return;
        uint32_t tint = gpu_color(color);
        gpu_use((GpuTexture){atlas[face_index], GU_PSM_4444, ATLAS_W, ATLAS_H, false, NULL}, MODE_BLEND);
        for (; *text; ++text) {
            unsigned g = glyph_index((unsigned char)*text);
            const UiGlyph *glyph = &font.glyphs[g];
            int top = y + glyph->top, u = glyph_u[face_index][size_index][g], v = glyph_v[face_index][size_index][g];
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
 * One antialiased mask from ui_icon_data.h, tinted. ui.c stacks them into
 * the button icons. */

void icon_layer(int x, int y, unsigned id, Color color)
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
