#include "arcade.h"
#include "arena_grid.h"
#include <math.h>
#include <pspctrl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum { SNAKES = 11, SEGMENTS = 200, TRAIL = 256, FOOD = 3600, MIN_LENGTH = 12 };
static const float pi = 3.14159265f;
static const float gap = 5.0f;
static const unsigned sector_mass[] = {0, 70, 180};
static const unsigned sector_food[] = {1800, 2580, FOOD};
static const float sector_radius[] = {1900, 2360, 2900};

typedef struct { float x, y; } Point;
typedef struct {
    Point body[SEGMENTS];
    Point trail[TRAIL];
    Point low, high;
    float heading, aim, speed, trail_offset;
    unsigned newest, length, mass, age, boost_ticks;
    bool alive, boosting;
} Snake;
typedef struct {
    Point pos;
    unsigned value;
    bool dropped;
} Spark;

static Snake snakes[SNAKES];
static Spark sparks[FOOD];
static ArenaGrid food_grid;
static GridLink food_links[FOOD];
static uint16_t eaten_food[FOOD];
static uint32_t rng;
static unsigned ticks, best;
static bool paused, in_workshop;
static Difficulty difficulty = DIFFICULTY_NORMAL;
static unsigned livery;
static Point camera;
static float zoom, arena_radius;
static unsigned sector, food_count;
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
static const char *const collection_names[] = {"SOLIDS", "FLAG COLORS", "BANDS", "GRADIENTS", "ARCADE"};
enum { COLLECTION_COUNT = sizeof(collection_names) / sizeof(collection_names[0]) };

static unsigned workshop_collection(void)
{
    unsigned group = 0;
    while (livery >= collections[group + 1]) ++group;
    return group;
}

static const Skin *snake_skin(int id)
{
    static const uint8_t bot_skins[SNAKES] = {0, 44, 46, 32, 10, 13, 53, 36, 31, 42, 58};
    return &skins[id ? bot_skins[id] : livery];
}
static const char *const names[SNAKES] = {
    "YOU", "FIZZ", "LUMA", "BRAMBLE", "TANGO", "MISO",
    "WISP", "PIP", "FLINT", "DUNE", "NOVA"
};

static Color snake_color(int id)
{
    return colors[snake_skin(id)->hues[0]];
}

static unsigned length_from_mass(unsigned mass)
{
    unsigned length = MIN_LENGTH + mass / 4;
    return length > SEGMENTS ? SEGMENTS : length;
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
    float tip = fminf((length - 1 - index) / 5.0f, 1.0f);
    return 0.78f + 0.22f * tip;
}

static void spawn_food(Spark *spark)
{
    float roll = random_unit();
    *spark = (Spark){.pos = random_position(15), .value = roll < 0.05f ? 7u : roll < 0.25f ? 4u : 2u};
}

static void expand_arena(unsigned mass)
{
    if (sector + 1 >= sizeof(sector_mass) / sizeof(sector_mass[0])
        || mass < sector_mass[sector + 1]) return;
    float inner = sector_radius[sector];
    ++sector;
    float outer = sector_radius[sector] - 15;
    for (; food_count < sector_food[sector]; ++food_count) {
        spawn_food(&sparks[food_count]);
        float angle = random_unit() * 2 * pi;
        float r = sqrtf(inner * inner + random_unit() * (outer * outer - inner * inner));
        sparks[food_count].pos = (Point){cosf(angle) * r, sinf(angle) * r};
        grid_place(&food_grid, food_count, sparks[food_count].pos.x, sparks[food_count].pos.y);
    }
}

static float preferred_zoom(unsigned mass)
{
    return fmaxf(0.60f, 1.34f / (1.0f + 0.060f * sqrtf(mass > 12 ? mass - 12 : 0)));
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
        if (high.x + clearance < other->low.x || low.x - clearance > other->high.x ||
            high.y + clearance < other->low.y || low.y - clearance > other->high.y) continue;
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

static void update_bounds(Snake *snake)
{
    snake->low = snake->high = snake->body[0];
    for (unsigned i = 1; i < snake->length; ++i) {
        Point p = snake->body[i];
        if (p.x < snake->low.x) snake->low.x = p.x;
        if (p.y < snake->low.y) snake->low.y = p.y;
        if (p.x > snake->high.x) snake->high.x = p.x;
        if (p.y > snake->high.y) snake->high.y = p.y;
    }
}

static bool body_near(const Snake *snake, Point p, float reach)
{
    return p.x >= snake->low.x - reach && p.x <= snake->high.x + reach
        && p.y >= snake->low.y - reach && p.y <= snake->high.y + reach;
}

static void spawn_snake(int id)
{
    Snake *snake = &snakes[id];
    Point head = {0, 0};
    float heading = 0;
    unsigned mass = id ? 12 + (unsigned)(random_unit() * 66) : 12;
    unsigned length = length_from_mass(mass);
    float dx = gap, dy = 0;
    if (id) {
        float wall = arena_radius - 30;
        for (int attempt = 0;; ++attempt) {
            if (attempt == 50) return;
            head = random_position(175);
            heading = random_unit() * 2 * pi - pi;
            dx = cosf(heading) * gap;
            dy = sinf(heading) * gap;
            Point tail = {head.x - (length - 1) * dx, head.y - (length - 1) * dy};
            if (distance_sq(tail, (Point){0, 0}) < wall * wall && spawn_clear(head, tail, id))
                break;
        }
    }
    memset(snake, 0, sizeof(*snake));
    snake->alive = true;
    snake->aim = snake->heading = heading;
    snake->speed = 1.8f;
    snake->mass = mass;
    snake->length = length;
    for (unsigned i = 0; i <= SEGMENTS; ++i) {
        Point point = {head.x - i * dx, head.y - i * dy};
        snake->trail[(TRAIL - i) % TRAIL] = point;
        if (i < snake->length) snake->body[i] = point;
    }
    update_bounds(snake);
}

static void start(uint32_t seed)
{
    rng = seed ? seed : 1;
    ticks = 0;
    camera = (Point){0, 0};
    zoom = preferred_zoom(12);
    sector = 0;
    arena_radius = sector_radius[0];
    food_count = sector_food[0];
    paused = false;
    memset(snakes, 0, sizeof(snakes));
    for (int i = 0; i < SNAKES; ++i) spawn_snake(i);
    for (unsigned i = 0; i < food_count; ++i) spawn_food(&sparks[i]);
    for (unsigned i = 0; i < 24; ++i) {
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

static void drop_food(Point point, unsigned value)
{
    unsigned slot = rng % food_count;
    for (unsigned i = 0; i < food_count; ++i) {
        unsigned candidate = (slot + i) % food_count;
        if (!sparks[candidate].dropped) {
            slot = candidate;
            break;
        }
    }
    sparks[slot] = (Spark){.pos = point, .value = value, .dropped = true};
    grid_place(&food_grid, slot, point.x, point.y);
    random_unit();
}

static bool near_enemy(Point p, int id, float margin)
{
    for (int i = 0; i < SNAKES; ++i) {
        if (i == id || !snakes[i].alive) continue;
        float r = snake_radius(&snakes[i]) + margin;
        if (!body_near(&snakes[i], p, r)) continue;
        for (unsigned j = 0; j < snakes[i].length; j += 2)
            if (distance_sq(p, snakes[i].body[j]) < r * r)
                return true;
    }
    return false;
}

static Point intercept_target(int id, Point target)
{
    const Snake *bot = &snakes[id];
    float closest = 150.0f * 150.0f;
    for (int i = 0; i < SNAKES; ++i) {
        const Snake *rival = &snakes[i];
        if (i == id || !rival->alive) continue;
        float dx = cosf(rival->heading), dy = sinf(rival->heading);
        Point head = rival->body[0];
        float ahead = (bot->body[0].x - head.x) * dx + (bot->body[0].y - head.y) * dy;
        if (ahead < 22 || ahead > 116) continue;
        Point cut = {head.x + dx * (ahead + 22), head.y + dy * (ahead + 22)};
        float dist = distance_sq(bot->body[0], cut);
        float limit = arena_radius - 65;
        if (dist >= closest || distance_sq(cut, (Point){0, 0}) > limit * limit) continue;
        closest = dist;
        target = cut;
    }
    return target;
}

static float bot_heading(int id)
{
    Snake *snake = &snakes[id];
    Point head = snake->body[0], target = {0, 0};
    float closest = 240 * 240;
    GridQuery query = grid_query(&food_grid, head.x, head.y, 340, 340);
    for (int i; (i = grid_next(&query)) >= 0;) {
        Point pos = sparks[i].pos;
        float d = distance_sq(head, pos) * (sparks[i].value >= 4 ? 0.5f : 1.0f);
        if (d < closest && distance_sq(pos, (Point){0, 0}) >= arena_radius * arena_radius) continue;
        if (d < closest) {
            closest = d;
            target = sparks[i].pos;
        }
    }
    bool hard = difficulty == DIFFICULTY_HARD;
    if (difficulty != DIFFICULTY_EASY && (hard || id % 3 == 0) && snake->mass >= 8)
        target = intercept_target(id, target);
    float desired = atan2f(target.y - head.y, target.x - head.x);
    const float offsets[] = {0, 0.55f, -0.55f, 1.10f, -1.10f, 1.65f, -1.65f};
    float score = -10000.0f, heading = desired;
    for (unsigned i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
        float direction = snake->heading + offsets[i];
        float lookahead = hard ? 54 : 42;
        Point tip = {head.x + cosf(direction) * lookahead, head.y + sinf(direction) * lookahead};
        float turn_cost = fabsf(turn_delta(desired, direction));
        if (distance_sq(tip, (Point){0, 0}) > (arena_radius - 24) * (arena_radius - 24))
            turn_cost += 5;
        if (near_enemy(tip, id, hard ? 21 : 14)) turn_cost += hard ? 6 : 4;
        if (-turn_cost > score) {
            score = -turn_cost;
            heading = direction;
        }
    }
    return heading;
}

/* Sample the actual path at fixed distances behind the head. */
static void update_body(Snake *snake)
{
    float t = 1.0f - snake->trail_offset / gap;
    for (unsigned i = 1; i < snake->length; ++i) {
        unsigned index = (snake->newest + TRAIL - i) % TRAIL;
        snake->body[i] = interpolate(snake->trail[(index + 1) % TRAIL], snake->trail[index], t);
    }
    update_bounds(snake);
}

static void move_snake(Snake *snake, bool boost)
{
    snake->boosting = boost && snake->mass >= 4;
    float radius = snake_radius(snake);
    float desired_speed = (snake->boosting ? 4.15f : 1.92f) - (radius - 7.0f) * 0.017f;
    snake->speed += (desired_speed - snake->speed) * (snake->boosting ? 0.26f : 0.18f);
    float turn = turn_delta(snake->aim, snake->heading);
    float max_turn = (snake->boosting ? 0.105f : 0.136f) * (10.0f / radius);
    snake->heading = turn_delta(snake->heading + fmaxf(-max_turn, fminf(max_turn, turn * 0.32f)), 0);
    Point old = snake->body[0];
    Point head = {old.x + snake->speed * cosf(snake->heading),
                  old.y + snake->speed * sinf(snake->heading)};
    float travel = snake->trail_offset + snake->speed;
    if (travel >= gap) {
        snake->newest = (snake->newest + 1) % TRAIL;
        snake->trail[snake->newest] = interpolate(old, head, (gap - snake->trail_offset) / snake->speed);
        travel -= gap;
    }
    snake->trail_offset = travel;
    snake->body[0] = head;
    update_body(snake);

    if (snake->boosting && ++snake->boost_ticks == 15) {
        snake->boost_ticks = 0;
        drop_food(snake->body[snake->length - 1], 1);
        snake->mass -= 4;
        snake->length = length_from_mass(snake->mass);
    }
    ++snake->age;
}

static bool crashed(int id)
{
    const Snake *snake = &snakes[id];
    Point head = snake->body[0];
    float size = snake_radius(snake);
    float wall = arena_radius - size;
    if (distance_sq(head, (Point){0, 0}) >= wall * wall) return true;

    for (int i = 0; i < SNAKES; ++i) {
        const Snake *other = &snakes[i];
        if (i == id || !other->alive) continue;
        float other_radius = snake_radius(other);
        unsigned full_width = other->length - 6;
        float reach = size + other_radius - 1;
        if (!body_near(other, head, reach)) continue;
        for (unsigned j = 0; j < full_width; ++j)
            if (distance_sq(head, other->body[j]) < reach * reach)
                return true;
        for (unsigned j = full_width; j < other->length; ++j) {
            reach = size + other_radius * taper(j, other->length) - 1;
            if (distance_sq(head, other->body[j]) < reach * reach)
                return true;
        }
    }
    return false;
}

static void eat_food(Snake *snake)
{
    float reach = snake_radius(snake) + 4;
    unsigned old_length = snake->length;
    Point head = snake->body[0];
    GridQuery query = grid_query(&food_grid, head.x, head.y, reach, reach);
    unsigned eaten = 0;
    for (int i; (i = grid_next(&query)) >= 0;) {
        Spark *spark = &sparks[i];
        if (distance_sq(snake->body[0], spark->pos) >= reach * reach) continue;
        if (distance_sq(spark->pos, (Point){0, 0}) >= arena_radius * arena_radius) continue;
        unsigned max_mass = (SEGMENTS - MIN_LENGTH) * 4;
        snake->mass = snake->mass + spark->value > max_mass ? max_mass : snake->mass + spark->value;
        eaten_food[eaten++] = (uint16_t)i;
    }
    for (unsigned j = 0; j < eaten; ++j) {
        unsigned i = eaten_food[j];
        spawn_food(&sparks[i]);
        grid_place(&food_grid, i, sparks[i].pos.x, sparks[i].pos.y);
    }
    snake->length = length_from_mass(snake->mass);
    if (snake->length != old_length) update_body(snake);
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
        if (input.pressed & PSP_CTRL_UP)
            livery = collections[(workshop_collection() + COLLECTION_COUNT - 1) % COLLECTION_COUNT];
        if (input.pressed & PSP_CTRL_DOWN)
            livery = collections[(workshop_collection() + 1) % COLLECTION_COUNT];
        if (input.pressed & PSP_CTRL_CROSS) {
            start(rng);
            in_workshop = false;
        }
        return;
    }
    Snake *player = &snakes[0];
    if (!player->alive) {
        if (input.pressed & PSP_CTRL_CROSS) start(rng);
        return;
    }
    if (input.x || input.y) player->aim = atan2f(input.y, input.x);
    move_snake(player, input.held & (PSP_CTRL_CROSS | PSP_CTRL_RTRIGGER));
    unsigned think_interval = difficulty == DIFFICULTY_EASY ? 6 : 3;
    unsigned boost_window = difficulty == DIFFICULTY_HARD ? 42 : 29;
    for (int i = 1; i < SNAKES; ++i) {
        Snake *bot = &snakes[i];
        if (!bot->alive) {
            spawn_snake(i);
            continue;
        }
        if ((ticks + (unsigned)i) % think_interval == 0) bot->aim = bot_heading(i);
        bool boost = difficulty != DIFFICULTY_EASY
                     && (bot->age + (unsigned)i * 19) % 220 < boost_window
                     && fabsf(turn_delta(bot->aim, bot->heading)) < 0.34f;
        move_snake(bot, boost);
    }

    bool hit[SNAKES] = {false};
    for (int i = 0; i < SNAKES; ++i)
        if (snakes[i].alive) hit[i] = crashed(i);

    for (int i = 0; i < SNAKES; ++i) {
        Snake *snake = &snakes[i];
        if (hit[i]) {
            snake->alive = false;
            for (unsigned j = 0; j < snake->length; j += 2)
                if (distance_sq(snake->body[j], (Point){0, 0}) < arena_radius * arena_radius)
                    drop_food(snake->body[j], 7);
        }
    }
    for (int i = 0; i < SNAKES; ++i)
        if (snakes[i].alive) eat_food(&snakes[i]);
    if (player->mass > best) best = player->mass;
    if (player->alive) expand_arena(player->mass);
    arena_radius += (sector_radius[sector] - arena_radius) * 0.025f;
    float lead = 20.0f / zoom;
    Point focus = {player->body[0].x + cosf(player->heading) * lead,
                   player->body[0].y + sinf(player->heading) * lead};
    camera = interpolate(camera, focus, 0.14f);
    zoom += (preferred_zoom(player->mass) - zoom) * 0.04f;
    ++ticks;
}

static bool on_screen(int x, int y, int margin)
{
    return x >= -margin && x < WIDTH + margin && y >= -margin && y < HEIGHT + margin;
}

static int screen_x(float x) { return (int)((x - camera.x) * zoom + WIDTH / 2); }
static int screen_y(float y) { return (int)((y - camera.y) * zoom + HEIGHT / 2); }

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

enum { TILE_W = 44, TILE_H = 76, SEGMENT_SIZE = 32 };
static Color floor_tile[TILE_H][TILE_W];
static Color segment_texture[COLOR_COUNT][SEGMENT_SIZE][SEGMENT_SIZE];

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
    }
    ready = true;
}

static void draw_arena(void)
{
    unsigned step = (unsigned)(65536.0f / zoom);
    int texture_x = (int)(camera.x * 65536.0f) - (int)(WIDTH / 2 * step);
    /* Every screen row maps to one floor tile row with the same horizontal
     * phase, so a full-width row is identical to any earlier full-width row
     * with the same tile_y: draw each once per frame, then copy it. */
    int16_t drawn_row[TILE_H];
    memset(drawn_row, -1, sizeof(drawn_row));
    for (int row = 0; row < HEIGHT; ++row) {
        float y = camera.y + (row - HEIGHT / 2) / zoom;
        if (fabsf(y) >= arena_radius) {
            rect(0, row, WIDTH, 1, ink);
            continue;
        }
        float edge = sqrtf(arena_radius * arena_radius - y * y);
        int left = screen_x(-edge), right = screen_x(edge);
        int tile_y = (int)floorf(y) % TILE_H;
        if (tile_y < 0) tile_y += TILE_H;
        /* The 2px edge marks land off screen only when left <= -2 and right >= WIDTH + 2. */
        if (left <= -2 && right >= WIDTH + 2) {
            if (drawn_row[tile_y] >= 0) {
                copy_row(drawn_row[tile_y], row, 0, WIDTH);
            } else {
                tile_span(0, WIDTH, row, floor_tile[tile_y], TILE_W, texture_x, step);
                drawn_row[tile_y] = (int16_t)row;
            }
            continue;
        }
        if (left > 0) rect(0, row, left, 1, ink);
        if (right < WIDTH) {
            int start = right > 0 ? right : 0;
            rect(start, row, WIDTH - start, 1, ink);
        }
        tile_span(left, right, row, floor_tile[tile_y], TILE_W, texture_x, step);
        rect(left, row, 2, 1, RGB(211, 103, 158));
        rect(right - 2, row, 2, 1, RGB(211, 103, 158));
    }

    GridQuery query = grid_query(&food_grid, camera.x, camera.y,
                                 (WIDTH / 2 + 12) / zoom, (HEIGHT / 2 + 12) / zoom);
    /* Judge crowding from the previous frame so every spark gets the same glow. */
    static unsigned visible;
    bool crowded = visible > 160;
    unsigned drawn = 0;
    for (int i; (i = grid_next(&query)) >= 0;) {
        const Spark *spark = &sparks[i];
        int x = screen_x(spark->pos.x), y = screen_y(spark->pos.y);
        if (!on_screen(x, y, 11)) continue;
        if (distance_sq(spark->pos, (Point){0, 0}) >= arena_radius * arena_radius) continue;
        int r = spark->value >= 7 ? 3 : 1 + (spark->value >= 4 || i % 7 == 0);
        Color color = colors[(unsigned)i % (MAGENTA + 1)];
        int halo = r * 2 + (spark->dropped ? 5 : 4);
        /* Crowded screens get tighter glows: halos are most of the fill cost. */
        ++drawn;
        if (crowded) halo = r * 2 + 1;
        light_disk(x, y, halo, tint(color, ink, spark->dropped ? 7 : 4));
        disk(x, y, r, color);
        disk(x, y, r - 1, tint(color, RGB(255, 255, 255), r > 1 ? 3 : 6));
    }
    visible = drawn;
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
    float size = snake_radius(snake) * zoom;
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
    unsigned stride = (unsigned)(size * 0.5f / (gap * zoom));
    stride = stride < 1 ? 1 : stride > 3 ? 3 : stride;
    unsigned last = snake->length - 1;
    for (unsigned i = 0; i < snake->length; ++i) {
        if (i % stride && i != last) continue;
        int x = screen_x(snake->body[i].x), y = screen_y(snake->body[i].y);
        int r = part_radius(size, i, snake->length);
        if (on_screen(x, y, r + 2))
            disk(x, y + 1, r + 1, edge);
    }
    for (int i = (int)last; i >= 0; --i) {
        if ((unsigned)i % stride && (unsigned)i != last) continue;
        int x = screen_x(snake->body[i].x), y = screen_y(snake->body[i].y);
        int r = part_radius(size, (unsigned)i, snake->length);
        if (!on_screen(x, y, r)) continue;
        unsigned coat = coat_index(id, (unsigned)i);
        disk_texture(x, y, r, segment_texture[coat][0], SEGMENT_SIZE);
    }
    draw_eyes(head_x, head_y, size, cosf(snake->heading), sinf(snake->heading));
}

static void workshop_arrow(int x, int y, int direction)
{
    disk(x, y, 13, UI_CARD);
    for (int i = -4; i <= 4; ++i)
        rect(x + direction * (3 - (i < 0 ? -i : i)) - 1, y + i, 2, 1, UI_TEXT);
}

static void draw_workshop(void)
{
    unsigned group = workshop_collection();
    unsigned first = collections[group], end = collections[group + 1];
    rect(0, 0, WIDTH, HEIGHT, UI_BG);

    const char *title = skins[livery].name;
    ui_center(WIDTH / 2, 19, 1, UI_MUTED, "slither / Skins");
    ui_center(WIDTH / 2, 43, 2, UI_TEXT, title);

    for (int i = 47; i >= 0; --i) {
        int x = 369 - (i * 11) / 2;
        int y = 123 + (int)(20 * sinf(i * 0.103f));
        int r = 10 + (47 - i) / 16;
        disk(x, y + 2, r + 1, ink);
    }
    for (int i = 47; i >= 0; --i) {
        int x = 369 - (i * 11) / 2;
        int y = 123 + (int)(20 * sinf(i * 0.103f));
        int r = 10 + (47 - i) / 16;
        unsigned coat = coat_index(0, (unsigned)i);
        disk_texture(x, y, r, segment_texture[coat][0], SEGMENT_SIZE);
    }
    draw_eyes(369, 123, 12, 0.94f, -0.34f);
    workshop_arrow(77, 136, -1);
    workshop_arrow(404, 136, 1);

    rect(0, 188, WIDTH, 84, UI_CARD);
    const char *collection = collection_names[group];
    ui_center(WIDTH / 2, 197, 1, UI_TEXT, collection);
    int dot_x = 240 - (int)(end - first - 1) * 5;
    for (unsigned i = first; i < end; ++i, dot_x += 10) {
        Color color = colors[skins[i].hues[skins[i].count / 2]];
        if (i == livery) disk(dot_x, 218, 5, cream);
        disk(dot_x, 218, i == livery ? 3 : 2, i == livery ? color : tint(color, ink, 5));
    }

    char index[24];
    snprintf(index, sizeof(index), "%u / %u", livery + 1, (unsigned)SKIN_COUNT);
    label(24, 211, 1, UI_MUTED, index);
    prompt(24, 241, BUTTON_DPAD, UI_MUTED, "Skin / Collection");
    ui_card(187, 237, 112, 23, true);
    prompt(203, 242, BUTTON_CONFIRM, UI_TEXT, "Play");
    prompt(359, 242, BUTTON_START, UI_MUTED, "Pause");
}

static void draw_ranking(void)
{
    enum { LEADERS = 4 };
    int leaders[LEADERS] = {-1, -1, -1, -1};
    unsigned rank = 1;
    for (int id = 0; id < SNAKES; ++id) {
        if (!snakes[id].alive) continue;
        if (snakes[id].mass > snakes[0].mass) ++rank;
        for (int row = 0; row < LEADERS; ++row) {
            if (leaders[row] >= 0 && snakes[id].mass <= snakes[leaders[row]].mass) continue;
            for (int j = LEADERS - 1; j > row; --j) leaders[j] = leaders[j - 1];
            leaders[row] = id;
            break;
        }
    }

    char text[32];
    half_tint_rect(354, 10, 116, 79, UI_CARD);
    rect(362, 30, 100, 1, UI_BORDER);
    label(362, 19, 1, UI_TEXT, "Arena rank");
    for (int row = 0; row < LEADERS && leaders[row] >= 0; ++row) {
        int id = leaders[row];
        snprintf(text, sizeof(text), "%d %-7s %3u", row + 1, names[id], snakes[id].mass);
        label(362, 37 + row * 12, 1, snake_color(id), text);
    }
    half_tint_rect(10, 10, 150, 54, UI_CARD);
    snprintf(text, sizeof(text), "LENGTH %u   BEST %u", snakes[0].mass, best);
    label(17, 18, 1, cream, text);
    if (snakes[0].alive) {
        snprintf(text, sizeof(text), "RANK %u", rank);
        label(17, 32, 1, amber, text);
        if (sector + 1 < sizeof(sector_mass) / sizeof(sector_mass[0]))
            snprintf(text, sizeof(text), "RING %u / 3  NEXT %u", sector + 1, sector_mass[sector + 1]);
        else
            snprintf(text, sizeof(text), "RING 3 / 3");
        label(17, 47, 1, cream, text);
    }
}

static void draw_scene(void)
{
    prepare_arena_art();
    if (in_workshop) {
        draw_workshop();
        return;
    }
    draw_arena();
    for (int i = SNAKES - 1; i >= 0; --i) draw_snake(i);
    for (int i = 1; i < SNAKES; ++i) {
        if (!snakes[i].alive) continue;
        int x = screen_x(snakes[i].body[0].x), y = screen_y(snakes[i].body[0].y);
        if (on_screen(x, y, 0))
            ui_center(x, y + (int)(snake_radius(&snakes[i]) * zoom) + 4, 1, cream, names[i]);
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

    if (ticks < 225 && snakes[0].alive && !paused) {
        control_guide(247, (const ControlHint[]){
            {BUTTON_DIRECTION, "Steer"}, {BUTTON_CONFIRM, "Boost"}, {BUTTON_START, "Pause"}
        }, 3);
    }
}

static bool run_ended(void) { return !in_workshop && !snakes[0].alive; }

static void draw(void)
{
    if (paused || run_ended()) {
        ui_game_menu("slither", paused ? "Paused" : "Run ended", paused, false);
    } else {
        draw_scene();
    }
}

static bool pause_menu_open(void) { return paused; }

const Game coil_game = {"slither", "Snake arena", open_workshop, step, draw,
                        pause_menu_open, run_ended};
