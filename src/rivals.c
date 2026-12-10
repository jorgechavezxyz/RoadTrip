#include "rivals.h"
#include <stdarg.h>
#include <stdio.h>

static const RivalProfile profiles[RIVAL_STYLE_COUNT] = {
    [RIVAL_BALANCED]  = {0.60f, 0.55f, 0.65f, 1.00f},
    [RIVAL_BRAWLER]   = {1.00f, 0.20f, 0.65f, 0.65f},
    [RIVAL_DUELIST]   = {0.85f, 0.55f, 0.90f, 0.88f},
    [RIVAL_AMBUSHER]  = {0.78f, 0.67f, 0.84f, 0.75f},
    [RIVAL_SNIPER]    = {0.71f, 0.78f, 0.93f, 1.52f},
    [RIVAL_RAMMER]    = {0.95f, 0.00f, 0.30f, 0.30f},
    [RIVAL_FORAGER]   = {0.12f, 0.63f, 0.85f, 1.17f},
    [RIVAL_EVASIVE]   = {0.00f, 1.00f, 0.91f, 1.50f},
    [RIVAL_SCAVENGER] = {0.31f, 0.49f, 0.77f, 1.03f},
    [RIVAL_GUARDIAN]  = {0.43f, 0.90f, 0.95f, 1.28f},
    [RIVAL_TRICKSTER] = {0.65f, 0.35f, 0.40f, 0.96f},
    [RIVAL_WANDERER]  = {0.25f, 0.31f, 0.24f, 1.08f}
};

/* Four handles per name, with the plain name favored in a match. */
static const char *const names[] = {
    "Spider-Man", "Donald Trump", "Goku", "Vegeta", "Piccolo", "Bulma", "Krillin", "Frieza",
    "Batman", "Robin", "Nightwing", "Joker", "Harley Quinn", "Catwoman", "Bane", "The Flash",
    "Superman", "Wonder Woman", "Aquaman", "Cyborg", "Green Lantern", "Raven", "Starfire", "Beast Boy",
    "Iron Man", "Captain America", "Thor", "Loki", "Black Widow", "Hawkeye", "Hulk", "She-Hulk",
    "Black Panther", "Moon Knight", "Ms Marvel", "Wolverine", "Storm", "Rogue", "Cyclops", "Gambit",
    "Deadpool", "Doctor Strange", "Daredevil", "Ant-Man", "Groot", "Rocket Raccoon", "Thanos", "Venom",
    "Sonic", "Tails", "Knuckles", "Shadow", "Amy Rose", "Big the Cat", "Metal Sonic", "Dr Eggman",
    "Mario", "Luigi", "Princess Peach", "Daisy", "Rosalina", "Bowser", "Toad", "Yoshi",
    "Wario", "Waluigi", "Donkey Kong", "Diddy Kong", "Funky Kong", "King Boo", "Shy Guy", "Goomba",
    "Link", "Zelda", "Ganondorf", "Midna", "Tingle", "Skull Kid", "Korok", "Navi",
    "Pikachu", "Eevee", "Snorlax", "Mewtwo", "Gengar", "Ditto", "Magikarp", "Psyduck",
    "Squirtle", "Bulbasaur", "Charmander", "Jigglypuff", "Cubone", "Meowth", "Lucario", "Rowlet",
    "Kirby", "Meta Knight", "King Dedede", "Waddle Dee", "Samus", "Ridley", "Fox McCloud", "Falco",
    "Master Chief", "Cortana", "Doomguy", "Gordon Freeman", "Chell", "GLaDOS", "Wheatley", "Scout",
    "Steve", "Alex", "Enderman", "Creeper", "Herobrine", "Sans", "Papyrus", "Toriel",
    "Shovel Knight", "Cuphead", "Mugman", "Madeline", "Hornet", "Grimm", "Chun-Li", "Ryu",
    "Ken Masters", "Akuma", "Guile", "Cammy", "Scorpion", "Sub-Zero", "Raiden", "Johnny Cage",
    "Cloud Strife", "Tifa", "Aerith", "Sephiroth", "Chocobo", "Moogle", "Lara Croft", "Nathan Drake",
    "Crash Bandicoot", "Coco Bandicoot", "Spyro", "Sparx", "Ratchet", "Clank", "Jak", "Daxter",
    "Snake", "Raiden MGS", "Otacon", "Leon Kennedy", "Claire Redfield", "Jill Valentine", "Ada Wong", "Wesker",
    "Naruto", "Sasuke", "Sakura", "Kakashi", "Hinata", "Gaara", "Rock Lee", "Shikamaru",
    "Luffy", "Zoro", "Nami", "Usopp", "Sanji", "Chopper", "Nico Robin", "Brook",
    "Sailor Moon", "Sailor Mars", "Astro Boy", "Saitama", "Genos", "Totoro", "Chihiro", "Calcifer",
    "Aang", "Katara", "Sokka", "Toph", "Zuko", "Iroh", "Azula", "Appa",
    "SpongeBob", "Patrick Star", "Squidward", "Sandy Cheeks", "Mr Krabs", "Plankton", "Gary", "Mermaid Man",
    "Shrek", "Donkey", "Fiona", "Puss in Boots", "Po", "Master Shifu", "Toothless", "Hiccup",
    "Buzz Lightyear", "Woody", "Jessie", "Wall-E", "EVE", "Mike Wazowski", "Sulley", "Remy",
    "Kermit", "Miss Piggy", "Gonzo", "Elmo", "Cookie Monster", "Big Bird", "Count von Count", "Fozzie",
    "Luke Skywalker", "Princess Leia", "Han Solo", "Chewbacca", "Darth Vader", "Yoda", "Jar Jar", "R2-D2",
    "Obi-Wan", "Ahsoka", "Boba Fett", "Mando", "Grogu", "BB-8", "Rey", "Kylo Ren",
    "Taylor Swift", "Beyonce", "Lady Gaga", "Bad Bunny", "Snoop Dogg", "Pitbull", "Dolly Parton", "Weird Al",
    "MrBeast", "Mark Rober", "Bob Ross", "Guy Fieri", "Tony Hawk", "John Cena", "Shaq", "The Rock",
    "Nyan Cat", "Doge", "Grumpy Cat", "Keyboard Cat", "Rick Astley", "Left Shark", "Pizza Rat", "Swole Doge"
};

enum { NAME_COUNT = sizeof(names) / sizeof(names[0]) };

static uint32_t next_random(uint32_t *state)
{
    uint32_t value = *state;
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    return *state = value;
}

void rival_roster(Rival *roster, unsigned count, uint32_t seed)
{
    uint32_t state = seed ? seed : 1;
    bool used[NAME_COUNT] = {false};
    RivalStyle order[RIVAL_STYLE_COUNT];
    for (unsigned i = 0; i < RIVAL_STYLE_COUNT; ++i) order[i] = (RivalStyle)i;
    for (unsigned i = RIVAL_STYLE_COUNT - 1; i; --i) {
        unsigned j = next_random(&state) % (i + 1);
        RivalStyle style = order[i];
        order[i] = order[j];
        order[j] = style;
    }
    roster[0] = (Rival){.name = "YOU", .style = RIVAL_BALANCED};
    for (unsigned i = 1; i < count; ++i) {
        unsigned name;
        do name = next_random(&state) % NAME_COUNT; while (used[name]);
        used[name] = true;
        unsigned variant = next_random(&state) % 10;
        static const char *const variants[] = {"Lil %s", "%s DX", "%s 2", "%s"};
        snprintf(roster[i].name, sizeof(roster[i].name),
                 variants[variant < 3 ? variant : 3], names[name]);
        roster[i].style = order[(i - 1) % RIVAL_STYLE_COUNT];
    }
}

const RivalProfile *rival_profile(const Rival *rival)
{
    return &profiles[rival->style];
}

void rival_rank_row(int x, int y, int right, unsigned rank, const char *name,
                    unsigned score, Color color)
{
    char number[12], fitted[24];
    snprintf(number, sizeof(number), "%u", rank);
    label(x, y, 1, color, number);
    x += label_width(1, number) + 6;
    snprintf(number, sizeof(number), "%u", score);
    right -= label_width(1, number);
    label(right, y, 1, color, number);
    int length = snprintf(fitted, sizeof(fitted), "%s", name);
    if (length >= (int)sizeof(fitted)) length = sizeof(fitted) - 1;
    if (label_width(1, fitted) > right - x - 5) {
        while (length > 1) {
            --length;
            fitted[length - 1] = '.';
            fitted[length] = '\0';
            if (label_width(1, fitted) <= right - x - 5) break;
        }
    }
    label(x, y, 1, color, fitted);
}

void hud_panel(int x, int y, int w, int h)
{
    const Color shade = RGB(14, 20, 28);
    half_tint_rect(x + 1, y, w - 2, 1, shade);
    half_tint_rect(x, y + 1, w, h - 2, shade);
    half_tint_rect(x + 1, y + h - 1, w - 2, 1, shade);
}

/* Lift dark snake/cell colours so names stay legible on the dark panel. */
static Color legible(Color color)
{
    unsigned r = (color & 31) << 3, g = ((color >> 5) & 63) << 2, b = ((color >> 11) & 31) << 3;
    unsigned luma = (r * 3 + g * 6 + b) / 10;
    if (luma >= 150) return color;
    unsigned lift = 150 - luma;
    r += (255 - r) * lift / 150; g += (255 - g) * lift / 150; b += (255 - b) * lift / 150;
    return RGB(r, g, b);
}

#ifdef __3DS__
static void rank_board_at(int x, int y, const char *title, const RankEntry *rows, unsigned count,
                          unsigned you_rank, unsigned you_score, Color you_color)
#else
void rank_board(int x, int y, const char *title, const RankEntry *rows, unsigned count,
                unsigned you_rank, unsigned you_score, Color you_color)
#endif
{
    bool listed = false;
    for (unsigned i = 0; i < count; ++i) listed |= rows[i].you;
    bool extra = !listed && you_rank;
    int h = 25 + (int)count * 11 + (extra ? 14 : 0);
    hud_panel(x, y, RANK_BOARD_W, h);
    label(x + 8, y + 6, 1, UI_TEXT, title);
    rect(x + 8, y + 18, RANK_BOARD_W - 16, 1, UI_BORDER);
    int right = x + RANK_BOARD_W - 8;
    for (unsigned i = 0; i < count; ++i) {
        int row = y + 23 + (int)i * 11;
        if (rows[i].you) half_tint_rect(x + 4, row - 2, RANK_BOARD_W - 8, 11, RGB(90, 120, 150));
        rival_rank_row(x + 8, row, right, i + 1, rows[i].you ? "You" : rows[i].name,
                       rows[i].score, legible(rows[i].color));
    }
    if (extra) {
        int row = y + 23 + (int)count * 11 + 3;
        rect(x + 8, row - 3, RANK_BOARD_W - 16, 1, UI_BORDER);
        half_tint_rect(x + 4, row - 1, RANK_BOARD_W - 8, 11, RGB(90, 120, 150));
        rival_rank_row(x + 8, row + 1, right, you_rank, "You", you_score, legible(you_color));
    }
}

/* ---- kill feed ---- */

enum { FEED_LINES = 3, FEED_LIFE = 240, FEED_FADE = 50 };
static struct { char text[40]; Color color; unsigned age; } feed[FEED_LINES];
static unsigned feed_count;

void feed_reset(void) { feed_count = 0; }

void feed_push(Color color, const char *format, ...)
{
    if (!arcade_options.kill_feed) return;
    if (feed_count == FEED_LINES) {
        for (unsigned i = 1; i < FEED_LINES; ++i) feed[i - 1] = feed[i];
        --feed_count;
    }
    va_list args;
    va_start(args, format);
    vsnprintf(feed[feed_count].text, sizeof(feed[0].text), format, args);
    va_end(args);
    feed[feed_count].color = color;
    feed[feed_count].age = 0;
    ++feed_count;
}

#ifdef __3DS__
static void feed_draw_at(int x, int y)
#else
void feed_draw(int x, int y)
#endif
{
    /* drop expired lines, oldest first */
    while (feed_count && feed[0].age >= FEED_LIFE) {
        for (unsigned i = 1; i < feed_count; ++i) feed[i - 1] = feed[i];
        --feed_count;
    }
    for (unsigned i = 0; i < feed_count; ++i) {
        bool fading = feed[i].age > FEED_LIFE - FEED_FADE;
        int w = label_width(1, feed[i].text) + 12;
        int row = y + (int)i * 16;
        half_tint_rect(x, row, w, 14, RGB(8, 10, 12));
        if (!fading) half_tint_rect(x, row, w, 14, RGB(8, 10, 12));
        label(x + 6, row + 3, 1, fading ? UI_MUTED : feed[i].color, feed[i].text);
        ++feed[i].age;
    }
}

#ifdef __3DS__
/* On the 3DS the leaderboard and the kill feed go to the bottom screen:
 * the game's calls only note what to show, and the panel draws it. */
#include "platform_3ds.h"

enum { BOARD_ROWS = 12 };
static struct {
    bool shown;
    char title[24];
    RankEntry rows[BOARD_ROWS];
    char names[BOARD_ROWS][24];
    unsigned count, you_rank, you_score;
    Color you_color;
} board_copy;
static bool feed_shown;

static void arena_panel(int top, int bottom)
{
    /* in play, the whole panel steers: drag from anywhere, like the Circle Pad */
    if (!bottom_screen_menu_open()) {
        bottom_touch_stick(0, top, BOTTOM_W, bottom - top);
        ui_center(BOTTOM_W / 2, bottom - 12, 1, RGB(70, 84, 96), "Drag here to steer");
    }
    int y = top + 6;
    if (board_copy.shown) {
        rank_board_at((BOTTOM_W - RANK_BOARD_W) / 2, y, board_copy.title, board_copy.rows, board_copy.count,
                      board_copy.you_rank, board_copy.you_score, board_copy.you_color);
        y += 25 + (int)board_copy.count * 11 + 20;
    }
    if (feed_shown && y + 14 <= bottom) feed_draw_at(8, y);
    board_copy.shown = feed_shown = false;
}

void rank_board(int x, int y, const char *title, const RankEntry *rows, unsigned count,
                unsigned you_rank, unsigned you_score, Color you_color)
{
    (void)x;
    (void)y;
    if (count > BOARD_ROWS) count = BOARD_ROWS;
    snprintf(board_copy.title, sizeof(board_copy.title), "%s", title);
    for (unsigned i = 0; i < count; ++i) {
        board_copy.rows[i] = rows[i];
        snprintf(board_copy.names[i], sizeof(board_copy.names[i]), "%s", rows[i].name ? rows[i].name : "");
        board_copy.rows[i].name = board_copy.names[i];
    }
    board_copy.count = count;
    board_copy.you_rank = you_rank;
    board_copy.you_score = you_score;
    board_copy.you_color = you_color;
    board_copy.shown = true;
    bottom_screen_panel(arena_panel);
}

void feed_draw(int x, int y)
{
    (void)x;
    (void)y;
    feed_shown = true;
    bottom_screen_panel(arena_panel);
}
#endif
