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
 * NOVA is the baseline; the others trade from it. The spec's relative
 * table was not available here, so these are this build's own numbers:
 * all inside the spec's ranges (run 9-12, sideways 6-8, ground accel 30-45,
 * air 20-35, gravity 20-28). */
const VrCharacter vr_characters[VR_CHARACTER_COUNT] = {
    {"NOVA", "Steady all-rounder", "None",            10.0f, 7.0f, 38, 28, 8.6f, 0.24f, 24, AB_NONE, 0, 0,
     {{150, 236, 170}, {86, 190, 120}, {40, 112, 74}, {255, 214, 96}}},
    {"VECTOR", "Fast, low jumps", "Slipstream: Drag tiles don't slow it", 11.6f, 7.0f, 34, 22, 8.0f, 0.20f, 25, AB_SLIPSTREAM, 60, 1,
     {{140, 200, 255}, {70, 130, 220}, {36, 64, 140}, {255, 120, 90}}},
    {"GEKK", "Sharp grip", "Grip: full traction on Cryo and conveyors", 9.6f, 7.8f, 45, 30, 8.4f, 0.24f, 24, AB_GRIP, 90, 2,
     {{200, 240, 110}, {140, 196, 60}, {78, 118, 30}, {255, 90, 140}}},
    {"POGO", "Springy", "Double jump: Cross again in the air", 9.4f, 6.6f, 34, 26, 9.4f, 0.26f, 25, AB_DOUBLE_JUMP, 140, 3,
     {{255, 180, 220}, {226, 110, 170}, {140, 56, 110}, {120, 240, 255}}},
    {"WISP", "Light and floaty", "Glide: hold Cross while falling", 9.8f, 7.2f, 32, 34, 8.2f, 0.28f, 20, AB_GLIDE, 180, 4,
     {{230, 230, 255}, {176, 180, 236}, {104, 108, 170}, {180, 255, 240}}},
    {"FLUX", "Twitchy", "Dash: Cross in the air bursts sideways", 10.6f, 7.6f, 42, 32, 8.4f, 0.22f, 26, AB_DASH, 240, 1,
     {{255, 220, 120}, {236, 160, 60}, {150, 90, 30}, {120, 120, 255}}},
    {"ECHO", "Second chances", "Rewind: once a run, a fall puts it back", 10.0f, 7.0f, 36, 26, 8.6f, 0.24f, 24, AB_REWIND, 300, 2,
     {{190, 170, 255}, {130, 108, 220}, {70, 56, 140}, {255, 240, 150}}},
    {"PRISM", "Sees in the dark", "Sight: Blackout tiles always show", 10.2f, 7.0f, 38, 28, 8.6f, 0.24f, 24, AB_SIGHT, 360, 0,
     {{255, 255, 255}, {200, 220, 236}, {120, 140, 170}, {255, 110, 200}}},
    {"POLAR", "Cold-blooded", "Insulated: runs faster on Cryo", 9.8f, 6.8f, 40, 26, 8.6f, 0.24f, 25, AB_INSULATED, 420, 3,
     {{220, 246, 255}, {150, 210, 240}, {80, 130, 180}, {90, 200, 255}}},
    {"COMET", "Fastest, longest jumps", "Overdrive: Thrust lasts twice as long", 12.0f, 7.0f, 30, 20, 9.0f, 0.22f, 27, AB_OVERDRIVE, 600, 4,
     {{255, 170, 120}, {236, 100, 70}, {150, 46, 40}, {255, 240, 160}}},
};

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
}

void vr_player_recover(VrPlayer *p)
{
    p->x = p->safe_x; p->y = p->safe_y; p->z = p->safe_z;
    p->gx = p->safe_gx; p->gy = p->safe_gy;
    p->vx = p->vy = 0;
    p->vz *= 0.5f;
    p->out = p->failed = p->jumping = false;
    p->out_time = p->air_time = 0;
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

void vr_player_step(VrPlayer *p, VrInput in)
{
    const VrCharacter *c = &vr_characters[p->character];
    const float dt = VR_DT;
    p->events = 0;
    if (p->failed) return;
    if (in.jump_pressed) p->buffer = 0.1f;
    else p->buffer = fmaxf(0, p->buffer - dt);
    p->shift_time += dt;
    int ability = c->ability;

    /* the frame gravity defines: up, and right */
    float ux = -p->gx, uy = -p->gy, rx = -p->gy, ry = p->gx;
    float vlat = p->vx * rx + p->vy * ry, vup = p->vx * ux + p->vy * uy;
    int kind = p->grounded ? p->support : -1;

    /* sideways: continuous, no lanes */
    float traction = 1;
    if (kind == VT_CRYO && ability != AB_GRIP && ability != AB_INSULATED) traction = 0.14f;
    float target = clampf(in.lateral, -1, 1) * c->lat_max;
    if ((kind == VT_DRIFT_L || kind == VT_DRIFT_R) && ability != AB_GRIP)
        target += kind == VT_DRIFT_R ? 4.0f : -4.0f; /* right is towards higher columns */
    float accel = p->grounded ? c->ground_accel * traction : c->air_accel;
    if (fabsf(vlat) > c->lat_max + 0.5f && !p->grounded) accel *= 0.4f; /* keep a dash's burst a moment */
    approach(&vlat, target, accel * dt);

    /* forward: auto-run towards the character's speed */
    float run = c->run_speed;
    if (kind == VT_THRUST) p->boost = ability == AB_OVERDRIVE ? 1.4f : 0.7f;
    if (p->boost > 0) { run *= 1.4f; p->boost -= dt; }
    if (kind == VT_DRAG && ability != AB_SLIPSTREAM) run *= 0.55f;
    if (kind == VT_CRYO && ability == AB_INSULATED) run *= 1.15f;
    approach(&p->vz, run, (p->vz < run ? 9.0f : 14.0f) * dt);

    /* jumping */
    if (p->grounded) p->air_used = false;
    if (p->buffer > 0 && (p->grounded || p->coyote > 0)) {
        vup = fmaxf(vup, 0) + c->jump_speed;
        p->jumping = true;
        p->hold = 0;
        p->grounded = false;
        p->coyote = p->buffer = 0;
        p->events |= EV_JUMP;
    } else if (in.jump_pressed && !p->grounded && !p->air_used && p->air_time > 0.08f) {
        if (ability == AB_DOUBLE_JUMP) {
            vup = c->jump_speed * 0.85f;
            p->jumping = true;
            p->hold = 0;
            p->air_used = true;
            p->buffer = 0;
            p->events |= EV_ABILITY;
        } else if (ability == AB_DASH) {
            float dir = in.lateral > 0.2f ? 1 : in.lateral < -0.2f ? -1 : 0;
            vlat = dir * 13.0f;
            p->vz += dir ? 1.0f : 4.0f;
            vup = fmaxf(vup, 1.5f);
            p->air_used = true;
            p->buffer = 0;
            p->events |= EV_ABILITY;
        }
    }

    /* variable height: holding keeps some lift while rising; letting go
     * cuts the rise; nothing adds lift once falling */
    float gscale = 1;
    if (p->jumping) {
        if (vup <= 0) p->jumping = false;
        else if (in.jump_held && p->hold < c->hold_time) { gscale = 0.42f; p->hold += dt; }
        else if (!in.jump_held) { if (vup > 3.2f) vup = 3.2f; p->jumping = false; }
    }
    if (ability == AB_GLIDE && !p->grounded && vup < 0 && in.jump_held) {
        gscale = 0.3f;
        if (vup < -2.6f) vup = -2.6f;
    }
    vup -= c->gravity * gscale * dt;
    /* on a slope, climb with it (a hair slower, so the slope keeps contact) */
    if (p->grounded && kind == VT_RAMP) vup = fmaxf(vup, p->vz * VR_RAMP_RISE / VR_ROW_LEN - 0.3f);
    if (vup < -30) vup = -30;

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
        if (!was_grounded && p->air_time > 0.05f) p->events |= EV_LAND;
        if (p->support == VT_RAMP && !was_grounded) p->events |= EV_LAND;
        p->grounded = true;
        p->jumping = false;
        p->air_time = 0;
        p->coyote = 0;
        if (p->support == VT_FRACTURE) {
            int before = vr_row(vr_row_of(p->z))->timer[p->support_col];
            vr_fracture_touch(vr_row_of(p->z), p->support_col);
            if (!before) p->events |= EV_FRACTURE;
        } else if (p->support != VT_RAMP && p->support != VT_FALLING) {
            /* remember solid ground for recovery, if the row ahead holds too */
            if (vr_tile_solid(vr_tile(vr_row_of(p->z) + 1, p->support_col)) &&
                vr_tile(vr_row_of(p->z) + 1, p->support_col) != VT_FRACTURE) {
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
        p->out_time += dt;
        if (p->out_time > 0.6f || depth > 6) p->failed = true;
    }

    /* Flux Shards: over a tile, within reach above it */
    r = vr_row(vr_row_of(p->z));
    if (r && r->shard >= 0 && !r->shard_taken && !p->out) {
        int face;
        float u;
        int col = vr_column_at(r->shape, p->x, p->y, &face, &u);
        float ox, oy, tx, ty;
        vr_face_frame(r->shape, face, &ox, &oy, &tx, &ty);
        float h = vr_shapes[r->shape].apothem - (p->x * ox + p->y * oy);
        if (col == r->shard && h < 2.0f) {
            r->shard_taken = true;
            ++p->shards;
            p->events |= EV_SHARD;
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
