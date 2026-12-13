/* Slant's track generator, run on its own: thousands of sections built
 * without drawing them, checked against the rules in src/slant.c's
 * "Track: platforms". Build and run with tests/slant_gen/run.sh.
 *
 * The ball is not simulated. Its speed climbs with each platform and the
 * score is the number of platforms built so far, as if each was reached
 * as soon as it was queued. */
#include "../../src/slant.c"
#include <stdio.h>

static int failures;
static void fail(const char *what, int seed, int platform)
{
    if (failures++ < 20) printf("FAIL %s (seed %d, platform %d)\n", what, seed, platform);
}

/* One platform as built: its rows, from pending. */
typedef struct {
    int family, gidx, section, rows, first_track;
    unsigned score;
} Built;

static Row *prow(int i) { return &pending[(pend_head + i) % PENDING]; }

static Built build_one(void)
{
    pend_head = 0;
    pend_count = 0;
    run_template();
    Built b = {gen.family, gen.gidx, gen.section, pend_count, -1, score};
    for (int i = 0; i < pend_count; ++i)
        if (prow(i)->kind == ROW_TRACK) { b.first_track = i; b.gidx = prow(i)->gidx; break; }
    return b;
}

/* Every hazard of the platform just built, relative to its row's centre. */
static int hazards(float x[], float w[], int row[], int kind[], int max)
{
    int n = 0;
    for (int i = 0; i < pend_count; ++i)
        for (int h = 0; h < prow(i)->hazards && n < max; ++h, ++n) {
            Hazard *z = &prow(i)->haz[h];
            x[n] = z->x; w[n] = z->w; row[n] = i; kind[n] = z->kind;
        }
    return n;
}

static long seen[2][F_COUNT];

static void check_seed(int seed, unsigned start_score, int platforms)
{
    frame = (unsigned)seed * 7919u;
    begin_run();
    reset_track((uint32_t)seed * 2654435761u); /* begin_run already queued some: start over */
    picking = false;
    score = start_score;
    dist = 0;
    int expect_stage = -1, group_left = 0, group_family = -1, last_section = -1;
    float group_cx = 0;
    unsigned section_score = score;
    for (int p = 0; p < platforms; ++p) {
        speed = fminf(P.v_max, 10 + p * .4f);
        int stage_before = gen.stage;
        bool opening = !gen.opened;
        if (gen.stage == S_SPEED || opening) section_score = score;
        Built b = build_one();
        if (b.rows >= PENDING - 1) fail("a platform filled the queue", seed, p);
        if (b.first_track < 0) { fail("a platform with no track", seed, p); continue; }
        if (!opening) ++score; /* reached: a point */

        /* the order: a speed tunnel, then early, middle and late groups */
        if (opening || stage_before == S_SPEED) {
            if (b.family != F_SPEED) fail("a section that doesn't start with a speed tunnel", seed, p);
            if (b.section != last_section + 1) fail("sections out of order", seed, p);
            if (!opening && expect_stage != S_SPEED) fail("a speed tunnel before the late group finished", seed, p);
            last_section = b.section;
            expect_stage = S_EARLY;
            group_left = 0;
            for (int i = 0; i < pend_count; ++i)
                if (prow(i)->sect != b.section) { fail("a speed tunnel row outside its section", seed, p); break; }
            continue;
        }
        if (b.family == F_SPEED) { fail("a speed tunnel inside a section", seed, p); continue; }
        if (FAMILY[b.family].stage != expect_stage) fail("a family in the wrong group", seed, p);
        if (!group_left) {
            group_family = b.family;
            group_left = FAMILY[b.family].group;
            group_cx = prow(b.first_track)->cx0;
            seen[section_score >= POOL_CHANGE][b.family]++;
            if (section_score >= POOL_CHANGE && FAMILY[b.family].weight_50 <= 0) fail("a family past its pool", seed, p);
        } else if (b.family != group_family) {
            fail("a group with two families", seed, p);
        }
        int index_in_group = FAMILY[b.family].group - group_left;
        if (b.gidx != index_in_group) fail("a platform's place in its group", seed, p);
        if (--group_left == 0) expect_stage = expect_stage == S_LATE ? S_SPEED : expect_stage + 1;

        /* each family's fixed layout */
        Row *first = prow(b.first_track);
        float w = first->w0, hx[16], hw[16];
        int hr[16], hk[16], n = hazards(hx, hw, hr, hk, 16);
        bool lined_up = FAMILY[b.family].offset <= 0 && b.family != F_TUNNELS;
        if (lined_up && fabsf(first->cx0 - group_cx) > .01f) fail("a group that doesn't line up", seed, p);
        switch (b.family) {
        case F_RNG:
            if (n != 1) fail("an RNG platform without exactly one block", seed, p);
            else if (hx[0] + hw[0] / 2 > w / 2 - w / 6 + 1e-3f || hx[0] - hw[0] / 2 < -w / 2 - 1e-3f) fail("an RNG block in the clear right sixth or off the edge", seed, p);
            break;
        case F_SLANTS:
            if (fabsf(fabsf(first->b0) - SLANT_P.bank_deg * pi / 180) > 1e-4f) fail("a slant that isn't one of the two", seed, p);
            if (n) fail("blocks on a slant", seed, p);
            break;
        case F_STRAIGHTS:
        case F_SNAKES:
            if (n) fail("blocks on a strip", seed, p);
            if (fabsf(w - FAMILY[b.family].w) > 1e-3f) fail("a strip of the wrong width", seed, p);
            break;
        case F_TREBLOCKS: {
            int r0 = n == 5 ? hr[0] : 0;
            bool ok = n == 5 && hr[1] == r0 && hr[2] - r0 == TRE_P.row2 && hr[3] - r0 == TRE_P.row3 && hr[4] - r0 == TRE_P.row3
                      && fabsf(hx[2]) < 1e-3f && fabsf(hw[2] - TRE_P.mid_w) < 1e-3f
                      && fabsf(hx[0] + w / 2 - TRE_P.edge_w / 2) < 1e-3f && fabsf(hx[1] - w / 2 + TRE_P.edge_w / 2) < 1e-3f;
            if (!ok) fail("a treblock that isn't the five-block layout", seed, p);
            break;
        }
        case F_HORS:
            if (n != 1 || hk[0] != HAZ_HOR) fail("a hor without one sliding block", seed, p);
            break;
        case F_VERTS:
            if (n != 3) { fail("a vert without three blocks", seed, p); break; }
            for (int i = 0; i < 3; ++i) {
                Hazard *z = &prow(hr[i])->haz[i];
                if (z->kind != HAZ_VERT || fabsf(z->rate - VERT_P.delay[i]) > 1e-4f) fail("a vert block's kind or delay", seed, p);
            }
            if (prow(hr[0])->sect != b.section) fail("a vert outside its section", seed, p);
            break;
        }
    }
}

/* The same seed builds the same track, and a vert block's height depends
 * only on how long its section has run. */
static void determinism(void)
{
    float h1[64], h2[64];
    for (int pass = 0; pass < 2; ++pass) {
        frame = 4242; begin_run(); reset_track(4242); picking = false; dist = 0; score = 60;
        int k = 0;
        for (int p = 0; p < 200 && k < 64; ++p) {
            speed = 30;
            build_one();
            for (int i = 0; i < pend_count && k < 64; ++i) {
                Row *r = prow(i);
                r->index = 0; /* hazard_box needs only the row's shape */
                for (int h = 0; h < r->hazards && k < 64; ++h) {
                    sect_t0[r->sect % SECTS] = 0;
                    ticks = 60 * 7 + 17; /* 7.3 s into the section */
                    float x, base, z;
                    hazard_box(r, &r->haz[h], &x, &base, &z);
                    (pass ? h2 : h1)[k++] = x * 1000 + base;
                }
            }
        }
        if (pass && memcmp(h1, h2, sizeof(h1))) fail("the same seed built a different track", 4242, 0);
    }
    /* a vert block's lift, by hand, against the schedule */
    Row row = {0};
    row.y0 = row.y1 = 0; row.w0 = row.w1 = 6;
    Hazard z = {HAZ_VERT, 0, 1, 1.7f, 1.7f, 1.7f, VERT_P.lift, 3, 0};
    sect_t0[0] = 0;
    struct { float t, lift; } want[] = {{0, 0}, {2.9f, 0}, {3, 0}, {4, .5f}, {5, 1}, {6, .5f}, {7, 0}, {9, 1}};
    for (unsigned i = 0; i < sizeof(want) / sizeof(want[0]); ++i) {
        ticks = (unsigned)(want[i].t * 60 + .5f);
        float x, base, zz;
        hazard_box(&row, &z, &x, &base, &zz);
        if (fabsf(base - want[i].lift * VERT_P.lift) > .02f) fail("a vert block off its schedule", 0, (int)i);
    }
}

static void check_tunnel_profiles(void)
{
    reset_track(42);
    const int index = 2;
    const float d = (index + .5f) * GEN.row_len;
    Row *test = &rows[index];
    *test = (Row){.index = index, .kind = ROW_TRACK, .tunnel = TUN_RED,
                  .w0 = TUN_W, .w1 = TUN_W, .ln0 = .5f, .ln1 = .5f};
    Surface surface;
    if (!surface_at(0, d, 0, &surface) || !surface.tunnel || surface.head < RED_HEIGHT)
        fail("speed corridor has an obstructed centre", 42, index);
    if (red_wall_contact(0, RED_HEIGHT, P.radius) ||
        red_wall_contact(RED_OUT + P.radius + .1f, .5f + P.radius, P.radius) ||
        red_wall_contact(RED_OUT, RED_HEIGHT + P.radius + .1f, P.radius))
        fail("speed corridor collides outside the red walls", 42, index);
    if (!red_wall_contact(TUN_IN, P.radius, P.radius) ||
        !red_wall_contact(-RED_TOP_IN, RED_HEIGHT, P.radius))
        fail("speed corridor allows contact with a red wall", 42, index);
    if (!surface_at(3.6f, d, .5f, &surface) || !surface.lane || fabsf(surface.y - .5f) > .01f)
        fail("speed corridor lost its bypass ramp", 42, index);

    float entry = index * GEN.row_len;
    float exit = (index + 1) * GEN.row_len;
    if (!red_tunnel_contact(v3(TUN_IN + .1f, 1, -(entry - .25f))) ||
        !red_tunnel_contact(v3(-TUN_IN - .1f, 1, -(exit + .25f))))
        fail("the ball clipped through a speed wall's open end", 42, index);
    if (red_tunnel_contact(v3(TUN_IN + .1f, 1, -(entry - .6f))) ||
        red_tunnel_contact(v3(0, 1, -(entry - .25f))))
        fail("a speed wall collided with a ball that missed its end", 42, index);

    test->tunnel = TUN_GREEN;
    if (!surface_at(0, d, 0, &surface) || !surface.tunnel || surface.head >= TUN_IN ||
        !surface_at(0, d, GREEN_H, &surface) || !surface.roof || surface.red)
        fail("green tunnel lost its passage or safe roof", 42, index);
}

static void check_downhill_controls(void)
{
    float flat = forward_accel(P.v_start, 0, true, P.base_accel);
    float downhill = forward_accel(P.v_start, -.25f, true, P.base_accel);
    float uphill = forward_accel(P.v_start, .25f, true, P.base_accel);
    if (!(uphill < flat && flat < downhill) || forward_accel(P.v_max, -.25f, true, P.base_accel) != 0)
        fail("incorrect acceleration on slopes or at top speed", 42, 0);

    start(42, DIFFICULTY_NORMAL);
    begin_run();
    dead = crashed = true;
    dist = 100;
    step_game((Input){.pressed = PSP_CTRL_CROSS});
    if (dead || crashed || dist >= 100 || score != SLANT_START_SCORE)
        fail("confirm did not retry during the crash animation", 42, 0);
}

static void check_camera(void)
{
    start(42, DIFFICULTY_NORMAL);
    step((Input){.pressed = PSP_CTRL_CROSS});
    for (int i = 0; i < 120; ++i) {
        float x, y;
        if (!project(ball_centre(), &x, &y) || y < HEIGHT * .60f || y > HEIGHT * .85f) {
            fail("the camera lost the ball in the opening tunnel", 42, i);
            break;
        }
        step((Input){0});
    }
    step((Input){.pressed = PSP_CTRL_START});
    Vec3 stopped = eye;
    for (int i = 0; i < 5; ++i) { step((Input){0}); draw(MENU_PRIMARY); }
    if (eye.x != stopped.x || eye.y != stopped.y || eye.z != stopped.z)
        fail("the camera moved while paused", 42, 0);

    /* Moving a platform straight down 12 units ahead must not jerk the
     * camera while the ball and near track are in exactly the same place. */
    reset_track(42);
    dist = 20.5f;
    const int near = (int)((dist - camera_behind) / GEN.row_len);
    const int far = (int)((dist + 12) / GEN.row_len);
    rows[near] = (Row){.index = near, .kind = ROW_TRACK, .w0 = 10, .w1 = 10};
    rows[far] = (Row){.index = far, .kind = ROW_TRACK, .w0 = 10, .w1 = 10};
    picking = paused = dead = crashed = over = false;
    grounded = true;
    bx = by = last_ground_y = cam_x = cam_y = 0;
    speed = P.v_start;
    cam_fov = 72;
    update_camera();
    float pitch = view_matrix[9];
    rows[far].y0 = rows[far].y1 = -12;
    update_camera();
    if (fabsf(view_matrix[9] - pitch) > .001f) fail("camera pitch changed at a distant drop", 42, 0);

    /* Near the side of the tunnel, the centreline roof height is too high. */
    rows[near].tunnel = TUN_GREEN;
    bx = cam_x = 2.1f;
    update_camera();
    if (eye.y <= 0 || eye.y * eye.y + eye.x * eye.x >= TUN_IN * TUN_IN)
        fail("the camera clipped into the tunnel arch", 42, 0);
}

static void check_score_recovery(void)
{
    SaveData previous = {SAVE_MAGIC, 125}, stored = {0};
    FILE *f = fopen("slant.bak", "wb");
    if (!f || fwrite(&previous, sizeof(previous), 1, f) != 1 || fclose(f) != 0) {
        fail("could not create the score backup fixture", 0, 0);
        return;
    }
    f = fopen(save_path, "wb");
    if (!f || fputc(0, f) == EOF || fclose(f) != 0) {
        fail("could not create the damaged score fixture", 0, 0);
        return;
    }

    best = written_best = 0;
    load();
    if (best != previous.best || written_best != previous.best)
        fail("did not restore the Slant score from backup", 0, 0);
    best = previous.best + 1;
    save();
    if (!read_score(save_path, &stored, NULL) || stored.best != best || written_best != best)
        fail("did not write a complete Slant score", 0, 0);
}

int main(void)
{
    int seeds = 300, platforms = 260;
    for (int s = 1; s <= seeds; ++s) check_seed(s, SLANT_START_SCORE, platforms);
    /* from 49 and 50 points: the pool changes for the next section built */
    for (int s = 1; s <= 50; ++s) { check_seed(1000 + s, 49, 40); check_seed(2000 + s, 50, 40); check_seed(3000 + s, 100, 40); }
    determinism();
    check_score_recovery();
    check_tunnel_profiles();
    check_downhill_controls();
    check_camera();
    printf("groups by family, before %u points / from then:\n", POOL_CHANGE);
    for (int f = 0; f < F_SPEED; ++f) {
        printf("  %-11s %6ld %6ld\n", FAMILY[f].name, seen[0][f], seen[1][f]);
        if (FAMILY[f].weight > 0 && !seen[0][f]) fail("a family that never came up", 0, f);
        if (FAMILY[f].weight_50 > 0 && !seen[1][f]) fail("a family that never came up after the change", 0, f);
    }
    printf("pending queue: %d rows; ring %d\n", PENDING, RING);
    printf(failures ? "%d failures\n" : "all checks passed\n", failures);
    return failures != 0;
}
