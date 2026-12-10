/* Voidrun's level builder: a library of named obstacle patterns, a table of
 * designed segments built from them, Beyond the Rim (endless) stitching
 * segments together by distance band, and the Starway Expedition campaign.
 *
 * Every pattern keeps a route open. The builder tracks `path`, the column
 * the guaranteed route has reached; each pattern starts from it, leaves at
 * most two empty rows in a row on the route (a full jump clears three rows
 * of 2.5), moves the route at most one column per row while running and one
 * per jump, and ends with `path` on solid ground. tests/voidrun_core checks
 * this against the physics on thousands of segments. */
#include "voidrun_world.h"
#include <math.h>
#include <string.h>

VrRow *vr_row_new(int index);
void vr_rows_clear(void);

const char *const vr_pattern_names[PAT_COUNT] = {
    "Runway", "Single opening", "Staggered", "Broken floor", "Narrow bridge", "Floating islands",
    "Checker", "Staircase", "Spiral", "Fragmented rings", "Wall transfer", "Ceiling transfer",
    "Collapse field", "Frozen bridge", "Conveyor chain", "Cargo route", "Darkness route", "Launch slope",
};

#define S(p, t, r, a, b) {PAT_##p, TIER_##t, r, a, b}
const VrSegment vr_segments[] = {
    /* 0-3: recovery and runways */
    S(RUNWAY, EASY, 6, 0, 0), S(RUNWAY, EASY, 8, 1, 0), S(RUNWAY, EASY, 10, 1, 0), S(RUNWAY, EASY, 5, 0, 0),
    /* single openings: a = band rows, b = opening width */
    S(OPENING, EASY, 9, 1, 4), S(OPENING, EASY, 10, 1, 3), S(OPENING, EASY, 12, 1, 5),
    S(OPENING, INTER, 10, 1, 2), S(OPENING, INTER, 12, 2, 3), S(OPENING, INTER, 14, 2, 2),
    S(OPENING, HARD, 12, 2, 1), S(OPENING, HARD, 15, 1, 1), S(OPENING, EXPERT, 16, 2, 1),
    /* staggered: a = patch width, b = patch rows */
    S(STAGGER, EASY, 10, 2, 1), S(STAGGER, EASY, 12, 2, 2), S(STAGGER, INTER, 12, 3, 2),
    S(STAGGER, INTER, 14, 3, 1), S(STAGGER, HARD, 14, 4, 2), S(STAGGER, HARD, 16, 5, 2), S(STAGGER, EXPERT, 18, 6, 2),
    /* broken floors: a = hole percent */
    S(BROKEN, EASY, 10, 15, 0), S(BROKEN, EASY, 12, 22, 0), S(BROKEN, INTER, 12, 32, 0),
    S(BROKEN, INTER, 14, 38, 0), S(BROKEN, HARD, 14, 48, 0), S(BROKEN, HARD, 16, 55, 0), S(BROKEN, EXPERT, 18, 66, 0),
    /* narrow bridges: b = width, a = rows between drifts */
    S(BRIDGE, EASY, 10, 6, 3), S(BRIDGE, INTER, 12, 5, 2), S(BRIDGE, INTER, 14, 4, 2),
    S(BRIDGE, HARD, 14, 3, 1), S(BRIDGE, HARD, 16, 4, 1), S(BRIDGE, EXPERT, 18, 2, 1),
    /* floating islands: a = island rows, b = gap rows */
    S(ISLANDS, EASY, 12, 3, 1), S(ISLANDS, INTER, 13, 3, 2), S(ISLANDS, INTER, 14, 2, 1),
    S(ISLANDS, HARD, 15, 2, 2), S(ISLANDS, HARD, 16, 1, 2), S(ISLANDS, EXPERT, 18, 1, 2),
    /* checker: a = block rows, b = block columns */
    S(CHECKER, INTER, 10, 2, 2), S(CHECKER, INTER, 12, 2, 1), S(CHECKER, HARD, 12, 1, 2),
    S(CHECKER, HARD, 14, 2, 1), S(CHECKER, EXPERT, 14, 1, 1),
    /* staircases: a = rows per step, b = strip width */
    S(STAIRS, EASY, 12, 3, 3), S(STAIRS, INTER, 12, 2, 2), S(STAIRS, INTER, 14, 2, 3),
    S(STAIRS, HARD, 14, 1, 2), S(STAIRS, HARD, 16, 2, 1), S(STAIRS, EXPERT, 16, 1, 1),
    /* spirals round the tunnel: a = rows per step, b = strip width */
    S(SPIRAL, INTER, 18, 2, 3), S(SPIRAL, INTER, 22, 2, 2), S(SPIRAL, HARD, 20, 1, 2),
    S(SPIRAL, HARD, 24, 1, 3), S(SPIRAL, EXPERT, 24, 1, 1),
    /* fragmented rings: a = ring rows, b = gap rows */
    S(RINGS, EASY, 10, 3, 1), S(RINGS, INTER, 12, 2, 1), S(RINGS, INTER, 14, 3, 2),
    S(RINGS, HARD, 14, 2, 2), S(RINGS, HARD, 16, 1, 1), S(RINGS, EXPERT, 16, 1, 2),
    /* wall transfers: a = overlap rows, b = rows after; ceiling: across the top */
    S(WALL_TRANSFER, EASY, 14, 6, 4), S(WALL_TRANSFER, INTER, 12, 4, 4), S(WALL_TRANSFER, INTER, 12, 3, 5),
    S(WALL_TRANSFER, HARD, 12, 2, 6), S(WALL_TRANSFER, EXPERT, 10, 1, 6),
    S(CEILING_TRANSFER, INTER, 24, 2, 3), S(CEILING_TRANSFER, HARD, 22, 1, 3), S(CEILING_TRANSFER, EXPERT, 20, 1, 2),
    /* collapse fields: a = hole percent, b = field width (0 = whole ring) */
    S(COLLAPSE, EASY, 8, 0, 0), S(COLLAPSE, INTER, 10, 10, 0), S(COLLAPSE, INTER, 12, 0, 3),
    S(COLLAPSE, HARD, 14, 20, 0), S(COLLAPSE, HARD, 14, 0, 2), S(COLLAPSE, EXPERT, 16, 30, 2),
    /* frozen bridges: b = width, a = drift every n rows (0 none) */
    S(FROZEN, EASY, 10, 0, 0), S(FROZEN, INTER, 12, 0, 3), S(FROZEN, INTER, 12, 6, 3),
    S(FROZEN, HARD, 14, 4, 2), S(FROZEN, HARD, 14, 0, 1), S(FROZEN, EXPERT, 16, 3, 1),
    /* conveyor chains: a = style, b = hole side width */
    S(CONVEYOR, EASY, 10, 0, 0), S(CONVEYOR, EASY, 10, 1, 0), S(CONVEYOR, INTER, 12, 2, 1),
    S(CONVEYOR, INTER, 12, 3, 1), S(CONVEYOR, HARD, 14, 2, 2), S(CONVEYOR, HARD, 14, 4, 2), S(CONVEYOR, EXPERT, 16, 4, 3),
    /* cargo routes: a = boxes, b = height tenths */
    S(CARGO, EASY, 10, 1, 8), S(CARGO, INTER, 12, 2, 10), S(CARGO, INTER, 12, 2, 14),
    S(CARGO, HARD, 14, 3, 14), S(CARGO, HARD, 14, 3, 18), S(CARGO, EXPERT, 16, 4, 18),
    /* darkness routes: a = hole percent, b = rows between lights */
    S(DARK, EASY, 10, 0, 3), S(DARK, INTER, 12, 15, 3), S(DARK, INTER, 12, 20, 4),
    S(DARK, HARD, 14, 30, 4), S(DARK, HARD, 14, 35, 5), S(DARK, EXPERT, 16, 45, 6),
    /* launch slopes: a = gap rows after the ramp */
    S(LAUNCH, EASY, 8, 1, 0), S(LAUNCH, INTER, 9, 2, 0), S(LAUNCH, INTER, 10, 2, 1),
    S(LAUNCH, HARD, 10, 3, 0), S(LAUNCH, HARD, 12, 3, 1), S(LAUNCH, EXPERT, 12, 4, 1),
};
#undef S
const int vr_segment_count = (int)(sizeof(vr_segments) / sizeof(vr_segments[0]));

static const uint16_t pattern_mechanic[PAT_COUNT] = {
    0, MECH_HOLES, MECH_HOLES, MECH_HOLES, MECH_HOLES, MECH_HOLES, MECH_HOLES, MECH_HOLES,
    MECH_WALLS, MECH_HOLES, MECH_WALLS, MECH_WALLS, MECH_FRACTURE, MECH_CRYO, MECH_CONVEYOR,
    MECH_CARGO, MECH_DARK, MECH_RAMP,
};

VrBuilder vr_builder;
void (*vr_on_segment)(int segment, int first_row, int rows, int tier);
static int next_row;     /* rows built so far */

static uint32_t rnd(void)
{
    uint32_t x = vr_builder.rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return vr_builder.rng = x ? x : 1;
}
static int rnd_n(int n) { return n > 0 ? (int)(rnd() % (uint32_t)n) : 0; }
static int chance(int percent) { return rnd_n(100) < percent; }

/* ---- writing rows ---- */

static int cols_now(void) { return vr_cols(vr_builder.shape); }
static int wrapc(int c) { int n = cols_now(); return ((c % n) + n) % n; }
static int current_segment;

void vr_builder_memory(VrMemory counters[2])
{
    counters[0] = (VrMemory){&next_row, sizeof(next_row)};
    counters[1] = (VrMemory){&current_segment, sizeof(current_segment)};
}

static VrRow *row_begin(uint8_t fill)
{
    VrRow *r = vr_row_new(next_row++);
    r->shape = (uint8_t)vr_builder.shape;
    r->segment = (uint8_t)current_segment;
    r->tint = (uint8_t)vr_builder.tint;
    memset(r->kind, fill, (size_t)cols_now());
    return r;
}
static void put(VrRow *r, int c, int kind) { r->kind[wrapc(c)] = (uint8_t)kind; }
static void strip(VrRow *r, int center, int width, int kind)
{
    int left = center - (width - 1) / 2;
    for (int i = 0; i < width; ++i) put(r, left + i, kind);
}
static void shard_on_path(VrRow *r, int every)
{
    if (every && r->index % every == 0 && vr_tile_solid(r->kind[wrapc(vr_builder.path)])) r->shard = (int8_t)wrapc(vr_builder.path);
}
/* Rows a runner needs to drift one column sideways while running: the
 * slowest-handling character covers about a unit a row. */
static int step_rows(int want)
{
    int need = (int)ceilf(vr_shapes[vr_builder.shape].tile_width / 0.9f);
    return want > need ? want : need;
}
/* Move the route one column towards `to` (the short way round). */
static int step_toward(int from, int to)
{
    int n = cols_now(), d = ((to - from) % n + n) % n;
    if (!d) return from;
    return wrapc(from + (d <= n / 2 ? 1 : -1));
}

/* ---- patterns ---- */

static void pat_runway(const VrSegment *s)
{
    for (int i = 0; i < s->rows; ++i) {
        VrRow *r = row_begin(VT_SOLID);
        if (s->a) shard_on_path(r, 3);
    }
}

static void pat_opening(const VrSegment *s)
{
    /* full rings with a band of holes, open in one place only */
    int each = step_rows(1), lead = 2 * each + 1, band = s->a, width = s->b;
    for (int done = 0; done < s->rows;) {
        int target = wrapc(vr_builder.path + rnd_n(5) - 2);
        for (int i = 0; i < lead && done < s->rows; ++i, ++done) {
            VrRow *r = row_begin(VT_SOLID);
            if (i % each == 0) vr_builder.path = step_toward(vr_builder.path, target);
            shard_on_path(r, 4);
        }
        for (int i = 0; i < band && done < s->rows; ++i, ++done) {
            VrRow *r = row_begin(VT_EMPTY);
            strip(r, vr_builder.path, width, VT_SOLID);
        }
    }
    row_begin(VT_SOLID);
}

static void pat_stagger(const VrSegment *s)
{
    int side = rnd_n(2) ? 1 : -1;
    for (int done = 0; done < s->rows;) {
        /* two clear rows, then a patch of holes over the route from one side */
        for (int i = 0; i < step_rows(2) && done < s->rows; ++i, ++done) row_begin(VT_SOLID);
        VrRow *prev = vr_row(next_row - 1);
        int dodge = vr_builder.path - side;      /* step out of the patch's way */
        (void)prev;
        for (int i = 0; i < s->b && done < s->rows; ++i, ++done) {
            VrRow *r = row_begin(VT_SOLID);
            for (int k = 0; k < s->a; ++k) put(r, vr_builder.path + side * k, VT_EMPTY);
            if (i == 0) vr_builder.path = wrapc(dodge);
            put(r, vr_builder.path, VT_SOLID);
            shard_on_path(r, 2);
        }
        side = -side;
    }
    row_begin(VT_SOLID);
}

static void pat_broken(const VrSegment *s)
{
    int age = 0;
    for (int i = 0; i < s->rows; ++i) {
        VrRow *r = row_begin(VT_SOLID);
        for (int c = 0; c < cols_now(); ++c) if (chance(s->a)) r->kind[c] = VT_EMPTY;
        int old = vr_builder.path;
        if (++age >= step_rows(2) && chance(40)) { vr_builder.path = wrapc(old + (rnd_n(2) ? 1 : -1)); age = 0; }
        put(r, old, VT_SOLID);
        put(r, vr_builder.path, VT_SOLID);
        VrRow *before = vr_row(r->index - 1);
        if (before) put(before, vr_builder.path, before->kind[wrapc(vr_builder.path)] ? before->kind[wrapc(vr_builder.path)] : VT_SOLID);
        shard_on_path(r, 5);
    }
    row_begin(VT_SOLID);
}

static void pat_bridge(const VrSegment *s)
{
    for (int i = 0; i < s->rows; ++i) {
        VrRow *r = row_begin(VT_EMPTY);
        int old = vr_builder.path;
        if (i && i % step_rows(s->a) == 0) vr_builder.path = wrapc(old + (rnd_n(2) ? 1 : -1));
        strip(r, old, s->b, VT_SOLID);
        put(r, vr_builder.path, VT_SOLID);
        strip(r, vr_builder.path, s->b, VT_SOLID);
        shard_on_path(r, 3);
    }
    row_begin(VT_SOLID);
}

static void pat_islands(const VrSegment *s)
{
    for (int done = 0; done < s->rows;) {
        for (int i = 0; i < s->a && done < s->rows; ++i, ++done) {
            VrRow *r = row_begin(VT_EMPTY);
            strip(r, vr_builder.path, 3, VT_SOLID);
            shard_on_path(r, 2);
        }
        for (int i = 0; i < s->b && done < s->rows; ++i, ++done) {
            VrRow *r = row_begin(VT_EMPTY);
            /* a few stray fragments that lead nowhere */
            if (chance(30)) put(r, vr_builder.path + 3 + rnd_n(cols_now() - 6), VT_SOLID);
        }
        vr_builder.path = wrapc(vr_builder.path + rnd_n(3) - 1);
    }
    VrRow *r = row_begin(VT_EMPTY);
    strip(r, vr_builder.path, 3, VT_SOLID);
    row_begin(VT_SOLID);
}

static void pat_checker(const VrSegment *s)
{
    int base = next_row;
    int path = vr_builder.path;
    for (int i = 0; i < s->rows; ++i) {
        VrRow *r = row_begin(VT_EMPTY);
        for (int c = 0; c < cols_now(); ++c) {
            int br = (r->index - base) / s->a, bc = ((c - path) % cols_now() + cols_now()) % cols_now() / s->b;
            if (!((br + bc) & 1)) r->kind[c] = VT_SOLID;
        }
    }
    /* the route ends on whichever solid block the last row has near it */
    VrRow *last = vr_row(next_row - 1);
    if (!vr_tile_solid(last->kind[wrapc(path)])) put(last, path, VT_SOLID);
    row_begin(VT_SOLID);
}

static void pat_stairs(const VrSegment *s, int dir, bool full_turn)
{
    int steps = 0;
    for (int i = 0; i < s->rows; ++i) {
        VrRow *r = row_begin(VT_EMPTY);
        int old = vr_builder.path;
        if (i && i % step_rows(s->a) == 0) { vr_builder.path = wrapc(old + dir); ++steps; }
        strip(r, old, s->b, VT_SOLID);
        strip(r, vr_builder.path, s->b, VT_SOLID);
        shard_on_path(r, 3);
    }
    (void)full_turn; (void)steps;
    row_begin(VT_SOLID);
}

static void pat_rings(const VrSegment *s)
{
    for (int done = 0; done < s->rows;) {
        for (int i = 0; i < s->a && done < s->rows; ++i, ++done) {
            VrRow *r = row_begin(VT_SOLID);
            shard_on_path(r, 3);
        }
        for (int i = 0; i < s->b && done < s->rows; ++i, ++done) {
            VrRow *r = row_begin(VT_EMPTY);
            int pieces = 1 + rnd_n(3);
            for (int k = 0; k < pieces; ++k) strip(r, vr_builder.path + 2 + rnd_n(cols_now() - 4), 1 + rnd_n(2), VT_SOLID);
        }
    }
    row_begin(VT_SOLID);
}

/* The route leaves its face for the next one round (dir), then that face
 * carries on alone: a Surface Shift the runner has to make. */
static void pat_transfer(const VrSegment *s, int faces)
{
    const VrShape *sh = &vr_shapes[vr_builder.shape];
    int per = sh->per_face, dir = rnd_n(2) ? 1 : -1;
    int face = vr_builder.path / per;
    for (int moved = 0; moved < faces; ++moved) {
        int next = ((face + dir) % sh->sides + sh->sides) % sh->sides;
        int goal = next * per + per / 2;
        /* both faces solid while the route walks across the corner */
        int each = step_rows(1), overlap = (moved ? 1 : s->a) + per * each + 1;
        for (int i = 0; i < overlap; ++i) {
            VrRow *r = row_begin(VT_EMPTY);
            for (int t = 0; t < per; ++t) { put(r, face * per + t, VT_SOLID); put(r, next * per + t, VT_SOLID); }
            if (i % each == 0) vr_builder.path = step_toward(vr_builder.path, goal);
            shard_on_path(r, 3);
        }
        face = next;
    }
    for (int i = 0; i < s->b; ++i) {
        VrRow *r = row_begin(VT_EMPTY);
        for (int t = 0; t < per; ++t) put(r, face * per + t, VT_SOLID);
    }
    row_begin(VT_SOLID);
}

static void pat_collapse(const VrSegment *s)
{
    for (int i = 0; i < s->rows; ++i) {
        VrRow *r = row_begin(s->b ? VT_EMPTY : VT_FRACTURE);
        if (s->b) strip(r, vr_builder.path, s->b + 2, VT_FRACTURE);
        for (int c = 0; c < cols_now(); ++c) if (r->kind[c] && chance(s->a)) r->kind[c] = VT_EMPTY;
        int old = vr_builder.path;
        if (i % step_rows(3) == 2 && chance(50)) vr_builder.path = wrapc(old + (rnd_n(2) ? 1 : -1));
        put(r, old, VT_FRACTURE);
        put(r, vr_builder.path, VT_FRACTURE);
        shard_on_path(r, 3);
    }
    row_begin(VT_SOLID);
}

static void pat_frozen(const VrSegment *s)
{
    int width = s->b ? s->b : cols_now();
    for (int i = 0; i < s->rows; ++i) {
        VrRow *r = row_begin(s->b ? VT_EMPTY : VT_CRYO);
        int old = vr_builder.path;
        if (s->a && i && i % step_rows(s->a) == 0) vr_builder.path = wrapc(old + (rnd_n(2) ? 1 : -1));
        strip(r, old, width, VT_CRYO);
        strip(r, vr_builder.path, width, VT_CRYO);
        shard_on_path(r, 4);
    }
    row_begin(VT_SOLID);
}

static void pat_conveyor(const VrSegment *s)
{
    int style = s->a;
    for (int i = 0; i < s->rows; ++i) {
        VrRow *r;
        if (style == 0) {             /* a Thrust strip down the route */
            r = row_begin(VT_SOLID);
            strip(r, vr_builder.path, 3, VT_THRUST);
        } else if (style == 1) {      /* Drag down the middle, solid either side */
            r = row_begin(VT_SOLID);
            strip(r, vr_builder.path, 3, VT_DRAG);
        } else {
            /* drift belts pushing towards holes on one side */
            int dir = (i / 4) & 1 ? 1 : -1;
            if (style == 3) dir = -dir;
            r = row_begin(VT_SOLID);
            strip(r, vr_builder.path, 5, dir > 0 ? VT_DRIFT_R : VT_DRIFT_L);
            if (s->b) for (int k = 0; k < s->b; ++k) put(r, vr_builder.path + dir * (3 + k), VT_EMPTY);
            if (style == 4 && i % 4 == 3) {
                /* then a Thrust run into a one-row gap */
                strip(r, vr_builder.path, 3, VT_THRUST);
            }
        }
        shard_on_path(r, 3);
    }
    if (style == 4) row_begin(VT_EMPTY); /* the Thrust carries you over one row */
    row_begin(VT_SOLID);
}

static void pat_cargo(const VrSegment *s)
{
    int boxes = s->a, h = s->b;
    for (int i = 0; i < s->rows; ++i) {
        VrRow *r = row_begin(VT_SOLID);
        if (i >= 2 && i % 3 == 2 && boxes > 0) {
            /* a prism in the route, and others beside it; the route is over the top */
            r->box_col[0] = (int8_t)wrapc(vr_builder.path);
            r->box_h[0] = (uint8_t)h;
            if (boxes > 1) { r->box_col[1] = (int8_t)wrapc(vr_builder.path + (rnd_n(2) ? 1 : -1)); r->box_h[1] = (uint8_t)(h + 4); }
            --boxes;
        } else if (i >= 2 && s->tier >= TIER_HARD && i % 3 == 0) {
            /* holes either side of the route between prisms */
            put(r, vr_builder.path + 2, VT_EMPTY);
            put(r, vr_builder.path - 2, VT_EMPTY);
        }
        shard_on_path(r, 3);
    }
    row_begin(VT_SOLID);
}

static void pat_dark(const VrSegment *s)
{
    for (int i = 0; i < s->rows; ++i) {
        VrRow *r = row_begin(VT_BLACKOUT);
        for (int c = 0; c < cols_now(); ++c) if (chance(s->a)) r->kind[c] = VT_EMPTY;
        int old = vr_builder.path;
        if (i % step_rows(3) == 2 && chance(40)) vr_builder.path = wrapc(old + (rnd_n(2) ? 1 : -1));
        put(r, old, VT_BLACKOUT);
        put(r, vr_builder.path, i % s->b == 0 ? VT_LUMEN : VT_BLACKOUT);
        shard_on_path(r, 4);
    }
    row_begin(VT_LUMEN);
}

static void pat_launch(const VrSegment *s)
{
    int lead = s->rows - s->a - 2;
    for (int i = 0; i < lead; ++i) {
        VrRow *r = row_begin(VT_SOLID);
        if (s->b) strip(r, vr_builder.path, 3, VT_THRUST);
    }
    /* the slope fills the route's face */
    const VrShape *sh = &vr_shapes[vr_builder.shape];
    VrRow *r = row_begin(VT_SOLID);
    int face = vr_builder.path / sh->per_face;
    for (int t = 0; t < sh->per_face; ++t) put(r, face * sh->per_face + t, VT_RAMP);
    for (int i = 0; i < s->a; ++i) {
        VrRow *g = row_begin(VT_EMPTY);
        if (i == s->a - 1 && s->a > 1) g->shard = (int8_t)wrapc(vr_builder.path);
    }
    row_begin(VT_SOLID);
}

static void build_segment(int index)
{
    const VrSegment *s = &vr_segments[index];
    int first = next_row;
    current_segment = index;
    switch (s->pattern) {
    case PAT_RUNWAY: pat_runway(s); break;
    case PAT_OPENING: pat_opening(s); break;
    case PAT_STAGGER: pat_stagger(s); break;
    case PAT_BROKEN: pat_broken(s); break;
    case PAT_BRIDGE: pat_bridge(s); break;
    case PAT_ISLANDS: pat_islands(s); break;
    case PAT_CHECKER: pat_checker(s); break;
    case PAT_STAIRS: pat_stairs(s, rnd_n(2) ? 1 : -1, false); break;
    case PAT_SPIRAL: pat_stairs(s, rnd_n(2) ? 1 : -1, true); break;
    case PAT_RINGS: pat_rings(s); break;
    case PAT_WALL_TRANSFER: pat_transfer(s, 1); break;
    case PAT_CEILING_TRANSFER: {
        int sides = vr_shapes[vr_builder.shape].sides;
        pat_transfer(s, sides <= 8 ? sides / 2 : 4); /* the far side, or a long helix in round tunnels */
        break;
    }
    case PAT_COLLAPSE: pat_collapse(s); break;
    case PAT_FROZEN: pat_frozen(s); break;
    case PAT_CONVEYOR: pat_conveyor(s); break;
    case PAT_CARGO: pat_cargo(s); break;
    case PAT_DARK: pat_dark(s); break;
    case PAT_LAUNCH: pat_launch(s); break;
    default: pat_runway(s); break;
    }
    vr_builder.last_segment = index;
    vr_builder.last_tier = s->tier;
    vr_builder.since_shape += next_row - first;
    if (vr_on_segment) vr_on_segment(index, first, next_row - first, s->tier);
}

/* ---- changing tunnel shape ---- */

static void change_shape(int shape)
{
    /* the route keeps its angle; the runner keeps its position and gravity */
    const VrShape *old = &vr_shapes[vr_builder.shape];
    int face = vr_builder.path / old->per_face, t = vr_builder.path % old->per_face;
    float u = -old->face_width * 0.5f + (t + 0.5f) * old->tile_width, x, y;
    vr_face_point(vr_builder.shape, face, u, 0.5f, &x, &y);
    vr_builder.shape = shape;
    vr_builder.path = vr_column_at(shape, x, y, NULL, NULL);
    vr_builder.tint = (vr_builder.tint + 3) % 8;
    current_segment = 0;
    for (int i = 0; i < 4; ++i) {
        VrRow *r = row_begin(VT_SOLID);
        if (i == 0) r->flags |= ROW_TRANSITION;
    }
    vr_builder.since_shape = 0;
}

/* ---- Beyond the Rim ---- */

void vr_band_weights(float metres, int w[TIER_COUNT])
{
    if (metres < 250) { w[0] = 75; w[1] = 25; w[2] = 0; w[3] = 0; }
    else if (metres < 750) { w[0] = 35; w[1] = 50; w[2] = 15; w[3] = 0; }
    else if (metres < 1500) { w[0] = 15; w[1] = 50; w[2] = 35; w[3] = 0; }
    else { w[0] = 10; w[1] = 35; w[2] = 45; w[3] = 10; }
}

static bool recently_used(int index)
{
    for (int i = 0; i < vr_builder.recent_count; ++i) if (vr_builder.recent[i] == index) return true;
    return false;
}
static void remember(int index)
{
    if (vr_builder.recent_count < 8) vr_builder.recent[vr_builder.recent_count++] = index;
    else {
        memmove(vr_builder.recent, vr_builder.recent + 1, 7 * sizeof(int));
        vr_builder.recent[7] = index;
    }
}

static int pick_segment(int tier, uint16_t mechanics)
{
    int candidates[160], n = 0;
    for (int pass = 0; pass < 3 && !n; ++pass)
        for (int i = 4; i < vr_segment_count; ++i) {
            const VrSegment *s = &vr_segments[i];
            if (pass < 2 && s->tier != tier) continue;
            if (pass == 2 && s->tier > tier) continue;
            if (pattern_mechanic[s->pattern] & ~mechanics) continue;
            if (pass == 0 && recently_used(i)) continue;
            candidates[n++] = i;
        }
    return n ? candidates[rnd_n(n)] : 1; /* nothing allowed yet: a runway with shards */
}

static void place_endless(void)
{
    VrBuilder *b = &vr_builder;
    if (b->since_shape > 90 + rnd_n(40)) {
        /* a new tunnel: any of the eight apothem-6 shapes but this one */
        int shape;
        do shape = rnd_n(8); while (shape == b->shape);
        change_shape(shape);
        return;
    }
    if (b->hard_run >= 2 || b->last_tier == TIER_EXPERT) {
        b->hard_run = 0;
        build_segment(rnd_n(2) ? 0 : 3); /* recovery */
        return;
    }
    int w[TIER_COUNT];
    vr_band_weights(next_row * VR_ROW_LEN, w);
    int roll = rnd_n(100), tier = 0;
    while (tier < TIER_COUNT - 1 && roll >= w[tier]) roll -= w[tier++];
    int seg = pick_segment(tier, 0xffff);
    remember(seg);
    b->hard_run = vr_segments[seg].tier >= TIER_HARD ? b->hard_run + 1 : 0;
    build_segment(seg);
}

void vr_begin_endless(uint32_t seed, int shape)
{
    vr_shapes_init();
    vr_rows_clear();
    memset(&vr_builder, 0, sizeof(vr_builder));
    vr_builder.endless = true;
    vr_builder.rng = seed ? seed : 1;
    vr_builder.shape = shape;
    vr_builder.tint = (int)(seed % 8);
    vr_builder.last_tier = TIER_EASY;
    next_row = 0;
    const VrShape *s = &vr_shapes[shape];
    vr_builder.path = s->per_face / 2; /* the middle of the floor */
    current_segment = 0;
    for (int i = 0; i < 12; ++i) row_begin(VT_SOLID);
}

/* ---- Starway Expedition ---- */

const VrRegion vr_regions[VR_REGION_COUNT] = {
    {"First Light", "Learn to run, jump and turn", 0, 8, 0, 0, {255, 255}},
    {"Frostline", "Cryo ice: little traction", 8, 7, -3, -1, {0, 255}},
    {"Shatterbelt", "Fracture tiles fall away", 15, 7, 3, -1, {0, 255}},
    {"Umbra Passage", "Blackout routes lit by Lumen", 22, 7, -4, -3, {1, 255}},
    {"Slipstream Array", "Thrust, Drag and Drift belts", 29, 7, 4, -3, {2, 255}},
    {"Cargo Reach", "Cargo Prisms to climb", 36, 7, -2, -5, {3, 4}},
    {"Helix Crossing", "Spirals and ceiling runs", 43, 7, 2, -5, {3, 4}},
    {"Broken Halo", "Launch slopes and broken rings", 50, 7, 0, -7, {5, 6}},
    {"Farpoint", "Everything at once", 57, 3, 0, -9, {7, 255}},
};

#define M_BASE (MECH_HOLES)
#define L(n, r, sh, len, tier, mech, focus) {n, r, sh, len, TIER_##tier, mech, focus}
const VrLevel vr_levels[VR_LEVEL_COUNT] = {
    /* First Light: holes, then walls, then a shape change */
    L("Ignition", 0, 0, 60, EASY, 0, 0),
    L("First Gap", 0, 0, 70, EASY, M_BASE, MECH_HOLES),
    L("Side Step", 0, 1, 80, EASY, M_BASE, MECH_HOLES),
    L("Turning Point", 0, 0, 80, EASY, M_BASE | MECH_WALLS, MECH_WALLS),
    L("Hexway", 0, 2, 90, EASY, M_BASE | MECH_WALLS, MECH_WALLS),
    L("Long Jump", 0, 10, 90, INTER, M_BASE | MECH_WALLS, MECH_HOLES),
    L("Octave", 0, 3, 100, INTER, M_BASE | MECH_WALLS, MECH_WALLS),
    L("Rim Gate", 0, 1, 110, INTER, M_BASE | MECH_WALLS | MECH_SHAPES, MECH_SHAPES),
    /* Frostline */
    L("Hoarfrost", 1, 0, 80, EASY, M_BASE | MECH_CRYO, MECH_CRYO),
    L("Rime Bridge", 1, 2, 90, INTER, M_BASE | MECH_CRYO, MECH_CRYO),
    L("Glaze", 1, 4, 100, INTER, M_BASE | MECH_WALLS | MECH_CRYO, MECH_CRYO),
    L("Sleet Spiral", 1, 3, 110, INTER, M_BASE | MECH_WALLS | MECH_CRYO, MECH_WALLS),
    L("Permafrost", 1, 8, 120, HARD, M_BASE | MECH_WALLS | MECH_CRYO, MECH_CRYO),
    L("Icefall", 1, 5, 130, HARD, M_BASE | MECH_WALLS | MECH_CRYO, MECH_CRYO),
    L("Whiteout", 1, 9, 140, HARD, M_BASE | MECH_WALLS | MECH_CRYO | MECH_SHAPES, MECH_CRYO),
    /* Shatterbelt */
    L("Hairline", 2, 0, 80, EASY, M_BASE | MECH_FRACTURE, MECH_FRACTURE),
    L("Splinter", 2, 1, 90, INTER, M_BASE | MECH_FRACTURE, MECH_FRACTURE),
    L("Faultline", 2, 2, 100, INTER, M_BASE | MECH_WALLS | MECH_FRACTURE, MECH_FRACTURE),
    L("Rubble Run", 2, 3, 110, INTER, M_BASE | MECH_WALLS | MECH_FRACTURE, MECH_HOLES),
    L("Avalanche", 2, 8, 120, HARD, M_BASE | MECH_WALLS | MECH_FRACTURE, MECH_FRACTURE),
    L("Shardfall", 2, 4, 130, HARD, M_BASE | MECH_WALLS | MECH_FRACTURE, MECH_FRACTURE),
    L("Crumbling Crown", 2, 9, 140, HARD, M_BASE | MECH_WALLS | MECH_FRACTURE | MECH_SHAPES, MECH_FRACTURE),
    /* Umbra Passage */
    L("Dusk", 3, 0, 90, INTER, M_BASE | MECH_WALLS | MECH_DARK, MECH_DARK),
    L("Lanterns", 3, 2, 100, INTER, M_BASE | MECH_WALLS | MECH_DARK, MECH_DARK),
    L("Eclipse", 3, 3, 110, INTER, M_BASE | MECH_WALLS | MECH_DARK | MECH_CRYO, MECH_DARK),
    L("Night Shift", 3, 5, 120, HARD, M_BASE | MECH_WALLS | MECH_DARK | MECH_FRACTURE, MECH_DARK),
    L("Penumbra", 3, 4, 130, HARD, M_BASE | MECH_WALLS | MECH_DARK, MECH_DARK),
    L("Starless", 3, 9, 140, HARD, M_BASE | MECH_WALLS | MECH_DARK | MECH_CRYO, MECH_DARK),
    L("Umbra Core", 3, 6, 150, EXPERT, M_BASE | MECH_WALLS | MECH_DARK | MECH_SHAPES, MECH_DARK),
    /* Slipstream Array */
    L("Tailwind", 4, 0, 90, INTER, M_BASE | MECH_WALLS | MECH_CONVEYOR, MECH_CONVEYOR),
    L("Headwind", 4, 1, 100, INTER, M_BASE | MECH_WALLS | MECH_CONVEYOR, MECH_CONVEYOR),
    L("Crosswind", 4, 2, 110, INTER, M_BASE | MECH_WALLS | MECH_CONVEYOR, MECH_CONVEYOR),
    L("Jetstream", 4, 3, 120, HARD, M_BASE | MECH_WALLS | MECH_CONVEYOR | MECH_FRACTURE, MECH_CONVEYOR),
    L("Undertow", 4, 8, 130, HARD, M_BASE | MECH_WALLS | MECH_CONVEYOR | MECH_CRYO, MECH_CONVEYOR),
    L("Riptide", 4, 4, 140, HARD, M_BASE | MECH_WALLS | MECH_CONVEYOR, MECH_CONVEYOR),
    L("Maelstrom", 4, 7, 150, EXPERT, M_BASE | MECH_WALLS | MECH_CONVEYOR | MECH_SHAPES, MECH_CONVEYOR),
    /* Cargo Reach */
    L("Loading Bay", 5, 0, 100, INTER, M_BASE | MECH_WALLS | MECH_CARGO, MECH_CARGO),
    L("Stacks", 5, 10, 110, INTER, M_BASE | MECH_WALLS | MECH_CARGO, MECH_CARGO),
    L("Freight Line", 5, 2, 120, HARD, M_BASE | MECH_WALLS | MECH_CARGO | MECH_CONVEYOR, MECH_CARGO),
    L("Manifest", 5, 8, 130, HARD, M_BASE | MECH_WALLS | MECH_CARGO | MECH_FRACTURE, MECH_CARGO),
    L("Container Maze", 5, 1, 140, HARD, M_BASE | MECH_WALLS | MECH_CARGO, MECH_CARGO),
    L("Heavy Lift", 5, 3, 150, HARD, M_BASE | MECH_WALLS | MECH_CARGO | MECH_CRYO, MECH_CARGO),
    L("Dockyard", 5, 9, 160, EXPERT, M_BASE | MECH_WALLS | MECH_CARGO | MECH_SHAPES, MECH_CARGO),
    /* Helix Crossing */
    L("Twist", 6, 3, 100, INTER, M_BASE | MECH_WALLS, MECH_WALLS),
    L("Corkscrew", 6, 4, 110, INTER, M_BASE | MECH_WALLS, MECH_WALLS),
    L("Overhead", 6, 0, 120, HARD, M_BASE | MECH_WALLS, MECH_WALLS),
    L("Double Helix", 6, 5, 130, HARD, M_BASE | MECH_WALLS | MECH_CRYO, MECH_WALLS),
    L("Vortex", 6, 6, 140, HARD, M_BASE | MECH_WALLS | MECH_FRACTURE, MECH_WALLS),
    L("Gyre", 6, 7, 150, HARD, M_BASE | MECH_WALLS | MECH_CONVEYOR, MECH_WALLS),
    L("Helix Gate", 6, 9, 160, EXPERT, M_BASE | MECH_WALLS | MECH_SHAPES, MECH_WALLS),
    /* Broken Halo */
    L("Launchpad", 7, 0, 110, INTER, M_BASE | MECH_WALLS | MECH_RAMP, MECH_RAMP),
    L("Skip", 7, 2, 120, HARD, M_BASE | MECH_WALLS | MECH_RAMP, MECH_RAMP),
    L("Halo Shards", 7, 3, 130, HARD, M_BASE | MECH_WALLS | MECH_RAMP | MECH_FRACTURE, MECH_HOLES),
    L("Orbit", 7, 4, 140, HARD, M_BASE | MECH_WALLS | MECH_RAMP | MECH_CARGO, MECH_RAMP),
    L("Fragments", 7, 8, 150, HARD, M_BASE | MECH_WALLS | MECH_RAMP | MECH_DARK, MECH_HOLES),
    L("Shattered Ring", 7, 5, 160, EXPERT, M_BASE | MECH_WALLS | MECH_RAMP | MECH_CONVEYOR, MECH_RAMP),
    L("Halo's Edge", 7, 9, 170, EXPERT, M_BASE | MECH_WALLS | MECH_RAMP | MECH_SHAPES, MECH_RAMP),
    /* Farpoint */
    L("Outer Dark", 8, 3, 170, EXPERT, 0xffff, MECH_DARK),
    L("Last Light", 8, 9, 180, EXPERT, 0xffff, MECH_SHAPES),
    L("Farpoint", 8, 5, 180, EXPERT, 0xffff, MECH_WALLS),
};
#undef L

static void place_level(void)
{
    VrBuilder *b = &vr_builder;
    const VrLevel *lv = &vr_levels[b->level];
    if (next_row >= b->length && !b->finished) {
        b->finished = true;
        /* the finish, then a run-out */
        current_segment = 0;
        VrRow *r = row_begin(VT_SOLID);
        r->flags |= ROW_FINISH;
        b->length = r->index;
        for (int i = 0; i < 30; ++i) row_begin(VT_SOLID);
        return;
    }
    if ((lv->mechanics & MECH_SHAPES) && b->since_shape > 45 && rnd_n(3) == 0) {
        int sides_class = vr_shapes[lv->shape].apothem == 6.0f;
        int shape;
        do shape = sides_class ? rnd_n(8) : (rnd_n(2) ? 8 : 9); while (shape == b->shape);
        change_shape(shape);
        return;
    }
    if (b->hard_run >= 2) { b->hard_run = 0; build_segment(0); return; }
    /* lean on the level's focus mechanic about half the time */
    int tier = rnd_n(b->level % 8 + 2) == 0 ? TIER_EASY : lv->max_tier;
    if (tier > TIER_EASY && rnd_n(3) == 0) --tier;
    uint16_t mech = lv->mechanics;
    if (lv->focus && rnd_n(2)) mech = lv->focus;
    int seg = pick_segment(tier, mech);
    if (lv->focus && rnd_n(2) && !(pattern_mechanic[vr_segments[seg].pattern] & lv->focus))
        seg = pick_segment(tier, lv->mechanics);
    remember(seg);
    b->hard_run = vr_segments[seg].tier >= TIER_HARD ? b->hard_run + 1 : 0;
    build_segment(seg);
}

void vr_begin_level(int level)
{
    vr_shapes_init();
    vr_rows_clear();
    memset(&vr_builder, 0, sizeof(vr_builder));
    const VrLevel *lv = &vr_levels[level];
    vr_builder.level = level;
    vr_builder.rng = 0x51f15e5u * (uint32_t)(level + 1) + 0x9e3779b9u; /* fixed per level */
    vr_builder.shape = lv->shape;
    vr_builder.length = lv->rows;
    vr_builder.tint = (lv->region * 5 + level) % 8;
    next_row = 0;
    vr_builder.path = vr_shapes[lv->shape].per_face / 2;
    current_segment = 0;
    for (int i = 0; i < 10; ++i) row_begin(VT_SOLID);
}

void vr_build_to(int upto)
{
    while (next_row < upto) {
        if (vr_builder.endless) place_endless();
        else if (vr_builder.finished) row_begin(VT_SOLID);
        else place_level();
    }
}
