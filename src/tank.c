#include "arcade.h"
#include "arena_grid.h"
#include <math.h>
#include <pspctrl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum {
    FIELD_W = 3300, FIELD_H = 2400, PILOTS = 8, TARGETS = 264, SHOTS = 192
};

typedef enum {
    REGEN, MAX_HEALTH, BODY_DAMAGE, BULLET_SPEED, PENETRATION, BULLET_DAMAGE, RELOAD,
    MOVE_SPEED, BULLET_RANGE, STAT_COUNT
} Stat;
enum { STAT_CAP = 7 };

typedef struct { float x, y; } Point;
typedef struct {
    Point pos, vel;
    float aim;
    int hp, cooldown, body_cooldown, hit_delay, recovery;
    unsigned score, build;
    uint8_t stats[STAT_COUNT];
} Tank;
typedef struct {
    Point pos;
    float angle;
    int hp, delay;
    unsigned kind;
} Target;
typedef struct {
    Point pos, vel;
    int life, power;
    unsigned owner, mode;
    unsigned pierces;
    uint32_t hit[(PILOTS + TARGETS + 31) / 32];
} Shot;
typedef enum {
    SINGLE, FLARE, OPPOSED, PAIR, AUTO, LONG, TRAP, RIG_QUAD, TRI_REAR, DOUBLE_PAIR, RIG_SIDE,
    RIG_STACK, DRONES, RIG_FAN, SHELL, HEAVY, NESTED, WIDE, AUTO_STACK, FIVE, RIBBED,
    REAR_PAIR, REAR_FIVE, DRONE, TILE_HULL, SIDE_PAIR, QUAD_DRONE, RIG_CARGO, EIGHT, CROSS,
    SIX, REAR_TRAP, STAR_DRONE, TRI_FLARE, TRIPLE, TRI_TRAP, AUTO_TRAP, WIDE_TRAP,
    GEAR, SPIKES, TAPER
} Profile;
typedef struct {
    const char *name, *note;
    int hp, delay, power;
    float speed;
    Profile profile;
    unsigned unlock;
} Build;

enum { BOLT, SEEKER, MINE, TURRET };
typedef struct { int angle, offset, length, width; unsigned mode; } Port;
typedef struct { unsigned count; Port ports[8]; } Rig;
#define P(angle, offset, length, width) {angle, offset, length, width, BOLT}
#define Q(angle, length, width, mode) {angle, 0, length, width, mode}
static const Rig rigs[] = {
    [SINGLE] = {1, {P(0,0,23,6)}},
    [FLARE] = {1, {P(0,0,27,9)}},
    [OPPOSED] = {2, {P(0,0,23,5), P(180,0,23,5)}},
    [PAIR] = {2, {P(0,-6,25,4), P(0,6,25,4)}},
    [AUTO] = {1, {Q(0,22,5,TURRET)}},
    [LONG] = {1, {P(0,0,33,5)}},
    [TRAP] = {1, {Q(0,25,7,MINE)}},
    [RIG_QUAD] = {4, {P(0,0,22,5), P(90,0,22,5), P(180,0,22,5), P(270,0,22,5)}},
    [TRI_REAR] = {3, {P(0,0,24,5), P(148,0,21,5), P(212,0,21,5)}},
    [DOUBLE_PAIR] = {4, {P(0,-6,24,4), P(0,6,24,4), P(180,-6,24,4), P(180,6,24,4)}},
    [RIG_SIDE] = {2, {P(90,0,25,7), P(270,0,25,7)}},
    [RIG_STACK] = {4, {P(0,-8,19,3), P(0,-3,25,3), P(0,3,25,3), P(0,8,19,3)}},
    [DRONES] = {3, {Q(0,22,5,SEEKER), Q(120,24,6,SEEKER), Q(240,24,6,SEEKER)}},
    [RIG_FAN] = {3, {P(-40,0,22,5), P(0,0,24,5), P(40,0,22,5)}},
    [SHELL] = {1, {P(0,0,16,4)}},
    [HEAVY] = {1, {P(0,0,28,10)}},
    [NESTED] = {3, {P(0,-4,23,4), P(0,0,30,5), P(0,4,23,4)}},
    [WIDE] = {7, {P(-75,0,19,3), P(-50,0,21,3), P(-25,0,23,3), P(0,0,25,4),
                  P(25,0,23,3), P(50,0,21,3), P(75,0,19,3)}},
    [AUTO_STACK] = {5, {P(0,-8,19,3), P(0,-3,25,3), P(0,3,25,3),
                        P(0,8,19,3), Q(180,19,5,TURRET)}},
    [FIVE] = {5, {P(-54,0,20,4), P(-27,0,22,4), P(0,0,25,5), P(27,0,22,4), P(54,0,20,4)}},
    [RIBBED] = {1, {P(0,0,31,6)}},
    [REAR_PAIR] = {3, {P(0,-6,24,4), P(0,6,24,4), P(180,0,24,7)}},
    [REAR_FIVE] = {5, {P(0,0,24,5), P(137,0,20,4), P(160,0,23,4), P(200,0,23,4), P(223,0,20,4)}},
    [DRONE] = {1, {Q(0,27,8,SEEKER)}},
    [TILE_HULL] = {2, {Q(90,23,6,SEEKER), Q(270,23,6,SEEKER)}},
    [SIDE_PAIR] = {4, {P(90,-5,23,4), P(90,5,23,4), P(270,-5,23,4), P(270,5,23,4)}},
    [QUAD_DRONE] = {4, {Q(0,22,6,SEEKER), Q(90,22,6,SEEKER), Q(180,22,6,SEEKER), Q(270,22,6,SEEKER)}},
    [RIG_CARGO] = {2, {P(0,0,27,9), P(180,0,21,6)}},
    [EIGHT] = {8, {P(0,0,22,4), P(45,0,22,4), P(90,0,22,4), P(135,0,22,4),
                   P(180,0,22,4), P(225,0,22,4), P(270,0,22,4), P(315,0,22,4)}},
    [CROSS] = {5, {P(0,0,23,5), P(90,0,21,4), P(145,0,21,4), P(215,0,21,4), P(270,0,21,4)}},
    [SIX] = {6, {P(0,-5,23,4), P(0,5,23,4), P(120,-5,23,4), P(120,5,23,4),
                 P(240,-5,23,4), P(240,5,23,4)}},
    [REAR_TRAP] = {3, {P(0,-5,23,4), P(0,5,23,4), Q(180,25,7,MINE)}},
    [STAR_DRONE] = {5, {Q(0,23,4,SEEKER), Q(72,23,4,SEEKER), Q(144,23,4,SEEKER),
                        Q(216,23,4,SEEKER), Q(288,23,4,SEEKER)}},
    [TRI_FLARE] = {3, {P(0,0,23,6), P(120,0,23,6), P(240,0,23,6)}},
    [TRIPLE] = {3, {P(0,-7,23,4), P(0,0,26,4), P(0,7,23,4)}},
    [TRI_TRAP] = {3, {Q(0,23,6,MINE), Q(120,24,6,MINE), Q(240,24,6,MINE)}},
    [AUTO_TRAP] = {2, {Q(0,25,7,MINE), Q(180,20,4,TURRET)}},
    [WIDE_TRAP] = {1, {Q(0,28,10,MINE)}},
    [GEAR] = {0, {{0}}},
    [SPIKES] = {0, {{0}}},
    [TAPER] = {1, {P(0,0,32,8)}}
};
#undef P
#undef Q

typedef enum {
    CADET,
    PULSE,
    DUAL,
    FORK,
    SENTRY,
    LANCER,
    TRAPPER,
    QUAD,
    TRI,
    DOUBLE,
    SIDE,
    STACK,
    ORBIT,
    FAN,
    BATTERY,
    ARMOR,
    SCOPE,
    ANCHOR,
    CASCADE,
    FLUX,
    SQUALL,
    AUTOFORK,
    PETAL,
    RAIL,
    RIPTIDE,
    THRUST,
    AFTERBURN,
    SLIP,
    WEDGE,
    TILE,
    SIDEJET,
    VORTEX,
    CARGO,
    PINWHEEL,
    CROSSWIND,
    WAKE,
    HEX,
    AUTOSTACK,
    TRAIL,
    STARGAZER,
    KITE,
    TRESTLE,
    STAR,
    IVORY,
    BARRIER,
    WATCH,
    WIDEMOUTH,
    BACKSTOP,
    RAMPART,
    THORN,
    NEEDLE,
    SABER,
    TUG,
    MAUL,
    RATCHET,
    COILGUN,
    TRI_TRAP_ALT,
    BUILD_COUNT
} BuildId;

static const Build builds[BUILD_COUNT] = {
    [CADET] = {"CADET", "STARTER", 90, 15, 11, 2.28f, SINGLE, 0},
    [PULSE] = {"PULSE", "FLARED RAPID FIRE", 94, 8, 8, 2.34f, FLARE, 15},
    [DUAL] = {"DUELIST", "FRONT AND REAR", 103, 16, 13, 2.32f, OPPOSED, 15},
    [FORK] = {"FORK", "PARALLEL TWIN", 105, 16, 10, 2.19f, PAIR, 15},
    [SENTRY] = {"SENTRY", "ARMORED AUTO FIRE", 123, 17, 13, 2.03f, AUTO, 15},
    [LANCER] = {"LANCER", "LONG RANGE", 98, 23, 23, 2.15f, LONG, 15},
    [TRAPPER] = {"TRAPLINE", "DEPLOY BARRIERS", 117, 21, 18, 2.05f, TRAP, 30},
    [QUAD] = {"QUADJET", "FOUR SIDES", 122, 18, 13, 2.20f, RIG_QUAD, 30},
    [TRI] = {"TRIJET", "TWO REAR PORTS", 115, 16, 13, 2.75f, TRI_REAR, 30},
    [DOUBLE] = {"DOUBLE FORK", "FRONT AND REAR TWINS", 129, 19, 11, 2.12f, DOUBLE_PAIR, 30},
    [SIDE] = {"SIDEWINDER", "TWIN SIDE PORTS", 132, 22, 17, 2.35f, RIG_SIDE, 30},
    [STACK] = {"STACKER", "LAYERED SHOTS", 128, 15, 13, 2.15f, RIG_STACK, 30},
    [ORBIT] = {"ORBITER", "THREE TRACKING BOLTS", 120, 25, 15, 2.15f, DRONES, 30},
    [FAN] = {"FANJET", "THREE-WAY SHOTS", 115, 15, 12, 2.23f, RIG_FAN, 30},
    [BATTERY] = {"BATTERY", "CONCENTRATED FIRE", 120, 10, 11, 2.19f, RIG_STACK, 30},
    [ARMOR] = {"IRON SHELL", "REINFORCED HULL", 155, 18, 16, 1.98f, SHELL, 30},
    [SCOPE] = {"SCOPE", "PRECISION SHOT", 112, 24, 30, 2.19f, LONG, 30},
    [ANCHOR] = {"ANCHOR", "HEAVY SHELLS", 145, 28, 38, 1.92f, HEAVY, 30},
    [CASCADE] = {"CASCADE", "NESTED BURST", 121, 17, 17, 2.13f, NESTED, 30},
    [FLUX] = {"FLUX", "TIGHT RAPID BURST", 121, 7, 10, 2.40f, NESTED, 45},
    [SQUALL] = {"SQUALL", "SEVEN-WAY FAN", 133, 22, 10, 2.08f, WIDE, 45},
    [AUTOFORK] = {"AUTO FORK", "STACK AND AUTO TURRET", 135, 16, 13, 2.16f, AUTO_STACK, 45},
    [PETAL] = {"PETAL", "FIVE-WAY FAN", 124, 15, 11, 2.24f, FIVE, 45},
    [RAIL] = {"RAIL", "RAPID STRAIGHT SHOT", 115, 5, 9, 2.20f, RIBBED, 45},
    [RIPTIDE] = {"RIPTIDE", "TWIN SHOT AND REAR PORT", 139, 17, 13, 2.39f, REAR_PAIR, 45},
    [THRUST] = {"THRUST", "FAST REAR DRIVE", 122, 12, 11, 3.05f, REAR_FIVE, 45},
    [AFTERBURN] = {"AFTERBURN", "REAR CLUSTER", 136, 17, 14, 2.83f, REAR_FIVE, 45},
    [SLIP] = {"SLIPSTREAM", "TWIN FORE AND REAR PORT", 127, 15, 12, 2.88f, REAR_PAIR, 45},
    [WEDGE] = {"WEDGE", "TRACKING BOLTS", 146, 22, 18, 2.25f, DRONE, 45},
    [TILE] = {"TILE", "SQUARE HULL", 173, 24, 17, 1.85f, TILE_HULL, 45},
    [SIDEJET] = {"SIDEJET", "FOUR SIDE PORTS", 148, 17, 12, 2.45f, SIDE_PAIR, 45},
    [VORTEX] = {"VORTEX", "WIDE TRACKING BOLTS", 147, 22, 15, 2.30f, QUAD_DRONE, 45},
    [CARGO] = {"CARGO", "FORWARD SHELL AND REAR PORT", 162, 24, 24, 1.91f, RIG_CARGO, 45},
    [PINWHEEL] = {"PINWHEEL", "EIGHT DIRECTIONS", 142, 25, 10, 2.27f, EIGHT, 45},
    [CROSSWIND] = {"CROSSWIND", "FIVE DIRECTIONS", 134, 19, 13, 2.37f, CROSS, 45},
    [WAKE] = {"WAKE", "TWIN WITH REAR PORT", 136, 17, 12, 2.50f, REAR_PAIR, 45},
    [HEX] = {"HEXJET", "SIX DIRECTIONS", 146, 24, 12, 2.13f, SIX, 45},
    [AUTOSTACK] = {"AUTO STACK", "AUTO TURRET AND STACK", 143, 15, 13, 2.10f, AUTO_STACK, 45},
    [TRAIL] = {"TRAIL", "TWIN AND REAR BARRIER", 139, 18, 12, 2.35f, REAR_TRAP, 45},
    [STARGAZER] = {"STARGAZER", "FIVE TRACKING BOLTS", 146, 24, 13, 2.18f, STAR_DRONE, 45},
    [KITE] = {"KITE", "THREE BOOSTED PORTS", 143, 19, 13, 2.47f, TRI_FLARE, 45},
    [TRESTLE] = {"TRESTLE", "THREE PARALLEL SHOTS", 136, 14, 13, 2.20f, TRIPLE, 45},
    [STAR] = {"STARWHEEL", "EIGHT LIGHT PORTS", 132, 20, 10, 2.34f, EIGHT, 45},
    [IVORY] = {"IVORY", "NESTED HEAVY SHOTS", 157, 20, 24, 1.99f, NESTED, 45},
    [BARRIER] = {"BARRIER", "THREE BARRIER LAUNCHERS", 160, 26, 19, 1.97f, TRI_TRAP, 45},
    [WATCH] = {"WATCHTOWER", "AUTO TURRET AND TRAPS", 156, 20, 16, 2.10f, AUTO_TRAP, 45},
    [WIDEMOUTH] = {"WIDEMOUTH", "HEAVY BARRIERS", 171, 28, 27, 1.91f, WIDE_TRAP, 45},
    [BACKSTOP] = {"BACKSTOP", "TWIN AND REAR BARRIER", 153, 17, 13, 2.18f, REAR_TRAP, 45},
    [RAMPART] = {"RAMPART", "GEARED ARMOR", 205, 23, 26, 1.69f, GEAR, 45},
    [THORN] = {"THORN", "ARMORED RAM", 219, 25, 19, 2.49f, SPIKES, 45},
    [NEEDLE] = {"NEEDLE", "EXTENDED RANGE", 125, 23, 46, 2.08f, LONG, 45},
    [SABER] = {"SABER", "NARROW LONG SHOT", 131, 17, 25, 2.29f, TAPER, 45},
    [TUG] = {"TUG", "HEAVY WITH REAR PORT", 166, 23, 29, 2.28f, RIG_CARGO, 45},
    [MAUL] = {"MAUL", "HEAVIEST SHELL", 189, 33, 59, 1.80f, HEAVY, 45},
    [RATCHET] = {"RATCHET", "FAST STRAIGHT SHOTS", 139, 7, 13, 2.26f, RIBBED, 45},
    [COILGUN] = {"COILGUN", "THREE NESTED SHELLS", 150, 15, 22, 2.10f, NESTED, 45},
    [TRI_TRAP_ALT] = {"REEF WALL", "SIDE BARRIERS", 167, 23, 18, 2.04f, TRI_TRAP, 45},
};

typedef struct { unsigned count; BuildId next[6]; } RefitPaths;
static const RefitPaths refit_paths[BUILD_COUNT] = {
    [CADET] = {6, {PULSE, DUAL, FORK, SENTRY, LANCER, TRAPPER}},
    [PULSE] = {2, {BATTERY, FLUX}},
    [BATTERY] = {5, {SQUALL, AUTOFORK, PETAL, RAIL, RIPTIDE}},
    [DUAL] = {4, {QUAD, TRI, DOUBLE, SIDE}},
    [QUAD] = {3, {VORTEX, PINWHEEL, CROSSWIND}},
    [TRI] = {3, {AFTERBURN, SLIP, THRUST}},
    [DOUBLE] = {2, {WAKE, HEX}},
    [SIDE] = {5, {WEDGE, TILE, SIDEJET, VORTEX, CARGO}},
    [FORK] = {4, {DOUBLE, STACK, ORBIT, FAN}},
    [STACK] = {2, {AUTOSTACK, TRAIL}},
    [ORBIT] = {2, {STARGAZER, KITE}},
    [FAN] = {4, {KITE, TRESTLE, STAR, IVORY}},
    [SENTRY] = {1, {ARMOR}},
    [ARMOR] = {2, {RAMPART, THORN}},
    [LANCER] = {3, {SCOPE, ANCHOR, CASCADE}},
    [SCOPE] = {2, {NEEDLE, SABER}},
    [ANCHOR] = {2, {TUG, MAUL}},
    [CASCADE] = {2, {RATCHET, COILGUN}},
    [TRAPPER] = {5, {BARRIER, WATCH, WIDEMOUTH, BACKSTOP, TRI_TRAP_ALT}},
};
static const char *const names[PILOTS] = {"YOU", "ARC", "KITE", "DOT", "ROOK", "NIX", "VEX", "GLINT"};
static const unsigned target_sides[] = {4, 3, 5};
static const float target_radius[] = {10, 13, 17};
static const int target_hp[] = {18, 32, 55};
static const unsigned target_score[] = {12, 24, 46};
static const Color target_fill[] = {RGB(246, 193, 77), RGB(241, 125, 107), RGB(168, 142, 224)};
static const Color target_rim[] = {RGB(155, 109, 42), RGB(155, 65, 71), RGB(95, 80, 160)};
static const Color ink = RGB(22, 36, 47);
static const Color paper = RGB(190, 205, 204);
static const Color grid = RGB(171, 190, 191);
static const Color white = RGB(248, 248, 230);
static const Color blue = RGB(75, 222, 215);
static const Color red = RGB(236, 114, 140);
static const Color gold = RGB(255, 205, 94);
static const float pi = 3.14159265f;

static Tank tanks[PILOTS];
static Target targets[TARGETS];
static ArenaGrid target_grid;
static GridLink target_links[TARGETS];
static Shot shots[SHOTS];
static uint32_t rng;
static unsigned frames, best, shot_cursor, selection, refit_column;
static unsigned shown_refit_options;
static bool paused, refitting, allocating, menu_stick_held, autofire;
static Difficulty difficulty = DIFFICULTY_NORMAL;
static unsigned stat_selection;
static Point camera;

static Point add(Point a, Point b) { return (Point){a.x + b.x, a.y + b.y}; }
static Point scale(Point a, float f) { return (Point){a.x * f, a.y * f}; }
static Point delta(Point a, Point b) { return (Point){a.x - b.x, a.y - b.y}; }
static float d2(Point a, Point b) { Point d = delta(a, b); return d.x * d.x + d.y * d.y; }
static Point forward(float angle) { return (Point){cosf(angle), sinf(angle)}; }

static float random_unit(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (rng >> 8) / 16777216.0f;
}

static Point random_pos(void)
{
    return (Point){34 + random_unit() * (FIELD_W - 68), 34 + random_unit() * (FIELD_H - 68)};
}

static Point bounded(Point p)
{
    return (Point){fmaxf(15, fminf(FIELD_W - 15, p.x)), fmaxf(15, fminf(FIELD_H - 15, p.y))};
}

static unsigned level(const Tank *tank)
{
    unsigned score = tank->score;
    if (score < 90) return 1 + score * 14 / 90;
    if (score < 260) return 15 + (score - 90) * 15 / 170;
    if (score < 550) return 30 + (score - 260) * 15 / 290;
    return 45;
}

static unsigned available_points(const Tank *tank)
{
    unsigned rank = level(tank);
    /* One per level through 28, then one every three levels through 45. */
    unsigned earned = rank <= 28 ? rank - 1 : 27 + (rank - 27) / 3;
    for (unsigned i = 0; i < STAT_COUNT; ++i) earned -= tank->stats[i];
    return earned;
}

static int max_hp(const Tank *tank)
{
    return builds[tank->build].hp + 8 * tank->stats[MAX_HEALTH];
}

static float progress(unsigned score)
{
    if (score < 90) return score / 90.0f;
    if (score < 260) return (score - 90) / 170.0f;
    if (score < 550) return (score - 260) / 290.0f;
    return 1;
}

static void spawn_target(Target *target, Point pos)
{
    float roll = random_unit();
    unsigned kind = roll < 0.64f ? 0 : roll < 0.89f ? 1 : 2;
    *target = (Target){.pos = pos, .angle = random_unit() * 6.28f, .hp = target_hp[kind], .kind = kind};
    grid_place(&target_grid, (unsigned)(target - targets), pos.x, pos.y);
}

static void spawn_rival(unsigned id)
{
    Point pos;
    do pos = random_pos(); while (d2(pos, tanks[0].pos) < 235 * 235);
    unsigned build = 1 + id % 5;
    unsigned score = tanks[id].score;
    tanks[id] = (Tank){.pos = pos, .aim = random_unit() * 6.28f, .hp = builds[build].hp,
                       .build = build, .score = score};
}

static void start(uint32_t seed)
{
    rng = seed ? seed : 1;
    frames = shot_cursor = selection = 0;
    shown_refit_options = 0;
    paused = refitting = allocating = false;
    autofire = false;
    stat_selection = 0;
    memset(tanks, 0, sizeof(tanks));
    memset(shots, 0, sizeof(shots));
    grid_reset(&target_grid, target_links, TARGETS, 0);
    camera = (Point){FIELD_W / 2, FIELD_H / 2};
    tanks[0] = (Tank){.pos = camera, .hp = builds[0].hp};
    for (unsigned i = 1; i < PILOTS; ++i) spawn_rival(i);
    for (unsigned i = 0; i < TARGETS; ++i) {
        Point pos;
        do pos = random_pos(); while (d2(pos, camera) < 38 * 38);
        spawn_target(&targets[i], pos);
    }
    targets[0] = (Target){.pos = add(camera, (Point){105, 0}), .angle = 0.18f, .hp = target_hp[0]};
    grid_place(&target_grid, 0, targets[0].pos.x, targets[0].pos.y);
}

static void open_field(uint32_t seed, Difficulty selected_difficulty)
{
    difficulty = selected_difficulty;
    start(seed);
}

static bool can_target_tank(unsigned id, unsigned owner)
{
    return id != owner && tanks[id].hp && (id != 0 || frames >= 95);
}

static Point nearest_rival(Point from, unsigned owner, Point fallback)
{
    float closest = 155 * 155;
    for (unsigned id = 0; id < PILOTS; ++id) {
        if (!can_target_tank(id, owner)) continue;
        float distance = d2(from, tanks[id].pos);
        if (distance < closest) {
            closest = distance;
            fallback = tanks[id].pos;
        }
    }
    return fallback;
}

static void launch_shots(Tank *tank, unsigned owner)
{
    const Build *build = &builds[tank->build];
    const Rig *rig = &rigs[build->profile];
    bool long_range = build->profile == LONG || build->profile == TAPER;
    for (unsigned i = 0; i < rig->count; ++i) {
        const Port *port = &rig->ports[i];
        float angle = tank->aim + port->angle * pi / 180;
        if (port->mode == TURRET) {
            Point target = nearest_rival(tank->pos, owner, add(tank->pos, forward(angle)));
            Point seek = delta(target, tank->pos);
            angle = atan2f(seek.y, seek.x);
        }
        Point dir = forward(angle);
        Point lateral = {-dir.y, dir.x};
        Point muzzle = add(add(tank->pos, scale(lateral, port->offset)), scale(dir, port->length));
        float speed = port->mode == MINE ? 4.0f : port->mode == SEEKER ? 4.9f : long_range ? 8.0f : 6.6f;
        int life = port->mode == MINE ? 150 : port->mode == SEEKER || long_range ? 90 : 61;
        if (port->mode != MINE) life += life * tank->stats[BULLET_RANGE] / 10;
        speed *= 1.0f + 0.065f * tank->stats[BULLET_SPEED];
        shots[shot_cursor] = (Shot){.pos = muzzle,
                                    .vel = scale(dir, speed), .life = life,
                                    .power = build->power + 2 * tank->stats[BULLET_DAMAGE],
                                    .owner = owner, .mode = port->mode,
                                    .pierces = tank->stats[PENETRATION]};
        shot_cursor = (shot_cursor + 1) % SHOTS;
    }
    tank->cooldown = build->delay * (20 - tank->stats[RELOAD]) / 20;
}

static void drive(Tank *tank, Point wish)
{
    float speed = builds[tank->build].speed * (1.0f + 0.055f * tank->stats[MOVE_SPEED]);
    tank->vel = add(scale(tank->vel, 0.77f), scale(wish, 0.23f * speed));
    tank->pos = bounded(add(tank->pos, tank->vel));
    if (tank->cooldown) --tank->cooldown;
    if (tank->body_cooldown) --tank->body_cooldown;
    if (tank->hit_delay) --tank->hit_delay;
    else if (tank->hp < max_hp(tank) && frames % (12 - tank->stats[REGEN]) == 0) ++tank->hp;
}

static void rival_step(unsigned id)
{
    Tank *tank = &tanks[id];
    if (!tank->hp) {
        if (++tank->recovery >= 170) spawn_rival(id);
        return;
    }
    float nearest = 1000000;
    Point goal = tank->pos;
    GridQuery query = grid_query(&target_grid, tank->pos.x, tank->pos.y, 250, 250);
    for (int i; (i = grid_next(&query)) >= 0;) {
        if (!targets[i].hp) continue;
        float d = d2(tank->pos, targets[i].pos);
        if (d < nearest) {
            nearest = d;
            goal = targets[i].pos;
        }
    }
    if (nearest >= 250 * 250) {
        for (unsigned i = 0; i < TARGETS; ++i) {
            if (!targets[i].hp) continue;
            float d = d2(tank->pos, targets[i].pos);
            if (d < nearest) {
                nearest = d;
                goal = targets[i].pos;
            }
        }
    }
    bool hard = difficulty == DIFFICULTY_HARD;
    bool easy = difficulty == DIFFICULTY_EASY;
    float rival_weight = hard ? 0.32f : easy ? 0.95f : 0.45f;
    float rival_limit = hard ? 22000 : easy ? 9000 : 18000;
    const Tank *rival = NULL;
    for (unsigned i = 0; i < PILOTS; ++i) {
        if (!can_target_tank(i, id)) continue;
        float d = d2(tank->pos, tanks[i].pos) * rival_weight;
        if (d < nearest && d < rival_limit) {
            nearest = d;
            goal = tanks[i].pos;
            rival = &tanks[i];
        }
    }
    Point offset = delta(goal, tank->pos);
    float dist = sqrtf(d2(goal, tank->pos));
    Point wish = {0, 0};
    if (dist > 0.1f) {
        Point shot_direction = offset;
        if (hard && rival)
            shot_direction = add(offset, scale(rival->vel, fminf(dist / 6.6f, 24)));
        tank->aim = atan2f(shot_direction.y, shot_direction.x);
        if (easy) tank->aim += 0.016f * ((int)((frames / 24 + id * 11) % 29) - 14);
        Point direction = scale(offset, 1 / dist);
        float approach = dist > 99 ? 0.9f : dist < 63 ? -0.65f : 0;
        float sidestep = hard ? 0.72f : easy ? 0.25f : 0.5f;
        float side = id % 2 ? sidestep : -sidestep;
        wish = add(scale(direction, approach), scale((Point){-direction.y, direction.x}, side));
    }
    drive(tank, wish);
    if (!tank->cooldown && dist < (hard ? 255 : easy ? 170 : 220)) {
        launch_shots(tank, id);
        if (easy) tank->cooldown += tank->cooldown / 2;
    }
}

static bool already_hit(const Shot *shot, unsigned id)
{
    return shot->hit[id / 32] & (1u << (id % 32));
}

static void damage_tank(unsigned id, unsigned owner, int power)
{
    Tank *hit = &tanks[id];
    hit->hp -= power;
    hit->hit_delay = 125 - 7 * hit->stats[REGEN];
    if (hit->hp <= 0) {
        hit->hp = 0;
        tanks[owner].score += 64 + hit->score / 12;
    }
}

static void damage_target(unsigned id, unsigned owner, int power)
{
    Target *target = &targets[id];
    target->hp -= power;
    if (target->hp <= 0) {
        target->hp = 0;
        target->delay = 165 + (int)(random_unit() * 150);
        tanks[owner].score += target_score[target->kind];
    }
}

/* Return the first intersection along this frame's movement, or 2 on a miss. */
static float impact_time(Point start, Point travel, float travel_sq, Point center, float radius)
{
    Point offset = delta(center, start);
    float gap = offset.x * offset.x + offset.y * offset.y - radius * radius;
    if (gap <= 0) return 0;
    float toward = offset.x * travel.x + offset.y * travel.y;
    if (travel_sq == 0 || toward <= 0) return 2;
    float discriminant = toward * toward - travel_sq * gap;
    if (discriminant < 0) return 2;
    /* This form keeps the entry time accurate when the shot starts near the edge. */
    float t = gap / (toward + sqrtf(discriminant));
    return t <= 1 ? t : 2;
}

static unsigned first_impact(const Shot *shot)
{
    unsigned first = PILOTS + TARGETS;
    float earliest = 2;
    Point travel = shot->vel;
    float travel_sq = travel.x * travel.x + travel.y * travel.y;
    for (unsigned id = 0; id < PILOTS; ++id) {
        if (!can_target_tank(id, shot->owner) || already_hit(shot, id)) continue;
        float t = impact_time(shot->pos, travel, travel_sq, tanks[id].pos, 15);
        if (t < earliest) {
            earliest = t;
            first = id;
        }
    }
    Point midpoint = add(shot->pos, scale(travel, 0.5f));
    GridQuery query = grid_query(&target_grid, midpoint.x, midpoint.y,
                                 19 + fabsf(travel.x) * 0.5f, 19 + fabsf(travel.y) * 0.5f);
    for (int i; (i = grid_next(&query)) >= 0;) {
        const Target *target = &targets[i];
        unsigned id = PILOTS + (unsigned)i;
        if (!target->hp || already_hit(shot, id)) continue;
        float t = impact_time(shot->pos, travel, travel_sq, target->pos, target_radius[target->kind] + 2);
        if (t < earliest || (t == earliest && t <= 1 && id < first)) {
            earliest = t;
            first = id;
        }
    }
    return first;
}

static void move_shots(void)
{
    for (unsigned i = 0; i < SHOTS; ++i) {
        Shot *shot = &shots[i];
        if (shot->life <= 0) continue;
        if (shot->mode == MINE) shot->vel = scale(shot->vel, 0.86f);
        if (shot->mode == SEEKER && (frames + i) % 5 == 0) {
            Point target = nearest_rival(shot->pos, shot->owner, shot->pos);
            float distance = sqrtf(d2(target, shot->pos));
            if (distance > 1) {
                float speed = sqrtf(d2(shot->vel, (Point){0, 0}));
                Point drift = add(scale(shot->vel, 0.72f), scale(delta(target, shot->pos), speed * 0.28f / distance));
                shot->vel = scale(drift, speed / sqrtf(d2(drift, (Point){0, 0})));
            }
        }
        for (unsigned id; (id = first_impact(shot)) < PILOTS + TARGETS;) {
            shot->hit[id / 32] |= 1u << (id % 32);
            if (id < PILOTS) damage_tank(id, shot->owner, shot->power);
            else damage_target(id - PILOTS, shot->owner, shot->power);
            if (!shot->pierces || shot->mode == MINE) {
                shot->life = 0;
                break;
            }
            --shot->pierces;
            if (shot->power > 2) shot->power -= (shot->power + 3) / 4;
        }
        if (!shot->life) continue;
        shot->pos = add(shot->pos, shot->vel);
        --shot->life;
        if (shot->pos.x < 0 || shot->pos.x > FIELD_W || shot->pos.y < 0 || shot->pos.y > FIELD_H) {
            shot->life = 0;
        }
    }
}

static void ram_targets(Tank *tank, unsigned owner)
{
    Profile profile = builds[tank->build].profile;
    bool rammer = profile == SPIKES || profile == GEAR;
    int bonus = 4 * tank->stats[BODY_DAMAGE];
    if (!tank->hp || tank->body_cooldown || (!rammer && !bonus)) return;
    float nearest = 32 * 32;
    int first = -1;
    GridQuery query = grid_query(&target_grid, tank->pos.x, tank->pos.y, 32, 32);
    for (int i; (i = grid_next(&query)) >= 0;) {
        const Target *target = &targets[i];
        float reach = 15 + target_radius[target->kind];
        float dist = d2(tank->pos, target->pos);
        if (target->hp && dist <= reach * reach && (first < 0 || dist < nearest)) {
            first = i;
            nearest = dist;
        }
    }
    if (first >= 0) {
        damage_target((unsigned)first, owner, (rammer ? 44 : 8) + bonus);
        tank->body_cooldown = 16;
        return;
    }
    nearest = 26 * 26;
    for (unsigned id = 0; id < PILOTS; ++id) {
        if (!can_target_tank(id, owner)) continue;
        float dist = d2(tank->pos, tanks[id].pos);
        if (dist <= nearest) {
            first = (int)id;
            nearest = dist;
        }
    }
    if (first >= 0) {
        damage_tank((unsigned)first, owner, (rammer ? 32 : 6) + bonus);
        tank->body_cooldown = 16;
    }
}

static BuildId option_build(unsigned choice)
{
    const Tank *tank = &tanks[0];
    const RefitPaths *paths = &refit_paths[tank->build];
    unsigned rank = level(tank);
    for (unsigned i = 0; i < paths->count; ++i) {
        BuildId next = paths->next[i];
        if (rank < builds[next].unlock) continue;
        if (choice == 0) return next;
        --choice;
    }
    return BUILD_COUNT;
}

static unsigned option_count(void)
{
    const Tank *tank = &tanks[0];
    const RefitPaths *paths = &refit_paths[tank->build];
    unsigned count = 0, rank = level(tank);
    for (unsigned i = 0; i < paths->count; ++i)
        if (rank >= builds[paths->next[i]].unlock) ++count;
    return count;
}

static unsigned menu_direction(Input input)
{
    unsigned pressed = input.pressed;
    float x = fabsf(input.analog_x), y = fabsf(input.analog_y);
    float deflection = fmaxf(x, y);
    if (deflection < 0.32f) menu_stick_held = false;
    if (deflection >= 0.60f && !menu_stick_held) {
        menu_stick_held = true;
        if (!(pressed & (PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT))) {
            pressed |= x > y ? (input.analog_x < 0 ? PSP_CTRL_LEFT : PSP_CTRL_RIGHT)
                             : (input.analog_y < 0 ? PSP_CTRL_UP : PSP_CTRL_DOWN);
        }
    }
    return pressed;
}

static void navigate_refit(Input input)
{
    unsigned pressed = menu_direction(input);
    unsigned count = option_count();
    if (pressed & PSP_CTRL_UP) {
        if (selection >= 2 || selection == count) {
            unsigned row = selection == count ? (count - 1) / 2 : selection / 2 - 1;
            unsigned first = row * 2;
            selection = first + refit_column < count ? first + refit_column : first;
        }
    } else if ((pressed & PSP_CTRL_DOWN) && selection < count) {
        unsigned first = (selection / 2 + 1) * 2;
        selection = first >= count ? count :
                    first + refit_column < count ? first + refit_column : first;
    } else if ((pressed & PSP_CTRL_LEFT) && selection < count && selection % 2 == 1) {
        --selection;
        refit_column = 0;
    } else if ((pressed & PSP_CTRL_RIGHT) && selection + 1 < count && selection % 2 == 0) {
        ++selection;
        refit_column = 1;
    }
}

static void allocate_stat(Tank *tank)
{
    if (tank->stats[stat_selection] >= STAT_CAP || !available_points(tank)) return;
    int old_max = max_hp(tank);
    ++tank->stats[stat_selection];
    tank->hp += max_hp(tank) - old_max;
}

static void open_refit(Input input, unsigned count)
{
    shown_refit_options = count;
    selection = refit_column = 0;
    menu_stick_held = fmaxf(fabsf(input.analog_x), fabsf(input.analog_y)) >= 0.32f;
    refitting = true;
}

static void step(Input input)
{
    Tank *player = &tanks[0];
    if (allocating) {
        if (input.pressed & (PSP_CTRL_TRIANGLE | PSP_CTRL_START)) {
            allocating = false;
            return;
        }
        unsigned pressed = menu_direction(input);
        if (pressed & PSP_CTRL_UP) stat_selection = (stat_selection + STAT_COUNT - 1) % STAT_COUNT;
        else if (pressed & PSP_CTRL_DOWN) stat_selection = (stat_selection + 1) % STAT_COUNT;
        if (input.pressed & PSP_CTRL_CROSS) allocate_stat(player);
        return;
    }
    if (refitting) {
        navigate_refit(input);
        if (input.pressed & PSP_CTRL_SQUARE) refitting = false;
        else if (input.pressed & PSP_CTRL_CROSS) {
            if (selection < option_count()) {
                int old_max = max_hp(player);
                player->build = option_build(selection);
                player->hp = (int)fmaxf(1, player->hp + max_hp(player) - old_max);
                shown_refit_options = 0;
            }
            refitting = false;
        }
        return;
    }
    if (input.pressed & PSP_CTRL_START) {
        paused = !paused;
        return;
    }
    if (!player->hp) {
        if (!paused && (input.pressed & PSP_CTRL_CROSS)) start(rng);
        return;
    }
    if (input.pressed & PSP_CTRL_TRIANGLE) {
        menu_stick_held = fmaxf(fabsf(input.analog_x), fabsf(input.analog_y)) >= 0.32f;
        allocating = true;
        return;
    }
    if (paused) return;
    unsigned count = option_count();
    if (count > shown_refit_options || (count && (input.pressed & PSP_CTRL_SQUARE))) {
        open_refit(input, count);
        return;
    }

    if (input.pressed & PSP_CTRL_LTRIGGER) autofire = !autofire;
    unsigned arrows = input.held & (PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT);
    Point aim = {0, 0}, move = {input.analog_x, input.analog_y};
    if (arrows) {
        aim.x = !!(arrows & PSP_CTRL_RIGHT) - !!(arrows & PSP_CTRL_LEFT);
        aim.y = !!(arrows & PSP_CTRL_DOWN) - !!(arrows & PSP_CTRL_UP);
    } else if (!(input.held & PSP_CTRL_SELECT)) {
        aim = move;
    }
    if (aim.x || aim.y) player->aim = atan2f(aim.y, aim.x);
    float magnitude = sqrtf(d2(move, (Point){0, 0}));
    if (magnitude > 1) move = scale(move, 1 / magnitude);
    ++frames;
    drive(player, move);
    if (!player->cooldown && rigs[builds[player->build].profile].count
        && (autofire || (input.held & (PSP_CTRL_RTRIGGER | PSP_CTRL_CROSS)))) launch_shots(player, 0);
    ram_targets(player, 0);
    for (unsigned i = 1; i < PILOTS; ++i) rival_step(i);
    for (unsigned i = 0; i < TARGETS; ++i) {
        Target *target = &targets[i];
        if (target->hp) target->angle += 0.005f + target->kind * 0.0015f;
        else if (target->delay && --target->delay == 0) spawn_target(target, random_pos());
    }
    move_shots();
    if (player->score > best) best = player->score;
    camera = add(camera, scale(delta(player->pos, camera), 0.20f));
    count = option_count();
    if (player->hp && count > shown_refit_options) open_refit(input, count);
}

static int sx(float x) { return (int)(x - camera.x + WIDTH / 2); }
static int sy(float y) { return (int)(y - camera.y + HEIGHT / 2); }

static bool visible(int x, int y, int r)
{
    return x >= -r && x < WIDTH + r && y >= -r && y < HEIGHT + r;
}

static void polygon(const Point *points, unsigned n, Color color)
{
    float top = points[0].y, bottom = points[0].y;
    for (unsigned i = 1; i < n; ++i) {
        top = fminf(top, points[i].y);
        bottom = fmaxf(bottom, points[i].y);
    }
    int first = (int)fmaxf(0, ceilf(top)), last = (int)fminf(HEIGHT - 1, floorf(bottom));
    for (int y = first; y <= last; ++y) {
        float left = WIDTH + 4096, right = -4096;
        for (unsigned i = 0; i < n; ++i) {
            Point a = points[i], b = points[(i + 1) % n];
            if ((a.y > y) == (b.y > y)) continue;
            float x = a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y);
            left = fminf(left, x);
            right = fmaxf(right, x);
        }
        if (right >= left) rect((int)ceilf(left), y, (int)floorf(right) - (int)ceilf(left) + 1, 1, color);
    }
}

static void regular(float x, float y, float r, unsigned n, float angle, Color fill, Color rim)
{
    Point points[5], inner[5];
    for (unsigned i = 0; i < n; ++i) {
        Point offset = forward(angle + i * 2 * pi / n);
        points[i] = add((Point){x, y}, scale(offset, r));
        inner[i] = add((Point){x, y}, scale(offset, r - 2));
    }
    polygon(points, n, rim);
    polygon(inner, n, fill);
}

static void barrel(int x, int y, float angle, int length, int width)
{
    Point axis = forward(angle), cross = {-axis.y, axis.x};
    Point start = add((Point){x, y}, scale(axis, 3));
    Point tip = add((Point){x, y}, scale(axis, length));
    Point a[4] = {add(start, scale(cross, -width)), add(tip, scale(cross, -width)),
                  add(tip, scale(cross, width)), add(start, scale(cross, width))};
    polygon(a, 4, ink);
    tip = add(tip, scale(axis, -2));
    width -= 2;
    Point b[4] = {add(start, scale(cross, -width)), add(tip, scale(cross, -width)),
                  add(tip, scale(cross, width)), add(start, scale(cross, width))};
    polygon(b, 4, RGB(126, 145, 151));
}

static void tank_icon(int x, int y, float direction, unsigned build_id, Color color)
{
    const Build *build = &builds[build_id];
    const Rig *rig = &rigs[build->profile];
    bool turret = false;
    for (unsigned i = 0; i < rig->count; ++i) {
        const Port *port = &rig->ports[i];
        float angle = direction + port->angle * pi / 180;
        int bx = x - (int)roundf(sinf(angle) * port->offset);
        int by = y + (int)roundf(cosf(angle) * port->offset);
        barrel(bx, by, angle, port->length, port->width);
        if (port->mode == TURRET) turret = true;
        if (port->mode == MINE || port->mode == SEEKER) {
            Point tip = add((Point){bx, by}, scale(forward(angle), port->length));
            regular(tip.x, tip.y, 5, 3, angle + pi, RGB(126, 145, 151), ink);
        }
    }
    if (build->profile == TILE_HULL) {
        regular(x, y, 16, 4, direction + pi / 4, color, ink);
    } else {
        if (build->profile == GEAR || build->profile == SPIKES || build->profile == SHELL) {
            for (int i = 0; i < 10; ++i) {
                float angle = direction + i * pi / 5;
                Point tip = add((Point){x, y}, scale(forward(angle), 12));
                regular(tip.x, tip.y, 5, build->profile == SPIKES ? 3 : 4,
                        angle, RGB(106, 129, 142), ink);
            }
        }
        disk(x, y, 13, ink);
        disk(x, y, 11, color);
    }
    if (turret) disk(x, y, 6, ink);
    disk(x, y, 4, turret ? RGB(160, 176, 176) : RGB(56, 102, 109));
}

static void bar(int x, int y, int width, int value, int max, Color color)
{
    rect(x, y, width, 5, ink);
    int amount = (width - 2) * value / max;
    if (amount > 0) rect(x + 1, y + 1, amount, 3, color);
}

static void draw_field(void)
{
    int x0 = sx(0), x1 = sx(FIELD_W), y0 = sy(0), y1 = sy(FIELD_H);
    int top = y0 < 0 ? 0 : y0, bottom = y1 > HEIGHT ? HEIGHT : y1;
    if (x0 > 0 || x1 < WIDTH || top > 0 || bottom < HEIGHT)
        rect(0, 0, WIDTH, HEIGHT, RGB(104, 127, 131));
    rect(x0, top, x1 - x0, bottom - top, paper);
    for (int y = 0; y < FIELD_H; y += 26) rect(x0, sy(y), x1 - x0, 1, grid);
    for (int x = 0; x < FIELD_W; x += 26) rect(sx(x), top, 1, bottom - top, grid);
    GridQuery query = grid_query(&target_grid, camera.x, camera.y, WIDTH / 2 + 20, HEIGHT / 2 + 20);
    for (int i; (i = grid_next(&query)) >= 0;) {
        const Target *target = &targets[i];
        if (!target->hp) continue;
        int x = sx(target->pos.x), y = sy(target->pos.y);
        if (!visible(x, y, 20)) continue;
        unsigned k = target->kind;
        regular(x, y, target_radius[k], target_sides[k], target->angle, target_fill[k], target_rim[k]);
        if (target->hp < target_hp[k]) bar(x - 10, y + (int)target_radius[k] + 3, 20, target->hp, target_hp[k], blue);
    }
    for (unsigned i = 0; i < SHOTS; ++i) {
        const Shot *shot = &shots[i];
        if (!shot->life) continue;
        int x = sx(shot->pos.x), y = sy(shot->pos.y);
        if (!visible(x, y, 7)) continue;
        Color color = shot->owner ? red : blue;
        if (shot->mode == SEEKER || shot->mode == MINE)
            regular(x, y, 6, 3, shot->mode == SEEKER ? atan2f(shot->vel.y, shot->vel.x) : 0, color, ink);
        else {
            disk(x, y, 4, ink);
            disk(x, y, 3, color);
        }
    }
    for (int i = PILOTS - 1; i >= 0; --i) {
        const Tank *tank = &tanks[i];
        if (!tank->hp) continue;
        int x = sx(tank->pos.x), y = sy(tank->pos.y);
        if (!visible(x, y, 27)) continue;
        tank_icon(x, y, tank->aim, tank->build, i ? red : blue);
        if (i) ui_center(x, y - 23, 1, ink, names[i]);
        bar(x - 13, y + 16, 26, tank->hp, max_hp(tank), blue);
    }
}

static void draw_hud(void)
{
    char text[48];
    const Tank *player = &tanks[0];
    rect(9, 9, 157, 34, UI_CARD);
    snprintf(text, sizeof(text), "SCORE %u   BEST %u", player->score, best);
    label(16, 15, 1, white, text);
    snprintf(text, sizeof(text), "LV %u   %s", level(player), builds[player->build].name);
    label(16, 29, 1, blue, text);
    bar(9, 43, 157, (int)(progress(player->score) * 100), 100, gold);
    unsigned points = available_points(player);
    rect(9, 52, 157, 19, UI_CARD);
    snprintf(text, sizeof(text), "STAT POINTS %u", points);
    prompt(15, 55, BUTTON_TRIANGLE, points ? gold : white, text);
    if (rigs[builds[player->build].profile].count) {
        rect(9, 75, 157, 19, UI_CARD);
        prompt(15, 78, BUTTON_L, autofire ? blue : UI_TEXT,
               autofire ? "Autofire on" : "Autofire off");
    }

    int leader[4] = {-1, -1, -1, -1};
    for (int id = 0; id < PILOTS; ++id) {
        if (!tanks[id].hp) continue;
        for (int n = 0; n < 4; ++n) {
            if (leader[n] >= 0 && tanks[leader[n]].score >= tanks[id].score) continue;
            for (int j = 3; j > n; --j) leader[j] = leader[j - 1];
            leader[n] = id;
            break;
        }
    }
    half_tint_rect(365, 9, 106, 65, UI_CARD);
    label(374, 16, 1, UI_TEXT, "Arena rank");
    for (int i = 0; i < 4 && leader[i] >= 0; ++i) {
        int id = leader[i];
        snprintf(text, sizeof(text), "%d %-5s %u", i + 1, names[id], tanks[id].score);
        label(374, 29 + i * 10, 1, id ? white : blue, text);
    }

    rect(413, 201, 58, 62, UI_CARD);
    half_tint_rect(416, 204, 52, 56, RGB(137, 174, 174));
    for (unsigned i = 0; i < PILOTS; ++i) {
        if (!tanks[i].hp) continue;
        disk(417 + (int)(tanks[i].pos.x * 49 / FIELD_W),
             205 + (int)(tanks[i].pos.y * 53 / FIELD_H), i ? 1 : 2, i ? red : blue);
    }
    if (option_count()) {
        control_guide(213, (const ControlHint[]){{BUTTON_SQUARE, "Refit ready"}}, 1);
    }
    if (frames < 540) {
        control_guide(247, (const ControlHint[]){
            {BUTTON_STICK, "Move"}, {BUTTON_DPAD, "Aim"},
            {BUTTON_R, "Fire"}, {BUTTON_START, "Pause"}
        }, 4);
    }
}

static void draw_refit(void)
{
    unsigned count = option_count();
    int footer = 49 + (int)((count + 1) / 2) * 51;
    const Color surface = UI_CARD;
    const Color card[] = {RGB(124, 191, 210), RGB(170, 205, 142),
                         RGB(222, 161, 174), RGB(223, 190, 127)};
    half_tint_rect(0, 0, WIDTH, HEIGHT, UI_CARD);
    rect(9, 11, 216, footer + 46, UI_BG);
    label(21, 22, 2, UI_TEXT, "Upgrades");
    char rank[16];
    snprintf(rank, sizeof(rank), "LV %u", level(&tanks[0]));
    label(161, 26, 1, UI_MUTED, rank);
    for (unsigned i = 0; i < count; ++i) {
        int x = 20 + (int)(i % 2) * 100;
        int y = 45 + (int)(i / 2) * 51;
        unsigned build = option_build(i);
        const char *name = builds[build].name;
        ui_card(x, y, 94, 48, i == selection);
        rect(x + 3, y + 3, 88, 42, card[i % 4]);
        tank_icon(x + 44, y + 18, -0.27f, build, RGB(49, 166, 182));
        rect(x + 3, y + 34, 88, 11, surface);
        ui_center(x + 47, y + 36, 1, UI_TEXT, name);
    }
    ui_card(70, footer, 94, 19, selection == count);
    ui_center(117, footer + 6, 1, UI_TEXT, "Ignore");
    const char *note = selection == count ? "REFIT LATER" : builds[option_build(selection)].note;
    ui_center(117, footer + 26, 1, UI_MUTED, note);
    button_icon(20, footer + 38, BUTTON_STICK, white);
    prompt(39, footer + 38, BUTTON_DPAD, white, "PICK");
    prompt(104, footer + 38, BUTTON_CONFIRM, white, "OK");
    prompt(151, footer + 38, BUTTON_SQUARE, white, "BACK");
}

static void draw_stats(void)
{
    static const char *const labels[STAT_COUNT] = {
        "HEALTH REGEN", "MAX HEALTH", "BODY DAMAGE", "BULLET SPEED",
        "BULLET PENETRATION", "BULLET DAMAGE", "RELOAD", "MOVEMENT SPEED", "BULLET RANGE"
    };
    static const char *const details[STAT_COUNT] = {
        "RECOVER SOONER AND HEAL FASTER", "ADD 8 HP TO THE HULL",
        "HIT HARDER ON CONTACT", "PROJECTILES TRAVEL FASTER",
        "PROJECTILES CAN HIT ONE MORE TARGET", "ADD 2 DAMAGE PER PROJECTILE",
        "SHORTEN TIME BETWEEN SHOTS", "MOVE FASTER", "PROJECTILES TRAVEL 10 PERCENT FARTHER PER POINT"
    };
    static const Color accents[STAT_COUNT] = {
        RGB(255, 169, 108), RGB(240, 104, 199), RGB(185, 142, 247), RGB(99, 152, 255),
        RGB(255, 218, 82), RGB(248, 111, 114), RGB(158, 227, 85), RGB(69, 222, 227),
        RGB(191, 218, 255)
    };
    const Tank *player = &tanks[0];
    unsigned points = available_points(player);
    half_tint_rect(0, 0, WIDTH, HEIGHT, UI_CARD);
    rect(73, 14, 334, 244, UI_BG);
    label(87, 24, 2, UI_TEXT, "Stat build");
    char text[24];
    snprintf(text, sizeof(text), "%u POINTS LEFT", points);
    label(392 - label_width(1, text), 28, 1, points ? gold : white, text);
    for (unsigned i = 0; i < STAT_COUNT; ++i) {
        int y = 48 + (int)i * 18;
        bool active = i == stat_selection;
        ui_card(85, y, 310, 17, active);
        rect(88, y + 3, 2, 11, accents[i]);
        label(95, y + 5, 1, white, labels[i]);
        for (unsigned rank = 0; rank < STAT_CAP; ++rank)
            rect(218 + (int)rank * 19, y + 4, 15, 9,
                 rank < player->stats[i] ? accents[i] : UI_BG);
        snprintf(text, sizeof(text), "%u / %u", player->stats[i], (unsigned)STAT_CAP);
        label(356, y + 5, 1, active ? accents[i] : white, text);
    }
    const char *detail = player->stats[stat_selection] >= STAT_CAP ? "STAT MAXED" : details[stat_selection];
    label(88, 214, 1, accents[stat_selection], detail);
    button_icon(88, 234, BUTTON_STICK, white);
    prompt(106, 234, BUTTON_DPAD, white, "CHOOSE");
    prompt(199, 234, BUTTON_CONFIRM, white, "ADD POINT");
    prompt(314, 234, BUTTON_TRIANGLE, white, "CLOSE");
}

static bool run_ended(void) { return !tanks[0].hp; }

static void draw(void)
{
    if (!allocating && (paused || run_ended())) {
        ui_game_menu("diep", paused ? "Paused" : "Hull disabled", paused,
                     paused && tanks[0].hp);
        return;
    }
    draw_field();
    draw_hud();
    if (allocating) {
        draw_stats();
        return;
    }
    if (refitting) draw_refit();
}

static bool pause_menu_open(void) { return paused && !allocating && !refitting; }

const Game tank_game = {"diep", "Tank arena", open_field, step, draw,
                        pause_menu_open, run_ended};
