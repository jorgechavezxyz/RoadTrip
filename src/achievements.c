#include "achievements.h"
#include "arcade.h"
#include "audio.h"
#include "savestate.h"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const AchievementInfo infos[ACH_COUNT] = {
    [ACH_SLITHER_FIRST]  = {"First takedown", "Take out a snake", "Slither"},
    [ACH_SLITHER_LONG]   = {"Long noodle", "Reach a size of 300", "Slither"},
    [ACH_SLITHER_TOP]    = {"Top snake", "Rank first in the arena", "Slither"},
    [ACH_SLITHER_FIVE]   = {"Pileup", "Take out 5 snakes in one run", "Slither"},
    [ACH_AGAR_FIRST]     = {"Snack", "Eat a rival", "Agar"},
    [ACH_AGAR_BIG]       = {"Heavyweight", "Reach a mass of 6000", "Agar"},
    [ACH_AGAR_TOP]       = {"Biggest fish", "Rank first in the pool", "Agar"},
    [ACH_AGAR_FIVE]      = {"Feeding frenzy", "Eat 5 rivals in one run", "Agar"},
    [ACH_DIEP_FIRST]     = {"First blood", "Destroy a tank", "Diep"},
    [ACH_DIEP_MAX]       = {"Fully loaded", "Reach the top level", "Diep"},
    [ACH_DIEP_TOP]       = {"Leaderboard", "Rank first on the field", "Diep"},
    [ACH_DIEP_FIVE]      = {"Tank buster", "Destroy 5 tanks in one run", "Diep"},
    [ACH_CHESS_WIN]      = {"Checkmate", "Beat the Chess bot", "Chess"},
    [ACH_CHESS_MASTER]   = {"Grandmaster", "Beat the Chess bot at level 8+", "Chess"},
    [ACH_CHESS_CASTLE]   = {"Safe house", "Castle your king", "Chess"},
    [ACH_CHESS_PROMOTE]  = {"Promotion", "Promote a pawn", "Chess"},
    [ACH_CHECKERS_WIN]   = {"Crowned", "Beat the Checkers bot", "Checkers"},
    [ACH_XIANGQI_WIN]    = {"Across the river", "Beat the Xiangqi bot", "Xiangqi"},
    [ACH_GO_WIN]         = {"Territory", "Beat the Go bot", "Go"},
    [ACH_SHOGI_WIN]      = {"Shogi victor", "Beat the Shogi bot", "Shogi"},
    [ACH_REVERSI_WIN]    = {"Flip side", "Beat the Reversi bot", "Reversi"},
    [ACH_BOARD_DUEL]     = {"Pass and play", "Finish a two-player board game", "Boards"},
    [ACH_SOLITAIRE_WIN]  = {"Patience", "Win a game of Solitaire", "Solitaire"},
    [ACH_BLACKJACK]      = {"Blackjack", "Get 21 with your first two cards", "21"},
    [ACH_POKER_FLUSH]    = {"Flush", "Hold a flush or better", "Poker"},
    [ACH_POKER_WIN]      = {"All in", "Win a hand against bots", "Poker"},
    [ACH_FISH_WIN]       = {"Big catch", "Win Go Fish against bots", "Go Fish"},
    [ACH_COLOR_WIN]      = {"Last card", "Win a round of UNO against bots", "UNO"},
    [ACH_CHEAT_WIN]      = {"Poker face", "Win Cheat against bots", "Cheat"},
    [ACH_CARD_SHARK]     = {"Card shark", "Win every card game", "Cards"},
    [ACH_ARCADE_TOUR]    = {"Arcade tour", "Play all 22 games", "Arcade"},
    [ACH_COLLECTOR]      = {"Collector", "Unlock 20 achievements", "Arcade"},
    [ACH_BLOCKS_FIRST]   = {"First burst", "Clear a line", "Blockburst"},
    [ACH_BLOCKS_COMBO]   = {"Combo king", "Clear 3 lines with one piece", "Blockburst"},
    [ACH_BLOCKS_SCORE]   = {"High roller", "Score 5000 in Classic", "Blockburst"},
    [ACH_RUN_FIRST]      = {"First steps", "Clear Ignition, the first level", "Voidrun"},
    [ACH_RUN_ALL]        = {"Into the void", "Clear the Starway Expedition", "Voidrun"},
    [ACH_RUN_WALLS]      = {"Wall walker", "Touch every face of a tunnel in one run", "Voidrun"},
    [ACH_RUN_LONG]       = {"Long haul", "Reach 2000 m Beyond the Rim", "Voidrun"},
    [ACH_RUN_CELLS]      = {"Power hungry", "Collect 50 Flux Shards in one run", "Voidrun"},
};

#define SAVE_MAGIC 0x50414131u /* "PAA1" */
/* unlocked_hi holds achievements 32 and up; older saves end before it */
typedef struct {
    uint32_t magic, unlocked, played, card_wins, unlocked_hi;
} Progress;
static Progress progress;

/* A short queue of banners still to show. */
enum { BANNER_FRAMES = 170, QUEUE = 4 };
static uint8_t queue[QUEUE];
static unsigned queued, banner_age;

static bool read_progress(const char *path, Progress *out)
{
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    Progress loaded = {0};
    size_t got = fread(&loaded, 1, sizeof(loaded), file);
    bool ok = !ferror(file) && loaded.magic == SAVE_MAGIC &&
              (got == sizeof(loaded) || got == offsetof(Progress, unlocked_hi));
    fclose(file);
    if (ok) *out = loaded;
    return ok;
}

static void save(void)
{
    const char *path = "achievements.dat", *temp = "achievements.tmp", *backup = "achievements.bak";
    Progress primary;
    save_write_record(path, temp, backup, &progress, sizeof(progress), read_progress(path, &primary));
}

bool achievement_unlocked(Achievement id)
{
    if ((unsigned)id >= ACH_COUNT) return false;
    return id < 32 ? (progress.unlocked >> id & 1) : (progress.unlocked_hi >> (id - 32) & 1);
}

unsigned achievements_unlocked_count(void)
{
    _Static_assert(ACH_COUNT >= 32 && ACH_COUNT <= 64, "achievements fit two words");
    const uint64_t known = (UINT64_MAX >> (64 - ACH_COUNT));
    return (unsigned)(__builtin_popcount(progress.unlocked) +
                      __builtin_popcount(progress.unlocked_hi & (uint32_t)(known >> 32)));
}

const AchievementInfo *achievement_info(Achievement id)
{
    return &infos[(unsigned)id < ACH_COUNT ? id : 0];
}

static bool grant(Achievement id, bool announce)
{
    if ((unsigned)id >= ACH_COUNT || achievement_unlocked(id)) return false;
    if (id < 32) progress.unlocked |= 1u << id;
    else progress.unlocked_hi |= 1u << (id - 32);
    if (announce && queued < QUEUE) {
        queue[queued++] = (uint8_t)id;
        if (queued == 1) {
            banner_age = 0;
            audio_play(SFX_TROPHY);
        }
    }
    return true;
}

static bool grant_milestones(bool announce)
{
    const unsigned all_games = (1u << ACH_GAME_SLOTS) - 1;
    bool changed = false;
    if ((progress.played & all_games) == all_games) changed |= grant(ACH_ARCADE_TOUR, announce);
    if ((progress.card_wins & 0x3f) == 0x3f) changed |= grant(ACH_CARD_SHARK, announce);
    if (achievements_unlocked_count() >= 20) changed |= grant(ACH_COLLECTOR, announce);
    return changed;
}

void achievements_load(void)
{
    if (!read_progress("achievements.dat", &progress) && !read_progress("achievements.bak", &progress))
        progress = (Progress){.magic = SAVE_MAGIC};
    /* Repair milestones missing after a previous interrupted update. */
    if (grant_milestones(false)) save();
}

void achievement_unlock(Achievement id)
{
    if (grant(id, true)) {
        grant_milestones(true);
        save();
    }
}

void achievement_game_played(unsigned slot)
{
    if (slot >= ACH_GAME_SLOTS || (progress.played >> slot & 1)) return;
    progress.played |= 1u << slot;
    grant_milestones(true);
    save();
}

void achievement_card_won(unsigned title)
{
    static const Achievement wins[] = {ACH_SOLITAIRE_WIN, 0, ACH_FISH_WIN, ACH_POKER_WIN, ACH_COLOR_WIN, ACH_CHEAT_WIN};
    if (title >= sizeof(wins) / sizeof(*wins)) return;
    bool changed = false;
    /* 21 has no single "win" achievement of its own: Blackjack covers it */
    if (title != 1) changed = grant(wins[title], true);
    if (!(progress.card_wins >> title & 1)) {
        progress.card_wins |= 1u << title;
        changed = true;
    }
    if (changed) {
        grant_milestones(true);
        save();
    }
}

/* A trophy cup in a few rectangles. */
static void cup(int x, int y, Color color)
{
    rect(x, y, 12, 2, color);
    rect(x + 1, y + 2, 10, 4, color);
    rect(x + 2, y + 6, 8, 2, color);
    rect(x + 4, y + 8, 4, 2, color);
    rect(x + 5, y + 10, 2, 2, color);
    rect(x + 3, y + 12, 6, 2, color);
    rect(x - 2, y + 1, 2, 4, color);
    rect(x + 12, y + 1, 2, 4, color);
}

void achievement_icon(int x, int y, bool unlocked)
{
    if (unlocked) {
        cup(x + 1, y, RGB(240, 192, 100));
        return;
    }
    const Color grey = RGB(98, 112, 122);
    rect(x + 4, y, 6, 2, grey);
    rect(x + 3, y + 1, 2, 5, grey);
    rect(x + 9, y + 1, 2, 5, grey);
    rect(x + 1, y + 6, 12, 8, grey);
    rect(x + 6, y + 8, 2, 3, RGB(30, 37, 44));
}

void achievements_draw_banner(void)
{
    if (!queued) return;
    const AchievementInfo *info = &infos[queue[0]];
    /* slide down, hold, slide back up */
    unsigned age = banner_age;
    float out = age < 10 ? age / 10.f : age > BANNER_FRAMES - 10 ? (BANNER_FRAMES - age) / 10.f : 1;
    int w = 230, h = 34, x = (WIDTH - w) / 2, y = -h + (int)((h + 6) * out * (2 - out));
    const Color gold = RGB(240, 192, 100);
    rect(x, y, w, h, RGB(16, 22, 30));
    rect(x, y, w, 1, gold);
    rect(x, y + h - 1, w, 1, gold);
    rect(x, y, 1, h, gold);
    rect(x + w - 1, y, 1, h, gold);
    cup(x + 12, y + 10, gold);
    label(x + 36, y + 6, 1, gold, "Achievement unlocked");
    label(x + 36, y + 19, 1, UI_TEXT, info->name);
    if (++banner_age >= BANNER_FRAMES) {
        memmove(queue, queue + 1, --queued);
        banner_age = 0;
        if (queued) audio_play(SFX_TROPHY);
    }
}
