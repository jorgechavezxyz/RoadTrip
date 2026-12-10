#include "achievements.h"
#include "arcade.h"
#include "celebrate.h"
#include "audio.h"
#include "arena_grid.h"
#include "rivals.h"
#include <math.h>
#include <pspctrl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum {
    SNAKES = 13, BODY_SAMPLES = 224, BODY_BLOCK = 16,
    BODY_BLOCKS = (BODY_SAMPLES - 1 + BODY_BLOCK - 1) / BODY_BLOCK,
    TRAIL = 1024, FOOD = 3600, MIN_LENGTH = 12,
    OLD_MAX_MASS = 752, MAX_MASS = 3200, MAX_TAIL = MIN_LENGTH - 1 + MAX_MASS / 4
};
_Static_assert(MAX_TAIL < TRAIL, "trail must cover the longest snake");
static const float pi = 3.14159265f;
static const float gap = 5.0f;
/* The arena is always full size, with all its food. */
static const float ARENA_RADIUS = 2900;

typedef struct { float x, y; } Point;
typedef struct { Point low, high; } BodyBounds;
typedef struct {
    Point body[BODY_SAMPLES];
    Point trail[TRAIL];
    BodyBounds bounds, blocks[BODY_BLOCKS];
    Point spawn_step, prev_head, velocity;
    float heading, aim, speed, trail_offset;
    float last_bot_heading, circling, escape_heading;
    unsigned newest, trail_count, length, body_step, tail, mass, age, boost_ticks;
    unsigned escape_until, risk_start, risk_end;
    unsigned coil_until; /* encircling `prey` until this age */
    int prey;
    float coil_side;
    bool alive, boosting;
} Snake;
/* One tick of control for one snake. Every snake, human or bot, is moved only
 * through its command, so the simulation is a pure function of the seed and the
 * stream of commands: the shape lockstep play over a link needs. */
typedef struct {
    float aim;
    bool boost;
} SnakeCommand;
/* A recent death: its sparks are worth a detour, as they are for a player. */
typedef struct {
    Point pos;
    unsigned value, until;
} Feast;
enum { FEASTS = 8 };
typedef struct {
    Point pos;
    unsigned value;
    bool dropped;
    uint8_t hue;
} Spark;
/* A spark on its way into the mouth that ate it. */
typedef struct {
    Point from;
    uint16_t life;
    uint8_t eater, hue, age, r;
} Gulp;
enum { GULPS = 96, GULP_FRAMES = 6 };

static Snake snakes[SNAKES];
static SnakeCommand commands[SNAKES];
static uint32_t humans = 1; /* snakes steered by people; bots think for the rest */
static Feast feasts[FEASTS];
static Rival rivals[SNAKES];
static uint16_t snake_life[SNAKES];
static Spark sparks[FOOD];
static ArenaGrid food_grid;
static GridLink food_links[FOOD];
static uint16_t eaten_food[FOOD];
static Gulp gulps[GULPS];
static unsigned gulp_next;
static uint32_t rng;
static unsigned ticks, best, last_spark_sound, last_burst_sound;
/* The player's run: when it began and ended, snakes it brought down, the best
 * rank it reached and its longest length, for the summary when it ends. */
static unsigned run_start, run_end, run_kills, run_best_rank, run_peak;
static unsigned near_miss_wait; /* no whoosh before this tick */
static bool paused, in_workshop;
#ifdef STRESS_TESTS
static bool stress;
#endif
#ifdef PERF_LOG
static unsigned burst_frames;
#endif
static Difficulty difficulty = DIFFICULTY_NORMAL;
static unsigned livery;
static Point camera;
static float zoom, arena_radius;
static unsigned food_count;
static const Color ink = RGB(7, 12, 20);
static const Color grid = RGB(46, 64, 86);
static const Color cream = RGB(255, 240, 203);
static const Color amber = RGB(255, 183, 86);
typedef enum {
    EMBER, MINT, ORCHID, ROSE, FROST, CITRON, PEARL, ION, MAGENTA,
    GOLD, COBALT, SCARLET, INK, FOREST, AMBER, LAVENDER, TEAL, CORAL,
    SLATE, CRIMSON, PLUM, LIME, CLOUD, SAND, SILVER, RUST, COLOR_COUNT
} Hue;

static const Color colors[COLOR_COUNT] = {
    RGB(250,154,75), RGB(115,227,70), RGB(173,71,248), RGB(244,75,105),
    RGB(102,171,255), RGB(205,225,75), RGB(229,239,249), RGB(46,212,238),
    RGB(242,104,222), RGB(253,207,74), RGB(64,90,242), RGB(249,53,61),
    RGB(61,69,88), RGB(32,144,92), RGB(255,177,46), RGB(200,167,249),
    RGB(32,160,174), RGB(254,133,125), RGB(111,130,153), RGB(169,38,69),
    RGB(118,48,158), RGB(135,235,59), RGB(250,251,246), RGB(224,187,130),
    RGB(170,187,214), RGB(177,79,50)
};

typedef struct {
    const char *name;
    unsigned width, count;
    uint8_t hues[8];
} Skin;

#define SKIN(name, width, ...) {name, width, sizeof((uint8_t[]){__VA_ARGS__}), {__VA_ARGS__}}
static const Skin skins[] = {
    SKIN("EMBER", 1, EMBER), SKIN("SEA GLASS", 1, MINT),
    SKIN("ORCHID", 1, ORCHID), SKIN("ROSE", 1, ROSE),
    SKIN("FROST", 1, FROST), SKIN("CITRON", 1, CITRON),
    SKIN("PEARL", 1, PEARL), SKIN("ION", 1, ION),
    SKIN("MAGENTA", 1, MAGENTA), SKIN("GOLD", 1, GOLD),
    SKIN("COBALT", 1, COBALT), SKIN("CRIMSON", 1, CRIMSON),

    SKIN("FRANCE", 5, COBALT, CLOUD, SCARLET), SKIN("ITALY", 5, FOREST, CLOUD, SCARLET),
    SKIN("IRELAND", 5, MINT, CLOUD, EMBER), SKIN("GERMANY", 5, INK, CRIMSON, GOLD),
    SKIN("POLAND", 5, CLOUD, SCARLET), SKIN("SWEDEN", 3, COBALT, COBALT, GOLD, COBALT),
    SKIN("FINLAND", 3, CLOUD, CLOUD, COBALT, CLOUD), SKIN("DENMARK", 3, SCARLET, CLOUD, SCARLET),
    SKIN("BRAZIL", 3, FOREST, FOREST, GOLD, COBALT, GOLD),
    SKIN("ROMANIA", 5, COBALT, GOLD, CRIMSON), SKIN("LITHUANIA", 5, GOLD, FOREST, CRIMSON),
    SKIN("CANADA", 3, SCARLET, CLOUD, SCARLET, CLOUD, SCARLET),
    SKIN("SWITZERLAND", 3, CRIMSON, CRIMSON, CLOUD, CRIMSON),
    SKIN("VIETNAM", 3, SCARLET, SCARLET, GOLD, SCARLET),
    SKIN("ARGENTINA", 3, FROST, CLOUD, GOLD, CLOUD, FROST),
    SKIN("COLOMBIA", 3, GOLD, GOLD, COBALT, SCARLET),
    SKIN("ICELAND", 3, COBALT, CLOUD, CRIMSON, CLOUD, COBALT),
    SKIN("SPAIN", 3, CRIMSON, GOLD, GOLD, CRIMSON),

    SKIN("HAZARD", 5, INK, GOLD), SKIN("TIGER", 4, EMBER, EMBER, INK),
    SKIN("RASPBERRY", 4, PLUM, MINT), SKIN("CANDY CANE", 3, CLOUD, CRIMSON),
    SKIN("GLACIER", 5, COBALT, PEARL, FROST), SKIN("WATERMELON", 4, ROSE, MINT, FOREST),
    SKIN("POLLEN", 4, AMBER, SLATE), SKIN("NIGHT TRAIN", 5, SLATE, INK, ION, INK),
    SKIN("LAVA STONE", 4, CRIMSON, SCARLET, INK), SKIN("TAFFY", 3, ROSE, CLOUD, MAGENTA),
    SKIN("ALPINE", 4, TEAL, CLOUD, COBALT), SKIN("MOSAIC", 2, SAND, CORAL, TEAL, PLUM),

    SKIN("SPECTRUM", 3, SCARLET, EMBER, GOLD, LIME, ION, COBALT, ORCHID, MAGENTA),
    SKIN("BLUE HOUR", 3, CLOUD, FROST, COBALT, SLATE, COBALT, FROST),
    SKIN("HEATWAVE", 3, GOLD, AMBER, EMBER, SCARLET, EMBER, AMBER),
    SKIN("FERN", 3, CITRON, LIME, MINT, FOREST, MINT, LIME),
    SKIN("ORCHID FADE", 3, PEARL, LAVENDER, ORCHID, PLUM, ORCHID, LAVENDER),
    SKIN("SUNSET", 3, GOLD, EMBER, CORAL, ROSE, PLUM, ROSE, CORAL, EMBER),
    SKIN("DEEP CURRENT", 3, SLATE, COBALT, TEAL, ION, TEAL, COBALT),
    SKIN("PEACH GLOW", 3, CLOUD, SAND, EMBER, CORAL, EMBER, SAND),
    SKIN("RUBY FADE", 3, CORAL, ROSE, SCARLET, CRIMSON, SCARLET, ROSE),
    SKIN("SUNBEAM", 3, CLOUD, CITRON, GOLD, AMBER, GOLD, CITRON),
    SKIN("PINK STATIC", 3, CLOUD, LAVENDER, MAGENTA, PLUM, MAGENTA, LAVENDER),
    SKIN("MERCURY", 3, CLOUD, PEARL, SILVER, SLATE, SILVER, PEARL),

    SKIN("NIGHT MARKET", 2, TEAL, ION, INK, INK, MAGENTA, PLUM, INK, INK),
    SKIN("CRATER", 4, SLATE, SILVER, INK, PEARL), SKIN("COPPER DUST", 3, RUST, EMBER, SAND, EMBER),
    SKIN("RADIO WAVE", 2, ION, CLOUD, ION, COBALT, INK, COBALT),
    SKIN("CAMPFIRE", 3, RUST, SCARLET, EMBER, GOLD, EMBER, SCARLET),
    SKIN("JADE CIRCUIT", 2, FOREST, FOREST, MINT, CITRON, TEAL, MINT),
    SKIN("MOON JELLY", 3, PEARL, LAVENDER, FROST, ION, FROST, LAVENDER),
    SKIN("FIRE OPAL", 2, AMBER, GOLD, EMBER, CRIMSON, ORCHID, ROSE),
    SKIN("POLAR LIGHT", 3, COBALT, ION, MINT, LAVENDER, MAGENTA),
    SKIN("CHERRY SODA", 2, ROSE, SCARLET, SCARLET, PEARL, SCARLET),
    SKIN("SEAGLASS TIDE", 4, TEAL, MINT, ION, PEARL, FROST),
    SKIN("PRISM DUST", 2, SAND, CORAL, LAVENDER, CLOUD, MINT, FROST)
};
#undef SKIN

enum { SKIN_COUNT = sizeof(skins) / sizeof(skins[0]) };
static const unsigned collections[] = {0, 12, 30, 42, 54, SKIN_COUNT};
static const char *const collection_names[] = {"Solids", "Flags", "Bands", "Gradients", "Arcade"};
enum { COLLECTION_COUNT = sizeof(collection_names) / sizeof(collection_names[0]) };

static unsigned workshop_collection(void)
{
    unsigned group = 0;
    while (livery >= collections[group + 1]) ++group;
    return group;
}

static const Skin *snake_skin(int id)
{
    static const uint8_t bot_skins[SNAKES] = {0, 44, 46, 32, 10, 13, 53, 36, 31, 42, 58, 19, 62};
    return &skins[id ? bot_skins[id] : livery];
}
static Color snake_color(int id)
{
    return colors[snake_skin(id)->hues[0]];
}

static unsigned tail_from_mass(unsigned mass)
{
    return MIN_LENGTH - 1 + mass / 4;
}

static unsigned body_offset(const Snake *snake, unsigned index)
{
    return index == snake->length - 1 ? snake->tail : index * snake->body_step;
}

static Point interpolate(Point a, Point b, float t)
{
    return (Point){a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

static float random_unit(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (rng >> 8) / 16777216.0f;
}

static float distance_sq(Point a, Point b)
{
    float x = a.x - b.x, y = a.y - b.y;
    return x * x + y * y;
}

static inline Point subtract(Point a, Point b)
{
    return (Point){a.x - b.x, a.y - b.y};
}

static inline float dot(Point a, Point b)
{
    return a.x * b.x + a.y * b.y;
}

static inline float cross(Point a, Point b)
{
    return a.x * b.y - a.y * b.x;
}

static inline void include_point(BodyBounds *bounds, Point p)
{
    if (p.x < bounds->low.x) bounds->low.x = p.x;
    if (p.y < bounds->low.y) bounds->low.y = p.y;
    if (p.x > bounds->high.x) bounds->high.x = p.x;
    if (p.y > bounds->high.y) bounds->high.y = p.y;
}

static Point random_position(float margin)
{
    float angle = random_unit() * 2 * pi;
    float radius = sqrtf(random_unit()) * (arena_radius - margin);
    return (Point){cosf(angle) * radius, sinf(angle) * radius};
}

static float snake_radius(const Snake *snake)
{
    return 7.0f + 0.56f * sqrtf(snake->mass);
}

static float taper(unsigned index, unsigned length)
{
    float tip = fminf((length - 1 - index) * 0.2f, 1.0f);
    return 0.78f + 0.22f * tip;
}

static void spawn_food(Spark *spark)
{
    float roll = random_unit();
    *spark = (Spark){.pos = random_position(15), .value = roll < 0.05f ? 7u : roll < 0.25f ? 4u : 2u,
                     .hue = (uint8_t)(rng % (MAGENTA + 1))};
}

static float preferred_zoom(unsigned mass)
{
    float extra = mass > OLD_MAX_MASS ? (mass - OLD_MAX_MASS) / (float)(MAX_MASS - OLD_MAX_MASS) : 0;
    float minimum = 0.60f - 0.12f * extra;
    return fmaxf(minimum, 1.34f / (1.0f + 0.060f * sqrtf(mass > 12 ? mass - 12 : 0)));
}

static bool spawn_clear(Point head, Point tail, int skip)
{
    const float clearance = 115.0f;
    Point low = {fminf(head.x, tail.x), fminf(head.y, tail.y)};
    Point high = {fmaxf(head.x, tail.x), fmaxf(head.y, tail.y)};
    Point span = {tail.x - head.x, tail.y - head.y};
    float span_sq = distance_sq(head, tail);
    for (int i = 0; i < SNAKES; ++i) {
        const Snake *other = &snakes[i];
        if (i == skip || !other->alive) continue;
        if (high.x + clearance < other->bounds.low.x || low.x - clearance > other->bounds.high.x ||
            high.y + clearance < other->bounds.low.y || low.y - clearance > other->bounds.high.y) continue;
        for (unsigned j = 0; j < other->length; ++j) {
            Point point = other->body[j];
            float t = ((point.x - head.x) * span.x + (point.y - head.y) * span.y) / span_sq;
            Point nearest = interpolate(head, tail, fminf(1, fmaxf(0, t)));
            if (distance_sq(nearest, point) < clearance * clearance)
                return false;
        }
    }
    return true;
}

/* Look back along the real path. Before the snake has travelled far enough,
 * the unused part of its trail extends straight back from its spawn point. */
static inline Point trail_at(const Snake *snake, unsigned offset, float fraction)
{
    if (offset > snake->trail_count) {
        float back = (float)(offset - snake->trail_count) - fraction;
        return (Point){snake->trail[0].x - back * snake->spawn_step.x,
                       snake->trail[0].y - back * snake->spawn_step.y};
    }
    unsigned index = (snake->newest + TRAIL - offset) % TRAIL;
    return interpolate(snake->trail[index], snake->trail[(index + 1) % TRAIL], fraction);
}

/* Keep the physical length growing at the same rate while bounding the
 * number of positions updated, checked for collisions, and drawn. */
static void update_body(Snake *snake)
{
    snake->tail = tail_from_mass(snake->mass);
    snake->body_step = (snake->tail + BODY_SAMPLES - 2) / (BODY_SAMPLES - 1);
    snake->length = 1 + (snake->tail + snake->body_step - 1) / snake->body_step;
    snake->bounds = (BodyBounds){snake->body[0], snake->body[0]};
    float fraction = snake->trail_offset / gap;
    for (unsigned i = 1, block = 0; i < snake->length; ++block) {
        Point start = snake->body[i - 1];
        BodyBounds bounds = {start, start};
        unsigned end = i + BODY_BLOCK;
        if (end > snake->length) end = snake->length;
        for (; i < end; ++i) {
            Point p = trail_at(snake, body_offset(snake, i), fraction);
            snake->body[i] = p;
            include_point(&bounds, p);
        }
        snake->blocks[block] = bounds;
        include_point(&snake->bounds, bounds.low);
        include_point(&snake->bounds, bounds.high);
    }
}

static inline bool overlaps(BodyBounds bounds, BodyBounds path, float reach)
{
    return path.high.x >= bounds.low.x - reach && path.low.x <= bounds.high.x + reach
        && path.high.y >= bounds.low.y - reach && path.low.y <= bounds.high.y + reach;
}

/* Lay a snake out in a straight line behind its head. */
static void place_snake(Snake *snake, Point head, float heading, unsigned mass)
{
    snake->alive = true;
    snake->boosting = false;
    snake->newest = snake->trail_count = snake->age = snake->boost_ticks = 0;
    snake->trail_offset = 0;
    snake->aim = snake->heading = heading;
    snake->last_bot_heading = heading;
    snake->circling = 0;
    snake->escape_until = snake->risk_end = snake->coil_until = 0;
    snake->prey = -1;
    snake->risk_start = 120;
    snake->speed = 1.8f;
    snake->mass = mass;
    snake->spawn_step = (Point){cosf(heading) * gap, sinf(heading) * gap};
    snake->velocity = interpolate((Point){0, 0}, snake->spawn_step, snake->speed / gap);
    snake->prev_head = snake->trail[0] = snake->body[0] = head;
    update_body(snake);
}

static void spawn_snake(int id)
{
    Snake *snake = &snakes[id];
    Point head = {0, 0};
    float heading = 0;
    bool human = humans & (1u << id);
    unsigned mass = human ? 12 : 12 + (unsigned)(random_unit() * 66);
    unsigned tail_offset = tail_from_mass(mass);
    float dx = gap, dy = 0;
    /* At the start of a match the local player begins in the middle. */
    if (id || ticks) {
        float wall = arena_radius - 30;
        for (int attempt = 0;; ++attempt) {
            if (attempt == 50) return;
            head = random_position(175);
            if (!ticks && !human && attempt < 40) {
                /* the opening bots start within reach of the middle, not
                 * scattered across the whole arena, so a run starts lively */
                float angle = random_unit() * 2 * pi, reach = 380 + random_unit() * 1050;
                head = (Point){cosf(angle) * reach, sinf(angle) * reach};
            }
            heading = random_unit() * 2 * pi - pi;
            dx = cosf(heading) * gap;
            dy = sinf(heading) * gap;
            Point tail = {head.x - tail_offset * dx, head.y - tail_offset * dy};
            if (distance_sq(tail, (Point){0, 0}) < wall * wall && spawn_clear(head, tail, id))
                break;
        }
    }
    place_snake(snake, head, heading, mass);
    commands[id] = (SnakeCommand){heading, false};
    if (id == 0) {
        run_start = ticks;
        run_kills = 0;
        run_best_rank = SNAKES;
        run_peak = mass;
    }
}

static void drop_food(Point point, unsigned value, unsigned hue);
static unsigned coat_index(int id, unsigned index);

/* End a snake, scattering sparks along its body. */
static void burst(Snake *snake)
{
    /* As in slither.io, the body turns into big sparks in its own colours. */
    int id = (int)(snake - snakes);
    if (!id) { audio_play(SFX_LOSS); celebrate_lose("You lose!", NULL, 40); }
    else if (ticks >= last_burst_sound && distance_sq(snake->body[0], snakes[0].body[0]) < 300 * 300) {
        audio_play(SFX_POP);
        last_burst_sound = ticks + 8;
    }
    snake->alive = false;
    ++snake_life[id];
    if (snake->mass >= 40) {
        /* Remember where the remains lie; the oldest record gives way. */
        Feast *slot = &feasts[0];
        for (unsigned i = 1; i < FEASTS; ++i)
            if (feasts[i].until < slot->until) slot = &feasts[i];
        *slot = (Feast){snake->body[snake->length / 3], snake->mass, ticks + 420};
    }
    unsigned spark_mass = 7 + 3 * (snake->body_step - 1);
    for (unsigned j = 0; j < snake->length; j += 2)
        if (distance_sq(snake->body[j], (Point){0, 0}) < arena_radius * arena_radius)
            drop_food(snake->body[j], spark_mass, coat_index(id, body_offset(snake, j)));
}

#ifdef STRESS_TESTS
/* Debug stress test: while toggled on with Select, every snake is full length and laid
 * out in parallel rows across the screen, spaced so no head touches a body. */
static void stress_arena(void)
{
    for (int id = 0; id < SNAKES; ++id) {
        int row = (id + SNAKES / 2) % SNAKES - SNAKES / 2; /* the player gets the middle row */
        Point head = {MAX_TAIL * gap * 0.5f, row * 84.0f};
        place_snake(&snakes[id], head, 0, MAX_MASS);
    }
}
#endif

static void start(uint32_t seed)
{
    audio_music(MUSIC_SLITHER);
    rng = seed ? seed : 1;
    rival_roster(rivals, SNAKES, rng);
    feed_reset();
    near_miss_wait = 0;
    ticks = last_spark_sound = last_burst_sound = 0;
    camera = (Point){0, 0};
    zoom = preferred_zoom(12);
    arena_radius = ARENA_RADIUS;
    food_count = FOOD;
    paused = false;
#ifdef STRESS_TESTS
    stress = false;
#endif
#ifdef PERF_LOG
    burst_frames = 0;
#endif
    memset(snakes, 0, sizeof(snakes));
    memset(feasts, 0, sizeof(feasts));
    for (unsigned i = 0; i < GULPS; ++i) gulps[i].age = GULP_FRAMES;
    for (int i = 0; i < SNAKES; ++i) spawn_snake(i);
    for (unsigned i = 0; i < food_count; ++i) spawn_food(&sparks[i]);
    for (unsigned i = 0; i < 20; ++i) {
        float heading = random_unit() * 2 * pi;
        float distance = 35 + 120 * sqrtf(random_unit());
        sparks[i].pos = (Point){cosf(heading) * distance, sinf(heading) * distance};
    }
    grid_reset(&food_grid, food_links, FOOD, -3072);
    for (unsigned i = 0; i < food_count; ++i)
        grid_place(&food_grid, i, sparks[i].pos.x, sparks[i].pos.y);
}

static void open_workshop(uint32_t seed, Difficulty selected_difficulty)
{
    difficulty = selected_difficulty;
    rng = seed ? seed : 1;
    in_workshop = true;
    paused = false;
}

static float turn_delta(float desired, float current)
{
    float delta = desired - current;
    while (delta > pi) delta -= 2 * pi;
    while (delta < -pi) delta += 2 * pi;
    return delta;
}

static void drop_food(Point point, unsigned value, unsigned hue)
{
    /* Ink would vanish on the dark floor. */
    if (hue == INK) hue = SLATE;
    /* Prefer replacing natural food near a random slot. The search is bounded:
     * a big snake drops ~100 pieces when it dies, and scanning the whole food
     * array for each one stalled the game for several frames once most of the
     * nearby slots already held dropped food. */
    unsigned slot = rng % food_count;
    for (unsigned i = 0, candidate = slot; i < 32; ++i) {
        if (!sparks[candidate].dropped) {
            slot = candidate;
            break;
        }
        if (++candidate == food_count) candidate = 0;
    }
    sparks[slot] = (Spark){.pos = point, .value = value, .dropped = true, .hue = (uint8_t)hue};
    grid_place(&food_grid, slot, point.x, point.y);
    random_unit();
}

static inline float unit_clamp(float t)
{
    return t < 0 ? 0 : t > 1 ? 1 : t;
}

static BodyBounds path_bounds(Point a, Point b)
{
    BodyBounds bounds = {a, a};
    include_point(&bounds, b);
    return bounds;
}

/* A tapered body link is the union of circles along its center line. */
static bool hits_link(Point point, Point a, Point b, float ra, float rb)
{
    Point v = subtract(b, a), q = subtract(point, a);
    float dr = rb - ra;
    float divisor = dot(v, v) - dr * dr;
    if (divisor <= 0) return dot(q, q) < ra * ra || distance_sq(point, b) < rb * rb;
    float t = unit_clamp((dot(q, v) + ra * dr) / divisor);
    float radius = ra + t * dr;
    Point offset = {q.x - t * v.x, q.y - t * v.y};
    return dot(offset, offset) < radius * radius;
}

static bool swept_link(Point from, Point to, Point a, Point b, float ra, float rb)
{
    if (hits_link(to, a, b, ra, rb) || hits_link(from, a, b, ra, rb) ||
        hits_link(a, from, to, ra, ra) || hits_link(b, from, to, rb, rb)) return true;
    /* Two paths may cross with all four endpoints outside the other path. */
    Point travel = subtract(to, from), link = subtract(b, a), offset = subtract(a, from);
    float divisor = cross(travel, link);
    if (fabsf(divisor) < 0.0001f) return false;
    float t = cross(offset, link) / divisor, u = cross(offset, travel) / divisor;
    return t >= 0 && t <= 1 && u >= 0 && u <= 1;
}

static bool hits_body(const Snake *other, Point from, Point to, BodyBounds path,
                      float own_radius, float other_radius)
{
    float reach = own_radius + other_radius;
    if (!overlaps(other->bounds, path, reach)) return false;
    /* Reject groups of links before doing any projections or divisions. */
    for (unsigned j = 1, block = 0; j < other->length; ++block) {
        unsigned end = j + BODY_BLOCK;
        if (end > other->length) end = other->length;
        if (!overlaps(other->blocks[block], path, reach)) {
            j = end;
            continue;
        }
        for (; j < end; ++j) {
            Point a = other->body[j - 1], b = other->body[j];
            if (!overlaps(path_bounds(a, b), path, reach)) continue;
            float ra = reach, rb = reach;
            unsigned offset = body_offset(other, j);
            if (offset + 5 > other->tail) {
                ra = own_radius + other_radius * taper(body_offset(other, j - 1), other->tail + 1);
                rb = own_radius + other_radius * taper(offset, other->tail + 1);
            }
            if (swept_link(from, to, a, b, ra, rb)) return true;
        }
    }
    return false;
}

static bool intercept_target(int id, float turn_limit, Point *target)
{
    const Snake *bot = &snakes[id];
    Point head = bot->body[0];
    float best = 150.0f;
    bool found = false;
    for (int i = 0; i < SNAKES; ++i) {
        const Snake *rival = &snakes[i];
        if (i == id || !rival->alive) continue;
        Point offset = subtract(head, rival->body[0]);
        if (dot(offset, offset) > 230 * 230) continue;
        Point forward = {rival->velocity.x / rival->speed, rival->velocity.y / rival->speed};
        float ahead = dot(offset, forward);
        float clearance = snake_radius(bot) + snake_radius(rival) + 8;
        if (ahead < 12 || ahead > 150 || fabsf(cross(offset, forward)) < clearance) continue;
        float lead = ahead + clearance;
        Point cut = {rival->body[0].x + forward.x * lead, rival->body[0].y + forward.y * lead};
        Point path = subtract(cut, head);
        float distance = sqrtf(dot(path, path));
        float wall = arena_radius - 65;
        if (distance >= best || dot(cut, cut) >= wall * wall) continue;
        float angle = fabsf(turn_delta(atan2f(path.y, path.x), bot->heading));
        if (angle > pi * 0.5f) continue;
        float arrival = distance / 4.15f + 0.55f * angle / turn_limit;
        if (lead / rival->speed < arrival + 5) continue;
        best = distance;
        *target = cut;
        found = true;
    }
    return found;
}

static float snake_scale(const Snake *snake)
{
    return fminf(6.0f, snake_radius(snake) / 7.0f);
}

static float snake_turn_limit(float scale)
{
    float thick = (7.0f - scale) / 6.0f;
    /* Keep the quadratic slowdown, but give the thickest snakes more steering. */
    return 0.069f * (0.17f + 0.83f * thick * thick);
}

static bool route_blocked(int id, Point from, Point to, float first, float last, float margin)
{
    BodyBounds path = path_bounds(from, to);
    for (int i = 0; i < SNAKES; ++i) {
        const Snake *rival = &snakes[i];
        if (i == id || !rival->alive) continue;
        /* At 3,200 mass the radius is under 39. Reject distant bodies and heads together. */
        if (!overlaps(rival->bounds, path, margin + 39 + last * rival->speed)) continue;
        float radius = snake_radius(rival);
        if (hits_body(rival, from, to, path, margin, radius)) return true;
        /* The body mostly stays on its trail. The moving head deserves its own forecast. */
        float reach = margin + radius;
        float limit = reach + last * rival->speed;
        if (!overlaps(path, (BodyBounds){rival->body[0], rival->body[0]}, limit)) continue;
        Point p = {rival->body[0].x + rival->velocity.x * first,
                   rival->body[0].y + rival->velocity.y * first};
        Point q = {rival->body[0].x + rival->velocity.x * last,
                   rival->body[0].y + rival->velocity.y * last};
        if (hits_link((Point){0, 0}, subtract(from, p), subtract(to, q), reach, reach))
            return true;
    }
    return false;
}

/* Sample three short arcs of the turn the bot can actually make. */
static float route_cost(int id, float direction, float turn_limit, bool hard, bool boost)
{
    const Snake *snake = &snakes[id];
    float size = snake_radius(snake);
    float interval = (hard ? 9.0f : 8.0f) + (size - 7.0f) * 0.45f;
    /* At boost speed, keep samples close enough to catch nearby bodies. */
    if (boost) interval = fminf(interval, 7.0f);
    float distance = (boost ? 4.15f : snake->speed) * interval;
    bool taking_risk = snake->age >= snake->risk_start && snake->age < snake->risk_end;
    float caution = rival_profile(&rivals[id])->caution;
    float margin = size + (taking_risk ? caution * 3.0f : 2.0f + caution * 9 + (hard ? 2 : 0));
    float wall = arena_radius - margin;
    float wall_sq = wall * wall;
    float heading = snake->heading;
    Point p = snake->body[0];
    float cost = 0;
    float first = 0;
    for (int i = 0; i < 3; ++i) {
        float delta = turn_delta(direction, heading);
        float limit = turn_limit * interval;
        float turn = fmaxf(-limit, fminf(limit, delta));
        float middle = heading + turn * 0.5f;
        Point next = {p.x + cosf(middle) * distance, p.y + sinf(middle) * distance};
        heading += turn;
        float weight = (float)(3 - i);
        float outside = dot(next, next) - wall_sq;
        if (outside > 0) cost += (4.0f + outside / (48 * wall)) * weight;
        float last = fminf((i + 1) * interval, 24);
        if (route_blocked(id, p, next, first, last, margin))
            cost += (hard ? 5.0f : 4.0f) * weight;
        first = last;
        p = next;
    }
    return cost;
}

static bool nearby_rival_heading(int id, const RivalProfile *profile, float *heading)
{
    bool ram = rivals[id].style == RIVAL_RAMMER;
    if (!ram && profile->caution < 0.75f) return false;
    const Snake *snake = &snakes[id];
    float closest = ram ? 132 * 132 : 110 * 110;
    Point offset = {0, 0};
    for (int other = 0; other < SNAKES; ++other) {
        if (other == id || !snakes[other].alive) continue;
        Point delta = subtract(snakes[other].body[0], snake->body[0]);
        float d = dot(delta, delta);
        if (d >= closest || (ram && dot(delta, snake->velocity) <= 0)) continue;
        closest = d;
        offset = delta;
    }
    if (offset.x == 0 && offset.y == 0) return false;
    *heading = ram ? atan2f(offset.y, offset.x) : atan2f(-offset.y, -offset.x);
    return true;
}

/* The nearest fresh kill worth a detour, as a player would race to one. */
static bool feast_target(int id, const RivalProfile *profile, Point *target, float *distance)
{
    const Snake *snake = &snakes[id];
    float reach = 430 + 380 * (1 - profile->caution) + (rivals[id].style == RIVAL_SCAVENGER ? 220 : 0);
    float best = reach * reach;
    bool found = false;
    float wall = arena_radius - 60;
    for (unsigned i = 0; i < FEASTS; ++i) {
        const Feast *feast = &feasts[i];
        if (feast->until <= ticks || feast->value < snake->mass / 3) continue;
        float d = distance_sq(feast->pos, snake->body[0]);
        /* Close by, the spark search already sees the remains. */
        if (d < 120 * 120 || d >= best || dot(feast->pos, feast->pos) >= wall * wall) continue;
        best = d;
        *target = feast->pos;
        found = true;
    }
    if (found) *distance = sqrtf(best);
    return found;
}

/* A long snake can circle a much smaller one and close the loop on it. The circle
 * must be wider than the snake can turn and shorter than its body. */
static float coil_radius(const Snake *snake, const Snake *prey)
{
    float turning = snake->speed / snake_turn_limit(snake_scale(snake));
    float body = snake->tail * gap;
    float radius = fmaxf(turning * 1.15f, snake_radius(snake) + snake_radius(prey) + 14);
    return radius * 2 * pi < body * 0.85f ? radius : 0;
}

static bool coil_heading(int id, const RivalProfile *profile, float *heading)
{
    Snake *snake = &snakes[id];
    if (snake->prey >= 0 && (snake->age >= snake->coil_until || !snakes[snake->prey].alive))
        snake->prey = -1;
    if (snake->prey < 0) {
        if (snake->mass < 220 || profile->attack < 0.35f) return false;
        float best = 170 * 170;
        for (int i = 0; i < SNAKES; ++i) {
            const Snake *other = &snakes[i];
            if (i == id || !other->alive || other->mass * 3 > snake->mass) continue;
            float d = distance_sq(other->body[0], snake->body[0]);
            if (d >= best || !coil_radius(snake, other)) continue;
            best = d;
            snake->prey = i;
        }
        if (snake->prey < 0) return false;
        Point offset = subtract(snake->body[0], snakes[snake->prey].body[0]);
        snake->coil_side = cross(offset, snake->velocity) >= 0 ? 1.0f : -1.0f;
        snake->coil_until = snake->age + 180 + (unsigned)(profile->focus * 160);
    }
    const Snake *prey = &snakes[snake->prey];
    float radius = coil_radius(snake, prey);
    Point offset = subtract(snake->body[0], prey->body[0]);
    float distance = sqrtf(dot(offset, offset));
    if (!radius || distance > radius * 2.6f) {
        snake->prey = -1;
        return false;
    }
    /* Follow the tangent, leaning in or out to hold the circle. */
    float lean = fmaxf(-0.7f, fminf(0.9f, 1.4f * (distance - radius) / radius));
    *heading = atan2f(offset.y, offset.x) + snake->coil_side * (pi * 0.5f + lean);
    return true;
}

static float bot_heading(int id, float turn_limit, bool hard, bool *chase)
{
    Snake *snake = &snakes[id];
    const Rival *rival = &rivals[id];
    const RivalProfile *profile = rival_profile(rival);
    float change = turn_delta(snake->heading, snake->last_bot_heading);
    snake->last_bot_heading = snake->heading;
    snake->circling = snake->circling * (difficulty == DIFFICULTY_EASY ? 0.98f : 0.987f) + change;
    /* Circling is the point while encircling prey, not a loop to break out of. */
    if (snake->prey >= 0) snake->circling = 0;
    if (snake->age >= snake->escape_until && fabsf(snake->circling) > 2.6f) {
        /* Break a sustained turn and hold an exit course long enough to leave the loop. */
        snake->escape_heading = snake->heading - copysignf(0.55f, snake->circling);
        snake->escape_until = snake->age + 48 + (unsigned)(random_unit() * 36);
        snake->circling = 0;
    }
    if (snake->age >= snake->risk_start && snake->age >= snake->risk_end) {
        unsigned wait = (unsigned)((hard ? 460 : difficulty == DIFFICULTY_EASY ? 150 : 250) *
                                   (0.45f + profile->focus * 0.9f));
        snake->risk_start = snake->age + wait + (unsigned)(random_unit() * wait);
        snake->risk_end = snake->risk_start + 36 + (unsigned)(random_unit() * 24);
    }
    bool escaping = snake->age < snake->escape_until;
    Point head = snake->body[0], target = {0, 0};
    float best_food = 240 * 240;
    bool rich_food = false;
    *chase = false;
    float custom_heading = 0;
    bool maneuver = !escaping && nearby_rival_heading(id, profile, &custom_heading);
    if (maneuver && rival->style == RIVAL_RAMMER &&
        snake->age >= snake->risk_start && snake->age < snake->risk_end)
        return custom_heading;
    float wall = arena_radius - snake_radius(snake) - 20;
    if (!escaping && !maneuver) {
        float rear_penalty = 9 / turn_limit;
        float dropped_value = rival->style == RIVAL_SCAVENGER ? 0.24f : 0.43f;
        GridQuery query = grid_query(&food_grid, head.x, head.y, 340, 340);
        for (int i; (i = grid_next(&query)) >= 0;) {
            const Spark *spark = &sparks[i];
            Point offset = subtract(spark->pos, head);
            float d = dot(offset, offset);
            float value = spark->dropped && spark->value >= 7 ? dropped_value : spark->value >= 4 ? 0.70f : 1;
            float closing = dot(offset, snake->velocity);
            /* A close spark behind the head often takes longer to reach than one ahead. */
            float score = d * value;
            if (closing < 0) score -= closing * rear_penalty;
            if (score >= best_food || dot(spark->pos, spark->pos) >= wall * wall) continue;
            best_food = score;
            target = spark->pos;
            rich_food = spark->dropped && spark->value >= 7 && d > 40 * 40 && d < 135 * 135;
        }
        float attack_threshold = hard ? 0.34f : difficulty == DIFFICULTY_EASY ? 0.85f : 0.5f;
        if (difficulty != DIFFICULTY_EASY) {
            float coil;
            if (coil_heading(id, profile, &coil) && route_cost(id, coil, turn_limit, hard, false) == 0)
                return coil;
        }
        if (profile->attack >= attack_threshold && snake->mass >= 28) {
            Point cut;
            if (intercept_target(id, turn_limit, &cut)) {
                float attack = atan2f(cut.y - head.y, cut.x - head.x);
                if (route_cost(id, attack, turn_limit, hard, false) == 0) {
                    *chase = true;
                    return attack;
                }
            }
        }
        Point feast;
        float feast_distance;
        if (!rich_food && feast_target(id, profile, &feast, &feast_distance)) {
            float rush = atan2f(feast.y - head.y, feast.x - head.x);
            if (route_cost(id, rush, turn_limit, hard, false) == 0) {
                *chase = feast_distance > 200;
                return rush;
            }
        }
    }
    float desired = escaping ? snake->escape_heading :
                    maneuver ? custom_heading : atan2f(target.y - head.y, target.x - head.x);
    const float offsets[] = {0, 0.55f, -0.55f, 1.10f, -1.10f, 1.65f, -1.65f, 2.30f, -2.30f};
    float best_cost = route_cost(id, desired, turn_limit, hard, false), heading = desired;
    if (best_cost == 0) {
        *chase = rich_food || (maneuver && profile->caution >= 0.75f);
        return desired;
    }
    for (unsigned i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
        float direction = snake->heading + offsets[i];
        float cost = fabsf(turn_delta(desired, direction));
        if (cost >= best_cost) continue;
        cost += route_cost(id, direction, turn_limit, hard, false);
        if (cost < best_cost) {
            best_cost = cost;
            heading = direction;
            if (cost == 0) break;
        }
    }
    return heading;
}

static void move_snake(Snake *snake, bool boost)
{
    snake->boosting = boost && snake->mass >= 4;
    /* Movement follows slither.io: thickness (1 for a newborn snake) speeds up
     * cruising a little and slows turning a lot, so big snakes sweep wide
     * circles; a boost is the same speed at any size and turns as sharply. */
    float scale = snake_scale(snake);
    float desired_speed = snake->boosting ? 4.15f : 1.92f * (4.25f + 0.5f * scale) / 4.75f;
    snake->speed += (desired_speed - snake->speed) * (snake->boosting ? 0.26f : 0.18f);
    float turn = turn_delta(snake->aim, snake->heading);
    float max_turn = snake_turn_limit(scale);
    snake->heading = turn_delta(snake->heading + fmaxf(-max_turn, fminf(max_turn, turn)), 0);
    Point old = snake->body[0];
    snake->prev_head = old;
    snake->velocity = (Point){snake->speed * cosf(snake->heading),
                             snake->speed * sinf(snake->heading)};
    Point head = {old.x + snake->velocity.x, old.y + snake->velocity.y};
    float travel = snake->trail_offset + snake->speed;
    if (travel >= gap) {
        snake->newest = (snake->newest + 1) % TRAIL;
        if (snake->trail_count < TRAIL - 1) ++snake->trail_count;
        snake->trail[snake->newest] = interpolate(old, head, (gap - snake->trail_offset) / snake->speed);
        travel -= gap;
    }
    snake->trail_offset = travel;
    snake->body[0] = head;
    if (snake->boosting && ++snake->boost_ticks == 15) {
        snake->boost_ticks = 0;
        drop_food(trail_at(snake, snake->tail, travel / gap), 1,
                  coat_index((int)(snake - snakes), snake->tail));
        snake->mass -= 4;
    }
    update_body(snake);
    ++snake->age;
}

static int crash_killer[SNAKES];

/* The player's head brushing past another snake without touching: a whoosh,
 * at most every couple of seconds. */
static void check_near_miss(void)
{
    const Snake *me = &snakes[0];
    if (!me->alive || ticks < near_miss_wait || ticks < 120) return;
    Point head = me->body[0];
    float size = snake_radius(me);
    for (int i = 1; i < SNAKES; ++i) {
        const Snake *other = &snakes[i];
        if (!other->alive) continue;
        float touch = size + snake_radius(other), reach = touch + 12;
        if (head.x < other->bounds.low.x - reach || head.x > other->bounds.high.x + reach ||
            head.y < other->bounds.low.y - reach || head.y > other->bounds.high.y + reach) continue;
        for (unsigned j = 0; j < other->length; ++j) {
            float d = distance_sq(head, other->body[j]);
            if (d < reach * reach && d > touch * touch) {
                audio_play(SFX_NEAR_MISS);
                near_miss_wait = ticks + 150;
                return;
            }
        }
    }
}

static bool crashed(int id)
{
    crash_killer[id] = -1;
    const Snake *snake = &snakes[id];
    Point from = snake->prev_head, head = snake->body[0];
    float size = snake_radius(snake);
    float wall = arena_radius - size;
    if (dot(head, head) >= wall * wall) return true;

    BodyBounds path = path_bounds(from, head);
    for (int i = 0; i < SNAKES; ++i) {
        const Snake *other = &snakes[i];
        if (i == id || !other->alive) continue;
        float radius = snake_radius(other);
        float reach = size + radius - 1;
        /* Relative motion makes a head-on hit symmetric at any speed. */
        if (overlaps(path_bounds(other->prev_head, other->body[0]), path, reach) &&
            hits_link((Point){0, 0}, subtract(from, other->prev_head),
                      subtract(head, other->body[0]), reach, reach)) { crash_killer[id] = i; return true; }
        if (hits_body(other, from, head, path, size - 1, radius)) { crash_killer[id] = i; return true; }
    }
    return false;
}

static void eat_food(Snake *snake)
{
    /* Sparks are pulled in from a little ahead of the head, as in slither.io. */
    float reach = snake_radius(snake) * 1.5f + 6;
    Point head = snake->body[0];
    GridQuery query = grid_query(&food_grid, head.x, head.y, reach, reach);
    unsigned eaten = 0;
    for (int i; (i = grid_next(&query)) >= 0;) {
        Spark *spark = &sparks[i];
        if (distance_sq(snake->body[0], spark->pos) >= reach * reach) continue;
        if (distance_sq(spark->pos, (Point){0, 0}) >= arena_radius * arena_radius) continue;
        snake->mass = snake->mass + spark->value > MAX_MASS ? MAX_MASS : snake->mass + spark->value;
        eaten_food[eaten++] = (uint16_t)i;
        Gulp *gulp = &gulps[gulp_next++ % GULPS];
        unsigned id = (unsigned)(snake - snakes);
        *gulp = (Gulp){spark->pos, snake_life[id], (uint8_t)id, spark->hue, 0,
                       (uint8_t)(spark->value >= 7 ? 3 : spark->value >= 4 ? 2 : 1)};
    }
    for (unsigned j = 0; j < eaten; ++j) {
        unsigned i = eaten_food[j];
        spawn_food(&sparks[i]);
        grid_place(&food_grid, i, sparks[i].pos.x, sparks[i].pos.y);
    }
    if (tail_from_mass(snake->mass) != snake->tail) update_body(snake);
    if (eaten && snake == &snakes[0] && ticks >= last_spark_sound) {
        audio_play(SFX_SPARK);
        last_spark_sound = ticks + 5;
    }
}

/* One tick of the arena from the snakes' commands. Bots fill in their own
 * commands first; human commands come from the caller. */
static void simulate(void)
{
    PERF_SPLIT(4);
    unsigned think_interval = difficulty == DIFFICULTY_EASY ? 7 : 4;
    for (int i = 0; i < SNAKES; ++i) {
        Snake *bot = &snakes[i];
        if (humans & (1u << i)) continue;
        if (!bot->alive) {
            spawn_snake(i);
            continue;
        }
        if ((ticks + (unsigned)i) % think_interval == 0) {
            bool hard = difficulty == DIFFICULTY_HARD, chase;
            float turn_limit = snake_turn_limit(snake_scale(bot));
            float aim = bot_heading(i, turn_limit, hard, &chase);
            unsigned reserve = hard ? 24 : 40;
            commands[i].aim = aim;
            commands[i].boost = chase && difficulty != DIFFICULTY_EASY && bot->mass >= reserve &&
                fabsf(turn_delta(aim, bot->heading)) < 0.42f &&
                route_cost(i, aim, turn_limit, hard, true) == 0;
        }
    }
    for (int i = 0; i < SNAKES; ++i) {
        Snake *snake = &snakes[i];
        if (!snake->alive) continue;
        snake->aim = commands[i].aim;
        /* Bots keep a reserve of mass rather than boost themselves tiny. */
        move_snake(snake, commands[i].boost && ((humans & (1u << i)) || snake->mass >= 24));
    }

    PERF_SPLIT(5);
    bool hit[SNAKES] = {false};
    for (int i = 0; i < SNAKES; ++i)
        if (snakes[i].alive) hit[i] = crashed(i);

    for (int i = 0; i < SNAKES; ++i) {
        Snake *snake = &snakes[i];
        if (hit[i]) {
            if (i && crash_killer[i] == 0 && snakes[0].alive) {
                ++run_kills;
                achievement_unlock(ACH_SLITHER_FIRST);
                if (run_kills >= 5) achievement_unlock(ACH_SLITHER_FIVE);
                feed_push(RGB(255, 214, 110), "You took out %s", rivals[i].name);
            } else if (i && crash_killer[i] > 0 && snake->mass >= 150) {
                /* bot on bot: only the big ones, so the feed stays quiet */
                feed_push(UI_MUTED, "%s took out %s", rivals[crash_killer[i]].name, rivals[i].name);
            }
            if (i == 0) run_end = ticks;
            burst(snake);
        }
    }
    check_near_miss();
    if (snakes[0].alive) {
        unsigned rank = 1;
        for (int i = 1; i < SNAKES; ++i) rank += snakes[i].alive && snakes[i].mass > snakes[0].mass;
        if (rank < run_best_rank) run_best_rank = rank;
        if (snakes[0].mass > run_peak) run_peak = snakes[0].mass;
        if (rank == 1 && ticks - run_start > 60) achievement_unlock(ACH_SLITHER_TOP);
        if (snakes[0].mass >= 300) achievement_unlock(ACH_SLITHER_LONG);
    }
    PERF_SPLIT(6);
    for (int i = 0; i < SNAKES; ++i)
        if (snakes[i].alive) eat_food(&snakes[i]);
    PERF_SPLIT(7);
    for (unsigned i = 0; i < GULPS; ++i)
        if (gulps[i].age < GULP_FRAMES) ++gulps[i].age;
    ++ticks;
}

static void step(Input input)
{
    if (input.pressed & PSP_CTRL_START) {
        paused = !paused;
        return;
    }
    if (paused) return;
    if (in_workshop) {
        if (input.pressed & PSP_CTRL_LEFT) livery = (livery + SKIN_COUNT - 1) % SKIN_COUNT;
        if (input.pressed & PSP_CTRL_RIGHT) livery = (livery + 1) % SKIN_COUNT;
        /* L / R (or up / down) jump between collections. */
        if (input.pressed & (PSP_CTRL_UP | PSP_CTRL_LTRIGGER))
            livery = collections[(workshop_collection() + COLLECTION_COUNT - 1) % COLLECTION_COUNT];
        if (input.pressed & (PSP_CTRL_DOWN | PSP_CTRL_RTRIGGER))
            livery = collections[(workshop_collection() + 1) % COLLECTION_COUNT];
        if (input.pressed & PSP_CTRL_CROSS) {
            start(rng);
            audio_play(SFX_CONFIRM);
            in_workshop = false;
        }
        return;
    }
    Snake *player = &snakes[0];
    if (!player->alive) {
        /* The arena plays on behind the menu: respawn into it, or start over. */
        if (input.pressed & PSP_CTRL_SQUARE) {
            start(rng);
            return;
        }
        if (input.pressed & PSP_CTRL_CROSS) {
            spawn_snake(0);
            if (player->alive) {
                camera = player->body[0];
                zoom = preferred_zoom(player->mass);
                audio_play(SFX_CONFIRM);
            }
        }
    }
#ifdef STRESS_TESTS
    if (input.pressed & PSP_CTRL_SELECT) {
        stress = !stress;
        /* Leaving the stress test bursts every bot into sparks, the worst case
         * for drawing them, while the player plays on. */
        if (!stress) {
            for (int i = 1; i < SNAKES; ++i) burst(&snakes[i]);
#ifdef PERF_LOG
            burst_frames = 900;
#endif
        }
    }
    if (stress) stress_arena();
#endif
    if (player->alive) {
        if (input.x || input.y) commands[0].aim = atan2f(input.y, input.x);
        commands[0].boost = (input.held & (PSP_CTRL_CROSS | PSP_CTRL_RTRIGGER)) != 0;
    }
    bool was_boosting = player->alive && player->boosting;
    simulate();
    if (!was_boosting && player->alive && player->boosting) audio_play(SFX_BOOST);
    if (!player->alive) return;
    if (player->mass > best) best = player->mass;
    float lead = 20.0f / zoom;
    Point focus = {player->body[0].x + cosf(player->heading) * lead,
                   player->body[0].y + sinf(player->heading) * lead};
    camera = interpolate(camera, focus, 0.14f);
    /* Ease towards a zoom that changes in small steps, and settle on it
     * exactly: while the scale creeps every frame, the floor shimmers. */
    float target = roundf(preferred_zoom(player->mass) * 64) / 64;
    zoom += (target - zoom) * 0.04f;
    if (fabsf(target - zoom) < 0.001f) zoom = target;
}

static bool on_screen(int x, int y, int margin)
{
    return x >= -margin && x < WIDTH + margin && y >= -margin && y < HEIGHT + margin;
}

/* Where the world origin lands on screen. Snapped to whole pixels so the
 * floor and everything standing on it move together, without the one-pixel
 * wobble that rounding each against a smooth camera gives. */
static float view_x, view_y;

static void place_view(void)
{
    view_x = WIDTH / 2 - floorf(camera.x * zoom);
    view_y = HEIGHT / 2 - floorf(camera.y * zoom);
}

static int screen_x(float x) { return (int)floorf(x * zoom + view_x); }
static int screen_y(float y) { return (int)floorf(y * zoom + view_y); }

static Color tint(Color color, Color base, unsigned amount)
{
    unsigned r = ((color & 31) * amount + (base & 31) * (8 - amount)) / 8;
    unsigned g = (((color >> 5) & 63) * amount + ((base >> 5) & 63) * (8 - amount)) / 8;
    unsigned b = ((color >> 11) * amount + (base >> 11) * (8 - amount)) / 8;
    return (Color)(r | (g << 5) | (b << 11));
}

static unsigned coat_index(int id, unsigned index)
{
    const Skin *skin = snake_skin(id);
    return skin->hues[index / skin->width % skin->count];
}

enum { TILE_W = 44, TILE_H = 76, SEGMENT_SIZE = 64 };
static Color floor_tile[TILE_H][TILE_W];
/* The floor tile stretched to power-of-two sides, so the GPU can repeat it. */
enum { FLOOR_W = 64, FLOOR_H = 128 };
static Color floor_texture[FLOOR_H][FLOOR_W] __attribute__((aligned(16)));
static const void *floor_image;
static Color segment_texture[COLOR_COUNT][SEGMENT_SIZE][SEGMENT_SIZE];
static const void *segment_image[COLOR_COUNT];

static float hex_distance(float x, float y)
{
    return fmaxf(fabsf(x), fabsf(x) * 0.5f + fabsf(y) * 0.8660254f);
}

static void prepare_arena_art(void)
{
    static bool ready;
    if (ready) return;
    for (int y = 0; y < TILE_H; ++y) {
        for (int x = 0; x < TILE_W; ++x) {
            float ax = (float)(x < TILE_W / 2 ? x : TILE_W - x);
            float ay = (float)(y < TILE_H / 2 ? y : TILE_H - y);
            float bx = fabsf(x - TILE_W / 2.0f), by = fabsf(y - TILE_H / 2.0f);
            float a = hex_distance(ax, ay), b = hex_distance(bx, by);
            float d = fminf(a, b);
            int slope = (int)((a < b ? (y < TILE_H / 2 ? y : y - TILE_H) : y - TILE_H / 2) / 4);
            int grain = (x * 13 + y * 7 + x * y) % 17 == 0 ? 3 : 0;
            if (d >= 20) floor_tile[y][x] = RGB(8, 13, 21);
            else if (d > 18) floor_tile[y][x] = RGB(13, 21, 32);
            else if (d > 16) floor_tile[y][x] = RGB(35, 43, 53);
            else floor_tile[y][x] = RGB(42 - slope + grain, 50 - slope + grain, 61 - slope + grain);
        }
    }
    for (int y = 0; y < FLOOR_H; ++y)
        for (int x = 0; x < FLOOR_W; ++x)
            floor_texture[y][x] = floor_tile[y * TILE_H / FLOOR_H][x * TILE_W / FLOOR_W];
    floor_image = make_texture(floor_texture[0], FLOOR_W, FLOOR_H);
    for (unsigned hue = 0; hue < COLOR_COUNT; ++hue) {
        for (int y = 0; y < SEGMENT_SIZE; ++y) {
            for (int x = 0; x < SEGMENT_SIZE; ++x) {
                float u = (x + 0.5f) / (SEGMENT_SIZE / 2) - 1.0f;
                float v = (y + 0.5f) / (SEGMENT_SIZE / 2) - 1.0f;
                float depth = sqrtf(fmaxf(0, 1 - 0.50f * u * u - 0.86f * v * v));
                float light = 0.42f + 0.53f * depth - v * 0.09f;
                float sheen = fmaxf(0, depth - 0.72f) * fmaxf(0, 0.70f - v) * 12.0f;
                Color base = colors[hue];
                unsigned r = (unsigned)fminf(31, (base & 31) * light + sheen + 0.5f);
                unsigned g = (unsigned)fminf(63, ((base >> 5) & 63) * light + 2 * sheen + 0.5f);
                unsigned b = (unsigned)fminf(31, (base >> 11) * light + sheen + 0.5f);
                segment_texture[hue][y][x] = (Color)(r | g << 5 | b << 11);
            }
        }
        segment_image[hue] = make_disk_image(segment_texture[hue][0], SEGMENT_SIZE);
    }
    ready = true;
}

/* Floor texture coordinates of the top left corner of screen pixel (x, y),
 * with the pixel centres landing where the floor tile's pixels map to them. */
static float floor_u(float x) { return (x - 0.5f - view_x) / zoom * FLOOR_W / TILE_W; }
static float floor_v(float y) { return (y - 0.5f - view_y) / zoom * FLOOR_H / TILE_H; }

static void floor_rect(int x0, int y0, int x1, int y1)
{
    if (x0 >= x1) return;
    if (!floor_image) {
        rect(x0, y0, x1 - x0, y1 - y0, grid);
        return;
    }
    /* Shift by whole tiles so the coordinates stay small. */
    float u0 = floor_u(x0), v0 = floor_v(y0);
    float du = floorf(u0 / FLOOR_W) * FLOOR_W, dv = floorf(v0 / FLOOR_H) * FLOOR_H;
    texture_rect(x0, y0, x1, y1, floor_image, FLOOR_W, FLOOR_H,
                 u0 - du, v0 - dv, floor_u(x1) - du, floor_v(y1) - dv);
}

static void draw_arena(void)
{
    rect(0, 0, WIDTH, HEIGHT, ink);
    /* Find where the arena's rim crosses each row, and draw runs of rows that
     * share the same crossing as one rectangle: the whole floor away from the
     * rim, and few rows each near it. */
    int run = 0, run_left = 0, run_right = -1;
    for (int row = 0; row <= HEIGHT; ++row) {
        int left = 0, right = -1; /* right < left: the row is outside the arena */
        if (row < HEIGHT) {
            float y = (row - view_y) / zoom;
            if (fabsf(y) < arena_radius) {
                float edge = sqrtf(arena_radius * arena_radius - y * y);
                left = screen_x(-edge), right = screen_x(edge);
                /* The 2px rim marks only show when an end is on screen. */
                if (left <= -2 && right >= WIDTH + 2) left = -2, right = WIDTH + 2;
            }
        }
        if (row < HEIGHT && left == run_left && right == run_right) continue;
        if (run_left < run_right) {
            rect(run_left, run, run_right - run_left, row - run, RGB(211, 103, 158));
            floor_rect(run_left + 2, run, run_right - 2, row);
        }
        run = row, run_left = left, run_right = right;
    }
}

static void draw_sparks(void)
{
    PERF_SPLIT(1);
    GridQuery query = grid_query(&food_grid, camera.x, camera.y,
                                 (WIDTH / 2 + 12) / zoom, (HEIGHT / 2 + 12) / zoom);
    /* Judge crowding from the previous frame so every spark gets the same glow. */
    static unsigned visible;
    bool crowded = visible > 160;
    unsigned drawn = 0;
    /* All glows go first and all sparks after, so the GPU switches textures
     * twice rather than twice per spark. */
    static struct { int16_t x, y; uint8_t r, halo; Color color, glow, core; } shown[FOOD];
    /* Each spark colour's glow (calm or dropped) and white-hot core, worked out once. */
    enum { HUES = COLOR_COUNT };
    static Color glows[2][HUES], cores[2][HUES];
    static bool tinted;
    if (!tinted) {
        for (unsigned hue = 0; hue < HUES; ++hue) {
            glows[0][hue] = tint(colors[hue], ink, 4);
            glows[1][hue] = tint(colors[hue], ink, 7);
            cores[0][hue] = tint(colors[hue], RGB(255, 255, 255), 6);
            cores[1][hue] = tint(colors[hue], RGB(255, 255, 255), 3);
        }
        tinted = true;
    }
    for (int i; (i = grid_next(&query)) >= 0;) {
        const Spark *spark = &sparks[i];
        int x = screen_x(spark->pos.x), y = screen_y(spark->pos.y);
        if (!on_screen(x, y, 11)) continue;
        if (distance_sq(spark->pos, (Point){0, 0}) >= arena_radius * arena_radius) continue;
        int r = spark->value >= 7 ? 3 : 1 + (spark->value >= 4 || i % 7 == 0);
        unsigned hue = spark->hue;
        /* Crowded screens get tighter glows: halos are most of the fill cost. */
        int halo = crowded ? r * 2 + 1 : r * 2 + (spark->dropped ? 5 : 4);
        shown[drawn].x = (int16_t)x;
        shown[drawn].y = (int16_t)y;
        shown[drawn].r = (uint8_t)r;
        shown[drawn].halo = (uint8_t)halo;
        shown[drawn].color = colors[hue];
        shown[drawn].glow = glows[spark->dropped][hue];
        shown[drawn].core = cores[r > 1][hue];
        ++drawn;
    }
    for (unsigned i = 0; i < drawn; ++i)
        light_disk(shown[i].x, shown[i].y, shown[i].halo, shown[i].glow);
    for (unsigned i = 0; i < drawn; ++i) {
        int r = shown[i].r;
        disk(shown[i].x, shown[i].y, r, shown[i].color);
        disk(shown[i].x, shown[i].y, r - 1, shown[i].core);
    }
    visible = drawn;
    /* Eaten sparks slide into the mouth and shrink. */
    for (unsigned i = 0; i < GULPS; ++i) {
        const Gulp *gulp = &gulps[i];
        if (gulp->age >= GULP_FRAMES || !snakes[gulp->eater].alive ||
            gulp->life != snake_life[gulp->eater]) continue;
        float t = (gulp->age + 1) / (float)GULP_FRAMES;
        Point at = interpolate(gulp->from, snakes[gulp->eater].body[0], t);
        int x = screen_x(at.x), y = screen_y(at.y);
        int r = (int)(gulp->r * (1.2f - t) + 0.5f);
        if (r < 1 || !on_screen(x, y, 8)) continue;
        light_disk(x, y, r * 2 + 3, glows[1][gulp->hue]);
        disk(x, y, r, colors[gulp->hue]);
    }
}

static int part_radius(float size, unsigned index, unsigned length)
{
    return (int)(size * taper(index, length));
}

static void draw_eyes(int x, int y, float size, float dx, float dy)
{
    int eye_radius = (int)fmaxf(2, size * 0.43f);
    int pupil = (int)fmaxf(1, eye_radius * 0.64f);
    for (int side = -1; side <= 1; side += 2) {
        int ex = x + (int)roundf(size * (dx * 0.60f - dy * side * 0.39f));
        int ey = y + (int)roundf(size * (dy * 0.60f + dx * side * 0.39f));
        disk(ex, ey, eye_radius, RGB(252, 252, 255));
        disk(ex + (int)roundf(dx * eye_radius * 0.39f),
             ey + (int)roundf(dy * eye_radius * 0.39f), pupil, ink);
    }
}

static void draw_snake(int id)
{
    const Snake *snake = &snakes[id];
    if (!snake->alive) return;
    float world_size = snake_radius(snake);
    float margin = world_size + 10.0f / zoom;
    float range_x = (WIDTH / 2) / zoom + margin, range_y = (HEIGHT / 2) / zoom + margin;
    float left = camera.x - range_x, right = camera.x + range_x;
    float top = camera.y - range_y, bottom = camera.y + range_y;
    if (snake->bounds.high.x < left || snake->bounds.low.x > right ||
        snake->bounds.high.y < top || snake->bounds.low.y > bottom) return;
    float size = world_size * zoom;
    int head_x = screen_x(snake->body[0].x), head_y = screen_y(snake->body[0].y);
    Color edge = RGB(5, 9, 16);
    if (snake->boosting) {
        Color color = snake_color(id);
        int halo = (int)size + 8;
        if (on_screen(head_x, head_y, halo))
            light_disk(head_x, head_y, halo, tint(color, ink, 4));
        /* Reuse the outline pass so long bodies don't accumulate overlapping glow draws. */
        edge = tint(color, ink, 4);
    }
    /* Neighbouring segments overlap almost completely on thick snakes, so draw
     * only as many as keep the spacing within half a radius. */
    unsigned stride = (unsigned)(size * 0.5f / (gap * zoom * snake->body_step));
    stride = stride < 1 ? 1 : stride > 3 ? 3 : stride;
    /* Place the drawn segments once: every stride-th one and the tail tip. */
    static struct { int16_t x, y, r; uint8_t coat; } parts[BODY_SAMPLES];
    unsigned last = snake->length - 1, count = 0;
    for (unsigned i = 0;; i += stride) {
        if (i > last) i = last;
        Point p = snake->body[i];
        if (p.x >= left && p.x <= right && p.y >= top && p.y <= bottom) {
            unsigned offset = body_offset(snake, i);
            parts[count].x = (int16_t)screen_x(p.x);
            parts[count].y = (int16_t)screen_y(p.y);
            parts[count].r = (int16_t)part_radius(size, offset, snake->tail + 1);
            parts[count].coat = (uint8_t)coat_index(id, offset);
            ++count;
        }
        if (i == last) break;
    }
    if (snake->boosting && last >= 3) {
        /* a short glowing wake streaming off the tail, shrinking as it goes */
        Point tail = snake->body[last], before = snake->body[last - 3];
        float dx = tail.x - before.x, dy = tail.y - before.y, length = sqrtf(dx * dx + dy * dy);
        if (length > 0.01f) {
            dx /= length;
            dy /= length;
            Color glow = tint(snake_color(id), ink, 3);
            float step = world_size * 0.9f;
            unsigned flicker = (ticks + (unsigned)id) % 2;
            for (int k = 1; k <= 4; ++k) {
                int x = screen_x(tail.x + dx * step * (k + 0.4f * flicker));
                int y = screen_y(tail.y + dy * step * (k + 0.4f * flicker));
                int r = (int)(size * (1.0f - 0.2f * k)) + 2;
                if (on_screen(x, y, r)) light_disk(x, y, r, glow);
            }
        }
    }
    for (unsigned i = 0; i < count; ++i) {
        int x = parts[i].x, y = parts[i].y, r = parts[i].r;
        if (on_screen(x, y, r + 2)) disk(x, y + 1, r + 1, edge);
    }
    for (int i = (int)count - 1; i >= 0; --i) {
        int x = parts[i].x, y = parts[i].y, r = parts[i].r;
        if (!on_screen(x, y, r)) continue;
        unsigned hue = parts[i].coat;
        if (segment_image[hue]) disk_image(x, y, r, segment_image[hue], SEGMENT_SIZE);
        else disk(x, y, r, colors[hue]);
    }
    if (on_screen(head_x, head_y, (int)(size * 1.2f) + 3))
        draw_eyes(head_x, head_y, size, cosf(snake->heading), sinf(snake->heading));
}

static void workshop_arrow(int x, int y, int direction)
{
    disk(x, y, 11, UI_FOCUS);
    for (int i = -4; i <= 4; ++i)
        rect(x + direction * (3 - (i < 0 ? -i : i)) - 1, y + i, 2, 1, UI_TEXT);
}

static unsigned skin_coat(const Skin *skin, unsigned index)
{
    return skin->hues[index / skin->width % skin->count];
}

static void draw_workshop(void)
{
    static unsigned frame;
    ++frame;
    unsigned group = workshop_collection();
    unsigned first = collections[group], end = collections[group + 1];
    const Skin *skin = &skins[livery];
    rect(0, 0, WIDTH, HEIGHT, UI_BG);
    label(16, 8, 2, UI_TEXT, "Slither skins");
    char index[24];
    snprintf(index, sizeof(index), "%u of %u", livery - first + 1, end - first);
    label(464 - label_width(1, index), 13, 1, UI_MUTED, index);
    ui_tabs(34, 76, collection_names, COLLECTION_COUNT, group);

    /* A live preview: the snake slithers in place across the panel. */
    ui_panel(16, 64, 448, 110);
    ui_center(WIDTH / 2, 72, 2, UI_TEXT, skin->name);
    enum { SEGMENTS = 46 };
    float phase = frame * 0.085f;
    int xs[SEGMENTS], ys[SEGMENTS];
    for (int i = 0; i < SEGMENTS; ++i) {
        xs[i] = 372 - i * 6;
        ys[i] = 134 + (int)roundf(15 * sinf(i * 0.19f - phase) * fminf(1, 0.35f + i * 0.05f));
    }
    for (int i = SEGMENTS - 1; i >= 0; --i)
        disk(xs[i], ys[i] + 2, 11 - i / 18 + 1, ink);
    for (int i = SEGMENTS - 1; i >= 0; --i)
        disk_texture(xs[i], ys[i], 11 - i / 18, segment_texture[skin_coat(skin, (unsigned)i)][0], SEGMENT_SIZE);
    float dx = (float)(xs[0] - xs[2]), dy = (float)(ys[0] - ys[2]);
    float length = sqrtf(dx * dx + dy * dy);
    draw_eyes(xs[0], ys[0], 12, dx / length, dy / length);
    workshop_arrow(36, 134, -1);
    workshop_arrow(444, 134, 1);

    /* Every skin in the collection, as swatches; the strip scrolls with the cursor. */
    enum { VISIBLE = 10, PITCH = 38 };
    unsigned count = end - first, start = 0, shown = count < VISIBLE ? count : VISIBLE;
    unsigned cursor = livery - first;
    if (count > VISIBLE) {
        start = cursor > VISIBLE / 2 ? cursor - VISIBLE / 2 : 0;
        if (start + VISIBLE > count) start = count - VISIBLE;
    }
    int x0 = WIDTH / 2 - (int)(shown * PITCH) / 2;
    for (unsigned n = 0; n < shown; ++n) {
        unsigned id = first + start + n;
        const Skin *chip = &skins[id];
        int x = x0 + (int)n * PITCH, y = 184;
        bool active = id == livery;
        if (active) {
            rect(x - 2, y - 2, 37, 37, RGB(178, 219, 249));
        }
        rect(x, y, 33, 33, active ? UI_FOCUS : UI_CARD);
        for (int k = 2; k >= 0; --k)
            disk_texture(x + 9 + k * 8, y + 24 - k * 7, 7,
                         segment_texture[skin_coat(chip, (unsigned)k * chip->width)][0], SEGMENT_SIZE);
    }
    if (start) workshop_arrow(x0 - 18, 200, -1);
    if (start + shown < count) workshop_arrow(x0 + (int)shown * PITCH + 14, 200, 1);

    control_guide(246, (const ControlHint[]){
        {BUTTON_DPAD_HORIZONTAL, "Skin"}, {BUTTON_R, "Collection"}, {BUTTON_CONFIRM, "Play"},
        {BUTTON_BACK, UI_RETURN_TO_TITLE}
    }, 4);
}

static void draw_ranking(void)
{
    enum { LEADERS = 5 };
    int leaders[LEADERS] = {-1, -1, -1, -1, -1};
    unsigned rank = 1, alive = 0;
    for (int id = 0; id < SNAKES; ++id) {
        if (!snakes[id].alive) continue;
        ++alive;
        if (snakes[id].mass > snakes[0].mass) ++rank;
        for (int row = 0; row < LEADERS; ++row) {
            if (leaders[row] >= 0 && snakes[id].mass <= snakes[leaders[row]].mass) continue;
            for (int j = LEADERS - 1; j > row; --j) leaders[j] = leaders[j - 1];
            leaders[row] = id;
            break;
        }
    }
    RankEntry rows[LEADERS];
    unsigned count = 0;
    for (; count < LEADERS && leaders[count] >= 0; ++count) {
        int id = leaders[count];
        rows[count] = (RankEntry){rivals[id].name, snakes[id].mass, snake_color(id), id == 0};
    }
    rank_board(WIDTH - RANK_BOARD_W - 8, 8, "Arena rank", rows, count,
               snakes[0].alive ? rank : 0, snakes[0].mass, snake_color(0));

    char text[40];
    hud_panel(8, 8, 150, snakes[0].alive ? 36 : 22);
    snprintf(text, sizeof(text), "Length %u   Best %u", snakes[0].mass, best);
    label(16, 14, 1, cream, text);
    if (snakes[0].alive) {
        snprintf(text, sizeof(text), "Rank %u of %u", rank, alive);
        label(16, 28, 1, amber, text);
    }
    if (snakes[0].alive && !paused && !in_workshop) feed_draw(8, 50);
}

static void draw_scene(void)
{
    prepare_arena_art();
    place_view();
    if (in_workshop) {
        draw_workshop();
        return;
    }
    /* The arena is hundreds of overlapping disks: the GPU draws the frame. */
    gpu_begin();
    PERF_SPLIT(0);
    draw_arena();
    draw_sparks();
    PERF_SPLIT(2);
    for (int i = SNAKES - 1; i >= 0; --i) draw_snake(i);
    PERF_SPLIT(3);
    for (int i = 1; i < SNAKES; ++i) {
        if (!snakes[i].alive) continue;
        int x = screen_x(snakes[i].body[0].x), y = screen_y(snakes[i].body[0].y);
        if (on_screen(x, y, 0))
            ui_center(x, y + (int)(snake_radius(&snakes[i]) * zoom) + 4, 1, cream, rivals[i].name);
    }
    draw_ranking();

    disk(441, 233, 27, grid);
    disk(441, 233, 25, ink);
    for (int i = SNAKES - 1; i >= 0; --i) {
        if (!snakes[i].alive) continue;
        Point p = snakes[i].body[0];
        disk(441 + (int)(p.x * 24 / arena_radius), 233 + (int)(p.y * 24 / arena_radius),
             i ? 1 : 2, snake_color(i));
    }

    if ((GUIDE_STAYS || ticks < 225) && snakes[0].alive && !paused) {
        gameplay_guide(247, (const ControlHint[]){
            {BUTTON_DIRECTION, "Steer"}, {BUTTON_CONFIRM, "Boost"}, {BUTTON_START, "Pause"}
        }, 3);
    }
}

static bool run_ended(void) { return !in_workshop && !snakes[0].alive; }
static bool setup_menu_open(void) { return in_workshop; }

static void draw(MenuAction focus)
{
    draw_scene();
    if (paused || run_ended()) {
        char detail[96];
        unsigned seconds = (run_end - run_start) / 60;
        if (paused) detail[0] = 0;
        else snprintf(detail, sizeof(detail), "Longest %u   Best ever %u\nTime %u:%02u   Kills %u   Top rank %u",
                      run_peak, best, seconds / 60, seconds % 60, run_kills, run_best_rank);
        ui_game_menu("Slither", paused ? "Paused" : "Run ended", paused ? NULL : detail, paused, false, focus);
    }
}

static bool pause_menu_open(void) { return paused; }

#ifdef PERF_LOG
const char *coil_perf_phase(void)
{
    if (in_workshop || paused || run_ended()) return NULL;
    if (stress) return "stress";
    if (burst_frames) {
        --burst_frames;
        return "burst";
    }
    return "play";
}
#endif

/* ---- Save states ----
 * The whole arena: every snake, the food and its grid, the player's run.
 * Left out: the session's best length (kept from this session instead),
 * textures, the camera offsets and the kill feed (all rebuilt). */
static const SaveRegion save_regions[] = {
    SAVE_REGION(snakes), SAVE_REGION(commands), SAVE_REGION(humans), SAVE_REGION(feasts),
    SAVE_REGION(rivals), SAVE_REGION(snake_life), SAVE_REGION(sparks), SAVE_REGION(food_grid),
    SAVE_REGION(food_links), SAVE_REGION(eaten_food), SAVE_REGION(gulps), SAVE_REGION(gulp_next),
    SAVE_REGION(rng), SAVE_REGION(ticks), SAVE_REGION(last_spark_sound), SAVE_REGION(last_burst_sound),
    SAVE_REGION(run_start), SAVE_REGION(run_end), SAVE_REGION(run_kills), SAVE_REGION(run_best_rank),
    SAVE_REGION(run_peak), SAVE_REGION(near_miss_wait), SAVE_REGION(paused), SAVE_REGION(in_workshop),
    SAVE_REGION(difficulty), SAVE_REGION(livery), SAVE_REGION(camera), SAVE_REGION(zoom),
    SAVE_REGION(arena_radius), SAVE_REGION(food_count), SAVE_REGION(crash_killer),
};

static void save_after_load(void)
{
    food_grid.links = food_links; /* a pointer: fixed up, never trusted from the file */
    feed_reset();
    audio_music(MUSIC_SLITHER);
    if (run_peak > best) best = run_peak;
}

static void save_describe(char *name, char *detail)
{
    unsigned seconds = (ticks - run_start) / 60;
    snprintf(name, 24, "Slither");
    snprintf(detail, 40, "Length %u  %s  %u:%02u", snakes[0].mass,
             difficulty == DIFFICULTY_EASY ? "Easy" : difficulty == DIFFICULTY_HARD ? "Hard" : "Normal",
             seconds / 60, seconds % 60);
}

static const SaveHooks save_hooks = {
    .version = 1, .regions = save_regions, .count = sizeof(save_regions) / sizeof(save_regions[0]),
    .after_load = save_after_load, .describe = save_describe,
};

const Game coil_game = {"slither", "Snake arena", open_workshop, step, draw,
                        pause_menu_open, run_ended, setup_menu_open, &save_hooks};
