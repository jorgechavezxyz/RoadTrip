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
#include "savestate.h"
#include "celebrate.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pspctrl.h>
#ifdef __3DS__
#include "platform_3ds.h"
#endif

static const float pi = 3.14159265f;

/* Screen text and sparks, in the game's palette */
#define C_TEXT RGB(0x39, 0xff, 0x00)
#define C_TEXT_RED RGB(0xff, 0x00, 0x00)

/* ---- Tuning ---- */

static const struct {
    float radius, gravity;
    float v_start, v_max, base_accel, base_accel_max, slope_accel;
    float lat_accel, lat_max, ground_damp, air_damp, air_control, bank_pull;
    float land_window, fall_depth;
    float crest_margin, crest_slope, bounce, bounce_min, bounce_max;
} P = {
    .radius = 0.5f, .gravity = 24,
    .v_start = 10, .v_max = 90, .base_accel = 0.55f, .base_accel_max = 1.0f, .slope_accel = 0.17f,
    .lat_accel = 33, .lat_max = 10, .ground_damp = 5.0f, .air_damp = 0.8f, .air_control = 0.62f, .bank_pull = 0.75f,
    .land_window = 1.2f, .fall_depth = 18,
    /* airtime: the ball leaves the track over a real crest, where the slope
     * falls away by more than crest_slope (rise over run, about 6 degrees)
     * and faster than gravity can follow by crest_margin (units/s); a
     * landing faster than bounce_min into the track bounces back at bounce
     * of it, at most bounce_max: a small hop that still steers */
    .crest_margin = 1.5f, .crest_slope = .1f, .bounce = .18f, .bounce_min = 9, .bounce_max = 2.6f,
};

/* rows are row_len long; a standard platform is width across; a red
 * block is cube on each side. The platform families' own shapes are with
 * the generator, under "Track: platforms". */
static const struct { float row_len, width, cube; } GEN = {.row_len = 2, .width = 6, .cube = 1.7f};

enum { VIEW_ROWS = 56, RING = 128, PENDING = 512, MAX_HAZ = 3, CITY_SLICE = 12 };

/* ---- Track rows ---- */

enum { ROW_TRACK, ROW_GAP };
/* a cube stands still; a hor slides amp either side of x, phase seconds
 * into its cycle; a vert rises amp above the track and falls again, after
 * waiting rate seconds */
enum { HAZ_CUBE, HAZ_HOR, HAZ_VERT };

typedef struct {
    uint8_t kind;
    float x, z;          /* centre: across from the row centre, along from the row's near edge */
    float w, d, h;       /* width, depth, height */
    float amp, rate, phase;
} Hazard;

/* Green tunnels are safe hollow arches with a rideable curved roof.
 * Speed tunnels have an open ceiling and a red barrier on each side.
 * The central lane boosts the ball, and green ramps bypass the barriers. */
enum { TUN_NONE, TUN_GREEN, TUN_RED };
static const float TUN_IN = 2.5f, RED_OUT = 2.85f, RED_TOP_IN = 2.18f, RED_HEIGHT = 2.45f;
static const float GREEN_E = 3.6f, GREEN_H = 2.9f, TUN_W = 8.6f;
static const float LANE_DEG = 6, LANE_TOP = 2, T_SLOPE_DEG = 7;
/* how far from the middle a ball on the floor inside can roll before its
 * side meets the curved wall */
#define TUN_ROOM sqrtf((TUN_IN - P.radius) * (TUN_IN - P.radius) - P.radius * P.radius)

typedef struct {
    int index;           /* absolute row, -1 when empty */
    uint8_t kind, hazards;
    uint8_t tunnel;      /* TUN_GREEN or TUN_RED: under an arch */
    bool mark;           /* a new section starts here and scores a point */
    uint16_t tid;        /* a red tunnel's number in the run, from 1 */
    uint16_t sect;       /* the section it belongs to, from 0 */
    uint8_t fam, gidx;   /* the family of its platform, and that platform's place in its group */
    float y0, y1, cx0, cx1, w0, w1, b0, b1; /* near (0) and far (1) edge: height, centre, width, bank */
    float ln0, ln1;      /* a red tunnel's side ramps: height over the floor */
    Hazard haz[MAX_HAZ];
} Row;

static Row rows[RING];
static int generated;
static Row pending[PENDING];
static int pend_head, pend_count;

/* slope: of the last track row queued (has_slope: one is, since the last
 * gap) */
static struct {
    float y, cx, w, bank;            /* where the last row queued ends */
    float distance, slope, v_hi;
    bool opened, has_slope;
    unsigned boosts;
    int section, stage, last_stage, family, gidx, left;
    uint8_t pick[3];                 /* this section's families: early, middle, late */
    float group_cx, tunnel_cx, last_dx, hor_from;
    /* how the last platform ends: the slope the ball leaves it at, and
     * whether that is a ramp; alt, if has_alt, a second way off (a speed
     * tunnel's side ramps): its slope and its height over the floor */
    float exit_slope, alt[2];
    bool exit_ramp, has_alt;
} gen;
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

/* A green arch's outside: height over the floor at dx from the middle, and its slope. */
static float green_top(float dx)
{
    float a = fabsf(dx) / GREEN_E;
    return a >= 1 ? 0 : GREEN_H * cosf(a * pi / 2);
}
static float green_slope(float dx)
{
    float a = fabsf(dx) / GREEN_E;
    return a >= 1 ? 0 : -copysignf(GREEN_H * pi / (2 * GREEN_E) * sinf(a * pi / 2), dx);
}

/* Speed tunnels: the k-th one of a run (from 0) adds dv to the speed, fed
 * in over a second or so (the first, which opens every run, over about
 * four), and lifts the steady push the ball gets from then on. */
static float boost_dv(unsigned k) { return k == 0 ? 6 : 4 + 1.5f * (k < 6 ? k : 6); }
static float base_accel_for(unsigned boosts)
{
    return fminf(P.base_accel_max, P.base_accel + .08f * (boosts > 1 ? boosts - 1 : 0));
}

/* ---- Game state ---- */

static unsigned best;
static bool picking, paused, dead, crashed, over, new_best;
static int end_timer, boost_timer, hint_timer, menu_age;
static unsigned frame, score;
static uint32_t run_seed;
/* frames the world has run this run: moving blocks keep to it, so they
 * stand still while paused. (frame starts at the system clock, far too
 * large to stay smooth once it is made a float.) */
static unsigned ticks;
static int scored_row;

/* the ball */
static float dist, speed, bx, by, vx, vy, last_ground_y;
static bool grounded, in_tunnel, hit_red;
/* speed tunnels taken this run, the last one's number, and the boost
 * still to feed in, at boost_rate units/s each second */
static unsigned boosts, boost_tid;
static float boost_pool, boost_rate;
/* where the ball is in the tunnel it is in: 0 not in one, 1 in the
 * passage, 2 outside (on the roof, the margin or a side ramp, or above) */
static uint8_t tun_region;
static float orient[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}, omega[3];

/* the camera */
static const float camera_behind = 4.4f, camera_above = 3.6f;
static float cam_x, cam_y, cam_fov;
static void update_camera(void);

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

/* tunnel: in an arch's passage; roof: on an arch's outside (red: on a red
 * one); lane: on a red tunnel's side ramp; arch: which kind of tunnel;
 * head: the highest a ball's bottom can rise; floor: the platform under it all */
typedef struct { float y, slope, bank, cx, w, head, floor; bool tunnel, roof, red, lane; uint8_t arch; } Surface;

/* The row's shape at fraction f along it. */
static void row_shape(const Row *row, float f, float *cx, float *w, float *y, float *bank)
{
    *cx = lerp(row->cx0, row->cx1, f);
    *w = lerp(row->w0, row->w1, f);
    *y = lerp(row->y0, row->y1, f);
    *bank = lerp(row->b0, row->b1, f);
}

/* The surface under (x, d) that a ball whose bottom is at height yref rests
 * on or falls to, or false over a gap or past an edge. A tunnel row stacks
 * surfaces: under the arch, the floor; over it, the arch's outside; beside
 * it, a green margin (at floor level) or a red tunnel's side ramp. Which
 * one depends on where the ball's centre is: inside the arch's inner
 * circle, or anywhere else. */
static bool surface_at(float x, float d, float yref, Surface *s)
{
    int r = (int)floorf(d / GEN.row_len);
    Row *row = row_at(r);
    if (!row || row->kind == ROW_GAP) return false;
    float f = d / GEN.row_len - r, cx, w, y, bank;
    row_shape(row, f, &cx, &w, &y, &bank);
    float dx = x - cx;
    if (fabsf(dx) > w / 2) return false;
    s->y = s->floor = bank ? y + dx * tanf(bank) : y;
    s->slope = (row->y1 - row->y0) / GEN.row_len;
    s->bank = bank;
    s->cx = cx;
    s->w = w;
    s->head = 1e9f;
    s->tunnel = s->roof = s->red = s->lane = false;
    s->arch = row->tunnel;
    if (row->tunnel) {
        /* the ball's centre above the floor; a ball below the floor counts as on it */
        float c = fmaxf(yref - y, 0) + P.radius;
        float side = fabsf(dx);
        if (row->tunnel == TUN_GREEN) {
            if (dx * dx + c * c < TUN_IN * TUN_IN) {
                s->tunnel = true;
                s->head = y + TUN_IN - 2 * P.radius - .05f;
            } else if (side < GREEN_E) {
                s->y = y + green_top(dx);
                s->bank = atanf(green_slope(dx));
                s->roof = true;
            }
        } else if (side >= RED_OUT) {
            s->y = y + lerp(row->ln0, row->ln1, f);
            s->slope = (row->y1 + row->ln1 - row->y0 - row->ln0) / GEN.row_len;
            s->lane = true;
        } else if (side >= RED_TOP_IN && (side >= TUN_IN || yref >= y + RED_HEIGHT)) {
            s->y = y + RED_HEIGHT;
            s->roof = s->red = true;
        } else {
            s->tunnel = true;
        }
    }
    return true;
}

/* Track height and centre at d, ignoring edges, for the title flyover and city. */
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
    row->sect = (uint16_t)gen.section;
    row->fam = (uint8_t)gen.family;
    row->gidx = (uint8_t)gen.gidx;
    return row;
}

/* The live ball and the generator use the same downhill acceleration. */
static float forward_accel(float v, float slope, bool ground, float base)
{
    float a = base;
    if (ground) a -= P.gravity * slope / sqrtf(1 + slope * slope) * P.slope_accel;
    return a > 0 ? a * powf(1 - clampf(v / P.v_max, 0, 1), .7f) : a;
}

/* Estimate the change over one row: dv/dd = acceleration / speed. */
static float row_gain(float v, float slope, bool ground, float base)
{
    return clampf(v + GEN.row_len * forward_accel(v, slope, ground, base) / v,
                  P.v_start * .6f, P.v_max);
}

/* A platform row from the current end state to the given one. */
static Row *add_row_raw(float dy, float cx, float w, float bank)
{
    gen.slope = dy / GEN.row_len;
    gen.v_hi = row_gain(gen.v_hi, gen.slope, true, base_accel_for(gen.boosts));
    gen.has_slope = true;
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
 * first: the ball leaves a platform only off its end. */
static Row *add_row(float dy, float cx, float w, float bank)
{
    float s = dy / GEN.row_len;
    if (gen.has_slope)
        for (float k = gen.slope - .08f; k > s + .02f; k -= .08f) add_row_raw(k * GEN.row_len, gen.cx, gen.w, gen.bank);
    return add_row_raw(dy, cx, w, bank);
}

static Row *add_plain(float degrees) { return add_row(drop_for(degrees), gen.cx, gen.w, gen.bank); }

static void add_gap(int count)
{
    gen.has_slope = false; /* the ball arrives in the air */
    for (int i = 0; i < count; ++i) {
        gen.v_hi = row_gain(gen.v_hi, 0, false, base_accel_for(gen.boosts));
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
    row->haz[row->hazards++] = (Hazard){kind, x, GEN.row_len / 2, w, d, h, amp, rate, 0};
}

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

/* Where the next section starts, the ball can be no faster than gen.v_hi:
 * its speed now and the boost still to come in, carried over every row
 * already queued ahead of it, taking every speed tunnel's boost. */
static float project_row(float v, const Row *row, unsigned *k, unsigned *seen)
{
    if (row->tunnel == TUN_RED && row->tid != *seen) {
        *seen = row->tid;
        if (row->tid != boost_tid) { v = fminf(P.v_max, v + boost_dv(row->tid - 1)); *k = row->tid; }
    }
    return row->kind == ROW_GAP ? row_gain(v, 0, false, base_accel_for(*k))
                                : row_gain(v, (row->y1 - row->y0) / GEN.row_len, true, base_accel_for(*k));
}

static void sync_speed(void)
{
    float v = fmaxf(speed, P.v_start) + boost_pool;
    unsigned k = boosts, seen = boost_tid;
    for (int r = (int)(dist / GEN.row_len) + 1; r < generated; ++r) {
        const Row *row = row_at(r);
        if (row) v = project_row(v, row, &k, &seen);
    }
    for (int i = 0; i < pend_count; ++i) v = project_row(v, &pending[(pend_head + i) % PENDING], &k, &seen);
    gen.v_hi = fminf(P.v_max, v);
}

/* ---- Track: platforms ----
 *
 * The track is a descending series of separate platforms, each a structure
 * of its own, with a gap and a drop between one and the next. A platform
 * is built from rows like everything else: a run-in where a ball coming off
 * the last one lands, then its family's fixed layout, then its end, an edge
 * it rolls off or a ramp that throws it. Only the run-in is sized to the
 * ball's speed (a faster ball flies further before it comes down); every
 * family's layout is the same however fast the ball is going, so a run
 * gets harder by getting faster, not stranger.
 *
 * The platforms come in sections. Each has an early, a middle and a late
 * group, and starts with a speed tunnel; every run opens in one. A group
 * is one family, picked at random from the pool for its place and built
 * several platforms running. From POOL_CHANGE points, straights and snakes
 * leave the pools. The same family may come up in consecutive sections.
 *
 * Every number here is a starting value to tune by playing: the original
 * game's weights, group lengths and sizes have not been measured. */
enum { F_RNG, F_SLANTS, F_STRAIGHTS, F_TREBLOCKS, F_TUNNELS, F_SNAKES, F_HORS, F_VERTS, F_SPEED, F_COUNT };
enum { S_EARLY, S_MIDDLE, S_LATE, S_SPEED };
static const struct {
    const char *name;
    uint8_t stage, group;     /* the group it fills, and how many platforms */
    float weight, weight_50;  /* its share of that pool before POOL_CHANGE points and from then (0: left out) */
    float w;                  /* platform width (0: a tunnel's, TUN_W) */
    float offset;             /* the most each platform shifts sideways from the last, at random (0: lined up) */
    bool ramp;                /* ends in an exit ramp, not an edge */
} FAMILY[F_COUNT] = {
    [F_RNG]       = {"RNG Blocks", S_EARLY, 3, 1, 1, 8.0f, 0, false},
    [F_SLANTS]    = {"Slants", S_EARLY, 3, 1, 1, 9.4f, 0, false},
    [F_STRAIGHTS] = {"Straights", S_EARLY, 3, 1, 0, 2.4f, 0, true},
    [F_TREBLOCKS] = {"Treblocks", S_MIDDLE, 3, 1, 1, 6.0f, 2.5f, false},
    [F_TUNNELS]   = {"Tunnels", S_MIDDLE, 3, 1, 1, 0, 2.0f, true},
    [F_SNAKES]    = {"Snakes", S_MIDDLE, 3, 1, 0, 2.6f, 2.0f, true},
    [F_HORS]      = {"Hors", S_LATE, 3, 1, 1, 7.0f, 0, false},
    [F_VERTS]     = {"Verts", S_LATE, 3, 1, 1, 6.0f, 0, false},
    [F_SPEED]     = {"Speedtunnel", S_SPEED, 1, 0, 0, 0, 0, true},
};
static const unsigned POOL_CHANGE = 50;

/* The drop from one platform's end to the next one's start, by the stage
 * of each, and the extra before the first snake of a group. */
static const float DROP[4][4] = {
    /*            early  middle  late   speed */
    [S_EARLY]  = {1.2f, 1.6f, 0, 0},
    [S_MIDDLE] = {0, 1.4f, 1.6f, 0},
    [S_LATE]   = {0, 0, 1.4f, 1.8f},
    [S_SPEED]  = {1.5f, 0, 0, 0},
};
static const float SNAKE_DROP = 3.5f;

/* Shapes. Lengths are in rows (GEN.row_len units). */
static const float PLAT_DEG = 15, RAMP_LIP = 9; /* downhill slope; an exit ramp curves up over three rows to RAMP_LIP degrees up */
static const int RUN_MIN = 2;                     /* the shortest run-in */
static const float LAND_SETTLE = .3f;
static const struct { int rows, block_row; } RNG_P = {8, 3};
static const struct { int rows; float bank_deg; } SLANT_P = {12, 14};
static const struct { int rows; } STRAIGHT_P = {20};
/* Treblocks, from the entrance: blocks at both edges, a large block in
 * the middle a little way on, then both edges again much further on */
static const struct { int row2, row3, tail; float edge_w, mid_w; } TRE_P = {8, 24, 3, 1.4f, 2.0f};
static const struct { int rows; float roof_chance; } TUNNEL_P = {10, .35f};
static const struct { int rows; float amp, wave; } SNAKE_P = {52, 1.2f, 70}; /* wave: units per bend and back */
static const struct { int rows, block_row; float cycle; } HOR_P = {10, 3, 4};
/* Verts: with the delays a quarter cycle apart, at least one block is
 * always more than lift * 5/12 up: room for the ball under it */
static const struct { int rows, block_row; float cycle, lift, delay[3]; } VERT_P = {10, 3, 4, 2.4f, {0, 3, 6}};
static const struct { int rows, opening_rows; } SPEED_P = {10, 28};

/* Developer builds (-DSLANT_DEV=1) show the generator's state on screen,
 * and can force one family into its stage's groups (-DSLANT_FORCE=n, an
 * F_ number) or start runs at a score (-DSLANT_START_SCORE=49). */
#ifndef SLANT_DEV
#define SLANT_DEV 0
#endif
#ifndef SLANT_FORCE
#define SLANT_FORCE -1
#endif
#ifndef SLANT_START_SCORE
#define SLANT_START_SCORE 0
#endif

/* When each section started: the ball reached its speed tunnel (by
 * distance, so going round the tunnel counts). Moving blocks keep to their
 * section's clock, not to when the ball meets them or the track was built:
 * the same blocks in a group move together. -1: not reached yet. */
enum { SECTS = 16 };
static int sect_t0[SECTS];

static float sect_time(const Row *row)
{
    int t0 = sect_t0[row->sect % SECTS];
    return t0 < 0 ? 0 : (int)(ticks - (unsigned)t0) / 60.0f;
}

/* 0 up to 1 over half a cycle and back over the other half */
static float tri(float t, float cycle)
{
    float p = fmodf(t, cycle), half = cycle / 2;
    return p < half ? p / half : (cycle - p) / half;
}

static float lane_x(int lane) { return (lane - 1) * gen.w / 3; }

static int pick_family(int stage)
{
#if SLANT_FORCE >= 0
    if (FAMILY[SLANT_FORCE].stage == stage) return SLANT_FORCE;
#endif
    bool later = score >= POOL_CHANGE;
    float total = 0;
    for (int f = 0; f < F_COUNT; ++f)
        if (FAMILY[f].stage == stage) total += later ? FAMILY[f].weight_50 : FAMILY[f].weight;
    float r = random_unit() * total;
    int last = -1;
    for (int f = 0; f < F_COUNT; ++f) {
        float w = FAMILY[f].stage == stage ? (later ? FAMILY[f].weight_50 : FAMILY[f].weight) : 0;
        if (w <= 0) continue;
        last = f;
        if (r < w) return f;
        r -= w;
    }
    return last;
}

/* After an arch: a plain run out as long as the flight of the fastest ball
 * rolling off the top's end, and room to steer after it lands. */
static void roof_exit(float top_deg)
{
    float v = speed_high(), s = -tanf(T_SLOPE_DEG * pi / 180);
    float land = flight_land(v, -tanf(top_deg * pi / 180), GREEN_H, 0, s);
    int n = (int)clampf(ceilf((land + v * LAND_CLEAR) / GEN.row_len), 6, 90);
    for (int i = 0; i < n; ++i) add_plain(T_SLOPE_DEG);
}

/* n rows under a green arch */
static void add_arch(int n, float degrees)
{
    for (int i = 0; i < n; ++i) add_plain(degrees)->tunnel = TUN_GREEN;
}

/* Rows of plain platform before a tunnel's mouth: about half a second at
 * the fastest the ball can be going, to line up with the way past it. */
static int apron(void) { return (int)clampf(ceilf(gen.v_hi * .45f / GEN.row_len), 3, 18); }

/* From the end of the last platform to the start of the next: a gap the
 * slowest ball clears, a drop, then the next platform's width, centre and
 * bank (the centre as near cx as a ball off the main way can steer in its
 * flight). Returns the run-in it needs: as far as the fastest ball flies
 * before it comes down onto a platform sloping land_deg, and a moment to
 * settle (LAND_SETTLE of LAND_CLEAR; all of it on an arch's top, which
 * ends in a drop), at least min_rows. With roof set the landing is the top
 * of a green arch, its floor GREEN_H lower.
 *
 * A speed tunnel's side ramps are a second way off (gen.alt): the gap is
 * short enough for their flatter flight too. Where the next platform is
 * narrow and set to one side, as Straights are, only the side ramp on that
 * side lines up with it. */
static int connect(float drop, float cx, float w, float bank, int min_rows, bool roof, float land_deg)
{
    float lo = speed_low(), hi = speed_high(), s = gen.exit_slope;
    /* a bank lowers one edge of the last platform and lifts one of the next */
    drop += fabsf(tanf(gen.bank)) * gen.w / 2 + fabsf(tanf(bank)) * w / 2;
    float alt_drop = drop + gen.alt[1];
    float shortest = reach(lo, s, drop), t = flight_time(lo, s, drop);
    if (gen.has_alt) shortest = fminf(shortest, reach(lo, gen.alt[0], alt_drop));
    int gap_rows = (int)clampf(floorf(shortest * .62f / GEN.row_len), 1, 17);
    float gap_len = gap_rows * GEN.row_len, land_s = -tanf(land_deg * pi / 180);
    float far = flight_land(hi, s, drop, gap_len, land_s);
    if (gen.has_alt) far = fmaxf(far, flight_land(hi, gen.alt[0], alt_drop, gap_len, land_s));
    float limit = fmaxf(0, air_reach(t) * .6f + w / 2 - .8f);
    float dx = clampf(cx - gen.cx, -limit, limit);
    add_gap(gap_rows);
    gen.y -= drop + (roof ? GREEN_H : 0);
    gen.cx += dx;
    gen.w = w;
    gen.bank = bank;
    gen.has_alt = false;
    gen.alt[1] = 0;
    gen.last_dx = dx;
    float settle = hi * LAND_CLEAR * (roof ? 1 : LAND_SETTLE);
    return (int)fmaxf(min_rows, ceilf((far + settle - gap_len) / GEN.row_len));
}

/* A platform's end: an edge it rolls off, or a ramp curving up from the
 * slope it had, deg down, to RAMP_LIP up. */
static void finish(bool ramp, float deg)
{
    if (ramp) for (int i = 1; i <= 3; ++i) add_row(drop_for(deg - (deg + RAMP_LIP) * i / 3), gen.cx, gen.w, gen.bank);
    gen.exit_slope = gen.slope;
    gen.exit_ramp = ramp;
}

static void plain_rows(int n, float deg) { for (int i = 0; i < n; ++i) add_plain(deg); }

/* RNG Blocks: a short wide platform with one red block, anywhere across it
 * but the right sixth, which is always clear. */
static void p_rng(int run)
{
    plain_rows(run, PLAT_DEG);
    float w = gen.w, c = GEN.cube;
    for (int i = 0; i < RNG_P.rows; ++i) {
        Row *row = add_plain(PLAT_DEG);
        if (i == RNG_P.block_row) add_hazard(row, HAZ_CUBE, random_range(-w / 2 + c / 2, w / 2 - w / 6 - c / 2), c, c, c, 0, 0);
    }
}

/* Slants: a wide platform banked one way or the other, all of it. */
static void p_slant(int run)
{
    plain_rows(run, PLAT_DEG);
    plain_rows(SLANT_P.rows, PLAT_DEG);
}

/* Straights: a long narrow strip, nothing on it, a ramp at its end. */
static void p_straight(int run) { plain_rows(run + STRAIGHT_P.rows, PLAT_DEG); }

/* Treblocks: always the same five blocks. Centre, round the big one to
 * either side, centre again. */
static void p_treblock(int run)
{
    plain_rows(run, PLAT_DEG);
    float w = gen.w, c = GEN.cube, e = TRE_P.edge_w;
    for (int i = 0; i <= TRE_P.row3 + TRE_P.tail; ++i) {
        Row *row = add_plain(PLAT_DEG);
        if (i == 0 || i == TRE_P.row3) {
            add_hazard(row, HAZ_CUBE, -w / 2 + e / 2, e, c, c, 0, 0);
            add_hazard(row, HAZ_CUBE, w / 2 - e / 2, e, c, c, 0, 0);
        } else if (i == TRE_P.row2) {
            add_hazard(row, HAZ_CUBE, 0, TRE_P.mid_w, c, c, 0, 0);
        }
    }
}

/* Snakes: a narrow strip curving out to one side and back, out to the
 * other and back, then a ramp. The same curve every time. */
static void p_snake(int run)
{
    plain_rows(run, PLAT_DEG);
    float base = gen.cx;
    for (int i = 1; i <= SNAKE_P.rows; ++i)
        add_row(drop_for(PLAT_DEG), base + SNAKE_P.amp * sinf(2 * pi * i * GEN.row_len / SNAKE_P.wave), gen.w, 0);
}

/* Hors: a wide platform with a red block sliding from edge to edge and
 * back, half a cycle each way. */
static void p_hor(int run)
{
    plain_rows(run, PLAT_DEG);
    float c = GEN.cube;
    for (int i = 0; i < HOR_P.rows; ++i) {
        Row *row = add_plain(PLAT_DEG);
        if (i != HOR_P.block_row) continue;
        add_hazard(row, HAZ_HOR, 0, c, c, c, gen.w / 2 - c / 2 - .05f, 0);
        row->haz[0].phase = gen.hor_from;
    }
}

/* Verts: three blocks across the platform, rising and falling. Each waits
 * its delay from the start of the section, then keeps to the cycle. */
static void p_vert(int run)
{
    plain_rows(run, PLAT_DEG);
    float c = GEN.cube, bw = gen.w / 3 - .2f;
    for (int i = 0; i < VERT_P.rows; ++i) {
        Row *row = add_plain(PLAT_DEG);
        if (i == VERT_P.block_row)
            for (int lane = 0; lane < 3; ++lane) add_hazard(row, HAZ_VERT, lane_x(lane), bw, c, c, VERT_P.lift, VERT_P.delay[lane]);
    }
}

/* An ordinary green tunnel: through it, along the margin beside it, or up
 * its side and over the top. After a ramp, sometimes the flight lands on
 * the top. */
static void p_green(float drop, float cx, bool roof)
{
    if (roof) {
        /* nearly level, so the roof stays under a long flight */
        int run = connect(drop, cx, TUN_W, 0, 0, true, 2);
        add_arch(run > TUNNEL_P.rows ? run : TUNNEL_P.rows, 2);
        roof_exit(2);
    } else {
        int run = connect(drop, cx, TUN_W, 0, apron(), false, T_SLOPE_DEG);
        plain_rows(run, T_SLOPE_DEG);
        add_arch(TUNNEL_P.rows, T_SLOPE_DEG);
        roof_exit(T_SLOPE_DEG);
    }
    finish(true, T_SLOPE_DEG);
}

/* A red speed tunnel: through it for the boost and off its exit ramp, or
 * round it on a side ramp. Every run opens inside one. */
static void p_speed(bool opening, float drop)
{
    if (opening) gen.w = TUN_W;
    else plain_rows(connect(drop, gen.cx, TUN_W, 0, apron(), false, T_SLOPE_DEG), T_SLOPE_DEG);
    gen.tunnel_cx = gen.cx;
    unsigned k = gen.boosts++;
    gen.v_hi = fminf(P.v_max, gen.v_hi + boost_dv(k)); /* the most it can add */
    /* the side ramps climb LANE_DEG over the floor's slope, up to LANE_TOP,
     * and over the exit ramp's rows curve up a little more, 2, 4 and 6
     * degrees: a lip of their own, flatter than the exit ramp's, that
     * throws the ball far enough to steer onto a platform in the middle */
    int length = opening ? SPEED_P.opening_rows : SPEED_P.rows;
    float base = gen.y, lane = 0, kick = 0, rise = GEN.row_len * tanf(LANE_DEG * pi / 180);
    Row *row = NULL;
    for (int i = 0; i < length; ++i) {
        float deg = opening && i < 4 ? 4 : T_SLOPE_DEG, dy = drop_for(deg);
        /* the exit ramp: 5, 10, then 15 degrees up from the floor's slope */
        int up = i - (length - 3);
        if (up >= 0) dy -= drop_for(5.0f * (up + 1));
        row = add_row(dy, gen.cx, gen.w, 0);
        row->tunnel = TUN_RED;
        row->tid = (uint16_t)(k + 1);
        row->ln0 = base + lane + kick - row->y0;
        base += drop_for(deg);
        lane = fminf(lane + rise, LANE_TOP);
        if (up >= 0) kick += GEN.row_len * tanf(2.0f * (up + 1) * pi / 180);
        row->ln1 = base + lane + kick - row->y1;
    }
    /* the ramp throws the ball onto the next platform; so do the side
     * ramps, higher and flatter */
    gen.exit_slope = gen.slope;
    gen.exit_ramp = true;
    gen.has_alt = true;
    gen.alt[0] = (row->y1 + row->ln1 - row->y0 - row->ln0) / GEN.row_len;
    gen.alt[1] = row->ln1;
}

static void new_section(void)
{
    ++gen.section;
    sect_t0[gen.section % SECTS] = -1;
    for (int s = S_EARLY; s <= S_LATE; ++s) gen.pick[s] = (uint8_t)pick_family(s);
}

/* One platform of the family gen.family, the gidx'th of its group. */
static void build_platform(int from_stage)
{
    int f = gen.family;
    bool first = gen.gidx == 0;
    float drop = DROP[from_stage][FAMILY[f].stage] + (f == F_SNAKES && first ? SNAKE_DROP : 0);
    float w = FAMILY[f].w > 0 ? FAMILY[f].w : TUN_W, cx;
    if (first && f == F_SLANTS) cx = gen.tunnel_cx - TUN_W / 2 + w / 2;            /* left edges lined up: a little right */
    else if (first && f == F_STRAIGHTS) {
        /* in line with the tunnel, and dropped as far as it takes for a
         * ball off either side ramp to steer onto it in the air */
        cx = gen.tunnel_cx;
        float side = (RED_OUT + TUN_W / 2) / 2 - (w / 2 - .8f);
        while (gen.has_alt && drop < 8 && air_reach(flight_time(speed_low(), gen.alt[0], drop + gen.alt[1])) * .6f < side) drop += .25f;
    }
    else if (FAMILY[f].offset > 0) cx = gen.cx + random_range(-FAMILY[f].offset, FAMILY[f].offset) - .25f * gen.cx; /* drifting back to the middle */
    else cx = first ? gen.cx : gen.group_cx;
    if (f == F_HORS && first) gen.hor_from = random_unit() < .5f ? 0 : HOR_P.cycle / 2;
    if (f == F_TUNNELS) p_green(drop, cx, gen.exit_ramp && random_unit() < TUNNEL_P.roof_chance);
    else {
        float bank = f == F_SLANTS ? (random_unit() < .5f ? -1 : 1) * SLANT_P.bank_deg * pi / 180 : 0;
        int run = connect(drop, cx, w, bank, RUN_MIN, false, PLAT_DEG);
        switch (f) {
        case F_RNG: p_rng(run); break;
        case F_SLANTS: p_slant(run); break;
        case F_STRAIGHTS: p_straight(run); break;
        case F_TREBLOCKS: p_treblock(run); break;
        case F_SNAKES: p_snake(run); break;
        case F_HORS: p_hor(run); break;
        default: p_vert(run); break;
        }
        finish(FAMILY[f].ramp, PLAT_DEG);
    }
    if (first) gen.group_cx = gen.cx;
}

/* Queue the next platform: each scores a point when the ball reaches it. */
static void run_template(void)
{
    sync_speed();
    int start = pend_count;
    if (!gen.opened) {
        gen.opened = true;
        gen.section = -1;
        new_section();
        gen.family = F_SPEED;
        p_speed(true, 0); /* every run starts in a speed tunnel, scoring nothing */
        gen.stage = S_EARLY;
        gen.last_stage = S_SPEED;
        return;
    }
    if (gen.stage == S_SPEED) {
        new_section(); /* its rows belong to the section it starts */
        gen.family = F_SPEED;
        gen.gidx = 0;
        p_speed(false, DROP[gen.last_stage][S_SPEED]);
        gen.stage = S_EARLY;
        gen.last_stage = S_SPEED;
    } else {
        if (!gen.left) { gen.family = gen.pick[gen.stage]; gen.left = FAMILY[gen.family].group; gen.gidx = 0; }
        build_platform(gen.last_stage);
        gen.last_stage = gen.stage;
        ++gen.gidx;
        if (--gen.left == 0) ++gen.stage;
    }
    /* the point is for reaching the platform itself, past the gap */
    for (int i = start; i < pend_count; ++i) {
        Row *row = &pending[(pend_head + i) % PENDING];
        if (row->kind == ROW_TRACK) { row->mark = true; break; }
    }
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
    float t = sect_time(row), lift = 0;
    *x = cx + h->x;
    if (h->kind == HAZ_HOR) *x += h->amp * (2 * tri(t + h->phase, HOR_P.cycle) - 1);
    if (h->kind == HAZ_VERT && t > h->rate) lift = h->amp * tri(t - h->rate, VERT_P.cycle);
    *base = y + (*x - cx) * tanf(bank) - fabsf(h->w / 2 * tanf(bank)) + lift;
    *z = -(row->index * GEN.row_len + h->z);
}

/* ---- Save ---- */

typedef struct { uint32_t magic, best; } SaveData;
enum { SAVE_MAGIC = 0x534c4e31u };

static unsigned written_best;

static bool read_score(const char *path, SaveData *out, bool *damaged)
{
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    SaveData data;
    bool valid = fread(&data, sizeof(data), 1, file) == 1 && data.magic == SAVE_MAGIC;
    if (damaged) *damaged = !valid && !ferror(file);
    fclose(file);
    if (valid && out) *out = data;
    return valid;
}

static void load(void)
{
    SaveData data;
    if (read_score(save_path, &data, NULL) || read_score("slant.bak", &data, NULL)) {
        written_best = data.best;
        if (best < written_best) best = written_best;
    } else {
        written_best = 0;
    }
}

static void save(void)
{
    SaveData data = {SAVE_MAGIC, best};
    bool damaged = false;
    read_score(save_path, NULL, &damaged);
    if (save_write_record(save_path, "slant.tmp", "slant.bak", &data, sizeof(data), !damaged))
        written_best = best;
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
    for (int i = 0; i < SECTS; ++i) sect_t0[i] = -1;
}

static void begin_run(void)
{
    run_seed = 0x2545f491u ^ (frame * 2654435761u + 99);
    reset_track(run_seed);
    dist = 6; speed = P.v_start; bx = 0; vx = 0; vy = 0;
    grounded = true; in_tunnel = true; tun_region = 1;
    boosts = boost_tid = 0; boost_pool = boost_rate = 0;
    memset(orient, 0, sizeof(orient));
    orient[0] = orient[4] = orient[8] = 1;
    memset(omega, 0, sizeof(omega));
    score = SLANT_START_SCORE;
    ticks = 0;
    scored_row = (int)(dist / GEN.row_len);
    dead = crashed = over = new_best = paused = picking = hit_red = false;
    end_timer = boost_timer = 0;
    hint_timer = 200;
    memset(shards, 0, sizeof(shards));
    fill_ahead();
    Surface s;
    /* the ball drops in from above, under the tunnel's ceiling */
    bool has_floor = surface_at(bx, dist, -1e9f, &s);
    last_ground_y = has_floor ? s.y : 0;
    by = has_floor ? fminf(s.head, s.y + 1.4f) : 1.4f;
    grounded = false;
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
    update_camera();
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

static void record_run(void)
{
    if (score > best && !SLANT_DEV) {
        best = score;
        new_best = true;
    }
    if (!SLANT_DEV && best > written_best) save();
}

static void finish_run(void)
{
    over = true;
    end_timer = 0;
    record_run();
    char text[32];
    snprintf(text, sizeof(text), "Score %u", score);
    if (new_best && score >= 5) celebrate_start("New best!", text, 20);
    else celebrate_lose("You lose!", text, 10); /* the horn is the loss sound */
}

static void crash(void)
{
    dead = crashed = true;
    end_timer = 0;
    audio_play(SFX_BREAK);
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
    if (grounded && surface_at(bx, dist, by, &s) && s.bank)
        return v3(bx - P.radius * sinf(s.bank), by + P.radius * cosf(s.bank), -dist);
    return v3(bx, by + P.radius, -dist);
}

static bool touches_hazard(void)
{
    Vec3 c;
    bool have_centre = false;
    int r0 = (int)floorf((dist - 2) / GEN.row_len), r1 = (int)floorf((dist + 2) / GEN.row_len);
    for (int r = r0; r <= r1; ++r) {
        Row *row = row_at(r);
        if (!row || !row->hazards) continue;
        if (!have_centre) {
            c = ball_centre();
            have_centre = true;
        }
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

/* Speed tunnel number tid, rolled into for the first time: feed in its
 * boost and lift the steady push. Once per tunnel, however long the ball
 * stays on its chevrons. */
static void fire_boost(unsigned tid)
{
    boost_tid = tid;
    boost_pool += boost_dv(boosts);
    boost_rate = boosts ? 6 : 1.5f;
    ++boosts;
    boost_timer = 70;
    audio_play(SFX_BOOST);
}

/* Distance from the ball centre to the mirrored red wall cross-section. */
static bool red_wall_contact(float x, float h, float radius)
{
    const float wall_x[] = {TUN_IN, RED_TOP_IN, RED_OUT, RED_OUT};
    const float wall_y[] = {0, RED_HEIGHT, RED_HEIGHT, 0};
    x = fabsf(x);
    if (x < RED_TOP_IN - radius || x > RED_OUT + radius ||
        h < -radius || h > RED_HEIGHT + radius) return false;
    if (h >= 0 && h <= RED_HEIGHT && x <= RED_OUT &&
        x >= lerp(TUN_IN, RED_TOP_IN, h / RED_HEIGHT)) return true;
    for (int i = 0; i < 4; ++i) {
        int next = (i + 1) % 4;
        float dx = wall_x[next] - wall_x[i], dy = wall_y[next] - wall_y[i];
        float px = x - wall_x[i], py = h - wall_y[i];
        float f = clampf((px * dx + py * dy) / (dx * dx + dy * dy), 0, 1);
        px -= f * dx;
        py -= f * dy;
        if (px * px + py * py <= radius * radius) return true;
    }
    return false;
}

/* A spherical ball can hit the exposed end of a wall before its centre
 * reaches that row. Test the ball's slice at each overlapped cross-section. */
static bool red_tunnel_contact(Vec3 centre)
{
    float z = -centre.z, r = P.radius;
    int first = (int)floorf((z - r) / GEN.row_len);
    int last = (int)floorf((z + r) / GEN.row_len);
    for (int index = first; index <= last; ++index) {
        Row *row = row_at(index);
        if (!row || row->kind != ROW_TRACK || row->tunnel != TUN_RED) continue;
        float f = clampf(z / GEN.row_len - index, 0, 1);
        float dz = z - (index + f) * GEN.row_len;
        float cx, w, y, bank;
        row_shape(row, f, &cx, &w, &y, &bank);
        float slice = sqrtf(fmaxf(r * r - dz * dz, 0));
        if (red_wall_contact(centre.x - cx, centre.y - y, slice)) return true;
    }
    return false;
}

static void green_tunnel_contact(void)
{
    Row *row = row_at((int)floorf(dist / GEN.row_len));
    if (!row || row->kind != ROW_TRACK || row->tunnel != TUN_GREEN) {
        tun_region = 0;
        return;
    }
    float f = dist / GEN.row_len - row->index, cx, w, y, bank;
    row_shape(row, f, &cx, &w, &y, &bank);
    Vec3 c = ball_centre();
    float r = P.radius, dx = c.x - cx, h = c.y - y;
    float len = sqrtf(dx * dx + h * h), in = TUN_IN - r;
    if (!tun_region) {
        if (len > in && fabsf(dx) < GREEN_E && h - r < green_top(dx) - .1f) {
            float side = dx < 0 ? -1 : 1;
            /* into the passage, out to the margin, or up the foot */
            float ix = side * fminf(fabsf(dx) * in / len, TUN_ROOM), iy = fmaxf(h * in / len, r);
            float d_in = hypotf(ix - dx, iy - h), d_out = GREEN_E + .02f - fabsf(dx), d_up = green_top(dx) + r - h;
            if (d_in <= d_out && d_in <= d_up) {
                bx = cx + ix; by = y + iy - r; vx = 0;
                tun_region = 1;
                return;
            }
            if (d_out <= d_up) { bx = cx + side * (GREEN_E + .02f); vx = 0; }
            else by = y + green_top(dx);
            tun_region = 2;
            return;
        }
        tun_region = len < TUN_IN ? 1 : 2;
        return;
    }
    if (tun_region == 1 && len > in) {
        /* the green wall: back in, bouncing off a little */
        float room = sqrtf(fmaxf(in * in - h * h, 0));
        bx = cx + copysignf(fminf(room, TUN_ROOM), dx);
        vx = -vx * .3f;
    }
}

static void physics_step(float steer, float dt)
{
    Surface s;
    bool floor_here = surface_at(bx, dist, by, &s);
    in_tunnel = floor_here && s.tunnel;

    if (in_tunnel && s.arch == TUN_RED && by < s.floor + RED_HEIGHT) {
        Row *row = row_at((int)floorf(dist / GEN.row_len));
        if (row && row->tid != boost_tid) fire_boost(row->tid);
    }

    /* forward: a steady push that grows with each speed tunnel taken,
     * gravity along the slope, and any boost still feeding in */
    float accel = forward_accel(speed, floor_here ? s.slope : 0, grounded && floor_here,
                                base_accel_for(boosts));
    float fed = fminf(boost_pool, boost_rate * dt);
    boost_pool -= fed;
    speed = clampf(speed + accel * dt + fed, picking ? 0 : P.v_start * .6f, P.v_max);

    /* sideways: accelerate while steering, slide to a stop when not */
    /* a low hop just off the track (a bounce, a small crest) still steers */
    float control = grounded || (floor_here && by < s.y + .6f) ? 1 : P.air_control;
    float ax = steer * P.lat_accel * control;
    if (grounded && floor_here && s.bank) ax -= P.gravity * sinf(s.bank) * P.bank_pull;
    vx += ax * dt;
    float damping = grounded ? P.ground_damp : P.air_damp;
    vx -= vx * damping * (1 - fabsf(steer)) * dt;
    vx = clampf(vx, -P.lat_max, P.lat_max);

    bx += vx * dt;
    dist += speed * dt;
    green_tunnel_contact();
    if (red_tunnel_contact(ball_centre())) hit_red = true;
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
        if (!hit_red && red_tunnel_contact(ball_centre())) hit_red = true;
        floor_here = surface_at(bx, dist, by, &s);
        /* inside a tunnel the ceiling stops a bounce; the hollow stays hollow */
        if (floor_here && by > s.head) { by = s.head; vy = fminf(vy, 0); }
        /* land on whatever is under the ball once it comes down to it */
        if (floor_here && by <= s.y && by > s.y - fmaxf(P.land_window, -vy * dt * 3)) {
            if (s.red) hit_red = true; /* onto a red wall */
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

/* A section's clock starts when the ball first reaches one of its rows,
 * by distance: over the top of a tunnel or round it counts too. */
static void reach_section(void)
{
    const Row *row = row_at((int)floorf(dist / GEN.row_len));
    if (row && sect_t0[row->sect % SECTS] < 0) sect_t0[row->sect % SECTS] = (int)ticks;
}

static void update_ball(Input input)
{
    int digital = !!(input.held & PSP_CTRL_RIGHT) - !!(input.held & PSP_CTRL_LEFT);
    float amount = clampf((fabsf(input.analog_x) - .15f) / .85f, 0, 1);
    float steer = input.held & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT) ? digital : copysignf(amount, input.analog_x);
    /* fixed substeps, 120 Hz and more when fast: under 0.4 units each */
    int steps = speed > 72 ? 4 : speed > 48 ? 3 : 2;
    for (int i = 0; i < steps; ++i) {
        physics_step(steer, 1.0f / (60 * steps));
        if (hit_red || touches_hazard()) { hit_red = false; crash(); return; }
    }
    if ((frame & 63) == 0) orthonormalize();

    reach_section();
    /* a point for each new platform reached */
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

static void step_game(Input input)
{
    ++frame;
    if (picking) {
        /* the menu flies the camera down the track */
        ++menu_age;
        dist += 14.0f / 60;
        float cx, y;
        if (track_at(dist, &cx, &y)) { bx += (cx - bx) * .08f; by = y; }
        animate();
        reach_section();
        if (input.pressed & PSP_CTRL_CROSS) begin_run();
        return;
    }
    if (over) {
        ++end_timer;
        animate();
        if (input.pressed & PSP_CTRL_CROSS) begin_run();
        return;
    }
    if (dead) {
        if (input.pressed & PSP_CTRL_CROSS) {
            record_run();
            begin_run();
            return;
        }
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

static void step(Input input)
{
    bool was_crashed = crashed;
    step_game(input);
    if (paused || over || (crashed && was_crashed)) return;
    update_camera();
    if (crashed) shatter(C_TEXT_RED, C_TEXT, 36, 3.4f);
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
            /* hazards and red bricks: a heavy outline on black */
            v = edge < 4 ? 255 : 0;
            texels[TEX_HAZARD][i] = RGB(v, v, v);
            /* tunnel floor: a wide chevron pointing ahead (towards v = 0) */
            int arm = abs(y - (6 + abs(x - 16)));
            v = arm < 3 && y < 24 ? 255 : 0;
            texels[TEX_CHEVRON][i] = RGB(v, v, v);
            /* ball: a thin line along two edges on black; patches that
             * shouldn't carry a line use only the lineless half */
            v = (x < 7 || y < 9) ? 255 : 0;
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

/* a, b on the far edge (v = 0); c, d on the near edge (v = v1); u runs
 * from u0 at a and d to u1 at b and c */
static void quad_u(int tex, Vec3 a, Vec3 b, Vec3 c, Vec3 d, float u0, float u1, float v1, uint32_t color)
{
    use(tex);
    SceneVertex *o = &batch[batch_n];
    o[0] = (SceneVertex){u0, 0, color, a.x, a.y, a.z};
    o[1] = (SceneVertex){u1, 0, color, b.x, b.y, b.z};
    o[2] = (SceneVertex){u1, v1, color, c.x, c.y, c.z};
    o[3] = o[0];
    o[4] = o[2];
    o[5] = (SceneVertex){u0, v1, color, d.x, d.y, d.z};
    batch_n += 6;
}
static void quad(int tex, Vec3 a, Vec3 b, Vec3 c, Vec3 d, float u1, float v1, uint32_t color)
{
    quad_u(tex, a, b, c, d, 0, u1, v1, color);
}

/* The palette: neon green, black and red, nothing else. */
static const uint8_t C_GREEN[3] = {0x39, 0xff, 0x00}, C_RED[3] = {0xff, 0x00, 0x00};
static const uint8_t C_CITY[3] = {0x16, 0x92, 0x19}, C_CITY_FAR[3] = {0x0b, 0x47, 0x17};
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
    draw_box(TEX_HAZARD, x - h->w / 2, x + h->w / 2, base, base + h->h, z + h->d / 2, z - h->d / 2,
             C_HAZARD, C_HAZARD, fog, h->w, h->h);
}

/* Green arch cross-sections, from the right foot over the top to the left: the
 * inside and outside. Each has ARCH_SEGS panels round
 * and the outward normal of each panel. */
enum { ARCH_SEGS = 10 };
typedef struct { float x[ARCH_SEGS + 1], y[ARCH_SEGS + 1], nx[ARCH_SEGS], ny[ARCH_SEGS]; } Profile;
static Profile inner_profile, green_profile;

static void make_profiles(void)
{
    for (int i = 0; i <= ARCH_SEGS; ++i) {
        float c = cosf(pi * i / ARCH_SEGS), sn = sinf(pi * i / ARCH_SEGS);
        inner_profile.x[i] = TUN_IN * c; inner_profile.y[i] = TUN_IN * sn;
        green_profile.x[i] = GREEN_E * c; green_profile.y[i] = green_top(GREEN_E * c);
    }
    Profile *all[] = {&inner_profile, &green_profile};
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < ARCH_SEGS; ++i) {
            Profile *p = all[k];
            float dx = p->x[i + 1] - p->x[i], dy = p->y[i + 1] - p->y[i], l = sqrtf(dx * dx + dy * dy);
            p->nx[i] = dy / l; p->ny[i] = -dx / l;
        }
}

/* One row of an arch: its inside and outside as bands of panels and, on
 * its first row, the front of the arch between them. Whichever side faces
 * away from the camera goes first, so the near one covers it: from inside
 * the passage that is the outside, from anywhere else the inside. */
static void draw_arch(const Row *row, float f0, float fog)
{
    const Profile *outside = &green_profile;
    float cn, wn, yn, bn, cf_, wf, yf, bf;
    row_shape(row, f0, &cn, &wn, &yn, &bn);
    row_shape(row, 1, &cf_, &wf, &yf, &bf);
    float zn = -(row->index + f0) * GEN.row_len, zf = -(row->index + 1) * GEN.row_len, vlen = 1 - f0;
    uint32_t c = shade(C_GREEN, fmaxf(fog, .6f));
    int tex = TEX_GRID; /* the same lines as the track, red or green */
    float u0 = 0;
    float ex = eye.x - cn, ey = eye.y - yn;
    bool under = ey > 0 && ex * ex + ey * ey < TUN_IN * TUN_IN;
    for (int pass = 0; pass < 2; ++pass) {
        bool outer = (pass == 0) == under;
        const Profile *p = outer ? outside : &inner_profile;
        for (int i = 0; i < ARCH_SEGS; ++i) {
            /* a panel turned away from the camera is inside the solid band,
             * always covered: the outside faces out, the inside in. A little
             * slack keeps panels seen edge on. */
            float mx = (p->x[i] + p->x[i + 1]) / 2, my = (p->y[i] + p->y[i + 1]) / 2;
            float facing = (ex - mx) * p->nx[i] + (ey - my) * p->ny[i];
            if (outer ? facing < -.3f : facing > .3f) continue;
            quad_u(tex, v3(cf_ + p->x[i], yf + p->y[i], zf), v3(cf_ + p->x[i + 1], yf + p->y[i + 1], zf),
                   v3(cn + p->x[i + 1], yn + p->y[i + 1], zn), v3(cn + p->x[i], yn + p->y[i], zn), u0, u0 + 1, vlen, c);
        }
    }
    const Row *nearer = row_at(row->index - 1);
    if (f0 == 0 && (!nearer || !nearer->tunnel) && eye.z > zn)
        for (int i = 0; i < ARCH_SEGS; ++i)
            quad(tex, v3(cn + outside->x[i], yn + outside->y[i], zn), v3(cn + outside->x[i + 1], yn + outside->y[i + 1], zn),
                 v3(cn + inner_profile.x[i + 1], yn + inner_profile.y[i + 1], zn), v3(cn + inner_profile.x[i], yn + inner_profile.y[i], zn), 1, 1, c);
}

/* What lies beside an arch on one side (-1 left, 1 right): a green
 * tunnel's flat margin, or a red one's side ramp, a green-gridded wedge
 * that climbs along the arch. */
static void draw_tunnel_side(const Row *row, float f0, int side, float fog)
{
    float cn, wn, yn, bn, cf_, wf, yf, bf;
    row_shape(row, f0, &cn, &wn, &yn, &bn);
    row_shape(row, 1, &cf_, &wf, &yf, &bf);
    float zn = -(row->index + f0) * GEN.row_len, zf = -(row->index + 1) * GEN.row_len, vlen = 1 - f0;
    float thick = 1.2f, lane_n = 0, lane_f = 0, in = GREEN_E;
    if (row->tunnel == TUN_RED) { lane_n = lerp(row->ln0, row->ln1, f0); lane_f = row->ln1; in = RED_OUT; }
    uint32_t g = shade(C_GREEN, fog);
    float xi_n = cn + side * in, xo_n = cn + side * wn / 2, xi_f = cf_ + side * in, xo_f = cf_ + side * wf / 2;
    Vec3 top_in_n = v3(xi_n, yn + lane_n, zn), top_out_n = v3(xo_n, yn + lane_n, zn);
    Vec3 top_in_f = v3(xi_f, yf + lane_f, zf), top_out_f = v3(xo_f, yf + lane_f, zf);
    float cells = fmaxf(1, roundf((wn / 2 - in) / 1.4f));
    quad(TEX_GRID, top_in_f, top_out_f, top_out_n, top_in_n, cells, vlen, g);
    /* the outer face, down to the platform's underside */
    if (side * (eye.x - xo_n) > 0)
        quad(TEX_GRID, top_out_f, top_out_n, v3(xo_n, yn - thick, zn), v3(xo_f, yf - thick, zf), vlen, fmaxf(1, roundf((lane_n + thick) / 2)), shade(C_SIDE, fog));
    /* a side ramp's inner face, down to the floor by the arch */
    if (row->tunnel == TUN_RED && side * (eye.x - xi_n) < 0 && lane_f > .05f)
        quad(TEX_GRID, top_in_n, top_in_f, v3(xi_f, yf, zf), v3(xi_n, yn, zn), vlen, fmaxf(1, roundf(lane_f / 2)), shade(C_SIDE, fog * .8f));
}

/* Draw one red barrier as broad wireframe panels with an exposed top. */
static void draw_speed_wall(const Row *row, float f0, int side, float fog)
{
    float cn, wn, yn, bn, cf_, wf, yf, bf;
    row_shape(row, f0, &cn, &wn, &yn, &bn);
    row_shape(row, 1, &cf_, &wf, &yf, &bf);
    float zn = -(row->index + f0) * GEN.row_len, zf = -(row->index + 1) * GEN.row_len;
    float depth = 1 - f0;
    uint32_t red = shade(C_RED, fmaxf(fog, .7f));
    Vec3 in_near = v3(cn + side * TUN_IN, yn, zn), in_far = v3(cf_ + side * TUN_IN, yf, zf);
    Vec3 top_near = v3(cn + side * RED_TOP_IN, yn + RED_HEIGHT, zn);
    Vec3 top_far = v3(cf_ + side * RED_TOP_IN, yf + RED_HEIGHT, zf);
    Vec3 outer_near = v3(cn + side * RED_OUT, yn + RED_HEIGHT, zn);
    Vec3 outer_far = v3(cf_ + side * RED_OUT, yf + RED_HEIGHT, zf);
    if (side * (eye.x - cn) < RED_OUT)
        quad(TEX_GRID, top_far, in_far, in_near, top_near, 2, depth, red);
    else
        quad(TEX_GRID, outer_far, v3(outer_far.x, yf, zf), v3(outer_near.x, yn, zn), outer_near, 2, depth, red);
    if (eye.y > yn + RED_HEIGHT)
        quad(TEX_GRID, top_far, outer_far, outer_near, top_near, 1, depth, red);
    const Row *before = row_at(row->index - 1);
    if (f0 == 0 && eye.z > zn && (!before || before->tunnel != TUN_RED))
        quad(TEX_GRID, top_near, outer_near, v3(outer_near.x, yn, zn), in_near, 1, 2, red);
}

/* A tunnel row: the floor inside (with chevrons in a red one), what lies
 * either side, and the arch. The side the camera is out beyond goes last,
 * over the arch; the other goes first, under it. */
static void draw_tunnel_row(const Row *row, float f0, float fog)
{
    float cn, wn, yn, bn, cf_, wf, yf, bf;
    row_shape(row, f0, &cn, &wn, &yn, &bn);
    row_shape(row, 1, &cf_, &wf, &yf, &bf);
    float zn = -(row->index + f0) * GEN.row_len, zf = -(row->index + 1) * GEN.row_len, vlen = 1 - f0;
    bool red = row->tunnel == TUN_RED;
    uint32_t g = shade(C_TRACK, fog);
    quad(TEX_GRID, v3(cf_ - TUN_IN, yf, zf), v3(cf_ + TUN_IN, yf, zf), v3(cn + TUN_IN, yn, zn), v3(cn - TUN_IN, yn, zn), 3, vlen, g);
    if (red && (row->index & 1) == 0) {
        /* a broad chevron on every other row, pointing to the exit */
        float half = .75f * TUN_IN;
        quad(TEX_CHEVRON, v3(cf_ - half, yf + .01f, zf), v3(cf_ + half, yf + .01f, zf),
             v3(cn + half, yn + .01f, zn), v3(cn - half, yn + .01f, zn), 1, vlen, shade(C_ARROW, fog));
    }
    float ex = eye.x - cn, out = red ? RED_OUT : GREEN_E;
    int near_side = fabsf(ex) > out ? (ex > 0 ? 1 : -1) : 0;
    for (int side = -1; side <= 1; side += 2)
        if (side != near_side) draw_tunnel_side(row, f0, side, fog);
    if (red) {
        int far_side = ex > 0 ? -1 : 1;
        draw_speed_wall(row, f0, far_side, fog);
        draw_speed_wall(row, f0, -far_side, fog);
    } else draw_arch(row, f0, fog);
    if (near_side) draw_tunnel_side(row, f0, near_side, fog);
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
    if (row->tunnel) { draw_tunnel_row(row, f0, fog); return; }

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
    /* three cells across, two units along: square on a standard platform.
     * Where the row narrows or widens it is a trapezoid, and one textured
     * quad would bend its lines at the diagonal, so each cell column is
     * drawn on its own with its lines on its edges. */
    uint32_t ct = shade(top, fog);
    if (fabsf(wn - wf) < .01f && fabsf(bn - bf) < .001f) quad(TEX_GRID, fl, fr, nr, nl, 3, vlen, ct);
    else
        for (int k = 0; k < 3; ++k) {
            float a = k / 3.0f, b = (k + 1) / 3.0f;
            Vec3 fa = v3(lerp(fl.x, fr.x, a), lerp(fl.y, fr.y, a), zf), fb = v3(lerp(fl.x, fr.x, b), lerp(fl.y, fr.y, b), zf);
            Vec3 na = v3(lerp(nl.x, nr.x, a), lerp(nl.y, nr.y, a), zn), nb = v3(lerp(nl.x, nr.x, b), lerp(nl.y, nr.y, b), zn);
            quad(TEX_GRID, fa, fb, nb, na, 1, vlen, ct);
        }
    for (int i = 0; i < row->hazards; ++i) draw_hazard(row, &row->haz[i], fog);
}

/* The ball's mesh: fine enough for a round outline. Its grid is sparser:
 * every third meridian and parallel, 8 round and 6 from pole to pole. */
enum { LON = 24, LAT = 18, GRID_EVERY = 3 };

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
            /* a patch on a grid line carries it along its edge, so the lines
             * are fixed to the ball and roll with it; other patches map to
             * the texture's lineless half */
            float u0 = j % GRID_EVERY == 0 ? 0 : .5f, v0 = i % GRID_EVERY == 0 && i ? 0 : .5f;
            o[0] = (SceneVertex){u0, v0, color, wa.x, wa.y, wa.z};
            o[1] = (SceneVertex){1, v0, color, wb.x, wb.y, wb.z};
            o[2] = (SceneVertex){1, 1, color, we.x, we.y, we.z};
            o[3] = o[0];
            o[4] = o[2];
            o[5] = (SceneVertex){u0, 1, color, wd.x, wd.y, wd.z};
            batch_n += 6;
        }
}

static float camera_focus_y(void)
{
    return picking ? by : fmaxf(by, last_ground_y - 5);
}

static void set_camera_view(void)
{
    float height = cam_y + camera_above;
    float distance = hypotf(bx - cam_x, camera_behind);
    /* Keep the ball low in the frame. Its angle from the eye stays defined
     * through gaps, unlike the height of a row farther down the track. */
    float ball_pitch = atan2f(camera_focus_y() + P.radius - height, distance);
    float framing = atanf(.52f * tanf(cam_fov * pi / 360.0f));
    float pitch = clampf(ball_pitch + framing, -.68f, .08f);
    float ahead = camera_behind + 12;
    look_at(v3(cam_x, height, camera_behind - dist),
            v3(lerp(cam_x, bx, .5f), height + ahead * tanf(pitch), -dist - 12), cam_fov);
}

static void update_camera(void)
{
    float follow = camera_focus_y();
    cam_y += (follow - cam_y) * (picking ? .2f : grounded ? .35f : .18f);
    cam_x += (bx - cam_x) * .3f;
    float cam_d = dist - camera_behind;
    Surface s;
    float height = cam_y + camera_above, floor_limit = -INFINITY;
    /* Ease down before a tunnel mouth. Its round ceiling is lower near
     * the sides, so use the clearance at the camera's x coordinate. */
    for (int k = 0; k < 6; ++k) {
        if (!surface_at(cam_x, cam_d + k, by, &s)) continue;
        if (k == 0) floor_limit = s.y + (s.tunnel ? .3f : .9f);
        if (!s.tunnel || s.arch != TUN_GREEN) continue;
        float dx = cam_x - s.cx;
        float ceiling = s.floor + sqrtf(TUN_IN * TUN_IN - dx * dx) - .18f;
        height = fminf(height, ceiling + k * .45f);
    }
    /* Keep the constrained height in the follow state so it eases back
     * after the camera leaves a platform or a tunnel. */
    cam_y = fmaxf(height, floor_limit) - camera_above;
    float pace = clampf((speed - P.v_start) / (P.v_max - P.v_start), 0, 1);
    float want_fov = 72 + sqrtf(pace) * 14;
    cam_fov += (want_fov - cam_fov) * .05f;
    set_camera_view();
}

/* No sky, no stars: the city hangs in black. */
static void draw_sky(void) { rect(0, 0, WIDTH, HEIGHT, RGB(0, 0, 0)); }

static void draw_world(void)
{
    if (!textures[0]) { make_textures(); make_profiles(); }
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

#ifndef __3DS__
static void draw_score(int y, unsigned value)
{
    char text[16];
    snprintf(text, sizeof(text), "%u", value);
    int w = label_width(3, text);
    label(WIDTH / 2 - w / 2, y, 3, C_TEXT, text);
}
#endif

/* Developer builds: the generator's state, where the ball is. */
static void draw_dev(void)
{
#if SLANT_DEV
    const Row *row = row_at((int)floorf(dist / GEN.row_len));
    if (!row) return;
    int f = row->fam, t0 = sect_t0[row->sect % SECTS];
    float t = sect_time(row);
    char lines[8][64];
    snprintf(lines[0], 64, "score %u  seed %08x", score, (unsigned)run_seed);
    snprintf(lines[1], 64, "section %u  started %.1fs", row->sect, t0 < 0 ? -1.0f : t0 / 60.0f);
    snprintf(lines[2], 64, "%s %d/%d", FAMILY[f].name, row->gidx + 1, FAMILY[f].group);
    snprintf(lines[3], 64, "speed %.1f  push %.2f", speed, base_accel_for(boosts));
    snprintf(lines[4], 64, "next offset %+.2f", gen.last_dx);
    snprintf(lines[5], 64, "pool %s", score >= POOL_CHANGE ? "50+" : "under 50");
    snprintf(lines[6], 64, "vert %.1f/%.1f/%.1f  hor %.1f", fmodf(fmaxf(0, t - VERT_P.delay[0]), VERT_P.cycle),
             fmodf(fmaxf(0, t - VERT_P.delay[1]), VERT_P.cycle), fmodf(fmaxf(0, t - VERT_P.delay[2]), VERT_P.cycle), fmodf(t, HOR_P.cycle));
    for (int i = 0; i < 7; ++i) label(4, 4 + i * 11, 1, C_TEXT, lines[i]);
#endif
}

#ifdef __3DS__
/* The 3DS's lower screen: the score, large, with the best and the speed-ups. */
static void slant_bottom_panel(int top, int bottom)
{
    char text[24];
    ui_center(BOTTOM_W / 2, top + 10, 1, UI_MUTED, "Score");
    snprintf(text, sizeof(text), "%u", score);
    ui_center(BOTTOM_W / 2, top + 26, 4, score > best && best ? RGB(255, 236, 160) : C_TEXT, text);
    bottom_box(16, top + 76, 136, 44);
    bottom_box(168, top + 76, 136, 44);
    ui_center(84, top + 84, 1, UI_MUTED, "Best");
    snprintf(text, sizeof(text), "%u", score > best ? score : best);
    ui_center(84, top + 98, 2, RGB(236, 200, 112), text);
    ui_center(236, top + 84, 1, UI_MUTED, "Speed-ups");
    snprintf(text, sizeof(text), "%u", boosts);
    ui_center(236, top + 98, 2, C_TEXT, text);
    int steer_top = top + 126;
    if (!dead && !paused && bottom - steer_top >= 22) {
        bottom_box(16, steer_top, BOTTOM_W - 32, bottom - steer_top - 2);
        ui_center(BOTTOM_W / 2, (steer_top + bottom) / 2 - 6, 1, UI_TEXT, "Steer");
        bottom_touch_stick(16, steer_top, BOTTOM_W - 32, bottom - steer_top);
    }
}
#endif

static void draw_hud(void)
{
    for (int i = 0; i < 48; ++i) {
        const Shard *s = &shards[i];
        if (s->life) rect((int)s->x, (int)s->y, 3, 3, s->color);
    }
#ifdef __3DS__
    bottom_screen_panel(slant_bottom_panel);
#else
    draw_score(6, score);
#endif
    draw_dev();
    if ((GUIDE_STAYS || hint_timer > 0) && !paused)
        gameplay_guide(52, (const ControlHint[]){{BUTTON_DPAD_HORIZONTAL, "Steer"}, {BUTTON_START, "Pause"}}, 2);
    if (boost_timer > 0 && (boost_timer / 6) % 2 == 0 && hint_timer < 150)
        ui_center(WIDTH / 2, 54, 2, C_TEXT, "SPEED UP");
}

static void draw_title(int cx, int y)
{
    static const char title[] = "SLANT";
    int width = plain_label_width(3, title), x = cx - width / 2;
    for (int i = 0; title[i]; ++i) {
        char letter[2] = {title[i], 0};
        int drop = menu_age < 16 + i * 3 ? (16 + i * 3 - menu_age) * 5 : 0;
        int wave = (int)(sinf(menu_age * .08f + i * .7f) * 2);
        label_face(UI_FONT_NORMAL, x + 3, y + wave - drop + 3, 3, C_TEXT_RED, letter);
        label_face(UI_FONT_NORMAL, x, y + wave - drop, 3, C_TEXT, letter);
        x += plain_label_width(3, letter);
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

/* ---- Save states ----
 * The track (built rows, queued rows and the generator), the ball and its
 * spin, the score and timers. Left out: the best score (slant.dat keeps
 * it), the camera matrices and the draw batch (rebuilt every frame). */
static const SaveRegion save_regions[] = {
    SAVE_REGION(rows), SAVE_REGION(generated), SAVE_REGION(pending), SAVE_REGION(pend_head),
    SAVE_REGION(pend_count), SAVE_REGION(gen), SAVE_REGION(rng), SAVE_REGION(picking), SAVE_REGION(paused),
    SAVE_REGION(dead), SAVE_REGION(crashed), SAVE_REGION(over), SAVE_REGION(new_best),
    SAVE_REGION(end_timer), SAVE_REGION(boost_timer), SAVE_REGION(hint_timer), SAVE_REGION(menu_age),
    SAVE_REGION(frame), SAVE_REGION(score), SAVE_REGION(run_seed), SAVE_REGION(ticks),
    SAVE_REGION(scored_row), SAVE_REGION(dist), SAVE_REGION(speed), SAVE_REGION(bx), SAVE_REGION(by),
    SAVE_REGION(vx), SAVE_REGION(vy), SAVE_REGION(last_ground_y), SAVE_REGION(grounded),
    SAVE_REGION(in_tunnel), SAVE_REGION(hit_red), SAVE_REGION(boosts), SAVE_REGION(boost_tid),
    SAVE_REGION(boost_pool), SAVE_REGION(boost_rate), SAVE_REGION(tun_region), SAVE_REGION(orient),
    SAVE_REGION(omega), SAVE_REGION(cam_x), SAVE_REGION(cam_y), SAVE_REGION(cam_fov),
    SAVE_REGION(shards), SAVE_REGION(sect_t0),
};

static void save_after_load(void)
{
    batch_n = 0;
    batch_tex = -1;
    set_camera_view();
    audio_music(MUSIC_SLANT);
}

static void save_describe(char *name, char *detail)
{
    snprintf(name, 24, "Slant");
    snprintf(detail, 40, "Score %u  Best %u", score, best > score ? best : score);
}

static const SaveHooks save_hooks = {
    .version = 1, .regions = save_regions, .count = sizeof(save_regions) / sizeof(save_regions[0]),
    .after_load = save_after_load, .describe = save_describe,
};

const Game slant_game = {"slant", "Downhill roller", start, step, draw,
                         pause_menu_open, run_ended, setup_menu_open, &save_hooks};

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
