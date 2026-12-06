#include "arcade.h"
#include "audio.h"
#include "arena_grid.h"
#include "mote_skins.h"
#include "rivals.h"
#include <math.h>
#include <pspctrl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum {
    SWIMMERS = 22, PIECES = 16, FOOD = 3000, EJECTED = 96, BLOOMS = 52, START_BLOOMS = 36,
    POOL_W = 4200, POOL_H = 4200, GRID_STEP = 20, START_MASS = 40,
    FOOD_MASS = 2, EJECT_MASS = 13, EJECT_COST = 18,
    SPLIT_MASS = 35, MERGE_DELAY = 900, SEPARATION_DELAY = 31,
    BLOOM_MASS = 100, BLOOM_FEEDS = 7, PELLET_LIFE = 600, SPAWN_GRACE = 120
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
    Vec target;
    unsigned respawn, next_lapse, rethink, split_ready;
} Swimmer;
typedef struct { Vec pos, velocity; unsigned life, owner; } Pellet;
typedef struct { Vec pos, kick; unsigned mass, feeds; } Bloom;
typedef struct { Cell *cell; float radius; unsigned owner; int predator; } LiveCell;
typedef struct { Cell *cell; float distance; } PickupClaim;

static Swimmer swimmers[SWIMMERS];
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
static unsigned frames, high, eject_wait, next_gulp;
static bool paused, picking_skin;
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
    spawn(id, pos, 24 + (unsigned)(random_unit() * 92));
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

static void start(uint32_t seed)
{
    audio_music(MUSIC_AGAR);
    rng = seed ? seed : 1;
    rival_roster(rivals, SWIMMERS, rng);
    frames = eject_wait = next_gulp = 0;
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

static void throw_piece(Swimmer *swimmer, Cell *parent, int slot, unsigned mass, Vec direction)
{
    parent->mass -= mass;
    parent->merge_wait = MERGE_DELAY + parent->mass / 2;
    parent->settle = SEPARATION_DELAY;
    swimmer->cells[slot] = (Cell){
        .pos = bound(parent->pos, radius(mass)),
        .kick = scale(direction, 11.5f + radius(mass) * 0.04f),
        .mass = mass, .merge_wait = MERGE_DELAY + mass / 2,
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
    audio_play(divided ? SFX_SPLIT : SFX_DENIED);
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
    if (fired) audio_play(SFX_EJECT);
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

static Vec bot_target(int id, const Cell *lead, bool *attack)
{
    const Rival *rival = &rivals[id];
    const RivalProfile *profile = rival_profile(rival);
    bool ram = rival->style == RIVAL_RAMMER;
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
    float chase_range = (difficulty == DIFFICULTY_HARD ? 255 : difficulty == DIFFICULTY_EASY ? 165 : 215) *
                        profile->attack;
    float chase_score = chase_range * chase_range, chase_dist = chase_score;
    unsigned prey = 0;
    for (int other = 0; other < SWIMMERS; ++other) {
        if (id == other || (other == 0 && frames < SPAWN_GRACE)) continue;
        for (int i = 0; i < PIECES; ++i) {
            const Cell *cell = &swimmers[other].cells[i];
            if (!cell->mass) continue;
            Vec offset = sub(cell->pos, lead->pos);
            float d = norm_sq(offset);
            float threat = 70 + 112 * profile->caution;
            /* Use an upper bound on (threat + cell radius)^2 before taking a square root. */
            if (d < 2 * threat * threat + 11.045f * cell->mass && heavier(cell->mass, lead->mass)) {
                threat += radius(cell->mass);
                if (d < threat * threat)
                    flee = sub(flee, scale(unit(offset), 1 - sqrtf(d) / threat));
            }
            if (d < chase_range * chase_range &&
                (heavier(lead->mass, cell->mass) || (ram && cell->mass < lead->mass * 1.6f))) {
                /* Prefer prey that is easy to overtake, or large enough to justify the chase. */
                float ratio = cell->mass / (float)lead->mass;
                float score = d * (ratio < 0.40f ? 1.2f : 0.85f);
                if (score < chase_score) {
                    goal = add(cell->pos, scale(cell->velocity, 8 * profile->focus));
                    chase_score = score;
                    chase_dist = d;
                    prey = cell->mass;
                }
            }
        }
    }
    if (profile->caution >= 0.4f) {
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
    float split_range = difficulty == DIFFICULTY_HARD ? 103 : 84;
    *attack = profile->attack >= 0.55f &&
              chase_dist < split_range * split_range && heavier(lead->mass / 2, prey);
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
            bool ready = !cell->merge_wait && !other->merge_wait;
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
            for (int n = 0; n < EJECTED; ++n) {
                if (!ejected[n].life ||
                    (ejected[n].owner == (unsigned)id && ejected[n].life > PELLET_LIFE - 18)) continue;
                float distance = norm_sq(sub(cell->pos, ejected[n].pos));
                if (distance < r * r) claim_pickup(&pellets[n], cell, distance);
            }
            if (!heavier(cell->mass, BLOOM_MASS)) continue;
            float reach = r - bloom_inset;
            for (int n = 0; n < BLOOMS; ++n) {
                if (!blooms[n].mass) continue;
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

static void eat(void)
{
    collect_pickups();
    unsigned count = 0;

    /* Decide all rival collisions from the same masses. Contested prey goes to
     * the largest overlapping cell, with distance breaking equal-mass ties. */
    for (unsigned id = 0; id < SWIMMERS; ++id) {
        if (!id && frames < SPAWN_GRACE) continue;
        for (int j = 0; j < PIECES; ++j) {
            Cell *cell = &swimmers[id].cells[j];
            if (!cell->mass) continue;
            unsigned i = count++;
            while (i && live[i - 1].cell->mass > cell->mass) {
                live[i] = live[i - 1];
                --i;
            }
            live[i] = (LiveCell){cell, radius(cell->mass), id, -1};
        }
    }
    for (unsigned i = 0; i < count; ++i) {
        LiveCell *prey = &live[i];
        unsigned best_mass = 0;
        float best_dist = 0;
        for (unsigned j = count; j-- > i + 1;) {
            const LiveCell *predator = &live[j];
            unsigned mass = predator->cell->mass;
            if (mass < best_mass || !heavier(mass, prey->cell->mass)) break;
            if (predator->owner == prey->owner) continue;
            float d = norm_sq(sub(predator->cell->pos, prey->cell->pos));
            float reach = predator->radius - prey->radius / 3;
            if (d >= reach * reach) continue;
            if (!best_mass || d < best_dist) {
                prey->predator = (int)j;
                best_mass = mass;
                best_dist = d;
            }
        }
    }
    /* Every predator is strictly heavier, so resolve from smallest to largest. */
    for (unsigned i = 0; i < count; ++i) {
        Cell *cell = live[i].cell;
        if (live[i].predator >= 0) {
            if (!live[i].owner) audio_play(SFX_POP);
            else if (!live[live[i].predator].owner) audio_play(SFX_GULP);
            live[live[i].predator].cell->mass += cell->mass;
            cell->mass = 0;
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
    if (!mass) {
        if (input.pressed & PSP_CTRL_CROSS) start(rng);
        return;
    }
    PERF_PLAY_STEP();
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
    static const unsigned think_interval[] = {10, 6, 5};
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
    for (int id = 0; id < SWIMMERS; ++id) move_swimmer(&swimmers[id]);
    eat();

    mass = total_mass(player);
    if (!mass) audio_play(SFX_LOSS);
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
        if (blooms[i].feeds && r >= 8)
            disk(x, y, 1 + (r - 4) * (int)blooms[i].feeds / BLOOM_FEEDS, rim);
    }
}

static void draw_cell(int id, const Cell *cell)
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
    draw_mote_skin(x, y, r, skin, pigment[id % 6], cell_rim[id % 6]);
    if (r >= 10) {
        const char *name = rivals[id].name;
        int size = label_width(2, name) <= r * 2 - 4 ? 2 : 1;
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
    rect(8, 239, 247, 18, panel);
    snprintf(line, sizeof(line), "MASS %u   BEST %u", mass[0], high);
    label(14, 244, 1, white, line);
    if (mass[0] && frames < SPAWN_GRACE)
        label(177, 244, 1, pigment[0], "SPAWN SHIELD");
    else if (mass[0]) {
        snprintf(line, sizeof(line), "RANK %u", rank);
        label(177, 244, 1, white, line);
    }
    rect(328, 8, 144, 85, panel);
    label(337, 15, 1, UI_MUTED, "Leaderboard");
    rect(336, 30, 128, 1, UI_BORDER);
    for (int i = 0; i < LEADERS && lead[i] >= 0; ++i) {
        int id = lead[i];
        Color color = id ? white : pigment[0];
        rival_rank_row(337, 35 + 10 * i, 462, i + 1, rivals[id].name, mass[id], color);
    }

    enum { MAP_X = 406, MAP_Y = 191, MAP_SIZE = 62 };
    rect(MAP_X - 3, MAP_Y - 3, MAP_SIZE + 6, MAP_SIZE + 6, panel);
    rect(MAP_X, MAP_Y, MAP_SIZE, 1, grid);
    rect(MAP_X, MAP_Y + MAP_SIZE - 1, MAP_SIZE, 1, grid);
    rect(MAP_X, MAP_Y, 1, MAP_SIZE, grid);
    rect(MAP_X + MAP_SIZE - 1, MAP_Y, 1, MAP_SIZE, grid);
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
    const MoteCollection *collection = &mote_collections[skin_collection];
    unsigned page = skin_cursor[skin_collection] / SKIN_PAGE_SIZE;
    unsigned count = collection->end - collection->first;
    unsigned pages = (count + SKIN_PAGE_SIZE - 1) / SKIN_PAGE_SIZE;
    rect(0, 0, WIDTH, HEIGHT, UI_BG);
    label(16, 11, 2, UI_TEXT, "Agar skins");
    char page_label[32];
    snprintf(page_label, sizeof(page_label), "%u skins", count);
    label(464 - label_width(1, page_label), 16, 1, UI_MUTED, page_label);
    for (unsigned i = 0; i < MOTE_COLLECTION_COUNT; ++i) {
        int x = 16 + (int)i * 113;
        bool active = i == skin_collection;
        ui_card(x, 36, 109, 20, active);
        ui_center(x + 54, 42, 1, active ? UI_TEXT : UI_MUTED, mote_collections[i].name);
    }
    for (int i = 0; i < SKIN_PAGE_SIZE; ++i) {
        MoteSkin skin = collection->first + page * SKIN_PAGE_SIZE + (unsigned)i;
        if (skin >= collection->end) break;
        int x = 16 + (i % SKIN_COLUMNS) * 103, y = 65 + (i / SKIN_COLUMNS) * 48;
        bool active = skin == selected_skin;
        ui_card(x, y, 98, 44, active);
        draw_mote_skin(x + 49, y + 15, 11, skin, pigment[0], cell_rim[0]);
        ui_center(x + 49, y + 29, 1, active ? UI_TEXT : UI_MUTED, mote_skin_names[skin]);
    }
    snprintf(page_label, sizeof(page_label), "Page %u of %u", page + 1, pages);
    label(16, 215, 1, UI_MUTED, page_label);
    for (unsigned i = 0; i < pages; ++i)
        rect(88 + (int)i * 12, 218, 8, 2, i == page ? UI_ACCENT : UI_BORDER);

    enum { PREVIEW_X = 332, PREVIEW_W = 132, PREVIEW_CENTER = PREVIEW_X + PREVIEW_W / 2 };
    ui_panel(PREVIEW_X, 65, PREVIEW_W, 153);
    ui_center(PREVIEW_CENTER, 73, 1, UI_MUTED, "Preview");
    rect(PREVIEW_X + 9, 89, 114, 97, paper);
    for (int x = PREVIEW_X + 18; x < PREVIEW_X + 123; x += 12) rect(x, 89, 1, 97, grid);
    for (int y = 95; y < 186; y += 12) rect(PREVIEW_X + 9, y, 114, 1, grid);
    draw_mote_skin(PREVIEW_CENTER, 137, 41, selected_skin, pigment[0], cell_rim[0]);
    const char *name = mote_skin_names[selected_skin];
    ui_center(PREVIEW_CENTER, 197, label_width(2, name) <= 118 ? 2 : 1, UI_TEXT, name);
    rect(16, 230, WIDTH - 32, 1, UI_BORDER);
    button_icon(25, 236, BUTTON_L, UI_MUTED);
    prompt(42, 236, BUTTON_R, UI_MUTED, "Collection");
    prompt(143, 236, BUTTON_DPAD, UI_MUTED, "Browse");
    prompt(246, 236, BUTTON_CONFIRM, UI_TEXT, "Play");
    prompt(326, 236, BUTTON_BACK, UI_MUTED, UI_RETURN_TO_TITLE);
}

static void draw_scene(void)
{
    if (picking_skin) {
        draw_skin_picker();
        return;
    }
    PERF_PLAY_DRAW();
    draw_pool();
    for (int id = SWIMMERS - 1; id >= 0; --id)
        for (int i = 0; i < PIECES; ++i) draw_cell(id, &swimmers[id].cells[i]);
    draw_hud();

    bool alive = total_mass(&swimmers[0]) > 0;
    if (alive && !paused && frames < 360) {
        gameplay_guide(221, (const ControlHint[]){
            {BUTTON_DIRECTION, "Move"}, {BUTTON_CONFIRM, "Split"},
            {BUTTON_SQUARE, "Eject"}, {BUTTON_START, "Pause"}
        }, 4);
    }
}

static bool run_ended(void) { return !picking_skin && !total_mass(&swimmers[0]); }
static bool setup_menu_open(void) { return picking_skin; }

static void draw(MenuAction focus)
{
    if (paused || run_ended()) {
        ui_game_menu("Agar", paused ? "Paused" : "Run ended", paused, false, focus);
    } else {
        draw_scene();
    }
}

static bool pause_menu_open(void) { return paused; }

const Game mote_game = {"agar", "Cell arena", open_skin_picker, step, draw,
                        pause_menu_open, run_ended, setup_menu_open};
