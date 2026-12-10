/* The 3DS drawing back end: the calls of arcade.h on citro3d.
 *
 * Every frame is a GPU frame here (the PSP's CPU frames, used by the
 * launcher, are drawn by the GPU too). The game's 480x272 frame goes to the
 * top screen scaled by 5/6 to 400x227, centred, through a 2x supersampled
 * target that the display transfer filters down, so small text stays
 * readable. The bottom screen is drawn at 1:1 between bottom_begin() and
 * bottom_end().
 *
 * Colours stay in the PSP's RGB565 order (red in the low bits), since game
 * code mixes channels itself; they are converted where they reach the GPU. */
#include "arcade.h"
#include "platform_3ds.h"
#include "ui_backend.h"
#include <3ds.h>
#include <citro3d.h>
#include <string.h>
#include "roadtrip_shaders_shbin.h"

typedef struct {
    uint16_t offset;
    uint8_t width, height;
    int8_t top;
    uint8_t advance;
} UiGlyph;

#include "ui_font_data.h"
#include "ui_icon_data.h"

typedef struct { const UiGlyph *glyphs; const uint8_t *coverage; } UiFont;

static UiFont ui_font(int scale)
{
    if (scale <= 1) return (UiFont){small_glyphs, small_coverage};
    if (scale == 2) return (UiFont){medium_glyphs, medium_coverage};
    return (UiFont){large_glyphs, large_coverage};
}

static unsigned glyph_index(unsigned char c) { return (c >= 32 && c <= 126 ? c : '?') - 32; }

/* ---- Targets and frames ---- */

enum {
    TOP_SS = 2,                      /* supersampling of the top screen */
    TOP_W = 400, TOP_H = 240,
    POOL_VERTICES = 65536,
    MASK_SIZE = 64, GLOW_SIZE = 32, WHITE_SIZE = 8, ATLAS_W = 512, ATLAS_H = 256,
    ICON_ATLAS_W = 256, ICON_ATLAS_H = 128,
};
/* Height of the game frame on the top screen, and the bars above and below it. */
#define TOP_FRAME_H (HEIGHT * (float)TOP_W / WIDTH)
#define TOP_BAR ((TOP_H - TOP_FRAME_H) / 2)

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
    /* Images uploaded from CPU memory on first use (blit_cpu_image, disk_texture). */
    const void *source;
    uint32_t source_sum;
} Tex3;

enum { MAX_TEXTURES = 192 };
static Tex3 textures[MAX_TEXTURES];
static unsigned texture_count;
static Tex3 *disk_mask, *glow_mask, *white, *atlas, *icon_atlas;
static uint16_t glyph_u[3][95], glyph_v[3][95];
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
 * clips z to [-w, 0]: turn a GL-style clip-space matrix into that. y_scale
 * shrinks the picture vertically (the top screen's letterbox). */
static void set_projection(const float m[4][4], float y_scale)
{
    float r[4][4];
    for (int j = 0; j < 4; ++j) {
        r[0][j] = y_scale * m[1][j];             /* across the portrait buffer: the screen's y */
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

static void set_ortho(float width, float height, float y_scale)
{
    const float m[4][4] = {
        {2.0f / width, 0, 0, -1}, {0, -2.0f / height, 0, 1}, {0, 0, 1, 0}, {0, 0, 0, 1},
    };
    set_projection(m, y_scale);
}

static void target_top(void)
{
    C3D_FrameDrawOn(top_target);
    set_ortho(WIDTH, HEIGHT, TOP_FRAME_H / TOP_H);
    /* Keep triangles inside the game frame. The target is portrait: its x runs down the screen. */
    int bar = (int)(TOP_BAR * TOP_SS + 0.5f);
    C3D_SetScissor(GPU_SCISSOR_NORMAL, (u32)bar, 0, (u32)(TOP_H * TOP_SS - bar), TOP_W * TOP_SS);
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

static bool room(unsigned vertices) { return pool_used + vertices <= POOL_VERTICES; }

/* Draw [x0, x1) x [y0, y1) with texture coordinates from (u0, v0) to (u1, v1)
 * in texels of the bound texture, clipped to the current screen. */
static void sprite(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32_t color)
{
    x0 += offset_x;
    x1 += offset_x;
    y0 += offset_y;
    y1 += offset_y;
    if (x0 < 0) { u0 -= x0 * (u1 - u0) / (x1 - x0); x0 = 0; }
    if (y0 < 0) { v0 -= y0 * (v1 - v0) / (y1 - y0); y0 = 0; }
    if (x1 > clip_w) { u1 -= (x1 - clip_w) * (u1 - u0) / (x1 - x0); x1 = clip_w; }
    if (y1 > clip_h) { v1 -= (y1 - clip_h) * (v1 - v0) / (y1 - y0); y1 = clip_h; }
    if (!(x0 < x1 && y0 < y1) || !room(6) || !bound) return;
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

static void build_atlas(Tex3 *t)
{
    int x = 0, y = 0, shelf = 0;
    for (int scale = 1; scale <= 3; ++scale) {
        UiFont font = ui_font(scale);
        for (int g = 0; g < 95; ++g) {
            const UiGlyph *glyph = &font.glyphs[g];
            const uint8_t *mask = font.coverage + glyph->offset;
            if (x + glyph->width > ATLAS_W) { x = 0; y += shelf; shelf = 0; }
            glyph_u[scale - 1][g] = (uint16_t)x;
            glyph_v[scale - 1][g] = (uint16_t)y;
            for (int row = 0; row < glyph->height; ++row)
                for (int col = 0; col < glyph->width; ++col) {
                    unsigned i = (unsigned)(row * glyph->width + col);
                    unsigned alpha = i % 2 ? mask[i / 2] & 15 : mask[i / 2] >> 4;
                    put16(t, x + col, y + row, (uint16_t)(0xfff0 | alpha));
                }
            x += glyph->width + 1;
            if (glyph->height + 1 > shelf) shelf = glyph->height + 1;
        }
    }
    finish_texture(t);
}

static unsigned icon_alpha(const UiIconMask *m, unsigned i)
{
    const uint8_t *p = ui_icon_coverage + m->offset;
    return i % 2 ? p[i / 2] & 15 : p[i / 2] >> 4;
}

static bool build_icon_atlas(Tex3 *t)
{
    int x = 0, y = 0, shelf = 0;
    for (unsigned id = 0; id < ICON_COUNT; ++id) {
        const UiIconMask *m = &ui_icon_masks[id];
        if (x + m->width > ICON_ATLAS_W) { x = 0; y += shelf; shelf = 0; }
        if (y + m->height > ICON_ATLAS_H) return false;
        icon_u[id] = (uint16_t)x;
        icon_v[id] = (uint16_t)y;
        for (int row = 0; row < m->height; ++row)
            for (int col = 0; col < m->width; ++col)
                put16(t, x + col, y + row, (uint16_t)(0xfff0 | icon_alpha(m, (unsigned)(row * m->width + col))));
        x += m->width + 1;
        if (m->height + 1 > shelf) shelf = m->height + 1;
    }
    finish_texture(t);
    return true;
}

#define TRANSFER_FLAGS(scale) \
    (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
     GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
     GX_TRANSFER_SCALING(scale))

void draw_init(void)
{
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 4);
    top_target = C3D_RenderTargetCreate(TOP_H * TOP_SS, TOP_W * TOP_SS, GPU_RB_RGBA8, -1);
    C3D_RenderTargetSetOutput(top_target, GFX_TOP, GFX_LEFT, TRANSFER_FLAGS(GX_TRANSFER_SCALE_XY));
    bottom_target = C3D_RenderTargetCreate(BOTTOM_H, BOTTOM_W, GPU_RB_RGBA8, -1);
    C3D_RenderTargetSetOutput(bottom_target, GFX_BOTTOM, GFX_LEFT, TRANSFER_FLAGS(GX_TRANSFER_SCALE_NO));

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
    atlas = new_texture(ATLAS_W, ATLAS_H, GPU_RGBA4);
    if (atlas) build_atlas(atlas);
    icon_atlas = new_texture(ICON_ATLAS_W, ICON_ATLAS_H, GPU_RGBA4);
    if (icon_atlas && !build_icon_atlas(icon_atlas)) icon_atlas = NULL;
}

/* ---- Textures for games ---- */

const void *make_disk_image(const Color *texels, int side)
{
    if (!texels || side < 8 || side > MASK_SIZE || (side & (side - 1))) return NULL;
    Tex3 *t = new_texture(side, side, GPU_RGBA5551);
    if (!t) return NULL;
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x)
            put16(t, x, y, native5551(texels[y * side + x], inside_circle(x, y, side)));
    finish_texture(t);
    return t;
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

/* A few texels, to notice when an image drawn from CPU memory has changed. */
static uint32_t sample_sum(const Color *texels, unsigned count)
{
    uint32_t sum = 2166136261u;
    for (unsigned i = 0; i < 16; ++i) sum = (sum ^ texels[(count - 1) * i / 15]) * 16777619u;
    return sum;
}

static unsigned next_power(int n)
{
    unsigned p = 8;
    while ((int)p < n) p <<= 1;
    return p;
}

/* The texture holding a CPU image (top-left aligned), uploaded on first use
 * and again whenever its sampled texels change. */
static Tex3 *cached_image(const Color *source, int w, int h, bool disk)
{
    uint32_t sum = sample_sum(source, (unsigned)(w * h));
    Tex3 *t = NULL;
    for (unsigned i = 0; i < texture_count; ++i)
        if (textures[i].source == source && textures[i].width >= w && textures[i].height >= h) {
            t = &textures[i];
            break;
        }
    if (t && t->source_sum == sum) return t;
    if (!t) {
        t = new_texture((int)next_power(w), (int)next_power(h), disk ? GPU_RGBA5551 : GPU_RGB565);
        if (!t) return NULL;
        t->source = source;
    }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            Color c = source[y * w + x];
            put16(t, x, y, disk ? native5551(c, inside_circle(x, y, w)) : native565(c));
        }
    finish_texture(t);
    t->source_sum = sum;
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
    set_ortho(BOTTOM_W, BOTTOM_H, 1.0f);
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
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
        if (!batch->count || !room(batch->count * 3)) continue;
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

void gpu_textured_quads(const void *texture, int width, int height, const DrawTexturedQuad *quads, unsigned count)
{
    ensure_frame();
    (void)width;
    (void)height;
    if (!texture || !count || !room(count * 6)) return;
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
    set_projection(m, on_bottom ? 1.0f : TOP_FRAME_H / TOP_H);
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
    if (on_bottom) set_ortho(BOTTOM_W, BOTTOM_H, 1.0f);
    else set_ortho(WIDTH, HEIGHT, TOP_FRAME_H / TOP_H);
}

/* ---- Text and icons ---- */

int label_width(int scale, const char *text)
{
    UiFont font = ui_font(scale);
    int width = 0;
    for (; *text; ++text) width += font.glyphs[glyph_index((unsigned char)*text)].advance;
    return width;
}

void label(int x, int y, int scale, Color color, const char *text)
{
    ensure_frame();
    if (!atlas) return;
    UiFont font = ui_font(scale);
    int f = scale <= 1 ? 0 : scale == 2 ? 1 : 2;
    uint32_t tint = gpu_color(color);
    use(atlas, MODE_BLEND, false);
    for (; *text; ++text) {
        unsigned g = glyph_index((unsigned char)*text);
        const UiGlyph *glyph = &font.glyphs[g];
        int top = y + glyph->top, u = glyph_u[f][g], v = glyph_v[f][g];
        if (glyph->width && glyph->height)
            sprite((float)x, (float)top, (float)(x + glyph->width), (float)(top + glyph->height),
                   (float)u, (float)v, (float)(u + glyph->width), (float)(v + glyph->height), tint);
        x += glyph->advance;
    }
}

void icon_layer(int x, int y, unsigned id, Color color)
{
    ensure_frame();
    if (!icon_atlas || id >= ICON_COUNT) return;
    const UiIconMask *m = &ui_icon_masks[id];
    use(icon_atlas, MODE_BLEND, false);
    sprite((float)x, (float)y, (float)(x + m->width), (float)(y + m->height), icon_u[id], icon_v[id],
           (float)(icon_u[id] + m->width), (float)(icon_v[id] + m->height), gpu_color(color));
}
