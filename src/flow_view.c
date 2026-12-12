#include "flow_view.h"

#include <math.h>
#include <string.h>

enum { MAX_MESH = 4000, DEAL_DURATION = 42, BURST_DURATION = 33, WIN_DURATION = 78 };
static const float pi = 3.14159265f;
static const Color palettes[][PIPE_PAIRS] = {
    {RGB(242,106,107), RGB(105,185,249), RGB(252,200,88), RGB(97,212,153),
     RGB(207,146,254), RGB(249,151,82), RGB(89,217,225), RGB(241,146,195)},
    {RGB(244,111,95), RGB(151,171,255), RGB(255,225,111), RGB(126,216,148),
     RGB(196,164,244), RGB(249,165,111), RGB(122,213,221), RGB(245,158,194)},
    {RGB(245,131,153), RGB(99,161,250), RGB(241,217,114), RGB(94,222,175),
     RGB(197,157,247), RGB(248,166,103), RGB(103,221,234), RGB(253,169,212)}
};
static const Color table_base[] = {RGB(16,34,51), RGB(40,29,47), RGB(13,43,53)};
static const Color table_top[] = {RGB(40,63,89), RGB(69,47,76), RGB(33,75,80)};

typedef struct { float x, y; } XY;
typedef struct { XY at; float height; unsigned pair; } Marker;
static FlowViewport view;
static int side;
static unsigned tick, deal_age = DEAL_DURATION, win_age = WIN_DURATION;
static uint8_t burst[PIPE_PAIRS];
static DrawTriangle mesh[MAX_MESH] __attribute__((aligned(16)));
static unsigned used;

Color flow_color(unsigned palette, unsigned pair)
{
    return palettes[palette % (sizeof(palettes) / sizeof(palettes[0]))][pair % PIPE_PAIRS];
}

void flow_view_clear(void)
{
    tick = 0;
    deal_age = DEAL_DURATION;
    win_age = WIN_DURATION;
    memset(burst, BURST_DURATION, sizeof(burst));
}

void flow_view_deal(void)
{
    flow_view_clear();
    deal_age = 0;
}

void flow_view_connect(unsigned pair)
{
    if (pair < PIPE_PAIRS) burst[pair] = 0;
}

void flow_view_win(void) { win_age = 0; }

void flow_view_step(void)
{
    ++tick;
    if (deal_age < DEAL_DURATION) ++deal_age;
    if (win_age < WIN_DURATION) ++win_age;
    for (unsigned pair = 0; pair < PIPE_PAIRS; ++pair)
        if (burst[pair] < BURST_DURATION) ++burst[pair];
}

static float clamp(float t) { return fmaxf(0, fminf(t, 1)); }

static Color shade(Color color, unsigned brightness)
{
    return (Color)(((color & 31u) * brightness / 100u) |
                   ((((color >> 5) & 63u) * brightness / 100u) << 5) |
                   ((color >> 11) * brightness / 100u << 11));
}

static XY cell_center(int cell)
{
    return (XY){(cell % side - (side - 1) * .5f) * view.cell_w,
                (cell / side - (side - 1) * .5f) * view.cell_h};
}

static DrawPoint project(float x, float y, float height)
{
    float scale = 700.0f / (700.0f - y * .57f - height * .64f);
    return (DrawPoint){view.x + side * view.cell_w * .5f + x * scale,
                      view.y + side * view.cell_h * .5f + (y * .84f - height * .62f) * scale};
}

static void triangle(DrawPoint a, DrawPoint b, DrawPoint c, Color color, float alpha)
{
    if (used < MAX_MESH)
        mesh[used++] = (DrawTriangle){{draw_vertex_alpha(a, color, alpha), draw_vertex_alpha(b, color, alpha),
                                       draw_vertex_alpha(c, color, alpha)}};
}

static void polygon(DrawPoint a, DrawPoint b, DrawPoint c, DrawPoint d, Color color, float alpha)
{
    triangle(a, b, c, color, alpha);
    triangle(a, c, d, color, alpha);
}

static void plane(float x, float y, float w, float h, float z, Color color, float alpha)
{
    polygon(project(x, y, z), project(x + w, y, z), project(x + w, y + h, z), project(x, y + h, z), color, alpha);
}

static void slab(XY at, float w, float h, float base, float top, Color color)
{
    float x0 = at.x - w * .5f, x1 = at.x + w * .5f;
    float y0 = at.y - h * .5f, y1 = at.y + h * .5f;
    polygon(project(x0, y1, base), project(x1, y1, base), project(x1, y1, top), project(x0, y1, top),
            shade(color, 53), 1);
    float edge = at.x < 0 ? x1 : x0;
    polygon(project(edge, y0, base), project(edge, y1, base), project(edge, y1, top), project(edge, y0, top),
            shade(color, 67), 1);
    plane(x0, y0, w, h, top, color, 1);
}

static void gem(XY at, float radius, float base, float top, Color color)
{
    static const float points[][2] = {
        {-0.42f,-1}, {.42f,-1}, {1,-.42f}, {1,.42f}, {.42f,1}, {-.42f,1}, {-1,.42f}, {-1,-.42f}
    };
    DrawPoint low[8], high[8];
    DrawPoint center = project(at.x, at.y, top);
    for (unsigned i = 0; i < 8; ++i) {
        float x = at.x + points[i][0] * radius, y = at.y + points[i][1] * radius;
        low[i] = project(x, y, base);
        high[i] = project(at.x + (x - at.x) * .9f, at.y + (y - at.y) * .9f, top);
    }
    for (unsigned i = 2; i <= 6; ++i) {
        unsigned next = (i + 1) & 7;
        polygon(low[i], low[next], high[next], high[i], shade(color, i == 4 ? 58 : 71), 1);
    }
    for (unsigned i = 0; i < 8; ++i) triangle(center, high[i], high[(i + 1) & 7], color, 1);
}

static void rail(XY a, XY b, Color color, bool selected)
{
    XY at = {(a.x + b.x) * .5f, (a.y + b.y) * .5f};
    float width = view.cell_h * .29f;
    float w = fabsf(a.x - b.x) + width, h = fabsf(a.y - b.y) + width;
    slab(at, w, h, 1, 5, selected ? color : shade(color, 91));
    const float stripe = width * .26f;
    plane(at.x - (fabsf(a.x - b.x) + stripe) * .5f, at.y - (fabsf(a.y - b.y) + stripe) * .5f,
          fabsf(a.x - b.x) + stripe, fabsf(a.y - b.y) + stripe, 5.1f, color, 1);
}

static void dash(XY at, float radius, float height, Color color, float alpha)
{
    polygon(project(at.x, at.y - radius, height), project(at.x + radius, at.y, height),
            project(at.x, at.y + radius, height), project(at.x - radius, at.y, height), color, alpha);
}

static void draw_sparks(XY at, unsigned age, unsigned life, Color color, unsigned salt)
{
    if (age >= life) return;
    float time = (float)age / life;
    for (unsigned i = 0; i < 9; ++i) {
        float a = (float)i * (2 * pi / 9) + salt * .3f;
        float flight = time * view.cell_h * (1.32f + (i % 3) * .24f);
        XY pos = {at.x + cosf(a) * flight, at.y + sinf(a) * flight};
        float height = 9 + sinf(time * pi) * view.cell_h * .88f;
        dash(pos, 2.8f * (1 - time) + .4f, height, i % 3 ? color : UI_TEXT, .9f * (1 - time));
    }
}

static float deal_lift(int row, int col)
{
    if (deal_age >= DEAL_DURATION) return 0;
    float t = clamp(((float)deal_age - row * 2 - col) / 21.0f);
    return (1 - t) * (1 - t) * 20 + sinf(t * pi * 2) * (1 - t) * 3;
}

static void draw_pulse(const PipeBoard *board, unsigned pair, Color color)
{
    unsigned n = board->length[pair];
    if (n < 2) return;
    float step = fmodf(tick * .14f + pair * .7f, (float)(n - 1));
    unsigned segment = (unsigned)step;
    XY a = cell_center(board->path[pair][segment]), b = cell_center(board->path[pair][segment + 1]);
    float mix = step - segment;
    XY at = {a.x + (b.x - a.x) * mix, a.y + (b.y - a.y) * mix};
    dash(at, view.cell_h * .16f, 6.7f, color, .56f);
    dash(at, view.cell_h * .086f, 7.0f, UI_TEXT, .78f);
}

void flow_view_draw(FlowViewport bounds, const PipeBoard *board, const PipeBoard *answer,
                    int cursor, int selected, int hint, unsigned palette)
{
    view = bounds;
    side = board->side;
    palette %= sizeof(table_base) / sizeof(table_base[0]);
    used = 0;
    Marker markers[PIPE_PAIRS * 2];
    unsigned count = 0;
    float w = side * view.cell_w + 12, h = side * view.cell_h + 12;
    slab((XY){0, 0}, w, h, -12, -3, table_base[palette]);
    plane(-w * .5f + 2, h * .5f - 4, w - 4, 2, -2.8f, shade(table_top[palette], 89), 1);

    for (int at = 0; at < side * side; ++at) {
        int row = at / side, col = at % side;
        float lift = deal_lift(row, col);
        unsigned wave = (unsigned)(row + col) * 3;
        bool bright = win_age >= wave && win_age < wave + 20;
        XY center = cell_center(at);
        Color top = at == cursor ? RGB(93,128,149) : table_top[palette];
        if (bright) top = RGB(88,126,142);
        else if ((row + col) & 1) top = shade(top, 86);
        slab(center, view.cell_w - 2.4f, view.cell_h - 2.4f, -3 + lift, lift, top);
        if (at == cursor) {
            Color c = selected >= 0 ? flow_color(palette, (unsigned)selected) : UI_TEXT;
            plane(center.x - view.cell_w * .40f, center.y + view.cell_h * .39f,
                  view.cell_w * .80f, 2.4f, lift + .25f, c, 1);
        }
    }
    for (unsigned pair = 0; pair < board->pairs; ++pair) {
        Color color = flow_color(palette, pair);
        for (unsigned i = 1; i < board->length[pair]; ++i)
            rail(cell_center(board->path[pair][i - 1]), cell_center(board->path[pair][i]), color, (int)pair == selected);
        for (unsigned i = 0; i < 2; ++i) {
            int cell = board->ends[pair][i];
            XY at = cell_center(cell);
            float height = 5 + deal_lift(cell / side, cell % side);
            if (burst[pair] < 15) height += sinf((float)burst[pair] * pi / 15) * 7;
            gem(at, view.cell_h * .35f, height - 3.5f, height + 3, color);
            markers[count++] = (Marker){at, height + 3.4f, pair};
        }
    }
    unsigned opaque = used;
    for (unsigned pair = 0; pair < board->pairs; ++pair) {
        Color color = flow_color(palette, pair);
        if (pipe_connected(board, pair) || (int)pair == selected) draw_pulse(board, pair, color);
        if (burst[pair] < BURST_DURATION) {
            for (unsigned i = 0; i < 2; ++i)
                draw_sparks(cell_center(board->ends[pair][i]), burst[pair], BURST_DURATION, color, pair + i);
        }
        if (win_age < WIN_DURATION)
            draw_sparks(cell_center(board->ends[pair][0]), win_age > pair * 5 ? win_age - pair * 5 : WIN_DURATION,
                        36, color, pair);
    }
    if (hint >= 0) {
        unsigned length = answer->length[hint];
        for (unsigned i = 1; i < length; ++i) {
            XY a = cell_center(answer->path[hint][i - 1]), b = cell_center(answer->path[hint][i]);
            for (int j = 1; j <= 3; ++j) {
                XY at = {a.x + (b.x - a.x) * j * .25f, a.y + (b.y - a.y) * j * .25f};
                dash(at, 2.5f, 10, RGB(255,236,147), .85f);
            }
        }
    }
    gpu_triangles((const DrawTriangleBatch[]){
        {mesh, opaque, BATCH_SOLID}, {mesh + opaque, used - opaque, BATCH_ALPHA}
    }, 2);
    for (unsigned i = 0; i < count; ++i) {
        Marker marker = markers[i];
        DrawPoint point = project(marker.at.x, marker.at.y, marker.height);
        char number[] = {(char)('1' + marker.pair), 0};
        ui_center((int)point.x, (int)point.y - 8, 2, UI_BG, number);
    }
}
