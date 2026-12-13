/* Voidrun's physics and level builder, run on a computer: no drawing, no
 * PSP. Build and run with tests/voidrun_core/run.sh.
 *
 * Part 1 drives the real physics (src/voidrun_world.c) on hand-built
 * tunnels: jump heights, the jump buffer, sideways speed, Surface Shift
 * round every polygon, holes, shadows, shape transitions, Fracture, ramps,
 * Cargo Prisms and determinism. It also measures what the slowest-handling
 * character can physically do, and part 2 uses those numbers.
 *
 * Part 2 builds thousands of Beyond the Rim rows and all 60 campaign levels
 * (src/voidrun_levels.c) and walks them with a reachability checker: a
 * route must exist from start to finish using only moves the physics just
 * proved possible. It also checks the difficulty bands, no short repeats,
 * and recovery breaks. */
#include "../../src/voidrun_world.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

VrRow *vr_row_new(int index);
void vr_rows_clear(void);

static int failures, checks;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; printf("FAIL %s:%d: ", __func__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- hand-built tunnels ---- */

/* A tunnel built on demand as the runner moves, since the map is a ring of
 * VR_RING rows. Rows keep whatever set_tile() did to them. */
static int tun_shape, tun_kind, tun_next;
static bool tun_on;
static int (*tun_shape_of)(int row);
static void tun_fill(int upto)
{
    while (tun_on && tun_next < upto) {
        VrRow *r = vr_row_new(tun_next);
        r->shape = (uint8_t)(tun_shape_of ? tun_shape_of(tun_next) : tun_shape);
        memset(r->kind, tun_kind, (size_t)vr_cols(r->shape));
        ++tun_next;
    }
}
static void tunnel(int shape, int rows, int kind)
{
    vr_shapes_init();
    vr_rows_clear();
    tun_shape = shape; tun_kind = kind; tun_next = 0; tun_on = true; tun_shape_of = NULL;
    tun_fill(rows < 60 ? rows : 60);
}
static void set_tile(int row, int col, int kind) { tun_fill(row + 1); VrRow *r = vr_row(row); if (r) r->kind[col] = (uint8_t)kind; }
static void step(VrPlayer *p, VrInput in)
{
    tun_fill(vr_row_of(p->z) + 50);
    vr_player_step(p, in);
}

static VrInput none(void) { return (VrInput){0, false, false}; }

/* Runners by name, so the tests read; PLAIN has no trait that changes its
 * physics (Echo's duplicates live in runner.c). */
static int who(const char *name)
{
    for (int c = 0; c < VR_CHARACTER_COUNT; ++c) if (!strcmp(vr_characters[c].name, name)) return c;
    printf("no runner called %s\n", name);
    exit(2);
}
#define PLAIN who("Echo")

/* Run until grounded for a while at full speed. */
static void settle(VrPlayer *p, float seconds)
{
    for (int i = 0; i < (int)(seconds * 120); ++i) step(p, none());
}

static float height_above(const VrPlayer *p)
{
    /* distance from the body's centre to the gravity face, minus the radius */
    const VrShape *s = &vr_shapes[p->shape];
    return s->apothem - (p->x * p->gx + p->y * p->gy) - VR_RADIUS;
}

typedef struct { float peak, air, distance; } Arc;
/* hold_steps: how many 120 Hz steps Cross stays held (1 = a tap) */
static Arc jump_arc(int character, int hold_steps)
{
    tunnel(0, 120, VT_SOLID);
    VrPlayer p;
    vr_player_spawn(&p, character, 5);
    p.vz = vr_characters[character].run_speed;
    settle(&p, 0.3f);
    for (int k = 0; k < 400 && !p.grounded; ++k) step(&p, none()); /* Rabbit: from a landing */
    Arc a = {0, 0, 0};
    float z0 = p.z;
    for (int i = 0; i < 600; ++i) {
        VrInput in = {0, i < hold_steps, i == 0};
        step(&p, in);
        float h = height_above(&p);
        if (h > a.peak) a.peak = h;
        if (i > 2 && p.grounded) { a.air = (i + 1) * VR_DT; a.distance = p.z - z0; break; }
    }
    return a;
}

static float min_jump_distance, min_jump_peak, min_lat_per_row, min_ramp_distance;

static void test_characters(void)
{
    min_jump_distance = min_jump_peak = min_lat_per_row = min_ramp_distance = 1e9f;
    for (int c = 0; c < VR_CHARACTER_COUNT; ++c) {
        const VrCharacter *k = &vr_characters[c];
        CHECK(k->run_speed >= 9 && k->run_speed <= 12.01f, "%s run speed %.1f outside 9-12", k->name, k->run_speed);
        CHECK(k->lat_max >= 6 && k->lat_max <= 8, "%s sideways %.1f outside 6-8", k->name, k->lat_max);
        CHECK(k->ground_accel >= 24 && k->ground_accel <= 48, "%s ground accel %.0f", k->name, k->ground_accel);
        CHECK(k->air_accel >= 16 && k->air_accel <= 40, "%s air accel %.0f", k->name, k->air_accel);
        CHECK(k->gravity >= 20 && k->gravity <= 28, "%s gravity %.0f", k->name, k->gravity);
        Arc tap = jump_arc(c, 1), full = jump_arc(c, 400);
        printf("  %-10s run %4.1f  tap: peak %.2f air %.2fs  hold: peak %.2f air %.2fs reach %.1f units (%.1f rows)\n",
               k->name, k->run_speed, tap.peak, tap.air, full.peak, full.air, full.distance, full.distance / VR_ROW_LEN);
        /* Gecko's smallest jump is deliberately big */
        CHECK(tap.peak > 0.25f && tap.peak < 1.3f, "%s tap peak %.2f", k->name, tap.peak);
        CHECK(full.peak > 1.9f * tap.peak, "%s holding should jump much higher (%.2f vs %.2f)", k->name, full.peak, tap.peak);
        CHECK(full.air > 0.95f && full.air < 3.4f, "%s held airtime %.2f seconds", k->name, full.air);
        CHECK(full.peak > 1.9f && full.peak < 4.6f, "%s full peak %.2f", k->name, full.peak);
        CHECK(full.distance >= 3 * VR_ROW_LEN, "%s's held jump reaches only %.1f units", k->name, full.distance);
        if (full.distance < min_jump_distance) min_jump_distance = full.distance;
        if (full.peak < min_jump_peak) min_jump_peak = full.peak;
        float lpr = k->lat_max * VR_ROW_LEN / k->run_speed;
        if (lpr < min_lat_per_row) min_lat_per_row = lpr;
    }
}

static void test_no_lift_when_falling(void)
{
    /* hold Cross all the way: holding adds no lift to the normal descent */
    tunnel(0, 120, VT_SOLID);
    VrPlayer p;
    vr_player_spawn(&p, PLAIN, 5);
    settle(&p, 0.2f);
    float last_v = 0, g = vr_characters[PLAIN].gravity * VR_DESCENT_GRAVITY;
    bool checked = false;
    for (int i = 0; i < 300; ++i) {
        step(&p, (VrInput){0, true, i == 0});
        float vup = -(p.vx * p.gx + p.vy * p.gy);
        if (i > 1 && last_v < -0.5f && !p.grounded) {
            CHECK(fabsf((last_v - vup) / VR_DT - g) < 0.5f, "falling with Cross held: accel %.2f, want %.1f", (last_v - vup) / VR_DT, g);
            checked = true;
        }
        last_v = vup;
        if (p.grounded && i > 5) break;
    }
    CHECK(checked, "never saw the fall");
}

static void test_no_double_jump(void)
{
    tunnel(0, 120, VT_SOLID);
    VrPlayer p;
    vr_player_spawn(&p, PLAIN, 5);
    settle(&p, 0.2f);
    float peak1 = 0;
    for (int i = 0; i < 300; ++i) {
        bool press = i == 0 || i == 40;
        step(&p, (VrInput){0, press, press});
        if (i == 40) CHECK(!(p.events & (EV_JUMP | EV_ABILITY)), "NOVA jumped twice");
        float h = height_above(&p);
        if (h > peak1) peak1 = h;
        if (p.grounded && i > 5) break;
    }
    /* and no runner has a second jump: the air abilities do other things */
    for (int c = 0; c < VR_CHARACTER_COUNT; ++c) {
        if (vr_characters[c].traits & (TR_GRAVITY | TR_DASH)) continue;
        tunnel(0, 120, VT_SOLID);
        vr_player_spawn(&p, c, 5);
        settle(&p, 0.2f);
        for (int k = 0; k < 400 && !p.grounded; ++k) step(&p, none());
        float base = height_above(&p);
        bool again = false;
        for (int i = 0; i < 300; ++i) {
            bool press = i == 0 || i == 40;
            step(&p, (VrInput){0, i < 30, press});
            if (i == 40 && (p.events & (EV_JUMP | EV_ABILITY))) again = true;
            if (p.grounded && i > 5) break;
        }
        CHECK(!again, "%s jumped twice", vr_characters[c].name);
        (void)base;
    }
}


/* ---- each runner's own trait ---- */

static float fall_speed(const VrPlayer *p) { return p->vx * p->gx + p->vy * p->gy; }

static void test_traits(void)
{
    VrPlayer p;
    /* Dasher gathers speed */
    tunnel(0, 120, VT_SOLID);
    vr_player_spawn(&p, who("Dasher"), 5);
    settle(&p, 0.5f);
    float early = p.vz;
    settle(&p, 3.5f);
    CHECK(p.vz > early + 1.0f, "Dasher doesn't build speed (%.1f then %.1f)", early, p.vz);
    printf("  Dasher: %.1f after half a second, %.1f after four\n", early, p.vz);
    /* ... and holding Cross falls slower */
    float fall[2];
    for (int held = 0; held < 2; ++held) {
        tunnel(0, 120, VT_SOLID);
        vr_player_spawn(&p, who("Dasher"), 5);
        settle(&p, 0.2f);
        float worst = 0;
        /* the same full jump both times; only whether Cross stays held for the fall differs */
        for (int i = 0; i < 300; ++i) { step(&p, (VrInput){0, held || i < 60, i == 0}); if (fall_speed(&p) > worst) worst = fall_speed(&p); if (p.grounded && i > 5) break; }
        fall[held] = worst;
    }
    CHECK(fall[1] < fall[0] - 0.5f, "Dasher holding Cross should fall slower (%.1f vs %.1f)", fall[1], fall[0]);

    /* Glider carries extra speed through a jump */
    tunnel(0, 120, VT_SOLID);
    vr_player_spawn(&p, who("Glider"), 5);
    p.vz = vr_characters[who("Glider")].run_speed;
    settle(&p, 0.3f);
    float top = 0;
    for (int i = 0; i < 200; ++i) { step(&p, (VrInput){0, true, i == 0}); if (p.vz > top) top = p.vz; if (p.grounded && i > 5) break; }
    CHECK(top > vr_characters[who("Glider")].run_speed * 1.1f, "Glider's jump didn't carry speed (%.1f)", top);

    /* Rabbit can't stay down, and Cross held bounces higher */
    float peaks[2];
    for (int held = 0; held < 2; ++held) {
        tunnel(0, 120, VT_SOLID);
        vr_player_spawn(&p, who("Rabbit"), 5);
        int grounded_steps = 0;
        float peak = 0;
        for (int i = 0; i < 240; ++i) {
            step(&p, (VrInput){0, held, false});
            grounded_steps += p.grounded;
            if (height_above(&p) > peak) peak = height_above(&p);
        }
        CHECK(grounded_steps < 24, "Rabbit stayed down %d of 240 steps", grounded_steps);
        peaks[held] = peak;
    }
    CHECK(peaks[1] > peaks[0] * 1.5f, "Rabbit's held bounce (%.2f) should beat a plain one (%.2f)", peaks[1], peaks[0]);
    printf("  Rabbit: bounces %.2f high, %.2f with Cross held\n", peaks[0], peaks[1]);

    /* Kid falls slowly, crosses Fracture tiles without cracking them, but pushing off one does */
    tunnel(0, 120, VT_SOLID);
    vr_player_spawn(&p, who("Kid"), 5);
    settle(&p, 0.2f);
    float worst = 0;
    for (int i = 0; i < 300; ++i) { step(&p, (VrInput){0, i < 30, i == 0}); if (fall_speed(&p) > worst) worst = fall_speed(&p); if (p.grounded && i > 5) break; }
    CHECK(worst <= 5.6f, "Kid fell at %.1f", worst);
    const char *light[2] = {"Kid", "Phantom"};
    for (int k = 0; k < 2; ++k) {
        tunnel(0, 120, VT_SOLID);
        for (int r = 8; r < 12; ++r) for (int c = 0; c < 5; ++c) set_tile(r, c, VT_FRACTURE);
        vr_player_spawn(&p, who(light[k]), 5);
        bool cracked = false, jumped = false;
        for (int i = 0; i < 400; ++i) {
            bool press = !jumped && vr_row_of(p.z) == 10 && p.grounded;
            if (press) jumped = true;
            step(&p, (VrInput){0, press, press});
            if (!jumped) for (int r = 8; r < 12; ++r) cracked |= vr_row(r)->timer[2] != 0;
            if (vr_row_of(p.z) > 14) break;
        }
        CHECK(!cracked, "%s cracked a Fracture tile by running over it", light[k]);
        bool after = vr_row(10)->timer[2] != 0 || vr_row(10)->kind[2] != VT_FRACTURE;
        CHECK(after == (k == 0), "%s jumping off a Fracture tile: cracked %d", light[k], after);
    }
    /* Kid's jumps grow in a chain */
    tunnel(0, 120, VT_SOLID);
    vr_player_spawn(&p, who("Kid"), 5);
    settle(&p, 0.3f);
    float chain[3] = {0};
    int jumps = 0;
    for (int i = 0; i < 1200 && jumps <= 3; ++i) {
        bool press = p.grounded;
        step(&p, (VrInput){0, true, press});
        if (p.events & EV_JUMP) ++jumps;
        if (jumps >= 1 && jumps <= 3 && height_above(&p) > chain[jumps - 1]) chain[jumps - 1] = height_above(&p);
    }
    CHECK(chain[2] > chain[0] + 0.3f, "Kid's third chained jump (%.2f) should beat the first (%.2f)", chain[2], chain[0]);
    printf("  Kid: falls at most %.1f; chained jumps peak %.2f, %.2f, %.2f\n", worst, chain[0], chain[1], chain[2]);

    /* Magnet, in the air, is drawn to a shard off to the side and takes it */
    int got[2];
    const char *mag[2] = {"Echo", "Magnet"};
    for (int k = 0; k < 2; ++k) {
        tunnel(0, 120, VT_SOLID);
        vr_row(13)->shard = 4; /* two tiles to the right of the middle */
        vr_player_spawn(&p, who(mag[k]), 5);
        p.vz = 10;
        got[k] = 0;
        for (int i = 0; i < 400; ++i) {
            bool press = vr_row_of(p.z) == 10 && p.grounded;
            step(&p, (VrInput){0, press, press});
            if (p.events & EV_SHARD) got[k] = 1;
        }
    }
    CHECK(!got[0] && got[1], "shard two tiles aside: plain %d, Magnet %d", got[0], got[1]);

    /* Architect bridges a three-row gap it runs at; five rows is too far. Corsair: three yes, four no. */
    struct { const char *name; int gap; bool crosses; } bridge[] = {
        {"Echo", 3, false}, {"Architect", 3, true}, {"Architect", 5, false}, {"Corsair", 3, true}, {"Corsair", 4, false},
    };
    for (unsigned k = 0; k < sizeof(bridge) / sizeof(bridge[0]); ++k) {
        tunnel(0, 120, VT_SOLID);
        for (int r = 12; r < 12 + bridge[k].gap; ++r) for (int c = 0; c < vr_cols(0); ++c) set_tile(r, c, VT_EMPTY);
        vr_player_spawn(&p, who(bridge[k].name), 5);
        p.vz = 10;
        for (int i = 0; i < 600 && !p.out; ++i) step(&p, none());
        bool crossed = !p.out && vr_row_of(p.z) > 12 + bridge[k].gap;
        CHECK(crossed == bridge[k].crosses, "%s at a %d-row gap without jumping: crossed %d", bridge[k].name, bridge[k].gap, crossed);
    }

    /* Pupil flips gravity in the air and lands on the ceiling */
    tunnel(0, 120, VT_SOLID);
    vr_player_spawn(&p, who("Pupil"), 5);
    settle(&p, 0.2f);
    for (int i = 0; i < 600; ++i) {
        bool press = i == 0 || i == 30;
        step(&p, (VrInput){0, press, press});
        if (i > 30 && p.grounded) break;
    }
    CHECK(p.grounded && p.gy > 0.99f, "Pupil should stand on the ceiling (g %.2f, %.2f)", p.gx, p.gy);
    /* ... and holding Cross at the top of a jump floats */
    tunnel(0, 120, VT_SOLID);
    vr_player_spawn(&p, who("Pupil"), 5);
    settle(&p, 0.2f);
    float air_hold = 0, air_tap = 0;
    for (int i = 0; i < 600; ++i) { step(&p, (VrInput){0, true, i == 0}); if (i > 3 && p.grounded) { air_hold = i * VR_DT; break; } }
    tunnel(0, 120, VT_SOLID);
    vr_player_spawn(&p, who("Pupil"), 5);
    settle(&p, 0.2f);
    for (int i = 0; i < 600; ++i) { step(&p, (VrInput){0, i < 28, i == 0}); if (i > 3 && p.grounded) { air_tap = i * VR_DT; break; } }
    CHECK(air_hold > air_tap + 0.6f, "Pupil floating: %.2f s in the air held, %.2f s not", air_hold, air_tap);

    /* Comet dashes at about twice its speed, and can stop the dash */
    tunnel(0, 120, VT_SOLID);
    vr_player_spawn(&p, who("Comet"), 5);
    p.vz = vr_characters[who("Comet")].run_speed;
    settle(&p, 0.2f);
    float fastest = 0, after_cancel = 99;
    for (int i = 0; i < 200; ++i) {
        bool press = i == 0 || i == 30 || i == 70;
        step(&p, (VrInput){0, i < 20, press});
        if (i > 30 && i < 70 && p.vz > fastest) fastest = p.vz;
        if (i == 72) after_cancel = p.vz;
    }
    float cr = vr_characters[who("Comet")].run_speed;
    CHECK(fastest > 1.8f * cr, "Comet's dash reached %.1f (run %.1f)", fastest, cr);
    CHECK(after_cancel <= 1.15f * cr, "Comet's dash didn't stop (%.1f)", after_cancel);

    /* on ice: Snowrunner grips, Frostblade races */
    float lat_after[2];
    const char *ice[2] = {"Dasher", "Snowrunner"};
    for (int k = 0; k < 2; ++k) {
        tunnel(0, 120, VT_CRYO);
        vr_player_spawn(&p, who(ice[k]), 5);
        p.support = VT_CRYO;
        for (int i = 0; i < 24; ++i) step(&p, (VrInput){1, false, false});
        lat_after[k] = p.vx * -p.gy + p.vy * p.gx;
    }
    CHECK(lat_after[1] > 2 * lat_after[0], "on ice after 0.2 s: Dasher %.1f sideways, Snowrunner %.1f", lat_after[0], lat_after[1]);
    tunnel(0, 120, VT_CRYO);
    vr_player_spawn(&p, who("Frostblade"), 5);
    settle(&p, 3);
    CHECK(p.vz > vr_characters[who("Frostblade")].run_speed * 1.1f, "Frostblade on ice runs %.1f", p.vz);
}

static void test_buffer_and_coyote(void)
{
    tunnel(0, 120, VT_SOLID);
    VrPlayer p;
    vr_player_spawn(&p, PLAIN, 5);
    settle(&p, 0.2f);
    step(&p, (VrInput){0, false, true}); /* jump */
    int landed_at = -1, jumped_again = -1;
    for (int i = 0; i < 300 && jumped_again < 0; ++i) {
        float h = height_above(&p);
        float vup = -(p.vx * p.gx + p.vy * p.gy);
        bool press = landed_at < 0 && vup < 0 && h < 0.12f && h > 0.02f; /* just before landing */
        step(&p, (VrInput){0, press, press});
        if (press) landed_at = i;
        if (p.events & EV_JUMP && landed_at >= 0) jumped_again = i;
    }
    CHECK(jumped_again >= 0 && jumped_again - landed_at < 14, "buffered jump didn't fire on landing (pressed %d, fired %d)", landed_at, jumped_again);

    /* coyote: run off the end of the floor, press a moment later */
    tunnel(0, 60, VT_SOLID);
    for (int r = 8; r < 60; ++r) for (int c = 0; c < vr_cols(0); ++c) set_tile(r, c, VT_EMPTY);
    for (int r = 11; r < 60; ++r) for (int c = 0; c < vr_cols(0); ++c) set_tile(r, c, VT_SOLID);
    vr_player_spawn(&p, PLAIN, 5);
    p.vz = 10;
    int off = -1;
    bool jumped = false;
    for (int i = 0; i < 400; ++i) {
        bool press = off >= 0 && i == off + 5;
        step(&p, (VrInput){0, press, press});
        if (off < 0 && !p.grounded) off = i;
        if (press) jumped = p.events & EV_JUMP;
    }
    CHECK(jumped, "coyote jump 5 steps after leaving the edge didn't fire");
}

static void test_lateral(void)
{
    tunnel(0, 200, VT_SOLID);
    VrPlayer p;
    vr_player_spawn(&p, PLAIN, 5);
    settle(&p, 0.2f);
    float x0 = p.x;
    int steps = 0;
    while (steps < 120) {
        step(&p, (VrInput){1, false, false});
        ++steps;
        float vlat = p.vx * -p.gy + p.vy * p.gx;
        if (vlat >= vr_characters[PLAIN].lat_max - 0.01f) break;
    }
    CHECK(steps * VR_DT < 0.3f, "reaching top sideways speed took %.2fs", steps * VR_DT);
    CHECK(p.x > x0, "moving right didn't move +x on the floor");
    /* letting go stops quickly on normal ground */
    int stop = 0;
    while (stop < 120) {
        step(&p, none());
        ++stop;
        if (fabsf(p.vx) < 0.01f) break;
    }
    CHECK(stop * VR_DT < 0.3f, "stopping took %.2fs", stop * VR_DT);
    /* ...and slowly on Cryo */
    tunnel(0, 200, VT_CRYO);
    vr_player_spawn(&p, PLAIN, 5);
    p.support = VT_CRYO;
    step(&p, none());
    p.vx = vr_characters[PLAIN].lat_max;
    int slide = 0;
    while (slide < 600) {
        step(&p, none());
        ++slide;
        if (fabsf(p.vx) < 0.01f || p.shifts) break;
    }
    CHECK(slide > 3 * stop, "Cryo should slide much longer (%d vs %d steps)", slide, stop);
}

/* Holding right runs all the way round: gravity steps face by face. */
static void test_circumference(void)
{
    vr_shapes_init();
    for (int shape = 0; shape < VR_SHAPE_COUNT; ++shape) {
        tunnel(shape, 400, VT_SOLID);
        VrPlayer p;
        vr_player_spawn(&p, PLAIN, 5);
        settle(&p, 0.2f);
        int sides = vr_shapes[shape].sides, expect = 0, visits = 0;
        float vz_before = 0;
        bool ok = true;
        for (int i = 0; i < 120 * 60 && visits < sides + 1; ++i) {
            vz_before = p.vz;
            step(&p, (VrInput){1, false, false});
            if (p.events & EV_SHIFT) {
                expect = (expect + 1) % sides;
                if (p.face != expect) { ok = false; printf("  shape %d: shifted to face %d, expected %d\n", shape, p.face, expect); break; }
                float ox, oy, tx, ty;
                vr_face_frame(shape, p.face, &ox, &oy, &tx, &ty);
                if (fabsf(p.gx - ox) > 1e-4f || fabsf(p.gy - oy) > 1e-4f) ok = false;
                if (fabsf(p.vz - vz_before) > 0.2f) { ok = false; printf("  shape %d: forward speed %.2f -> %.2f in a shift\n", shape, vz_before, p.vz); }
                ++visits;
            }
            if (p.out) { ok = false; printf("  shape %d: fell out at face %d\n", shape, p.face); break; }
            if (p.z > 390 * VR_ROW_LEN) break;
        }
        CHECK(ok && visits >= sides, "shape %d (%d sides): full circle failed, %d shifts", shape, sides, visits);
        /* and back the other way */
        tunnel(shape, 400, VT_SOLID);
        vr_player_spawn(&p, PLAIN, 5);
        settle(&p, 0.2f);
        int left_shifts = 0;
        for (int i = 0; i < 120 * 20 && !p.out; ++i) {
            step(&p, (VrInput){-1, false, false});
            if (p.events & EV_SHIFT) {
                ++left_shifts;
                if (left_shifts == 1) CHECK(p.face == sides - 1, "shape %d: moving left reached face %d", shape, p.face);
            }
            if (left_shifts >= 2) break;
        }
        CHECK(left_shifts >= 2 && !p.out, "shape %d: couldn't run left round", shape);
    }
}

static void test_no_shift_without_contact(void)
{
    /* input alone never turns gravity: jumping, wiggling in the middle */
    tunnel(0, 200, VT_SOLID);
    VrPlayer p;
    vr_player_spawn(&p, PLAIN, 5);
    for (int i = 0; i < 600; ++i) {
        float lat = (i / 30) % 2 ? 0.6f : -0.6f;
        bool press = i % 90 == 0;
        step(&p, (VrInput){lat, press, press});
    }
    CHECK(p.shifts == 0, "gravity turned %u times without touching a wall", p.shifts);

    /* a hole on the wall where you'd step: no turn, you fall out */
    vr_shapes_init();
    tunnel(3, 200, VT_SOLID); /* octagon: 3 tiles a face */
    for (int r = 0; r < 100; ++r) { set_tile(r, 3, VT_EMPTY); set_tile(r, 4, VT_EMPTY); set_tile(r, 5, VT_EMPTY); }
    vr_player_spawn(&p, PLAIN, 5);
    for (int i = 0; i < 600 && !p.failed; ++i) step(&p, (VrInput){1, false, false});
    CHECK(p.shifts == 0 && p.failed, "walked into a hole wall: shifts %u, failed %d", p.shifts, p.failed);
}

static void test_air_recovery(void)
{
    /* octagon: the floor's right tile is a hole, the next face is solid.
     * Jump right: you land on the wall, which becomes the floor. */
    vr_shapes_init();
    tunnel(3, 200, VT_SOLID);
    for (int r = 0; r < 100; ++r) set_tile(r, 2, VT_EMPTY);
    VrPlayer p;
    vr_player_spawn(&p, PLAIN, 5);
    settle(&p, 0.2f);
    bool landed_on_wall = false;
    for (int i = 0; i < 600 && !p.out; ++i) {
        step(&p, (VrInput){1, i < 30, i == 0});
        if (p.grounded && p.face == 1) { landed_on_wall = true; break; }
    }
    CHECK(landed_on_wall && !p.out, "jumping across the hole onto the next face failed (face %d, out %d)", p.face, p.out);
}

static void test_holes_and_shadow(void)
{
    tunnel(0, 100, VT_SOLID);
    for (int r = 10; r < 14; ++r) for (int c = 0; c < vr_cols(0); ++c) set_tile(r, c, VT_EMPTY);
    VrPlayer p;
    vr_player_spawn(&p, PLAIN, 5);
    p.vz = 10;
    CHECK(vr_shadow(&p, NULL, NULL, NULL, NULL), "no shadow on solid floor");
    bool hid = false, failed = false;
    float fail_time = 0;
    for (int i = 0; i < 600; ++i) {
        step(&p, none());
        int row = vr_row_of(p.z);
        if (row >= 10 && row < 14 && !vr_shadow(&p, NULL, NULL, NULL, NULL)) hid = true;
        if (row >= 10 && row < 14 && vr_shadow(&p, NULL, NULL, NULL, NULL) && !p.out) {
            int face; float u;
            vr_shadow(&p, &face, &u, NULL, NULL);
            CHECK(face != 0, "shadow drawn on the floor over a hole");
        }
        if (p.out && !fail_time) fail_time = i * VR_DT;
        if (p.failed) { failed = true; CHECK(i * VR_DT - fail_time < 1.0f, "recovery window too long"); break; }
    }
    CHECK(hid, "shadow stayed over the hole");
    CHECK(failed, "fell through a 4-row hole without failing");
    /* recovery puts you back on safe ground */
    vr_player_recover(&p);
    CHECK(!p.out && !p.failed && vr_row_of(p.z) < 10, "recover went to row %d", vr_row_of(p.z));
    settle(&p, 0.1f);
    CHECK(p.grounded, "not standing after recovery");
}

static int transition_shape(int row)
{
    static const int order[] = {0, 1, 3, 5, 2, 7, 4, 6, 0};
    return order[(row / 40) % 9];
}

static void test_transition(void)
{
    /* square to pentagon to octagon and on, from several lateral spots */
    vr_shapes_init();
    for (int start = -2; start <= 2; ++start) {
        tunnel(0, 0, VT_SOLID);
        tun_shape_of = transition_shape;
        VrPlayer p;
        vr_player_spawn(&p, PLAIN, 5);
        float ox, oy, tx, ty;
        vr_face_frame(0, 0, &ox, &oy, &tx, &ty);
        p.x += tx * start * 1.1f; p.y += ty * start * 1.1f;
        settle(&p, 0.3f);
        float gx = p.gx, gy = p.gy;
        bool ok = true;
        for (int i = 0; i < 120 * 30 && p.z < 380 * VR_ROW_LEN; ++i) {
            float vz = p.vz;
            int shape = p.shape;
            step(&p, none());
            if (p.shape != shape) {
                if (fabsf(p.vz - vz) > 0.2f) { ok = false; printf("  transition changed forward speed %.2f -> %.2f\n", vz, p.vz); }
                if (!(p.events & EV_SHIFT) && (p.gx != gx || p.gy != gy)) ok = false;
            }
            gx = p.gx; gy = p.gy;
            if (p.out) { ok = false; printf("  fell out at a transition, start %d, row %d\n", start, vr_row_of(p.z)); break; }
        }
        CHECK(ok, "transitions from lateral start %d", start);
    }
}

static void test_fracture(void)
{
    tunnel(0, 100, VT_SOLID);
    for (int r = 6; r < 30; ++r) for (int c = 0; c < vr_cols(0); ++c) set_tile(r, c, VT_FRACTURE);
    VrPlayer p;
    vr_player_spawn(&p, PLAIN, 5);
    p.vz = 10;
    int collapsed = 0;
    for (int i = 0; i < 240; ++i) { /* 2 seconds of running over it */
        step(&p, none());
        if (i & 1) vr_tiles_update();
    }
    for (int r = 6; r < 30; ++r) for (int c = 0; c < vr_cols(0); ++c) collapsed += vr_tile(r, c) != VT_FRACTURE;
    CHECK(collapsed > 10, "only %d Fracture tiles collapsed", collapsed);
    CHECK(!p.out, "running steadily over Fracture should be survivable");
    /* standing still on one is not */
    tunnel(0, 100, VT_FRACTURE);
    vr_player_spawn(&p, PLAIN, 5);
    for (int i = 0; i < 360 && !p.out; ++i) {
        p.vz = 0; p.z = 5;
        step(&p, none());
        if (i & 1) vr_tiles_update();
    }
    CHECK(p.out, "standing on Fracture never fell");
}

static void test_ramp(void)
{
    tunnel(0, 100, VT_SOLID);
    for (int c = 0; c < vr_cols(0); ++c) set_tile(10, c, VT_RAMP);
    for (int r = 11; r < 14; ++r) for (int c = 0; c < vr_cols(0); ++c) set_tile(r, c, VT_EMPTY);
    float worst = 1e9f;
    for (int ch = 0; ch < VR_CHARACTER_COUNT; ++ch) {
        VrPlayer p;
        vr_player_spawn(&p, ch, 5);
        p.vz = vr_characters[ch].run_speed;
        bool launched = false;
        float left = 0;
        for (int i = 0; i < 600; ++i) {
            step(&p, none());
            if (p.events & EV_LAUNCH) { launched = true; left = p.z; }
            if (launched && (p.grounded || p.out)) break;
        }
        float reach = p.z - left;
        if (reach < worst) worst = reach;
        CHECK(launched, "%s: no launch off the ramp", vr_characters[ch].name);
    }
    printf("  ramp launch without jumping carries at least %.1f units\n", worst);
    /* jumping at the top of the slope */
    float worst_jump = 1e9f;
    for (int ch = 0; ch < VR_CHARACTER_COUNT; ++ch) {
        tunnel(0, 100, VT_SOLID);
        for (int c = 0; c < vr_cols(0); ++c) set_tile(10, c, VT_RAMP);
        for (int r = 11; r < 16; ++r) for (int c = 0; c < vr_cols(0); ++c) set_tile(r, c, VT_EMPTY);
        VrPlayer p;
        vr_player_spawn(&p, ch, 5);
        p.vz = vr_characters[ch].run_speed;
        float ramp_end = 11 * VR_ROW_LEN;
        bool pressed = false;
        for (int i = 0; i < 600; ++i) {
            bool press = !pressed && p.z > ramp_end - 0.3f;
            if (press) pressed = true;
            step(&p, (VrInput){0, true, press});
            if (pressed && (p.grounded || p.out) && p.z > ramp_end) break;
        }
        if (p.z - ramp_end < worst_jump) worst_jump = p.z - ramp_end;
    }
    printf("  jumping at the top of a slope carries at least %.1f units\n", worst_jump);
    min_ramp_distance = worst_jump;
}

static void test_boxes(void)
{
    tunnel(0, 100, VT_SOLID);
    VrRow *r = vr_row(12);
    r->box_col[0] = 2; /* the middle of the floor */
    r->box_h[0] = 18;
    /* run into it: bump */
    VrPlayer p;
    vr_player_spawn(&p, PLAIN, 5);
    p.vz = 10;
    bool bumped = false;
    for (int i = 0; i < 400; ++i) { step(&p, none()); if (p.events & EV_BUMP) bumped = true; }
    CHECK(bumped && vr_row_of(p.z) < 12, "running into a prism should stop you (row %d)", vr_row_of(p.z));
    /* every character gets past the tallest route prism by jumping, over or onto it */
    for (int ch = 0; ch < VR_CHARACTER_COUNT; ++ch) {
        tunnel(0, 100, VT_SOLID);
        r = vr_row(12); r->box_col[0] = 2; r->box_h[0] = 18;
        vr_player_spawn(&p, ch, 5);
        p.vz = vr_characters[ch].run_speed;
        bool on_top = false, bump = false;
        for (int i = 0; i < 600; ++i) {
            float zfront = 12 * VR_ROW_LEN + 0.3f;
            bool press = p.z > zfront - 4.0f && p.grounded && p.z < zfront;
            bool held = true;
            /* Rabbit bounces low until the landing before the prism, then holds for a high one */
            if (vr_characters[ch].traits & TR_BOUNCE) { held = p.z > zfront - 6.0f && p.z < zfront + 2.0f; press = false; }
            step(&p, (VrInput){0, held, press});
            if (p.grounded && height_above(&p) > 1.7f) on_top = true;
            if (p.events & EV_BUMP) bump = true;
        }
        CHECK(!bump && vr_row_of(p.z) > 13, "%s can't get past a 1.8 prism", vr_characters[ch].name);
        (void)on_top;
    }
    /* and a well-timed jump lands on its top, which is a floor like any other */
    bool on_top = false;
    for (float lead = 0.5f; lead < 4 && !on_top; lead += 0.25f)
        for (int hold = 4; hold <= 40 && !on_top; hold += 4) {
            tunnel(0, 100, VT_SOLID);
            r = vr_row(12); r->box_col[0] = 2; r->box_h[0] = 10;
            vr_player_spawn(&p, PLAIN, 5);
            p.vz = 10;
            int pressed_at = -1;
            for (int i = 0; i < 400; ++i) {
                float zfront = 12 * VR_ROW_LEN + 0.3f;
                bool press = pressed_at < 0 && p.z > zfront - lead;
                if (press) pressed_at = i;
                step(&p, (VrInput){0, pressed_at >= 0 && i - pressed_at < hold, press});
                if (p.grounded && height_above(&p) > 0.9f) on_top = true;
            }
        }
    CHECK(on_top, "never stood on a 1.0 prism");
}

static void test_determinism(void)
{
    VrPlayer a, b;
    for (int pass = 0; pass < 2; ++pass) {
        tun_on = false;
        vr_begin_endless(1234, 0);
        vr_build_to(200);
        VrPlayer *p = pass ? &b : &a;
        vr_player_spawn(p, 5, 5);
        for (int i = 0; i < 120 * 10; ++i) {
            if (i % 2 == 0) vr_tiles_update();
            vr_build_to(vr_row_of(p->z) + VR_VIEW_ROWS);
            float lat = sinf(i * 0.01f);
            bool press = i % 70 == 0;
            step(p, (VrInput){lat, (i % 70) < 20, press});
        }
    }
    CHECK(!memcmp(&a, &b, sizeof(a)), "same seed and input gave different runs");
}

/* ---- part 2: reachability ---- */

enum { SUB = 4, MAXS = VR_MAX_COLS * SUB, WIN = 8 };
static int lat_sub_steps(int shape) /* sideways sub-cells the slowest runner covers in a row */
{
    float w = vr_shapes[shape].tile_width / SUB;
    return (int)floorf(min_lat_per_row * 0.85f / w);
}
static int jump_rows, ramp_rows;

/* 0 nothing, 1 floor, 2 a prism's top */
static int standable(int row, int sub)
{
    VrRow *r = vr_row(row);
    if (!r) return 0;
    int col = sub / SUB;
    for (int b = 0; b < 2; ++b) if (r->box_col[b] == col) return r->box_h[b] <= 18 ? 2 : 0;
    return vr_tile_solid(r->kind[col]) ? 1 : 0;
}

static int map_sub(int from_shape, int to_shape, int sub)
{
    if (from_shape == to_shape) return sub;
    const VrShape *s = &vr_shapes[from_shape];
    int col = sub / SUB, face = col / s->per_face, t = col % s->per_face;
    float u = -s->face_width * 0.5f + (t + (sub % SUB + 0.5f) / SUB) * s->tile_width, x, y;
    vr_face_point(from_shape, face, u, 0.5f, &x, &y);
    int f2;
    float u2;
    int col2 = vr_column_at(to_shape, x, y, &f2, &u2);
    const VrShape *s2 = &vr_shapes[to_shape];
    float frac = (u2 + s2->face_width * 0.5f) / s2->tile_width - (col2 % s2->per_face);
    int k = (int)(frac * SUB);
    if (k < 0) k = 0;
    if (k >= SUB) k = SUB - 1;
    return col2 * SUB + k;
}

static void dump(int from, int to)
{
    static const char glyph[VT_KIND_COUNT] = {'.', '#', 'f', 'i', '>', '<', 'l', 'r', '*', 'b', '/', 'x'};
    for (int row = from; row <= to; ++row) {
        VrRow *r = vr_row(row);
        if (!r) continue;
        printf("    %5d s%-2d seg%-3d ", row, r->shape, r->segment);
        for (int c = 0; c < vr_cols(r->shape); ++c) {
            char g = glyph[r->kind[c]];
            if (r->box_col[0] == c || r->box_col[1] == c) g = 'B';
            putchar(g);
        }
        putchar('\n');
    }
}

/* Walk rows [0, last): returns the first row where every route has died, or -1. */
static int walk(int last, int start_col, int *dead_segment)
{
    static uint8_t entry[WIN][MAXS];
    memset(entry, 0, sizeof(entry));
    VrRow *r0 = vr_row(0);
    for (int k = 0; k < SUB; ++k) entry[0][start_col * SUB + k] = 1;
    int alive_until = 0;
    for (int row = 0; row < last; ++row) {
        vr_build_to(row + 48);
        VrRow *r = vr_row(row);
        if (!r) return row;
        int n = vr_cols(r->shape) * SUB;
        uint8_t *e = entry[row % WIN];
        uint8_t during[MAXS] = {0};
        int any = 0;
        for (int s = 0; s < n; ++s) if (e[s] && standable(row, s)) { during[s] = 1; any = 1; }
        /* sideways within the row, over standable ground */
        int reach = lat_sub_steps(r->shape);
        for (int step = 0; step < reach; ++step) {
            uint8_t next[MAXS];
            memcpy(next, during, sizeof(next));
            for (int s = 0; s < n; ++s) {
                if (!during[s]) continue;
                int kind = standable(row, s);
                for (int d = -1; d <= 1; d += 2) {
                    int t = (s + d + n) % n, tk = standable(row, t);
                    if (tk == 1 || (tk == 2 && kind == 2)) next[t] = 1;
                }
            }
            memcpy(during, next, sizeof(next));
        }
        if (any) alive_until = row;
        else if (row - alive_until > jump_rows + 1 && row > 0) { if (dead_segment) *dead_segment = r->segment; return row; }
        /* forward onto the next row, and jumps */
        for (int s = 0; s < n; ++s) {
            if (!during[s]) continue;
            VrRow *nr = vr_row(row + 1);
            if (!nr) continue;
            int t = map_sub(r->shape, nr->shape, s);
            if (standable(row + 1, t) == 1) entry[(row + 1) % WIN][t] = 1;
            int kmax = r->kind[s / SUB] == VT_RAMP ? ramp_rows : jump_rows;
            for (int k = 1; k <= kmax; ++k) {
                VrRow *jr = vr_row(row + k);
                if (!jr) break;
                int m = vr_cols(jr->shape) * SUB, c = map_sub(r->shape, jr->shape, s);
                int air = lat_sub_steps(jr->shape) * k;
                for (int d = -air; d <= air; ++d) {
                    int t2 = ((c + d) % m + m) % m;
                    if (standable(row + k, t2)) entry[(row + k) % WIN][t2] = 1;
                }
            }
        }
        memset(entry[row % WIN], 0, MAXS);
    }
    (void)r0;
    return -1;
}

static int seg_tier_count[4][TIER_COUNT];
static int last_segments[16], seg_hist_n, repeat_failures, recovery_failures;
static int prev_tier = -1, prev_prev_tier = -1, prev_seg = -1;
static void on_segment(int segment, int first_row, int rows, int tier)
{
    float m = first_row * VR_ROW_LEN;
    int band = m < 250 ? 0 : m < 750 ? 1 : m < 1500 ? 2 : 3;
    if (segment >= 4) ++seg_tier_count[band][tier];
    for (int i = 0; i < seg_hist_n && i < 8; ++i)
        if (segment >= 4 && last_segments[(seg_hist_n - 1 - i) % 16] == segment) ++repeat_failures;
    if (segment >= 4) last_segments[seg_hist_n++ % 16] = segment;
    if (prev_tier == TIER_EXPERT && segment >= 4 && vr_builder.endless) ++recovery_failures;
    (void)rows; (void)prev_prev_tier; (void)prev_seg;
    prev_prev_tier = prev_tier;
    prev_tier = segment >= 4 ? tier : -1;
}

static void test_endless(void)
{
    tun_on = false;
    jump_rows = (int)floorf(min_jump_distance / VR_ROW_LEN);
    ramp_rows = (int)floorf(min_ramp_distance / VR_ROW_LEN) + 1; /* measured from the slope's own row */
    if (ramp_rows < jump_rows) ramp_rows = jump_rows;
    printf("  checker uses: a jump reaches %d rows on, a ramp %d, sideways %.2f units a row\n", jump_rows, ramp_rows, min_lat_per_row * 0.85f);
    CHECK(vr_segment_count >= 100, "only %d designed segments", vr_segment_count);
    vr_on_segment = on_segment;
    int broken = 0;
    int seeds = 60, rows = 1600; /* 4 km each */
    long per_seg_fail[256] = {0};
    for (int seed = 1; seed <= seeds; ++seed) {
        vr_begin_endless((uint32_t)seed * 2654435761u, seed % 8);
        seg_hist_n = 0; prev_tier = -1;
        int dead_seg = -1;
        int dead = walk(rows, vr_builder.path, &dead_seg);
        if (dead >= 0) {
            ++broken;
            if (dead_seg >= 0) ++per_seg_fail[dead_seg];
            if (broken <= 8) printf("  seed %d: route dies at row %d (%.0f m) in segment %d (%s)\n", seed, dead, dead * VR_ROW_LEN,
                                   dead_seg, vr_pattern_names[vr_segments[dead_seg].pattern]);
            if (broken <= 4) dump(dead - 12, dead);
        }
    }
    CHECK(broken == 0, "%d of %d endless seeds have no route", broken, seeds);
    CHECK(repeat_failures == 0, "%d segments repeated within 8 placements", repeat_failures);
    CHECK(recovery_failures == 0, "%d expert segments not followed by recovery", recovery_failures);
    static const char *const band_names[] = {"0-250 m", "250-750 m", "750-1500 m", "1500+ m"};
    for (int b = 0; b < 4; ++b) {
        int total = 0, w[TIER_COUNT];
        for (int t = 0; t < TIER_COUNT; ++t) total += seg_tier_count[b][t];
        vr_band_weights(b == 0 ? 0 : b == 1 ? 300 : b == 2 ? 800 : 2000, w);
        printf("  %-10s %5d segments:", band_names[b], total);
        for (int t = 0; t < TIER_COUNT; ++t) {
            float got = total ? 100.0f * seg_tier_count[b][t] / total : 0;
            printf(" %4.0f%% (want %d)", got, w[t]);
            CHECK(total < 50 || fabsf(got - w[t]) < 9, "band %s tier %d: %.0f%% vs %d%%", band_names[b], t, got, w[t]);
        }
        printf("\n");
    }
    vr_on_segment = NULL;
}

static void test_campaign(void)
{
    int bad = 0;
    for (int l = 0; l < VR_LEVEL_COUNT; ++l) {
        const VrLevel *lv = &vr_levels[l];
        CHECK(lv->rows >= 60 && lv->rows <= 180, "level %d length %d", l, lv->rows);
        vr_begin_level(l);
        int dead_seg = -1;
        int dead = walk(lv->rows + 40, vr_builder.path, &dead_seg);
        if (dead >= 0) {
            ++bad;
            printf("  level %d %s: route dies at row %d in segment %d (%s)\n", l + 1, lv->name, dead, dead_seg,
                   dead_seg >= 0 ? vr_pattern_names[vr_segments[dead_seg].pattern] : "?");
        }
        CHECK(vr_builder.finished, "level %d never built its finish", l + 1);
        CHECK(vr_builder.length <= lv->rows + 60, "level %d finish at %d, planned %d", l + 1, vr_builder.length, lv->rows);
    }
    CHECK(bad == 0, "%d campaign levels have no route", bad);
    /* the same level builds the same way every time */
    vr_begin_level(17); vr_build_to(90);
    uint8_t a[90][VR_MAX_COLS];
    for (int i = 0; i < 90; ++i) memcpy(a[i], vr_row(i)->kind, VR_MAX_COLS);
    vr_begin_level(17); vr_build_to(90);
    int same = 1;
    for (int i = 0; i < 90; ++i) same &= !memcmp(a[i], vr_row(i)->kind, VR_MAX_COLS);
    CHECK(same, "level 18 isn't fixed");
}

int main(void)
{
    vr_shapes_init();
    printf("shapes:\n");
    for (int i = 0; i < VR_SHAPE_COUNT; ++i) {
        const VrShape *s = &vr_shapes[i];
        printf("  %2d sides x %d tiles, diameter %.1f, tile %.2f wide\n", s->sides, s->per_face, 2 * s->apothem, s->tile_width);
        CHECK(s->tile_width >= 1.49f && s->tile_width <= 2.51f, "shape %d tile width %.2f", i, s->tile_width);
        CHECK(2 * s->apothem >= 10 && 2 * s->apothem <= 16, "shape %d diameter", i);
        CHECK(vr_cols(i) <= VR_MAX_COLS, "shape %d too many columns", i);
    }
    printf("characters:\n");
    test_characters();
    test_no_lift_when_falling();
    test_no_double_jump();
    test_traits();
    test_buffer_and_coyote();
    test_lateral();
    test_circumference();
    test_no_shift_without_contact();
    test_air_recovery();
    test_holes_and_shadow();
    test_transition();
    test_fracture();
    test_ramp();
    test_boxes();
    test_determinism();
    printf("Beyond the Rim:\n");
    test_endless();
    printf("Starway Expedition:\n");
    test_campaign();
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
