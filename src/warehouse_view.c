#include "warehouse_view.h"

#include <math.h>
#include <string.h>

enum { MESH_MAX = 3600, PUSH_FRAMES = 9, WIN_FRAMES = 72, SPARK_FRAMES = 29 };
static const float pi = 3.14159265f;

typedef struct { Color floor, alternate, wall, dark, stripe; } Palette;
static const Palette palettes[] = {
    {RGB(78,66,54), RGB(65,56,48), RGB(96,112,130), RGB(29,33,43), RGB(232,172,70)},
    {RGB(51,77,91), RGB(46,66,85), RGB(123,160,181), RGB(28,47,68), RGB(154,235,255)},
    {RGB(69,54,86), RGB(58,46,76), RGB(114,88,149), RGB(36,29,59), RGB(249,142,192)}
};

typedef struct { float x, y; } Point;
typedef struct { Point at; unsigned id; } Actor;
static WarehouseViewport view;
static uint8_t route[WAREHOUSE_CELLS], route_from, route_len, route_age;
static uint8_t old_boxes[BOX_MAX], push_age[BOX_MAX], goal_age[BOX_MAX], goal_cell[BOX_MAX];
static unsigned tick, win_age = WIN_FRAMES;
static DrawTriangle mesh[MESH_MAX] __attribute__((aligned(16)));
static unsigned count;

static const Palette *theme_at(unsigned theme) { return &palettes[theme % (sizeof(palettes) / sizeof(palettes[0]))]; }
Color warehouse_floor_color(unsigned theme, bool alternate) { return alternate ? theme_at(theme)->alternate : theme_at(theme)->floor; }
Color warehouse_wall_color(unsigned theme) { return theme_at(theme)->wall; }

void warehouse_view_reset(void)
{
    route_len = route_age = 0;
    memset(push_age, PUSH_FRAMES, sizeof(push_age));
    memset(goal_age, SPARK_FRAMES, sizeof(goal_age));
    tick = 0;
    win_age = WIN_FRAMES;
}

void warehouse_view_step(void)
{
    ++tick;
    if (route_age < 40) ++route_age;
    if (win_age < WIN_FRAMES) ++win_age;
    for (unsigned i = 0; i < BOX_MAX; ++i) {
        if (push_age[i] < PUSH_FRAMES) ++push_age[i];
        if (goal_age[i] < SPARK_FRAMES) ++goal_age[i];
    }
}

void warehouse_view_motion(const WarehouseBoard *before, const WarehouseBoard *after,
                           const uint8_t *path, unsigned steps)
{
    route_from = before->player;
    route_len = (uint8_t)(steps < WAREHOUSE_CELLS ? steps : WAREHOUSE_CELLS);
    if (path) memcpy(route, path, route_len);
    else {
        route[0] = after->player;
        route_len = 1;
    }
    route_age = 0;
    for (unsigned i = 0; i < after->count; ++i) {
        if (before->box[i] == after->box[i]) continue;
        old_boxes[i] = before->box[i];
        push_age[i] = 0;
        if (after->terrain[after->box[i]] == WAREHOUSE_TARGET) {
            goal_cell[i] = after->box[i];
            goal_age[i] = 0;
        }
    }
}

void warehouse_view_win(void) { win_age = 0; }

static Color tint(Color c, unsigned percent)
{
    return (Color)(((c & 31u) * percent / 100u) | ((((c >> 5) & 63u) * percent / 100u) << 5) |
                   (((c >> 11) * percent / 100u) << 11));
}

static Point on_floor(int cell)
{
    return (Point){(cell % WAREHOUSE_W - (WAREHOUSE_W - 1) * .5f) * view.cell_w,
                   (cell / WAREHOUSE_W - (WAREHOUSE_H - 1) * .5f) * view.cell_h};
}

static DrawPoint project(float x, float y, float z)
{
    float p = 810.0f / (810.0f - y * .42f - z * .52f);
    return (DrawPoint){view.x + view.cell_w * WAREHOUSE_W * .5f + p * x,
                      view.y + view.cell_h * WAREHOUSE_H * .5f + (y * .84f - z * .69f) * p};
}

static void tri(DrawPoint a, DrawPoint b, DrawPoint c, Color color, float alpha)
{
    if (count < MESH_MAX)
        mesh[count++] = (DrawTriangle){{draw_vertex_alpha(a, color, alpha), draw_vertex_alpha(b, color, alpha),
                                        draw_vertex_alpha(c, color, alpha)}};
}

static void quad(DrawPoint a, DrawPoint b, DrawPoint c, DrawPoint d, Color color, float alpha)
{
    tri(a, b, c, color, alpha);
    tri(a, c, d, color, alpha);
}

static void flat(float x, float y, float w, float h, float z, Color color)
{
    quad(project(x, y, z), project(x + w, y, z), project(x + w, y + h, z), project(x, y + h, z), color, 1);
}

static void cuboid(Point at, float w, float h, float z, float top, Color color)
{
    float x0 = at.x - w * .5f, x1 = at.x + w * .5f, y0 = at.y - h * .5f, y1 = at.y + h * .5f;
    quad(project(x0, y1, z), project(x1, y1, z), project(x1, y1, top), project(x0, y1, top), tint(color, 63), 1);
    float x = at.x > 0 ? x0 : x1;
    quad(project(x, y0, z), project(x, y1, z), project(x, y1, top), project(x, y0, top), tint(color, 78), 1);
    flat(x0, y0, w, h, top, color);
}

static void border(Point at, float r, float z, Color color)
{
    flat(at.x - r, at.y - r, r * 2, 2, z, color);
    flat(at.x - r, at.y + r - 2, r * 2, 2, z, color);
    flat(at.x - r, at.y - r, 2, r * 2, z, color);
    flat(at.x + r - 2, at.y - r, 2, r * 2, z, color);
}

static Point lerp_position(Point a, Point b, float t)
{
    return (Point){a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

static Point player_position(const WarehouseBoard *board, Point *heading)
{
    *heading = (Point){0, 1};
    if (!route_len) return on_floor(board->player);
    float t = route_age * (route_len > 1 ? fmaxf(.20f, route_len / 35.0f) : 1.0f / PUSH_FRAMES);
    if (t >= route_len) t = route_len;
    unsigned segment = (unsigned)t;
    if (segment >= route_len) segment = route_len - 1;
    Point a = on_floor(segment ? route[segment - 1] : route_from), b = on_floor(route[segment]);
    heading->x = (b.x > a.x) - (b.x < a.x);
    heading->y = (b.y > a.y) - (b.y < a.y);
    return lerp_position(a, b, t - segment);
}

static Point crate_position(const WarehouseBoard *board, unsigned box)
{
    Point to = on_floor(board->box[box]);
    if (push_age[box] >= PUSH_FRAMES) return to;
    float t = (float)push_age[box] / PUSH_FRAMES;
    return lerp_position(on_floor(old_boxes[box]), to, t * t * (3 - 2 * t));
}

static void draw_crate(Point at, bool docked, bool stuck)
{
    float u = view.cell_h;
    float w = view.cell_w * .69f, h = u * .64f, top = u * .47f;
    Color body = stuck ? RGB(210,83,67) : docked ? RGB(104,200,151) : RGB(229,161,88);
    Color trim = tint(body, 47);
    cuboid(at, w + 3, h + 2, 0, 1, RGB(21,22,27));
    cuboid(at, w, h, 1, top, body);
    border(at, h * .39f, top + .1f, trim);
    for (int i = -1; i <= 1; ++i)
        flat(at.x + i * w * .21f - .8f, at.y - h * .34f, 1.6f, h * .68f, top + .2f, trim);
    if (docked || stuck)
        flat(at.x - 2, at.y - 2, 4, 4, top + .3f, docked ? UI_TEXT : RGB(255,218,112));
}

static void draw_lift(Point at, Point heading)
{
    float u = view.cell_h;
    cuboid(at, u * .65f, u * .62f, 0, u * .23f, RGB(36,56,72));
    cuboid(at, u * .57f, u * .53f, u * .20f, u * .49f, RGB(98,192,229));
    Point front = {at.x + heading.x * u * .38f, at.y + heading.y * u * .38f};
    cuboid(front, heading.x ? u * .27f : u * .43f, heading.x ? u * .43f : u * .27f,
           1, u * .12f, RGB(255,204,101));
    Point cab = {at.x - heading.x * u * .08f, at.y - heading.y * u * .08f};
    cuboid(cab, u * .34f, u * .32f, u * .49f, u * .64f, RGB(35,57,77));
    flat(cab.x - 2, cab.y - 2, 4, 4, u * .65f, tick % 34 < 25 ? RGB(255,224,135) : RGB(165,124,53));
}

static void sparks(int cell, unsigned age, Color color)
{
    if (age >= SPARK_FRAMES) return;
    Point at = on_floor(cell);
    float t = (float)age / SPARK_FRAMES;
    for (unsigned i = 0; i < 8; ++i) {
        float a = i * pi / 4 + cell * .19f;
        float x = at.x + cosf(a) * t * view.cell_w, y = at.y + sinf(a) * t * view.cell_h;
        float z = sinf(t * pi) * view.cell_h * .85f + 3;
        float r = 2.1f * (1 - t) + .5f;
        quad(project(x - r, y, z), project(x, y - r, z), project(x + r, y, z), project(x, y + r, z),
             i & 1u ? color : UI_TEXT, .94f * (1 - t));
    }
}

void warehouse_view_draw(WarehouseViewport viewport, const WarehouseBoard *board, unsigned theme,
                         const bool *dead, unsigned stuck)
{
    view = viewport;
    count = 0;
    const Palette *paint = theme_at(theme);
    float w = view.cell_w, h = view.cell_h;
    cuboid((Point){0,0}, w * WAREHOUSE_W + 9, h * WAREHOUSE_H + 9, -10, -1, paint->dark);
    for (int at = 0; at < WAREHOUSE_CELLS; ++at) {
        Point p = on_floor(at);
        bool alternate = (at % WAREHOUSE_W + at / WAREHOUSE_W) & 1;
        flat(p.x - w / 2, p.y - h / 2, w - 1.5f, h - 1.5f, 0, warehouse_floor_color(theme, alternate));
        if (board->terrain[at] == WAREHOUSE_TARGET) {
            Color light = win_age < WIN_FRAMES ? UI_TEXT : RGB(130,235,186);
            border(p, h * .32f, 1, light);
            flat(p.x - 2, p.y - 2, 4, 4, 1.1f, light);
        } else if (dead && dead[at] && board->terrain[at] != WAREHOUSE_WALL) {
            flat(p.x - 3, p.y - 1, 6, 2, 1, RGB(234,123,91));
            flat(p.x - 1, p.y - 3, 2, 6, 1, RGB(234,123,91));
        }
    }
    Point heading;
    Actor actors[BOX_MAX + 1];
    for (unsigned i = 0; i < board->count; ++i) actors[i] = (Actor){crate_position(board, i), i};
    actors[board->count] = (Actor){player_position(board, &heading), board->count};
    for (unsigned i = 1; i <= board->count; ++i) {
        Actor item = actors[i];
        unsigned at = i;
        while (at && actors[at - 1].at.y > item.at.y) {
            actors[at] = actors[at - 1];
            --at;
        }
        actors[at] = item;
    }
    unsigned actor = 0;
    for (int row = 0; row < WAREHOUSE_H; ++row) {
        for (int col = 0; col < WAREHOUSE_W; ++col) {
            int at = row * WAREHOUSE_W + col;
            if (board->terrain[at] != WAREHOUSE_WALL) continue;
            Point p = on_floor(at);
            cuboid(p, w - 1.2f, h - 1.3f, 0, h * .38f, paint->wall);
            flat(p.x - w * .39f, p.y + h * .24f, w * .78f, 2, h * .385f, tint(paint->wall, 78));
            if ((row + col) % 3 == 0)
                flat(p.x - w * .32f, p.y - h * .24f, w * .25f, 2, h * .39f, paint->stripe);
        }
        float edge = (row - (WAREHOUSE_H - 1) * .5f + .5f) * h;
        while (actor <= board->count && (actors[actor].at.y < edge || row + 1 == WAREHOUSE_H)) {
            Actor item = actors[actor++];
            if (item.id == board->count) draw_lift(item.at, heading);
            else draw_crate(item.at, board->terrain[board->box[item.id]] == WAREHOUSE_TARGET, (stuck & (1u << item.id)) != 0);
        }
    }
    unsigned opaque = count;
    for (unsigned i = 0; i < board->count; ++i) {
        sparks(goal_cell[i], goal_age[i], RGB(116,236,174));
        if (win_age >= i * 11) sparks(board->box[i], win_age - i * 11, paint->stripe);
    }
    gpu_triangles((const DrawTriangleBatch[]){
        {mesh, opaque, BATCH_SOLID}, {mesh + opaque, count - opaque, BATCH_ALPHA}
    }, 2);
}
