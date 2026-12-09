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
    float crest_margin, crest_slope, bounce, bounce_min, bounce_max;
} P = {
    .radius = 0.5f, .gravity = 20,
    .v_start = 9, .v_max = 76, .base_accel = 0.5f, .slope_accel = 0.12f, .tunnel_accel = 4,
    .lat_accel = 25, .lat_max = 10, .ground_damp = 3.2f, .air_damp = 0.5f, .air_control = 0.4f, .bank_pull = 0.75f,
    .land_window = 1.2f, .fall_depth = 18,
    /* airtime: the ball leaves the track over a real crest, where the slope
     * falls away by more than crest_slope (rise over run, about 6 degrees)
     * and faster than gravity can follow by crest_margin (units/s); a
     * landing faster than bounce_min into the track bounces back at bounce
     * of it, at most bounce_max: a small hop that still steers */
    .crest_margin = 1.5f, .crest_slope = .1f, .bounce = .25f, .bounce_min = 8, .bounce_max = 3,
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

enum { VIEW_ROWS = 56, RING = 128, PENDING = 512, MAX_HAZ = 3, CITY_SLICE = 12 };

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
    bool tunnel;         /* under an arch tunnel */
    bool mark;           /* a new section starts here and scores a point */
    float y0, y1, cx0, cx1, w0, w1, b0, b1; /* near (0) and far (1) edge: height, centre, width, bank */
    Hazard haz[MAX_HAZ];
} Row;

/* Tunnels are arches: a half-circle band ARCH_OUT in radius, as wide as
 * the track, and ARCH_OUT - ARCH_IN thick. Under the arch is the speed
 * boost: a floor with chevrons between red walls, ARCH_IN in radius, which
 * end the run like anything red. Over it, the arch's green outside is a
 * surface too: roll along the track's edge into the arch's foot and the
 * ball goes up onto the curve; steer in and it rolls over the top. */
static const float ARCH_IN = 2.3f, ARCH_OUT = 3.0f, T_SLOPE_DEG = 7;
/* how far from the middle a ball on the floor inside can roll before its
 * side meets the curved wall */
#define ARCH_ROOM sqrtf((ARCH_IN - P.radius) * (ARCH_IN - P.radius) - P.radius * P.radius)

static Row rows[RING];
static int generated;
static Row pending[PENDING];
static int pend_head, pend_count;

/* slope: of the last track row queued (has_slope: one is, since the last
 * gap); crest_ok: the next row may fall away sharply (a dive's top) */
static struct { float y, cx, w, bank; bool opened; int last_template, lane; float distance, slope, v_hi; bool has_slope, crest_ok; } gen;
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
/* frames the world has run this run: moving blocks keep to it, so they
 * stand still while paused. (frame starts at the system clock, far too
 * large to stay smooth once it is made a float.) */
static unsigned ticks;
static int scored_row;

/* the ball */
static float dist, speed, bx, by, vx, vy, last_ground_y;
static bool grounded, in_tunnel, hit_red;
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

/* tunnel: under an arch (boost); roof: on an arch's outside; head: the
 * highest a ball's bottom can rise; floor: the platform under it all */
typedef struct { float y, slope, bank, cx, w, head, floor; bool tunnel, roof; } Surface;

/* The row's shape at fraction f along it. */
static void row_shape(const Row *row, float f, float *cx, float *w, float *y, float *bank)
{
    *cx = lerp(row->cx0, row->cx1, f);
    *w = lerp(row->w0, row->w1, f);
    *y = lerp(row->y0, row->y1, f);
    *bank = lerp(row->b0, row->b1, f);
}

/* The surface under (x, d) that a ball whose bottom is at height yref rests
 * on or falls to, or false over a gap or past an edge. A row can stack up
 * to two surfaces: under an arch, the floor; over it, the arch's outside.
 * Which one depends on where the ball's centre is: inside the arch's inner
 * circle, or anywhere else over its foot. */
static bool surface_at(float x, float d, float yref, Surface *s)
{
    int r = (int)floorf(d / GEN.row_len);
    Row *row = row_at(r);
    if (!row || row->kind == ROW_GAP) return false;
    float f = d / GEN.row_len - r, cx, w, y, bank;
    row_shape(row, f, &cx, &w, &y, &bank);
    float dx = x - cx;
    if (fabsf(dx) > w / 2) return false;
    s->y = s->floor = y + dx * tanf(bank);
    s->slope = (row->y1 - row->y0) / GEN.row_len;
    s->bank = bank;
    s->cx = cx;
    s->w = w;
    s->head = 1e9f;
    s->tunnel = s->roof = false;
    if (row->tunnel && fabsf(dx) < ARCH_OUT) {
        /* the ball's centre above the floor; a ball below the floor counts as on it */
        float c = fmaxf(yref - y, 0) + P.radius;
        if (fabsf(dx) < ARCH_IN && dx * dx + c * c < ARCH_IN * ARCH_IN) {
            s->tunnel = true;
            s->head = y + ARCH_IN - 2 * P.radius - .05f;
        } else {
            /* the outside: a half circle, steep at its foot, flat on top */
            float u = clampf(dx / ARCH_OUT, -.985f, .985f), root = sqrtf(1 - u * u);
            s->y = y + ARCH_OUT * root;
            s->bank = -atanf(u / root);
            s->roof = true;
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

/* The fastest a ball doing v can leave a row of the given slope (rise over
 * run), rolling down it (ground) or flying over it, boosted or not: the
 * same forward push as physics_step, one row at a time. */
static float row_gain(float v, float slope, bool ground, bool boost)
{
    float a = P.base_accel + (boost ? P.tunnel_accel : 0);
    if (ground) a -= P.gravity * slope / sqrtf(1 + slope * slope) * P.slope_accel;
    if (a > 0) a *= powf(1 - clampf(v / P.v_max, 0, 1), .7f);
    return clampf(v + GEN.row_len * a / v, P.v_start * .6f, P.v_max); /* dv/dd = a / v */
}

/* A row ahead is under an arch: the ball can be boosted along it. */
static Row *mark_tunnel(Row *row)
{
    row->tunnel = true;
    float v = gen.v_hi, a = P.tunnel_accel * powf(1 - clampf(v / P.v_max, 0, 1), .7f);
    gen.v_hi = fminf(P.v_max, v + GEN.row_len * a / v);
    return row;
}

/* A platform row from the current end state to the given one. */
static Row *add_row_raw(float dy, float cx, float w, float bank)
{
    gen.slope = dy / GEN.row_len;
    gen.v_hi = row_gain(gen.v_hi, gen.slope, true, false);
    gen.has_slope = true;
    gen.crest_ok = false;
    Row *row = new_row();
    row->kind = ROW_TRACK;
    row->y0 = gen.y; row->cx0 = gen.cx; row->w0 = gen.w; row->b0 = gen.bank;
    gen.y += dy; gen.cx = cx; gen.w = w; gen.bank = bank;
    row->y1 = gen.y; row->cx1 = gen.cx; row->w1 = gen.w; row->b1 = gen.bank;
    gen.distance += GEN.row_len;
    return row;
}

/* A track row. Where the slope would fall away sharply from the last row
 * (a crest the ball would fly off), the slope steps down over a few rows
 * first: only a dive's top, marked crest_ok, throws the ball. */
static Row *add_row(float dy, float cx, float w, float bank)
{
    float s = dy / GEN.row_len;
    if (gen.has_slope && !gen.crest_ok)
        for (float k = gen.slope - .08f; k > s + .02f; k -= .08f) add_row_raw(k * GEN.row_len, gen.cx, gen.w, gen.bank);
    return add_row_raw(dy, cx, w, bank);
}

static Row *add_plain(float degrees) { return add_row(drop_for(degrees), gen.cx, gen.w, gen.bank); }

static void add_gap(int count)
{
    gen.has_slope = false; /* the ball arrives in the air */
    for (int i = 0; i < count; ++i) {
        gen.v_hi = row_gain(gen.v_hi, 0, false, false);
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

/* The slowest and fastest the ball can be going when it reaches new rows.
 * Sections are queued well ahead of the ball (a tunnel and its run out can
 * be hundreds of units long), so the top speed is projected forward to the
 * row being built (gen.v_hi, see row_gain), then the usual margin. */
static float speed_low(void) { return fmaxf(P.v_start, speed * 0.9f); }
static float speed_high(void) { return fminf(P.v_max, fmaxf(gen.v_hi, P.v_start) * 1.3f + 10); }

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

/* Where a ball leaving at speed v and slope s0 comes down on a track that
 * starts `start` ahead and `drop` below, sloping at s_land from there:
 * the distance ahead (start, if it falls short of it). */
static float flight_land(float v, float s0, float drop, float start, float s_land)
{
    for (float x = start; x < 1200; x += .25f) {
        float t = x / v;
        if (s0 * x - .5f * P.gravity * t * t <= -drop + s_land * (x - start)) return x;
    }
    return 1200;
}

/* Seconds of clear track a ball needs after landing to look and steer. */
static const float LAND_CLEAR = .7f;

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
    float deg = random_range(10, 20); /* gentle enough not to launch the ball */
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
        for (int i = 0; i < lane_spacing(2); ++i) add_plain(GEN.slope_deg);
        /* a gateway: two pillars with an opening between them */
        Row *row = add_plain(GEN.slope_deg);
        float open = fminf(lerp(GEN.gate_open_easy, GEN.gate_open_hard, difficulty()), gen.w - 2 * GEN.pillar_w - .1f);
        float room = fmaxf(0, gen.w / 2 - open / 2 - GEN.pillar_w); /* both pillars on the track */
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

/* After an arch: a plain run out as long as the flight of the fastest ball
 * rolling off the top's end, and room to steer after it lands. */
static void roof_exit(float top_deg)
{
    float v = speed_high(), s = -tanf(T_SLOPE_DEG * pi / 180);
    float land = flight_land(v, -tanf(top_deg * pi / 180), ARCH_OUT, 0, s);
    int n = (int)clampf(ceilf((land + v * LAND_CLEAR) / GEN.row_len), 6, 90);
    for (int i = 0; i < n; ++i) add_plain(T_SLOPE_DEG);
}

/* n rows under an arch */
static void add_arch(int n, float degrees)
{
    for (int i = 0; i < n; ++i) mark_tunnel(add_plain(degrees));
}

/* A drop to a lower platform. dx shifts the landing sideways. With roof set
 * the landing is the top of an arch, its floor lower. */
static void gap_to_ex(float slope_out, float drop, float dx, float landing_w, bool roof)
{
    float lo = speed_low(), hi = speed_high();
    float span = clampf(reach(lo, slope_out, drop) * .62f, 4, 34);
    int gap_rows = (int)fmaxf(2, floorf(span / GEN.row_len));
    /* the landing slopes away under a long flight: follow it down */
    float land_deg = roof ? 2 : 10, gap_len = gap_rows * GEN.row_len;
    float far = flight_land(hi, slope_out, drop, gap_len, -tanf(land_deg * pi / 180));
    int land_rows = (int)clampf(ceilf((far + hi * LAND_CLEAR - gap_len) / GEN.row_len), 8, 110);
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
        gen.y -= ARCH_OUT;
        gen.w = GEN.width;
        add_arch(land_rows, land_deg);
        roof_exit(land_deg);
        return;
    }
    for (int i = 0; i < land_rows; ++i) add_plain(land_deg);
    if (fabsf(gen.w - GEN.width) > .05f) ease_to(3, gen.cx, GEN.width, 0, GEN.slope_deg);
}

static void gap_to(float slope_out, float drop, float dx, float landing_w) { gap_to_ex(slope_out, drop, dx, landing_w, false); }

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

/* The slope (rise over run) of the last row queued. */
static float last_slope(void)
{
    if (!pend_count) return -tanf(GEN.slope_deg * pi / 180);
    const Row *row = &pending[(pend_head + pend_count - 1) % PENDING];
    return (row->y1 - row->y0) / GEN.row_len;
}

/* A dive of n rows at deg. Its top is a crest the ball flies off, so it is
 * followed by clear track as far as the fastest ball can fly, plus time to
 * steer after landing: nothing red waits where you come down blind. */
static void add_dive(float deg, int n)
{
    float s0 = gen.has_slope ? gen.slope : last_slope(), sd = -tanf(deg * pi / 180), so = -tanf(GEN.slope_deg * pi / 180);
    gen.crest_ok = true;
    for (int i = 0; i < n; ++i) add_plain(deg);
    add_plain((deg + GEN.slope_deg) / 2);
    float v = speed_high(), end = (n + 1) * GEN.row_len, land = end;
    for (float x = .25f; x < 400; x += .25f) {
        float t = x / v, ball = s0 * x - .5f * P.gravity * t * t;
        float track = x < n * GEN.row_len ? sd * x : sd * n * GEN.row_len + so * (x - n * GEN.row_len);
        if (ball <= track) { land = x; break; }
    }
    int runout = (int)ceilf((land + v * LAND_CLEAR - end) / GEN.row_len);
    for (int i = 0; i < (runout > 2 ? runout : 2); ++i) add_plain(GEN.slope_deg);
}

static void t_steep(void)
{
    back_to_width();
    add_plain(GEN.slope_deg);
    add_dive(random_range(GEN.steep_min, GEN.steep_max), 4 + (int)(next_random() % 4));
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

/* An arch over the whole track: under it for the boost, or along the edge
 * and up over its curve onto the top. Every run opens under one. */
static void t_tunnel(int length, bool opening)
{
    back_to_width();
    /* now and then a short incline leads up to the mouth */
    if (!opening && random_unit() < .35f) {
        /* rounded over its top, so the ball doesn't fly into the mouth */
        for (int i = 0; i < 3; ++i) add_row(.25f, gen.cx, gen.w, 0);
        static const float round[] = {.12f, 0, -.12f}; /* slopes .06, 0, -.06 */
        for (int i = 0; i < 3; ++i) add_row(round[i], gen.cx, gen.w, 0);
    }
    if (opening) {
        for (int i = 0; i < length; ++i) mark_tunnel(add_plain(i < 4 ? 4 : T_SLOPE_DEG));
    } else {
        for (int i = 0; i < 3; ++i) add_plain(T_SLOPE_DEG);
        add_arch(length, T_SLOPE_DEG);
    }
    /* out: a run long enough to come down off the top, then a launch or a
     * dive into the city */
    roof_exit(T_SLOPE_DEG);
    if (!opening && random_unit() < .5f) {
        for (int i = 0; i < 2; ++i) add_row(.25f * (i + 1), gen.cx, gen.w, 0);
        gap_to(.25f, random_range(2.5f, 4), 0, GEN.width);
    } else {
        add_dive(28, 3);
    }
}

/* A launch ramp throws the ball over a gap onto the top of an arch. */
static void t_roof_launch(void)
{
    back_to_width();
    for (int i = 0; i < 3; ++i) add_plain(GEN.slope_deg);
    static const float rise[] = {-.2f, .1f, .3f, .45f};
    for (int i = 0; i < 4; ++i) add_row(rise[i], gen.cx, gen.w, 0);
    gap_to_ex(rise[3] / GEN.row_len, random_range(1.5f, 2.5f + difficulty()), 0, GEN.width, true);
}

/* A long stretch of scattered obstacles around a winding safe path: the
 * path drifts across the track no faster than a ball can steer, and every
 * few rows red cubes fill the lanes away from it, some sliding within
 * their own lane. Denser and closer together the further you get. */
static void t_mixed(void)
{
    back_to_width();
    float d = difficulty();
    int rows = 24 + (int)(next_random() % 16) + (int)(d * 20);
    int lane_rows = lane_spacing(1);                     /* rows to steer one lane across */
    float step = .8f * (gen.w / 3) / lane_rows;          /* the path's drift per row */
    float path = lane_x((int)(next_random() % 3)), target = path;
    int every = 2 + (int)((1 - d) * 3), next = every;    /* rows between obstacle rows */
    for (int i = 0; i < rows; ++i) {
        if (fabsf(target - path) < .01f && random_unit() < .25f) target = lane_x((int)(next_random() % 3));
        path += clampf(target - path, -step, step);
        Row *row = add_plain(GEN.slope_deg);
        if (--next > 0 || i < 2 || i > rows - 3) continue;
        next = every + (int)(next_random() % 2);
        float fill = .45f + .4f * d;
        for (int lane = 0; lane < 3; ++lane) {
            float x = lane_x(lane);
            /* a cube's half width, the ball's radius and some room */
            if (fabsf(x - path) < GEN.cube / 2 + P.radius + .45f || random_unit() > fill) continue;
            if (d > .25f && random_unit() < .25f) {
                /* sliding inside its own lane, never into the path's */
                float amp = (gen.w / 3 - GEN.cube) / 2;
                add_hazard(row, HAZ_CUBE, x, GEN.cube, GEN.cube, GEN.cube, amp, random_range(1.5f, 2.5f));
            } else {
                add_hazard(row, HAZ_CUBE, x, GEN.cube, GEN.cube, GEN.cube * (random_unit() < .2f ? 2 : 1), 0, 0);
            }
        }
    }
    for (int i = 0; i < 2; ++i) add_plain(GEN.slope_deg);
}

enum { T_STRAIGHT, T_CUBES, T_ALTERNATE, T_PILLARS, T_GATEWAY, T_BARRIER, T_MOVING, T_NARROW,
       T_GAP, T_RAMP, T_STEEP, T_BANK, T_OFFSET, T_PATTERN, T_LONG, T_ROOF_LAUNCH,
       T_TUNNEL, T_MIXED, T_COUNT };

/* Where the next section starts, the ball can be no faster than gen.v_hi:
 * its speed now, carried over every row already queued ahead of it. */
static void sync_speed(void)
{
    float v = fmaxf(speed, P.v_start);
    for (int r = (int)(dist / GEN.row_len) + 1; r < generated; ++r) {
        const Row *row = row_at(r);
        if (row) v = row->kind == ROW_GAP ? row_gain(v, 0, false, false)
                                          : row_gain(v, (row->y1 - row->y0) / GEN.row_len, true, row->tunnel);
    }
    for (int i = 0; i < pend_count; ++i) {
        const Row *row = &pending[(pend_head + i) % PENDING];
        v = row->kind == ROW_GAP ? row_gain(v, 0, false, false)
                                 : row_gain(v, (row->y1 - row->y0) / GEN.row_len, true, row->tunnel);
    }
    gen.v_hi = v;
}

static void run_template(void)
{
    sync_speed();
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
        [T_ROOF_LAUNCH] = .6f + .8f * d, [T_TUNNEL] = 1.6f + .6f * d, [T_MIXED] = 1.5f + 5 * d,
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
    case T_MIXED: t_mixed(); break;
    default: t_tunnel(14 + (int)(next_random() % 10), false); if (d > .4f) t_narrow(); break;
    }
    if (start < pend_count) pending[(pend_head + start) % PENDING].mark = true;
    gen.last_template = t;
    /* a short breather between sections early on; later the track is nonstop */
    int calm = d < .35f ? 2 : 0;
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
    *x = cx + h->x + h->amp * sinf(ticks / 60.0f * h->rate + h->phase);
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
    ticks = 0;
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
    char text[32];
    snprintf(text, sizeof(text), "Score %u", score);
    if (score > best) {
        best = score;
        new_best = true;
        save();
    }
    if (new_best && score >= 5) celebrate_start("New best!", text, 20);
    else celebrate_lose("You lose!", text, 10); /* the horn is the loss sound */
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

/* The ball's centre: above its contact point, or on a slanted surface (a
 * bank, an arch's side) out along the surface's normal. Drawing and
 * collisions both use it. */
static Vec3 ball_centre(void)
{
    Surface s;
    if (grounded && surface_at(bx, dist, by, &s)) return v3(bx - P.radius * sinf(s.bank), by + P.radius * cosf(s.bank), -dist);
    return v3(bx, by + P.radius, -dist);
}

static bool touches_hazard(void)
{
    Vec3 c = ball_centre();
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

/* An arch is solid. Inside, its walls are red: touching one ends the run.
 * Rolling into the front of the band: its inner half pushes the ball in
 * under the arch, its outer half lifts it onto the curve outside. Returns
 * true if the ball hit a red wall. */
static bool arch_walls(void)
{
    Row *row = row_at((int)floorf(dist / GEN.row_len));
    Surface s;
    if (!row || !row->tunnel || !surface_at(bx, dist, by, &s)) return false;
    float dx = bx - s.cx;
    if (s.tunnel && fabsf(dx) > ARCH_ROOM) {
        bx = s.cx + copysignf(ARCH_ROOM, dx);
        vx = 0;
        return true;
    }
    if (s.roof && s.y > by + 1) {
        if (fabsf(dx) < (ARCH_IN + ARCH_OUT) / 2) {
            bx = s.cx + copysignf(ARCH_ROOM, dx);
            vx = 0;
        } else if (grounded || by > s.floor - .2f) {
            by = s.y; /* up onto the foot of the curve */
        } else {
            bx = s.cx + copysignf(ARCH_OUT + .02f, dx); /* falling past the side */
        }
    }
    return false;
}

static void physics_step(float steer, float dt)
{
    Surface s;
    bool floor_here = surface_at(bx, dist, by, &s);
    in_tunnel = floor_here && s.tunnel;

    /* forward: a steady push, gravity along the slope, tunnel boost */
    float accel = P.base_accel;
    if (grounded && floor_here) accel += -P.gravity * s.slope / sqrtf(1 + s.slope * s.slope) * P.slope_accel; /* sin of the slope angle */
    if (in_tunnel) accel += P.tunnel_accel;
    /* the closer to top speed, the slower it builds */
    if (accel > 0) accel *= powf(1 - clampf(speed / P.v_max, 0, 1), .7f);
    speed = clampf(speed + accel * dt, picking ? 0 : P.v_start * .6f, P.v_max);

    /* sideways: accelerate while steering, slide to a stop when not */
    /* a low hop just off the track (a bounce, a small crest) still steers */
    float control = grounded || (floor_here && by < s.y + .6f) ? 1 : P.air_control;
    float ax = steer * P.lat_accel * control;
    if (grounded && floor_here) ax -= P.gravity * sinf(s.bank) * P.bank_pull;
    vx += ax * dt;
    if (fabsf(steer) < .1f) vx -= vx * (grounded ? P.ground_damp : P.air_damp) * dt;
    vx = clampf(vx, -P.lat_max, P.lat_max);

    bx += vx * dt;
    dist += speed * dt;
    if (arch_walls()) hit_red = true;
    floor_here = surface_at(bx, dist, by, &s);

    if (grounded) {
        if (!floor_here || s.y < by + vy * dt - .5f) {
            /* rolled off an edge, the end of a ramp, or a ledge: the side of
             * an arch or the end of its top. A ledge is a drop well
             * beyond what the slope under the ball predicts. */
            grounded = false;
        } else if (vy - P.gravity * dt > s.slope * speed + fmaxf(P.crest_margin, P.crest_slope * speed)) {
            /* over a crest: the track falls away faster than gravity pulls
             * the ball down, so it carries on through the air */
            grounded = false;
        } else {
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
        /* land on whatever is under the ball once it comes down to it */
        if (floor_here && by <= s.y && by > s.y - fmaxf(P.land_window, -vy * dt * 3)) {
            float along = s.slope * speed, into = along - vy; /* how fast it meets the track */
            if (into > 9) audio_play(SFX_HIT);
            by = s.y;
            last_ground_y = s.y;
            if (into > P.bounce_min) {
                vy = along + fminf(into * P.bounce, P.bounce_max); /* a hard landing bounces */
            } else {
                vy = along;
                grounded = true;
            }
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
        if (hit_red || touches_hazard()) { hit_red = false; crash(); return; }
    }
    if ((frame & 63) == 0) orthonormalize();
    if (in_tunnel && !was_tunnel) { boost_timer = 70; audio_play(SFX_BOOST); }

    /* a point for each new section reached */
    int r = (int)floorf(dist / GEN.row_len);
    while (scored_row < r) {
        Row *row = row_at(++scored_row);
        if (row && row->mark) ++score;
    }
    /* lost: well below the track under the ball, or with no track under it,
     * well below where it last touched down. A long flight down a steep
     * stretch, still over the track, is not a fall. */
    if (!grounded) {
        Surface s;
        float ref = surface_at(bx, dist, by, &s) ? s.floor : last_ground_y;
        if (by < ref - P.fall_depth) { dead = true; end_timer = 0; audio_play(SFX_NEAR_MISS); }
    }
}

static void animate(void)
{
    ++ticks;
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
            /* hazards and arch blocks: a heavy outline over a dim fill */
            v = edge < 4 ? 255 : 70;
            texels[TEX_HAZARD][i] = RGB(v, v, v);
            /* tunnel floor: a wide chevron pointing ahead (towards v = 0) */
            int arm = abs(y - (6 + abs(x - 16)));
            v = arm < 3 && y < 24 ? 255 : 0;
            texels[TEX_CHEVRON][i] = RGB(v, v, v);
            /* ball: a line along two edges over a dim fill; patches that
             * shouldn't carry a line use only the lineless half */
            v = (x < 4 || y < 4) ? 255 : 40;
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
    fog = fmaxf(fog, .7f); /* red stays readable far ahead */
    float cell = h->kind == HAZ_BARRIER ? GEN.cube : h->w;
    draw_box(TEX_HAZARD, x - h->w / 2, x + h->w / 2, base, base + h->h, z + h->d / 2, z - h->d / 2,
             C_HAZARD, C_HAZARD, fog, cell, h->kind == HAZ_PILLAR ? GEN.cube : h->h);
}

enum { ARCH_SEGS = 10 }; /* blocks around the half circle */

/* One row of an arch: its inner (red) and outer (green) curves as bands
 * of outlined blocks, and on the first row the front of the arch, a ring of blocks.
 * Whichever curve faces away from the camera goes first, so the near one
 * covers it: from under the arch that is the outside, from anywhere else
 * the inside. */
static void draw_arch(const Row *row, float f0, float fog)
{
    /* the corners and middles of the blocks around the half circle */
    static float cs[ARCH_SEGS + 1], sn[ARCH_SEGS + 1], mc[ARCH_SEGS], ms[ARCH_SEGS];
    static bool made;
    if (!made) {
        made = true;
        for (int i = 0; i <= ARCH_SEGS; ++i) { cs[i] = cosf(pi * i / ARCH_SEGS); sn[i] = sinf(pi * i / ARCH_SEGS); }
        for (int i = 0; i < ARCH_SEGS; ++i) { mc[i] = cosf(pi * (i + .5f) / ARCH_SEGS); ms[i] = sinf(pi * (i + .5f) / ARCH_SEGS); }
    }
    float cn, wn, yn, bn, cf_, wf, yf, bf;
    row_shape(row, f0, &cn, &wn, &yn, &bn);
    row_shape(row, 1, &cf_, &wf, &yf, &bf);
    float zn = -(row->index + f0) * GEN.row_len, zf = -(row->index + 1) * GEN.row_len, vlen = 1 - f0;
    uint32_t c = shade(C_GREEN, fmaxf(fog, .6f)), red = shade(C_RED, fmaxf(fog, .7f));
    float ex = eye.x - cn, ey = eye.y - yn;
    bool under = ey > 0 && ex * ex + ey * ey < ARCH_IN * ARCH_IN;
    for (int pass = 0; pass < 2; ++pass) {
        bool outer = (pass == 0) == under;
        float r = outer ? ARCH_OUT : ARCH_IN;
        for (int i = 0; i < ARCH_SEGS; ++i) {
            /* a block turned away from the camera is inside the solid band,
             * always covered: the outside faces out, the inside in. A little
             * slack keeps blocks seen edge on. */
            float facing = (ex - r * mc[i]) * mc[i] + (ey - r * ms[i]) * ms[i];
            if (outer ? facing < -.3f : facing > .3f) continue;
            quad(TEX_HAZARD, v3(cf_ + r * cs[i], yf + r * sn[i], zf), v3(cf_ + r * cs[i + 1], yf + r * sn[i + 1], zf),
                 v3(cn + r * cs[i + 1], yn + r * sn[i + 1], zn), v3(cn + r * cs[i], yn + r * sn[i], zn), 1, vlen, outer ? c : red);
        }
    }
    const Row *nearer = row_at(row->index - 1);
    if (f0 == 0 && (!nearer || !nearer->tunnel) && eye.z > zn)
        for (int i = 0; i < ARCH_SEGS; ++i)
            quad(TEX_HAZARD, v3(cn + ARCH_OUT * cs[i], yn + ARCH_OUT * sn[i], zn), v3(cn + ARCH_OUT * cs[i + 1], yn + ARCH_OUT * sn[i + 1], zn),
                 v3(cn + ARCH_IN * cs[i + 1], yn + ARCH_IN * sn[i + 1], zn), v3(cn + ARCH_IN * cs[i], yn + ARCH_IN * sn[i], zn), 1, 1, c);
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
    quad(TEX_GRID, fl, fr, nr, nl, 3, vlen, shade(top, fog));
    if (row->tunnel) {
        /* chevrons down the floor under the arch */
        Vec3 cl_n = v3(cn - ARCH_IN, yn, zn), cr_n = v3(cn + ARCH_IN, yn, zn);
        Vec3 cl_f = v3(cf_ - ARCH_IN, yf, zf), cr_f = v3(cf_ + ARCH_IN, yf, zf);
        quad(TEX_CHEVRON, cl_f, cr_f, cr_n, cl_n, 1, vlen, shade(C_ARROW, fog));
    }
    for (int i = 0; i < row->hazards; ++i) draw_hazard(row, &row->haz[i], fog);
    if (row->tunnel) draw_arch(row, f0, fog);
}

enum { LON = 12, LAT = 8 };

static void draw_ball(void)
{
    if (picking || (dead && crashed)) return;
    Vec3 c = ball_centre();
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
            /* four meridians and three parallels: other patches map to the
             * texture's lineless half */
            float u0 = j % 3 == 0 ? 0 : .5f, v0 = i % 2 == 0 && i ? 0 : .5f;
            o[0] = (SceneVertex){u0, v0, color, wa.x, wa.y, wa.z};
            o[1] = (SceneVertex){1, v0, color, wb.x, wb.y, wb.z};
            o[2] = (SceneVertex){1, 1, color, we.x, we.y, we.z};
            o[3] = o[0];
            o[4] = o[2];
            o[5] = (SceneVertex){u0, 1, color, wd.x, wd.y, wd.z};
            batch_n += 6;
        }
}

static void set_camera(void)
{
    float behind = 4.4f, above = 3.6f;
    float follow = picking ? by : fmaxf(by, last_ground_y - 5);
    if (!dead || !crashed) cam_y += (follow - cam_y) * (picking ? .2f : grounded ? .35f : .18f);
    cam_x += (bx - cam_x) * .3f;
    float cam_d = dist - behind;
    /* stay under tunnel roofs */
    Surface s;
    float height = cam_y + above;
    if (surface_at(cam_x, cam_d, by, &s)) height = fmaxf(height, s.y + .9f); /* never below the track behind the ball */
    /* under an arch, below its roof; easing down over the few units before
     * a mouth, so the camera doesn't drop all at once going in */
    for (int k = 0; k < 6; ++k)
        if (surface_at(cam_x, cam_d + k, by, &s) && s.tunnel) height = fminf(height, s.head + .6f + k * .3f);
    float ahead_cx, ahead_y;
    float aim_y = cam_y - .6f;
    if (track_at(dist + 12, &ahead_cx, &ahead_y)) aim_y = lerp(cam_y, ahead_y, .5f) - 1.6f; /* look down on the ball and the hill */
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
        int wave = (int)(sinf(menu_age * .08f + i * .7f) * 2);
        label(x + 3, y + wave - drop + 3, 3, C_TEXT_RED, letter);
        label(x, y + wave - drop, 3, C_TEXT, letter);
        x += label_width(3, letter);
    }
}

static void draw_menu(void)
{
    half_tint_rect(110, 18, 260, 206, RGB(0, 0, 0));
    draw_title(WIDTH / 2, 34);
    int pulse = (int)(sinf(menu_age * .2f) * 2);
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
