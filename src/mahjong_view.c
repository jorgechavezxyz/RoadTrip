#include "mahjong_view.h"
#include "arcade.h"

#include <math.h>
#include <string.h>

enum { EFFECTS = 6, MATCH_FRAMES = 33, DEAL_FRAMES = 47, TABLE_TRIANGLES = 5500 };
static const float pi = 3.14159265f;

typedef struct { float x, y, z; } Point3;
typedef struct {
    Point3 origin;
    float scale, pitch, spin, depth;
    uint8_t face, state;
    bool hidden, blocked;
} TilePose;

typedef struct { int first, second; uint8_t face, age; } TileMatchFx;

enum { TILE_BLOCKED, TILE_FREE, TILE_CURSOR, TILE_SELECTED, TILE_HINT };

typedef struct { Color face, bevel, base, felt, seam; } TableColors;
static const TableColors styles[] = {
    {RGB(255, 236, 193), RGB(211, 186, 136), RGB(34, 113, 93), RGB(24, 79, 65), RGB(71, 135, 113)},
    {RGB(222, 240, 253), RGB(146, 178, 208), RGB(42, 92, 163), RGB(29, 48, 90), RGB(69, 108, 165)},
    {RGB(255, 228, 205), RGB(220, 161, 132), RGB(143, 63, 76), RGB(80, 42, 62), RGB(151, 76, 99)}
};
static const Color suit_colors[] = {RGB(156, 48, 55), RGB(20, 103, 69), RGB(36, 78, 154)};

static TileMatchFx effects[EFFECTS];
static unsigned next_effect, deal_age = DEAL_FRAMES, clock_frame;
static float lift[TILE_CELLS], drops[TILE_LAYER];
static MahjongViewport view;
static const TableColors *colors, *felt;
static DrawTriangle mesh[TABLE_TRIANGLES] __attribute__((aligned(16)));
static unsigned count;

static float clamp(float t) { return fminf(1, fmaxf(0, t)); }
static float ease(float t) { t = clamp(t); return t * t * (3 - 2 * t); }

void mahjong_view_clear(void)
{
    memset(effects, 0, sizeof(effects));
    memset(lift, 0, sizeof(lift));
    memset(drops, 0, sizeof(drops));
    next_effect = clock_frame = 0;
    deal_age = DEAL_FRAMES;
}

void mahjong_view_deal(void)
{
    mahjong_view_clear();
    deal_age = 0;
}

void mahjong_view_step(void)
{
    ++clock_frame;
    if (deal_age < DEAL_FRAMES) ++deal_age;
    for (int i = 0; i < TILE_LAYER; ++i) drops[i] = drops[i] < .02f ? 0 : drops[i] * .76f;
    for (unsigned i = 0; i < EFFECTS; ++i)
        if (effects[i].face && ++effects[i].age >= MATCH_FRAMES) effects[i].face = 0;
}

void mahjong_view_drop(const TileBoard *before, const TileBoard *after)
{
    float pending[TILE_LAYER] = {0};
    for (int dest = 0; dest < TILE_LAYER; ++dest) {
        if (!after->face[dest]) continue;
        /* Gravity pairs occupy mirrored columns, so a face occurs at most
         * once in a column. Find its prior height and carry any in-flight fall. */
        for (int src = dest; src >= 0; src -= TILE_W)
            if (before->face[src] == after->face[dest]) {
                pending[dest] = drops[src] + (dest - src) / TILE_W;
                break;
            }
    }
    memcpy(drops, pending, sizeof(drops));
}

void mahjong_view_match(int first, int second, unsigned face)
{
    effects[next_effect] = (TileMatchFx){first, second, (uint8_t)face, 0};
    next_effect = (next_effect + 1) % EFFECTS;
}

/* Central perspective. Height changes both the apparent y and depth, so
 * stacked tiles and tiles during a flip occlude the table consistently. */
static DrawPoint project(Point3 p)
{
    float depth = p.y * .42f + p.z * .91f;
    float focal = view.cell_h * 17.0f;
    float scale = focal / (focal - depth);
    return (DrawPoint){view.x + view.cell_w * (TILE_W * .5f) + p.x * scale,
                      view.y + view.cell_h * (TILE_H * .5f) + (p.y * .87f - p.z * .49f) * scale};
}

static float winding(DrawPoint a, DrawPoint b, DrawPoint c)
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

static void triangle(DrawPoint a, DrawPoint b, DrawPoint c, Color color, float alpha)
{
    if (count < TABLE_TRIANGLES) {
        mesh[count++] = (DrawTriangle){{draw_vertex_alpha(a, color, alpha), draw_vertex_alpha(b, color, alpha),
                                       draw_vertex_alpha(c, color, alpha)}};
    }
}

static void quad(DrawPoint a, DrawPoint b, DrawPoint c, DrawPoint d, Color color, float alpha)
{
    triangle(a, b, c, color, alpha);
    triangle(a, c, d, color, alpha);
}

static void slab(float x, float y, float w, float h, float z, Color color)
{
    quad(project((Point3){x, y, z}), project((Point3){x + w, y, z}),
         project((Point3){x + w, y + h, z}), project((Point3){x, y + h, z}), color, 1);
}

typedef struct {
    Point3 at;
    float cp, sp, cr, sr, scale;
} Transform;

static Transform transform(TilePose pose)
{
    return (Transform){pose.origin, cosf(pose.pitch), sinf(pose.pitch),
                       cosf(pose.spin), sinf(pose.spin), pose.scale};
}

static DrawPoint corner(Transform t, float x, float y, float z)
{
    float ry = y * t.cp - z * t.sp;
    float rz = y * t.sp + z * t.cp;
    return project((Point3){t.at.x + t.scale * (x * t.cr - ry * t.sr),
                            t.at.y + t.scale * (x * t.sr + ry * t.cr), t.at.z + t.scale * rz});
}

static void octagon(DrawPoint points[8], Transform t, float w, float h, float chamfer, float z)
{
    const float x[] = {-w + chamfer, w - chamfer, w, w, w - chamfer, -w + chamfer, -w, -w};
    const float y[] = {-h, -h, -h + chamfer, h - chamfer, h, h, h - chamfer, -h + chamfer};
    for (unsigned i = 0; i < 8; ++i) points[i] = corner(t, x[i], y[i], z);
}

static void surface(const DrawPoint points[8], Color color)
{
    for (int i = 1; i < 7; ++i) triangle(points[0], points[i], points[i + 1], color, 1);
}

static void sidewall(const DrawPoint low[8], const DrawPoint high[8], Color near, Color far)
{
    for (int i = 0; i < 8; ++i) {
        int j = (i + 1) & 7;
        if (winding(low[i], low[j], high[j]) > 0)
            quad(low[i], low[j], high[j], high[i], i >= 3 && i <= 5 ? near : far, 1);
    }
}

static void ink(Transform t, float x, float y, float w, float h, float z, Color color)
{
    quad(corner(t, x, y, z), corner(t, x + w, y, z),
         corner(t, x + w, y + h, z), corner(t, x, y + h, z), color, 1);
}

static void insignia(Transform t, unsigned face, bool blocked, float z)
{
    static const uint8_t digits[] = {0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};
    static const int segment[][4] = {
        {0,0,5,1}, {4,0,1,4}, {4,4,1,4}, {0,7,5,1}, {0,4,1,4}, {0,0,1,4}, {0,3,5,2}
    };
    unsigned suit = (face - 1) / 9;
    Color color = blocked ? RGB(107, 86, 63) : suit_colors[suit];
    float unit = view.cell_h * .077f;
    float x = -view.cell_w * .29f, y = -unit * 3.9f;
    for (int i = 0; i < 7; ++i)
        if (digits[(face - 1) % 9] & (1 << i))
            ink(t, x + segment[i][0] * unit, y + segment[i][1] * unit,
                segment[i][2] * unit, segment[i][3] * unit, z, color);
    float cx = view.cell_w * .215f, r = view.cell_w * .130f;
    if (suit == 0) {
        DrawPoint p[8];
        for (int i = 0; i < 8; ++i) {
            float a = (float)i * (pi / 4);
            p[i] = corner(t, cx + cosf(a) * r, sinf(a) * r, z);
        }
        surface(p, color);
    } else if (suit == 1) {
        ink(t, cx - r, -r * .30f, 2 * r, r * .60f, z, color);
        ink(t, cx - r * .30f, -r, r * .60f, 2 * r, z, color);
    } else {
        float edge = r * .44f;
        ink(t, cx - r, -r, 2 * r, edge, z, color);
        ink(t, cx - r, r - edge, 2 * r, edge, z, color);
        ink(t, cx - r, -r + edge, edge, 2 * (r - edge), z, color);
        ink(t, cx + r - edge, -r + edge, edge, 2 * (r - edge), z, color);
    }
}

static void draw_tile(TilePose pose)
{
    float w = view.cell_w * .451f, h = view.cell_h * .458f;
    float mid_z = view.cell_h * .123f, top_z = view.cell_h * .198f;
    Transform t = transform(pose);
    DrawPoint low[8], mid[8], top[8];
    octagon(low, t, w, h, h * .14f, 0);
    octagon(mid, t, w, h, h * .14f, mid_z);
    octagon(top, t, w * .91f, h * .91f, h * .12f, top_z);

    bool face_up = winding(top[0], top[1], top[2]) > 0;
    if (!face_up) surface(low, colors->base);
    sidewall(low, mid, colors->base, RGB(24, 60, 60));
    Color edge = colors->bevel;
    if (pose.state == TILE_SELECTED) edge = RGB(78, 251, 184);
    else if (pose.state == TILE_HINT) edge = RGB(255, 210, 82);
    else if (pose.state == TILE_CURSOR) edge = RGB(255, 250, 214);
    sidewall(mid, top, edge, colors->bevel);
    if (!face_up) return;

    Color face = pose.hidden ? (pose.blocked ? RGB(28, 53, 51) : colors->base) : pose.blocked ? RGB(192, 173, 136) : colors->face;
    surface(top, edge);
    DrawPoint inlay[8];
    float inset = pose.state >= TILE_CURSOR ? .80f : .88f;
    octagon(inlay, t, w * inset, h * inset, h * .105f, top_z);
    surface(inlay, face);
    if (pose.hidden) {
        float r = view.cell_h * .195f;
        quad(corner(t, 0, -r, top_z), corner(t, r, 0, top_z), corner(t, 0, r, top_z),
             corner(t, -r, 0, top_z), colors->seam, 1);
    } else {
        insignia(t, pose.face, pose.blocked, top_z);
    }
}

static Point3 position(int cell)
{
    int at = cell % TILE_LAYER;
    return (Point3){(at % TILE_W - (TILE_W - 1) * .5f) * view.cell_w,
                    (at / TILE_W - (TILE_H - 1) * .5f) * view.cell_h,
                    cell >= TILE_LAYER ? view.cell_h * .197f : 0};
}

static void insert(TilePose tiles[], unsigned *used, TilePose tile)
{
    tile.depth = tile.origin.y * .42f + tile.origin.z * .91f;
    unsigned i = (*used)++;
    while (i && tiles[i - 1].depth > tile.depth) {
        tiles[i] = tiles[i - 1];
        --i;
    }
    tiles[i] = tile;
}

static void shadow(TilePose pose)
{
    Point3 p = pose.origin;
    p.y += view.cell_h * .11f;
    p.x += view.cell_w * .08f;
    p.z = 0;
    DrawPoint points[8];
    octagon(points, transform((TilePose){.origin = p, .scale = pose.scale}),
            view.cell_w * .45f, view.cell_h * .44f, view.cell_h * .11f, 0);
    for (int i = 1; i < 7; ++i) triangle(points[0], points[i], points[i + 1], RGB(7, 18, 25), .44f);
}

static void background(void)
{
    float w = view.cell_w * 4.01f, h = view.cell_h * 2.13f;
    slab(-w - 3, -h, 2 * w + 6, 2 * h + 4, -4, RGB(9, 21, 26));
    slab(-w, -h, 2 * w, 2 * h, 0, felt->felt);
    float b = 2;
    slab(-w, -h, 2 * w, b, .1f, felt->seam);
    slab(-w, h - b, 2 * w, b, .1f, felt->seam);
    slab(-w, -h, b, 2 * h, .1f, felt->seam);
    slab(w - b, -h, b, 2 * h, .1f, felt->seam);
    for (int row = 1; row < TILE_H; ++row)
        slab(-w + b, (row - TILE_H * .5f) * view.cell_h, 2 * w - 2 * b, 1, .1f, felt->seam);
}

static void sparks(Point3 p, unsigned age, unsigned face)
{
    if (age >= 20) return;
    float time = (float)age / 20;
    DrawPoint center = project(p);
    Color color = suit_colors[(face - 1) / 9];
    for (int i = 0; i < 9; ++i) {
        float angle = (float)i * (2 * pi / 9) + face * .71f;
        float dx = cosf(angle) * (8 + 36 * time), dy = sinf(angle) * (5 + 23 * time) - 8 * time;
        DrawPoint at = {center.x + dx, center.y + dy};
        float r = 2.7f * (1 - time);
        quad((DrawPoint){at.x, at.y - 2 * r}, (DrawPoint){at.x + r, at.y},
             (DrawPoint){at.x, at.y + 2 * r}, (DrawPoint){at.x - r, at.y},
             i % 3 ? RGB(255, 233, 153) : color, 1 - time);
    }
}

void mahjong_view_draw(MahjongViewport area, const TileBoard *board, int cursor, int selected,
                      int hint_first, int hint_second, bool hidden, unsigned style, unsigned cloth)
{
    view = area;
    colors = &styles[style % (sizeof(styles) / sizeof(styles[0]))];
    felt = &styles[cloth % (sizeof(styles) / sizeof(styles[0]))];
    TilePose tiles[TILE_CELLS + EFFECTS * 2];
    unsigned used = 0;
    int visible_cursor = board->face[cursor + TILE_LAYER] ? cursor + TILE_LAYER : cursor;
    count = 0;
    background();
    unsigned shadows = count;
    for (int i = 0; i < TILE_CELLS; ++i) {
        if (!board->face[i]) continue;
        bool free = tile_free(board, i);
        TilePose tile = {.origin = position(i), .scale = 1, .face = board->face[i],
                         .blocked = !free, .state = i == selected ? TILE_SELECTED : i == hint_first || i == hint_second ? TILE_HINT :
                                  i == visible_cursor ? TILE_CURSOR : free ? TILE_FREE : TILE_BLOCKED,
                         .hidden = hidden && i != selected && i != hint_first && i != hint_second};
        float selected_height = i == selected ? view.cell_h * (.14f + .025f * sinf(clock_frame * .15f)) : 0;
        lift[i] += (selected_height - lift[i]) * .35f;
        tile.origin.z += lift[i];
        if (i < TILE_LAYER) tile.origin.y -= drops[i] * view.cell_h;
        if (deal_age < DEAL_FRAMES) {
            int stagger = (i % TILE_W) * 2 + (i % TILE_LAYER / TILE_W) * 2 + (i >= TILE_LAYER ? 5 : 0);
            float t = ease(((float)deal_age - stagger) / 18);
            if (deal_age < (unsigned)stagger) continue;
            tile.origin.x *= .82f + .18f * t;
            tile.origin.y -= view.cell_h * .57f * (1 - t);
            tile.origin.z += view.cell_h * .74f * (1 - t);
            tile.pitch = -.62f * (1 - t);
            tile.scale = .78f + .22f * t;
        }
        shadow(tile);
        insert(tiles, &used, tile);
    }

    for (unsigned i = 0; i < EFFECTS; ++i) {
        TileMatchFx fx = effects[i];
        if (!fx.face) continue;
        for (int k = 0; k < 2; ++k) {
            Point3 at = position(k ? fx.second : fx.first);
            float t = (float)fx.age / MATCH_FRAMES, slide = ease((t - .18f) / .82f);
            TilePose tile = {.origin = at, .scale = 1 - .94f * slide, .face = fx.face, .state = TILE_SELECTED};
            tile.origin.x += ((k ? 1 : -1) * view.cell_w * .32f - at.x) * slide;
            tile.origin.y += (view.cell_h * .38f - at.y) * slide;
            tile.origin.z += view.cell_h * (sinf(t * pi) * 1.05f + .12f);
            tile.pitch = t * (k ? -1 : 1) * 1.6f * pi;
            tile.spin = .97f * slide * (k ? 1 : -1);
            if (tile.scale > .12f) insert(tiles, &used, tile);
        }
    }

    unsigned solids = count;
    if (!board->face[visible_cursor]) {
        Point3 p = position(cursor);
        float w = view.cell_w * .39f, h = view.cell_h * .40f;
        slab(p.x - w, p.y - h, 2 * w, 2, .2f, colors->seam);
        slab(p.x - w, p.y + h, 2 * w, 2, .2f, colors->seam);
        slab(p.x - w, p.y - h, 2, 2 * h, .2f, colors->seam);
        slab(p.x + w, p.y - h, 2, 2 * h, .2f, colors->seam);
    }
    for (unsigned i = 0; i < used; ++i) draw_tile(tiles[i]);
    unsigned particles = count;
    for (unsigned i = 0; i < EFFECTS; ++i) {
        TileMatchFx fx = effects[i];
        if (!fx.face) continue;
        Point3 first = position(fx.first), second = position(fx.second);
        sparks(first, fx.age, fx.face);
        sparks(second, fx.age, fx.face);
    }
    gpu_triangles((const DrawTriangleBatch[]){
        {mesh, shadows, BATCH_SOLID}, {mesh + shadows, solids - shadows, BATCH_ALPHA},
        {mesh + solids, particles - solids, BATCH_SOLID}, {mesh + particles, count - particles, BATCH_ALPHA}
    }, 4);
}
