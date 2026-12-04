#include "arcade.h"
#include "arena_grid.h"
#include "mote_skins.h"
#include <math.h>
#include <pspctrl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum {
    SWIMMERS = 12, PIECES = 16, FOOD = 1140, EJECTED = 64, BLOOMS = 24, START_BLOOMS = 16,
    POOL_W = 2900, POOL_H = 2900, GRID_STEP = 14, START_MASS = 40,
    FOOD_MASS = 2, EJECT_MASS = 13, EJECT_COST = 18,
    SPLIT_MASS = 35, MERGE_DELAY = 900, SEPARATION_DELAY = 31,
    BLOOM_MASS = 100, SPAWN_GRACE = 120
};

typedef struct { float x, y; } Vec;
typedef struct {
    Vec pos, kick;
    unsigned mass, merge_wait, settle;
} Cell;
typedef struct {
    Cell cells[PIECES];
    Vec target;
    unsigned respawn;
} Swimmer;
typedef struct { Vec pos, velocity; unsigned life; } Pellet;
typedef struct { Vec pos, kick; unsigned mass; } Bloom;

static Swimmer swimmers[SWIMMERS];
static Vec food[FOOD];
static ArenaGrid food_grid;
static GridLink food_links[FOOD];
static uint16_t eaten_food[FOOD];
static Pellet ejected[EJECTED];
static Bloom blooms[BLOOMS];
static Vec camera, aim;
static float zoom;
static unsigned frames, high, eject_wait;
static bool paused, picking_skin;
static Difficulty difficulty = DIFFICULTY_NORMAL;
static int selected_skin;
static uint32_t rng;

static const char *const names[SWIMMERS] = {
    "YOU", "REEF", "SABLE", "TIDE", "NORI", "PEARL",
    "BRINE", "ELVER", "ATOLL", "KELP", "SILT", "COVE"
};
static const Color pigment[] = {
    RGB(0, 218, 241), RGB(251, 99, 127), RGB(186, 54, 249),
    RGB(252, 179, 27), RGB(51, 137, 255), RGB(114, 226, 15)
};
static const Color cell_rim[] = {
    RGB(0, 171, 204), RGB(199, 50, 90), RGB(137, 29, 196),
    RGB(211, 128, 6), RGB(32, 89, 211), RGB(75, 174, 0)
};
static const Color nutrient[] = {
    RGB(239, 17, 57), RGB(0, 159, 248), RGB(214, 18, 244), RGB(137, 242, 0),
    RGB(0, 217, 241), RGB(254, 196, 0), RGB(8, 219, 29), RGB(20, 73, 245)
};
static const Color ink = RGB(8, 24, 35);
static const Color paper = RGB(240, 249, 252);
static const Color grid = RGB(221, 232, 237);
static const Color wall = RGB(0, 0, 0);
static const Color white = RGB(255, 255, 255);
static const Color panel = UI_CARD;

static float clamp(float x, float lo, float hi) { return fmaxf(lo, fminf(hi, x)); }
static Vec add(Vec a, Vec b) { return (Vec){a.x + b.x, a.y + b.y}; }
static Vec sub(Vec a, Vec b) { return (Vec){a.x - b.x, a.y - b.y}; }
static Vec scale(Vec v, float n) { return (Vec){v.x * n, v.y * n}; }
static float norm_sq(Vec v) { return v.x * v.x + v.y * v.y; }

static Vec unit(Vec v)
{
    float d = norm_sq(v);
    return d > 0.0001f ? scale(v, 1 / sqrtf(d)) : (Vec){0, 0};
}

static float random_unit(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (rng >> 8) / 16777216.0f;
}

static Vec random_pos(float margin)
{
    float angle = random_unit() * 6.2831853f;
    float distance = sqrtf(random_unit()) * (POOL_W / 2 - margin);
    return (Vec){POOL_W / 2 + cosf(angle) * distance, POOL_H / 2 + sinf(angle) * distance};
}

static float radius(unsigned mass) { return fminf(160, 2.35f * sqrtf(mass)); }

static float zoom_for_spread(float spread)
{
    return clamp(1.28f - spread * 0.0062f, 0.45f, 1.18f);
}

static Vec bound(Vec pos, float margin)
{
    Vec center = {POOL_W / 2, POOL_H / 2};
    Vec offset = sub(pos, center);
    float limit = POOL_W / 2 - margin;
    return norm_sq(offset) > limit * limit ? add(center, scale(unit(offset), limit)) : pos;
}

static unsigned total_mass(const Swimmer *swimmer)
{
    unsigned total = 0;
    for (int i = 0; i < PIECES; ++i) total += swimmer->cells[i].mass;
    return total;
}

static Vec mass_center(const Swimmer *swimmer, unsigned mass)
{
    Vec center = {0, 0};
    for (int i = 0; i < PIECES; ++i) {
        const Cell *cell = &swimmer->cells[i];
        center = add(center, scale(cell->pos, cell->mass / (float)mass));
    }
    return center;
}

static float separation(const Cell *a, const Cell *b)
{
    return norm_sq(sub(a->pos, b->pos));
}

static void spawn(int id, Vec pos, unsigned mass)
{
    swimmers[id] = (Swimmer){0};
    swimmers[id].cells[0] = (Cell){.pos = pos, .mass = mass};
    swimmers[id].target = pos;
}

static bool try_respawn(int id)
{
    Vec pos = random_pos(44);
    for (int n = 0; n < SWIMMERS; ++n) {
        for (int i = 0; i < PIECES; ++i) {
            const Cell *cell = &swimmers[n].cells[i];
            if (!cell->mass) continue;
            float safe = radius(cell->mass) + 80;
            if (norm_sq(sub(pos, cell->pos)) < safe * safe) return false;
        }
    }
    spawn(id, pos, 22 + (unsigned)(random_unit() * 96));
    return true;
}

static void start(uint32_t seed)
{
    rng = seed ? seed : 1;
    frames = eject_wait = 0;
    paused = false;
    picking_skin = false;
    prepare_mote_skins();
    aim = (Vec){1, 0};
    zoom = zoom_for_spread(radius(START_MASS));
    memset(swimmers, 0, sizeof(swimmers));
    memset(ejected, 0, sizeof(ejected));
    memset(blooms, 0, sizeof(blooms));
    camera = (Vec){POOL_W / 2, POOL_H / 2};
    spawn(0, camera, START_MASS);
    for (int id = 1; id < SWIMMERS; ++id)
        for (int attempt = 0; attempt < 24 && !total_mass(&swimmers[id]); ++attempt)
            try_respawn(id);
    for (int i = 0; i < FOOD; ++i)
        do food[i] = random_pos(10); while (norm_sq(sub(food[i], camera)) < 32 * 32);
    food[0] = add(camera, (Vec){40, 0});
    food[1] = add(camera, (Vec){64, 9});
    grid_reset(&food_grid, food_links, FOOD, 0);
    for (unsigned i = 0; i < FOOD; ++i)
        grid_place(&food_grid, i, food[i].x, food[i].y);
    for (int i = 0; i < START_BLOOMS; ++i) {
        Vec pos;
        do pos = random_pos(34); while (norm_sq(sub(pos, camera)) < 125 * 125);
        blooms[i] = (Bloom){.pos = pos, .mass = BLOOM_MASS};
    }
}

static void open_skin_picker(uint32_t seed, Difficulty selected_difficulty)
{
    difficulty = selected_difficulty;
    rng = seed;
    picking_skin = true;
    paused = false;
    prepare_mote_skins();
}

static int free_cell(const Swimmer *swimmer)
{
    for (int i = 0; i < PIECES; ++i)
        if (!swimmer->cells[i].mass) return i;
    return -1;
}

static void throw_piece(Swimmer *swimmer, Cell *parent, int slot, unsigned mass, Vec direction)
{
    parent->mass -= mass;
    parent->merge_wait = (unsigned)fmaxf(MERGE_DELAY, radius(parent->mass) * 17);
    parent->settle = SEPARATION_DELAY;
    swimmer->cells[slot] = (Cell){
        .pos = bound(parent->pos, radius(mass)), .kick = scale(direction, 10.2f),
        .mass = mass, .merge_wait = (unsigned)fmaxf(MERGE_DELAY, radius(mass) * 17),
        .settle = SEPARATION_DELAY
    };
}

static Vec target_direction(const Swimmer *swimmer, const Cell *cell, Vec fallback)
{
    Vec offset = sub(swimmer->target, cell->pos);
    return norm_sq(offset) > 1.0f ? unit(offset) : fallback;
}

static void split(Swimmer *swimmer, Vec fallback)
{
    /* Only cells present at the start of this action can divide. */
    unsigned original = 0;
    for (int i = 0; i < PIECES; ++i)
        if (swimmer->cells[i].mass >= SPLIT_MASS) original |= 1u << i;

    for (int i = 0; i < PIECES; ++i) {
        if (!(original & (1u << i))) continue;
        int slot = free_cell(swimmer);
        if (slot < 0) return;
        Cell *parent = &swimmer->cells[i];
        throw_piece(swimmer, parent, slot, parent->mass / 2, target_direction(swimmer, parent, fallback));
    }
}

static void eject(Swimmer *swimmer, Vec fallback)
{
    for (int i = 0; i < PIECES; ++i) {
        Cell *cell = &swimmer->cells[i];
        if (cell->mass < SPLIT_MASS) continue;
        Vec direction = target_direction(swimmer, cell, fallback);

        Vec nozzle = add(cell->pos, scale(direction, radius(cell->mass - EJECT_COST) + 5));
        if (norm_sq(sub(nozzle, bound(nozzle, 4))) > 0.01f) continue;
        for (int slot = 0; slot < EJECTED; ++slot) {
            if (ejected[slot].life) continue;
            cell->mass -= EJECT_COST;
            ejected[slot] = (Pellet){.pos = nozzle, .velocity = scale(direction, 8.2f), .life = 600};
            break;
        }
    }
}

static bool can_absorb(const Cell *bigger, const Cell *smaller)
{
    if (!bigger->mass || !smaller->mass || bigger->mass * 400u < smaller->mass * 529u) return false;
    float distance = separation(bigger, smaller);
    if (distance >= 160 * 160) return false;
    float reach = radius(bigger->mass) - radius(smaller->mass) / 3;
    return distance < reach * reach;
}

static Vec bot_target(int id, const Cell *lead, bool *attack)
{
    float nearest = 1e12f;
    Vec goal = lead->pos;
    GridQuery query = grid_query(&food_grid, lead->pos.x, lead->pos.y, 256, 256);
    for (int i; (i = grid_next(&query)) >= 0;) {
        float d = norm_sq(sub(food[i], lead->pos));
        if (d < nearest) {
            nearest = d;
            goal = food[i];
        }
    }
    if (nearest >= 256 * 256) {
        for (int i = 0; i < FOOD; ++i) {
            float d = norm_sq(sub(food[i], lead->pos));
            if (d < nearest) {
                nearest = d;
                goal = food[i];
            }
        }
    }
    Vec flee = {0, 0};
    float chase_range = difficulty == DIFFICULTY_HARD ? 215 : 165;
    float chase_dist = chase_range * chase_range;
    unsigned prey = 0;
    for (int other = 0; other < SWIMMERS; ++other) {
        if (id == other || (other == 0 && frames < SPAWN_GRACE)) continue;
        for (int i = 0; i < PIECES; ++i) {
            const Cell *cell = &swimmers[other].cells[i];
            if (!cell->mass) continue;
            Vec offset = sub(cell->pos, lead->pos);
            float d = norm_sq(offset);
            float threat = 135 + radius(cell->mass);
            if (cell->mass * 400u >= lead->mass * 529u && d < threat * threat)
                flee = sub(flee, scale(unit(offset), 1 - sqrtf(d) / threat));
            if (difficulty != DIFFICULTY_EASY &&
                lead->mass * 400u >= cell->mass * 529u && d < chase_dist) {
                goal = cell->pos;
                chase_dist = d;
                prey = cell->mass;
            }
        }
    }
    if (difficulty != DIFFICULTY_EASY) {
        for (int i = 0; i < BLOOMS; ++i) {
            const Bloom *bloom = &blooms[i];
            if (!bloom->mass || lead->mass * 400u < bloom->mass * 529u) continue;
            Vec offset = sub(bloom->pos, lead->pos);
            float d = norm_sq(offset);
            float avoid_radius = radius(lead->mass) + radius(bloom->mass) + 16;
            if (d < avoid_radius * avoid_radius)
                flee = sub(flee, scale(unit(offset), 1 - sqrtf(d) / avoid_radius));
        }
    }
    if (norm_sq(flee) >= 0.01f) {
        *attack = false;
        return bound(add(lead->pos, scale(unit(flee), 160)), radius(lead->mass));
    }
    float split_range = difficulty == DIFFICULTY_HARD ? 103 : 84;
    *attack = prey && lead->mass / 2 * 400u >= prey * 529u && chase_dist < split_range * split_range;
    return bound(goal, 6);
}

static void move_swimmer(Swimmer *swimmer)
{
    for (int i = 0; i < PIECES; ++i) {
        Cell *cell = &swimmer->cells[i];
        if (!cell->mass) continue;
        float r = radius(cell->mass);
        float speed = 7.0f * powf(r, -0.439f);
        Vec offset = sub(swimmer->target, cell->pos);
        Vec motion = scale(unit(offset), fminf(speed, sqrtf(norm_sq(offset))));
        cell->pos = bound(add(cell->pos, add(motion, cell->kick)), r);
        cell->kick = scale(cell->kick, 0.89f);
        if (cell->merge_wait) --cell->merge_wait;
        if (cell->settle) --cell->settle;

        for (int j = 0; j < i; ++j) {
            Cell *other = &swimmer->cells[j];
            if (!other->mass || other->settle || cell->settle) continue;
            Vec offset = sub(cell->pos, other->pos);
            float distance = sqrtf(norm_sq(offset));
            float other_r = radius(other->mass);
            bool ready = !cell->merge_wait && !other->merge_wait;
            if (ready && distance < fmaxf(r, other_r) - fminf(r, other_r) / 3) {
                float share = (float)cell->mass / (cell->mass + other->mass);
                other->mass += cell->mass;
                other->pos = bound(add(other->pos, scale(offset, share)), radius(other->mass));
                cell->mass = 0;
                break;
            }
            float overlap = r + other_r - distance;
            if (!ready && overlap > 0) {
                Vec direction = distance > 0.01f ? scale(offset, 1 / distance) : (Vec){1, 0};
                float share = cell->mass / (float)(cell->mass + other->mass);
                Vec shift = scale(direction, overlap * 0.60f);
                cell->pos = bound(add(cell->pos, scale(shift, 1 - share)), r);
                other->pos = bound(sub(other->pos, scale(shift, share)), other_r);
            }
        }
    }
}

static void move_blooms(void)
{
    int active = 0, free_slot = -1;
    for (int i = 0; i < BLOOMS; ++i) {
        Bloom *bloom = &blooms[i];
        if (!bloom->mass) {
            free_slot = i;
            continue;
        }
        ++active;
        bloom->pos = bound(add(bloom->pos, bloom->kick), radius(bloom->mass));
        bloom->kick = scale(bloom->kick, 0.90f);
    }
    if (active < START_BLOOMS && frames % 90 == 0)
        blooms[free_slot] = (Bloom){.pos = random_pos(38), .mass = BLOOM_MASS};

    for (int i = 0; i < BLOOMS; ++i) {
        Bloom *bloom = &blooms[i];
        if (!bloom->mass) continue;
        for (int n = 0; n < EJECTED; ++n) {
            Pellet *pellet = &ejected[n];
            float reach = radius(bloom->mass) - 2;
            if (!pellet->life || norm_sq(sub(pellet->pos, bloom->pos)) >= reach * reach) continue;
            if (bloom->mass + EJECT_MASS >= BLOOM_MASS * 2) {
                int slot = 0;
                while (slot < BLOOMS && blooms[slot].mass) ++slot;
                if (slot == BLOOMS) break;
                Vec direction = unit(pellet->velocity);
                blooms[slot] = (Bloom){.pos = bloom->pos, .kick = scale(direction, 8.6f),
                                       .mass = BLOOM_MASS};
                bloom->mass = BLOOM_MASS;
            } else {
                bloom->mass += EJECT_MASS;
            }
            pellet->life = 0;
        }
    }
}

static void pop_cell(Swimmer *swimmer, Cell *cell, unsigned added_mass)
{
    cell->mass += added_mass;
    unsigned splits = cell->mass / 30 - 1;
    int slots[PIECES - 1];
    unsigned count = 0;
    for (int i = 0; i < PIECES && count < splits; ++i)
        if (!swimmer->cells[i].mass) slots[count++] = i;
    for (unsigned i = 0; i < count; ++i) {
        float angle = random_unit() * 6.2831853f;
        throw_piece(swimmer, cell, slots[i], cell->mass / (count - i + 1),
                    (Vec){cosf(angle), sinf(angle)});
    }
}

static void eat(void)
{
    for (int id = 0; id < SWIMMERS; ++id) {
        for (int i = 0; i < PIECES; ++i) {
            Cell *cell = &swimmers[id].cells[i];
            if (!cell->mass) continue;
            float r = radius(cell->mass);
            GridQuery query = grid_query(&food_grid, cell->pos.x, cell->pos.y, r, r);
            unsigned eaten = 0;
            for (int n; (n = grid_next(&query)) >= 0;) {
                if (norm_sq(sub(cell->pos, food[n])) >= r * r) continue;
                cell->mass += FOOD_MASS;
                eaten_food[eaten++] = (uint16_t)n;
            }
            for (unsigned i = 0; i < eaten; ++i) {
                unsigned n = eaten_food[i];
                food[n] = random_pos(10);
                grid_place(&food_grid, n, food[n].x, food[n].y);
            }
            for (int n = 0; n < EJECTED; ++n) {
                if (!ejected[n].life || ejected[n].life > 582) continue;
                if (norm_sq(sub(cell->pos, ejected[n].pos)) >= r * r) continue;
                cell->mass += EJECT_MASS;
                ejected[n].life = 0;
            }
            for (int n = 0; n < BLOOMS; ++n) {
                Bloom *bloom = &blooms[n];
                Cell hazard = {.pos = bloom->pos, .mass = bloom->mass};
                if (can_absorb(cell, &hazard)) {
                    pop_cell(&swimmers[id], cell, bloom->mass);
                    bloom->mass = 0;
                }
            }
            for (int other = id + 1; other < SWIMMERS && cell->mass; ++other) {
                if (id == 0 && frames < SPAWN_GRACE) break;
                for (int j = 0; j < PIECES && cell->mass; ++j) {
                    Cell *rival = &swimmers[other].cells[j];
                    if (can_absorb(cell, rival)) {
                        cell->mass += rival->mass;
                        rival->mass = 0;
                    } else if (can_absorb(rival, cell)) {
                        rival->mass += cell->mass;
                        cell->mass = 0;
                    }
                }
            }
            /* Large cells bleed mass slowly so the pool stays competitive. */
            if (frames % 90 == 0 && cell->mass > 90) cell->mass -= 1 + cell->mass / 180;
        }
    }
}

static void follow_player(unsigned mass)
{
    if (!mass) return;
    Vec center = mass_center(&swimmers[0], mass);
    float spread = radius(mass);
    for (int i = 0; i < PIECES; ++i) {
        const Cell *cell = &swimmers[0].cells[i];
        if (cell->mass) spread = fmaxf(spread, sqrtf(norm_sq(sub(cell->pos, center))) + radius(cell->mass));
    }
    float wanted = zoom_for_spread(spread);
    Vec offset = sub(center, camera);
    /* Finish the last subpixel of easing so the grid becomes stationary. */
    camera = norm_sq(offset) * zoom * zoom < 0.25f
             ? center : add(camera, scale(offset, 0.16f));
    float zoom_delta = wanted - zoom;
    zoom = fabsf(zoom_delta) * (WIDTH / 2) < zoom * 0.5f
           ? wanted : zoom + zoom_delta * 0.05f;
}

static void step(Input input)
{
    if (input.pressed & PSP_CTRL_START) {
        paused = !paused;
        return;
    }
    if (paused) return;
    if (picking_skin) {
        int dx = !!(input.pressed & PSP_CTRL_RIGHT) - !!(input.pressed & PSP_CTRL_LEFT);
        int dy = !!(input.pressed & PSP_CTRL_DOWN) - !!(input.pressed & PSP_CTRL_UP);
        int col = (selected_skin % 3 + dx + 3) % 3;
        int row = (selected_skin / 3 + dy + 3) % 3;
        selected_skin = row * 3 + col;
        if (input.pressed & PSP_CTRL_CROSS) start(rng);
        return;
    }
    Swimmer *player = &swimmers[0];
    unsigned mass = total_mass(player);
    if (!mass) {
        if (input.pressed & PSP_CTRL_CROSS) start(rng);
        return;
    }
    Vec stick = {input.x, input.y};
    float effort = fminf(1, sqrtf(norm_sq(stick)));
    if (effort < 0.28f) effort = 0;
    if (effort > 0) aim = unit(stick);
    Vec center = mass_center(player, mass);
    player->target = bound(add(center, scale(aim, 165 * (effort > 0 ? effort : 1))), 4);
    if (input.pressed & PSP_CTRL_CROSS) split(player, aim);
    if (eject_wait) --eject_wait;
    if ((input.held & PSP_CTRL_SQUARE) && !eject_wait) {
        eject(player, aim);
        eject_wait = 8;
    }
    if (!effort) player->target = center;

    ++frames;
    for (int n = 0; n < EJECTED; ++n) {
        if (!ejected[n].life) continue;
        --ejected[n].life;
        ejected[n].pos = bound(add(ejected[n].pos, ejected[n].velocity), 4);
        ejected[n].velocity = scale(ejected[n].velocity, 0.92f);
    }
    move_blooms();
    static const unsigned think_interval[] = {9, 5, 4};
    for (int id = 1; id < SWIMMERS; ++id) {
        Swimmer *bot = &swimmers[id];
        Cell *lead = &bot->cells[0];
        for (int i = 1; i < PIECES; ++i)
            if (bot->cells[i].mass > lead->mass) lead = &bot->cells[i];
        if (!lead->mass) {
            if (++bot->respawn >= 94 && (frames + (unsigned)id) % 12 == 0) try_respawn(id);
            continue;
        }
        if ((frames + (unsigned)id) % think_interval[difficulty] == 0) {
            bool attack;
            bot->target = bot_target(id, lead, &attack);
            if (attack && lead->mass >= SPLIT_MASS && !lead->merge_wait &&
                (difficulty == DIFFICULTY_HARD || (id % 3 == 0 && frames % 40 < 5))) {
                int slot = free_cell(bot);
                if (slot >= 0)
                    throw_piece(bot, lead, slot, lead->mass / 2,
                                target_direction(bot, lead, (Vec){1, 0}));
            }
        }
    }
    for (int id = 0; id < SWIMMERS; ++id) move_swimmer(&swimmers[id]);
    eat();

    mass = total_mass(player);
    if (mass > high) high = mass;
    follow_player(mass);
}

static int sx(float x) { return (int)((x - camera.x) * zoom + WIDTH / 2); }
static int sy(float y) { return (int)((y - camera.y) * zoom + HEIGHT / 2); }

static bool visible(int x, int y, int r)
{
    return x >= -r && x < WIDTH + r && y >= -r && y < HEIGHT + r;
}

static void draw_pool(void)
{
    rect(0, 0, WIDTH, HEIGHT, paper);
    int x0 = sx(0), y0 = sy(0), x1 = sx(POOL_W), y1 = sy(POOL_H);
    int fy = y0 < 0 ? 0 : y0;
    int ly = y1 > HEIGHT ? HEIGHT : y1;
    if (ly > fy) {
        int x_grid = (int)floorf((camera.x - WIDTH / (2 * zoom) - POOL_W / 2) / GRID_STEP);
        int y_grid = (int)floorf((camera.y - HEIGHT / (2 * zoom) - POOL_H / 2) / GRID_STEP);
        for (int x = POOL_W / 2 + x_grid * GRID_STEP; x < POOL_W && sx(x) < WIDTH; x += GRID_STEP)
            if (x > 0 && sx(x) >= 0) rect(sx(x), fy, 1, ly - fy, grid);
        for (int y = POOL_H / 2 + y_grid * GRID_STEP; y < POOL_H && sy(y) < ly; y += GRID_STEP) {
            int py = sy(y);
            if (y > 0 && py >= fy) rect(x0, py, x1 - x0, 1, grid);
        }
        rect(x0, y0, x1 - x0, 1, wall);
        rect(x0, y1, x1 - x0, 1, wall);
        rect(x0, fy, 1, ly - fy, wall);
        rect(x1, fy, 1, ly - fy, wall);
        for (int row = fy; row < ly; ++row) {
            float y = (row - HEIGHT / 2) / zoom + camera.y - POOL_H / 2;
            float rad = POOL_W / 2;
            if (fabsf(y) > rad) continue;
            float edge = sqrtf(rad * rad - y * y);
            rect(sx(rad - edge), row, 1, 1, wall);
            rect(sx(rad + edge), row, 1, 1, wall);
        }
    }
    GridQuery query = grid_query(&food_grid, camera.x, camera.y,
                                 (WIDTH / 2 + 6) / zoom, (HEIGHT / 2 + 6) / zoom);
    for (int i; (i = grid_next(&query)) >= 0;) {
        int x = sx(food[i].x), y = sy(food[i].y);
        if (!visible(x, y, 6)) continue;
        int size = (int)fmaxf(2, zoom * (i % 5 ? 2.8f : 3.7f));
        disk(x, y, size, nutrient[i % 8]);
    }
    for (int i = 0; i < EJECTED; ++i) {
        if (ejected[i].life)
            disk(sx(ejected[i].pos.x), sy(ejected[i].pos.y), (int)fmaxf(3, 5.2f * zoom), pigment[3]);
    }
    const Color green = RGB(80, 225, 30);
    const Color rim = RGB(41, 180, 21);
    for (int i = 0; i < BLOOMS; ++i) {
        if (!blooms[i].mass) continue;
        int x = sx(blooms[i].pos.x), y = sy(blooms[i].pos.y);
        int r = (int)fmaxf(5, radius(blooms[i].mass) * zoom);
        if (!visible(x, y, r + 3)) continue;
        disk(x, y, r, rim);
        for (int n = 0; n < 32; ++n) {
            float angle = n * 0.19634954f;
            disk(x + (int)(cosf(angle) * r), y + (int)(sinf(angle) * r), 1, rim);
        }
        disk(x, y, r - 1, green);
    }
}

static void draw_cell(int id, const Cell *cell)
{
    if (!cell->mass) return;
    int x = sx(cell->pos.x), y = sy(cell->pos.y);
    int r = (int)fmaxf(4, radius(cell->mass) * zoom);
    if (!visible(x, y, r + 3)) return;

    static const unsigned bot_skin[SWIMMERS] = {0, 1, 4, 0, 7, 0, 3, 0, 5, 8, 2, 6};
    int skin = id ? (int)bot_skin[id] : selected_skin;
    draw_mote_skin(x, y, r, skin, pigment[id % 6], cell_rim[id % 6]);
    if (r >= 10) {
        const char *name = names[id];
        int size = r >= 44 ? 2 : 1;
        int left = x - label_width(size, name) / 2, top = y - 4 * size;
        label(left - 1, top, size, ink, name);
        label(left + 1, top, size, ink, name);
        label(left, top - 1, size, ink, name);
        label(left, top + 1, size, ink, name);
        label(left, top, size, white, name);
    }
}

static void draw_hud(void)
{
    enum { LEADERS = 5 };
    unsigned mass[SWIMMERS];
    int lead[LEADERS];
    for (int i = 0; i < LEADERS; ++i) lead[i] = -1;
    unsigned rank = 1;
    for (int id = 0; id < SWIMMERS; ++id) {
        mass[id] = total_mass(&swimmers[id]);
        if (mass[id] > mass[0]) ++rank;
        if (!mass[id]) continue;
        for (int pos = 0; pos < LEADERS; ++pos) {
            if (lead[pos] >= 0 && mass[lead[pos]] >= mass[id]) continue;
            for (int j = LEADERS - 1; j > pos; --j) lead[j] = lead[j - 1];
            lead[pos] = id;
            break;
        }
    }

    char line[32];
    half_tint_rect(8, 247, 247, 17, panel);
    snprintf(line, sizeof(line), "SCORE %u   BEST %u", mass[0], high);
    label(14, 252, 1, white, line);
    if (mass[0] && frames < SPAWN_GRACE)
        label(177, 252, 1, white, "SPAWN SHIELD");
    else if (mass[0]) {
        snprintf(line, sizeof(line), "RANK %u", rank);
        label(177, 252, 1, white, line);
    }
    half_tint_rect(328, 8, 144, 85, panel);
    label(335, 15, 2, white, "LEADERBOARD");
    for (int i = 0; i < LEADERS && lead[i] >= 0; ++i) {
        int id = lead[i];
        snprintf(line, sizeof(line), "%d %-5s %u", i + 1, names[id], mass[id]);
        label(350, 34 + 11 * i, 1, id ? white : RGB(255, 145, 145), line);
    }
}

static void draw_skin_picker(void)
{
    rect(0, 0, WIDTH, HEIGHT, UI_BG);
    ui_center(WIDTH / 2, 13, 2, UI_TEXT, "Choose your skin");
    for (int i = 0; i < MOTE_SKIN_COUNT; ++i) {
        int x = 86 + i % 3 * 154, y = 66 + i / 3 * 63;
        ui_card(x - 61, y - 23, 122, 59, i == selected_skin);
        draw_mote_skin(x, y, 20, i, pigment[0], cell_rim[0]);
        const char *name = mote_skin_names[i];
        ui_center(x, y + 25, 1, UI_TEXT, name);
    }
    rect(0, 239, WIDTH, HEIGHT - 239, UI_CARD);
    prompt(22, 249, BUTTON_DPAD, UI_MUTED, "Choose");
    prompt(167, 249, BUTTON_CONFIRM, UI_TEXT, "Enter pool");
    prompt(359, 249, BUTTON_START, UI_MUTED, "Pause");
}

static void draw_scene(void)
{
    if (picking_skin) {
        draw_skin_picker();
        return;
    }
    draw_pool();
    for (int id = SWIMMERS - 1; id >= 0; --id)
        for (int i = 0; i < PIECES; ++i) draw_cell(id, &swimmers[id].cells[i]);
    draw_hud();

    bool alive = total_mass(&swimmers[0]) > 0;
    if (alive && !paused) {
        control_guide(226, (const ControlHint[]){
            {BUTTON_DIRECTION, "Move"}, {BUTTON_CONFIRM, "Split"},
            {BUTTON_SQUARE, "Eject"}, {BUTTON_START, "Pause"}
        }, 4);
    }
}

static bool run_ended(void) { return !picking_skin && !total_mass(&swimmers[0]); }

static void draw(void)
{
    if (paused || run_ended()) {
        ui_game_menu("agar", paused ? "Paused" : "Run ended", paused, false);
    } else {
        draw_scene();
    }
}

static bool pause_menu_open(void) { return paused; }

const Game mote_game = {"agar", "Cell arena", open_skin_picker, step, draw,
                        pause_menu_open, run_ended};
