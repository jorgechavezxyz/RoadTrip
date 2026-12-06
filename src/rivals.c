#include "rivals.h"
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
