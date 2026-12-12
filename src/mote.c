#include "achievements.h"
#include "arcade.h"
#include "celebrate.h"
#include "audio.h"
#include "arena_grid.h"
#include "mote_skins.h"
#include "rivals.h"
#include <math.h>
#include <pspctrl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    SWIMMERS = 22, PIECES = 16, FOOD = 3000, EJECTED = 96, BLOOMS = 52, START_BLOOMS = 36,
    POOL_W = 4200, POOL_H = 4200, GRID_STEP = 20, START_MASS = 40,
    FOOD_MASS = 2, EJECT_MASS = 13, EJECT_COST = 18,
    SPLIT_MASS = 35, MERGE_DELAY = 900, SEPARATION_DELAY = 31,
    MAX_CELL_MASS = 22500, BLOOM_MASS = 100, BLOOM_FEEDS = 7, PELLET_LIFE = 600, SPAWN_GRACE = 120
};

typedef struct { float x, y; } Vec;
typedef struct {
    Vec pos, kick, velocity;
    unsigned mass, merge_wait, settle;
    unsigned speed_mass;
    float speed;
} Cell;
typedef struct {
    Cell cells[PIECES];
    Vec target, forage;
    unsigned respawn, next_lapse, rethink, split_ready, born, eject_wait, next_forage;
    unsigned slip_until, slip; /* a bot's current mistake, see bot_target() */
} Swimmer;
/* Mistakes a bot can fall into for a second or so. Easy bots make them often,
 * hard bots rarely. */
enum { SLIP_NONE, SLIP_BLIND, SLIP_RASH, SLIP_GREEDY };
/* One tick of control for a person's swimmer. People act on the pool only
 * through commands, so a match is a pure function of its seed and the commands:
 * what lockstep play over a link needs. Bots decide inside the simulation. */
typedef struct {
    Vec aim;      /* unit direction */
    float effort; /* 0 holds still, 1 swims at full pull */
    bool split, eject;
} SwimCommand;
typedef struct { Vec pos, velocity; unsigned life, owner; } Pellet;
typedef struct { Vec pos, kick; unsigned mass, feeds; } Bloom;
typedef struct { Cell *cell; float radius; unsigned owner; int predator; } LiveCell;
typedef struct { Cell *cell; float distance; } PickupClaim;

static Swimmer swimmers[SWIMMERS];
static SwimCommand commands[SWIMMERS];
static uint32_t humans = 1;
static Rival rivals[SWIMMERS];
static Vec food[FOOD];
static ArenaGrid food_grid;
static GridLink food_links[FOOD];
static uint16_t eaten_food[FOOD];
static PickupClaim food_claims[FOOD];
static LiveCell live[SWIMMERS * PIECES];
static Pellet ejected[EJECTED];
static Bloom blooms[BLOOMS];
static Vec camera, aim;
static float zoom;
static unsigned frames, high, next_gulp;
/* The player's run, summed up when it ends: start and end frame, swimmers it
 * finished off, its best rank and its peak mass. */
static unsigned run_start, run_end, run_kills, run_best_rank, run_peak;
static bool run_alive;
static bool paused, picking_skin;
static bool run_ended(void);
#ifdef STRESS_TESTS
/* Debug stress tests, cycled with Select in timing builds. */
enum { STRESS_OFF, STRESS_SWARM, STRESS_GIANTS, STRESS_MODES };
static unsigned stress;
#endif
static Difficulty difficulty = DIFFICULTY_NORMAL;
static unsigned skin_collection;
static MoteSkin selected_skin;
static unsigned skin_cursor[MOTE_COLLECTION_COUNT];
static unsigned skin_repeat_direction, skin_repeat_wait;
enum { SKIN_COLUMNS = 3, SKIN_PAGE_SIZE = 9 };
static uint32_t rng;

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
    float x = margin + random_unit() * (POOL_W - 2 * margin);
    float y = margin + random_unit() * (POOL_H - 2 * margin);
    return (Vec){x, y};
}

static float radius(unsigned mass) { return 2.35f * sqrtf(mass); }

static float zoom_for_spread(float spread)
{
    const float full_zoom = 1.18f;
    const float framing_radius = 54.0f;
    /* Pull back continuously as the player grows or its pieces spread.
     * A large cell settles around half the screen height at this scale. */
    float relative_size = spread / framing_radius;
    return fmaxf(0.16f, full_zoom / sqrtf(1.0f + relative_size * relative_size));
}

static Vec bound(Vec pos, float margin)
{
    return (Vec){clamp(pos.x, margin, POOL_W - margin), clamp(pos.y, margin, POOL_H - margin)};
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

static void spawn(int id, Vec pos, unsigned mass)
{
    swimmers[id] = (Swimmer){0};
    swimmers[id].cells[0] = (Cell){.pos = pos, .mass = mass};
    swimmers[id].target = pos;
    swimmers[id].born = frames;
    if (id == 0) {
        run_start = frames;
        run_kills = 0;
        run_best_rank = SWIMMERS;
        run_peak = mass;
        run_alive = true;
    }
}

/* A newly spawned person cannot be eaten, nor eat, for a moment. */
static bool shielded(unsigned id)
{
#ifdef STRESS_TESTS
    /* The player cannot eat or be eaten during a stress test, so it keeps running. */
    if (stress && !id) return true;
#endif
    return (humans & (1u << id)) && frames < swimmers[id].born + SPAWN_GRACE;
}

static bool clear_of_cells(Vec pos, float margin)
{
    for (int n = 0; n < SWIMMERS; ++n) {
        for (int i = 0; i < PIECES; ++i) {
            const Cell *cell = &swimmers[n].cells[i];
            if (!cell->mass) continue;
            float safe = radius(cell->mass) + margin;
            if (norm_sq(sub(pos, cell->pos)) < safe * safe) return false;
        }
    }
    return true;
}

static bool try_respawn(int id)
{
    Vec pos = random_pos(44);
    if (!clear_of_cells(pos, 88)) return false;
    spawn(id, pos, humans & (1u << id) ? START_MASS : 24 + (unsigned)(random_unit() * 92));
    return true;
}

static bool seed_bloom(int slot)
{
    Vec pos = random_pos(36);
    if (!clear_of_cells(pos, 52)) return false;
    for (int i = 0; i < BLOOMS; ++i)
        if (blooms[i].mass && norm_sq(sub(pos, blooms[i].pos)) < 60 * 60) return false;
    blooms[slot] = (Bloom){.pos = pos, .mass = BLOOM_MASS};
    return true;
}

#ifdef STRESS_TESTS
/* Swarm: every swimmer split into all 16 pieces around the player, which is
 * giant and fully zoomed out, so all 352 pieces and most of the food are on
 * screen. Reseeded every 5 s, since pieces get eaten.
 * Giants: three capped 22,500-mass cells kept beside a small player, filling
 * the screen with magnified, filtered textures. */
static void stress_pool(void)
{
    Vec center = swimmers[0].cells[0].mass ? mass_center(&swimmers[0], total_mass(&swimmers[0]))
                                           : camera;
    center = bound(center, 1300);
    if (stress == STRESS_SWARM) {
        if ((frames % 300) != 1) return;
        for (int id = 0; id < SWIMMERS; ++id) {
            for (int i = 0; i < PIECES; ++i) {
                Vec offset = id ? (Vec){(random_unit() - 0.5f) * 2400, (random_unit() - 0.5f) * 1400}
                                : (Vec){cosf(i * 0.3927f) * 330, sinf(i * 0.3927f) * 330};
                unsigned mass = id ? 120 + (unsigned)(random_unit() * 260) : 1250;
                swimmers[id].cells[i] = (Cell){.pos = bound(add(center, offset), 40), .mass = mass,
                                               .merge_wait = 600, .settle = 0};
            }
        }
        return;
    }
    static const Vec spots[3] = {{560, -120}, {-520, 260}, {80, 560}};
    if (total_mass(&swimmers[0]) > 400 || !swimmers[0].cells[0].mass) {
        spawn(0, center, 120);
    }
    for (int n = 0; n < 3; ++n) {
        Swimmer *giant = &swimmers[n + 1];
        for (int i = 1; i < PIECES; ++i) giant->cells[i].mass = 0;
        giant->cells[0] = (Cell){.pos = bound(add(center, spots[n]), 360), .mass = MAX_CELL_MASS};
    }
}

const char *mote_perf_phase(void)
{
    if (picking_skin || paused || run_ended()) return NULL;
    return stress == STRESS_SWARM ? "swarm" : stress == STRESS_GIANTS ? "giants" : "play";
}
#endif

static void start(uint32_t seed)
{
    audio_music(MUSIC_AGAR);
    rng = seed ? seed : 1;
    rival_roster(rivals, SWIMMERS, rng);
    feed_reset();
    frames = next_gulp = 0;
    memset(commands, 0, sizeof(commands));
    paused = false;
    picking_skin = false;
#ifdef STRESS_TESTS
    stress = STRESS_OFF;
#endif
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
    for (int i = 0; i < START_BLOOMS; ++i)
        for (int attempt = 0; attempt < 12 && !seed_bloom(i); ++attempt) {}
}

static void open_skin_picker(uint32_t seed, Difficulty selected_difficulty)
{
    difficulty = selected_difficulty;
    rng = seed;
    picking_skin = true;
    paused = false;
    skin_repeat_direction = skin_repeat_wait = 0;
    prepare_mote_skins();
}

static int free_cell(const Swimmer *swimmer)
{
    for (int i = 0; i < PIECES; ++i)
        if (!swimmer->cells[i].mass) return i;
    return -1;
}

/* Bigger pieces wait longer to merge, up to 20 extra seconds, so a giant
 * that splits is not stuck in pieces for minutes. */
static unsigned merge_delay(unsigned mass)
{
    return MERGE_DELAY + (mass / 2 < 1200 ? mass / 2 : 1200);
}

static void throw_piece(Swimmer *swimmer, Cell *parent, int slot, unsigned mass, Vec direction)
{
    parent->mass -= mass;
    parent->merge_wait = merge_delay(parent->mass);
    parent->settle = SEPARATION_DELAY;
    swimmer->cells[slot] = (Cell){
        .pos = bound(parent->pos, radius(mass)),
        .kick = scale(direction, 11.5f + radius(mass) * 0.04f),
        .mass = mass, .merge_wait = merge_delay(mass),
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

    bool divided = false;
    for (int i = 0; i < PIECES; ++i) {
        if (!(original & (1u << i))) continue;
        int slot = free_cell(swimmer);
        if (slot < 0) break;
        Cell *parent = &swimmer->cells[i];
        throw_piece(swimmer, parent, slot, parent->mass / 2, target_direction(swimmer, parent, fallback));
        divided = true;
    }
    if (swimmer == swimmers) audio_play(divided ? SFX_SPLIT : SFX_DENIED);
}

static void eject(Swimmer *swimmer, Vec fallback)
{
    bool fired = false;
    for (int i = 0; i < PIECES; ++i) {
        Cell *cell = &swimmer->cells[i];
        if (cell->mass < SPLIT_MASS) continue;
        Vec direction = target_direction(swimmer, cell, fallback);

        Vec nozzle = add(cell->pos, scale(direction, radius(cell->mass - EJECT_COST) + 5));
        if (norm_sq(sub(nozzle, bound(nozzle, 4))) > 0.01f) continue;
        for (int slot = 0; slot < EJECTED; ++slot) {
            if (ejected[slot].life) continue;
            cell->mass -= EJECT_COST;
            ejected[slot] = (Pellet){.pos = nozzle, .velocity = scale(direction, 8.2f),
                .life = PELLET_LIFE, .owner = (unsigned)(swimmer - swimmers)};
            fired = true;
            break;
        }
    }
    if (fired && swimmer == swimmers) audio_play(SFX_EJECT);
}

static bool heavier(unsigned bigger, unsigned smaller)
{
    return smaller && bigger > smaller && bigger - smaller >= (smaller + 3) / 4;
}

static Vec escape_goal(const Cell *lead, Vec flee)
{
    Vec away = unit(flee);
    float margin = radius(lead->mass);
    Vec straight = scale(away, 160);
    Vec goal = bound(add(lead->pos, straight), margin);
    if (norm_sq(sub(goal, lead->pos)) >= 95 * 95) return goal;

    /* Near a wall, try slipping along either side of it. */
    Vec side = scale((Vec){-away.y, away.x}, 130);
    Vec first = bound(add(lead->pos, add(straight, side)), margin);
    Vec second = bound(add(lead->pos, sub(straight, side)), margin);
    return norm_sq(sub(first, lead->pos)) > norm_sq(sub(second, lead->pos)) ? first : second;
}

/* Every so often, look around for the richest patch of food, as a player
 * scanning the screen would, and drift that way while grazing. */
static void pick_forage(Swimmer *bot, const Cell *lead)
{
    static const Vec directions[8] = {
        {1, 0}, {0.707f, 0.707f}, {0, 1}, {-0.707f, 0.707f},
        {-1, 0}, {-0.707f, -0.707f}, {0, -1}, {0.707f, -0.707f}
    };
    float best = -1;
    for (int i = 0; i < 8; ++i) {
        Vec probe = add(lead->pos, scale(directions[i], 190));
        if (probe.x < 60 || probe.y < 60 || probe.x > POOL_W - 60 || probe.y > POOL_H - 60) continue;
        GridQuery query = grid_query(&food_grid, probe.x, probe.y, 95, 95);
        float count = 0;
        while (grid_next(&query) >= 0) ++count;
        /* Favour keeping course, so the bot does not dither between patches. */
        count *= 1 + 0.25f * (directions[i].x * bot->forage.x + directions[i].y * bot->forage.y);
        if (count > best) {
            best = count;
            bot->forage = directions[i];
        }
    }
    bot->next_forage = frames + 70 + (unsigned)(random_unit() * 50);
}

static Vec bot_target(int id, const Cell *lead, bool *attack)
{
    const Rival *rival = &rivals[id];
    const RivalProfile *profile = rival_profile(rival);
    bool ram = rival->style == RIVAL_RAMMER;
    Swimmer *bot = &swimmers[id];
    if (frames >= bot->next_forage) pick_forage(bot, lead);

    /* Now and then a bot slips: it stops watching for threats, lunges at prey
     * it cannot take, or chases too far and ignores viruses. */
    static const float slip_odds[] = {0.06f, 0.016f, 0.004f};
    if (frames >= bot->slip_until) {
        bot->slip = SLIP_NONE;
        if (random_unit() < slip_odds[difficulty] * (1.6f - profile->focus)) {
            bot->slip = SLIP_BLIND + (unsigned)(random_unit() * 3);
            bot->slip_until = frames + 45 + (unsigned)(random_unit() * 60);
        }
    }
    bool blind = bot->slip == SLIP_BLIND, rash = bot->slip == SLIP_RASH,
         greedy = bot->slip == SLIP_GREEDY;
    /* Harder bots single out people: they are the opponent worth beating. */
    static const float human_pull[] = {1.1f, 0.72f, 0.55f};
    static const float human_reach[] = {1.0f, 1.18f, 1.3f};
    float nearest = 1e12f;
    Vec goal = lead->pos;
    GridQuery query = grid_query(&food_grid, lead->pos.x, lead->pos.y, 256, 256);
    for (int i; (i = grid_next(&query)) >= 0;) {
        Vec offset = sub(food[i], lead->pos);
        float d = norm_sq(offset);
        /* Food towards the rich patch counts as nearer. */
        float along = offset.x * bot->forage.x + offset.y * bot->forage.y;
        float cost = d - (along > 0 ? along * 46 : 0);
        if (cost < nearest) {
            nearest = cost;
            goal = food[i];
        }
    }
    for (int i = 0; i < EJECTED; ++i) {
        const Pellet *pellet = &ejected[i];
        if (!pellet->life) continue;
        float d = norm_sq(sub(pellet->pos, lead->pos));
        float cost = d * (rival->style == RIVAL_SCAVENGER ? 0.21f : 0.40f);
        if (d < 185 * 185 && cost < nearest) {
            nearest = cost;
            goal = pellet->pos;
        }
    }
    if (nearest == 1e12f)
        goal = norm_sq(sub(swimmers[id].target, lead->pos)) > 40 * 40
            ? swimmers[id].target : random_pos(60);
    Vec flee = {0, 0};
    float chase_range = (difficulty == DIFFICULTY_HARD ? 290 : difficulty == DIFFICULTY_EASY ? 175 : 240) *
                        profile->attack * (greedy ? 1.5f : 1);
    float chase_score = chase_range * chase_range * 1.4f, chase_dist = chase_score;
    unsigned prey = 0;
    /* Something near that could swallow half of this bot: splitting now would feed it. */
    bool danger = false;
    for (int other = 0; other < SWIMMERS; ++other) {
        if (id == other || shielded((unsigned)other)) continue;
        bool human = humans & (1u << other);
        float reach = chase_range * (human ? human_reach[difficulty] : 1);
        for (int i = 0; i < PIECES; ++i) {
            const Cell *cell = &swimmers[other].cells[i];
            if (!cell->mass) continue;
            Vec offset = sub(cell->pos, lead->pos);
            float d = norm_sq(offset);
            float threat = 70 + 112 * profile->caution;
            /* Use an upper bound on (threat + cell radius)^2 before taking a square root. */
            if (!blind && d < 2 * threat * threat + 11.045f * cell->mass && heavier(cell->mass, lead->mass)) {
                threat += radius(cell->mass);
                if (d < threat * threat)
                    flee = sub(flee, scale(unit(offset), 1 - sqrtf(d) / threat));
            }
            if (d < 300 * 300 && heavier(cell->mass, lead->mass / 2)) danger = true;
            if (d < reach * reach &&
                (heavier(lead->mass, cell->mass) || (ram && cell->mass < lead->mass * 1.6f) ||
                 (greedy && cell->mass < lead->mass))) {
                /* Prefer prey that is easy to overtake, or large enough to justify the chase. */
                float ratio = cell->mass / (float)lead->mass;
                float score = d * (ratio < 0.40f ? 1.2f : 0.85f) * (human ? human_pull[difficulty] : 1);
                if (score < chase_score) {
                    /* Hard bots lead their target further. */
                    float lead_time = (difficulty == DIFFICULTY_HARD ? 12 : 8) * profile->focus;
                    goal = add(cell->pos, scale(cell->velocity, lead_time));
                    chase_score = score;
                    chase_dist = d;
                    prey = cell->mass;
                }
            }
        }
    }
    if (profile->caution >= 0.4f && !greedy && !blind) {
        for (int i = 0; i < BLOOMS; ++i) {
            const Bloom *bloom = &blooms[i];
            if (!heavier(lead->mass, bloom->mass)) continue;
            Vec offset = sub(bloom->pos, lead->pos);
            float d = norm_sq(offset);
            float avoid_radius = radius(lead->mass) + radius(bloom->mass) + 26 * profile->caution;
            if (d < avoid_radius * avoid_radius)
                flee = sub(flee, scale(unit(offset), 1 - sqrtf(d) / avoid_radius));
        }
    }
    if ((!ram || !prey) && norm_sq(flee) >= 0.01f) {
        *attack = false;
        return escape_goal(lead, flee);
    }
    static const float split_ranges[] = {80, 92, 105};
    float split_range = split_ranges[difficulty];
    if (rash) {
        /* Lunge from too far, at prey the half may not outweigh, threats or not. */
        split_range *= 1.6f;
        *attack = prey && lead->mass / 2 > prey * 4 / 5 && chase_dist < split_range * split_range;
    } else {
        /* Normal and hard bots will not split into the mouth of something bigger.
         * Easy bots never look. */
        bool unsafe = danger && difficulty != DIFFICULTY_EASY;
        *attack = profile->attack >= 0.55f && !unsafe &&
                  chase_dist < split_range * split_range && heavier(lead->mass / 2, prey);
    }
    return bound(goal, 6);
}

static void move_swimmer(Swimmer *swimmer)
{
    for (int i = 0; i < PIECES; ++i) {
        Cell *cell = &swimmer->cells[i];
        if (!cell->mass) continue;
        float r = radius(cell->mass);
        if (cell->speed_mass != cell->mass) {
            cell->speed = 7.0f * powf(r, -0.439f);
            cell->speed_mass = cell->mass;
        }
        Vec offset = sub(swimmer->target, cell->pos);
        float distance_sq = norm_sq(offset);
        Vec motion = {0,0};
        if (distance_sq > cell->speed * cell->speed)
            motion = scale(offset, cell->speed / sqrtf(distance_sq));
        else if (distance_sq > 0.0001f)
            motion = offset;
        Vec next = bound(add(cell->pos, add(motion, cell->kick)), r);
        cell->velocity = sub(next, cell->pos);
        cell->pos = next;
        cell->kick = scale(cell->kick, 0.89f);
        if (cell->merge_wait) --cell->merge_wait;
        if (cell->settle) --cell->settle;

        for (int j = 0; j < i; ++j) {
            Cell *other = &swimmer->cells[j];
            if (!other->mass || other->settle || cell->settle) continue;
            Vec offset = sub(cell->pos, other->pos);
            float distance = sqrtf(norm_sq(offset));
            float other_r = radius(other->mass);
            /* Pieces that would merge past the cap stay apart, or they would split again at once. */
            bool ready = !cell->merge_wait && !other->merge_wait &&
                         cell->mass + other->mass <= MAX_CELL_MASS;
            if (ready && distance < fmaxf(r, other_r) - fminf(r, other_r) / 3) {
                float share = (float)cell->mass / (cell->mass + other->mass);
                other->kick = add(other->kick, scale(sub(cell->kick, other->kick), share));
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
    if (active < START_BLOOMS && frames % 90 == 0) seed_bloom(free_slot);

    for (int i = 0; i < BLOOMS; ++i) {
        Bloom *bloom = &blooms[i];
        if (!bloom->mass) continue;
        float reach = radius(bloom->mass) - 2;
        for (int n = 0; n < EJECTED; ++n) {
            Pellet *pellet = &ejected[n];
            if (!pellet->life || norm_sq(sub(pellet->pos, bloom->pos)) >= reach * reach) continue;
            pellet->life = 0;
            if (bloom->feeds < BLOOM_FEEDS) ++bloom->feeds;
            if (bloom->feeds == BLOOM_FEEDS) {
                int slot = 0;
                while (slot < BLOOMS && blooms[slot].mass) ++slot;
                if (slot == BLOOMS) continue;
                Vec direction = unit(pellet->velocity);
                if (norm_sq(direction) == 0) direction = unit(sub(bloom->pos, pellet->pos));
                if (norm_sq(direction) == 0) direction = (Vec){1, 0};
                blooms[slot] = (Bloom){.pos = bloom->pos, .kick = scale(direction, 8.6f),
                                       .mass = BLOOM_MASS};
                bloom->feeds = 0;
            }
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

static bool claim_pickup(PickupClaim *claim, Cell *cell, float distance)
{
    if (claim->cell && (distance > claim->distance ||
        (distance == claim->distance && cell->mass <= claim->cell->mass))) return false;
    *claim = (PickupClaim){cell, distance};
    return true;
}

static void collect_pickups(void)
{
    unsigned eaten = 0;
    bool player_ate = false;
    const Cell *player_cells = swimmers[0].cells;
    PickupClaim pellets[EJECTED] = {0}, hazards[BLOOMS] = {0};
    uint8_t hazard_owner[BLOOMS];
    unsigned bloom_mass[SWIMMERS][PIECES] = {{0}};
    const float bloom_inset = radius(BLOOM_MASS) / 3;
    /* Most pellet and virus slots are empty: list the live ones once rather
     * than testing every slot against every cell. */
    uint8_t live_pellets[EJECTED], live_blooms[BLOOMS];
    unsigned pellet_count = 0, bloom_count = 0;
    for (int n = 0; n < EJECTED; ++n)
        if (ejected[n].life) live_pellets[pellet_count++] = (uint8_t)n;
    for (int n = 0; n < BLOOMS; ++n)
        if (blooms[n].mass) live_blooms[bloom_count++] = (uint8_t)n;

    /* All claims use the same positions and radii before any pickup grows a cell. */
    for (int id = 0; id < SWIMMERS; ++id) {
        for (int i = 0; i < PIECES; ++i) {
            Cell *cell = &swimmers[id].cells[i];
            if (!cell->mass) continue;
            float r = radius(cell->mass);
            GridQuery query = grid_query(&food_grid, cell->pos.x, cell->pos.y, r, r);
            for (int n; (n = grid_next(&query)) >= 0;) {
                float distance = norm_sq(sub(cell->pos, food[n]));
                if (distance >= r * r) continue;
                if (!food_claims[n].cell) eaten_food[eaten++] = (uint16_t)n;
                claim_pickup(&food_claims[n], cell, distance);
            }
            for (unsigned k = 0; k < pellet_count; ++k) {
                unsigned n = live_pellets[k];
                if (ejected[n].owner == (unsigned)id && ejected[n].life > PELLET_LIFE - 18) continue;
                float distance = norm_sq(sub(cell->pos, ejected[n].pos));
                if (distance < r * r) claim_pickup(&pellets[n], cell, distance);
            }
            if (!heavier(cell->mass, BLOOM_MASS)) continue;
            float reach = r - bloom_inset;
            for (unsigned k = 0; k < bloom_count; ++k) {
                unsigned n = live_blooms[k];
                float distance = norm_sq(sub(cell->pos, blooms[n].pos));
                if (distance < reach * reach && claim_pickup(&hazards[n], cell, distance))
                    hazard_owner[n] = (uint8_t)id;
            }
        }
    }
    for (unsigned i = 0; i < eaten; ++i) {
        unsigned n = eaten_food[i];
        /* All cells from all swimmers are reachable here, so use an address range. */
        uintptr_t cell = (uintptr_t)food_claims[n].cell;
        if (cell >= (uintptr_t)player_cells && cell < (uintptr_t)(player_cells + PIECES))
            player_ate = true;
        food_claims[n].cell->mass += FOOD_MASS;
        food[n] = random_pos(10);
        grid_place(&food_grid, n, food[n].x, food[n].y);
        food_claims[n].cell = NULL;
    }
    for (int n = 0; n < EJECTED; ++n) {
        if (!pellets[n].cell) continue;
        uintptr_t cell = (uintptr_t)pellets[n].cell;
        if (cell >= (uintptr_t)player_cells && cell < (uintptr_t)(player_cells + PIECES))
            player_ate = true;
        pellets[n].cell->mass += EJECT_MASS;
        ejected[n].life = 0;
    }
    for (int n = 0; n < BLOOMS; ++n) {
        if (!hazards[n].cell) continue;
        /* Store each owner's claim before a bloom can create new fragments. */
        unsigned id = hazard_owner[n];
        if (!id) audio_play(SFX_POP);
        bloom_mass[id][hazards[n].cell - swimmers[id].cells] += blooms[n].mass;
        blooms[n].mass = 0;
    }
    if (player_ate && frames >= next_gulp) {
        audio_play(SFX_GULP);
        next_gulp = frames + 9;
    }
    for (int id = 0; id < SWIMMERS; ++id)
        for (int i = 0; i < PIECES; ++i)
            if (bloom_mass[id][i]) pop_cell(&swimmers[id], &swimmers[id].cells[i], bloom_mass[id][i]);
}

/* Lightest first; ties in a fixed order, so every machine in a match agrees. */
static int lighter_first(const void *a, const void *b)
{
    const LiveCell *x = a, *y = b;
    if (x->cell->mass != y->cell->mass) return x->cell->mass < y->cell->mass ? -1 : 1;
    /* Relational pointer comparisons are defined only within one swimmer's array. */
    if (x->owner != y->owner) return x->owner < y->owner ? -1 : 1;
    return x->cell < y->cell ? -1 : x->cell > y->cell;
}

static void eat(void)
{
    collect_pickups();
    unsigned count = 0;

    /* Decide all rival collisions from the same masses. Contested prey goes to
     * the largest overlapping cell, with distance breaking equal-mass ties. */
    for (unsigned id = 0; id < SWIMMERS; ++id) {
        if (shielded(id)) continue;
        for (int j = 0; j < PIECES; ++j) {
            Cell *cell = &swimmers[id].cells[j];
            if (cell->mass) live[count++] = (LiveCell){cell, radius(cell->mass), id, -1};
        }
    }
    /* Insertion sorting 350 pieces in a crowded pool cost tens of thousands of moves. */
    qsort(live, count, sizeof(*live), lighter_first);
    /* Find each piece's eater through a grid of the pieces: a piece can only be
     * swallowed by one whose radius reaches it, so each predator looks only at
     * the buckets its own disk covers. Comparing every pair cost 60,000 tests
     * when a crowded pool had 350 pieces. The heaviest predator wins, then the
     * nearest, then the later in sorted order: the same choice as the pairwise scan. */
    static ArenaGrid live_grid;
    static GridLink live_links[SWIMMERS * PIECES];
    static float best_dist[SWIMMERS * PIECES];
    grid_reset(&live_grid, live_links, count, 0);
    for (unsigned i = 0; i < count; ++i)
        grid_place(&live_grid, i, live[i].cell->pos.x, live[i].cell->pos.y);
    for (unsigned j = 0; j < count; ++j) {
        const LiveCell *predator = &live[j];
        unsigned mass = predator->cell->mass;
        Vec pos = predator->cell->pos;
        GridQuery query = grid_query(&live_grid, pos.x, pos.y, predator->radius, predator->radius);
        for (int i; (i = grid_next(&query)) >= 0;) {
            LiveCell *prey = &live[i];
            if ((unsigned)i >= j || predator->owner == prey->owner ||
                !heavier(mass, prey->cell->mass)) continue;
            float reach = predator->radius - prey->radius / 3;
            float dx = pos.x - prey->cell->pos.x;
            if (dx >= reach || -dx >= reach) continue;
            float d = norm_sq(sub(pos, prey->cell->pos));
            if (d >= reach * reach) continue;
            if (prey->predator >= 0) {
                unsigned held = live[prey->predator].cell->mass;
                if (mass < held || (mass == held && (d > best_dist[i] ||
                    (d == best_dist[i] && (int)j < prey->predator)))) continue;
            }
            prey->predator = (int)j;
            best_dist[i] = d;
        }
    }
    /* Every predator is strictly heavier, so resolve from smallest to largest. */
    bool bitten_by_player[SWIMMERS] = {false};
    int eaten_by[SWIMMERS];
    unsigned mass_before[SWIMMERS];
    for (unsigned n = 0; n < SWIMMERS; ++n) {
        eaten_by[n] = -1;
        mass_before[n] = total_mass(&swimmers[n]);
    }
    for (unsigned i = 0; i < count; ++i) {
        Cell *cell = live[i].cell;
        if (live[i].predator >= 0) {
            if (!live[live[i].predator].owner && live[i].owner) bitten_by_player[live[i].owner] = true;
            eaten_by[live[i].owner] = (int)live[live[i].predator].owner;
            if (!live[i].owner) audio_play(SFX_POP);
            else if (!live[live[i].predator].owner) audio_play(SFX_GULP);
            live[live[i].predator].cell->mass += cell->mass;
            cell->mass = 0;
        }
    }
    for (unsigned n = 1; n < SWIMMERS; ++n) {
        if (!mass_before[n] || total_mass(&swimmers[n])) continue;
        if (bitten_by_player[n] && run_alive) {
            ++run_kills;
            achievement_unlock(ACH_AGAR_FIRST);
            if (run_kills >= 5) achievement_unlock(ACH_AGAR_FIVE);
            feed_push(RGB(255, 214, 110), "You ate %s", rivals[n].name);
        } else if (eaten_by[n] > 0 && mass_before[n] >= 500) {
            feed_push(UI_MUTED, "%s ate %s", rivals[eaten_by[n]].name, rivals[n].name);
        }
    }
    if (run_alive) {
        unsigned mine = total_mass(&swimmers[0]);
        if (!mine) {
            run_alive = false;
            run_end = frames;
        } else {
            unsigned rank = 1;
            for (unsigned n = 1; n < SWIMMERS; ++n) rank += total_mass(&swimmers[n]) > mine;
            if (rank < run_best_rank) run_best_rank = rank;
            if (mine > run_peak) run_peak = mine;
            if (rank == 1 && frames - run_start > 60) achievement_unlock(ACH_AGAR_TOP);
            if (mine >= 6000) achievement_unlock(ACH_AGAR_BIG);
        }
    }
    /* No single piece grows past the cap: it buds off a half towards where its
     * owner swims, as long as there is a free slot. */
    for (unsigned n = 0; n < SWIMMERS; ++n) {
        Swimmer *swimmer = &swimmers[n];
        for (int i = 0; i < PIECES; ++i) {
            Cell *cell = &swimmer->cells[i];
            if (cell->mass <= MAX_CELL_MASS) continue;
            int slot = free_cell(swimmer);
            if (slot < 0) {
                cell->mass = MAX_CELL_MASS;
                continue;
            }
            throw_piece(swimmer, cell, slot, cell->mass / 2, target_direction(swimmer, cell, (Vec){1, 0}));
        }
    }
    /* Base upkeep on total mass so splitting into many small pieces cannot avoid it. */
    unsigned id = frames % 90;
    if (id < SWIMMERS) {
        Swimmer *swimmer = &swimmers[id];
        unsigned total = total_mass(swimmer);
        if (total > 140) {
            Cell *largest = &swimmer->cells[0];
            for (int i = 1; i < PIECES; ++i)
                if (swimmer->cells[i].mass > largest->mass) largest = &swimmer->cells[i];
            largest->mass -= 1 + (total - 140) / 100;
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
    /* Make room quickly after a large pickup or split. Zoom in more gently. */
    float ease = zoom_delta < 0 ? 0.12f : 0.05f;
    zoom = fabsf(zoom_delta) * (WIDTH / 2) < zoom * 0.5f
           ? wanted : zoom + zoom_delta * ease;
}

static void browse_skins(Input input)
{
    int shift = !!(input.pressed & PSP_CTRL_RTRIGGER) - !!(input.pressed & PSP_CTRL_LTRIGGER);
    if (shift)
        skin_collection = ((int)skin_collection + MOTE_COLLECTION_COUNT + shift) % MOTE_COLLECTION_COUNT;

    const MoteCollection *collection = &mote_collections[skin_collection];
    int count = (int)(collection->end - collection->first);
    int cursor = (int)skin_cursor[skin_collection];
    unsigned direction = menu_dpad_press(input);
    if (direction) {
        skin_repeat_direction = direction;
        skin_repeat_wait = 20;
    } else if ((input.held & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT | PSP_CTRL_UP | PSP_CTRL_DOWN))
               == skin_repeat_direction && skin_repeat_wait && --skin_repeat_wait == 0) {
        direction = skin_repeat_direction;
        skin_repeat_wait = 6;
    } else if (!(input.held & skin_repeat_direction)) {
        skin_repeat_direction = skin_repeat_wait = 0;
    }
    if (direction & PSP_CTRL_LEFT) cursor = (cursor + count - 1) % count;
    if (direction & PSP_CTRL_RIGHT) cursor = (cursor + 1) % count;
    if (direction & (PSP_CTRL_UP | PSP_CTRL_DOWN)) {
        int rows = (count + SKIN_COLUMNS - 1) / SKIN_COLUMNS;
        int row = (cursor / SKIN_COLUMNS + rows + (direction & PSP_CTRL_DOWN ? 1 : -1)) % rows;
        cursor = row * SKIN_COLUMNS + cursor % SKIN_COLUMNS;
        if (cursor >= count) cursor = count - 1;
    }
    skin_cursor[skin_collection] = (unsigned)cursor;
    selected_skin = collection->first + cursor;
}

/* Apply a person's command to their swimmer. */
static void steer(Swimmer *swimmer, const SwimCommand *command)
{
    unsigned mass = total_mass(swimmer);
    if (!mass) return;
    Vec center = mass_center(swimmer, mass);
    swimmer->target = command->effort > 0
        ? bound(add(center, scale(command->aim, 165 * command->effort)), 4) : center;
    /* Splitting and ejecting aim where the stick points, even when it is released. */
    Vec pull = bound(add(center, scale(command->aim, 165)), 4);
    Vec rest = swimmer->target;
    swimmer->target = pull;
    if (command->split) split(swimmer, command->aim);
    if (swimmer->eject_wait) --swimmer->eject_wait;
    if (command->eject && !swimmer->eject_wait) {
        eject(swimmer, command->aim);
        swimmer->eject_wait = 8;
    }
    swimmer->target = rest;
}

/* One tick of the pool. People's commands are applied first, then bots think. */
static void simulate(void)
{
    PERF_SPLIT(4);
    for (int id = 0; id < SWIMMERS; ++id)
        if (humans & (1u << id)) steer(&swimmers[id], &commands[id]);

    ++frames;
    for (int n = 0; n < EJECTED; ++n) {
        if (!ejected[n].life) continue;
        --ejected[n].life;
        ejected[n].pos = bound(add(ejected[n].pos, ejected[n].velocity), 4);
        ejected[n].velocity = scale(ejected[n].velocity, 0.92f);
    }
    move_blooms();
    static const unsigned think_interval[] = {10, 6, 5};
    for (int id = 0; id < SWIMMERS; ++id) {
        if (humans & (1u << id)) continue;
        Swimmer *bot = &swimmers[id];
        Cell *lead = &bot->cells[0];
        for (int i = 1; i < PIECES; ++i)
            if (bot->cells[i].mass > lead->mass) lead = &bot->cells[i];
        if (!lead->mass) {
            if (++bot->respawn >= 94 && (frames + (unsigned)id) % 12 == 0) try_respawn(id);
            continue;
        }
        if ((frames + (unsigned)id) % think_interval[difficulty] == 0) {
            const RivalProfile *profile = rival_profile(&rivals[id]);
            if (!bot->next_lapse) bot->next_lapse = frames + 150 + 13 * (unsigned)id;
            if (frames >= bot->next_lapse) {
                static const unsigned wait[] = {110, 200, 380};
                static const unsigned delay[] = {27, 18, 10};
                unsigned pause = (unsigned)(wait[difficulty] * (0.5f + profile->focus));
                bot->next_lapse = frames + pause + (unsigned)(random_unit() * pause);
                bot->rethink = frames + (unsigned)(delay[difficulty] * (1.45f - profile->focus * 0.65f));
            }
            if (frames < bot->rethink) continue;
            bool attack;
            bot->target = bot_target(id, lead, &attack);
            if (attack && lead->mass >= SPLIT_MASS && !lead->merge_wait &&
                frames >= bot->split_ready) {
                int slot = free_cell(bot);
                if (slot >= 0) {
                    bot->split_ready = frames + 160 + (unsigned)(200 * (1 - profile->attack)) +
                                       (unsigned)(random_unit() * 155);
                    throw_piece(bot, lead, slot, lead->mass / 2,
                                target_direction(bot, lead, (Vec){1, 0}));
                }
            }
        }
    }
    PERF_SPLIT(5);
    for (int id = 0; id < SWIMMERS; ++id) move_swimmer(&swimmers[id]);
    PERF_SPLIT(6);
    eat();
    PERF_SPLIT(7);
}

static void step(Input input)
{
    if (input.pressed & PSP_CTRL_START) {
        paused = !paused;
        return;
    }
    if (paused) return;
    if (picking_skin) {
        unsigned old_skin = selected_skin;
        browse_skins(input);
        if (input.pressed & PSP_CTRL_CROSS) {
            audio_play(SFX_CONFIRM);
            start(rng);
        } else if (old_skin != selected_skin) {
            audio_play(SFX_MENU);
        }
        return;
    }
    Swimmer *player = &swimmers[0];
    unsigned mass = total_mass(player);
    bool respawned = false;
    if (!mass) {
        /* The pool plays on behind the menu: respawn into it, or start over. */
        if (input.pressed & PSP_CTRL_SQUARE) {
            start(rng);
            return;
        }
        if (input.pressed & PSP_CTRL_CROSS) {
            for (int attempt = 0; attempt < 40 && !total_mass(player); ++attempt) try_respawn(0);
            if ((mass = total_mass(player))) {
                camera = player->cells[0].pos;
                zoom = zoom_for_spread(radius(mass));
                audio_play(SFX_CONFIRM);
                respawned = true;
            }
        }
    }
    PERF_PLAY_STEP();
#ifdef STRESS_TESTS
    if (mass && (input.pressed & PSP_CTRL_SELECT)) {
        stress = (stress + 1) % STRESS_MODES;
        if (stress == STRESS_SWARM) frames -= frames % 300; /* reseed on the next tick */
        if (!stress) {
            /* Back to normal play: the player restarts small, and the giants shrink. */
            spawn(0, mass_center(player, mass), START_MASS);
            for (int n = 1; n <= 3; ++n)
                if (swimmers[n].cells[0].mass > 400) swimmers[n].cells[0].mass = 400;
        }
        mass = total_mass(player);
    }
    if (stress) stress_pool();
#endif
    SwimCommand *command = &commands[0];
    *command = (SwimCommand){.aim = aim};
    if (mass) {
        Vec stick = {input.x, input.y};
        float effort = fminf(1, sqrtf(norm_sq(stick)));
        if (effort < 0.28f) effort = 0;
        if (effort > 0) aim = unit(stick);
        *command = (SwimCommand){aim, effort, !respawned && (input.pressed & PSP_CTRL_CROSS),
                                 (input.held & PSP_CTRL_SQUARE) != 0};
    }
    simulate();
    unsigned now = total_mass(player);
    if (mass && !now) { audio_play(SFX_LOSS); celebrate_lose("You lose!", NULL, 40); }
    if (now > high) high = now;
    follow_player(now);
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
        /* Zoomed far out, a 20-unit grid is a few pixels apart: noise, and
         * hundreds of lines. Thin it to every second, fourth... line. */
        int step = GRID_STEP;
        while (step * zoom < 6) step *= 2;
        int first_x = (int)fmaxf(0, camera.x - WIDTH / (2 * zoom)) / step * step;
        int first_y = (int)fmaxf(0, camera.y - HEIGHT / (2 * zoom)) / step * step;
        for (int x = first_x; x < POOL_W && sx(x) < WIDTH; x += step)
            if (x > 0 && sx(x) >= 0) rect(sx(x), fy, 1, ly - fy, grid);
        for (int y = first_y; y < POOL_H && sy(y) < ly; y += step) {
            int py = sy(y);
            if (y > 0 && py >= fy) rect(x0, py, x1 - x0, 1, grid);
        }
        rect(x0, y0, x1 - x0, 1, wall);
        rect(x0, y1, x1 - x0, 1, wall);
        rect(x0, fy, 1, ly - fy, wall);
        rect(x1, fy, 1, ly - fy, wall);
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
        const Pellet *pellet = &ejected[i];
        if (!pellet->life) continue;
        int x = sx(pellet->pos.x), y = sy(pellet->pos.y);
        int r = (int)fmaxf(3, 5.2f * zoom);
        if (visible(x, y, r)) disk(x, y, r, pigment[pellet->owner % 6]);
    }
    const Color green = RGB(80, 225, 30);
    const Color rim = RGB(41, 180, 21);
    static float spike_x[32], spike_y[32];
    if (!spike_y[8]) {
        for (int n = 0; n < 32; ++n) {
            spike_x[n] = cosf(n * 0.19634954f);
            spike_y[n] = sinf(n * 0.19634954f);
        }
    }
    for (int i = 0; i < BLOOMS; ++i) {
        if (!blooms[i].mass) continue;
        int x = sx(blooms[i].pos.x), y = sy(blooms[i].pos.y);
        int r = (int)fmaxf(5, radius(blooms[i].mass) * zoom);
        if (!visible(x, y, r + 3)) continue;
        disk(x, y, r, rim);
        /* Tiny viruses cannot show 32 separate spikes anyway. */
        int every = r < 8 ? 4 : r < 16 ? 2 : 1;
        for (int n = 0; n < 32; n += every)
            disk(x + (int)(spike_x[n] * r), y + (int)(spike_y[n] * r), 1, rim);
        disk(x, y, r - 1, green);
        if (blooms[i].feeds && r >= 8)
            disk(x, y, 1 + (r - 4) * (int)blooms[i].feeds / BLOOM_FEEDS, rim);
    }
}

static void draw_cell(int id, const Cell *cell, bool named)
{
    if (!cell->mass) return;
    int x = sx(cell->pos.x), y = sy(cell->pos.y);
    int r = (int)fmaxf(4, radius(cell->mass) * zoom);
    if (!visible(x, y, r + 3)) return;

    static const MoteSkin bot_skin[SWIMMERS] = {
        MOTE_SOLID, MOTE_MARS, MOTE_SWEDEN, MOTE_SOLID, MOTE_CAT, MOTE_SOLID,
        MOTE_EARTH, MOTE_SOLID, MOTE_JAPAN, MOTE_DOG, MOTE_MOON, MOTE_ITALY,
        MOTE_BRAZIL, MOTE_DOG, MOTE_MARS, MOTE_MOON, MOTE_CAT, MOTE_JAPAN,
        MOTE_EARTH, MOTE_SOLID, MOTE_CAT, MOTE_DOG
    };
    MoteSkin skin = id ? bot_skin[id] : selected_skin;
    draw_mote_skin_gpu(x, y, r, skin, pigment[id % 6], cell_rim[id % 6]);
    if (named && r >= 10) {
        const char *name = rivals[id].name;
        int size = label_width(2, name) <= r * 2 - 4 ? 2 : 1;
        int left = x - label_width(size, name) / 2, top = y - 4 * size;
        if (size == 2) {
            label(left - 1, top, size, ink, name);
            label(left + 1, top, size, ink, name);
            label(left, top - 1, size, ink, name);
        }
        label(left, top + 1, size, ink, name);
        label(left, top, size, white, name);
    }
}

/* A red chevron at the screen edge pointing at the nearest off-screen cell
 * that could swallow the player's biggest piece. */
static void draw_threat_arrow(void)
{
    const Swimmer *me = &swimmers[0];
    unsigned biggest = 0;
    for (int i = 0; i < PIECES; ++i) if (me->cells[i].mass > biggest) biggest = me->cells[i].mass;
    if (!biggest || shielded(0)) return;
    Vec center = mass_center(me, total_mass(me));
    float best = 1300.0f * 1300.0f;
    Vec target = center;
    bool found = false;
    for (int id = 1; id < SWIMMERS; ++id) {
        for (int i = 0; i < PIECES; ++i) {
            const Cell *cell = &swimmers[id].cells[i];
            if (!cell->mass || !heavier(cell->mass, biggest)) continue;
            int x = sx(cell->pos.x), y = sy(cell->pos.y);
            float r = radius(cell->mass) * zoom;
            if (x + r > 0 && x - r < WIDTH && y + r > 0 && y - r < HEIGHT) continue; /* already in view */
            float d = norm_sq(sub(cell->pos, center));
            if (d < best) { best = d; target = cell->pos; found = true; }
        }
    }
    if (!found) return;
    float dx = target.x - center.x, dy = target.y - center.y, length = sqrtf(dx * dx + dy * dy);
    if (length < 1) return;
    dx /= length;
    dy /= length;
    /* walk out from the centre to just inside the screen edge */
    float hx = (WIDTH / 2 - 22) / fmaxf(fabsf(dx), 1e-3f), hy = (HEIGHT / 2 - 22) / fmaxf(fabsf(dy), 1e-3f);
    float reach = fminf(hx, hy);
    float tip_x = WIDTH / 2 + dx * reach, tip_y = HEIGHT / 2 + dy * reach;
    bool near = best < 600.0f * 600.0f;
    int pulse = (frames / 8) % 2;
    Color red = near ? RGB(255, 70, 60) : RGB(230, 110, 90);
    for (int k = 0; k < 6; ++k) {
        float back = k * 3.2f;
        for (int side = -1; side <= 1; side += 2) {
            float wx = -dx * back + side * -dy * back * 0.9f, wy = -dy * back + side * dx * back * 0.9f;
            disk((int)(tip_x + wx), (int)(tip_y + wy), 3 + (near && pulse), red);
        }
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

    char line[40];
    hud_panel(8, 238, 236, 20);
    snprintf(line, sizeof(line), "Mass %u   Best %u", mass[0], high);
    label(16, 244, 1, white, line);
    if (mass[0] && shielded(0))
        label(150, 244, 1, pigment[0], "Spawn shield");
    else if (mass[0]) {
        unsigned alive = 0;
        for (int id = 0; id < SWIMMERS; ++id) alive += mass[id] > 0;
        snprintf(line, sizeof(line), "Rank %u of %u", rank, alive);
        label(150, 244, 1, UI_TEXT, line);
    }
    RankEntry rows[LEADERS];
    unsigned count = 0;
    for (; count < LEADERS && lead[count] >= 0; ++count) {
        int id = lead[count];
        rows[count] = (RankEntry){rivals[id].name, mass[id], id ? white : pigment[0], id == 0};
    }
    rank_board(WIDTH - RANK_BOARD_W - 8, 8, "Leaderboard", rows, count,
               mass[0] ? rank : 0, mass[0], pigment[0]);

    enum { MAP_X = 406, MAP_Y = 191, MAP_SIZE = 62 };
    rect(MAP_X - 3, MAP_Y - 3, MAP_SIZE + 6, MAP_SIZE + 6, panel);
    rect(MAP_X, MAP_Y, MAP_SIZE, 1, grid);
    rect(MAP_X, MAP_Y + MAP_SIZE - 1, MAP_SIZE, 1, grid);
    rect(MAP_X, MAP_Y, 1, MAP_SIZE, grid);
    rect(MAP_X + MAP_SIZE - 1, MAP_Y, 1, MAP_SIZE, grid);
    /* The leaders' biggest pieces: red if they could eat you, grey if not. */
    for (int n = 0; n < LEADERS && lead[n] >= 0; ++n) {
        int id = lead[n];
        if (!id) continue;
        const Cell *big = &swimmers[id].cells[0];
        for (int i = 1; i < PIECES; ++i)
            if (swimmers[id].cells[i].mass > big->mass) big = &swimmers[id].cells[i];
        int x = MAP_X + 3 + (int)(clamp(big->pos.x / POOL_W, 0, 1) * (MAP_SIZE - 7));
        int y = MAP_Y + 3 + (int)(clamp(big->pos.y / POOL_H, 0, 1) * (MAP_SIZE - 7));
        int size = big->mass > 4000 ? 3 : big->mass > 800 ? 2 : 1;
        disk(x, y, size, mass[id] > mass[0] ? RGB(235, 90, 80) : RGB(150, 160, 170));
    }
    for (int i = 0; i < PIECES; ++i) {
        const Cell *cell = &swimmers[0].cells[i];
        if (!cell->mass) continue;
        int x = MAP_X + 3 + (int)(clamp(cell->pos.x / POOL_W, 0, 1) * (MAP_SIZE - 7));
        int y = MAP_Y + 3 + (int)(clamp(cell->pos.y / POOL_H, 0, 1) * (MAP_SIZE - 7));
        disk(x, y, 2, pigment[0]);
    }
}

static void draw_skin_picker(void)
{
    static unsigned frame;
    ++frame;
    const MoteCollection *collection = &mote_collections[skin_collection];
    unsigned page = skin_cursor[skin_collection] / SKIN_PAGE_SIZE;
    unsigned count = collection->end - collection->first;
    unsigned pages = (count + SKIN_PAGE_SIZE - 1) / SKIN_PAGE_SIZE;
    rect(0, 0, WIDTH, HEIGHT, UI_BG);
    label(16, 8, 2, UI_TEXT, "Agar skins");
    char info[48];
    if (pages > 1) snprintf(info, sizeof(info), "%u skins   page %u of %u", count, page + 1, pages);
    else snprintf(info, sizeof(info), "%u skins", count);
    label(464 - label_width(1, info), 13, 1, UI_MUTED, info);
    const char *names[MOTE_COLLECTION_COUNT];
    for (unsigned i = 0; i < MOTE_COLLECTION_COUNT; ++i) names[i] = mote_collections[i].name;
    ui_tabs(34, 96, names, MOTE_COLLECTION_COUNT, skin_collection);

    for (int i = 0; i < SKIN_PAGE_SIZE; ++i) {
        MoteSkin skin = collection->first + page * SKIN_PAGE_SIZE + (unsigned)i;
        if (skin >= collection->end) break;
        int x = 16 + (i % SKIN_COLUMNS) * 100, y = 66 + (i / SKIN_COLUMNS) * 55;
        bool active = skin == selected_skin;
        if (active) rect(x - 2, y - 2, 99, 55, RGB(178, 219, 249));
        ui_card(x, y, 95, 51, active);
        draw_mote_skin(x + 47, y + 19, 14, skin, pigment[0], cell_rim[0]);
        const char *name = mote_skin_names[skin];
        ui_center(x + 47, y + 38, 1, active ? UI_TEXT : UI_MUTED, name);
    }

    /* A large live preview: the cell drifts and breathes on the pool's grid. */
    enum { PX = 322, PW = 142, PC = PX + PW / 2 };
    ui_panel(PX, 64, PW, 166);
    rect(PX + 8, 72, PW - 16, 124, paper);
    float t = frame * 0.03f;
    int drift_x = (int)roundf(5 * sinf(t)), drift_y = (int)roundf(4 * sinf(t * 1.3f + 1));
    int offset_x = (int)(frame / 3 % 12), offset_y = (int)(frame / 4 % 12);
    for (int x = PX + 8 + 11 - offset_x; x < PX + PW - 8; x += 12) rect(x, 72, 1, 124, grid);
    for (int y = 72 + 11 - offset_y; y < 196; y += 12) rect(PX + 8, y, PW - 16, 1, grid);
    int radius = 46 + (int)roundf(1.5f * sinf(t * 2.1f));
    draw_mote_skin(PC + drift_x, 134 + drift_y, radius, selected_skin, pigment[0], cell_rim[0]);
    const char *name = mote_skin_names[selected_skin];
    ui_center(PC, 205, label_width(2, name) <= PW - 12 ? 2 : 1, UI_TEXT, name);

    control_guide(246, (const ControlHint[]){
        {BUTTON_DPAD, "Browse"}, {BUTTON_R, "Collection"}, {BUTTON_CONFIRM, "Play"},
        {BUTTON_BACK, UI_RETURN_TO_TITLE}
    }, 4);
}

static void draw_scene(void)
{
    if (picking_skin) {
        draw_skin_picker();
        return;
    }
    PERF_PLAY_DRAW();
    /* Hundreds of overlapping disks, some filling the screen: the GPU draws the pool. */
    gpu_begin();
    /* Few, huge cells: smooth their edges. */
    gpu_filter_disks(true);
    PERF_SPLIT(0);
    draw_pool();
    PERF_SPLIT(1);
    for (int id = SWIMMERS - 1; id >= 0; --id) {
        /* Name the biggest piece, and any piece large enough to read easily.
         * Every piece of a split giant would otherwise spend the sprite budget on text. */
        const Cell *cells = swimmers[id].cells;
        int biggest = 0;
        for (int i = 1; i < PIECES; ++i)
            if (cells[i].mass > cells[biggest].mass) biggest = i;
        for (int i = 0; i < PIECES; ++i)
            draw_cell(id, &cells[i], i == biggest || cells[i].mass * zoom * zoom >= 130);
    }
    PERF_SPLIT(2);
    draw_hud();
    if (!run_ended() && !paused) {
        draw_threat_arrow();
        feed_draw(8, 8);
    }
    PERF_SPLIT(3);

    bool alive = total_mass(&swimmers[0]) > 0;
    if (alive && !paused && (GUIDE_STAYS || frames < 360)) {
        gameplay_guide(214, (const ControlHint[]){
            {BUTTON_DIRECTION, "Move"}, {BUTTON_CONFIRM, "Split"},
            {BUTTON_SQUARE, "Eject"}, {BUTTON_START, "Pause"}
        }, 4);
    }
}

static bool run_ended(void) { return !picking_skin && !total_mass(&swimmers[0]); }

static bool setup_menu_open(void) { return picking_skin; }

static void draw(MenuAction focus)
{
    draw_scene();
    if (paused || run_ended()) {
        char detail[96];
        unsigned seconds = (run_end - run_start) / 60;
        snprintf(detail, sizeof(detail), "Peak mass %u   Best ever %u\nTime %u:%02u   Eaten %u   Top rank %u",
                 run_peak, high, seconds / 60, seconds % 60, run_kills, run_best_rank);
        ui_game_menu("Agar", paused ? "Paused" : "Run ended", paused ? NULL : detail, paused, false, focus);
    }
}

static bool pause_menu_open(void) { return paused; }

/* ---- Save states ----
 * The whole pool: swimmers, food and its grid, pellets, blooms, the run.
 * Left out: the session's best mass, and food_claims and live, which hold
 * pointers but are scratch, rebuilt every step. */
static const SaveRegion save_regions[] = {
    SAVE_REGION(swimmers), SAVE_REGION(commands), SAVE_REGION(humans), SAVE_REGION(rivals),
    SAVE_REGION(food), SAVE_REGION(food_grid), SAVE_REGION(food_links), SAVE_REGION(eaten_food),
    SAVE_REGION(ejected), SAVE_REGION(blooms), SAVE_REGION(camera), SAVE_REGION(aim), SAVE_REGION(zoom),
    SAVE_REGION(frames), SAVE_REGION(next_gulp), SAVE_REGION(run_start), SAVE_REGION(run_end),
    SAVE_REGION(run_kills), SAVE_REGION(run_best_rank), SAVE_REGION(run_peak), SAVE_REGION(run_alive),
    SAVE_REGION(paused), SAVE_REGION(picking_skin), SAVE_REGION(difficulty), SAVE_REGION(skin_collection),
    SAVE_REGION(selected_skin), SAVE_REGION(skin_cursor), SAVE_REGION(rng),
};

static void save_after_load(void)
{
    food_grid.links = food_links;
    memset(food_claims, 0, sizeof(food_claims));
    skin_repeat_direction = skin_repeat_wait = 0;
    feed_reset();
    audio_music(MUSIC_AGAR);
    if (run_peak > high) high = run_peak;
}

static void save_describe(char *name, char *detail)
{
    unsigned seconds = (frames - run_start) / 60;
    snprintf(name, 24, "Agar");
    snprintf(detail, 40, "Mass %u  %s  %u:%02u", total_mass(&swimmers[0]), difficulty == DIFFICULTY_EASY ? "Easy" : difficulty == DIFFICULTY_HARD ? "Hard" : "Normal", seconds / 60, seconds % 60);
}

static const SaveHooks save_hooks = {
    .version = 1, .regions = save_regions, .count = sizeof(save_regions) / sizeof(save_regions[0]),
    .after_load = save_after_load, .describe = save_describe,
};

const Game mote_game = {"agar", "Cell arena", open_skin_picker, step, draw,
                        pause_menu_open, run_ended, setup_menu_open, &save_hooks};
