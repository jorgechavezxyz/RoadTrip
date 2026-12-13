/* Voidrun's tunnels and the runner's physics. See voidrun_world.h for the
 * coordinate system. The rules that matter most:
 *  - Holes are no geometry at all: a face only collides where its tile is.
 *  - Gravity turns only when the body touches a real tile of another face
 *    while moving into it (or lands on it from the air). Pressing a button,
 *    walking over a hole or crossing into a new tunnel shape never turns it.
 *  - Forward speed is never touched by a turn; the sideways and up/down
 *    parts of the velocity are re-read in the new frame, minus whatever was
 *    pushing into the new floor.
 *  - The runner is a circle of VR_RADIUS in the cross-section. Tiles have a
 *    little thickness (THICK): a body that has already sunk deeper than that
 *    below a face's plane has missed it, and falls on out of the tunnel. */
#include "voidrun_world.h"
#include "button_names.h"
#include <math.h>
#include <string.h>

static const float pi = 3.14159265f;
#define THICK 0.22f

/* sides, tiles per face, apothem; widths filled in by vr_shapes_init */
VrShape vr_shapes[VR_SHAPE_COUNT] = {
    {4, 5, 6.0f, 0, 0}, {5, 4, 6.0f, 0, 0}, {6, 3, 6.0f, 0, 0}, {8, 3, 6.0f, 0, 0},
    {10, 2, 6.0f, 0, 0}, {12, 2, 6.0f, 0, 0}, {16, 1, 6.0f, 0, 0}, {20, 1, 6.0f, 0, 0},
    {6, 4, 7.5f, 0, 0}, {8, 3, 7.5f, 0, 0}, {4, 4, 5.0f, 0, 0},
};

void vr_shapes_init(void)
{
    for (int i = 0; i < VR_SHAPE_COUNT; ++i) {
        VrShape *s = &vr_shapes[i];
        s->face_width = 2 * s->apothem * tanf(pi / s->sides);
        s->tile_width = s->face_width / s->per_face;
    }
}

/* ---- the map ---- */

static VrRow ring[VR_RING];

void vr_map_memory(VrMemory *map)
{
    map->data = ring;
    map->size = sizeof(ring);
}

VrRow *vr_row(int index)
{
    if (index < 0) return NULL;
    VrRow *r = &ring[index % VR_RING];
    return r->index == index ? r : NULL;
}

/* For the level builder: claim the ring slot for a row and clear it. */
VrRow *vr_row_new(int index)
{
    VrRow *r = &ring[index % VR_RING];
    memset(r, 0, sizeof(*r));
    r->index = index;
    r->shard = -1;
    r->box_col[0] = r->box_col[1] = -1;
    return r;
}

void vr_rows_clear(void)
{
    for (int i = 0; i < VR_RING; ++i) ring[i].index = -1;
}

int vr_row_of(float z) { return (int)floorf(z / VR_ROW_LEN); }
int vr_cols(int shape) { return vr_shapes[shape].sides * vr_shapes[shape].per_face; }

int vr_tile(int row, int col)
{
    VrRow *r = vr_row(row);
    if (!r) return VT_EMPTY;
    int cols = vr_cols(r->shape);
    col = ((col % cols) + cols) % cols;
    return r->kind[col];
}

bool vr_tile_solid(int kind) { return kind != VT_EMPTY && kind != VT_FALLING; }

/* A touched tile collapses after FRACTURE_FRAMES. Its neighbours follow:
 * sideways and behind quickly, ahead slowly, so the collapse chases a
 * runner but never outruns one. */
enum { FRACTURE_FRAMES = 21, CASCADE_FRAMES = 8, CASCADE_AHEAD_FRAMES = 30, FALL_FRAMES = 70 };

void vr_fracture_touch(int row, int col)
{
    VrRow *r = vr_row(row);
    if (!r) return;
    int cols = vr_cols(r->shape);
    col = ((col % cols) + cols) % cols;
    if (r->kind[col] == VT_FRACTURE && !r->timer[col]) r->timer[col] = FRACTURE_FRAMES;
}

static void cascade(int row, int col, int cols)
{
    static const int dr[4] = {0, 0, 1, -1}, dc[4] = {1, -1, 0, 0};
    for (int k = 0; k < 4; ++k) {
        VrRow *n = vr_row(row + dr[k]);
        if (!n || vr_cols(n->shape) != cols) continue;
        int c = ((col + dc[k]) % cols + cols) % cols;
        if (n->kind[c] == VT_FRACTURE && !n->timer[c]) n->timer[c] = dr[k] > 0 ? CASCADE_AHEAD_FRAMES : CASCADE_FRAMES;
    }
}

void vr_tiles_update(void)
{
    for (int i = 0; i < VR_RING; ++i) {
        VrRow *r = &ring[i];
        if (r->index < 0) continue;
        int cols = vr_cols(r->shape);
        for (int c = 0; c < cols; ++c) {
            if (r->kind[c] == VT_FRACTURE && r->timer[c] && --r->timer[c] == 0) {
                r->kind[c] = VT_FALLING;
                r->timer[c] = 1;
                cascade(r->index, c, cols);
            } else if (r->kind[c] == VT_BRIDGE && (!r->timer[c] || --r->timer[c] == 0)) {
                r->kind[c] = VT_EMPTY;
            } else if (r->kind[c] == VT_FALLING && ++r->timer[c] >= FALL_FRAMES) {
                r->kind[c] = VT_EMPTY;
                r->timer[c] = 0;
            }
        }
    }
}

/* ---- geometry ---- */

void vr_face_frame(int shape, int face, float *ox, float *oy, float *tx, float *ty)
{
    float f = face * 2 * pi / vr_shapes[shape].sides;
    float s = sinf(f), c = cosf(f);
    *ox = s; *oy = -c;
    *tx = c; *ty = s;
}

void vr_face_point(int shape, int face, float u, float h, float *x, float *y)
{
    float ox, oy, tx, ty, a = vr_shapes[shape].apothem - h;
    vr_face_frame(shape, face, &ox, &oy, &tx, &ty);
    *x = a * ox + u * tx;
    *y = a * oy + u * ty;
}

static int tile_index(const VrShape *s, int face, float u)
{
    int t = (int)floorf((u + s->face_width * 0.5f) / s->tile_width);
    if (t < 0) t = 0;
    if (t >= s->per_face) t = s->per_face - 1;
    return face * s->per_face + t;
}

int vr_column_at(int shape, float x, float y, int *face_out, float *u_out)
{
    const VrShape *s = &vr_shapes[shape];
    float step = 2 * pi / s->sides, f = atan2f(x, -y);
    int face = (int)floorf(f / step + 0.5f);
    face = ((face % s->sides) + s->sides) % s->sides;
    float ox, oy, tx, ty;
    vr_face_frame(shape, face, &ox, &oy, &tx, &ty);
    float u = x * tx + y * ty;
    if (face_out) *face_out = face;
    if (u_out) *u_out = u;
    return tile_index(s, face, u);
}

float vr_support_height(int kind, float z)
{
    if (kind != VT_RAMP) return 0;
    float frac = z / VR_ROW_LEN - floorf(z / VR_ROW_LEN);
    return VR_RAMP_RISE * frac;
}

/* ---- characters ----
 * Ten runners and five variations of them. Dasher is the baseline; every
 * number below is this game's own. Each one's plain held jump still clears
 * three rows and it still drifts a column sideways in the rows the level
 * builder allows (tests/voidrun_core checks both), so no route needs an
 * ability; the abilities make routes easier, or open other ones.
 *
 *  name, role, ability text,
 *  run, lat, ground acc, air acc, jump, hold, gravity, fall scale, fall cap, tap cut, bridge rows, bridge speed,
 *  traits, cost, look, alternate of, colours (light, body, shade, accent) */
#define C3(a, b, c) {a, b, c}
const VrCharacter vr_characters[VR_CHARACTER_COUNT] = {
    {"Dasher", "Balanced all-rounder", "Builds speed; hold " CROSS_NAME " to fall slower",
     10.0f, 7.4f, 44, 32, 8.6f, 0.24f, 24, 1, 0, 3.2f, 0, 0, TR_BUILDUP | TR_HOLD_SLOWFALL, 0, 0, 0,
     {C3(150, 236, 170), C3(86, 190, 120), C3(40, 112, 74), C3(255, 214, 96)}},
    {"Glider", "Speed and momentum", "Carries its speed into long, low jumps",
     12.0f, 6.3f, 26, 18, 7.8f, 0.18f, 22, 0.9f, 0, 3.2f, 0, 0, TR_CARRY, 60, 1, 0,
     {C3(140, 200, 255), C3(70, 130, 220), C3(36, 64, 140), C3(255, 120, 90)}},
    {"Gecko", "High jumper", "Huge, floaty jumps; no small hops",
     9.2f, 6.8f, 34, 26, 11.0f, 0.30f, 22, 0.8f, 0, 6.0f, 0, 0, 0, 90, 2, 0,
     {C3(200, 240, 110), C3(140, 196, 60), C3(78, 118, 30), C3(255, 90, 140)}},
    {"Rabbit", "Never stops bouncing", "Bounces on landing; hold " CROSS_NAME " to go higher",
     12.0f, 7.6f, 40, 38, 8.2f, 0.26f, 24, 1, 0, 3.2f, 0, 0, TR_BOUNCE, 140, 5, 0,
     {C3(255, 236, 236), C3(236, 196, 206), C3(160, 120, 140), C3(255, 120, 170)}},
    {"Kid", "Light and floaty", "Floats down; light on fragile tiles",
     10.0f, 6.2f, 32, 24, 8.4f, 0.30f, 20, 0.55f, 5.5f, 3.2f, 0, 0, TR_LIGHT | TR_CHAIN, 180, 6, 0,
     {C3(255, 226, 170), C3(236, 176, 110), C3(160, 104, 60), C3(255, 80, 110)}},
    {"Magnet", "Shard collector", "In the air, pulls itself to shards ahead",
     10.0f, 7.0f, 38, 30, 8.6f, 0.24f, 23, 0.85f, 0, 3.2f, 0, 0, TR_MAGNET, 220, 7, 0,
     {C3(220, 220, 236), C3(160, 166, 190), C3(90, 96, 124), C3(240, 70, 70)}},
    {"Echo", "Second chances", "Runs with duplicates; take one over in a fall",
     10.0f, 7.0f, 38, 28, 8.6f, 0.24f, 24, 1, 0, 3.2f, 0, 0, TR_ECHO, 280, 8, 0,
     {C3(190, 170, 255), C3(130, 108, 220), C3(70, 56, 140), C3(120, 255, 240)}},
    {"Architect", "Bridge builder", "Builds energy bridges over gaps",
     10.0f, 7.0f, 38, 28, 8.6f, 0.24f, 24, 1, 0, 3.2f, 4, 1.15f, TR_BRIDGE, 340, 9, 0,
     {C3(150, 230, 255), C3(80, 170, 220), C3(36, 96, 140), C3(255, 200, 60)}},
    {"Pupil", "Gravity bender", CROSS_NAME " in the air flips gravity; hold to float",
     9.2f, 6.8f, 36, 30, 7.8f, 0.24f, 24, 1, 0, 3.2f, 0, 0, TR_GRAVITY, 400, 3, 0,
     {C3(230, 200, 255), C3(170, 130, 230), C3(96, 64, 150), C3(120, 240, 200)}},
    {"Comet", "Midair propulsion", CROSS_NAME " in the air dashes; again to stop",
     9.2f, 6.8f, 36, 28, 8.6f, 0.24f, 24, 1, 0, 3.2f, 0, 0, TR_DASH, 480, 4, 0,
     {C3(255, 170, 120), C3(236, 100, 70), C3(150, 46, 40), C3(255, 240, 160)}},
    {"Snowrunner", "Winter Dasher", "Grips ice and builds speed",
     10.2f, 7.4f, 46, 32, 8.6f, 0.24f, 24, 1, 0, 3.2f, 0, 0, TR_BUILDUP | TR_HOLD_SLOWFALL | TR_ICE_GRIP, 520, 13, 1,
     {C3(236, 246, 255), C3(176, 214, 240), C3(96, 140, 180), C3(220, 60, 80)}},
    {"Pumpkin", "Pumpkin Dasher", "High, floaty jumps with Dasher's control",
     9.6f, 7.4f, 44, 32, 10.0f, 0.28f, 23, 0.85f, 0, 3.6f, 0, 0, TR_HOLD_SLOWFALL, 560, 10, 1,
     {C3(255, 190, 90), C3(240, 140, 40), C3(160, 80, 20), C3(90, 170, 60)}},
    {"Frostblade", "Ice Glider", "Races on ice; long, low jumps",
     12.0f, 6.4f, 28, 20, 7.8f, 0.18f, 22, 0.9f, 0, 3.2f, 0, 0, TR_CARRY | TR_ICE_GRIP | TR_ICE_SPEED, 620, 1, 2,
     {C3(230, 250, 255), C3(160, 220, 245), C3(80, 150, 200), C3(120, 230, 255)}},
    {"Phantom", "Ghostly Kid", "Floats; never breaks fragile tiles",
     10.0f, 7.2f, 40, 32, 8.4f, 0.26f, 21, 0.7f, 7.0f, 3.2f, 0, 0, TR_LIGHT | TR_LIGHT_JUMP, 680, 11, 5,
     {C3(240, 244, 255), C3(200, 210, 236), C3(130, 140, 180), C3(130, 255, 220)}},
    {"Corsair", "Pirate Architect", "Fast pirate bridges over short gaps",
     10.0f, 7.0f, 38, 28, 8.6f, 0.24f, 24, 1, 0, 3.2f, 3, 1.35f, TR_BRIDGE, 750, 12, 8,
     {C3(255, 214, 170), C3(220, 160, 110), C3(140, 90, 56), C3(60, 50, 70)}},
};
#undef C3

/* ---- the runner ---- */

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static void approach(float *v, float target, float step)
{
    if (*v < target) *v = *v + step > target ? target : *v + step;
    else *v = *v - step < target ? target : *v - step;
}

void vr_player_spawn(VrPlayer *p, int character, float z)
{
    memset(p, 0, sizeof(*p));
    p->character = (uint8_t)character;
    p->z = z;
    VrRow *r = vr_row(vr_row_of(z));
    p->shape = r ? r->shape : 0;
    p->gx = 0; p->gy = -1;
    p->face = 0;
    /* in the middle of a tile of the floor, standing on it */
    const VrShape *s = &vr_shapes[p->shape];
    float u = s->per_face & 1 ? 0 : s->tile_width * 0.5f;
    vr_face_point(p->shape, 0, u, VR_RADIUS, &p->x, &p->y);
    p->grounded = true;
    p->support = VT_SOLID;
    p->support_col = tile_index(s, 0, u);
    p->safe_z = z; p->safe_x = p->x; p->safe_y = p->y; p->safe_gx = 0; p->safe_gy = -1;
    p->energy = 1;
    p->pull_row = -1;
}

void vr_player_spring(VrPlayer *p, float speed)
{
    float vup = -(p->vx * p->gx + p->vy * p->gy);
    if (vup < speed) {
        p->vx += -p->gx * (speed - vup);
        p->vy += -p->gy * (speed - vup);
    }
    p->grounded = false;
    p->jumping = false;
    p->air_used = false;
    p->float_time = 0;
    p->events |= EV_BOUNCE;
}

void vr_player_recover(VrPlayer *p)
{
    p->x = p->safe_x; p->y = p->safe_y; p->z = p->safe_z;
    p->gx = p->safe_gx; p->gy = p->safe_gy;
    p->vx = p->vy = 0;
    p->vz *= 0.5f;
    p->out = p->failed = p->jumping = p->dashing = false;
    p->out_time = p->air_time = 0;
    p->carry = p->momentum = 0;
    p->pull_row = -1;
    p->grounded = false;
    VrRow *r = vr_row(vr_row_of(p->z));
    if (r) p->shape = r->shape;
    p->face = -1;
    const VrShape *s = &vr_shapes[p->shape];
    for (int i = 0; i < s->sides; ++i) {
        float ox, oy, tx, ty;
        vr_face_frame(p->shape, i, &ox, &oy, &tx, &ty);
        if (fabsf(ox - p->gx) < 1e-3f && fabsf(oy - p->gy) < 1e-3f) p->face = i;
    }
}

/* Collide the body with every face of the tunnel at z. Returns whether it
 * ended up standing on the face gravity points into. */
static bool collide(VrPlayer *p, float px, float py, float pz, bool transition)
{
    int row = vr_row_of(p->z);
    VrRow *r = vr_row(row);
    if (!r) return false;
    const VrShape *s = &vr_shapes[r->shape];
    /* the velocity as it arrived, before any face takes its share: a wall
     * is only "hit" by what was really moving into it */
    float vx0 = p->vx, vy0 = p->vy;
    int shift_to = -1, shift_kind = 0, shift_col = 0;
    float shift_speed = 0.05f;
    bool standing = false;
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < s->sides; ++i) {
            float ox, oy, tx, ty;
            vr_face_frame(r->shape, i, &ox, &oy, &tx, &ty);
            float h = s->apothem - (p->x * ox + p->y * oy);
            if (h >= VR_RADIUS + VR_RAMP_RISE) continue;
            float u = p->x * tx + p->y * ty;
            if (fabsf(u) > s->face_width * 0.5f) continue; /* past this face's edges */
            int col = tile_index(s, i, u), kind = r->kind[col];
            if (!vr_tile_solid(kind)) continue;            /* a hole: nothing there */
            float he = h - vr_support_height(kind, p->z);
            if (he >= VR_RADIUS) continue;
            float hprev = s->apothem - (px * ox + py * oy) - vr_support_height(kind, pz);
            if (hprev < VR_RADIUS - THICK && !(transition && pass == 0 && !p->out)) continue;
            /* push the body back out of the face */
            float push = VR_RADIUS - he;
            p->x -= ox * push;
            p->y -= oy * push;
            float vout = p->vx * ox + p->vy * oy;
            if (vout > 0) { p->vx -= ox * vout; p->vy -= oy * vout; }
            bool is_floor = fabsf(p->gx - ox) < 1e-3f && fabsf(p->gy - oy) < 1e-3f;
            if (is_floor) {
                standing = true;
                p->face = i;
                p->support = kind;
                p->support_col = col;
            } else {
                float hit = vx0 * ox + vy0 * oy;
                if (p->face < 0 || transition) hit += 100; /* no floor yet: take this one */
                if (hit > shift_speed) { shift_speed = hit; shift_to = i; shift_kind = kind; shift_col = col; }
            }
        }
    }
    if (shift_to >= 0) {
        /* Surface Shift: the face hit hardest becomes the floor */
        float ox, oy, tx, ty;
        vr_face_frame(r->shape, shift_to, &ox, &oy, &tx, &ty);
        p->gx = ox; p->gy = oy;
        p->face = shift_to;
        p->events |= EV_SHIFT;
        p->shift_time = 0;
        ++p->shifts;
        standing = true;
        p->support = shift_kind;
        p->support_col = shift_col;
    }
    return standing;
}

/* A Cargo Prism's footprint on its face, in face-local units. */
void vr_box_bounds(const VrRow *r, int b, int *face, float *u0, float *u1, float *z0, float *z1, float *top)
{
    const VrShape *s = &vr_shapes[r->shape];
    int col = r->box_col[b], t = col % s->per_face;
    *face = col / s->per_face;
    *u0 = -s->face_width * 0.5f + t * s->tile_width + 0.08f;
    *u1 = *u0 + s->tile_width - 0.16f;
    *z0 = r->index * VR_ROW_LEN + 0.3f;
    *z1 = (r->index + 1) * VR_ROW_LEN - 0.3f;
    *top = r->box_h[b] * 0.1f;
}

/* Cargo Prisms: land on the top (it is a surface like any face), bump the
 * front, slide along the sides. */
static bool collide_boxes(VrPlayer *p, float px, float py, float pz)
{
    bool standing = false;
    int row = vr_row_of(p->z);
    for (int rr = row - 1; rr <= row + 1; ++rr) {
        VrRow *r = vr_row(rr);
        if (!r || r->shape != p->shape) continue;
        const VrShape *s = &vr_shapes[r->shape];
        for (int b = 0; b < 2; ++b) {
            if (r->box_col[b] < 0) continue;
            int face;
            float u0, u1, z0, z1, top, ox, oy, tx, ty;
            vr_box_bounds(r, b, &face, &u0, &u1, &z0, &z1, &top);
            vr_face_frame(r->shape, face, &ox, &oy, &tx, &ty);
            float u = p->x * tx + p->y * ty, h = s->apothem - (p->x * ox + p->y * oy);
            if (u < u0 - VR_RADIUS || u > u1 + VR_RADIUS || h >= top + VR_RADIUS || h < -VR_RADIUS ||
                p->z < z0 - VR_RADIUS || p->z > z1 + VR_RADIUS) continue;
            float pu = px * tx + py * ty, ph = s->apothem - (px * ox + py * oy);
            if (ph >= top + VR_RADIUS - THICK) {
                float push = top + VR_RADIUS - h;
                p->x -= ox * push; p->y -= oy * push;
                float vout = p->vx * ox + p->vy * oy;
                bool impact = vout > 0.05f;
                if (vout > 0) { p->vx -= ox * vout; p->vy -= oy * vout; }
                bool is_floor = fabsf(p->gx - ox) < 1e-3f && fabsf(p->gy - oy) < 1e-3f;
                if (!is_floor && impact) {
                    p->gx = ox; p->gy = oy; p->face = face;
                    p->events |= EV_SHIFT; p->shift_time = 0; ++p->shifts;
                    is_floor = true;
                }
                if (is_floor) { standing = true; p->face = face; p->support = VT_SOLID; p->support_col = r->box_col[b]; }
            } else if (pz <= z0 - VR_RADIUS + 0.05f) {
                p->z = z0 - VR_RADIUS - 0.001f;
                if (p->vz > 2) p->events |= EV_BUMP;
                if (p->vz > 0) p->vz = -1.5f;
            } else if (pz >= z1 + VR_RADIUS - 0.05f) {
                p->z = z1 + VR_RADIUS + 0.001f;
            } else {
                bool left = pu < (u0 + u1) * 0.5f;
                float want = left ? u0 - VR_RADIUS : u1 + VR_RADIUS, shift = want - u;
                p->x += tx * shift; p->y += ty * shift;
                float vt = p->vx * tx + p->vy * ty;
                if ((left && vt > 0) || (!left && vt < 0)) { p->vx -= tx * vt; p->vy -= ty * vt; }
            }
        }
    }
    return standing;
}

static bool outside(const VrPlayer *p, float *depth)
{
    VrRow *r = vr_row(vr_row_of(p->z));
    if (!r) { *depth = 99; return true; }
    const VrShape *s = &vr_shapes[r->shape];
    float worst = -99;
    for (int i = 0; i < s->sides; ++i) {
        float ox, oy, tx, ty;
        vr_face_frame(r->shape, i, &ox, &oy, &tx, &ty);
        float beyond = p->x * ox + p->y * oy - s->apothem;
        if (beyond > worst) worst = beyond;
    }
    *depth = worst;
    return worst > 0.3f;
}

/* TR_BRIDGE: on solid ground (or just off it), facing a hole in its own
 * column with a tile again within reach, the runner lays a bridge over the
 * gap. It costs energy per tile, which comes back while running on solid
 * ground; a gap longer than the runner's reach, or with no tile beyond it,
 * gets no bridge. */
enum { BRIDGE_FRAMES = 150 };
static void build_bridges(VrPlayer *p, const VrCharacter *c)
{
    bool short_range = c->bridge_rows <= 3;
    float cost = short_range ? 0.13f : 0.2f;
    if (p->grounded && p->support != VT_BRIDGE)
        p->energy = fminf(1, p->energy + (short_range ? 0.45f : 0.3f) * VR_DT);
    if (!p->grounded && p->air_time > 0.25f) return;
    int row = vr_row_of(p->z);
    VrRow *here = vr_row(row);
    if (!here || p->out) return;
    int col = vr_column_at(here->shape, p->x, p->y, NULL, NULL);
    if (vr_tile(row + 1, col) != VT_EMPTY) return;
    int reach = (int)c->bridge_rows, land = 0;
    for (int k = 2; k <= reach + 1; ++k) {
        VrRow *r = vr_row(row + k);
        if (!r || r->shape != here->shape) return;
        if (vr_tile_solid(r->kind[col])) { land = k; break; }
        if (r->kind[col] != VT_EMPTY) return;
    }
    if (!land || p->energy < cost * (land - 1)) return;
    p->energy -= cost * (land - 1);
    for (int k = 1; k < land; ++k) {
        VrRow *r = vr_row(row + k);
        r->kind[col] = VT_BRIDGE;
        r->timer[col] = BRIDGE_FRAMES;
    }
    p->events |= EV_BRIDGE;
}

/* TR_MAGNET: the nearest Flux Shard a little ahead, as a point in the
 * cross-section, if there is one in reach. */
static bool magnet_target(VrPlayer *p, float *tx, float *ty, float *tz)
{
    int row = vr_row_of(p->z);
    for (int k = 0; k <= 3; ++k) {
        VrRow *r = vr_row(row + k);
        if (!r || r->shape != p->shape || r->shard < 0 || r->shard_taken) continue;
        const VrShape *s = &vr_shapes[r->shape];
        int face = r->shard / s->per_face, t = r->shard % s->per_face;
        float u = -s->face_width * 0.5f + (t + 0.5f) * s->tile_width;
        vr_face_point(r->shape, face, u, 0.8f, tx, ty);
        *tz = (r->index + 0.5f) * VR_ROW_LEN;
        float dx = *tx - p->x, dy = *ty - p->y;
        if (dx * dx + dy * dy > 7.0f * 7.0f) continue;
        p->pull_row = r->index;
        return true;
    }
    p->pull_row = -1;
    return false;
}

void vr_player_step(VrPlayer *p, VrInput in)
{
    const VrCharacter *c = &vr_characters[p->character];
    const float dt = VR_DT;
    unsigned tr = c->traits;
    p->events = 0;
    if (p->failed) return;
    if (in.jump_pressed) p->buffer = 0.1f;
    else p->buffer = fmaxf(0, p->buffer - dt);
    p->shift_time += dt;
    p->since_land += dt;

    /* the frame gravity defines: up, and right */
    float ux = -p->gx, uy = -p->gy, rx = -p->gy, ry = p->gx;
    float vlat = p->vx * rx + p->vy * ry, vup = p->vx * ux + p->vy * uy;
    int kind = p->grounded ? p->support : -1;

    if ((tr & TR_BRIDGE) && !p->ghost) build_bridges(p, c);

    /* sideways: continuous, no lanes */
    float traction = 1;
    if (kind == VT_CRYO && !(tr & TR_ICE_GRIP)) traction = 0.14f;
    float target = clampf(in.lateral, -1, 1) * c->lat_max;
    if (kind == VT_DRIFT_L || kind == VT_DRIFT_R)
        target += kind == VT_DRIFT_R ? 4.0f : -4.0f; /* right is towards higher columns */
    float accel = p->grounded ? c->ground_accel * traction : c->air_accel;
    /* Releasing the stick in the air leaves some sideways momentum. */
    if (!p->grounded && fabsf(in.lateral) < .05f) accel *= .55f;
    approach(&vlat, target, accel * dt);

    /* forward: auto-run towards the character's speed */
    float run = c->run_speed;
    if (tr & TR_BUILDUP) {
        if (p->grounded && kind != VT_DRAG) p->momentum = fminf(1, p->momentum + dt / 3.0f);
        if (kind == VT_DRAG) p->momentum = fmaxf(0, p->momentum - dt);
        run *= 0.86f + 0.18f * p->momentum;
    }
    if (kind == VT_THRUST) p->boost = 0.7f;
    if (p->boost > 0) { run *= 1.4f; p->boost -= dt; }
    if (kind == VT_DRAG) run *= 0.55f;
    if (kind == VT_CRYO && (tr & TR_ICE_SPEED)) run *= 1.2f;
    if (kind == VT_BRIDGE && c->bridge_speed > 0) run *= c->bridge_speed;
    if (!p->grounded) run += p->carry;
    if (p->dashing) run = 2 * c->run_speed;
    approach(&p->vz, run, (p->dashing ? 40.0f : p->vz < run ? 9.0f : 14.0f) * dt);

    /* jumping */
    if (p->grounded) { p->air_used = false; p->float_time = 0; p->carry = 0; }
    int row_here = vr_row_of(p->z);
    if (p->buffer > 0 && (p->grounded || p->coyote > 0)) {
        float js = c->jump_speed;
        if (tr & TR_CHAIN) {
            /* jump again soon after landing and the chain grows */
            p->chain = p->since_land < 0.3f && p->chain < 3 ? p->chain + 1 : p->since_land < 0.3f ? p->chain : 0;
            js *= 1 + 0.08f * p->chain;
        }
        if (tr & TR_CARRY) p->carry = 0.18f * c->run_speed;
        /* a light runner still cracks a Fracture tile by pushing off it */
        if (kind == VT_FRACTURE && (tr & TR_LIGHT) && !(tr & TR_LIGHT_JUMP) && !p->ghost) {
            vr_fracture_touch(row_here, p->support_col);
            p->events |= EV_FRACTURE;
        }
        vup = fmaxf(vup, 0) + js;
        p->jumping = true;
        p->hold = 0;
        p->grounded = false;
        p->coyote = p->buffer = 0;
        p->events |= EV_JUMP;
    } else if ((tr & TR_BOUNCE) && p->grounded && kind != VT_RAMP) {
        /* Rabbit can't stay down: every landing is a bounce, higher with Cross held */
        vup = fmaxf(vup, 0) + (in.jump_held ? c->jump_speed : c->jump_speed * 0.6f);
        p->jumping = in.jump_held;
        p->hold = 0;
        p->grounded = false;
        p->coyote = 0;
        p->events |= EV_BOUNCE;
    } else if (in.jump_pressed && !p->grounded && p->air_time > 0.08f) {
        if ((tr & TR_GRAVITY) && !p->air_used) {
            /* flip gravity: fall the other way, to whatever lies across the tunnel */
            float wx = rx * vlat + ux * vup, wy = ry * vlat + uy * vup;
            p->gx = -p->gx; p->gy = -p->gy;
            p->face = -1;
            ux = -p->gx; uy = -p->gy; rx = -p->gy; ry = p->gx;
            vlat = wx * rx + wy * ry;
            vup = fminf(wx * ux + wy * uy, 0) - 2.0f;
            p->jumping = false;
            p->air_used = true;
            p->buffer = 0;
            p->shift_time = 0;
            p->events |= EV_ABILITY;
        } else if ((tr & TR_DASH) && p->dashing) {
            p->dashing = false; /* cut it short */
            p->vz = fminf(p->vz, c->run_speed * 1.1f);
            p->buffer = 0;
            p->events |= EV_ABILITY;
        } else if ((tr & TR_DASH) && !p->air_used) {
            p->dashing = true;
            p->dash_time = 0;
            p->air_used = true;
            vup = fmaxf(vup, 0.5f);
            p->buffer = 0;
            p->events |= EV_ABILITY;
        }
    }

    /* variable height: holding keeps some lift while rising; letting go
     * cuts the rise; nothing adds lift once falling */
    float gscale = 1, cap = c->fall_cap > 0 ? c->fall_cap : 30;
    if (p->jumping) {
        if (vup <= 0) p->jumping = false;
        else if (in.jump_held && p->hold < c->hold_time) { gscale = 0.42f; p->hold += dt; }
        else if (!in.jump_held) { if (vup > c->tap_cut) vup = c->tap_cut; p->jumping = false; }
    }
    if (!p->grounded && vup < 0) {
        /* Keep the initial jump responsive, then ease into the descent.
         * Each runner's fall trait still applies on top of this. */
        /* Rabbit's bounce cadence is tuned to line up with ramps. */
        gscale *= c->fall_scale * ((tr & TR_BOUNCE) ? 1.0f : VR_DESCENT_GRAVITY);
        if ((tr & TR_HOLD_SLOWFALL) && in.jump_held) { gscale *= 0.6f; cap = fminf(cap, 9.0f); }
    }
    if ((tr & TR_GRAVITY) && !p->grounded && !p->jumping && !p->air_used && in.jump_held &&
        vup < 1.0f && p->float_time < 1.0f) {
        /* floating at the top of a jump: gravity off for up to a second */
        gscale = 0;
        vup *= 0.9f;
        p->float_time += dt;
    }
    if (p->dashing) {
        p->dash_time += dt;
        gscale *= 0.25f;
        if (vup < -2) vup = -2;
        if (p->dash_time > 0.7f || p->grounded) p->dashing = false;
    }
    float mx, my, mz;
    if ((tr & TR_MAGNET) && !p->grounded && !p->ghost && !p->out && magnet_target(p, &mx, &my, &mz)) {
        /* pulled across the tunnel towards the shard, and held up while it pulls */
        float dx = mx - p->x, dy = my - p->y, d = sqrtf(dx * dx + dy * dy) + 1e-3f;
        float pull = 34 * dt / d;
        vlat += (dx * rx + dy * ry) * pull;
        vup += (dx * ux + dy * uy) * pull;
        gscale *= 0.2f;
        (void)mz;
    } else if (!(tr & TR_MAGNET) || p->grounded) {
        p->pull_row = -1;
    }
    vup -= c->gravity * gscale * dt;
    /* on a slope, climb with it (a hair slower, so the slope keeps contact) */
    if (p->grounded && kind == VT_RAMP) vup = fmaxf(vup, p->vz * VR_RAMP_RISE / VR_ROW_LEN - 0.3f);
    if (vup < -cap) vup = -cap;

    p->vx = rx * vlat + ux * vup;
    p->vy = ry * vlat + uy * vup;

    float px = p->x, py = p->y, pz = p->z;
    bool was_grounded = p->grounded;
    p->x += p->vx * dt;
    p->y += p->vy * dt;
    p->z += p->vz * dt;

    VrRow *r = vr_row(vr_row_of(p->z));
    bool transition = r && r->shape != p->shape;
    if (r) p->shape = r->shape;
    if (transition) {
        /* the faces moved: find which one gravity points into now, if any */
        p->face = -1;
        const VrShape *s = &vr_shapes[p->shape];
        for (int i = 0; i < s->sides; ++i) {
            float ox, oy, tx, ty;
            vr_face_frame(p->shape, i, &ox, &oy, &tx, &ty);
            if (fabsf(ox - p->gx) < 1e-3f && fabsf(oy - p->gy) < 1e-3f) p->face = i;
        }
    }
    p->support = -1;
    bool standing = !p->out && collide(p, px, py, pz, transition);
    if (!p->out && collide_boxes(p, px, py, pz)) standing = true;

    if (standing) {
        if (!was_grounded && p->air_time > 0.05f) { p->events |= EV_LAND; p->since_land = 0; }
        if (p->support == VT_RAMP && !was_grounded) p->events |= EV_LAND;
        p->grounded = true;
        p->jumping = false;
        p->dashing = false;
        p->air_time = 0;
        p->coyote = 0;
        if (p->support == VT_FRACTURE) {
            if (!p->ghost && !(tr & TR_LIGHT)) {
                int before = vr_row(vr_row_of(p->z))->timer[p->support_col];
                vr_fracture_touch(vr_row_of(p->z), p->support_col);
                if (!before) p->events |= EV_FRACTURE;
            }
        } else if (p->support != VT_RAMP && p->support != VT_FALLING && p->support != VT_BRIDGE) {
            /* remember solid ground for recovery, if the row ahead holds too */
            int ahead = vr_tile(vr_row_of(p->z) + 1, p->support_col);
            if (vr_tile_solid(ahead) && ahead != VT_FRACTURE && ahead != VT_BRIDGE) {
                p->safe_z = p->z; p->safe_x = p->x; p->safe_y = p->y;
                p->safe_gx = p->gx; p->safe_gy = p->gy;
            }
        }
    } else {
        if (was_grounded) {
            p->coyote = 0.08f;
            /* ran off the top of a ramp: that's a launch */
            if (kind == VT_RAMP) p->events |= EV_LAUNCH;
        } else {
            p->coyote = fmaxf(0, p->coyote - dt);
        }
        p->grounded = false;
        p->air_time += dt;
    }

    float depth;
    bool now_out = outside(p, &depth);
    if (now_out && !p->out) p->events |= EV_FALL_OUT;
    if (now_out) {
        p->out = true;
        p->grounded = false;
        p->dashing = false;
        p->out_time += dt;
        if (p->out_time > 0.6f || depth > 6) p->failed = true;
    }

    /* Flux Shards: over a tile, within reach above it (Magnet reaches further) */
    r = vr_row(vr_row_of(p->z));
    if (r && r->shard >= 0 && !r->shard_taken && !p->out && !p->ghost) {
        int face;
        float u;
        int col = vr_column_at(r->shape, p->x, p->y, &face, &u);
        float ox, oy, tx, ty;
        vr_face_frame(r->shape, face, &ox, &oy, &tx, &ty);
        float h = vr_shapes[r->shape].apothem - (p->x * ox + p->y * oy);
        int cols = vr_cols(r->shape), off = ((col - r->shard) % cols + cols) % cols;
        bool magnet = tr & TR_MAGNET;
        if ((col == r->shard || (magnet && (off == 1 || off == cols - 1))) && h < (magnet ? 3.0f : 2.0f)) {
            r->shard_taken = true;
            ++p->shards;
            p->events |= EV_SHARD;
            /* Magnet springs off each shard it grabs in the air, to chain the next */
            if (magnet && !p->grounded) {
                float up = -(p->vx * p->gx + p->vy * p->gy);
                if (up < 4.0f) { p->vx -= p->gx * (4.0f - up); p->vy -= p->gy * (4.0f - up); }
            }
        }
    }
}

bool vr_shadow(const VrPlayer *p, int *face_out, float *u_out, float *h_out, float *distance)
{
    if (p->out) return false;
    VrRow *r = vr_row(vr_row_of(p->z));
    if (!r) return false;
    const VrShape *s = &vr_shapes[r->shape];
    float best = 1e9f;
    int face = -1;
    for (int i = 0; i < s->sides; ++i) {
        float ox, oy, tx, ty;
        vr_face_frame(r->shape, i, &ox, &oy, &tx, &ty);
        float along = p->gx * ox + p->gy * oy;
        if (along <= 1e-4f) continue;
        float t = (s->apothem - (p->x * ox + p->y * oy)) / along;
        if (t >= -VR_RADIUS && t < best) { best = t; face = i; }
    }
    if (face < 0) return false;
    float hx = p->x + p->gx * best, hy = p->y + p->gy * best;
    float ox, oy, tx, ty;
    vr_face_frame(r->shape, face, &ox, &oy, &tx, &ty);
    float u = hx * tx + hy * ty;
    if (fabsf(u) > s->face_width * 0.5f) return false;
    int kind = r->kind[tile_index(s, face, u)];
    if (!vr_tile_solid(kind)) return false; /* over a hole: no shadow */
    float lift = vr_support_height(kind, p->z);
    for (int b = 0; b < 2; ++b) {
        if (r->box_col[b] < 0) continue;
        int bf;
        float u0, u1, z0, z1, top;
        vr_box_bounds(r, b, &bf, &u0, &u1, &z0, &z1, &top);
        if (bf == face && u >= u0 && u <= u1 && p->z >= z0 && p->z <= z1 && best - VR_RADIUS > top - 0.05f) {
            lift = top;
            best -= top;
        }
    }
    if (face_out) *face_out = face;
    if (u_out) *u_out = u;
    if (h_out) *h_out = lift;
    if (distance) *distance = best - VR_RADIUS;
    return true;
}
