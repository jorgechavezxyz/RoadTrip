/* Slant: an original endless downhill roller in neon green, black and red.
 *
 * A black globe ball with green grid lines rolls down suspended black
 * platforms through a city of black, green-gridded towers. Steering is the
 * only control. The ball speeds up as it goes; ramps, gaps, banked and
 * narrow platforms, offset landings, red hazard blocks and two kinds of
 * speed tunnel (a red-block corridor, a pipe with ridable green walls),
 * both with tops you can ride, stand in the way.
 *
 * Layout:
 *   tuning     - every physics, generation and camera constant (P, GEN)
 *   track      - rows of platform, built by segment templates into a queue
 *   physics    - fixed 120 Hz substeps: forward speed, steering, gravity,
 *                landing, crests, banking, hazard and wall contact
 *   render     - painter's order, far to near, batched by texture: city,
 *                platforms, hazards, tunnels, then the ball as a 3D sphere.
 *                Every face is opaque black with coloured grid lines; only
 *                faces that turn towards the camera are drawn.
 *   ui         - main menu, HUD, game over, launcher cover
 *
 * Units: one unit is one ball diameter's worth of width (the ball's radius
 * is 0.5). The track runs towards -z; `dist` is how far the ball has rolled. */
#include "slant.h"
#include "arcade.h"
#include "audio.h"
#include "celebrate.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pspctrl.h>

static const float pi = 3.14159265f;

/* Screen text and sparks, in the game's palette */
#define C_TEXT RGB(0x39, 0xff, 0x00)
#define C_TEXT_RED RGB(0xff, 0x00, 0x00)

/* ---- Tuning ---- */

static const struct {
    float radius, gravity;
    float v_start, v_max, base_accel, slope_accel, tunnel_accel;
    float lat_accel, lat_max, ground_damp, air_damp, air_control, bank_pull;
    float land_window, fall_depth;
} P = {
    .radius = 0.5f, .gravity = 20,
    .v_start = 12, .v_max = 76, .base_accel = 0.5f, .slope_accel = 0.12f, .tunnel_accel = 4,
    .lat_accel = 25, .lat_max = 10, .ground_damp = 3.2f, .air_damp = 0.5f, .air_control = 0.4f, .bank_pull = 0.75f,
    .land_window = 1.2f, .fall_depth = 18,
};

static const struct {
    float row_len, width, narrow_min, narrow_max;
    float slope_deg, steep_min, steep_max, bank_min, bank_max;
    float cube, pillar_w, gate_open_easy, gate_open_hard, difficulty_span;
} GEN = {
    .row_len = 2, .width = 6, .narrow_min = 1.9f, .narrow_max = 3,
    .slope_deg = 15, .steep_min = 34, .steep_max = 42, .bank_min = 10, .bank_max = 25,
    .cube = 1.7f, .pillar_w = 1.6f, .gate_open_easy = 3.4f, .gate_open_hard = 2.1f, .difficulty_span = 3200,
};

enum { VIEW_ROWS = 56, RING = 128, PENDING = 320, MAX_HAZ = 4, CITY_SLICE = 12 };

/* ---- Track rows ---- */

enum { ROW_TRACK, ROW_GAP };
enum { HAZ_CUBE, HAZ_PILLAR, HAZ_BARRIER };

typedef struct {
    uint8_t kind;
    float x, z;          /* centre: across from the row centre, along from the row's near edge */
    float w, d, h;       /* width, depth, height */
    float amp, rate, phase;
} Hazard;

typedef struct {
    int index;           /* absolute row, -1 when empty */
    uint8_t kind, hazards;
    uint8_t tunnel;      /* TUN_NONE, or which kind of tunnel the row is part of */
    bool mark;           /* a new section starts here and scores a point */
    float y0, y1, cx0, cx1, w0, w1, b0, b1; /* near (0) and far (1) edge: height, centre, width, bank */
    Hazard haz[MAX_HAZ];
    /* a kicker: a ramp one lane wide on top of the row, kx across from the
     * centre, kw wide, rising from kh0 to kh1 above the platform (kw 0: none) */
    float kx, kw, kh0, kh1;
    float k0, k1;        /* pipe tunnels: how far the pipe has closed, 0 flat to 1 a full tube */
} Row;

/* Two kinds of tunnel, each with a hollow inside (the speed boost) and a
 * solid outside you can ride on top of.
 *
 * TUN_BOX: a corridor BOX_HALF either side of the centre between walls of
 * red blocks, tall ones inside and a lower step outside them (hazards like
 * any other), roofed by a green lid BOX_H up: a narrow strip on top.
 *
 * TUN_PIPE: the track curls up into an elliptical tube, PIPE_B tall at its
 * centre and as wide as the track. Inside, the lower walls are green and
 * can be ridden up as far as PIPE_GREEN of the half width; above that it
 * is red. Outside, the top of the tube is a green dome. k is how far the
 * pipe has curled: entries and exits are open half-pipes (k below 1), only
 * the closed tube (k = 1) has a top, red walls and an outside. */
enum { TUN_NONE, TUN_BOX, TUN_PIPE };
static const float BOX_HALF = 1.5f, BOX_H = 2.6f, BOX_LID = .25f, BOX_STEP_H = 1.3f;
static const float PIPE_B = 2.2f, PIPE_GREEN = .866f, T_SLOPE_DEG = 7;

/* Height of the top of a tunnel's outside, above its floor. */
static float tunnel_top(int kind) { return kind == TUN_BOX ? BOX_H : 2 * PIPE_B; }

static Row rows[RING];
static int generated;
static Row pending[PENDING];
static int pend_head, pend_count;

static struct { float y, cx, w, bank; bool opened; int last_template, lane; float distance; } gen;
static uint32_t rng;

static uint32_t next_random(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}
static float random_unit(void) { return (next_random() >> 8) * (1.0f / 16777216.0f); }
static float random_range(float a, float b) { return a + (b - a) * random_unit(); }
static float lerp(float a, float b, float t) { return a + (b - a) * t; }
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float drop_for(float degrees) { return -GEN.row_len * tanf(degrees * pi / 180); }

/* ---- Game state ---- */

static unsigned best;
static bool picking, paused, dead, crashed, over, new_best;
static int end_timer, boost_timer, hint_timer, menu_age;
static unsigned frame, score;
static int scored_row;

/* the ball */
static float dist, speed, bx, by, vx, vy, last_ground_y;
static bool grounded, in_tunnel;
static float orient[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}, omega[3];

/* the camera */
static float cam_x, cam_y, cam_fov;

typedef struct { float x, y, vx, vy; int life; Color color; } Shard;
static Shard shards[48];

static const char *const save_path = "slant.dat";

/* ---- Geometry ---- */

typedef struct { float x, y, z; } Vec3;
static Vec3 v3(float x, float y, float z) { return (Vec3){x, y, z}; }
static Vec3 sub(Vec3 a, Vec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static Vec3 mul(Vec3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
static float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static Vec3 cross(Vec3 a, Vec3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static Vec3 normal(Vec3 a) { float l = sqrtf(dot(a, a)); return l > 0 ? mul(a, 1 / l) : a; }

static float view_matrix[16], projection[16], view_projection[16];
static Vec3 eye;

static void multiply(float out[16], const float a[16], const float b[16])
{
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            float sum = 0;
            for (int k = 0; k < 4; ++k) sum += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = sum;
        }
}

static void look_at(Vec3 from, Vec3 target, float fov)
{
    eye = from;
    Vec3 f = normal(sub(target, from)), s = normal(cross(f, v3(0, 1, 0))), w = cross(s, f);
    float m[16] = {
        s.x, w.x, -f.x, 0,
        s.y, w.y, -f.y, 0,
        s.z, w.z, -f.z, 0,
        -dot(s, from), -dot(w, from), dot(f, from), 1,
    };
    memcpy(view_matrix, m, sizeof(m));
    float near = 0.3f, far = 150.0f, aspect = (float)WIDTH / HEIGHT, t = 1.0f / tanf(fov * pi / 360.0f);
    float p[16] = {
        t / aspect, 0, 0, 0,
        0, t, 0, 0,
        0, 0, (far + near) / (near - far), -1,
        0, 0, 2 * far * near / (near - far), 0,
    };
    memcpy(projection, p, sizeof(p));
    multiply(view_projection, projection, view_matrix);
}

static bool project(Vec3 p, float *x, float *y)
{
    const float *m = view_projection;
    float cx = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
    float cy = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
    float cw = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
    if (cw <= 0.2f) return false;
    *x = WIDTH * 0.5f * (1 + cx / cw);
    *y = HEIGHT * 0.5f * (1 - cy / cw);
    return true;
}

/* ---- Track: rows and queries ---- */

static Row *row_at(int index)
{
    if (index < 0) return NULL;
    Row *row = &rows[index % RING];
    return row->index == index ? row : NULL;
}

/* tunnel: inside a tunnel (boost); roof: on its outside; red: on a pipe's
 * red upper wall; head: the highest a ball's bottom can rise inside */
typedef struct { float y, slope, bank, cx, w, head; bool tunnel, roof, red; } Surface;

/* The row's shape at fraction f along it. */
static void row_shape(const Row *row, float f, float *cx, float *w, float *y, float *bank)
{
    *cx = lerp(row->cx0, row->cx1, f);
    *w = lerp(row->w0, row->w1, f);
    *y = lerp(row->y0, row->y1, f);
    *bank = lerp(row->b0, row->b1, f);
}

/* A kicker's top above the platform at fraction f along its row. */
static float kicker_top(const Row *row, float f) { return lerp(row->kh0, row->kh1, f); }

/* The surface under (x, d) that a ball whose bottom is at height yref rests
 * on or falls to, or false over a gap or past an edge. A row can stack up
 * to two surfaces: a tunnel floor and its roof, or a platform and a kicker.
 * The higher one counts only once the ball is level with it or above. */
static bool surface_at(float x, float d, float yref, Surface *s)
{
    int r = (int)floorf(d / GEN.row_len);
    Row *row = row_at(r);
    if (!row || row->kind == ROW_GAP) return false;
    float f = d / GEN.row_len - r, cx, w, y, bank;
    row_shape(row, f, &cx, &w, &y, &bank);
    float dx = x - cx;
    if (fabsf(dx) > w / 2) return false;
    s->y = y + dx * tanf(bank);
    s->slope = (row->y1 - row->y0) / GEN.row_len;
    s->bank = bank;
    s->cx = cx;
    s->w = w;
    s->head = 1e9f;
    s->tunnel = row->tunnel != TUN_NONE;
    s->roof = s->red = false;
    if (row->tunnel == TUN_BOX) {
        s->head = y + BOX_H - BOX_LID - 1.05f;
        if (fabsf(dx) <= BOX_HALF && yref > s->head + .2f) {
            /* above the corridor's headroom: the lid */
            s->y = y + BOX_H;
            s->head = 1e9f;
            s->tunnel = false;
            s->roof = true;
        }
    } else if (row->tunnel == TUN_PIPE) {
        float a = w / 2, k = lerp(row->k0, row->k1, f), u = clampf(dx / a, -.97f, .97f), root = sqrtf(1 - u * u);
        float cy = (yref + P.radius - y - PIPE_B) / PIPE_B;
        if (k > .999f && u * u + cy * cy >= 1 && yref + P.radius > y + PIPE_B) {
            /* outside the closed tube, above its middle: the dome on top */
            s->y = y + PIPE_B + PIPE_B * root;
            s->bank = -atanf(PIPE_B / a * u / root);
            s->tunnel = false;
            s->roof = true;
        } else {
            /* inside: a half-pipe whose walls steepen towards the edges */
            s->y = y + k * PIPE_B * (1 - root);
            s->bank = atanf(k * PIPE_B / a * u / root);
            s->tunnel = k > .999f; /* the open half-pipe at the ends is just track */
            if (k > .999f) {
                s->head = y + 2 * PIPE_B - 1.2f;
                s->red = fabsf(dx) > PIPE_GREEN * a;
            }
        }
    }
    if (row->kw > 0 && !s->roof && fabsf(x - (cx + row->kx)) <= row->kw / 2) {
        /* a kicker stands on the platform, or rises out of a half-pipe */
        float top = y + dx * tanf(bank) + kicker_top(row, f);
        if (top > s->y && top <= yref + P.land_window) {
            s->y = top;
            s->slope += (row->kh1 - row->kh0) / GEN.row_len;
            s->bank = bank;
            s->tunnel = s->red = false;
            s->head = 1e9f;
        }
    }
    return true;
}

/* Track height and centre at d, ignoring edges, for the camera and city. */
static bool track_at(float d, float *cx, float *y)
{
    int r = (int)floorf(d / GEN.row_len);
    Row *row = row_at(r);
    if (!row) return false;
    float f = d / GEN.row_len - r, w, bank;
    row_shape(row, f, cx, &w, y, &bank);
    return true;
}

/* ---- Track: segment templates ----
 *
 * Every template starts where the last one ended (gen.y, gen.cx, gen.w,
 * gen.bank) and appends rows to the pending queue. Gaps, offsets and
 * spacing are sized from the speed the ball can have when it gets there,
 * so every section can be crossed. */

static Row *new_row(void)
{
    Row *row = &pending[(pend_head + pend_count) % PENDING];
    if (pend_count < PENDING) ++pend_count;
    memset(row, 0, sizeof(*row));
    return row;
}

/* A platform row from the current end state to the given one. */
static Row *add_row(float dy, float cx, float w, float bank)
{
    Row *row = new_row();
    row->kind = ROW_TRACK;
    row->y0 = gen.y; row->cx0 = gen.cx; row->w0 = gen.w; row->b0 = gen.bank;
    gen.y += dy; gen.cx = cx; gen.w = w; gen.bank = bank;
    row->y1 = gen.y; row->cx1 = gen.cx; row->w1 = gen.w; row->b1 = gen.bank;
    gen.distance += GEN.row_len;
    return row;
}

static Row *add_plain(float degrees) { return add_row(drop_for(degrees), gen.cx, gen.w, gen.bank); }

static void add_gap(int count)
{
    for (int i = 0; i < count; ++i) {
        Row *row = new_row();
        row->kind = ROW_GAP;
        row->y0 = row->y1 = gen.y;
        row->cx0 = row->cx1 = gen.cx;
        row->w0 = row->w1 = gen.w;
        gen.distance += GEN.row_len;
    }
}

static void add_hazard(Row *row, uint8_t kind, float x, float w, float d, float h, float amp, float rate)
{
    if (row->hazards >= MAX_HAZ) return;
    row->haz[row->hazards++] = (Hazard){kind, x, GEN.row_len / 2, w, d, h, amp, rate, random_unit() * 2 * pi};
}

/* Ease width, centre and bank to new values over n rows. */
static void ease_to(int n, float cx, float w, float bank, float degrees)
{
    float c0 = gen.cx, w0 = gen.w, b0 = gen.bank;
    for (int i = 1; i <= n; ++i) {
        float t = (float)i / n;
        add_row(drop_for(degrees), lerp(c0, cx, t), lerp(w0, w, t), lerp(b0, bank, t));
    }
}

static float difficulty(void) { return clampf(gen.distance / GEN.difficulty_span, 0, 1); }

/* The slowest and fastest the ball can be going when it reaches new rows. */
static float speed_low(void) { return fmaxf(P.v_start, speed * 0.9f); }
static float speed_high(void) { return fminf(P.v_max, fmaxf(speed, P.v_start) * 1.3f + 10); }

/* Horizontal reach of a launch at forward speed v, launch slope, landing drop h. */
static float reach(float v, float slope, float h)
{
    float up = slope * v, t = (up + sqrtf(up * up + 2 * P.gravity * h)) / P.gravity;
    return v * t;
}
static float flight_time(float v, float slope, float h)
{
    float up = slope * v;
    return (up + sqrtf(up * up + 2 * P.gravity * h)) / P.gravity;
}

/* Sideways distance the ball can cover in the air in time t, from rest. */
static float air_reach(float t)
{
    float a = P.lat_accel * P.air_control, to_max = P.lat_max / a;
    return t < to_max ? .5f * a * t * t : .5f * a * to_max * to_max + P.lat_max * (t - to_max);
}

/* Rows needed to change lanes by `lanes` at the highest expected speed. */
static int lane_spacing(int lanes)
{
    float seconds = (lanes >= 2 ? 0.95f : 0.65f) * lerp(1.25f, 1.0f, difficulty());
    return (int)ceilf(speed_high() * seconds / GEN.row_len);
}

static void back_to_width(void)
{
    if (fabsf(gen.w - GEN.width) > .05f || fabsf(gen.bank) > .01f) ease_to(3, gen.cx, GEN.width, 0, GEN.slope_deg);
}

static void t_straight(void)
{
    int n = 4 + (int)(next_random() % 5);
    float deg = random_range(10, 22);
    for (int i = 0; i < n; ++i) add_plain(deg);
}

static float lane_x(int lane) { return (lane - 1) * gen.w / 3; }

/* Cubes in a lane, now and then a tall pillar, sometimes a little off the
 * lane's centre. */
static void t_cubes(void)
{
    back_to_width();
    int count = 2 + (int)(next_random() % 2), gap = lane_spacing(2) + 1;
    float edge = (gen.w - GEN.cube) / 2;
    for (int c = 0; c < count; ++c) {
        for (int i = 0; i < gap - 1; ++i) add_plain(GEN.slope_deg);
        Row *row = add_plain(GEN.slope_deg);
        float x = lane_x((int)(next_random() % 3));
        if (random_unit() < .3f) x = clampf(x + random_range(-.7f, .7f), -edge, edge);
        if (random_unit() < .25f)
            add_hazard(row, HAZ_PILLAR, x, GEN.pillar_w, GEN.pillar_w, GEN.cube * (2 + (int)(next_random() % 2)), 0, 0);
        else
            add_hazard(row, HAZ_CUBE, x, GEN.cube, GEN.cube, GEN.cube, 0, 0);
    }
    add_plain(GEN.slope_deg);
}

static void t_alternate(void)
{
    back_to_width();
    int count = 3 + (int)(difficulty() * 3), lane = (int)(next_random() % 3);
    for (int c = 0; c < count; ++c) {
        int next = (lane + 1 + (int)(next_random() % 2)) % 3; /* always a different lane */
        int gap = lane_spacing(abs(next - lane));
        lane = next;
        for (int i = 0; i < gap - 1; ++i) add_plain(GEN.slope_deg);
        Row *row = add_plain(GEN.slope_deg);
        add_hazard(row, HAZ_CUBE, lane_x(lane), GEN.cube, GEN.cube, GEN.cube, 0, 0);
    }
    for (int i = 0; i < 2; ++i) add_plain(GEN.slope_deg);
}

/* Set patterns of cubes, one row of them at a time: bit 0 blocks the left
 * lane, bit 1 the centre, bit 2 the right. Each row needs steering from the
 * last: left-right-left, two outer then the centre, a winding passage... */
static void t_pattern(void)
{
    static const uint8_t patterns[][6] = {
        {1, 4, 1}, {4, 1, 4}, {2, 1, 4}, {2, 4, 1}, {5, 2}, {5, 2, 5},
        {1, 2, 4, 2, 1}, {3, 6, 3}, {6, 3, 6}, {3, 6, 3, 6, 3},
    };
    back_to_width();
    int n = (int)(sizeof(patterns) / sizeof(patterns[0]));
    /* the winding passages (two lanes shut at once) come later */
    const uint8_t *p = patterns[(int)(next_random() % (difficulty() > .3f ? n : n - 3))];
    int gap = lane_spacing(2);
    for (int c = 0; c < 6 && p[c]; ++c) {
        for (int i = 0; i < gap - 1; ++i) add_plain(GEN.slope_deg);
        Row *row = add_plain(GEN.slope_deg);
        for (int lane = 0; lane < 3; ++lane)
            if (p[c] >> lane & 1) add_hazard(row, HAZ_CUBE, lane_x(lane), GEN.cube, GEN.cube, GEN.cube, 0, 0);
    }
    for (int i = 0; i < 2; ++i) add_plain(GEN.slope_deg);
}

/* Long blocks running along the track, a lane wide: one, or two that leave
 * a single lane open. The open lane moves from one set to the next. */
static void t_long(void)
{
    back_to_width();
    int count = 2 + (int)(difficulty() * 2), open = (int)(next_random() % 3);
    for (int c = 0; c < count; ++c) {
        int next = (open + 1 + (int)(next_random() % 2)) % 3;
        for (int i = 0; i < lane_spacing(abs(next - open)); ++i) add_plain(GEN.slope_deg);
        open = next;
        int len = 3 + (int)(next_random() % 4);
        bool pair = random_unit() < .3f + .4f * difficulty();
        int single = (open + 1 + (int)(next_random() % 2)) % 3;
        for (int i = 0; i < len; ++i) {
            Row *row = add_plain(GEN.slope_deg);
            for (int k = 0; k < 3; ++k)
                if (k != open && (pair || k == single))
                    add_hazard(row, HAZ_BARRIER, lane_x(k), GEN.cube, GEN.row_len, GEN.cube, 0, 0);
        }
    }
    for (int i = 0; i < 3; ++i) add_plain(GEN.slope_deg);
}

static void t_pillars(void)
{
    back_to_width();
    int count = 2 + (int)(next_random() % 2);
    for (int c = 0; c < count; ++c) {
        for (int i = 0; i < lane_spacing(2); ++i) {
            Row *row = add_plain(GEN.slope_deg);
            /* tall pillars just outside the edges frame the canyon */
            if (i == 1) {
                float h = GEN.cube * (2 + (int)(next_random() % 4));
                add_hazard(row, HAZ_PILLAR, (random_unit() < .5f ? -1 : 1) * (gen.w / 2 + 1.1f), GEN.pillar_w, GEN.pillar_w, h, 0, 0);
            }
        }
        /* a gateway: two pillars with an opening between them */
        Row *row = add_plain(GEN.slope_deg);
        float open = lerp(GEN.gate_open_easy, GEN.gate_open_hard, difficulty());
        float room = gen.w / 2 - open / 2 - 0.6f;
        float centre = random_range(-room, room);
        float h = GEN.cube * (2 + (int)(next_random() % 3));
        add_hazard(row, HAZ_PILLAR, centre - open / 2 - GEN.pillar_w / 2, GEN.pillar_w, GEN.pillar_w, h, 0, 0);
        add_hazard(row, HAZ_PILLAR, centre + open / 2 + GEN.pillar_w / 2, GEN.pillar_w, GEN.pillar_w, h, 0, 0);
    }
    add_plain(GEN.slope_deg);
}

/* Two large blocks reaching in from the edges with an opening between:
 * centred, or pushed towards one side. */
static void t_gateway(void)
{
    back_to_width();
    for (int i = 0; i < lane_spacing(2); ++i) add_plain(GEN.slope_deg);
    Row *row = add_plain(GEN.slope_deg);
    float open = lerp(GEN.gate_open_easy, GEN.gate_open_hard, difficulty() * random_range(.6f, 1));
    float room = gen.w / 2 - open / 2 - .5f; /* each block at least .5 wide */
    float centre = random_unit() < .35f ? 0 : (random_unit() < .5f ? -1 : 1) * room * random_range(.5f, 1);
    float left = centre - open / 2 + gen.w / 2, right = gen.w / 2 - (centre + open / 2);
    add_hazard(row, HAZ_BARRIER, -gen.w / 2 + left / 2, left, GEN.cube, GEN.cube, 0, 0);
    add_hazard(row, HAZ_BARRIER, gen.w / 2 - right / 2, right, GEN.cube, GEN.cube, 0, 0);
    for (int i = 0; i < 3; ++i) add_plain(GEN.slope_deg);
}

/* A barrier half or two thirds of the way across, from one edge. */
static void t_barrier(int side, bool lower_edge_of_bank)
{
    if (!lower_edge_of_bank) back_to_width();
    for (int i = 0; i < lane_spacing(2); ++i) add_plain(GEN.slope_deg);
    float frac = random_unit() < .35f + .45f * difficulty() ? .67f : .5f, bw = gen.w * frac;
    Row *row = add_plain(GEN.slope_deg);
    add_hazard(row, HAZ_BARRIER, side * (gen.w / 2 - bw / 2), bw, 1.6f, GEN.cube, 0, 0);
    for (int i = 0; i < 3; ++i) add_plain(GEN.slope_deg);
}

/* Cubes sliding back and forth across the track: one at a time, or a pair
 * moving together with a steady gap between them. */
static void t_moving(void)
{
    back_to_width();
    int count = 2 + (int)(difficulty() * 2);
    int gap = (int)ceilf(speed_high() * 1.1f / GEN.row_len);
    for (int c = 0; c < count; ++c) {
        for (int i = 0; i < gap - 1; ++i) add_plain(GEN.slope_deg);
        Row *row = add_plain(GEN.slope_deg);
        if (difficulty() > .3f && random_unit() < .4f) {
            float bw = 1.3f, amp = gen.w / 4 - bw / 2 - .05f, rate = random_range(1.0f, 1.4f + difficulty() * .6f);
            add_hazard(row, HAZ_CUBE, -gen.w / 4, bw, bw, GEN.cube, amp, rate);
            add_hazard(row, HAZ_CUBE, gen.w / 4, bw, bw, GEN.cube, amp, rate);
            row->haz[1].phase = row->haz[0].phase;
        } else {
            float amp = gen.w / 2 - GEN.cube / 2 - 0.05f;
            add_hazard(row, HAZ_CUBE, 0, GEN.cube, GEN.cube, GEN.cube, amp, random_range(1.1f, 1.6f + difficulty()));
        }
    }
    for (int i = 0; i < 3; ++i) add_plain(GEN.slope_deg);
}

/* A narrow strip, centred or along one edge, reached and left either
 * gradually or all at once. The narrowest are a third of the track. */
static void t_narrow(void)
{
    back_to_width();
    float d = difficulty();
    float w = lerp(GEN.narrow_max, GEN.narrow_min, d * random_range(.6f, 1));
    float shift = (random_unit() < .4f ? 0 : random_unit() < .5f ? -1 : 1) * (GEN.width - w) / 2;
    if (random_unit() < .4f) {
        /* abrupt: the wide platform stops and only the strip carries on */
        add_plain(GEN.slope_deg);
        gen.cx += shift;
        gen.w = w;
    } else {
        ease_to(2, gen.cx + shift, w, 0, GEN.slope_deg);
    }
    int hold = 6 + (int)(next_random() % (5 + (int)(d * 8))) + (w < 2.3f ? 6 : 0);
    for (int i = 0; i < hold; ++i) {
        Row *row = add_plain(GEN.slope_deg);
        /* a block on the narrow strip, once you're used to them */
        if (i == hold / 2 && d > .4f && w >= 2.6f) {
            float bw = 1.0f, side = random_unit() < .5f ? -1 : 1;
            add_hazard(row, HAZ_CUBE, side * (w / 2 - bw / 2), bw, bw, GEN.cube, 0, 0);
        }
    }
    if (random_unit() < .4f) {
        gen.cx -= shift * .5f;
        gen.w = GEN.width;
        add_plain(GEN.slope_deg);
    } else {
        ease_to(2, gen.cx - shift * .5f, GEN.width, 0, GEN.slope_deg);
    }
}

/* After a tunnel whose roof can be reached: a long plain run out, so a ball
 * rolling off the roof's end lands as surely as one leaving the inside. */
static void roof_exit(int kind)
{
    float t = sqrtf(2 * (tunnel_top(kind) + 1) / P.gravity);
    int n = (int)clampf(ceilf(speed_high() * t / GEN.row_len) + 3, 6, 30);
    for (int i = 0; i < n; ++i) add_plain(T_SLOPE_DEG);
}

/* A row of block tunnel: each side, a tall red block by the corridor and a
 * lower step outside it, out to the edge. */
static Row *add_box_row(float degrees)
{
    Row *row = add_plain(degrees);
    row->tunnel = TUN_BOX;
    float step = (gen.w / 2 - BOX_HALF) / 2;
    for (int side = -1; side <= 1; side += 2) {
        /* a touch under the lid, so the lid stays the top along the whole row */
        add_hazard(row, HAZ_BARRIER, side * (BOX_HALF + step / 2), step, GEN.row_len, BOX_H - .15f, 0, 0);
        add_hazard(row, HAZ_BARRIER, side * (BOX_HALF + step * 1.5f), step, GEN.row_len, BOX_STEP_H, 0, 0);
    }
    return row;
}

static Row *add_pipe_row(float degrees, float k0, float k1)
{
    Row *row = add_plain(degrees);
    row->tunnel = TUN_PIPE;
    row->k0 = k0;
    row->k1 = k1;
    return row;
}

/* A tunnel of n closed rows. A pipe curls up out of the track over two rows
 * first (unless the caller laid them) and opens out again over two after. */
static void add_tunnel(int kind, int n, float degrees, bool pipe_entry)
{
    if (kind == TUN_BOX) {
        for (int i = 0; i < n; ++i) add_box_row(degrees);
        return;
    }
    if (pipe_entry) { add_pipe_row(degrees, 0, .5f); add_pipe_row(degrees, .5f, 1); }
    for (int i = 0; i < n; ++i) add_pipe_row(degrees, 1, 1);
    add_pipe_row(degrees, 1, .5f);
    add_pipe_row(degrees, .5f, 0);
}

static int random_tunnel(void) { return random_unit() < .5f ? TUN_BOX : TUN_PIPE; }

/* A drop to a lower platform. dx shifts the landing sideways. With roof set
 * (a tunnel kind) the landing is the top of that tunnel, its floor lower. */
static void gap_to_ex(float slope_out, float drop, float dx, float landing_w, int roof)
{
    float lo = speed_low(), hi = speed_high();
    float span = clampf(reach(lo, slope_out, drop) * .62f, 4, 34);
    int gap_rows = (int)fmaxf(2, floorf(span / GEN.row_len));
    float far = reach(hi, slope_out, drop);
    int land_rows = (int)clampf(ceilf((far - gap_rows * GEN.row_len) / GEN.row_len) + 5, 8, 64);
    /* only offset as far as the ball can steer in its shortest flight */
    float t = flight_time(lo, slope_out, drop);
    float limit = air_reach(t) * .6f + landing_w / 2 - 0.8f;
    dx = clampf(dx, -limit, limit);
    add_gap(gap_rows);
    gen.y -= drop;
    gen.cx += dx;
    gen.w = landing_w;
    gen.bank = 0;
    if (roof) {
        /* nearly level, so the roof stays under a long flight */
        gen.y -= tunnel_top(roof);
        add_tunnel(roof, land_rows, 2, true);
        roof_exit(roof);
        return;
    }
    for (int i = 0; i < land_rows; ++i) add_plain(10);
    if (fabsf(gen.w - GEN.width) > .05f) ease_to(3, gen.cx, GEN.width, 0, GEN.slope_deg);
}

static void gap_to(float slope_out, float drop, float dx, float landing_w) { gap_to_ex(slope_out, drop, dx, landing_w, TUN_NONE); }

/* A gap, short or long, sometimes onto a narrow or shifted landing. */
static void t_gap(void)
{
    back_to_width();
    for (int i = 0; i < 3; ++i) add_plain(GEN.slope_deg);
    float d = difficulty();
    float dx = random_unit() < .3f + d * .4f ? random_range(-3, 3) : 0;
    float landing_w = random_unit() < .2f + d * .3f ? random_range(2.4f, 4) : GEN.width;
    gap_to(-tanf(GEN.slope_deg * pi / 180), random_range(2.5f, 4 + d * 4), dx, landing_w);
}

/* A launch ramp, short and sharp or long and gradual, over a gap. */
static void t_ramp(void)
{
    back_to_width();
    float d = difficulty();
    for (int i = 0; i < 3; ++i) add_plain(GEN.slope_deg);
    float lip;
    if (random_unit() < .35f) {
        for (int i = 0; i < 7; ++i) add_row(lip = .12f + .03f * i, gen.cx, gen.w, 0);
    } else {
        /* curving up: each row a little steeper than the last */
        static const float rise[] = {-.2f, .1f, .3f, .45f};
        for (int i = 0; i < 4; ++i) add_row(lip = rise[i], gen.cx, gen.w, 0);
    }
    float landing_w = d > .5f && random_unit() < .5f ? random_range(3.4f, 4.6f) : GEN.width;
    float dx = random_unit() < .5f ? random_range(-2.5f, 2.5f) : 0;
    gap_to(lip / GEN.row_len, random_range(2, 3.5f + d * 2), dx, landing_w);
}

static void t_steep(void)
{
    back_to_width();
    add_plain(GEN.slope_deg);
    float deg = random_range(GEN.steep_min, GEN.steep_max);
    int n = 4 + (int)(next_random() % 4);
    for (int i = 0; i < n; ++i) add_plain(deg);
    add_plain((deg + GEN.slope_deg) / 2);
    add_plain(GEN.slope_deg);
}

static void t_bank(void)
{
    float d = difficulty();
    float bank = (random_unit() < .5f ? -1 : 1) * lerp(GEN.bank_min, GEN.bank_max, d * random_range(.5f, 1)) * pi / 180;
    ease_to(3, gen.cx, GEN.width, bank, GEN.slope_deg);
    int hold = 8 + (int)(next_random() % 5);
    if (d > .3f) {
        /* a barrier on the low side, where the slope pushes you */
        for (int i = 0; i < hold / 2; ++i) add_plain(GEN.slope_deg);
        t_barrier(bank > 0 ? -1 : 1, true);
        for (int i = 0; i < hold / 2; ++i) add_plain(GEN.slope_deg);
    } else {
        for (int i = 0; i < hold; ++i) add_plain(GEN.slope_deg);
    }
    ease_to(3, gen.cx, GEN.width, 0, GEN.slope_deg);
}

/* Platforms set off to one side across a gap, alternating side to side
 * when there are several. */
static void t_offset(void)
{
    back_to_width();
    float d = difficulty();
    int repeats = d > .4f ? 2 + (int)(next_random() % 2) : 1 + (random_unit() < .3f);
    float dir = random_unit() < .5f ? -1 : 1;
    for (int k = 0; k < repeats; ++k, dir = -dir) {
        for (int i = 0; i < lane_spacing(1); ++i) add_plain(GEN.slope_deg);
        if (repeats == 1 && random_unit() < .5f - d * .2f) {
            /* a small step sideways, still joined */
            add_plain(GEN.slope_deg);
            gen.cx += dir * random_range(1.5f, 2.5f);
            for (int i = 0; i < 5; ++i) add_plain(GEN.slope_deg);
        } else {
            gap_to(-tanf(GEN.slope_deg * pi / 180), random_range(1.5f, 3), dir * random_range(2.5f, 4.5f), GEN.width);
        }
    }
}

/* A tunnel of either kind; every run opens inside a pipe. */
static void t_tunnel(int length, bool opening)
{
    back_to_width();
    int kind = opening ? TUN_PIPE : random_tunnel();
    /* now and then a short incline leads up into the mouth */
    if (!opening && random_unit() < .35f)
        for (int i = 0; i < 3; ++i) add_row(.25f, gen.cx, gen.w, 0);
    if (opening) {
        for (int i = 0; i < length; ++i) add_pipe_row(i < 4 ? 4 : T_SLOPE_DEG, 1, 1);
        add_pipe_row(T_SLOPE_DEG, 1, .5f);
        add_pipe_row(T_SLOPE_DEG, .5f, 0);
    } else {
        add_tunnel(kind, length, T_SLOPE_DEG, true);
    }
    /* out of the tunnel: a launch or a dive into the city */
    if (!opening && random_unit() < .5f) {
        for (int i = 0; i < 2; ++i) add_row(.25f * (i + 1), gen.cx, gen.w, 0);
        gap_to(.25f, random_range(2.5f, 4), 0, GEN.width);
    } else {
        for (int i = 0; i < 3; ++i) add_plain(28);
        add_plain(GEN.slope_deg);
    }
}

/* A launch ramp throws the ball over a gap onto a tunnel's top: the lid of
 * a block tunnel or the dome of a pipe. */
static void t_roof_launch(void)
{
    back_to_width();
    for (int i = 0; i < 3; ++i) add_plain(GEN.slope_deg);
    static const float rise[] = {-.2f, .1f, .3f, .45f};
    for (int i = 0; i < 4; ++i) add_row(rise[i], gen.cx, gen.w, 0);
    gap_to_ex(rise[3] / GEN.row_len, random_range(1.5f, 2.5f + difficulty()), 0, GEN.width, random_tunnel());
}

/* A pipe with two ways through: inside, riding the green lower walls for
 * the boost, or up a kicker in the middle and along the dome on top. The
 * kicker carries on up through the pipe's mouth and meets the dome just
 * where the tube closes. */
static void t_roof_choice(void)
{
    back_to_width();
    for (int i = 0; i < 2; ++i) add_plain(T_SLOPE_DEG);
    float kx = random_range(-.3f, .3f), top = tunnel_top(TUN_PIPE);
    enum { KICK_ROWS = 5 };
    for (int i = 0; i < KICK_ROWS; ++i) {
        Row *row = i < KICK_ROWS - 2 ? add_plain(T_SLOPE_DEG)
                 : add_pipe_row(T_SLOPE_DEG, i == KICK_ROWS - 2 ? 0 : .5f, i == KICK_ROWS - 2 ? .5f : 1);
        row->kx = kx;
        row->kw = 1.4f;
        row->kh0 = top * i / KICK_ROWS;
        row->kh1 = top * (i + 1) / KICK_ROWS;
    }
    add_tunnel(TUN_PIPE, 14 + (int)(next_random() % 10), T_SLOPE_DEG, false);
    roof_exit(TUN_PIPE);
}

enum { T_STRAIGHT, T_CUBES, T_ALTERNATE, T_PILLARS, T_GATEWAY, T_BARRIER, T_MOVING, T_NARROW,
       T_GAP, T_RAMP, T_STEEP, T_BANK, T_OFFSET, T_PATTERN, T_LONG, T_ROOF_LAUNCH, T_ROOF_CHOICE,
       T_TUNNEL, T_COUNT };

static void run_template(void)
{
    if (!gen.opened) {
        gen.opened = true;
        t_tunnel(26, true); /* every run starts in a speed tunnel */
        pending[pend_head % PENDING].mark = false;
        gen.last_template = T_TUNNEL;
        return;
    }
    float d = difficulty();
    /* weights: simple sections early, harder ones phase in */
    float w[T_COUNT] = {
        [T_STRAIGHT] = 3 - 2.5f * d, [T_CUBES] = 3.5f, [T_ALTERNATE] = 1 + 2 * d, [T_PILLARS] = .5f + 2 * d,
        [T_GATEWAY] = .8f + 2.2f * d, [T_BARRIER] = 2.5f, [T_MOVING] = .3f + 3 * d, [T_NARROW] = 1 + 2.5f * d,
        [T_GAP] = 2, [T_RAMP] = 1.5f + d, [T_STEEP] = .5f + 2 * d, [T_BANK] = 1 + 2 * d,
        [T_OFFSET] = .5f + 2.5f * d, [T_PATTERN] = .8f + 2.5f * d, [T_LONG] = .4f + 2 * d,
        [T_ROOF_LAUNCH] = .6f + .8f * d, [T_ROOF_CHOICE] = .8f + .6f * d, [T_TUNNEL] = .8f,
    };
    w[gen.last_template] *= .25f; /* rarely the same twice running */
    float total = 0;
    for (int i = 0; i < T_COUNT; ++i) total += w[i];
    float pick = random_unit() * total;
    int t = 0;
    while (t < T_COUNT - 1 && pick >= w[t]) pick -= w[t++];
    int start = pend_count;
    switch (t) {
    case T_STRAIGHT: t_straight(); break;
    case T_CUBES: t_cubes(); break;
    case T_ALTERNATE: t_alternate(); break;
    case T_PILLARS: t_pillars(); break;
    case T_GATEWAY: t_gateway(); break;
    case T_BARRIER: t_barrier(random_unit() < .5f ? -1 : 1, false); break;
    case T_MOVING: t_moving(); break;
    case T_NARROW: t_narrow(); break;
    case T_GAP:
        t_gap(); /* then, later on, something red right after the landing */
        if (d > .45f && random_unit() < .5f) t_gateway();
        else if (d > .25f && random_unit() < .4f) t_cubes();
        break;
    case T_RAMP: t_ramp(); break;
    case T_STEEP: t_steep(); if (d > .35f) t_alternate(); break;       /* a dive into alternating blocks */
    case T_BANK: t_bank(); break;
    case T_OFFSET: t_offset(); break;
    case T_PATTERN: t_pattern(); break;
    case T_LONG: t_long(); break;
    case T_ROOF_LAUNCH: t_roof_launch(); break;
    case T_ROOF_CHOICE: t_roof_choice(); break;
    default: t_tunnel(14 + (int)(next_random() % 10), false); if (d > .4f) t_narrow(); break;
    }
    if (start < pend_count) pending[(pend_head + start) % PENDING].mark = true;
    gen.last_template = t;
    /* a short breather between sections, shorter later on */
    int calm = (int)(3 - d * 2.5f);
    for (int i = 0; i < calm; ++i) add_plain(GEN.slope_deg);
}

static void fill_ahead(void)
{
    int want = (int)(dist / GEN.row_len) + VIEW_ROWS + 4;
    while (generated < want) {
        if (!pend_count) run_template();
        Row *row = &rows[generated % RING];
        *row = pending[pend_head];
        row->index = generated++;
        pend_head = (pend_head + 1) % PENDING;
        --pend_count;
    }
}

/* The hazard's world-space box: centre x, base y, centre z. */
static void hazard_box(const Row *row, const Hazard *h, float *x, float *base, float *z)
{
    float f = h->z / GEN.row_len, cx, w, y, bank;
    row_shape(row, f, &cx, &w, &y, &bank);
    *x = cx + h->x + h->amp * sinf(frame / 60.0f * h->rate + h->phase);
    *base = y + (*x - cx) * tanf(bank) - fabsf(h->w / 2 * tanf(bank));
    *z = -(row->index * GEN.row_len + h->z);
}

/* ---- Save ---- */

typedef struct { uint32_t magic, best; } SaveData;
enum { SAVE_MAGIC = 0x534c4e31u };

static void load(void)
{
    FILE *file = fopen(save_path, "rb");
    if (!file) return;
    SaveData data;
    if (fread(&data, sizeof(data), 1, file) == 1 && data.magic == SAVE_MAGIC) best = data.best;
    fclose(file);
}

static void save(void)
{
    FILE *file = fopen(save_path, "wb");
    if (!file) return;
    SaveData data = {SAVE_MAGIC, best};
    fwrite(&data, sizeof(data), 1, file);
    fclose(file);
}

/* ---- Runs ---- */

static void reset_track(uint32_t seed)
{
    rng = seed ? seed : 1;
    for (int i = 0; i < RING; ++i) rows[i].index = -1;
    generated = 0;
    pend_head = pend_count = 0;
    memset(&gen, 0, sizeof(gen));
    gen.w = GEN.width;
}

static void begin_run(void)
{
    reset_track(0x2545f491u ^ (frame * 2654435761u + 99));
    dist = 6; speed = P.v_start * .6f; bx = 0; vx = 0; vy = 0;
    grounded = true; in_tunnel = true;
    memset(orient, 0, sizeof(orient));
    orient[0] = orient[4] = orient[8] = 1;
    memset(omega, 0, sizeof(omega));
    score = 0;
    scored_row = (int)(dist / GEN.row_len);
    dead = crashed = over = new_best = paused = picking = false;
    end_timer = boost_timer = 0;
    hint_timer = 200;
    memset(shards, 0, sizeof(shards));
    fill_ahead();
    Surface s;
    by = surface_at(bx, dist, -1e9f, &s) ? s.y : 0;
    last_ground_y = by;
    cam_x = 0; cam_y = by; cam_fov = 72;
    audio_play(SFX_CONFIRM);
}

static void start(uint32_t seed, Difficulty difficulty_)
{
    (void)difficulty_;
    frame = seed;
    load();
    begin_run();
    picking = true;
    menu_age = 0;
    audio_music(MUSIC_SLANT);
}

static void shatter(Color a, Color b, int count, float power)
{
    float x, y;
    if (!project(v3(bx, by + P.radius, -dist), &x, &y)) return;
    for (int i = 0, n = 0; i < 48 && n < count; ++i) {
        if (shards[i].life) continue;
        float angle = random_unit() * 2 * pi, v = power * (.4f + random_unit());
        shards[i] = (Shard){x, y, cosf(angle) * v, sinf(angle) * v - power * .5f, 18 + (int)(random_unit() * 18), n & 1 ? a : b};
        ++n;
    }
}

static void finish_run(void)
{
    over = true;
    end_timer = 0;
    audio_play(SFX_LOSS);
    if (score > best) {
        best = score;
        new_best = true;
        save();
        if (score >= 5) {
            char text[32];
            snprintf(text, sizeof(text), "Score %u", score);
            celebrate_start("New best!", text, 20);
        }
    }
}

static void crash(void)
{
    dead = crashed = true;
    end_timer = 0;
    audio_play(SFX_BREAK);
    shatter(C_TEXT_RED, C_TEXT, 36, 3.4f);
}

/* ---- Physics ---- */

/* Turn the ball's orientation by its spin over dt. */
static void spin_ball(float dt)
{
    float wx = omega[0], wy = omega[1], wz = omega[2];
    float len = sqrtf(wx * wx + wy * wy + wz * wz);
    if (len < 1e-4f) return;
    float a = len * dt, x = wx / len, y = wy / len, z = wz / len, c = cosf(a), s = sinf(a), t = 1 - c;
    float r[9] = {t * x * x + c, t * x * y - s * z, t * x * z + s * y,
                  t * x * y + s * z, t * y * y + c, t * y * z - s * x,
                  t * x * z - s * y, t * y * z + s * x, t * z * z + c};
    float m[9];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            m[i * 3 + j] = r[i * 3] * orient[j] + r[i * 3 + 1] * orient[3 + j] + r[i * 3 + 2] * orient[6 + j];
    memcpy(orient, m, sizeof(m));
}

static void orthonormalize(void)
{
    Vec3 a = normal(v3(orient[0], orient[3], orient[6]));
    Vec3 b = v3(orient[1], orient[4], orient[7]);
    b = normal(sub(b, mul(a, dot(a, b))));
    Vec3 c = cross(a, b);
    orient[0] = a.x; orient[3] = a.y; orient[6] = a.z;
    orient[1] = b.x; orient[4] = b.y; orient[7] = b.z;
    orient[2] = c.x; orient[5] = c.y; orient[8] = c.z;
}

static bool touches_hazard(void)
{
    Vec3 c = v3(bx, by + P.radius, -dist);
    int r0 = (int)floorf((dist - 2) / GEN.row_len), r1 = (int)floorf((dist + 2) / GEN.row_len);
    for (int r = r0; r <= r1; ++r) {
        Row *row = row_at(r);
        if (!row) continue;
        for (int i = 0; i < row->hazards; ++i) {
            const Hazard *h = &row->haz[i];
            float hx, base, hz;
            hazard_box(row, h, &hx, &base, &hz);
            float px = clampf(c.x, hx - h->w / 2, hx + h->w / 2);
            float py = clampf(c.y, base, base + h->h);
            float pz = clampf(c.z, hz - h->d / 2, hz + h->d / 2);
            float dx = c.x - px, dy = c.y - py, dz = c.z - pz, rr = P.radius * .92f;
            if (dx * dx + dy * dy + dz * dz < rr * rr) return true;
        }
    }
    return false;
}

/* A kicker is solid: rolling into its side stops you at the side. */
static void kicker_sides(float old_x)
{
    int r = (int)floorf(dist / GEN.row_len);
    Row *row = row_at(r);
    if (!row || row->kind == ROW_GAP || row->kw <= 0) return;
    float f = dist / GEN.row_len - r, cx, w, y, bank;
    row_shape(row, f, &cx, &w, &y, &bank);
    float kc = cx + row->kx, half = row->kw / 2 + P.radius * .8f;
    if (by >= y + kicker_top(row, f) - .3f || fabsf(bx - kc) >= half) return;
    bx = old_x < kc ? kc - half : kc + half;
    vx = 0;
}

static void physics_step(float steer, float dt)
{
    Surface s;
    bool floor_here = surface_at(bx, dist, by, &s);
    in_tunnel = floor_here && s.tunnel;

    /* forward: a steady push, gravity along the slope, tunnel boost */
    float accel = P.base_accel;
    if (grounded && floor_here) accel += -P.gravity * sinf(atanf(s.slope)) * P.slope_accel;
    if (in_tunnel) accel += P.tunnel_accel;
    /* the closer to top speed, the slower it builds */
    if (accel > 0) accel *= powf(1 - clampf(speed / P.v_max, 0, 1), .7f);
    speed = clampf(speed + accel * dt, picking ? 0 : P.v_start * .6f, P.v_max);

    /* sideways: accelerate while steering, slide to a stop when not */
    float control = grounded ? 1 : P.air_control;
    float ax = steer * P.lat_accel * control;
    if (grounded && floor_here) ax -= P.gravity * sinf(s.bank) * P.bank_pull;
    vx += ax * dt;
    if (fabsf(steer) < .1f) vx -= vx * (grounded ? P.ground_damp : P.air_damp) * dt;
    vx = clampf(vx, -P.lat_max, P.lat_max);

    float old_x = bx;
    bx += vx * dt;
    dist += speed * dt;
    kicker_sides(old_x);
    floor_here = surface_at(bx, dist, by, &s);

    if (grounded) {
        if (!floor_here || s.y < by + vy * dt - .5f) {
            /* rolled off an edge, the end of a ramp, or a ledge: the side of
             * a kicker or the end of a tunnel roof. A ledge is a drop well
             * beyond what the slope under the ball predicts. */
            grounded = false;
        } else {
            /* the ball hugs the track over crests and down steep drops;
             * only running out of track (a ramp's lip, an edge) lifts it off */
            vy = s.slope * speed;
            by = s.y;
            last_ground_y = s.y;
        }
    }
    if (!grounded) {
        vy -= P.gravity * dt;
        by += vy * dt;
        floor_here = surface_at(bx, dist, by, &s);
        /* inside a tunnel the ceiling stops a bounce; the hollow stays hollow */
        if (floor_here && by > s.head) { by = s.head; vy = fminf(vy, 0); }
        /* a roof is chosen only once the ball is above the inside, so any
         * height under the roof's top means the ball has reached it */
        if (floor_here && ((s.roof && by <= s.y) || (by <= s.y && by > s.y - fmaxf(P.land_window, -vy * dt * 3)))) {
            if (vy < -9) audio_play(SFX_HIT);
            by = s.y;
            vy = s.slope * speed;
            grounded = true;
            last_ground_y = s.y;
        }
    }

    /* roll: on the ground the spin matches the motion; in the air it carries on */
    if (grounded) {
        omega[0] = -speed / P.radius;
        omega[1] = 0;
        omega[2] = -vx / P.radius;
    }
    spin_ball(dt);
}

static void update_ball(Input input)
{
    float steer = (input.held & PSP_CTRL_LEFT) ? -1 : (input.held & PSP_CTRL_RIGHT) ? 1
                : fabsf(input.analog_x) > .15f ? input.analog_x : 0;
    bool was_tunnel = in_tunnel;
    for (int i = 0; i < 2; ++i) { /* fixed 120 Hz physics */
        physics_step(steer, 1 / 120.0f);
        if (touches_hazard()) { crash(); return; }
        Surface s;
        /* a pipe's upper walls are red: ride the green part only */
        if (in_tunnel && surface_at(bx, dist, by, &s) && s.red) { crash(); return; }
    }
    if ((frame & 63) == 0) orthonormalize();
    if (in_tunnel && !was_tunnel) { boost_timer = 70; audio_play(SFX_BOOST); }

    /* a point for each new section reached */
    int r = (int)floorf(dist / GEN.row_len);
    while (scored_row < r) {
        Row *row = row_at(++scored_row);
        if (row && row->mark) ++score;
    }
    if (!grounded && by < last_ground_y - P.fall_depth) { dead = true; end_timer = 0; audio_play(SFX_NEAR_MISS); }
}

static void animate(void)
{
    for (int i = 0; i < 48; ++i) {
        Shard *s = &shards[i];
        if (!s->life) continue;
        --s->life;
        s->x += s->vx; s->y += s->vy; s->vy += .14f;
    }
    if (boost_timer) --boost_timer;
    if (hint_timer) --hint_timer;
    fill_ahead();
}

static void step(Input input)
{
    ++frame;
    if (picking) {
        /* the menu flies the camera down the track */
        ++menu_age;
        dist += 14.0f / 60;
        float cx, y;
        if (track_at(dist, &cx, &y)) { bx += (cx - bx) * .08f; by = y; }
        animate();
        if (input.pressed & PSP_CTRL_CROSS) begin_run();
        return;
    }
    if (over) {
        ++end_timer;
        animate();
        if (end_timer > 20 && (input.pressed & PSP_CTRL_CROSS)) begin_run();
        else if (end_timer > 20 && (input.pressed & PSP_CTRL_SQUARE)) start(frame, DIFFICULTY_NORMAL);
        return;
    }
    if (dead) {
        ++end_timer;
        animate();
        if (!crashed) { vy -= P.gravity / 60; by += vy / 60; dist += speed / 60; bx += vx / 60; spin_ball(1 / 60.0f); }
        if (end_timer > (crashed ? 28 : 40)) finish_run();
        return;
    }
    if (input.pressed & PSP_CTRL_START) {
        paused = !paused;
        audio_play(paused ? SFX_PANEL : SFX_CONFIRM);
        return;
    }
    if (paused) return;
    animate();
    update_ball(input);
}

/* ---- Rendering ---- */

enum { TEX_GRID, TEX_CITY, TEX_HAZARD, TEX_CHEVRON, TEX_BALL, TEX_COUNT };
static const void *textures[TEX_COUNT];
static Color texels[TEX_COUNT][32 * 32] __attribute__((aligned(16)));

static void make_textures(void)
{
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x) {
            /* Every texture is white lines on pure black: the vertex colour
             * tints the lines and the cells stay opaque black. */
            int i = y * 32 + x, v;
            int e = x < y ? x : y, e2 = (31 - x) < (31 - y) ? 31 - x : 31 - y;
            int edge = e < e2 ? e : e2;
            /* track: thick, sharp cell borders */
            v = edge < 2 ? 255 : 0;
            texels[TEX_GRID][i] = RGB(v, v, v);
            /* city: thin lines */
            v = (x == 0 || y == 0) ? 255 : 0;
            texels[TEX_CITY][i] = RGB(v, v, v);
            /* hazards: a heavy outline */
            v = edge < 3 ? 255 : 0;
            texels[TEX_HAZARD][i] = RGB(v, v, v);
            /* tunnel floor: a wide chevron pointing ahead (towards v = 0) */
            int arm = abs(y - (6 + abs(x - 16)));
            v = arm < 3 && y < 24 ? 255 : 0;
            texels[TEX_CHEVRON][i] = RGB(v, v, v);
            /* ball: one latitude and one longitude line per sphere patch */
            v = (x < 3 || y < 3) ? 255 : 0;
            texels[TEX_BALL][i] = RGB(v, v, v);
        }
    for (int t = 0; t < TEX_COUNT; ++t) textures[t] = make_texture(texels[t], 32, 32);
}

enum { BATCH = 1200 };
static SceneVertex batch[BATCH];
static unsigned batch_n;
static int batch_tex = -1;

static void flush(void)
{
    if (batch_n && batch_tex >= 0)
        gpu_scene_triangles((SceneTexture){textures[batch_tex], NULL, 32, 32}, SCENE_OPAQUE, batch, batch_n);
    batch_n = 0;
}

static void use(int tex)
{
    if (tex != batch_tex) { flush(); batch_tex = tex; }
    if (batch_n + 6 > BATCH) flush();
}

static uint32_t abgr(float r, float g, float b)
{
    int ri = (int)clampf(r, 0, 255), gi = (int)clampf(g, 0, 255), bi = (int)clampf(b, 0, 255);
    return 0xff000000u | (uint32_t)bi << 16 | (uint32_t)gi << 8 | (uint32_t)ri;
}
static uint32_t shade(const uint8_t c[3], float k) { return abgr(c[0] * k, c[1] * k, c[2] * k); }

/* a, b on the far edge (v = 0); c, d on the near edge (v = v1) */
static void quad(int tex, Vec3 a, Vec3 b, Vec3 c, Vec3 d, float u1, float v1, uint32_t color)
{
    use(tex);
    SceneVertex *o = &batch[batch_n];
    o[0] = (SceneVertex){0, 0, color, a.x, a.y, a.z};
    o[1] = (SceneVertex){u1, 0, color, b.x, b.y, b.z};
    o[2] = (SceneVertex){u1, v1, color, c.x, c.y, c.z};
    o[3] = o[0];
    o[4] = o[2];
    o[5] = (SceneVertex){0, v1, color, d.x, d.y, d.z};
    batch_n += 6;
}

/* The palette: neon green, black and red, nothing else. */
static const uint8_t C_GREEN[3] = {0x39, 0xff, 0x00}, C_RED[3] = {0xff, 0x00, 0x00};
static const uint8_t C_CITY[3] = {0x00, 0xaa, 0x00}, C_CITY_FAR[3] = {0x00, 0x55, 0x00};
#define C_TRACK C_GREEN
#define C_SIDE C_GREEN
#define C_HAZARD C_RED
#define C_ARROW C_GREEN
#define C_BALL C_GREEN

/* Lines dim with distance (to black, the background), but only gently. */
static float fog_at(float z)
{
    float depth = eye.z - z;
    return clampf(1.35f - depth / (VIEW_ROWS * GEN.row_len), .35f, 1);
}

/* A box from its faces that can face the camera. */
static void draw_box(int tex, float x0, float x1, float y0, float y1, float zn, float zf,
                     const uint8_t front[3], const uint8_t top[3], float fog, float cell_u, float cell_v)
{
    if (zf > eye.z - .4f) return;
    if (zn > eye.z - .4f) zn = eye.z - .4f; /* clip the part behind the camera */
    float uw = (x1 - x0) / cell_u, vh = (y1 - y0) / cell_v, ud = (zn - zf) / cell_u;
    if (uw < 1) uw = 1;
    if (vh < 1) vh = 1;
    if (ud < 1) ud = 1;
    /* flat colour on every face: no lighting, the grid shows the form */
    uint32_t cf = shade(front, fog), cs = cf, ct = shade(top, fog);
    if (x0 > eye.x) quad(tex, v3(x0, y1, zf), v3(x0, y1, zn), v3(x0, y0, zn), v3(x0, y0, zf), ud, vh, cs);
    else if (x1 < eye.x) quad(tex, v3(x1, y1, zn), v3(x1, y1, zf), v3(x1, y0, zf), v3(x1, y0, zn), ud, vh, cs);
    if (y1 < eye.y) quad(tex, v3(x0, y1, zf), v3(x1, y1, zf), v3(x1, y1, zn), v3(x0, y1, zn), uw, ud, ct);
    else if (y0 > eye.y) quad(tex, v3(x0, y0, zn), v3(x1, y0, zn), v3(x1, y0, zf), v3(x0, y0, zf), uw, ud, ct);
    quad(tex, v3(x0, y1, zn), v3(x1, y1, zn), v3(x1, y0, zn), v3(x0, y0, zn), uw, vh, cf);
}

static uint32_t hash32(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
}

/* Towers in one slice of the city: two near, two middle and one far on each
 * side, drawn far to near. Tops land above and below the track; every tower
 * runs far down out of sight, so there is no ground. */
static void draw_city_slice(int slice)
{
    float z0 = slice * CITY_SLICE, z1 = z0 + CITY_SLICE;
    float lo = 1e9f, hi = -1e9f, ty = 0;
    int got = 0;
    for (float d = z0; d <= z1; d += GEN.row_len) {
        float cx, y;
        if (!track_at(d, &cx, &y)) continue;
        lo = fminf(lo, cx); hi = fmaxf(hi, cx); ty += y; ++got;
    }
    if (!got) return;
    ty /= got;
    float fog = fog_at(-z0);
    for (int k = 9; k >= 0; --k) {
        uint32_t h = hash32((uint32_t)slice * 2654435761u + k * 97u + 13);
        int side = k & 1 ? 1 : -1, tier = k >= 8 ? 2 : k >= 4 ? 1 : 0; /* 0 near, 1 middle, 2 far */
        float w = 3 + (h % 800) / 100.0f, depth = 3 + (h >> 10) % 700 / 100.0f;
        float gap = tier == 2 ? 36 + (h >> 16) % 2400 / 100.0f
                  : tier == 1 ? 19 + (h >> 16) % 900 / 100.0f : 7 + (h >> 16) % 500 / 100.0f;
        float x = side > 0 ? hi + GEN.width / 2 + gap : lo - GEN.width / 2 - gap - w;
        float zoff = ((h >> 4) % 100) / 100.0f * (CITY_SLICE - depth);
        float top = ty + ((int)((h >> 20) % 50) - 26) + tier * 8;
        if ((h >> 28) % 5 == 0 && tier == 0) continue; /* a few gaps in the near skyline */
        const uint8_t *c = tier == 2 ? C_CITY_FAR : C_CITY;
        draw_box(TEX_CITY, x, x + w, top - 110, top, -(z0 + zoff), -(z0 + zoff + depth), c, c,
                 tier == 1 ? fminf(fog, .8f) : fog, 3, 4);
    }
}

static void draw_hazard(const Row *row, const Hazard *h, float fog)
{
    float x, base, z;
    hazard_box(row, h, &x, &base, &z);
    float cell = h->kind == HAZ_BARRIER ? GEN.cube : h->w;
    draw_box(TEX_HAZARD, x - h->w / 2, x + h->w / 2, base, base + h->h, z + h->d / 2, z - h->d / 2,
             C_HAZARD, C_HAZARD, fog, cell, h->kind == HAZ_PILLAR ? GEN.cube : h->h);
}

enum { PIPE_SEGS = 12 }; /* around the whole tube; the lower 2 each side are green inside */

/* A pipe row: the track curling up into a tube, as rings of quads. Seen
 * from inside the closed tube, its upper walls are red; from outside, and
 * all of an open half-pipe, green. Drawn bottom first, so the top covers. */
static void draw_pipe(const Row *row, float f0, float fog)
{
    float cn, wn, yn, bn, cf_, wf, yf, bf;
    row_shape(row, f0, &cn, &wn, &yn, &bn);
    row_shape(row, 1, &cf_, &wf, &yf, &bf);
    float zn = -(row->index + f0) * GEN.row_len, zf = -(row->index + 1) * GEN.row_len, vlen = 1 - f0;
    float kn = lerp(row->k0, row->k1, f0), kf = row->k1;
    bool closed = row->k0 > .999f && row->k1 > .999f;
    float ex = (eye.x - cn) / (wn / 2), ey = (eye.y - yn - PIPE_B) / PIPE_B;
    bool inside = closed && ex * ex + ey * ey < 1;
    uint32_t green = shade(C_GREEN, fog), red = shade(C_RED, fog);
    int half = PIPE_SEGS / 2, last = closed ? half : PIPE_SEGS / 4; /* open: only the lower half */
    for (int j = 0; j < last; ++j)
        for (int side = -1; side <= 1; side += 2) {
            float p0 = 2 * pi * j / PIPE_SEGS, p1 = 2 * pi * (j + 1) / PIPE_SEGS;
            Vec3 a0 = v3(cf_ + side * wf / 2 * sinf(p0), yf + kf * PIPE_B * (1 - cosf(p0)), zf);
            Vec3 a1 = v3(cf_ + side * wf / 2 * sinf(p1), yf + kf * PIPE_B * (1 - cosf(p1)), zf);
            Vec3 b0 = v3(cn + side * wn / 2 * sinf(p0), yn + kn * PIPE_B * (1 - cosf(p0)), zn);
            Vec3 b1 = v3(cn + side * wn / 2 * sinf(p1), yn + kn * PIPE_B * (1 - cosf(p1)), zn);
            quad(TEX_GRID, a0, a1, b1, b0, 1, vlen, inside && j >= 2 ? red : green);
        }
}

/* One platform row, from fraction f0 (clipped at the camera) to its far edge. */
static void draw_row(const Row *row, float f0)
{
    float zn = -(row->index + f0) * GEN.row_len, zf = -(row->index + 1) * GEN.row_len;
    float cn, wn, yn, bn, cf_, wf, yf, bf;
    row_shape(row, f0, &cn, &wn, &yn, &bn);
    row_shape(row, 1, &cf_, &wf, &yf, &bf);
    float fog = fog_at(zn);
    float tn = tanf(bn), tf = tanf(bf);
    Vec3 nl = v3(cn - wn / 2, yn - wn / 2 * tn, zn), nr = v3(cn + wn / 2, yn + wn / 2 * tn, zn);
    Vec3 fl = v3(cf_ - wf / 2, yf - wf / 2 * tf, zf), fr = v3(cf_ + wf / 2, yf + wf / 2 * tf, zf);
    float thick = 1.2f, vlen = 1 - f0;
    const uint8_t *top = C_TRACK;

    /* sides, from whichever side the camera sees */
    if (nl.x > eye.x)
        quad(TEX_GRID, fl, nl, v3(nl.x, nl.y - thick, zn), v3(fl.x, fl.y - thick, zf), vlen, .6f, shade(C_SIDE, fog));
    if (nr.x < eye.x)
        quad(TEX_GRID, nr, fr, v3(fr.x, fr.y - thick, zf), v3(nr.x, nr.y - thick, zn), vlen, .6f, shade(C_SIDE, fog));
    /* a front face where the row in front doesn't continue this one */
    const Row *nearer = row_at(row->index - 1);
    bool open = f0 == 0 && (!nearer || nearer->kind == ROW_GAP || nearer->y1 < row->y0 - .05f ||
                            fabsf(nearer->cx1 - row->cx0) > .05f || nearer->w1 < row->w0 - .05f);
    if (open) {
        float drop = nearer && nearer->kind != ROW_GAP ? fmaxf(thick, row->y0 - nearer->y1 + thick) : thick;
        quad(TEX_GRID, nl, nr, v3(nr.x, nr.y - drop, zn), v3(nl.x, nl.y - drop, zn), 3, drop / 2, shade(C_SIDE, fog * .8f));
    }
    if (row->tunnel == TUN_BOX) {
        /* the track's grid, with green chevrons down the corridor */
        quad(TEX_GRID, fl, fr, nr, nl, 3, vlen, shade(top, fog));
        Vec3 cl_n = v3(cn - BOX_HALF, yn, zn), cr_n = v3(cn + BOX_HALF, yn, zn);
        Vec3 cl_f = v3(cf_ - BOX_HALF, yf, zf), cr_f = v3(cf_ + BOX_HALF, yf, zf);
        quad(TEX_CHEVRON, cl_f, cr_f, cr_n, cl_n, 1, vlen, shade(C_ARROW, fog));
    } else if (row->tunnel == TUN_PIPE) {
        draw_pipe(row, f0, fog);
    } else {
        quad(TEX_GRID, fl, fr, nr, nl, 3, vlen, shade(top, fog));
    }
    if (row->kw > 0) {
        /* a kicker: the track's own grid, rising in one lane */
        float kn = cn + row->kx, kf = cf_ + row->kx, hk = row->kw / 2;
        float tn_ = kicker_top(row, f0), tf_ = row->kh1;
        Vec3 bln = v3(kn - hk, yn, zn), brn = v3(kn + hk, yn, zn), blf = v3(kf - hk, yf, zf), brf = v3(kf + hk, yf, zf);
        Vec3 tln = v3(bln.x, yn + tn_, zn), trn = v3(brn.x, yn + tn_, zn), tlf = v3(blf.x, yf + tf_, zf), trf = v3(brf.x, yf + tf_, zf);
        uint32_t c = shade(C_TRACK, fog);
        if (bln.x > eye.x) quad(TEX_GRID, tlf, tln, bln, blf, vlen, fmaxf(tf_, .3f) / 2, c);
        if (brn.x < eye.x) quad(TEX_GRID, trn, trf, brf, brn, vlen, fmaxf(tf_, .3f) / 2, c);
        if (f0 == 0 && row->kh0 > .05f) quad(TEX_GRID, tln, trn, brn, bln, 1, row->kh0 / 2, c);
        quad(TEX_GRID, tlf, trf, trn, tln, 1, vlen, c);
    }
    for (int i = 0; i < row->hazards; ++i) draw_hazard(row, &row->haz[i], fog);
    if (row->tunnel == TUN_BOX) {
        /* the green lid over the corridor, a strip you can ride */
        float y = lerp(yn, yf, .5f) + BOX_H, c = lerp(cn, cf_, .5f);
        draw_box(TEX_GRID, c - BOX_HALF, c + BOX_HALF, y - BOX_LID, y, zn, zf, C_GREEN, C_GREEN, fog, 2 * BOX_HALF, BOX_LID);
    }
}

enum { LON = 12, LAT = 8 };

static void draw_ball(void)
{
    if (picking || (dead && crashed)) return;
    Vec3 c = v3(bx, by + P.radius, -dist);
    /* on a steep surface (a pipe wall, a bank) the ball sits out along its normal */
    Surface s;
    if (grounded && surface_at(bx, dist, by, &s)) c = v3(bx - P.radius * sinf(s.bank), by + P.radius * cosf(s.bank), -dist);
    static Vec3 unit[LAT + 1][LON + 1];
    static bool made;
    if (!made) {
        made = true;
        for (int i = 0; i <= LAT; ++i)
            for (int j = 0; j <= LON; ++j) {
                float th = pi * i / LAT, ph = 2 * pi * j / LON;
                unit[i][j] = v3(sinf(th) * cosf(ph), cosf(th), sinf(th) * sinf(ph));
            }
    }
    Vec3 p[LAT + 1][LON + 1];
    for (int i = 0; i <= LAT; ++i)
        for (int j = 0; j <= LON; ++j) {
            Vec3 u = unit[i][j];
            p[i][j] = v3(orient[0] * u.x + orient[1] * u.y + orient[2] * u.z,
                         orient[3] * u.x + orient[4] * u.y + orient[5] * u.z,
                         orient[6] * u.x + orient[7] * u.y + orient[8] * u.z);
        }
    Vec3 to_eye = sub(eye, c);
    uint32_t color = shade(C_BALL, 1);
    for (int i = 0; i < LAT; ++i)
        for (int j = 0; j < LON; ++j) {
            Vec3 a = p[i][j], b = p[i][j + 1], d = p[i + 1][j], e = p[i + 1][j + 1];
            Vec3 mid = v3(a.x + b.x + d.x + e.x, a.y + b.y + d.y + e.y, a.z + b.z + d.z + e.z);
            if (dot(mid, to_eye) <= 0) continue; /* the far side stays hidden */
            use(TEX_BALL);
            SceneVertex *o = &batch[batch_n];
            Vec3 wa = v3(c.x + a.x * P.radius, c.y + a.y * P.radius, c.z + a.z * P.radius);
            Vec3 wb = v3(c.x + b.x * P.radius, c.y + b.y * P.radius, c.z + b.z * P.radius);
            Vec3 wd = v3(c.x + d.x * P.radius, c.y + d.y * P.radius, c.z + d.z * P.radius);
            Vec3 we = v3(c.x + e.x * P.radius, c.y + e.y * P.radius, c.z + e.z * P.radius);
            /* each patch carries one latitude and one longitude line on its
             * near edges, so the lines are fixed to the ball and roll with it */
            o[0] = (SceneVertex){0, 0, color, wa.x, wa.y, wa.z};
            o[1] = (SceneVertex){1, 0, color, wb.x, wb.y, wb.z};
            o[2] = (SceneVertex){1, 1, color, we.x, we.y, we.z};
            o[3] = o[0];
            o[4] = o[2];
            o[5] = (SceneVertex){0, 1, color, wd.x, wd.y, wd.z};
            batch_n += 6;
        }
}

static void set_camera(void)
{
    float behind = 4.0f, above = 1.9f;
    float follow = picking ? by : fmaxf(by, last_ground_y - 5);
    if (!dead || !crashed) cam_y += (follow - cam_y) * (picking ? .2f : grounded ? .35f : .18f);
    cam_x += (bx - cam_x) * .3f;
    float cam_d = dist - behind;
    /* stay under tunnel roofs */
    Surface s;
    float height = cam_y + above;
    if (surface_at(cam_x, cam_d, by, &s)) {
        height = fmaxf(height, s.y + .9f); /* never below the track behind the ball */
        if (s.tunnel) height = fminf(height, s.head + .6f);
    }
    float ahead_cx, ahead_y;
    float aim_y = cam_y - .6f;
    if (track_at(dist + 12, &ahead_cx, &ahead_y)) aim_y = lerp(cam_y, ahead_y, .5f) - .2f; /* look down the hill */
    float want_fov = 72 + clampf((speed - P.v_start) / (P.v_max - P.v_start), 0, 1) * 12;
    cam_fov += (want_fov - cam_fov) * .05f;
    look_at(v3(cam_x, height, -cam_d), v3(cam_x * .5f + bx * .5f, aim_y, -dist - 12), cam_fov);
}

/* No sky, no stars: the city hangs in black. */
static void draw_sky(void) { rect(0, 0, WIDTH, HEIGHT, RGB(0, 0, 0)); }

static void draw_world(void)
{
    if (!textures[0]) make_textures();
    gpu_scene_begin(projection, view_matrix);
    batch_n = 0; batch_tex = -1;
    int ball_row = (int)floorf(dist / GEN.row_len);
    int first = (int)floorf((-eye.z) / GEN.row_len), last = ball_row + VIEW_ROWS;
    int slice_last = (int)(last * GEN.row_len / CITY_SLICE), slice_first = (int)((-eye.z) / CITY_SLICE) - 1;
    int slice = slice_last;
    for (int r = last; r >= first; --r) {
        /* towers of the slice this row reaches into go first */
        while (slice >= slice_first && slice * CITY_SLICE >= r * GEN.row_len) draw_city_slice(slice--);
        Row *row = row_at(r);
        if (row && row->kind != ROW_GAP) {
            float zn = -r * GEN.row_len, f0 = 0;
            if (zn > eye.z - .4f) f0 = (zn - (eye.z - .4f)) / GEN.row_len;
            if (f0 < 1) draw_row(row, f0);
        }
        if (r == ball_row) draw_ball();
    }
    while (slice >= slice_first) draw_city_slice(slice--);
    if (ball_row < first) draw_ball();
    flush();
    gpu_scene_end();
}

static void draw_score(int y, unsigned value)
{
    char text[16];
    snprintf(text, sizeof(text), "%u", value);
    int w = label_width(3, text);
    label(WIDTH / 2 - w / 2, y, 3, C_TEXT, text);
}

static void draw_hud(void)
{
    for (int i = 0; i < 48; ++i) {
        const Shard *s = &shards[i];
        if (s->life) rect((int)s->x, (int)s->y, 3, 3, s->color);
    }
    draw_score(6, score);
    if (hint_timer > 0 && !paused)
        gameplay_guide(52, (const ControlHint[]){{BUTTON_DPAD_HORIZONTAL, "Steer"}, {BUTTON_START, "Pause"}}, 2);
    if (boost_timer > 0 && (boost_timer / 6) % 2 == 0 && hint_timer < 150)
        ui_center(WIDTH / 2, 54, 2, C_TEXT, "SPEED UP");
}

static void draw_title(int cx, int y)
{
    static const char title[] = "SLANT";
    int width = label_width(3, title), x = cx - width / 2;
    for (int i = 0; title[i]; ++i) {
        char letter[2] = {title[i], 0};
        int drop = menu_age < 16 + i * 3 ? (16 + i * 3 - menu_age) * 5 : 0;
        int wave = (int)(sinf(frame * .08f + i * .7f) * 2);
        label(x + 3, y + wave - drop + 3, 3, C_TEXT_RED, letter);
        label(x, y + wave - drop, 3, C_TEXT, letter);
        x += label_width(3, letter);
    }
}

static void draw_menu(void)
{
    half_tint_rect(110, 18, 260, 206, RGB(0, 0, 0));
    draw_title(WIDTH / 2, 34);
    int pulse = (int)(sinf(frame * .2f) * 2);
    ui_card(170 - pulse, 104, 140 + 2 * pulse, 30, true);
    ui_center(WIDTH / 2, 111, 2, C_TEXT, "Play");
    char text[40];
    snprintf(text, sizeof(text), "High score  %u", best);
    ui_center(WIDTH / 2, 152, 1, C_TEXT, text);
    ui_center(WIDTH / 2, 176, 1, C_TEXT, "Steer down the track. Don't fall,");
    ui_center(WIDTH / 2, 190, 1, C_TEXT, "and don't touch anything red.");
    control_guide(250, (const ControlHint[]){{BUTTON_CONFIRM, "Play"}, {BUTTON_BACK, "Back"}}, 2);
}

static void draw(MenuAction focus)
{
    gpu_begin();
    set_camera();
    draw_sky();
    draw_world();
    if (picking) { draw_menu(); return; }
    draw_hud();
    if (paused || over) {
        char detail[64];
        snprintf(detail, sizeof(detail), "Score %u\nBest %u", score, best);
        ui_menu_primary = "Play again";
        ui_game_menu("Slant", paused ? "Paused" : "Game over", paused ? NULL : detail, paused, false, focus);
        ui_menu_primary = NULL;
    }
}

static bool pause_menu_open(void) { return paused && !dead && !over; }
static bool run_ended(void) { return over && end_timer > 20; }
static bool setup_menu_open(void) { return picking; }

const Game slant_game = {"slant", "Downhill roller", start, step, draw,
                         pause_menu_open, run_ended, setup_menu_open};

/* ---- The launcher cover: the wireframe city, the track, the globe ball ---- */

static const uint8_t font5x7[5][7] = { /* S L A N T */
    {0x0f, 0x10, 0x10, 0x0e, 0x01, 0x01, 0x1e}, {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1f},
    {0x0e, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11}, {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11},
    {0x1f, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},
};

const Color *slant_cover(void)
{
    static Color art[SLANT_COVER_W * SLANT_COVER_H];
    static bool made;
    if (made) return art;
    made = true;
    const Color black = RGB(0, 0, 0), green = C_TEXT, city = RGB(0x00, 0xaa, 0x00), far_ = RGB(0x00, 0x55, 0x00);
    const int horizon = 40;
    for (int y = 0; y < SLANT_COVER_H; ++y)
        for (int x = 0; x < SLANT_COVER_W; ++x) {
            Color c = black;
            /* towers either side, near ones bright, far ones dim */
            int near_tower = (x < 34 && y > 18 + (x / 7 % 3) * 5) || (x > 108 && y > 16 + ((x - 108) / 8 % 3) * 6);
            int far_tower = (x >= 34 && x < 50 && y > 26 + (x / 5 % 2) * 4) || (x > 92 && x <= 108 && y > 24 + (x / 6 % 2) * 5);
            if (far_tower && (x % 5 == 0 || y % 5 == 0)) c = far_;
            if (near_tower) c = (x % 7 == 0 || y % 6 == 0) ? city : black;
            if (y >= horizon) {
                /* the track: a black strip with a green grid, narrowing away */
                float d = 30.0f / (y - horizon + 1);
                float half = 120.0f / d;
                float gx = (x - 70) / half * 1.5f;
                if (fabsf(gx) <= 1.5f) {
                    bool line = fabsf(gx - roundf(gx + .5f) + .5f) < .06f * d + .03f || fmodf(d * 4 + 100, 1) < .14f ||
                                fabsf(fabsf(gx) - 1.5f) < .05f * d + .03f;
                    c = line ? green : black;
                }
            }
            art[y * SLANT_COVER_W + x] = c;
        }
    /* the ball: black, with green latitude and longitude lines */
    for (int y = -10; y <= 10; ++y)
        for (int x = -10; x <= 10; ++x) {
            int d2 = x * x + y * y;
            if (d2 > 100) continue;
            float lat = asinf(-y / 10.0f), lon = asinf(x / sqrtf(fmaxf(1, 100 - y * y)));
            bool line = d2 > 81 || fabsf(fmodf(lat + 4, .45f)) < .1f || fabsf(fmodf(lon + 4, .5f)) < .12f;
            art[(56 + y) * SLANT_COVER_W + 70 + x] = line ? green : black;
        }
    const int scale = 3, letter_w = 6 * scale, total = 5 * letter_w - scale, ox = (SLANT_COVER_W - total) / 2, oy = 4;
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < 5; ++i)
            for (int r = 0; r < 7; ++r)
                for (int col = 0; col < 5; ++col) {
                    if (!(font5x7[i][r] >> (4 - col) & 1)) continue;
                    for (int yy = 0; yy < scale; ++yy)
                        for (int xx = 0; xx < scale; ++xx) {
                            int px = ox + i * letter_w + col * scale + xx + (pass ? 0 : 2);
                            int py = oy + r * scale + yy + (pass ? 0 : 2);
                            if (px < 0 || py < 0 || px >= SLANT_COVER_W || py >= SLANT_COVER_H) continue;
                            art[py * SLANT_COVER_W + px] = pass ? C_TEXT : C_TEXT_RED;
                        }
                }
    return art;
}
