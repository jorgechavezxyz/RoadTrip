/* Blockburst: drop pieces onto an 8x8 grid and clear full rows and columns.
 *
 * The rules follow the classic block-blast style as written up in the MIT
 * licensed blockerino project (github.com/tokaa1/blockerino):
 *  - a hand of three random pieces, weighted by shape, no rotation; a new
 *    hand comes only once all three are placed
 *  - every placed block scores 1
 *  - clearing L lines adds L to the combo, then scores
 *    L * 8 * (combo / 2) * blocks in the piece
 *  - three placements in a row without a clear reset the combo
 *  - the run ends when no piece left in the hand fits anywhere */
#include "blocks.h"
#include "achievements.h"
#include "arcade.h"
#include "audio.h"
#include "celebrate.h"
#include "savestate.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#ifdef __3DS__
#include "platform_3ds.h"
#endif
#include <pspctrl.h>

enum { MAXN = 10, BOARD_PX = 208, BOARD_X = 28, BOARD_Y = 30, HAND = 3, MAX_CELLS = 9 };
static int n = 8, cell = 26; /* board side and cell size in pixels */
enum { CLEAR_FRAMES = 22, POP_FRAMES = 12, INTRO_FRAMES = 56, DEAL_FRAMES = 18 };

typedef struct { uint8_t count, w, h; float weight; int8_t cells[MAX_CELLS][2]; } Shape;
typedef struct { const char *art; float weight; } ShapeSpec;

/* Each shape as rows of '#' and '.', separated by '/', with how often it is dealt. */
static const ShapeSpec specs[] = {
    {"#../###", 2}, {"##/#./#.", 2}, {"###/..#", 2}, {".#/.#/##", 2},   /* L shapes */
    {"..#/###", 2}, {"#./#./##", 2}, {"###/#..", 2}, {"##/.#/.#", 2},
    {"###/.#.", 1.5f}, {"#./##/#.", 1.5f}, {".#./###", 1.5f}, {".#/##/.#", 1.5f}, /* T */
    {".##/##.", 1}, {"#./##/.#", 1}, {"##./.##", 1}, {".#/##/#.", 1},   /* S and Z */
    {"###/###/###", 3}, {"##/##", 6},
    {"#/#/#/#", 2}, {"####", 2}, {"#/#/#", 4}, {"###", 4}, {"#/#", 2}, {"##", 2},
};
enum { SHAPE_COUNT = sizeof(specs) / sizeof(specs[0]) };
static Shape shapes[SHAPE_COUNT];
static float total_weight;

/* face, top, left, right, bottom edges */
static Color tones[8][5];
static const uint8_t base_colors[6][3] = {
    {227, 143, 16}, {186, 19, 38}, {16, 158, 40}, {20, 56, 184}, {101, 19, 148}, {31, 165, 222},
};
enum { TONE_COUNT = 6, TONE_GREY = 6, TONE_BOMB = 7 };

static uint8_t grid[MAXN][MAXN];            /* 0 empty, else tone + 1 */
static uint8_t clear_tone[MAXN][MAXN];      /* tone + 1 of a cell being cleared */
static int16_t clear_clock[MAXN][MAXN];     /* counts up from -delay; the cell breaks at 0 */
static uint8_t popped[MAXN][MAXN];          /* frames left of the placement squash */
static int hand[HAND], hand_tone[HAND], hand_age[HAND]; /* shape index, or -1 once used */
static int selected, cursor_x, cursor_y;
static float hold_x, hold_y;          /* where the held piece is drawn, easing to the cursor */
static unsigned score, best, shown_score, combo, since_clear, lines_total;

/* The setup screen before each run. */
enum { MODE_CLASSIC, MODE_RUSH, MODE_BOMBS, MODE_COUNT };
enum { ROW_LEVEL, ROW_MODE, ROW_BOARD, ROW_FEVER, ROW_START, ROW_COUNT };
enum { END_SPACE, END_TIME, END_BOMB };
static struct { uint8_t level, mode, big, fever; } opts = {1, MODE_CLASSIC, 0, 1};
static bool picking;
static int setup_row, setup_age;
static unsigned bests[MODE_COUNT][2];
static int time_left, time_shown, end_reason, flash;
static uint8_t bomb[MAXN][MAXN];     /* placements left before a bomb goes off; 0 none */
static unsigned placements;
static bool fever;
static int fever_age;
static bool paused, over, new_best;
static int over_timer, shake, intro, combo_flash, banner_timer;
static char banner[24];
static uint32_t rng;
static unsigned frame, held_frames, held_dir;

typedef struct { float x, y; int life; char text[24]; Color color; } Popup;
static Popup popups[6];
typedef struct { float x, y, vx, vy; int life, size; Color color; } Shard;
enum { SHARD_COUNT = 220 };
static Shard shards[SHARD_COUNT];
static unsigned next_shard;

static const char *const save_path = "blocks.dat";

static uint32_t next_random(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static float random_unit(void) { return (next_random() >> 8) * (1.0f / 16777216.0f); }

static Color scaled(const uint8_t c[3], float r, float g, float b)
{
    int rr = (int)(c[0] * r + .5f), gg = (int)(c[1] * g + .5f), bb = (int)(c[2] * b + .5f);
    return RGB(rr > 255 ? 255 : rr, gg > 255 ? 255 : gg, bb > 255 ? 255 : bb);
}

static void prepare(void)
{
    static bool ready;
    if (ready) return;
    ready = true;
    for (int i = 0; i < SHAPE_COUNT; ++i) {
        Shape *s = &shapes[i];
        s->weight = specs[i].weight;
        total_weight += s->weight;
        int x = 0, y = 0;
        for (const char *c = specs[i].art; ; ++c) {
            if (*c == '#') { s->cells[s->count][0] = (int8_t)x; s->cells[s->count][1] = (int8_t)y; ++s->count; }
            if (*c == '/' || !*c) {
                if (x > s->w) s->w = (uint8_t)x;
                ++y; x = 0;
                if (!*c) break;
            } else ++x;
        }
        s->h = (uint8_t)y;
    }
    /* bevel edges: lit from the top left */
    for (int i = 0; i < 8; ++i) {
        static const uint8_t grey[3] = {96, 100, 112}, bomb[3] = {58, 54, 72};
        const uint8_t *c = i < TONE_COUNT ? base_colors[i] : i == TONE_GREY ? grey : bomb;
        tones[i][0] = scaled(c, 1, 1, 1);
        tones[i][1] = scaled(c, 1.63f, 2.0f, 1.22f);
        tones[i][2] = scaled(c, 1.25f, 1.43f, 1.10f);
        tones[i][3] = scaled(c, .94f, .83f, .75f);
        tones[i][4] = scaled(c, .70f, .52f, .65f);
        if (i < TONE_COUNT) { /* keep the dark reds and blues from going muddy */
            tones[i][1] = scaled(c, 1.5f, 1.5f, 1.5f);
            tones[i][2] = scaled(c, 1.25f, 1.25f, 1.25f);
            tones[i][3] = scaled(c, .8f, .8f, .8f);
            tones[i][4] = scaled(c, .6f, .6f, .6f);
        }
    }
}

typedef struct { uint32_t magic; uint8_t level, mode, big, fever; uint32_t best[MODE_COUNT][2]; } SaveData;
enum { SAVE_MAGIC = 0x42425332u };

static bool read_profile(const char *path, SaveData *data, bool *damaged)
{
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    SaveData loaded;
    bool ok = fread(&loaded, sizeof(loaded), 1, file) == 1 && loaded.magic == SAVE_MAGIC;
    if (damaged) *damaged = !ok && !ferror(file);
    if (ok && data) *data = loaded;
    fclose(file);
    return ok;
}

static void load_best(void)
{
    SaveData data;
    if (!read_profile(save_path, &data, NULL) && !read_profile("blocks.bak", &data, NULL)) return;
    opts.level = data.level < 3 ? data.level : 1;
    opts.mode = data.mode < MODE_COUNT ? data.mode : 0;
    opts.big = data.big & 1;
    opts.fever = data.fever & 1;
    memcpy(bests, data.best, sizeof(bests));
}

static void save_best(void)
{
    SaveData data = {SAVE_MAGIC, opts.level, opts.mode, opts.big, opts.fever, {{0}}};
    memcpy(data.best, bests, sizeof(data.best));
    bool damaged = false;
    read_profile(save_path, NULL, &damaged);
    save_write_record(save_path, "blocks.tmp", "blocks.bak", &data, sizeof(data), !damaged);
}

static bool fits(int shape, int x, int y)
{
    const Shape *s = &shapes[shape];
    if (x < 0 || y < 0 || x + s->w > n || y + s->h > n) return false;
    for (int i = 0; i < s->count; ++i)
        if (grid[y + s->cells[i][1]][x + s->cells[i][0]]) return false;
    return true;
}

static bool fits_anywhere(int shape)
{
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
            if (fits(shape, x, y)) return true;
    return false;
}

static bool any_move(void)
{
    for (int i = 0; i < HAND; ++i)
        if (hand[i] >= 0 && fits_anywhere(hand[i])) return true;
    return false;
}

static void clamp_cursor(void)
{
    if (selected < 0 || hand[selected] < 0) return;
    const Shape *s = &shapes[hand[selected]];
    if (cursor_x > n - s->w) cursor_x = n - s->w;
    if (cursor_y > n - s->h) cursor_y = n - s->h;
    if (cursor_x < 0) cursor_x = 0;
    if (cursor_y < 0) cursor_y = 0;
}

static void select_next(int from, int step)
{
    for (int k = 1; k <= HAND; ++k) {
        int i = ((from + step * k) % HAND + HAND) % HAND;
        if (hand[i] >= 0) { selected = i; clamp_cursor(); return; }
    }
    selected = -1;
}

/* Easy leans to small pieces, Hard to big ones. */
static float shape_weight(int i)
{
    float w = shapes[i].weight;
    int count = shapes[i].count;
    if (opts.level == 0) w *= count >= 5 ? .3f : count <= 3 ? 1.6f : 1;
    if (opts.level == 2) w *= count >= 5 ? 2.2f : count <= 3 ? .6f : 1;
    return w;
}

static int random_shape(void)
{
    float total = 0;
    for (int i = 0; i < SHAPE_COUNT; ++i) total += shape_weight(i);
    float position = random_unit() * total;
    for (int i = 0; i < SHAPE_COUNT; ++i) {
        position -= shape_weight(i);
        if (position < 0) return i;
    }
    return SHAPE_COUNT - 1;
}

static void deal_hand(void)
{
    /* on Easy every hand has at least one piece that fits */
    for (int attempt = 0; attempt < (opts.level == 0 ? 40 : 1); ++attempt) {
        for (int i = 0; i < HAND; ++i) {
            hand[i] = random_shape();
            hand_tone[i] = (int)(next_random() % TONE_COUNT);
            hand_age[i] = -i * 5; /* they slide in one after another */
        }
        if (any_move()) break;
    }
    selected = -1;
    select_next(-1, 1);
}

static void add_popup(float x, float y, Color color, const char *text)
{
    Popup *slot = &popups[0];
    for (int i = 0; i < 6; ++i)
        if (popups[i].life < slot->life) slot = &popups[i];
    slot->x = x; slot->y = y; slot->life = 54; slot->color = color;
    snprintf(slot->text, sizeof(slot->text), "%s", text);
}

static void burst(float x, float y, int tone, int count, float speed)
{
    for (int i = 0; i < count; ++i) {
        Shard *s = &shards[next_shard++ % SHARD_COUNT];
        float angle = random_unit() * 6.2832f, v = speed * (.4f + random_unit());
        s->x = x; s->y = y;
        s->vx = cosf(angle) * v;
        s->vy = sinf(angle) * v - speed * .8f;
        s->life = 26 + (int)(random_unit() * 20);
        s->size = 2 + (int)(random_unit() * 3);
        s->color = tones[tone][random_unit() < .5f ? 0 : 1];
    }
}

static void begin_run(void)
{
    n = opts.big ? 10 : 8;
    cell = opts.big ? 20 : 26;
    best = bests[opts.mode][opts.big];
    picking = false;
    memset(bomb, 0, sizeof(bomb));
    placements = 0;
    fever = false;
    fever_age = flash = 0;
    end_reason = END_SPACE;
    time_left = time_shown = 90 * 60;
    memset(grid, 0, sizeof(grid));
    memset(clear_tone, 0, sizeof(clear_tone));
    memset(popped, 0, sizeof(popped));
    memset(popups, 0, sizeof(popups));
    memset(shards, 0, sizeof(shards));
    score = shown_score = combo = since_clear = lines_total = 0;
    over_timer = shake = combo_flash = banner_timer = 0;
    intro = INTRO_FRAMES;
    paused = over = new_best = false;
    cursor_x = cursor_y = n / 2 - 1;
    hold_x = hold_y = (float)(cursor_x * cell);
    frame = 0;
    deal_hand();
    audio_play(SFX_CARD_SHUFFLE);
}

static void start(uint32_t seed, Difficulty difficulty)
{
    (void)difficulty;
    prepare();
    load_best();
    rng = seed ? seed : 0x1234567u;
    picking = true;
    paused = over = false;
    setup_row = ROW_START;
    setup_age = 0;
    frame = 0;
    memset(shards, 0, sizeof(shards));
    audio_music(MUSIC_PARTY);
}

static void end_run(int reason)
{
    over = true;
    over_timer = 0;
    end_reason = reason;
    audio_play(SFX_LOSS);
    if (score > best) {
        best = score;
        bests[opts.mode][opts.big] = score;
        new_best = true;
        save_best();
        char text[32];
        snprintf(text, sizeof(text), "%u points", score);
        celebrate_start("New best!", text, 70);
    } else {
        char text[32];
        snprintf(text, sizeof(text), "%u points", score);
        celebrate_lose("You lose!", text, 70);
    }
}

static void place(void)
{
    int shape = hand[selected];
    const Shape *s = &shapes[shape];
    if (!fits(shape, cursor_x, cursor_y)) {
        audio_play(SFX_DENIED);
        shake = 8;
        return;
    }
    int tone = hand_tone[selected];
    for (int i = 0; i < s->count; ++i) {
        int x = cursor_x + s->cells[i][0], y = cursor_y + s->cells[i][1];
        grid[y][x] = (uint8_t)(tone + 1);
        popped[y][x] = POP_FRAMES;
        burst(BOARD_X + x * cell + cell / 2, BOARD_Y + y * cell + cell - 2, tone, 2, .9f);
    }
    score += s->count;
    hand[selected] = -1;

    bool row[MAXN] = {0}, column[MAXN] = {0};
    int lines = 0;
    for (int i = 0; i < n; ++i) {
        row[i] = column[i] = true;
        for (int j = 0; j < n; ++j) {
            if (!grid[i][j]) row[i] = false;
            if (!grid[j][i]) column[i] = false;
        }
        lines += row[i] + column[i];
    }
    float cx = cursor_x + s->w * .5f, cy = cursor_y + s->h * .5f;
    if (lines) {
        /* cells break in a wave spreading out from the piece just placed */
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x)
                if (row[y] || column[x]) {
                    clear_tone[y][x] = (uint8_t)(tone + 1); /* the lines take the piece's colour */
                    float distance = fabsf(x + .5f - cx) + fabsf(y + .5f - cy);
                    clear_clock[y][x] = (int16_t)(-(int)(distance * 1.6f));
                    grid[y][x] = 0;
                    if (bomb[y][x]) {
                        /* a bomb caught in a line is defused */
                        bomb[y][x] = 0;
                        unsigned bonus = 25u * (opts.level + 1);
                        score += bonus;
                        char text[24];
                        snprintf(text, sizeof(text), "Defused +%u", bonus);
                        add_popup(BOARD_X + x * cell + cell / 2, BOARD_Y + y * cell, RGB(255, 170, 90), text);
                        burst(BOARD_X + x * cell + cell / 2, BOARD_Y + y * cell + cell / 2, 0, 14, 2.6f);
                        audio_play(SFX_STAT_APPLIED);
                    }
                }
        lines_total += (unsigned)lines;
        achievement_unlock(ACH_BLOCKS_FIRST);
        if (lines >= 3) achievement_unlock(ACH_BLOCKS_COMBO);
        since_clear = 0;
        combo += (unsigned)lines;
        unsigned gained = (unsigned)(lines * n * (combo / 2.0f) * s->count);
        if (opts.fever && !fever && combo >= 5) {
            fever = true;
            fever_age = 0;
            snprintf(banner, sizeof(banner), "FEVER!");
            banner_timer = 70;
            audio_play(SFX_BOOST);
        }
        if (fever) gained *= 2;
        score += gained;
        if (opts.mode == MODE_CLASSIC && score >= 5000) achievement_unlock(ACH_BLOCKS_SCORE);
        char text[24];
        float px = BOARD_X + cx * cell, py = BOARD_Y + cy * cell;
        if (opts.mode == MODE_RUSH) {
            int seconds = lines * (opts.level == 0 ? 5 : opts.level == 1 ? 4 : 3);
            time_left += seconds * 60;
            if (time_left > 120 * 60) time_left = 120 * 60;
            snprintf(text, sizeof(text), "+%ds", seconds);
            add_popup(px, py + 18, RGB(120, 210, 255), text);
        }
        snprintf(text, sizeof(text), "+%u", gained);
        add_popup(px, py, UI_TEXT, text);
        if (combo > 1) { combo_flash = 30; }
        static const char *const praise[] = {"Good!", "Great!", "Excellent!", "Amazing!", "Unbelievable!"};
        if ((lines >= 2 || combo >= 3) && !(fever && banner_timer > 60)) {
            int level = lines - 2 + (combo >= 3) + (combo >= 6);
            snprintf(banner, sizeof(banner), "%s", praise[level < 0 ? 0 : level > 4 ? 4 : level]);
            banner_timer = 60;
            audio_play(SFX_UPGRADE);
        }
        audio_play(lines >= 2 ? SFX_CASCADE : SFX_BREAK);
        if (combo > 1) {
            audio_play(SFX_CHIPS);
            snprintf(text, sizeof(text), "Combo %u", combo);
            add_popup(px, py - 20, RGB(140, 236, 200), text);
        }
        shake = lines >= 2 ? 10 : 4;
    } else {
        audio_play(SFX_GO_PLACE);
        unsigned window = opts.level == 0 ? 4 : opts.level == 1 ? 3 : 2;
        if (++since_clear >= window) {
            if (fever) add_popup(BOARD_X + n * cell / 2, BOARD_Y + n * cell / 2, UI_MUTED, "Fever over");
            combo = 0;
            fever = false;
        }
    }

    if (opts.mode == MODE_BOMBS) {
        /* every bomb ticks down; one reaching zero ends the run */
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x)
                if (bomb[y][x] && --bomb[y][x] == 0) {
                    float bx = BOARD_X + x * cell + cell / 2, by = BOARD_Y + y * cell + cell / 2;
                    for (int k = 0; k < 4; ++k) burst(bx, by, k, 16, 3.4f);
                    grid[y][x] = 0;
                    shake = 24;
                    flash = 16;
                    audio_play(SFX_BREAK);
                    end_run(END_BOMB);
                    return;
                }
        unsigned every = opts.level == 0 ? 6 : opts.level == 1 ? 5 : 3;
        if (++placements % every == 0) {
            int empty = 0;
            for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) if (!grid[y][x]) ++empty;
            if (empty) {
                int pick = (int)(next_random() % (unsigned)empty);
                for (int y = 0; y < n; ++y)
                    for (int x = 0; x < n; ++x)
                        if (!grid[y][x] && pick-- == 0) {
                            grid[y][x] = TONE_BOMB + 1;
                            bomb[y][x] = (uint8_t)(opts.level == 0 ? 10 : opts.level == 1 ? 8 : 6);
                            popped[y][x] = POP_FRAMES;
                            audio_play(SFX_CHECK);
                        }
            }
        }
    }

    bool empty_hand = hand[0] < 0 && hand[1] < 0 && hand[2] < 0;
    if (empty_hand) deal_hand();
    else select_next(selected, 1);
    if (!any_move()) end_run(END_SPACE);
}

static unsigned repeat_dpad(Input input)
{
    unsigned dir = input.held & (PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT);
    if (!dir) {
        float ax = input.analog_x, ay = input.analog_y;
        if (fabsf(ax) > .5f || fabsf(ay) > .5f) {
            if (fabsf(ax) > fabsf(ay)) dir = ax < 0 ? PSP_CTRL_LEFT : PSP_CTRL_RIGHT;
            else dir = ay < 0 ? PSP_CTRL_UP : PSP_CTRL_DOWN;
        }
    }
    if (dir != held_dir) { held_dir = dir; held_frames = 0; return dir; }
    if (!dir) return 0;
    ++held_frames;
    return held_frames >= 12 && (held_frames - 12) % 4 == 0 ? dir : 0;
}

static void animate(void)
{
    if (intro) --intro;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            if (popped[y][x]) --popped[y][x];
            if (clear_tone[y][x]) {
                if (clear_clock[y][x] == 0) {
                    float px = BOARD_X + x * cell + cell / 2, py = BOARD_Y + y * cell + cell / 2;
                    burst(px, py, clear_tone[y][x] - 1, 4, 2.2f);
                }
                if (++clear_clock[y][x] >= CLEAR_FRAMES) clear_tone[y][x] = 0;
            }
        }
    for (int i = 0; i < SHARD_COUNT; ++i) {
        Shard *s = &shards[i];
        if (!s->life) continue;
        --s->life;
        s->x += s->vx; s->y += s->vy;
        s->vy += .18f;
        s->vx *= .97f;
    }
    for (int i = 0; i < 6; ++i) if (popups[i].life) { --popups[i].life; popups[i].y -= .7f; }
    for (int i = 0; i < HAND; ++i) {
        if (hand_age[i] < 100) ++hand_age[i];
        if (hand_age[i] == 1 && hand[i] >= 0 && !intro && !picking) audio_play(SFX_CARD_DEAL); /* each piece lands */
    }
    if (shake) --shake;
    if (flash) --flash;
    ++fever_age;
    if (time_shown != time_left) time_shown += (time_left - time_shown) / 4 + (time_left > time_shown ? 1 : -1);
    if (combo_flash) --combo_flash;
    if (banner_timer) --banner_timer;
    if (shown_score < score) shown_score += (score - shown_score + 5) / 6;
    hold_x += (cursor_x * cell - hold_x) * .45f;
    hold_y += (cursor_y * cell - hold_y) * .45f;
}

static void step_setup(Input input)
{
    ++setup_age;
    animate();
    unsigned dir = menu_dpad_press(input);
    int old_row = setup_row;
    if (dir & PSP_CTRL_UP) setup_row = (setup_row + ROW_COUNT - 1) % ROW_COUNT;
    if (dir & PSP_CTRL_DOWN) setup_row = (setup_row + 1) % ROW_COUNT;
    if (setup_row != old_row) audio_play(SFX_MENU);
    int change = dir & PSP_CTRL_LEFT ? -1 : dir & PSP_CTRL_RIGHT ? 1 : 0;
    if (change) {
        if (setup_row == ROW_LEVEL) opts.level = (uint8_t)((opts.level + 3 + change) % 3);
        else if (setup_row == ROW_MODE) opts.mode = (uint8_t)((opts.mode + MODE_COUNT + change) % MODE_COUNT);
        else if (setup_row == ROW_BOARD) opts.big ^= 1;
        else if (setup_row == ROW_FEVER) opts.fever ^= 1;
        if (setup_row != ROW_START) {
            audio_play(SFX_MENU);
            /* a little puff of blocks from the changed value */
            burst(368, 92 + setup_row * 30, (int)(next_random() % TONE_COUNT), 6, 1.4f);
        }
    }
    if (input.pressed & PSP_CTRL_CROSS) {
        save_best();
        audio_play(SFX_CONFIRM);
        begin_run();
    }
}

static void step(Input input)
{
    ++frame;
    if (picking) { step_setup(input); return; }
    if (over) {
        ++over_timer;
        animate();
        if (over_timer == 36) audio_play(SFX_NEAR_MISS);
        if (over_timer > 70 && (input.pressed & (PSP_CTRL_CROSS | PSP_CTRL_SQUARE)))
            begin_run();
        return;
    }
    if (input.pressed & PSP_CTRL_START) {
        paused = !paused;
        audio_play(paused ? SFX_PANEL : SFX_CONFIRM);
        return;
    }
    if (paused) return;
    animate();
    if (intro > INTRO_FRAMES / 3 || selected < 0) return;
    if (opts.mode == MODE_RUSH) {
        --time_left;
        if (time_left > 0 && time_left <= 10 * 60 && time_left % 60 == 0) audio_play(SFX_CHECK);
        if (time_left <= 0) {
            time_left = 0;
            audio_play(SFX_NEAR_MISS);
            end_run(END_TIME);
            return;
        }
    }

    unsigned dir = repeat_dpad(input);
    int old_x = cursor_x, old_y = cursor_y;
    if (dir & PSP_CTRL_LEFT) --cursor_x;
    if (dir & PSP_CTRL_RIGHT) ++cursor_x;
    if (dir & PSP_CTRL_UP) --cursor_y;
    if (dir & PSP_CTRL_DOWN) ++cursor_y;
    clamp_cursor();
    if (cursor_x != old_x || cursor_y != old_y) audio_play(SFX_MENU);
    int old = selected;
    if (input.pressed & (PSP_CTRL_RTRIGGER | PSP_CTRL_TRIANGLE)) select_next(selected, 1);
    if (input.pressed & PSP_CTRL_LTRIGGER) select_next(selected, -1);
#ifdef __3DS__
    {
        /* a tap on a piece in the lower screen's hand picks it */
        int tapped = bottom_touch_tap();
        if (tapped >= 0 && tapped < HAND && hand[tapped] >= 0 && !over && !paused) {
            selected = tapped;
            clamp_cursor();
        }
    }
#endif
    if (selected != old) {
        audio_play(SFX_CARD_DRAW);
        /* the new piece lifts out of the hand onto the board */
        hold_x = 278 + selected * 68 - BOARD_X;
        hold_y = 130 - BOARD_Y;
    }
    if (input.pressed & PSP_CTRL_CROSS) place();
}

/* ---- Drawing ---- */

static void block(int x, int y, int size, int tone)
{
    const Color *t = tones[tone];
    if (size < 3) { rect(x, y, size, size, t[0]); return; }
    int edge = size >= 18 ? 4 : size >= 10 ? 2 : 1;
    rect(x, y, size, size, t[0]);
    rect(x, y, size, edge, t[1]);                       /* top */
    rect(x, y + edge, edge, size - edge, t[2]);         /* left */
    rect(x + size - edge, y + edge, edge, size - edge, t[3]); /* right */
    rect(x + edge, y + size - edge, size - 2 * edge, edge, t[4]); /* bottom */
}

static void ring(int x, int y, int w, int h, Color color)
{
    rect(x, y, w, 1, color); /* ring */
    rect(x, y + h - 1, w, 1, color);
    rect(x, y, 1, h, color);
    rect(x + w - 1, y, 1, h, color);
}

static void draw_board(void)
{
    int ox = BOARD_X, oy = BOARD_Y;
    if (shake) { ox += (shake & 2) ? shake / 3 + 1 : -(shake / 3 + 1); oy += (shake & 4) ? 1 : -1; }
    rect(ox - 6, oy - 6, n * cell + 12, n * cell + 12, RGB(12, 16, 32));
    Color frame_color = combo_flash && (combo_flash / 4) & 1 ? RGB(255, 214, 96) : RGB(52, 66, 110);
    rect(ox - 4, oy - 4, n * cell + 8, n * cell + 8, frame_color);
    if (fever) {
        /* Fever: a rainbow runs round the frame */
        int side = n * cell + 8, perimeter = side * 4;
        for (int k = 0; k < 24; ++k) {
            int d = (k * perimeter / 24 + fever_age * 4) % perimeter;
            int fx = d < side ? d : d < 2 * side ? side - 4 : d < 3 * side ? 3 * side - d : 0;
            int fy = d < side ? 0 : d < 2 * side ? d - side : d < 3 * side ? side - 4 : 4 * side - d;
            rect(ox - 4 + (fx > side - 12 ? side - 12 : fx), oy - 4 + (fy > side - 12 ? side - 12 : fy), 12, 4 + (fy && fy < side - 4 ? 8 : 0), tones[k % TONE_COUNT][1]);
        }
    }
    rect(ox - 2, oy - 2, n * cell + 4, n * cell + 4, RGB(16, 22, 42));

    bool fit = selected >= 0 && !over && fits(hand[selected], cursor_x, cursor_y);
    bool lit_row[MAXN] = {0}, lit_col[MAXN] = {0};
    if (fit) {
        uint8_t trial[MAXN][MAXN];
        memcpy(trial, grid, sizeof(trial));
        const Shape *s = &shapes[hand[selected]];
        for (int i = 0; i < s->count; ++i) trial[cursor_y + s->cells[i][1]][cursor_x + s->cells[i][0]] = 1;
        for (int i = 0; i < n; ++i) {
            lit_row[i] = lit_col[i] = true;
            for (int j = 0; j < n; ++j) {
                if (!trial[i][j]) lit_row[i] = false;
                if (!trial[j][i]) lit_col[i] = false;
            }
        }
    }

    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            int px = ox + x * cell, py = oy + y * cell;
            bool lit = lit_row[y] || lit_col[x];
            rect(px + 1, py + 1, cell - 2, cell - 2, (x + y) & 1 ? RGB(26, 34, 60) : RGB(30, 39, 66));
            if (lit && !grid[y][x]) half_tint_rect(px + 1, py + 1, cell - 2, cell - 2, tones[hand_tone[selected]][0]);
            if (grid[y][x]) {
                int tone = grid[y][x] - 1;
                if (lit) tone = hand_tone[selected];
                if (over && over_timer > (n - 1 - y) * 5) tone = TONE_GREY;
                /* a landed block squashes, then settles */
                int p = popped[y][x], grow = p > POP_FRAMES / 2 ? (POP_FRAMES - p) : p;
                grow = grow / 2;
                block(px + 1 - grow, py + 1 - grow, cell - 2 + 2 * grow, tone);
                if (bomb[y][x]) {
                    /* a bomb: dark ball, lit fuse, and its countdown */
                    int r = cell / 2 - 3, bx = px + cell / 2, by = py + cell / 2 + 1;
                    bool danger = bomb[y][x] <= 3;
                    int pulse = danger && (frame / 6) & 1 ? 1 : 0;
                    disk(bx, by, r + pulse, danger ? RGB(150, 30, 40) : RGB(30, 28, 40));
                    disk(bx - r / 3, by - r / 3, r / 3, danger ? RGB(220, 80, 80) : RGB(80, 78, 100));
                    rect(bx + r / 2, by - r - 2, 2, 3, RGB(200, 170, 120));
                    rect(bx + r / 2 - 1 + (int)(frame / 3 % 3), by - r - 5 + (int)(frame / 2 % 2), 2, 2,
                         (frame / 2) & 1 ? RGB(255, 236, 120) : RGB(255, 140, 40));
                    char digits[4];
                    snprintf(digits, sizeof(digits), "%u", bomb[y][x]);
                    label(bx - label_width(1, digits) / 2, by - 4, 1, UI_TEXT, digits);
                }
                if (lit && (frame / 5) & 1) ring(px + 2, py + 2, cell - 4, cell - 4, UI_TEXT);
            }
            if (clear_tone[y][x]) {
                int clock = clear_clock[y][x], tone = clear_tone[y][x] - 1;
                if (clock < 0) {
                    block(px + 1, py + 1, cell - 2, tone);
                } else if (clock < 5) {
                    rect(px + 1, py + 1, cell - 2, cell - 2, UI_TEXT);
                } else {
                    int size = (cell - 2) * (CLEAR_FRAMES - clock) / (CLEAR_FRAMES - 5);
                    int inset = (cell - 2 - size) / 2;
                    if (size > 1) block(px + 1 + inset, py + 1 + inset, size, tone);
                }
            }
            /* the opening wave of colour across the empty board */
            if (intro) {
                int t = INTRO_FRAMES - intro - (x + y) * 2;
                if (t > 0 && t < 22) {
                    int size = t < 11 ? t * 2 : (22 - t) * 2;
                    if (size > cell - 2) size = cell - 2;
                    int inset = (cell - 2 - size) / 2;
                    block(px + 1 + inset, py + 1 + inset, size, (x * 3 + y * 5) % TONE_COUNT);
                }
            }
        }
    }

    /* where the piece will land, then the piece itself gliding over it */
    if (selected >= 0 && !over && intro <= INTRO_FRAMES / 3) {
        const Shape *s = &shapes[hand[selected]];
        int tone = hand_tone[selected];
        float bob = sinf(frame * .15f) * 1.5f;
        for (int i = 0; i < s->count; ++i) {
            int px = ox + (cursor_x + s->cells[i][0]) * cell, py = oy + (cursor_y + s->cells[i][1]) * cell;
            if (fit) ring(px + 1, py + 1, cell - 2, cell - 2, tones[tone][1]);
            else half_tint_rect(px + 1, py + 1, cell - 2, cell - 2, RGB(240, 60, 70));
        }
        for (int i = 0; i < s->count; ++i) {
            int px = ox + (int)hold_x + s->cells[i][0] * cell, py = oy + (int)(hold_y + bob) + s->cells[i][1] * cell;
            rect(px + 4, py + 6, cell - 4, cell - 4, RGB(8, 10, 20)); /* shadow */
            block(px + 1, py - 1, cell - 2, fit ? tone : TONE_GREY);
        }
    }
}

static void draw_hand(void)
{
    const int x0 = 268, y0 = 96, slot_w = 66, slot_h = 72, mini = 11;
    for (int i = 0; i < HAND; ++i) {
        int sx = x0 + i * (slot_w + 2);
        bool focused = i == selected && !over;
        ui_card(sx, y0, slot_w, slot_h, focused);
        if (focused) ring(sx - 1, y0 - 1, slot_w + 2, slot_h + 2, tones[hand_tone[i]][1]);
        if (hand[i] < 0 || hand_age[i] < 0) continue;
        const Shape *s = &shapes[hand[i]];
        int size = mini;
        while (size > 6 && (s->w * size > slot_w - 10 || s->h * size > slot_h - 14)) --size;
        /* new pieces slide in from the right with a little overshoot */
        float t = hand_age[i] >= DEAL_FRAMES ? 1 : hand_age[i] / (float)DEAL_FRAMES;
        float ease = 1 + 2.2f * powf(t - 1, 3) + 1.2f * powf(t - 1, 2);
        int slide = (int)((1 - ease) * 160);
        int bx = sx + (slot_w - s->w * size) / 2 + slide, by = y0 + (slot_h - s->h * size) / 2;
        if (focused) by += (int)(sinf(frame * .15f) * 2);
        bool playable = fits_anywhere(hand[i]);
        for (int c = 0; c < s->count; ++c) {
            int cx = bx + s->cells[c][0] * size, cy = by + s->cells[c][1] * size;
            if (cx + size > WIDTH) continue;
            block(cx, cy, size - 1, playable ? hand_tone[i] : TONE_GREY);
        }
    }
}

#ifdef __3DS__
/* The 3DS's lower screen: the hand, large, to tap a piece from, over the
 * score, best and lines. */
static void blocks_bottom_panel(int top, int bottom)
{
    char text[24];
    snprintf(text, sizeof(text), "%u", shown_score);
    label(16, top + 6, 1, UI_MUTED, "Score");
    label(16, top + 18, 2, UI_TEXT, text);
    snprintf(text, sizeof(text), "%u", best > score ? best : score);
    label(140, top + 6, 1, UI_MUTED, "Best");
    label(140, top + 18, 2, RGB(255, 214, 96), text);
    snprintf(text, sizeof(text), "%u", lines_total);
    label(240, top + 6, 1, UI_MUTED, "Lines");
    label(240, top + 18, 2, UI_TEXT, text);
    const int slot_w = 96, gap = (BOTTOM_W - HAND * slot_w) / (HAND + 1);
    int y0 = top + 42, slot_h = bottom - y0 - 2;
    if (slot_h > 90) slot_h = 90;
    for (int i = 0; i < HAND; ++i) {
        int sx = gap + i * (slot_w + gap);
        bool focused = i == selected && !over;
        ui_card(sx, y0, slot_w, slot_h, focused);
        if (focused) ring(sx - 1, y0 - 1, slot_w + 2, slot_h + 2, tones[hand_tone[i]][1]);
        bottom_touch_zone(sx, y0, slot_w, slot_h, i);
        if (hand[i] < 0 || hand_age[i] < 0) continue;
        const Shape *s = &shapes[hand[i]];
        int size = 16;
        while (size > 6 && (s->w * size > slot_w - 12 || s->h * size > slot_h - 12)) --size;
        int bx = sx + (slot_w - s->w * size) / 2, by = y0 + (slot_h - s->h * size) / 2;
        bool playable = fits_anywhere(hand[i]);
        for (int c = 0; c < s->count; ++c)
            block(bx + s->cells[c][0] * size, by + s->cells[c][1] * size, size - 1, playable ? hand_tone[i] : TONE_GREY);
    }
}
#endif

static void draw_side(void)
{
    char text[32];
    label(268, 34, 1, UI_MUTED, "Score");
    snprintf(text, sizeof(text), "%u", shown_score);
    label(268, 46, 3, shown_score < score ? RGB(255, 236, 170) : UI_TEXT, text);
    snprintf(text, sizeof(text), "%u", best > score ? best : score);
    int bx = 462 - label_width(2, text);
    label(bx, 30, 2, RGB(255, 214, 96), text);
    /* a little crown before the best score */
    Color gold = RGB(255, 200, 60);
    int cx = bx - 20, cy = 33;
    rect(cx, cy + 4, 14, 6, gold);
    rect(cx, cy, 2, 4, gold); rect(cx + 6, cy - 1, 2, 5, gold); rect(cx + 12, cy, 2, 4, gold);
    rect(cx + 2, cy + 6, 10, 1, RGB(200, 130, 30));
    if (combo > 1) {
        snprintf(text, sizeof(text), "Combo %u", combo);
        int scale = combo_flash > 20 ? 2 : 1;
        label(462 - label_width(scale, text), scale == 2 ? 54 : 58, scale, RGB(140, 236, 200), text);
        /* the moves left before the combo breaks */
        for (unsigned i = 0; i < HAND; ++i)
            rect(462 - 3 * 10 + (int)i * 10, 76, 8, 3, i < HAND - since_clear ? RGB(140, 236, 200) : UI_BORDER);
    }
    if (fever) {
        Color hot = tones[(fever_age / 4) % TONE_COUNT][1];
        label(268, 82, 1, hot, "FEVER  x2");
    }
    label(268, 180, 1, UI_MUTED, "Lines");
    snprintf(text, sizeof(text), "%u", lines_total);
    label(268, 192, 2, UI_TEXT, text);
    if (opts.mode == MODE_RUSH) {
        /* the clock, with a bar that runs down and turns red at the end */
        int seconds = (time_shown + 59) / 60;
        bool low = time_left <= 10 * 60;
        snprintf(text, sizeof(text), "%d:%02d", seconds / 60, seconds % 60);
        label(370, 180, 1, UI_MUTED, "Time");
        int scale = low && (frame / 15) & 1 ? 3 : 2;
        label(370, scale == 3 ? 189 : 192, scale, low ? RGB(255, 110, 110) : UI_TEXT, text);
        rect(268, 216, 194, 6, RGB(16, 22, 42));
        int fill = 194 * time_shown / (120 * 60);
        rect(268, 216, fill, 6, low ? RGB(240, 70, 80) : RGB(120, 210, 255));
        rect(268, 216, fill, 2, low ? RGB(255, 150, 150) : RGB(200, 240, 255));
    } else if (opts.mode == MODE_BOMBS) {
        int count = 0;
        for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) if (bomb[y][x]) ++count;
        snprintf(text, sizeof(text), "%d", count);
        label(370, 180, 1, UI_MUTED, "Bombs");
        label(370, 192, 2, count ? RGB(255, 140, 90) : UI_TEXT, text);
    }
}

static void draw_effects(void)
{
    for (int i = 0; i < SHARD_COUNT; ++i) {
        const Shard *s = &shards[i];
        if (!s->life) continue;
        int size = s->life < 8 ? 1 + s->size * s->life / 8 : s->size;
        if (s->y < 0 || s->y + size > 242 || s->x < 0 || s->x + size > WIDTH) continue; /* keep off the controls bar */
        rect((int)s->x, (int)s->y, size, size, s->color);
    }
    for (int i = 0; i < 6; ++i) {
        const Popup *p = &popups[i];
        if (!p->life) continue;
        int w = label_width(2, p->text);
        label((int)p->x - w / 2 + 1, (int)p->y + 1, 2, RGB(10, 12, 20), p->text);
        label((int)p->x - w / 2, (int)p->y, 2, p->life > 46 && (p->life & 2) ? UI_TEXT : p->color, p->text);
    }
    if (banner_timer) {
        /* the praise word drops in big over the board, then fades upward */
        int age = 60 - banner_timer;
        int scale = age < 6 ? 4 : 3;
        int y = BOARD_Y + n * cell / 2 - 14 - (age > 40 ? (age - 40) : 0);
        int cx = BOARD_X + n * cell / 2, w = label_width(scale, banner);
        Color shimmer = (age / 3) & 1 ? RGB(255, 236, 140) : RGB(255, 196, 80);
        label(cx - w / 2 + 2, y + 2, scale, RGB(30, 16, 40), banner);
        label(cx - w / 2, y, scale, shimmer, banner);
    }
}

static const char *end_text(void)
{
    return end_reason == END_TIME ? "Time's up!" : end_reason == END_BOMB ? "Boom!" : "No more space";
}

static const char *const level_names[] = {"Easy", "Normal", "Hard"};
static const char *const mode_names[] = {"Classic", "Rush", "Bombs"};

static void draw_title(int cx, int y)
{
    /* each letter its own block colour, bobbing in a wave */
    static const char title[] = "Blockburst";
    int width = plain_label_width(3, title), x = cx - width / 2;
    for (int i = 0; title[i]; ++i) {
        char letter[2] = {title[i], 0};
        int drop = setup_age < 20 + i * 3 ? (20 + i * 3 - setup_age) * 6 : 0;
        int bob = (int)(sinf(frame * .1f + i * .6f) * 2.5f);
        label_face(UI_FONT_NORMAL, x + 2, y + bob - drop + 2, 3, RGB(16, 10, 30), letter);
        label_face(UI_FONT_NORMAL, x, y + bob - drop, 3, tones[i % TONE_COUNT][1], letter);
        x += plain_label_width(3, letter);
    }
}

static void draw_setup(void)
{
    /* blocks raining behind the menu */
    for (int i = 0; i < 14; ++i) {
        int size = 8 + i % 4 * 3;
        int x = i & 1 ? 4 + (i * 13) % (50 - size) : 428 + (i * 17) % (48 - size);
        int y = (int)(frame * (.6f + (i % 5) * .2f) + i * 41) % (HEIGHT + 40) - 20;
        if (y < 0 || y + size > 242) continue;
        if (x + size > 56 && x < 424) continue; /* only in the margins, never behind the menu text */
        block(x, y, size, i % TONE_COUNT);
    }
    half_tint_rect(60, 8, 360, 232, RGB(8, 10, 24));
    draw_title(WIDTH / 2, 18);
    static const char *const level_info[] = {
        "Smaller pieces, and every hand has a fit", "The standard rules",
        "Bigger pieces, and combos break sooner"};
    static const char *const mode_info[] = {
        "Place pieces until there is no more space", "Race the clock; every line adds time",
        "Clear bombs out before their count hits 0"};
    const char *names[ROW_COUNT] = {"Difficulty", "Mode", "Board", "Fever", NULL};
    const char *values[ROW_COUNT] = {level_names[opts.level], mode_names[opts.mode],
                                     opts.big ? "10 x 10" : "8 x 8", opts.fever ? "On" : "Off", NULL};
    const char *info = setup_row == ROW_LEVEL ? level_info[opts.level]
                     : setup_row == ROW_MODE ? mode_info[opts.mode]
                     : setup_row == ROW_BOARD ? (opts.big ? "A roomier board for longer runs" : "The classic board")
                     : setup_row == ROW_FEVER ? "Combo 5 doubles points until it breaks"
                     : "Good luck!";
    for (int r = 0; r < ROW_COUNT; ++r) {
        /* rows slide in from the side, one after another */
        int slide = setup_age < 10 + r * 4 ? (10 + r * 4 - setup_age) * 24 : 0;
        int y = 62 + r * 30, x = 80 + slide;
        bool focused = r == setup_row;
        if (r == ROW_START) {
            int pulse = focused ? (int)(sinf(frame * .2f) * 2) : 0;
            ui_card(x + 80 - pulse, y, 160 + 2 * pulse, 26, focused);
            if (focused) ring(x + 79 - pulse, y - 1, 162 + 2 * pulse, 28, tones[(frame / 8) % TONE_COUNT][1]);
            ui_center(x + 160, y + 5, 2, focused ? UI_TEXT : UI_MUTED, "Play");
            continue;
        }
        ui_card(x, y, 320, 26, focused);
        label(x + 14, y + 9, 1, focused ? UI_TEXT : UI_MUTED, names[r]);
        int vx = x + 248, vw = label_width(1, values[r]);
        label(vx - vw / 2, y + 9, 1, focused ? RGB(255, 214, 96) : UI_TEXT, values[r]);
        if (focused) {
            int nudge = (frame / 10) & 1;
            label(vx - 56 - nudge, y + 9, 1, UI_ACCENT, "<");
            label(vx + 50 + nudge, y + 9, 1, UI_ACCENT, ">");
        }
    }
    ui_center(WIDTH / 2, 216, 1, UI_MUTED, info);
    char text[40];
    snprintf(text, sizeof(text), "Best in %s %s: %u", mode_names[opts.mode], opts.big ? "10x10" : "8x8",
             bests[opts.mode][opts.big]);
    ui_center(WIDTH / 2, 230, 1, RGB(255, 214, 96), text);
    control_guide(250, (const ControlHint[]){
        {BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_DPAD_HORIZONTAL, "Change"},
        {BUTTON_CONFIRM, "Play"}, {BUTTON_BACK, "Back"}
    }, 4);
}

static void draw(MenuAction focus)
{
    gpu_begin();
    for (int y = 0; y < HEIGHT; y += 8) {
        int t = y * 12 / HEIGHT;
        rect(0, y, WIDTH, 8, RGB(26 - t, 22 + t, 52 - t));
    }
    /* big faint squares drifting up the backdrop */
    for (int i = 0; i < 7; ++i) {
        int size = 18 + (i * 13) % 30;
        int x = (i * 71 + 30) % WIDTH, y = HEIGHT - (int)((frame * (.2f + i * .05f)) + i * 53) % (HEIGHT + 60);
        if (y < 0 || y + size > 242) continue;
        half_tint_rect(x, y, size, size, RGB(50, 44, 96));
    }
    if (picking) {
        draw_setup();
        draw_effects();
        return;
    }
    if (fever) half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(90, 30, 60));
    label(268, 12, 1, UI_ACCENT, "Blockburst");
    char tag[32];
    snprintf(tag, sizeof(tag), "%s  %s", mode_names[opts.mode], level_names[opts.level]);
    label(462 - label_width(1, tag), 12, 1, UI_MUTED, tag);
    draw_board();
    draw_side();
    draw_hand();
#ifdef __3DS__
    if (!paused && !over) bottom_screen_panel(blocks_bottom_panel);
#endif
    draw_effects();
    if (flash) half_tint_rect(0, 0, WIDTH, HEIGHT, flash > 8 ? UI_TEXT : RGB(255, 170, 90));
    if (!paused && !over) {
        control_guide(250, (const ControlHint[]){
            {BUTTON_DPAD, "Move"}, {BUTTON_CONFIRM, "Place"}, {BUTTON_R, "Next piece"}, {BUTTON_START, "Pause"}
        }, 4);
    }
    if (paused || (over && over_timer > 70)) {
        char detail[64];
        snprintf(detail, sizeof(detail), "Score %u   Best %u\nLines %u", score, best, lines_total);
        ui_menu_primary = over ? "Play again" : NULL;
        ui_game_menu("Blockburst", paused ? "Paused" : new_best ? "New best!" : end_text(),
                     paused ? NULL : detail, paused, false, focus);
        ui_menu_primary = NULL;
    } else if (over && over_timer > 30) {
        int cx = BOARD_X + n * cell / 2, y = BOARD_Y + n * cell / 2 - 10;
        int w = label_width(2, end_text());
        rect(cx - w / 2 - 10, y - 6, w + 20, 28, RGB(12, 14, 26));
        rect(cx - w / 2 - 10, y - 6, w + 20, 2, RGB(240, 80, 90));
        label(cx - w / 2, y, 2, UI_TEXT, end_text());
    }
}

static bool pause_menu_open(void) { return paused && !over; }
static bool run_ended(void) { return over && over_timer > 70; }
static bool setup_menu_open(void) { return picking; }

/* ---- Save states ----
 * The board, the hand, the run's score and timers, and its options.
 * Left out: the best scores (blocks.dat keeps those, and a load must never
 * lower them) and the colour tones (constant, made by prepare()). */
static const SaveRegion save_regions[] = {
    SAVE_REGION(n), SAVE_REGION(cell), SAVE_REGION(shapes), SAVE_REGION(total_weight), SAVE_REGION(grid),
    SAVE_REGION(clear_tone), SAVE_REGION(clear_clock), SAVE_REGION(popped), SAVE_REGION(hand),
    SAVE_REGION(hand_tone), SAVE_REGION(hand_age), SAVE_REGION(selected), SAVE_REGION(cursor_x),
    SAVE_REGION(cursor_y), SAVE_REGION(hold_x), SAVE_REGION(hold_y), SAVE_REGION(score),
    SAVE_REGION(shown_score), SAVE_REGION(combo), SAVE_REGION(since_clear), SAVE_REGION(lines_total),
    SAVE_REGION(opts), SAVE_REGION(picking), SAVE_REGION(setup_row), SAVE_REGION(setup_age),
    SAVE_REGION(time_left), SAVE_REGION(time_shown), SAVE_REGION(end_reason), SAVE_REGION(flash),
    SAVE_REGION(bomb), SAVE_REGION(placements), SAVE_REGION(fever), SAVE_REGION(fever_age),
    SAVE_REGION(paused), SAVE_REGION(over), SAVE_REGION(new_best), SAVE_REGION(over_timer),
    SAVE_REGION(shake), SAVE_REGION(intro), SAVE_REGION(combo_flash), SAVE_REGION(banner_timer),
    SAVE_REGION(banner), SAVE_REGION(rng), SAVE_REGION(frame), SAVE_REGION(held_frames),
    SAVE_REGION(held_dir), SAVE_REGION(popups), SAVE_REGION(shards), SAVE_REGION(next_shard),
};

static void save_after_load(void)
{
    if (opts.mode >= MODE_COUNT) opts.mode = MODE_CLASSIC;
    opts.big &= 1;
    n = opts.big ? 10 : 8;
    cell = opts.big ? 20 : 26;
    best = bests[opts.mode][opts.big];
    banner[sizeof(banner) - 1] = 0;
    audio_music(MUSIC_PARTY);
}

static void save_describe(char *name, char *detail)
{
    static const char *const modes[MODE_COUNT] = {"Classic", "Rush", "Bombs"};
    snprintf(name, 24, "Blockburst");
    snprintf(detail, 40, "Score %u  %s  %dx%d", score, modes[opts.mode % MODE_COUNT], n, n);
}

static const SaveHooks save_hooks = {
    .version = 1, .regions = save_regions, .count = sizeof(save_regions) / sizeof(save_regions[0]),
    .after_load = save_after_load, .describe = save_describe,
};

const Game blocks_game = {"gridpop", "Block puzzle", start, step, draw,
                          pause_menu_open, run_ended, setup_menu_open, &save_hooks};

/* The launcher cover: the Blockburst logo art. */
#include "blocks_cover_art.h"
const Color *blocks_cover(void)
{
    return blocks_cover_art;
}
