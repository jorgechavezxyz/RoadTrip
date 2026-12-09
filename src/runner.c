/* Voidrun: run down a tunnel floating in space. Step off the edge of a wall
 * and the next wall becomes the floor; fall through a hole and you are lost
 * in the void. Original name, art and procedurally generated tunnels; the
 * run, jump and wall-walking feel follows the classic tunnel-runner games. */
#include "runner.h"
#include "achievements.h"
#include "arcade.h"
#include "audio.h"
#include "celebrate.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <pspctrl.h>

static const float pi = 3.14159265f;

/* ---- Tunnel shapes and rows ---- */

typedef struct { int sides, cols; } Shape;
static const Shape shapes[] = {{4, 4}, {5, 3}, {6, 3}, {8, 2}};
enum { SHAPE_COUNT = 4, MAX_LANES = 18, RING = 64, VIEW_ROWS = 44, LEVEL_COUNT = 20 };
enum { HOLE = 0, SOLID = 1, CRUMBLE = 2, FALLING = 3 };

typedef struct {
    int index;                 /* absolute row number, or -1 when empty */
    uint8_t shape;
    uint8_t tile[MAX_LANES];
    uint8_t timer[MAX_LANES];  /* crumble countdown, then fall animation */
    int8_t cell;               /* lane of a power cell, or -1 */
    bool taken, finish, gate;
} Row;

static Row rows[RING];
static int generated;          /* rows below this index exist */

/* Generator state */
static int lane, lane_hold, lane_age, pattern, pattern_left, shape_now, next_gate, gap_left;
static uint32_t rng;

static uint32_t next_random(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}
static float random_unit(void) { return (next_random() >> 8) * (1.0f / 16777216.0f); }

/* ---- Game state ---- */

enum { MODE_LEVELS, MODE_ENDLESS };
enum { ROW_MODE, ROW_LEVEL_DIFF, ROW_LEVEL, ROW_SKIN, ROW_PLAY, ROW_COUNT };
enum { SKIN_COUNT = 6 }; /* the skins[] table further down */
static struct { uint8_t mode, difficulty, level, skin; } opts = {MODE_LEVELS, 1, 1, 0};
static uint8_t unlocked = 1;
static unsigned best[3];
static bool picking, paused, dead, cleared, new_best;
static int setup_row, setup_age, end_timer, intro;
static unsigned frame, cells, score;
static int level_length;

/* The runner, in tunnel coordinates */
static int side, shape_of_player;
static float dist, speed, u, h, vy, roll;
static bool grounded;
static int coyote, jump_buffer, air_frames, flip_flash;
static int run_frame;

typedef struct { float x, y, vx, vy; int life; Color color; } Spark;
static Spark sparks[48];

static const char *const save_path = "runner.dat";

/* ---- Geometry ---- */

typedef struct { float x, y, z; } Vec3;
static Vec3 v3(float x, float y, float z) { return (Vec3){x, y, z}; }
static Vec3 sub(Vec3 a, Vec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static Vec3 mul(Vec3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
static float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static Vec3 cross(Vec3 a, Vec3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static Vec3 normal(Vec3 a) { float l = sqrtf(dot(a, a)); return l > 0 ? mul(a, 1 / l) : a; }

static float half_width(int s) { return shapes[s].cols * 0.5f; }
static float apothem(int s) { return half_width(s) / tanf(pi / shapes[s].sides); }
static float side_angle(int s, int k) { return k * 2 * pi / shapes[s].sides; }
/* Outward normal (towards the floor of that wall) and the tangent along it. */
static void wall_frame(float angle, float *nx, float *ny, float *tx, float *ty)
{
    *nx = sinf(angle); *ny = -cosf(angle);
    *tx = cosf(angle); *ty = sinf(angle);
}
/* A point on wall k at lateral offset x, height above the floor y, row depth z. */
static Vec3 wall_point(int s, int k, float x, float y, float z)
{
    float nx, ny, tx, ty, a = apothem(s) - y;
    wall_frame(side_angle(s, k), &nx, &ny, &tx, &ty);
    return v3(a * nx + x * tx, a * ny + x * ty, z);
}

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

/* A camera with an explicit up vector, so it can roll with gravity. */
static void look_at(Vec3 from, Vec3 target, Vec3 up, float fov)
{
    eye = from;
    Vec3 f = normal(sub(target, from)), s = normal(cross(f, up)), w = cross(s, f);
    float m[16] = {
        s.x, w.x, -f.x, 0,
        s.y, w.y, -f.y, 0,
        s.z, w.z, -f.z, 0,
        -dot(s, from), -dot(w, from), dot(f, from), 1,
    };
    memcpy(view_matrix, m, sizeof(m));
    float near = 0.3f, far = 60.0f, aspect = (float)WIDTH / HEIGHT, t = 1.0f / tanf(fov * pi / 360.0f);
    float p[16] = {
        t / aspect, 0, 0, 0,
        0, t, 0, 0,
        0, 0, (far + near) / (near - far), -1,
        0, 0, 2 * far * near / (near - far), 0,
    };
    memcpy(projection, p, sizeof(p));
    multiply(view_projection, projection, view_matrix);
}

static bool project(Vec3 p, float *x, float *y, float *w)
{
    const float *m = view_projection;
    float cx = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
    float cy = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
    float cw = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
    if (cw <= 0.2f) return false;
    *x = WIDTH * 0.5f * (1 + cx / cw);
    *y = HEIGHT * 0.5f * (1 - cy / cw);
    if (w) *w = cw;
    return true;
}

/* ---- Level generation ---- */

static float difficulty_holes(void) { return opts.difficulty == 0 ? -0.15f : opts.difficulty == 2 ? 0.15f : 0; }

static int runway_until;
static unsigned walls_seen; /* one bit per wall run on this run */

static Row *row_at(int index)
{
    Row *row = &rows[(index % RING + RING) % RING];
    return row->index == index ? row : NULL;
}

/* The lane in `to` that sits nearest, by angle, to lane `l` of `from`,
 * the same way remap_to() moves the runner at a gate. */
static int lane_across(int from, int l, int to)
{
    int cols = shapes[from].cols;
    float x = (l % cols) + 0.5f - half_width(from);
    Vec3 p = wall_point(from, l / cols, x, 0, 0);
    float angle = atan2f(p.x, -p.y);
    int sides = shapes[to].sides, tc = shapes[to].cols;
    int k = (int)floorf(angle / (2 * pi / sides) + 0.5f);
    k = ((k % sides) + sides) % sides;
    float nx, ny, tx, ty;
    wall_frame(side_angle(to, k), &nx, &ny, &tx, &ty);
    int c = (int)floorf(p.x * tx + p.y * ty + half_width(to));
    c = c < 0 ? 0 : c >= tc ? tc - 1 : c;
    return k * tc + c;
}

static void generate_row(void)
{
    int index = generated++;
    Row *row = &rows[index % RING];
    memset(row, 0, sizeof(*row));
    row->index = index;
    row->cell = -1;

    /* Endless swaps the tunnel shape at a gate every 160-240 rows */
    if (opts.mode == MODE_ENDLESS && index == next_gate) {
        int old = shape_now;
        do shape_now = (int)(next_random() % SHAPE_COUNT); while (shape_now == old);
        next_gate = index + 160 + (int)(next_random() % 81);
        row->gate = true;
        pattern_left = 0;
        lane = lane_hold = lane_across(old, lane, shape_now);
        lane_age = 0;
        runway_until = index + 8; /* a short solid stretch to find your feet */
    }
    row->shape = (uint8_t)shape_now;
    int lanes = shapes[shape_now].sides * shapes[shape_now].cols, cols = shapes[shape_now].cols;

    float progress = opts.mode == MODE_LEVELS ? (opts.level - 1) / (float)(LEVEL_COUNT - 1)
                                              : (index > 1500 ? 1 : index / 1500.0f);
    bool runway = index < 14 || index < runway_until;
    for (int i = 0; i < lanes; ++i) row->tile[i] = SOLID;
    if (opts.mode == MODE_LEVELS && index >= level_length) {
        row->finish = index == level_length;
        return; /* a solid run-out past the finish */
    }
    if (runway || row->gate) return;

    if (pattern_left <= 0) {
        /* pick the next stretch; harder patterns get likelier further in */
        float roll_ = random_unit();
        float hard = progress + difficulty_holes();
        pattern = roll_ < .22f - hard * .12f ? 0 : roll_ < .42f ? 1 : roll_ < .54f ? 2 : roll_ < .64f ? 3
                : roll_ < .74f ? 4 : roll_ < .84f ? 5 : roll_ < .92f ? 6 : 7;
        pattern_left = 6 + (int)(next_random() % 9);
        gap_left = 0;
    }
    --pattern_left;
    float holes = .18f + .32f * progress + difficulty_holes();
    if (holes < .05f) holes = .05f;
    bool gap_row = false;
    switch (pattern) {
    case 0: break; /* solid */
    case 1: for (int i = 0; i < lanes; ++i) if (random_unit() < holes) row->tile[i] = HOLE; break;
    case 2: /* full-ring gaps of 1-3 rows between solid stretches */
        if (gap_left > 0) { --gap_left; gap_row = true; }
        else if (pattern_left % 5 == 2) {
            gap_left = (int)(next_random() % (progress > .5f ? 3 : 2));
            gap_row = true;
        }
        if (gap_row) for (int i = 0; i < lanes; ++i) row->tile[i] = HOLE;
        break;
    case 3: { /* one wall missing, never the lane's */
        int wall = (lane / cols + 1 + (int)(next_random() % (lanes / cols - 1))) % (lanes / cols);
        for (int c = 0; c < cols; ++c) row->tile[wall * cols + c] = HOLE;
        if (random_unit() < holes) for (int i = 0; i < lanes; ++i) if (random_unit() < holes * .5f) row->tile[i] = HOLE;
        break;
    }
    case 4: for (int i = 0; i < lanes; ++i) if (i & 1) row->tile[i] = HOLE; break; /* rails */
    case 5: for (int i = 0; i < lanes; ++i) row->tile[i] = random_unit() < holes * .7f ? HOLE : CRUMBLE; break;
    case 6: for (int i = 0; i < lanes; ++i) if ((i + index) & 1) row->tile[i] = HOLE; break; /* checker */
    default: for (int i = 0; i < lanes; ++i) if (random_unit() < .6f) row->tile[i] = HOLE; break; /* sparse */
    }

    /* the guaranteed lane: wanders one column at most every three rows */
    if (!gap_row) {
        ++lane_age;
        if (lane_age >= 3 && random_unit() < .35f) {
            lane_hold = lane;
            lane = (lane + (random_unit() < .5f ? 1 : lanes - 1)) % lanes;
            lane_age = 0;
        }
        row->tile[lane] = pattern == 5 ? CRUMBLE : SOLID;
        if (lane_age < 2) row->tile[lane_hold] = SOLID;
        if (pattern == 4 || pattern == 6) {
            /* rails and checkers keep a straight lane, so the meander can't break them */
            row->tile[lane_hold] = SOLID;
        }
    }
    /* power cells over a solid tile now and then */
    if (!gap_row && random_unit() < .2f) {
        int pick = (lane + (int)(next_random() % 3) - 1 + lanes) % lanes;
        if (row->tile[pick]) row->cell = (int8_t)pick;
    }
}

static void fill_ahead(void)
{
    int want = (int)dist + VIEW_ROWS + 4;
    while (generated < want) generate_row();
}

/* ---- Save ---- */

typedef struct { uint32_t magic; uint8_t mode, difficulty, level, unlocked, skin, pad[3]; uint32_t best[3]; } SaveData;
enum { SAVE_MAGIC = 0x56525532u };

static void load(void)
{
    FILE *file = fopen(save_path, "rb");
    if (!file) return;
    SaveData data;
    if (fread(&data, sizeof(data), 1, file) == 1 && data.magic == SAVE_MAGIC) {
        opts.mode = data.mode & 1;
        opts.difficulty = data.difficulty < 3 ? data.difficulty : 1;
        opts.skin = data.skin < SKIN_COUNT ? data.skin : 0;
        unlocked = data.unlocked >= 1 && data.unlocked <= LEVEL_COUNT ? data.unlocked : 1;
        opts.level = data.level >= 1 && data.level <= unlocked ? data.level : unlocked;
        for (int i = 0; i < 3; ++i) best[i] = data.best[i];
    }
    fclose(file);
}

static void save(void)
{
    FILE *file = fopen(save_path, "wb");
    if (!file) return;
    SaveData data = {SAVE_MAGIC, opts.mode, opts.difficulty, opts.level, unlocked, opts.skin, {0}, {best[0], best[1], best[2]}};
    fwrite(&data, sizeof(data), 1, file);
    fclose(file);
}

/* ---- Runs ---- */

static void begin_run(void)
{
    rng = 0x9e3779b9u ^ (opts.mode == MODE_LEVELS ? opts.level * 7919u : frame * 2654435761u + 17);
    if (!rng) rng = 1;
    for (int i = 0; i < RING; ++i) rows[i].index = -1;
    generated = 0;
    shape_now = opts.mode == MODE_LEVELS ? (opts.level - 1) % SHAPE_COUNT : 0;
    next_gate = opts.mode == MODE_ENDLESS ? 180 : -1;
    runway_until = 0;
    lane = lane_hold = 0;
    lane_age = pattern_left = gap_left = 0;
    level_length = 100 + 12 * opts.level;
    side = 0; shape_of_player = shape_now;
    dist = 2; speed = 0; h = 0; vy = 0;
    u = shapes[shape_now].cols & 1 ? 0 : 0.5f; /* the middle of a tile */
    lane = (int)floorf(u + half_width(shape_now));
    lane_hold = lane;
    roll = 0;
    grounded = true;
    coyote = jump_buffer = air_frames = flip_flash = 0;
    cells = score = 0;
    walls_seen = 1; /* you start on wall 0 */
    dead = cleared = new_best = paused = picking = false;
    end_timer = 0;
    intro = 60;
    memset(sparks, 0, sizeof(sparks));
    fill_ahead();
    audio_play(SFX_CONFIRM);
}

static void start(uint32_t seed, Difficulty difficulty)
{
    (void)difficulty;
    frame = seed;
    load();
    picking = true;
    paused = dead = cleared = false;
    setup_row = ROW_PLAY;
    setup_age = 0;
    /* an empty attract run for the setup screen to fly through */
    uint8_t mode = opts.mode;
    opts.mode = MODE_ENDLESS;
    begin_run();
    opts.mode = mode;
    picking = true;
    audio_music(MUSIC_VOIDRUN);
}

static void burst(float x, float y, Color color, int count, float power)
{
    for (int i = 0, n = 0; i < 48 && n < count; ++i) {
        if (sparks[i].life) continue;
        float angle = random_unit() * 2 * pi, v = power * (.4f + random_unit());
        sparks[i] = (Spark){x, y, cosf(angle) * v, sinf(angle) * v - power * .5f, 20 + (int)(random_unit() * 20), color};
        ++n;
    }
}

/* Where the runner is now, in the world */
static Vec3 runner_point(float lift)
{
    return wall_point(shape_of_player, side, u, h + lift, -dist);
}

static void lose(void)
{
    dead = true;
    end_timer = 0;
    audio_play(SFX_NEAR_MISS);
    if (opts.mode == MODE_ENDLESS && (score > best[opts.difficulty] || new_best)) {
        if (score > best[opts.difficulty]) best[opts.difficulty] = score;
        new_best = true;
        save();
        char text[32];
        snprintf(text, sizeof(text), "%u points", score);
        celebrate_start("New best!", text, 50);
    } else {
        char text[32];
        if (opts.mode == MODE_ENDLESS) snprintf(text, sizeof(text), "%u points", score);
        else snprintf(text, sizeof(text), "Level %u", opts.level);
        celebrate_lose("Lost in the void!", text, 50);
    }
}

static void clear_level(void)
{
    cleared = true;
    end_timer = 0;
    audio_play(SFX_UPGRADE);
    if (opts.level < LEVEL_COUNT && unlocked < opts.level + 1) unlocked = (uint8_t)(opts.level + 1);
    save();
    char text[32];
    if (opts.level == 1) achievement_unlock(ACH_RUN_FIRST);
    if (opts.level == LEVEL_COUNT) achievement_unlock(ACH_RUN_ALL);
    snprintf(text, sizeof(text), "Level %u of %u", opts.level, LEVEL_COUNT);
    celebrate_start(opts.level == LEVEL_COUNT ? "All clear!" : "Level clear!", text, 10);
}

/* Move onto the new shape at a gate: the nearest wall by angle. */
static void remap_to(int shape)
{
    Vec3 p = runner_point(0);
    float angle = atan2f(p.x, -p.y);
    int sides = shapes[shape].sides;
    int k = (int)floorf(angle / (2 * pi / sides) + 0.5f);
    k = ((k % sides) + sides) % sides;
    float nx, ny, tx, ty;
    wall_frame(side_angle(shape, k), &nx, &ny, &tx, &ty);
    float hw = half_width(shape) - 0.05f;
    u = p.x * tx + p.y * ty;
    if (u > hw) u = hw;
    if (u < -hw) u = -hw;
    side = k;
    shape_of_player = shape;
    walls_seen = 1u << k; /* a new tunnel, a new set of walls */
}

static uint8_t *tile_under(int *lane_out)
{
    Row *row = row_at((int)floorf(dist));
    if (!row) return NULL;
    int cols = shapes[row->shape].cols;
    int c = (int)floorf(u + half_width(row->shape));
    if (c < 0) c = 0;
    if (c >= cols) c = cols - 1;
    int l = side * cols + c;
    if (lane_out) *lane_out = l;
    return &row->tile[l];
}

static void update_tiles(void)
{
    for (int i = 0; i < RING; ++i) {
        Row *row = &rows[i];
        if (row->index < 0) continue;
        for (int l = 0; l < MAX_LANES; ++l) {
            if (row->tile[l] == CRUMBLE && row->timer[l] && --row->timer[l] == 0) {
                row->tile[l] = FALLING;
                row->timer[l] = 40;
            } else if (row->tile[l] == FALLING && row->timer[l] && --row->timer[l] == 0) {
                row->tile[l] = HOLE;
            }
        }
    }
}

static void update_runner(Input input)
{
    const float dt = 1 / 60.0f;
    float mult = opts.difficulty == 0 ? .85f : opts.difficulty == 2 ? 1.15f : 1;
    float target = (opts.mode == MODE_LEVELS ? 6.5f + .18f * opts.level
                                             : 6.5f + fminf(dist / 400, 4.5f)) * mult;
    if (intro) { --intro; target *= (60 - intro) / 60.0f; }
    if (dead) target *= .4f;
    speed += (target - speed) * .08f;
    dist += speed * dt;

    if (dead) {
        /* drift out of the tunnel into space */
        vy -= 32 * dt * .5f;
        h += vy * dt;
        return;
    }

    /* gates swap the tunnel under you */
    Row *here = row_at((int)floorf(dist));
    if (here && here->shape != shape_of_player) remap_to(here->shape);

    float stick = input.analog_x;
    float lateral = (input.held & PSP_CTRL_LEFT) ? -1 : (input.held & PSP_CTRL_RIGHT) ? 1
                  : fabsf(stick) > .25f ? stick : 0;
    u += lateral * (grounded ? 5.5f : 4.5f) * dt;
    if (lateral) run_frame += 1;

    /* past the edge of this wall, the next wall becomes the floor */
    float hw = half_width(shape_of_player);
    int sides = shapes[shape_of_player].sides;
    if (u > hw || u < -hw) {
        int step = u > hw ? 1 : -1;
        side = (side + step + sides) % sides;
        walls_seen |= 1u << side;
        if (walls_seen == (1u << sides) - 1) achievement_unlock(ACH_RUN_WALLS);
        u -= step * 2 * hw;
        flip_flash = 12;
        audio_play(SFX_SPLIT);
    }

    if (input.pressed & (PSP_CTRL_CROSS | PSP_CTRL_UP)) jump_buffer = 6;
    else if (jump_buffer) --jump_buffer;

    uint8_t *tile = tile_under(NULL);
    bool floor_here = tile && (*tile == SOLID || *tile == CRUMBLE);
    if (grounded) {
        if (!floor_here) { grounded = false; coyote = 6; vy = 0; }
        else if (*tile == CRUMBLE) {
            int l;
            tile_under(&l);
            Row *row = row_at((int)floorf(dist));
            if (row && !row->timer[l]) { row->timer[l] = 18; audio_play(SFX_CHECK); }
        }
    } else if (coyote) {
        --coyote;
    }
    if (jump_buffer && (grounded || coyote)) {
        vy = 9.6f;
        grounded = false;
        coyote = jump_buffer = 0;
        audio_play(SFX_POP);
    }
    if (!grounded) {
        ++air_frames;
        vy -= 32 * dt;
        h += vy * dt;
        if (h <= 0 && vy <= 0 && h > -0.35f && floor_here) {
            h = 0; vy = 0; grounded = true;
            if (air_frames > 10) {
                float x, y;
                if (project(runner_point(0), &x, &y, NULL)) burst(x, y, RGB(170, 220, 255), 6, 1.2f);
            }
            air_frames = 0;
        }
        if (h < -4) lose();
    } else {
        ++run_frame;
    }

    /* power cells */
    {
        Row *row = row_at((int)floorf(dist));
        int l = -1;
        tile_under(&l);
        if (row && row->cell >= 0 && !row->taken && row->cell == l && h < 1.6f) {
            row->taken = true;
            ++cells;
            if (cells >= 50) achievement_unlock(ACH_RUN_CELLS);
            audio_play(SFX_SPARK);
            float x, y;
            if (project(runner_point(.6f), &x, &y, NULL)) burst(x, y, RGB(255, 236, 120), 10, 1.8f);
        }
    }

    if (opts.mode == MODE_ENDLESS) {
        score = (unsigned)dist + 10 * cells;
        if (score >= 2000) achievement_unlock(ACH_RUN_LONG);
    }
    if (opts.mode == MODE_LEVELS && dist >= level_length + 0.5f) clear_level();
}

static void animate(void)
{
    /* the camera rolls smoothly to the wall underfoot */
    float want = side_angle(shape_of_player, side), diff = want - roll;
    while (diff > pi) diff -= 2 * pi;
    while (diff < -pi) diff += 2 * pi;
    roll += diff * .13f;
    if (flip_flash) --flip_flash;
    update_tiles();
    for (int i = 0; i < 48; ++i) {
        Spark *s = &sparks[i];
        if (!s->life) continue;
        --s->life;
        s->x += s->vx; s->y += s->vy; s->vy += .12f;
    }
    fill_ahead();
}

static void step_setup(Input input)
{
    ++setup_age;
    /* the attract run: a straight flight down the tunnel */
    dist += 5.0f / 60;
    animate();
    unsigned dir = menu_dpad_press(input);
    int old = setup_row;
    do {
        if (dir & PSP_CTRL_UP) setup_row = (setup_row + ROW_COUNT - 1) % ROW_COUNT;
        if (dir & PSP_CTRL_DOWN) setup_row = (setup_row + 1) % ROW_COUNT;
    } while (setup_row == ROW_LEVEL && opts.mode == MODE_ENDLESS && (dir & (PSP_CTRL_UP | PSP_CTRL_DOWN)));
    if (setup_row != old) audio_play(SFX_MENU);
    int change = dir & PSP_CTRL_LEFT ? -1 : dir & PSP_CTRL_RIGHT ? 1 : 0;
    /* holding Left or Right on the Level row keeps stepping after a short wait */
    static int hold_frames;
    unsigned side_held = input.held & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT);
    hold_frames = side_held && setup_row == ROW_LEVEL ? hold_frames + 1 : 0;
    if (!change && hold_frames > 20 && hold_frames % 5 == 0)
        change = side_held & PSP_CTRL_LEFT ? -1 : 1;
    if (change && setup_row != ROW_PLAY) {
        if (setup_row == ROW_MODE) opts.mode ^= 1;
        else if (setup_row == ROW_LEVEL_DIFF) opts.difficulty = (uint8_t)((opts.difficulty + 3 + change) % 3);
        else if (setup_row == ROW_SKIN) opts.skin = (uint8_t)((opts.skin + SKIN_COUNT + change) % SKIN_COUNT);
        else if (setup_row == ROW_LEVEL) {
            int next = opts.level + change;
            if (next >= 1 && next <= unlocked) opts.level = (uint8_t)next;
            else { audio_play(SFX_DENIED); change = 0; }
        }
        if (change) audio_play(SFX_MENU);
    }
    if (input.pressed & PSP_CTRL_CROSS) {
        save();
        begin_run();
    }
}

static void step(Input input)
{
    ++frame;
    if (picking) { step_setup(input); return; }
    if (dead || cleared) {
        ++end_timer;
        animate();
        if (dead) update_runner(input);
        else { dist += speed / 60; speed *= .97f; }
        if (end_timer > 60 && (input.pressed & PSP_CTRL_CROSS)) {
            if (cleared && opts.level < LEVEL_COUNT) ++opts.level;
            save();
            begin_run();
        }
        return;
    }
    if (input.pressed & PSP_CTRL_START) {
        paused = !paused;
        audio_play(paused ? SFX_PANEL : SFX_CONFIRM);
        /* bank an Endless best now, in case the player quits from the pause menu */
        if (paused && opts.mode == MODE_ENDLESS && score > best[opts.difficulty]) {
            best[opts.difficulty] = score;
            new_best = true;
            save();
        }
        return;
    }
    if (paused) return;
    animate();
    update_runner(input);
}

/* ---- Drawing ---- */

static const void *tile_texture;
static Color tile_texels[64 * 32] __attribute__((aligned(16)));

static void make_tile_texture(void)
{
    /* left half: a bevelled panel; right half: the same panel, cracked */
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x) {
            int tx = x & 31;
            int v = 200;
            if (tx < 2 || y < 2) v = 255;
            else if (tx > 29 || y > 29) v = 110;
            else if ((tx > 4 && tx < 27 && (y == 5 || y == 26)) || (y > 4 && y < 27 && (tx == 5 || tx == 26))) v = 170;
            if (x >= 32) {
                bool crack = (tx == 10 + y / 3 && y < 20) || (tx == 16 - (y - 20) / 2 && y >= 20 && y < 30) ||
                             (y == 14 && tx > 14 && tx < 25) || (tx == 22 && y > 14 && y < 24);
                if (crack) v = 60;
                else v = v * 9 / 10;
            }
            tile_texels[y * 64 + x] = RGB(v, v, v);
        }
    tile_texture = make_texture(tile_texels, 64, 32);
}

static uint32_t abgr(int r, int g, int b)
{
    r = r < 0 ? 0 : r > 255 ? 255 : r;
    g = g < 0 ? 0 : g > 255 ? 255 : g;
    b = b < 0 ? 0 : b > 255 ? 255 : b;
    return 0xff000000u | (uint32_t)b << 16 | (uint32_t)g << 8 | (uint32_t)r;
}

/* Each level gets its own palette; endless drifts through them. */
static void palette(int row_index, int wall, int *r, int *g, int *b)
{
    static const uint8_t hues[][3] = {
        {120, 150, 255}, {90, 230, 200}, {255, 150, 90}, {220, 110, 255}, {140, 230, 110}, {255, 210, 90},
    };
    int k = opts.mode == MODE_LEVELS ? (opts.level - 1) % 6 : (row_index / 240) % 6;
    const uint8_t *c = hues[k];
    int shade = 70 + (wall % 2) * 18;
    *r = c[0] * shade / 100; *g = c[1] * shade / 100; *b = c[2] * shade / 100;
}

enum { MAX_SCENE = 7200 };
static SceneVertex scene[MAX_SCENE];

static unsigned quad(SceneVertex *out, Vec3 a, Vec3 b, Vec3 c, Vec3 d, float u0, float u1, uint32_t color)
{
    SceneVertex va = {u0, 0, color, a.x, a.y, a.z}, vb = {u1, 0, color, b.x, b.y, b.z};
    SceneVertex vc = {u1, 1, color, c.x, c.y, c.z}, vd = {u0, 1, color, d.x, d.y, d.z};
    out[0] = va; out[1] = vb; out[2] = vc;
    out[3] = va; out[4] = vc; out[5] = vd;
    return 6;
}

static void set_camera(void)
{
    /* behind and above the runner, rolled so the current wall is the floor */
    int s = shape_of_player;
    float nx, ny, tx, ty;
    wall_frame(roll, &nx, &ny, &tx, &ty);
    /* low behind the runner; the camera rises with half of a jump, so the
     * alien stays in the lower third of the screen */
    float jump = picking || dead || h < 0 ? 0 : h * .5f;
    float a = apothem(s), lift = 1.15f + jump;
    /* Follow where the runner really is, measured in the rolled frame:
     * stepping onto the next wall moves u from one edge to the other in a
     * single frame, but not the runner, so the camera glides round the
     * corner with the roll instead of jumping sideways. */
    Vec3 feet = wall_point(s, side, u, 0, 0);
    float lateral = picking ? 0 : (feet.x * tx + feet.y * ty) * .55f;
    float floor_x = (a - lift) * nx + lateral * tx, floor_y = (a - lift) * ny + lateral * ty;
    Vec3 from = v3(floor_x, floor_y, -dist + 2.8f);
    float aim = a - .75f - jump;
    Vec3 target = v3(aim * nx + lateral * .5f * tx, aim * ny + lateral * .5f * ty, -dist - 6);
    look_at(from, target, v3(-nx, -ny, 0), 72);
}

static void draw_stars(void)
{
    float c = cosf(-roll), s = sinf(-roll);
    for (int i = 0; i < 90; ++i) {
        uint32_t k = (uint32_t)i * 2654435761u;
        float x = (int)(k % 700) - 350.0f, y = (int)((k >> 10) % 520) - 260.0f;
        float rx = x * c - y * s, ry = x * s + y * c;
        int px = WIDTH / 2 + (int)rx, py = HEIGHT / 2 + (int)ry;
        if (px < 0 || py < 0 || px >= WIDTH || py >= HEIGHT) continue;
        int twinkle = (int)((frame / 8 + i) % 7);
        Color color = twinkle == 0 ? UI_TEXT : (i & 3) == 0 ? RGB(170, 190, 255) : RGB(110, 110, 150);
        rect(px, py, i % 9 == 0 ? 2 : 1, i % 9 == 0 ? 2 : 1, color);
    }
}

static void draw_tunnel(void)
{
    if (!tile_texture) make_tile_texture();
    gpu_scene_begin(projection, view_matrix);
    unsigned n = 0;
    float cam_depth = eye.z;
    int first = (int)floorf(dist) - 3, last = (int)floorf(dist) + VIEW_ROWS;
    for (int r = last; r >= first; --r) { /* far to near: no depth buffer */
        Row *row = row_at(r);
        if (!row) continue;
        float z0 = -(float)r, z1 = -(float)(r + 1);
        if (z0 > cam_depth - 0.5f) continue; /* too close to the camera to clip safely */
        int s = row->shape, cols = shapes[s].cols, sides = shapes[s].sides;
        float hw = half_width(s);
        float depth = (cam_depth - z0);
        float fog = 1 - depth / (VIEW_ROWS + 2);
        if (fog < 0) fog = 0;
        Row *nearer = row_at(r - 1);
        for (int k = 0; k < sides; ++k) {
            int pr, pg, pb;
            palette(r, k, &pr, &pg, &pb);
            for (int c = 0; c < cols; ++c) {
                int l = k * cols + c;
                uint8_t t = row->tile[l];
                if (t == HOLE || n + 12 > MAX_SCENE) continue;
                float x0 = -hw + c, x1 = x0 + 1, drop = 0;
                if (t == FALLING) drop = (40 - row->timer[l]) * (40 - row->timer[l]) * .004f;
                float bright = fog * (t == FALLING ? .6f : 1);
                if (t == CRUMBLE) {
                    /* cracked tiles flicker a little ahead of you, and shake once stepped on */
                    bright *= .82f + .18f * sinf(frame * .22f + l * 1.3f);
                    if (row->timer[l]) drop = sinf(frame * 1.9f + l) * .05f;
                }
                if (row->finish) { pr = 255; pg = 230; pb = 140; bright = fog * (.8f + .2f * sinf(frame * .2f)); }
                if (row->gate) { pr = 140; pg = 255; pb = 230; }
                uint32_t color = abgr((int)(pr * bright), (int)(pg * bright), (int)(pb * bright));
                bool cracked = t == CRUMBLE || t == FALLING;
                float tu0 = cracked ? .5f : 0, tu1 = cracked ? 1 : .5f;
                /* a dark front face where the row in front is missing this tile */
                bool open_front = !nearer || nearer->shape != row->shape || nearer->tile[l] == HOLE;
                if (open_front && !drop) {
                    uint32_t face = abgr((int)(pr * bright * .35f), (int)(pg * bright * .35f), (int)(pb * bright * .35f));
                    n += quad(&scene[n], wall_point(s, k, x0, 0, z0), wall_point(s, k, x1, 0, z0),
                              wall_point(s, k, x1, -.45f, z0), wall_point(s, k, x0, -.45f, z0), tu0, tu1, face);
                }
                n += quad(&scene[n], wall_point(s, k, x0, -drop, z1), wall_point(s, k, x1, -drop, z1),
                          wall_point(s, k, x1, -drop, z0), wall_point(s, k, x0, -drop, z0), tu0, tu1, color);
            }
        }
    }
    if (n) gpu_scene_triangles((SceneTexture){tile_texture, NULL, 64, 32}, SCENE_OPAQUE, scene, n);
    gpu_scene_end();
}

/* An original 16x16 8-bit alien in the old arcade style: a round body with
 * two antennae, side fins, big eyes and stubby legs that patter as it runs.
 * o outline, H/h/s light, mid and shaded body, e eye, w eye glint,
 * m mouth, B antenna tips and fins. The skin picks the colours. */
static const char *const alien[3][16] = {
    { /* run, outer legs out */
        "..oo........oo..",
        "..oBo......oBo..",
        "...oo......oo...",
        "....o.oooo.o....",
        "....ooHHHHoo....",
        "...oHHHHHhhho...",
        "..oHHhhhhhhhso..",
        ".oHhweehhweehso.",
        ".ohheeehheeehso.",
        ".ohhhhhhhhhhhso.",
        "oBohhhmmmmhhsoBo",
        "o.oshhhhhhhhso.o",
        "...osssssssso...",
        "..oho..oo..oho..",
        ".oho...oo...oho.",
        ".oo....oo....oo."
    },
    { /* run, legs in */
        "..oo........oo..",
        "..oBo......oBo..",
        "...oo......oo...",
        "....o.oooo.o....",
        "....ooHHHHoo....",
        "...oHHHHHhhho...",
        "..oHHhhhhhhhso..",
        ".oHhweehhweehso.",
        ".ohheeehheeehso.",
        ".ohhhhhhhhhhhso.",
        "oBohhhmmmmhhsoBo",
        "o.oshhhhhhhhso.o",
        "...osssssssso...",
        "...oho.oo.oho...",
        "...oho.oo.oho...",
        "..ooo..oo..ooo.."
    },
    { /* jump: fins up, legs tucked */
        "..oo........oo..",
        "..oBo......oBo..",
        "...oo......oo...",
        "....o.oooo.o....",
        "....ooHHHHoo....",
        "...oHHHHHhhho...",
        "..oHHhhhhhhhso..",
        ".oHhweehhweehso.",
        ".ohheeehheeehso.",
        "BohhhhhhhhhhhsoB",
        ".oohhhmmmmhhsoo.",
        "..oshhhhhhhhso..",
        "...osssssssso...",
        "...oo.oooo.oo...",
        "................",
        "................"
    },
};

typedef struct { const char *name; uint8_t light[3], mid[3], shade[3], eye[3], glint[3], belt[3]; } Skin;
static const Skin skins[] = {
    {"Grey",   {206, 212, 222}, {150, 156, 170}, {98, 102, 118},  {10, 10, 18},  {150, 170, 255}, {90, 200, 255}},
    {"Green",  {176, 240, 150}, {110, 200, 110}, {58, 128, 70},   {10, 14, 12},  {190, 255, 190}, {255, 220, 80}},
    {"Nebula", {176, 204, 255}, {112, 150, 232}, {60, 80, 160},   {12, 8, 30},   {255, 170, 240}, {255, 120, 220}},
    {"Ember",  {255, 176, 146}, {222, 112, 92},  {150, 60, 50},   {24, 8, 8},    {255, 220, 150}, {255, 230, 120}},
    {"Shadow", {104, 104, 136}, {62, 62, 84},    {32, 32, 46},    {255, 60, 80}, {255, 210, 210}, {170, 90, 255}},
    {"Gold",   {255, 236, 150}, {230, 190, 80},  {168, 120, 40},  {30, 20, 6},   {255, 255, 255}, {120, 220, 255}},
};
_Static_assert(sizeof(skins) / sizeof(skins[0]) == SKIN_COUNT, "one entry per skin");

static Color alien_color(char c, int skin)
{
    const Skin *k = &skins[skin];
    const uint8_t *v;
    switch (c) {
    case 'o': return RGB(14, 16, 24);
    case 'H': v = k->light; break;
    case 'h': v = k->mid; break;
    case 's': v = k->shade; break;
    case 'e': v = k->eye; break;
    case 'w': v = k->glint; break;
    case 'm': v = k->eye; break;
    case 'B': v = k->belt; break;
    default: return RGB(255, 0, 255);
    }
    return RGB(v[0], v[1], v[2]);
}

/* Draw one frame of the alien with its feet centred on (cx, bottom). */
static void blit_alien(int frame_index, int cx, int bottom, int px, int skin)
{
    int ox = cx - 8 * px, oy = bottom - 16 * px;
    for (int y = 0; y < 16; ++y) {
        const char *line = alien[frame_index][y];
        for (int x = 0; x < 16 && line[x]; ++x) {
            char c = line[x];
            if (c == '.') continue;
            rect(ox + x * px, oy + y * px, px, px, alien_color(c, skin));
        }
    }
}

static void draw_runner(void)
{
    if (picking) return;
    float fx, fy, hx, hy, w;
    Vec3 feet = runner_point(0), head = runner_point(1.0f);
    if (!project(feet, &fx, &fy, &w) || !project(head, &hx, &hy, NULL)) return;
    float tall = sqrtf((hx - fx) * (hx - fx) + (hy - fy) * (hy - fy));
    int px = (int)(tall / 14 + .5f);
    if (px < 1) px = 1;
    if (px > 4) px = 4;
    /* shadow on the floor while airborne */
    if (!grounded && !dead) {
        float sx, sy;
        Vec3 ground = wall_point(shape_of_player, side, u, 0, -dist);
        if (project(ground, &sx, &sy, NULL) && h > 0) {
            int r = (int)(px * 4 / (1 + h * .5f));
            half_tint_rect((int)sx - r, (int)sy - r / 3, 2 * r, r / 2 + 1, RGB(0, 0, 0));
        }
    }
    int frame_index = !grounded ? 2 : (run_frame / 6) & 1;
    blit_alien(frame_index, (int)fx, (int)fy + px, px, opts.skin);
}

static void draw_cells(void)
{
    int first = (int)floorf(dist), last = first + VIEW_ROWS - 4;
    for (int r = last; r >= first; --r) {
        Row *row = row_at(r);
        if (!row || row->cell < 0 || row->taken) continue;
        int cols = shapes[row->shape].cols;
        float x = -half_width(row->shape) + row->cell % cols + .5f;
        float bob = sinf(frame * .12f + r) * .12f;
        Vec3 p = wall_point(row->shape, row->cell / cols, x, .55f + bob, -(float)r - .5f);
        float sx, sy, w;
        if (!project(p, &sx, &sy, &w)) continue;
        int radius = (int)(60 / w);
        if (radius < 1) radius = 1;
        if (radius > 10) radius = 10;
        disk((int)sx, (int)sy, radius + 1, RGB(120, 90, 20));
        disk((int)sx, (int)sy, radius, RGB(255, 214, 80));
        if (radius > 2) disk((int)sx - radius / 3, (int)sy - radius / 3, radius / 3, RGB(255, 250, 220));
    }
}

static void draw_hud(void)
{
    char text[40];
    for (int i = 0; i < 48; ++i) {
        const Spark *s = &sparks[i];
        if (s->life) rect((int)s->x, (int)s->y, 2, 2, s->color);
    }
    half_tint_rect(0, 0, WIDTH, 24, RGB(4, 4, 12));
    if (opts.mode == MODE_LEVELS) {
        snprintf(text, sizeof(text), "Level %u", opts.level);
        label(10, 8, 1, UI_TEXT, text);
        float done = dist / level_length;
        if (done > 1) done = 1;
        rect(80, 10, 220, 5, RGB(30, 30, 60));
        rect(80, 10, (int)(220 * done), 5, RGB(140, 230, 255));
    } else {
        snprintf(text, sizeof(text), "%u", score);
        label(10, 4, 2, UI_TEXT, text);
        snprintf(text, sizeof(text), "Best %u", best[opts.difficulty] > score ? best[opts.difficulty] : score);
        label(10 + label_width(2, "000000") + 10, 8, 1, RGB(255, 214, 96), text);
    }
    snprintf(text, sizeof(text), "%u", cells);
    int x = 470 - label_width(1, text);
    label(x, 8, 1, RGB(255, 214, 80), text);
    disk(x - 9, 11, 4, RGB(255, 214, 80));
    if (flip_flash) {
        /* a quick edge glow when gravity turns */
        Color glow = RGB(140, 230, 255);
        rect(0, 24, WIDTH, 2, glow);
        rect(0, 238, WIDTH, 2, glow);
    }
}

static const char *const mode_names[] = {"Levels", "Endless"};
static const char *const level_names[] = {"Easy", "Normal", "Hard"};

static void draw_title(int cx, int y)
{
    static const char title[] = "VOIDRUN";
    int width = label_width(3, title), x = cx - width / 2;
    for (int i = 0; title[i]; ++i) {
        char letter[2] = {title[i], 0};
        int drop = setup_age < 18 + i * 3 ? (18 + i * 3 - setup_age) * 5 : 0;
        int wave = (int)(sinf(frame * .08f + i * .7f) * 2);
        label(x + 2, y + wave - drop + 2, 3, RGB(10, 4, 30), letter);
        label(x, y + wave - drop, 3, (frame / 4 + i) % 14 == 0 ? UI_TEXT : RGB(150, 200, 255), letter);
        x += label_width(3, letter);
    }
}

static void draw_setup(void)
{
    half_tint_rect(70, 10, 340, 226, RGB(6, 6, 20));
    draw_title(WIDTH / 2, 20);
    char level_text[16];
    snprintf(level_text, sizeof(level_text), "%u / %u", opts.level, unlocked);
    const char *names[ROW_COUNT] = {"Mode", "Difficulty", "Level", "Skin", NULL};
    const char *values[ROW_COUNT] = {mode_names[opts.mode], level_names[opts.difficulty], level_text,
                                     skins[opts.skin].name, NULL};
    for (int r = 0; r < ROW_COUNT; ++r) {
        int slide = setup_age < 8 + r * 4 ? (8 + r * 4 - setup_age) * 26 : 0;
        int y = 56 + r * 28, x = 70 + slide;
        bool focused = r == setup_row;
        if (r == ROW_LEVEL && opts.mode == MODE_ENDLESS) continue;
        if (r == ROW_PLAY) {
            int pulse = focused ? (int)(sinf(frame * .2f) * 2) : 0;
            ui_card(x + 70 - pulse, y, 160 + 2 * pulse, 24, focused);
            ui_center(x + 150, y + 4, 2, focused ? UI_TEXT : UI_MUTED, "Run");
            continue;
        }
        ui_card(x, y, 260, 24, focused);
        label(x + 14, y + 8, 1, focused ? UI_TEXT : UI_MUTED, names[r]);
        int vx = x + 196, vw = label_width(1, values[r]);
        label(vx - vw / 2, y + 8, 1, focused ? RGB(150, 220, 255) : UI_TEXT, values[r]);
        if (focused) {
            int nudge = (frame / 10) & 1;
            label(vx - 50 - nudge, y + 8, 1, UI_ACCENT, "<");
            label(vx + 44 + nudge, y + 8, 1, UI_ACCENT, ">");
        }
    }
    const char *info = setup_row == ROW_MODE
        ? (opts.mode == MODE_LEVELS ? "20 tunnels, each a little longer and faster" : "One tunnel that never ends; the shape keeps changing")
        : setup_row == ROW_LEVEL_DIFF ? (opts.difficulty == 0 ? "Slower, with fewer holes" : opts.difficulty == 1 ? "The standard run" : "Faster, with more holes")
        : setup_row == ROW_LEVEL ? "Clear a level to unlock the next"
        : setup_row == ROW_SKIN ? "Pick your alien's colours"
        : "Walk off a wall's edge to run on the next one";
    /* the chosen alien, running on the spot beside the menu */
    ui_card(338, 56, 72, 108, setup_row == ROW_SKIN);
    blit_alien((frame / 8) & 1, 374, 150, 4, opts.skin);
    ui_center(374, 152, 1, UI_MUTED, skins[opts.skin].name);
    ui_center(WIDTH / 2, 200, 1, UI_MUTED, info);
    char text[40];
    if (opts.mode == MODE_ENDLESS) snprintf(text, sizeof(text), "Best on %s: %u", level_names[opts.difficulty], best[opts.difficulty]);
    else snprintf(text, sizeof(text), "Levels unlocked: %u of %u", unlocked, LEVEL_COUNT);
    ui_center(WIDTH / 2, 216, 1, RGB(255, 214, 96), text);
    control_guide(250, (const ControlHint[]){
        {BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_DPAD_HORIZONTAL, "Change"},
        {BUTTON_CONFIRM, "Run"}, {BUTTON_BACK, "Back"}
    }, 4);
}

static void draw(MenuAction focus)
{
    gpu_begin();
    for (int y = 0; y < HEIGHT; y += 8) {
        int t = y * 10 / HEIGHT;
        rect(0, y, WIDTH, 8, RGB(6 + t, 4, 18 + t * 2));
    }
    set_camera();
    draw_stars();
    draw_tunnel();
    if (picking) { draw_setup(); return; }
    draw_cells();
    draw_runner();
    draw_hud();
    if (!paused && !dead && !cleared && dist < 30) {
        gameplay_guide(214, (const ControlHint[]){
            {BUTTON_DPAD_HORIZONTAL, "Move"}, {BUTTON_CONFIRM, "Jump"}, {BUTTON_START, "Pause"}
        }, 3);
    }
    if (dead && end_timer < 60 && end_timer > 10)
        ui_center(WIDTH / 2, 110, 2, RGB(255, 140, 160), "Lost in the void");
    if (paused || ((dead || cleared) && end_timer > 60)) {
        char detail[64];
        if (opts.mode == MODE_ENDLESS)
            snprintf(detail, sizeof(detail), "Score %u   Best %u\nDistance %u   Cells %u", score, best[opts.difficulty], (unsigned)dist, cells);
        else
            snprintf(detail, sizeof(detail), "Level %u of %u\nCells %u", opts.level, LEVEL_COUNT, cells);
        ui_menu_primary = cleared ? (opts.level < LEVEL_COUNT ? "Next level" : "Play again") : "Try again";
        ui_game_menu("Voidrun", paused ? "Paused" : cleared ? "Level clear!" : new_best ? "New best!" : "Lost in the void",
                     paused ? NULL : detail, paused, false, focus);
        ui_menu_primary = NULL;
    }
}

static bool pause_menu_open(void) { return paused && !dead && !cleared; }
static bool run_ended(void) { return (dead || cleared) && end_timer > 60; }
static bool setup_menu_open(void) { return picking; }

const Game runner_game = {"voidrun", "Tunnel runner", start, step, draw,
                          pause_menu_open, run_ended, setup_menu_open};

/* ---- The launcher cover: a raycast tunnel with the name on it ---- */

static const uint8_t font5x7[7][7] = { /* V O I D R U N */
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0a, 0x04}, {0x0e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e},
    {0x0e, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0e}, {0x1e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1e},
    {0x1e, 0x11, 0x11, 0x1e, 0x14, 0x12, 0x11}, {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e},
    {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11},
};

const Color *runner_cover(void)
{
    static Color art[RUNNER_COVER_W * RUNNER_COVER_H];
    static bool made;
    if (made) return art;
    made = true;
    const int cx = 70, cy = 36;
    for (int y = 0; y < RUNNER_COVER_H; ++y)
        for (int x = 0; x < RUNNER_COVER_W; ++x) {
            float dx = x - cx, dy = (y - cy) * 1.2f;
            /* a square tunnel: distance from the polygon edge sets depth */
            float edge = fmaxf(fabsf(dx), fabsf(dy));
            if (edge < 3) { art[y * RUNNER_COVER_W + x] = RGB(4, 2, 12); continue; }
            float depth = 420 / edge, along = dx * dx > dy * dy ? dy / fabsf(dx) : dx / fabsf(dy);
            int tile_z = (int)depth, tile_x = (int)floorf((along + 1) * 2);
            bool hole = ((tile_z * 7 + tile_x * 3) % 11) == 0 && tile_z > 6;
            float fog = 1 - depth / 40;
            if (fog < 0) fog = 0;
            Color c;
            if (hole || fog <= 0) {
                bool star = ((x * 31 + y * 17) % 53) == 0;
                c = star ? RGB(200, 200, 255) : RGB(6, 4, 18);
            } else {
                bool line = (depth - tile_z) < .12f || fabsf((along + 1) * 2 - tile_x) < .06f * depth / 8;
                int base = line ? 60 : 200;
                c = RGB((int)(120 * base / 200 * fog), (int)(150 * base / 200 * fog), (int)(255 * base / 200 * fog));
            }
            art[y * RUNNER_COVER_W + x] = c;
        }
    /* the name, in chunky pixels with a dark outline */
    const int scale = 3, letter_w = 6 * scale, total = 7 * letter_w - scale, ox = (RUNNER_COVER_W - total) / 2, oy = 6;
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < 7; ++i)
            for (int r = 0; r < 7; ++r)
                for (int col = 0; col < 5; ++col) {
                    if (!(font5x7[i][r] >> (4 - col) & 1)) continue;
                    for (int yy = pass ? 0 : -1; yy < scale + (pass ? 0 : 1); ++yy)
                        for (int xx = (pass ? 0 : -1); xx < scale + (pass ? 0 : 1); ++xx) {
                            int px = ox + i * letter_w + col * scale + xx, py = oy + r * scale + yy;
                            if (px < 0 || py < 0 || px >= RUNNER_COVER_W || py >= RUNNER_COVER_H) continue;
                            art[py * RUNNER_COVER_W + px] = pass ? (r < 3 ? RGB(200, 240, 255) : RGB(120, 200, 255))
                                                                 : RGB(10, 6, 30);
                        }
                }
    /* the alien running in the tunnel */
    for (int y = 0; y < 16; ++y) {
        const char *line = alien[0][y];
        for (int x = 0; x < 16 && line[x]; ++x)
            if (line[x] != '.') art[(52 + y) * RUNNER_COVER_W + 62 + x] = alien_color(line[x], 0);
    }
    return art;
}
