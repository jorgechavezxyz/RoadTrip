/* The 3DS drawing back end: the calls of arcade.h on citro3d.
 *
 * Every frame is a GPU frame here (the PSP's CPU frames, used by the
 * launcher, are drawn by the GPU too). The games draw directly into the
 * top screen's 400x240 target (800x240 in wide mode). The projection maps the shared layout
 * coordinates to those pixels. The bottom screen is drawn at 1:1 between
 * bottom_begin() and bottom_end().
 *
 * Colours stay in the PSP's RGB565 order (red in the low bits), since game
 * code mixes channels itself; they are converted where they reach the GPU. */
#include "arcade.h"
#include "platform_3ds.h"
#include "ui_backend.h"
#include <3ds.h>
#include <citro3d.h>
#include <math.h>
#include <string.h>
#include "roadtrip_shaders_shbin.h"

#include "ui_font.h"
#include "ui_font_wide_data.h"
#include "ui_font_dyslexic_wide_data.h"
#include "locale.h"
#include "ui_icon_data.h"

/* ---- Targets and frames ---- */

enum {
    POOL_VERTICES = 65536,
    MASK_SIZE = 64, GLOW_SIZE = 32, WHITE_SIZE = 8, ATLAS_W = 512, ATLAS_H = 256,
    ICON_ATLAS_W = 256, ICON_ATLAS_H = 128,
};
typedef struct { float u, v; uint32_t color; float x, y, z; } GpuVertex;

static C3D_RenderTarget *top_target, *bottom_target;
static DVLB_s *shader_dvlb;
static shaderProgram_s shader;
static int projection_location;
static GpuVertex *pools[2];
static GpuVertex *pool;
static unsigned pool_index, pool_used, pool_drawn;
static bool frame_open, on_bottom, filter_disks;
static float clip_w = WIDTH, clip_h = HEIGHT;
static float offset_x, offset_y; /* draw_translate() */
static int top_columns;

/* ---- Textures ----
 * Handles given out as `const void *` point to one of these. */
typedef struct Tex3 {
    C3D_Tex tex;
    int width, height;
    bool ready;
    /* An 8-bit texture keeps its indices; each palette it is drawn with gets its own expansion. */
    const uint8_t *indices;
    const void *cluts[4];
    struct Tex3 *expanded[4];
} Tex3;

/* Agar alone can use two sizes per skin (134 textures), alongside covers,
 * font atlases, the card table, Slither colours and scene textures. */
enum { MAX_TEXTURES = 256, IMAGE_CACHE_SLOTS = 512 };
static Tex3 textures[MAX_TEXTURES];
static unsigned texture_count;
typedef struct {
    const Color *source;
    Tex3 *texture;
    int width, height;
    bool disk;
} ImageCacheEntry;
static ImageCacheEntry image_cache[IMAGE_CACHE_SLOTS];
static Tex3 *locale_atlas[LOCAL_ATLAS_MAX_PAGES];
static Tex3 *disk_mask, *glow_mask, *white, *icon_atlas;
typedef struct { uint16_t u, v; uint8_t w, h; int8_t top; } GlyphSprite;
/* In wide mode the top screen's text comes from these tables, rasterized on
 * the 800x240 pixel grid (tops in device rows), so it gains real detail
 * rather than stretching the layout-sized glyphs. */
static const UiFont wide_fonts[FONT_FACES][FONT_SIZES] = {
    {{wide_small_glyphs, wide_small_coverage}, {wide_medium_glyphs, wide_medium_coverage},
     {wide_large_glyphs, wide_large_coverage}},
    {{wide_dyslexic_small_glyphs, wide_dyslexic_small_coverage},
     {wide_dyslexic_medium_glyphs, wide_dyslexic_medium_coverage},
     {wide_dyslexic_large_glyphs, wide_dyslexic_large_coverage}},
};
static bool wide_text; /* the top atlases hold wide_fonts */
typedef struct {
    Tex3 *texture;
    GlyphSprite glyph[FONT_SIZES][FONT_GLYPHS];
} FontAtlas;
static FontAtlas bottom_font[FONT_FACES], top_font[FONT_FACES];
static uint16_t icon_u[ICON_COUNT], icon_v[ICON_COUNT];

/* Texel (x, y), y down from the top of the image, in the GPU's tiled layout:
 * 8x8 tiles in Morton order, rows of tiles counted from the bottom. */
static unsigned tiled(unsigned x, unsigned y, unsigned width, unsigned height)
{
    static uint8_t morton[64];
    static bool made;
    if (!made) {
        for (unsigned i = 0; i < 64; ++i) {
            unsigned tx = i & 7, ty = i >> 3;
            morton[i] = (uint8_t)((tx & 1) | (ty & 1) << 1 | (tx & 2) << 1 | (ty & 2) << 2 | (tx & 4) << 2 | (ty & 4) << 3);
        }
        made = true;
    }
    (void)height;
    return ((y >> 3) * (width >> 3) + (x >> 3)) * 64 + morton[(x & 7) | (y & 7) << 3];
}

static bool power_of_two(int n) { return n >= 8 && n <= 1024 && !(n & (n - 1)); }

static Tex3 *new_texture(int width, int height, GPU_TEXCOLOR format)
{
    if (texture_count == MAX_TEXTURES || !power_of_two(width) || !power_of_two(height)) return NULL;
    Tex3 *t = &textures[texture_count];
    memset(t, 0, sizeof(*t));
    if (!C3D_TexInit(&t->tex, (u16)width, (u16)height, format)) return NULL;
    ++texture_count;
    t->width = width;
    t->height = height;
    t->ready = true;
    C3D_TexSetWrap(&t->tex, GPU_REPEAT, GPU_REPEAT);
    C3D_TexSetFilter(&t->tex, GPU_NEAREST, GPU_NEAREST);
    memset(t->tex.data, 0, t->tex.size);
    return t;
}

static void put16(Tex3 *t, int x, int y, uint16_t value)
{
    ((uint16_t *)t->tex.data)[tiled((unsigned)x, (unsigned)y, (unsigned)t->width, (unsigned)t->height)] = value;
}

static void put32(Tex3 *t, int x, int y, uint32_t value)
{
    ((uint32_t *)t->tex.data)[tiled((unsigned)x, (unsigned)y, (unsigned)t->width, (unsigned)t->height)] = value;
}

static void finish_texture(Tex3 *t) { C3D_TexFlush(&t->tex); }

/* PSP RGB565 (red low) to the 3DS's RGB565 (red high). */
static uint16_t native565(Color c) { return (uint16_t)((c & 31) << 11 | (c & 0x7e0) | c >> 11); }
static uint16_t native5551(Color c, bool opaque)
{
    return (uint16_t)((c & 31) << 11 | ((c >> 6) & 31) << 6 | (c >> 11) << 1 | opaque);
}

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

/* ---- Recording ---- */

typedef enum { MODE_SOLID, MODE_BLEND, MODE_GLOW, MODE_UNSET } GpuMode;
static Tex3 *bound;
static bool bound_smooth;
static GpuMode mode = MODE_UNSET;

static void flush(void)
{
    if (pool_used == pool_drawn) return;
    C3D_DrawArrays(GPU_TRIANGLES, (int)pool_drawn, (int)(pool_used - pool_drawn));
    pool_drawn = pool_used;
}

static void set_mode(GpuMode next)
{
    if (next == mode) return;
    flush();
    mode = next;
    C3D_AlphaTest(true, GPU_GREATER, next == MODE_SOLID ? 0x7f : 0);
    if (next == MODE_SOLID)
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    else
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA,
                       next == MODE_GLOW ? GPU_ONE : GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ZERO);
}

static void use(Tex3 *t, GpuMode next, bool smooth)
{
    if (t != bound || smooth != bound_smooth) {
        flush();
        bound = t;
        bound_smooth = smooth;
        C3D_TexSetFilter(&t->tex, smooth ? GPU_LINEAR : GPU_NEAREST, smooth ? GPU_LINEAR : GPU_NEAREST);
        C3D_TexBind(0, &t->tex);
    }
    set_mode(next);
}

/* Row-major 4x4. The 3DS screens are portrait framebuffers, and the GPU
 * clips z to [-w, 0]: turn a GL-style clip-space matrix into that. */
static void set_projection(const float m[4][4])
{
    float r[4][4];
    for (int j = 0; j < 4; ++j) {
        r[0][j] = m[1][j];                       /* across the portrait buffer: the screen's y */
        r[1][j] = -m[0][j];                      /* along it: the screen's x */
        r[2][j] = 0.5f * m[2][j] - 0.5f * m[3][j];
        r[3][j] = m[3][j];
    }
    C3D_Mtx out;
    for (int i = 0; i < 4; ++i) {
        out.r[i].x = r[i][0];
        out.r[i].y = r[i][1];
        out.r[i].z = r[i][2];
        out.r[i].w = r[i][3];
    }
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, projection_location, &out);
}

static void set_ortho(float width, float height)
{
    const float m[4][4] = {
        {2.0f / width, 0, 0, -1}, {0, -2.0f / height, 0, 1}, {0, 0, 1, 0}, {0, 0, 0, 1},
    };
    set_projection(m);
}

static void target_top(void)
{
    C3D_FrameDrawOn(top_target);
    set_ortho(WIDTH, HEIGHT);
    clip_w = WIDTH;
    clip_h = HEIGHT;
}

static void frame_begin(void)
{
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    pool_index ^= 1;
    pool = pools[pool_index];
    pool_used = pool_drawn = 0;
    C3D_BufInfo *buffers = C3D_GetBufInfo();
    BufInfo_Init(buffers);
    /* each vertex: u, v (attribute 1), colour (2), x, y, z (0) */
    BufInfo_Add(buffers, pool, sizeof(GpuVertex), 3, 0x021);
    C3D_RenderTargetClear(top_target, C3D_CLEAR_ALL, 0x000000ff, 0);
    C3D_RenderTargetClear(bottom_target, C3D_CLEAR_ALL, 0x000000ff, 0);
    bound = NULL;
    mode = MODE_UNSET;
    filter_disks = false;
    on_bottom = false;
    frame_open = true;
    target_top();
}

static inline void ensure_frame(void)
{
    if (!frame_open) frame_begin();
}

static bool room(unsigned vertices) { return vertices <= POOL_VERTICES - pool_used; }

/* Draw [x0, x1) x [y0, y1) with texture coordinates from (u0, v0) to (u1, v1)
 * in texels of the bound texture, clipped to the current screen. */
static void sprite(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32_t color)
{
    if (!(x0 < x1 && y0 < y1) || !room(6) || !bound) return;
    x0 += offset_x;
    x1 += offset_x;
    y0 += offset_y;
    y1 += offset_y;
    if (x0 < 0) { u0 -= x0 * (u1 - u0) / (x1 - x0); x0 = 0; }
    if (y0 < 0) { v0 -= y0 * (v1 - v0) / (y1 - y0); y0 = 0; }
    if (x1 > clip_w) { u1 -= (x1 - clip_w) * (u1 - u0) / (x1 - x0); x1 = clip_w; }
    if (y1 > clip_h) { v1 -= (y1 - clip_h) * (v1 - v0) / (y1 - y0); y1 = clip_h; }
    if (!(x0 < x1 && y0 < y1)) return;
    float iw = 1.0f / bound->width, ih = 1.0f / bound->height;
    float s0 = u0 * iw, s1 = u1 * iw, t0 = 1.0f - v0 * ih, t1 = 1.0f - v1 * ih;
    GpuVertex *v = &pool[pool_used];
    v[0] = (GpuVertex){s0, t0, color, x0, y0, 0};
    v[1] = (GpuVertex){s1, t0, color, x1, y0, 0};
    v[2] = (GpuVertex){s1, t1, color, x1, y1, 0};
    v[3] = v[0];
    v[4] = v[2];
    v[5] = (GpuVertex){s0, t1, color, x0, y1, 0};
    pool_used += 6;
}

/* ---- Set-up ---- */

/* Transparent white padding lets scaled masks interpolate their coverage
 * without dark fringes or samples from the next glyph or icon. */
static void clear_mask_atlas(Tex3 *t)
{
    uint16_t *pixels = t->tex.data;
    for (int i = 0; i < t->width * t->height; ++i) pixels[i] = 0xfff0;
}

static void build_locale_atlas(void)
{
    unsigned count;
    const uint8_t *coverage;
    const LocalMask *masks = locale_masks(&count, &coverage);
    unsigned pages = locale_atlas_pages();
    if (pages > LOCAL_ATLAS_MAX_PAGES) return;
    for (unsigned page = 0; page < pages; ++page) {
        Tex3 *texture = new_texture(LOCAL_ATLAS_W, LOCAL_ATLAS_H, GPU_RGBA4);
        if (!texture) return;
        locale_atlas[page] = texture;
        clear_mask_atlas(texture);
        for (unsigned i = 0; i < count; ++i) {
            const LocalMask *m = &masks[i];
            if (m->page != page) continue;
            for (unsigned y = 0; y < m->height; ++y)
                for (unsigned x = 0; x < m->width; ++x) {
                    unsigned texel = y * m->width + x;
                    unsigned packed = coverage[m->offset + texel / 2];
                    unsigned alpha = texel % 2 ? packed & 15 : packed >> 4;
                    put16(texture, m->u + x, m->v + y, (uint16_t)(0xfff0 | alpha));
                }
        }
        finish_texture(texture);
    }
}

static unsigned mask_alpha(const uint8_t *mask, unsigned i)
{
    return i % 2 ? mask[i / 2] & 15 : mask[i / 2] >> 4;
}

/* Integrate the original coverage over each display pixel once. Sampling this
 * atlas at 1:1 keeps stem weights stable as labels move by a layout unit. */
static unsigned resample_glyph(const uint8_t *mask, int sw, int sh, int w, int h, int col, int row)
{
    int left = col * sw, right = left + sw, top = row * sh, bottom = top + sh;
    unsigned coverage = 0;
    for (int y = top / h; y * h < bottom; ++y) {
        int y0 = y * h > top ? y * h : top;
        int y1 = (y + 1) * h < bottom ? (y + 1) * h : bottom;
        for (int x = left / w; x * w < right; ++x) {
            int x0 = x * w > left ? x * w : left;
            int x1 = (x + 1) * w < right ? (x + 1) * w : right;
            coverage += mask_alpha(mask, (unsigned)(y * sw + x)) * (x1 - x0) * (y1 - y0);
        }
    }
    return (coverage + (unsigned)(sw * sh / 2)) / (unsigned)(sw * sh);
}

static void build_atlas(FontAtlas *atlas, unsigned face, bool native)
{
    bool wide = native && top_columns > TOP_W;
    int height = wide ? 512 : ATLAS_H;
    Tex3 *t = new_texture(ATLAS_W, height, GPU_RGBA4);
    if (!t) return;
    clear_mask_atlas(t);
    int x = 1, y = 1, shelf = 0;
    for (unsigned scale = 0; scale < FONT_SIZES; ++scale) {
        UiFont font = wide ? wide_fonts[face][scale] : ui_fonts[face][scale];
        for (unsigned g = 0; g < FONT_GLYPHS; ++g) {
            const UiGlyph *glyph = &font.glyphs[g];
            if (!glyph->width || !glyph->height) continue;
            const uint8_t *mask = font.coverage + glyph->offset;
            int w = native && !wide ? (glyph->width * top_columns + WIDTH / 2) / WIDTH : glyph->width;
            int h = native && !wide ? (glyph->height * TOP_H + HEIGHT / 2) / HEIGHT : glyph->height;
            if (x + w >= t->width) { x = 1; y += shelf; shelf = 0; }
            if (y + h >= t->height) return;
            atlas->glyph[scale][g] = (GlyphSprite){x, y, w, h, glyph->top};
            for (int row = 0; row < h; ++row)
                for (int col = 0; col < w; ++col) {
                    unsigned alpha = native && !wide ? resample_glyph(mask, glyph->width, glyph->height, w, h, col, row) :
                                     mask_alpha(mask, (unsigned)(row * w + col));
                    put16(t, x + col, y + row, (uint16_t)(0xfff0 | alpha));
                }
            x += w + 2;
            if (h + 2 > shelf) shelf = h + 2;
        }
    }
    finish_texture(t);
    atlas->texture = t;
    if (wide) wide_text = true;
}

static unsigned icon_alpha(const UiIconMask *m, unsigned i)
{
    const uint8_t *p = ui_icon_coverage + m->offset;
    return i % 2 ? p[i / 2] & 15 : p[i / 2] >> 4;
}

static bool build_icon_atlas(Tex3 *t)
{
    clear_mask_atlas(t);
    int x = 1, y = 1, shelf = 0;
    for (unsigned id = 0; id < ICON_COUNT; ++id) {
        const UiIconMask *m = &ui_icon_masks[id];
        if (x + m->width >= ICON_ATLAS_W) { x = 1; y += shelf; shelf = 0; }
        if (y + m->height >= ICON_ATLAS_H) return false;
        icon_u[id] = (uint16_t)x;
        icon_v[id] = (uint16_t)y;
        for (int row = 0; row < m->height; ++row)
            for (int col = 0; col < m->width; ++col)
                put16(t, x + col, y + row, (uint16_t)(0xfff0 | icon_alpha(m, (unsigned)(row * m->width + col))));
        x += m->width + 2;
        if (m->height + 2 > shelf) shelf = m->height + 2;
    }
    finish_texture(t);
    return true;
}

#define TRANSFER_FLAGS \
    (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
     GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
     GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

void draw_init(void)
{
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 4)) platform_exit();
    bool wide = gfxIsWide();
    top_columns = wide ? GSP_SCREEN_HEIGHT_TOP_2X : TOP_W;
    top_target = C3D_RenderTargetCreate(TOP_H, top_columns, GPU_RB_RGBA8, -1);
    if (!top_target && wide) {
        gfxSetWide(false);
        top_columns = TOP_W;
        top_target = C3D_RenderTargetCreate(TOP_H, top_columns, GPU_RB_RGBA8, -1);
    }
    bottom_target = C3D_RenderTargetCreate(BOTTOM_H, BOTTOM_W, GPU_RB_RGBA8, -1);
    if (!top_target || !bottom_target) platform_exit();
    C3D_RenderTargetSetOutput(top_target, GFX_TOP, GFX_LEFT, TRANSFER_FLAGS);
    C3D_RenderTargetSetOutput(bottom_target, GFX_BOTTOM, GFX_LEFT, TRANSFER_FLAGS);

    shader_dvlb = DVLB_ParseFile((u32 *)roadtrip_shaders_shbin, roadtrip_shaders_shbin_size);
    shaderProgramInit(&shader);
    shaderProgramSetVsh(&shader, &shader_dvlb->DVLE[0]);
    C3D_BindProgram(&shader);
    projection_location = shaderInstanceGetUniformLocation(shader.vertexShader, "projection");

    C3D_AttrInfo *attributes = C3D_GetAttrInfo();
    AttrInfo_Init(attributes);
    AttrInfo_AddLoader(attributes, 0, GPU_FLOAT, 3);         /* v0 position */
    AttrInfo_AddLoader(attributes, 1, GPU_FLOAT, 2);         /* v1 texture coordinates */
    AttrInfo_AddLoader(attributes, 2, GPU_UNSIGNED_BYTE, 4); /* v2 colour */

    C3D_TexEnv *env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    C3D_CullFace(GPU_CULL_NONE);

    pools[0] = linearAlloc(POOL_VERTICES * sizeof(GpuVertex));
    pools[1] = linearAlloc(POOL_VERTICES * sizeof(GpuVertex));
    if (!pools[0] || !pools[1]) platform_exit();

    white = new_texture(WHITE_SIZE, WHITE_SIZE, GPU_RGBA4);
    if (white) {
        for (int y = 0; y < WHITE_SIZE; ++y)
            for (int x = 0; x < WHITE_SIZE; ++x) put16(white, x, y, 0xffff);
        finish_texture(white);
    }
    disk_mask = new_texture(MASK_SIZE, MASK_SIZE, GPU_RGBA5551);
    if (disk_mask) {
        for (int y = 0; y < MASK_SIZE; ++y)
            for (int x = 0; x < MASK_SIZE; ++x)
                put16(disk_mask, x, y, inside_circle(x, y, MASK_SIZE) ? 0xffff : 0xfffe);
        finish_texture(disk_mask);
    }
    glow_mask = new_texture(GLOW_SIZE, GLOW_SIZE, GPU_RGBA8);
    if (glow_mask) {
        for (int y = 0; y < GLOW_SIZE; ++y)
            for (int x = 0; x < GLOW_SIZE; ++x) {
                int dx = 2 * x + 1 - GLOW_SIZE, dy = 2 * y + 1 - GLOW_SIZE;
                float fade = 1.0f - (float)(dx * dx + dy * dy) / (GLOW_SIZE * GLOW_SIZE);
                unsigned alpha = fade > 0 ? (unsigned)(255 * fade * fade) : 0;
                put32(glow_mask, x, y, 0xffffff00u | alpha);
            }
        finish_texture(glow_mask);
    }
    for (unsigned face = 0; face < FONT_FACES; ++face)
        build_atlas(&bottom_font[face], face, false);
    icon_atlas = new_texture(ICON_ATLAS_W, ICON_ATLAS_H, GPU_RGBA4);
    if (icon_atlas && !build_icon_atlas(icon_atlas)) icon_atlas = NULL;
    build_locale_atlas();
    for (unsigned face = 0; face < FONT_FACES; ++face)
        build_atlas(&top_font[face], face, true);
}

/* ---- Textures for games ---- */

static Tex3 *cached_image(const Color *source, int w, int h, bool disk);

const void *make_disk_image(const Color *texels, int side)
{
    if (!texels || side < 8 || side > MASK_SIZE || (side & (side - 1))) return NULL;
    return cached_image(texels, side, side, true);
}

const void *make_texture(const Color *texels, int width, int height)
{
    if (!texels || ((uintptr_t)texels & 3) || width > 512 || height > 512) return NULL;
    Tex3 *t = new_texture(width, height, GPU_RGB565);
    if (!t) return NULL;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) put16(t, x, y, native565(texels[y * width + x]));
    finish_texture(t);
    return t;
}

const void *make_indexed_texture(const uint8_t *indices, int width, int height)
{
    if (!indices || ((uintptr_t)indices & 15) || width < 16 || width > 512 || height < 8 || height > 512 ||
        (width & (width - 1)) || (height & (height - 1)) || texture_count == MAX_TEXTURES)
        return NULL;
    /* Expanded per palette when first drawn: the 3DS has no palette textures. */
    Tex3 *t = &textures[texture_count++];
    memset(t, 0, sizeof(*t));
    t->width = width;
    t->height = height;
    t->indices = indices;
    return t;
}

/* The texture to draw an 8-bit one with this palette (256 RGBA8 entries, PSP byte order). */
static Tex3 *expand(Tex3 *t, const void *clut)
{
    for (unsigned i = 0; i < 4; ++i)
        if (t->cluts[i] == clut) return t->expanded[i];
    unsigned slot = 0;
    while (slot < 4 && t->cluts[slot]) ++slot;
    if (slot == 4) return NULL;
    const uint32_t *palette = clut;
    bool solid = true, binary = true;
    for (unsigned i = 0; i < 256; ++i) {
        unsigned a = palette[i] >> 24;
        if (a != 255) solid = false;
        if (a != 0 && a != 255) binary = false;
    }
    Tex3 *out = new_texture(t->width, t->height, solid ? GPU_RGB565 : binary ? GPU_RGBA5551 : GPU_RGBA8);
    if (out) {
        for (int y = 0; y < t->height; ++y)
            for (int x = 0; x < t->width; ++x) {
                uint32_t c = palette[t->indices[y * t->width + x]];
                unsigned r = c & 255, g = (c >> 8) & 255, b = (c >> 16) & 255, a = c >> 24;
                if (solid) put16(out, x, y, (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3));
                else if (binary) put16(out, x, y, (uint16_t)((r >> 3) << 11 | (g >> 3) << 6 | (b >> 3) << 1 | (a >> 7)));
                else put32(out, x, y, r << 24 | g << 16 | b << 8 | a);
            }
        finish_texture(out);
    }
    t->cluts[slot] = clut;
    t->expanded[slot] = out;
    return out;
}

static unsigned next_power(int n)
{
    unsigned p = 8;
    while ((int)p < n) p <<= 1;
    return p;
}

/* Covers and baked skin texels stay immutable once drawn. Share disk uploads
 * between the workshop previews and gameplay, and keep each shape and format
 * distinct even if they refer to the same CPU address. */
static Tex3 *cached_image(const Color *source, int w, int h, bool disk)
{
    if (w > 1024 || h > 1024) return NULL;
    uintptr_t address = (uintptr_t)source;
    unsigned slot = ((address >> 4) ^ (address >> 13) ^ (unsigned)w ^ ((unsigned)h << 3) ^ disk)
                    & (IMAGE_CACHE_SLOTS - 1);
    ImageCacheEntry *entry = &image_cache[slot];
    while (entry->source) {
        if (entry->source == source && entry->width == w && entry->height == h && entry->disk == disk)
            return entry->texture;
        slot = (slot + 1) & (IMAGE_CACHE_SLOTS - 1);
        entry = &image_cache[slot];
    }
    Tex3 *t = new_texture((int)next_power(w), (int)next_power(h), disk ? GPU_RGBA5551 : GPU_RGB565);
    if (!t) return NULL;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            Color c = source[y * w + x];
            put16(t, x, y, disk ? native5551(c, inside_circle(x, y, w)) : native565(c));
        }
    finish_texture(t);
    *entry = (ImageCacheEntry){source, t, w, h, disk};
    return t;
}

/* ---- Frames ---- */

void gpu_begin(void)
{
    ensure_frame();
}

void gpu_filter_disks(bool on) { filter_disks = on; }

void present(void)
{
    ensure_frame();
    flush();
    bottom_screen_draw();
    flush();
    GSPGPU_FlushDataCache(pool, pool_used * sizeof(GpuVertex));
    C3D_FrameEnd(0);
    frame_open = false;
    if (!aptMainLoop()) platform_exit();
}

void bottom_begin(void)
{
    ensure_frame();
    if (on_bottom) return;
    flush();
    on_bottom = true;
    C3D_FrameDrawOn(bottom_target);
    set_ortho(BOTTOM_W, BOTTOM_H);
    clip_w = BOTTOM_W;
    clip_h = BOTTOM_H;
}

void bottom_end(void)
{
    if (!on_bottom) return;
    flush();
    on_bottom = false;
    target_top();
}

bool drawing_bottom(void) { return on_bottom; }

void draw_translate(int dx, int dy)
{
    offset_x = (float)dx;
    offset_y = (float)dy;
}

/* ---- Primitives ---- */

void rect(int x, int y, int w, int h, Color color)
{
    ensure_frame();
    if (!white) return;
    use(white, MODE_SOLID, false);
    sprite((float)x, (float)y, (float)(x + w), (float)(y + h), 0, 0, 1, 1, gpu_color(color));
}

void outline(int x, int y, int w, int h, Color color)
{
    rect(x, y, w, 1, color);
    rect(x, y + h - 1, w, 1, color);
    rect(x, y + 1, 1, h - 2, color);
    rect(x + w - 1, y + 1, 1, h - 2, color);
}

void half_tint_rect(int x, int y, int w, int h, Color color)
{
    ensure_frame();
    if (!white) return;
    use(white, MODE_BLEND, false);
    sprite((float)x, (float)y, (float)(x + w), (float)(y + h), 0, 0, 1, 1, (gpu_color(color) & 0xffffff) | 0x80000000u);
}

void blit_cpu_image(int x, int y, int w, int h, const Color *source)
{
    ensure_frame();
    if (!source || w <= 0 || h <= 0) return;
    Tex3 *t = cached_image(source, w, h, false);
    if (!t) return;
    use(t, MODE_SOLID, false);
    sprite((float)x, (float)y, (float)(x + w), (float)(y + h), 0, 0, (float)w, (float)h, 0xffffffffu);
}

void blit_cpu_image_scaled(int x, int y, int w, int h, int source_w, int source_h, const Color *source)
{
    ensure_frame();
    if (!source || w <= 0 || h <= 0 || source_w <= 0 || source_h <= 0) return;
    Tex3 *t = cached_image(source, source_w, source_h, false);
    if (!t) return;
    use(t, MODE_SOLID, true);
    sprite((float)x, (float)y, (float)(x + w), (float)(y + h), 0, 0, (float)source_w, (float)source_h, 0xffffffffu);
}

/* Cover the pixels of a disk of the given radius centred on pixel (x, y)
 * with the bound texture, whose inscribed circle lands on a radius of reach. */
static void disk_sprite(int x, int y, int radius, float reach, int side, uint32_t color)
{
    float half = side * 0.5f * (radius + 0.5f) / reach;
    sprite((float)(x - radius), (float)(y - radius), (float)(x + radius + 1), (float)(y + radius + 1),
           side * 0.5f - half, side * 0.5f - half, side * 0.5f + half, side * 0.5f + half, color);
}

void disk(int x, int y, int radius, Color color)
{
    ensure_frame();
    if (radius < 0 || !disk_mask) return;
    use(disk_mask, MODE_SOLID, filter_disks && radius > MASK_SIZE * 5 / 8);
    disk_sprite(x, y, radius, radius + 0.3f, MASK_SIZE, gpu_color(color));
}

void disk_texture(int x, int y, int radius, const Color *texels, int side)
{
    ensure_frame();
    if (radius < 1 || !texels || side < 8 || side > 64 || (side & (side - 1))) return;
    Tex3 *t = cached_image(texels, side, side, true);
    if (!t) return;
    use(t, MODE_SOLID, false);
    disk_sprite(x, y, radius, radius + 0.3f, side, 0xffffffffu);
}

void disk_image(int x, int y, int radius, const void *image, int side)
{
    ensure_frame();
    if (!image || radius < 1) return;
    use((Tex3 *)image, MODE_SOLID, filter_disks && radius > side * 5 / 8);
    disk_sprite(x, y, radius, radius + 0.3f, side, 0xffffffffu);
}

void light_disk(int x, int y, int radius, Color light)
{
    ensure_frame();
    if (radius < 1 || !glow_mask) return;
    use(glow_mask, MODE_GLOW, true);
    disk_sprite(x, y, radius, (float)radius, GLOW_SIZE, gpu_color(light));
}

void texture_rect(int x0, int y0, int x1, int y1, const void *texture, int width, int height,
                  float u0, float v0, float u1, float v1)
{
    ensure_frame();
    (void)width;
    (void)height;
    if (!texture) return;
    use((Tex3 *)texture, MODE_SOLID, false);
    sprite((float)x0, (float)y0, (float)x1, (float)y1, u0, v0, u1, v1, 0xffffffffu);
}

void gpu_triangles(const DrawTriangleBatch *batches, unsigned count)
{
    ensure_frame();
    if (!white) return;
    use(white, MODE_SOLID, false);
    for (unsigned i = 0; i < count; ++i) {
        const DrawTriangleBatch *batch = &batches[i];
        if (!batch->count || batch->count > (POOL_VERTICES - pool_used) / 3) continue;
        set_mode(batch->blend == BATCH_SOLID ? MODE_SOLID : batch->blend == BATCH_ADD ? MODE_GLOW : MODE_BLEND);
        GpuVertex *out = &pool[pool_used];
        for (unsigned t = 0; t < batch->count; ++t)
            for (unsigned k = 0; k < 3; ++k) {
                const DrawVertex *in = &batch->triangles[t].vertices[k];
                *out++ = (GpuVertex){0.5f, 0.5f, in->color, in->x, in->y, in->z};
            }
        pool_used += batch->count * 3;
    }
    set_mode(MODE_SOLID);
}

void gpu_triangles_persistent(const DrawTriangleBatch *batches, unsigned count)
{
    gpu_triangles(batches, count);
}

void gpu_textured_quads(const void *texture, int width, int height, const DrawTexturedQuad *quads, unsigned count)
{
    ensure_frame();
    (void)width;
    (void)height;
    if (!texture || !count || count > (POOL_VERTICES - pool_used) / 6) return;
    Tex3 *t = (Tex3 *)texture;
    use(t, MODE_SOLID, true);
    static const uint8_t corners[] = {0, 1, 2, 0, 2, 3};
    float iw = 1.0f / t->width, ih = 1.0f / t->height;
    for (unsigned i = 0; i < count; ++i) {
        const DrawTexturedQuad *quad = &quads[i];
        for (unsigned j = 0; j < 6; ++j) {
            unsigned k = corners[j];
            float u = quad->u + (k == 1 || k == 2 ? quad->width - .5f : .5f);
            float v = quad->v + (k >= 2 ? quad->height - .5f : .5f);
            DrawPoint p = quad->corners[k];
            pool[pool_used++] = (GpuVertex){u * iw, 1.0f - v * ih, 0xffffffffu, p.x, p.y, 0};
        }
    }
}

void gpu_scene_begin(const float projection[16], const float view[16])
{
    ensure_frame();
    flush();
    /* both column-major: element (row i, column j) is m[j * 4 + i] */
    float m[4][4];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            float sum = 0;
            for (int k = 0; k < 4; ++k) sum += projection[k * 4 + i] * view[j * 4 + k];
            m[i][j] = sum;
        }
    set_projection(m);
}

void gpu_scene_triangles(SceneTexture texture, SceneBlend blend, const SceneVertex *vertices, unsigned count)
{
    ensure_frame();
    if (!texture.texels || !count || !room(count)) return;
    Tex3 *t = (Tex3 *)texture.texels;
    if (t->indices) t = texture.clut ? expand(t, texture.clut) : NULL;
    if (!t) return;
    use(t, blend == SCENE_ADD ? MODE_GLOW : blend == SCENE_BLEND ? MODE_BLEND : MODE_SOLID, true);
    GpuVertex *out = &pool[pool_used];
    for (unsigned i = 0; i < count; ++i)
        out[i] = (GpuVertex){vertices[i].u, 1.0f - vertices[i].v, vertices[i].color,
                             vertices[i].x, vertices[i].y, vertices[i].z};
    pool_used += count;
}

void gpu_scene_end(void)
{
    if (!frame_open) return;
    flush();
    set_ortho(clip_w, clip_h);
}

/* ---- Text and icons ---- */

static void draw_mask(int x, int y, int w, int h, int u, int v, uint32_t tint)
{
    int pad = on_bottom ? 0 : 1;
    sprite((float)(x - pad), (float)(y - pad), (float)(x + w + pad), (float)(y + h + pad),
           (float)(u - pad), (float)(v - pad), (float)(u + w + pad), (float)(v + h + pad), tint);
}

void locale_draw_layout(int x, int y, int scale, Color color, float squeeze,
                        const LocalGlyph *glyphs, unsigned count)
{
    ensure_frame();
    unsigned masks_count;
    const uint8_t *coverage;
    const LocalMask *masks = locale_masks(&masks_count, &coverage);
    float sy = locale_scale(scale), sx = sy * squeeze;
    float origin_x = x, origin_y = y;
    if (!on_bottom) {
        const float dx = (float)WIDTH / top_columns, dy = (float)HEIGHT / TOP_H;
        origin_x = roundf((origin_x + offset_x) / dx) * dx - offset_x;
        origin_y = roundf((origin_y + offset_y) / dy) * dy - offset_y;
    }
    uint32_t tint = gpu_color(color);
    for (unsigned i = 0; i < count; ++i) {
        if (glyphs[i].glyph >= masks_count) continue;
        const LocalMask *m = &masks[glyphs[i].glyph];
        Tex3 *texture = locale_atlas[m->page];
        if (!texture) continue;
        use(texture, MODE_BLEND, true);
        float left = origin_x + glyphs[i].x * sx / 16, top = origin_y + glyphs[i].y * sy / 16;
        sprite(left - sx, top - sy, left + (m->width + 1) * sx, top + (m->height + 1) * sy,
               m->u - 1, m->v - 1, m->u + m->width + 1, m->v + m->height + 1, tint);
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
    ensure_frame();
    bool native = !on_bottom && top_font[face_index].texture;
    const FontAtlas *atlas = native ? &top_font[face_index] : &bottom_font[face_index];
    if (!atlas->texture) return;
    UiFont font = ui_fonts[face_index][size_index];
    uint32_t tint = gpu_color(color);
    use(atlas->texture, MODE_BLEND, !native && !on_bottom);
    const float dx = (float)WIDTH / top_columns, dy = (float)HEIGHT / TOP_H;
    for (; *text; ++text) {
        unsigned g = glyph_index((unsigned char)*text);
        const UiGlyph *glyph = &font.glyphs[g];
        GlyphSprite m = atlas->glyph[size_index][g];
        if (m.w && m.h) {
            if (native) {
                float left = roundf((x + offset_x) / dx) * dx - offset_x;
                float top = wide_text ? roundf((y + offset_y) / dy) * dy - offset_y + m.top * dy :
                                        roundf((y + glyph->top + offset_y) / dy) * dy - offset_y;
                sprite(left, top, left + m.w * dx, top + m.h * dy,
                       m.u, m.v, m.u + m.w, m.v + m.h, tint);
            } else {
                draw_mask(x, y + glyph->top, m.w, m.h, m.u, m.v, tint);
            }
        }
        x += glyph->advance;
    }
}

void icon_layer(int x, int y, unsigned id, Color color)
{
    ensure_frame();
    if (!icon_atlas || id >= ICON_COUNT) return;
    const UiIconMask *m = &ui_icon_masks[id];
    use(icon_atlas, MODE_BLEND, !on_bottom);
    draw_mask(x, y, m->width, m->height, icon_u[id], icon_v[id], gpu_color(color));
}
