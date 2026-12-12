#include "gem_game.h"

#include "audio.h"
#include "gem_rules.h"
#include <errno.h>
#include <math.h>
#include <pspctrl.h>
#include <pspkernel.h>
#include <psprtc.h>
#include <stdio.h>
#include <string.h>
#ifdef __3DS__
#include "platform_3ds.h"
#endif

typedef enum { SURVEY, ORBIT, SURGE, DAILY, ZEN, MODE_COUNT } Mode;
typedef enum { DEAL, REST, SWAP, RETURN, FLASH, FALL, FINISHED } Phase;
enum { SWAP_FRAMES = 9, FLASH_FRAMES = 16, FALL_FRAMES = 16, DEAL_FRAMES = 22, GEM_TAP = 500, MODE_TAP = 570 };
static const char *const names[] = {"Survey", "Orbit", "Gem Rush", "Daily Puzzle", "Zen"};
static const char *const rules[] = {
    "Reach the score target before you run out of moves. Continue to the next sector when you clear it.",
    "Gravity turns after each successful swap. Score as much as you can in 30 moves.",
    "Score as much as you can in 90 seconds. Cascades build a score multiplier.",
    "Play the same starting board for today's date. You have 24 moves.",
    "Play without a clock or move limit."
};
static const Color gems[] = {
    0, RGB(250, 93, 108), RGB(93, 193, 250), RGB(255, 196, 82),
    RGB(89, 230, 158), RGB(198, 133, 255), RGB(254, 134, 206)
};
static const uint8_t gem_sides[] = {0, 4, 6, 3, 5, 8, 4};
static const float tau = 6.28318530718f;

typedef struct {
    GemBoard board;
    GemMatches matches;
    uint32_t score, clock, date, seed;
    uint16_t moves, stage;
    uint8_t mode, gravity, phase, frame, combo, peak, swap_a, swap_b;
    uint8_t distance[GEM_CELLS];
} Run;
static Run run;
typedef struct { uint32_t magic, best[MODE_COUNT], daily_date, daily_best; } Records;
static Records records;
static const uint32_t records_magic = 0x47450001u;
static unsigned mode_choice;
static uint32_t seed_stream, tick, picker_date;
static bool picking, paused, perspective = true;
static int cursor, selected, hint_a, hint_b;
static unsigned hint_frames;

static uint32_t local_date(void)
{
    ScePspDateTime clock;
    if (sceRtcGetCurrentClockLocalTime(&clock) < 0) return 20000101;
    return (uint32_t)clock.year * 10000u + clock.month * 100u + clock.day;
}

static bool read_record_file(const char *path, Records *out)
{
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    Records loaded;
    bool ok = fread(&loaded, sizeof(loaded), 1, file) == 1 && loaded.magic == records_magic;
    if (ok) *out = loaded;
    fclose(file);
    return ok;
}

static void read_records(void)
{
    if (!read_record_file("gems.dat", &records) && !read_record_file("gems.bak", &records))
        memset(&records, 0, sizeof(records));
    records.magic = records_magic;
}

static void set_record(void)
{
    Records next = records;
    uint32_t *best = &next.best[run.mode];
    if (run.mode == DAILY) {
        if (run.date != local_date()) return;
        if (next.daily_date != run.date) {
            next.daily_date = run.date;
            next.daily_best = 0;
        }
        best = &next.daily_best;
    }
    if (run.score <= *best) return;
    FILE *file = fopen("gems.tmp", "wb");
    if (!file) return;
    *best = run.score;
    bool ok = fwrite(&next, sizeof(next), 1, file) == 1;
    ok = fclose(file) == 0 && ok;
    if (ok) {
        bool replaced = rename("gems.tmp", "gems.dat") == 0;
        if (!replaced) {
            Records primary;
            if (read_record_file("gems.dat", &primary)) {
                if ((remove("gems.bak") == 0 || errno == ENOENT) && rename("gems.dat", "gems.bak") == 0) {
                    replaced = rename("gems.tmp", "gems.dat") == 0;
                    if (!replaced) rename("gems.bak", "gems.dat");
                }
            } else if (remove("gems.dat") == 0 || errno == ENOENT) {
                /* Keep a valid backup until the replacement is safely installed. */
                replaced = rename("gems.tmp", "gems.dat") == 0;
            }
        }
        if (replaced) {
            records = next;
            remove("gems.bak");
            return;
        }
    }
    remove("gems.tmp");
}

static unsigned target(void)
{
    unsigned step = run.stage < 18 ? run.stage : 18;
    return 800 + step * 225;
}

static void begin(unsigned mode, unsigned stage, uint32_t date)
{
    seed_stream = seed_stream * 1664525u + 1013904223u;
    if (mode == DAILY && !date) date = local_date();
    uint32_t seed = mode == DAILY ? (date ^ 0x324f92c1u) * 2654435761u : seed_stream;
    run = (Run){.mode = (uint8_t)mode, .phase = DEAL, .stage = (uint16_t)stage, .date = date,
                .clock = 90000000, .seed = seed,
                .moves = mode == ORBIT ? 30 : mode == DAILY ? 24 : 22};
    run.board.seed = run.seed;
    gem_generate(&run.board);
    cursor = GEM_SIDE * 4 + 3;
    selected = hint_a = hint_b = -1;
    hint_frames = 0;
    tick = sceKernelGetSystemTimeLow();
    picking = paused = false;
    audio_music(MUSIC_PATHS);
}

static void start(uint32_t seed, Difficulty difficulty)
{
    (void)difficulty;
    seed_stream = seed;
    read_records();
    picking = true;
    picker_date = local_date();
    paused = false;
    audio_music(MUSIC_PATHS);
}

static bool is_paused(void) { return paused; }
static bool is_ended(void) { return !picking && run.phase == FINISHED; }
static bool is_picking(void) { return picking; }

static bool goal_met(void) { return run.mode == SURVEY && run.score >= target(); }

static void settle(void)
{
    if (goal_met() || ((run.mode == SURVEY || run.mode == ORBIT || run.mode == DAILY) && !run.moves) ||
        (run.mode == SURGE && !run.clock)) {
        run.phase = FINISHED;
        set_record();
        audio_play((run.mode == SURVEY ? goal_met() : run.score > 0) ? SFX_BOARD_WIN : SFX_LOSS);
    } else if (!gem_hint(&run.board, NULL, NULL)) {
        gem_generate(&run.board);
        run.phase = DEAL;
        audio_play(SFX_SPARK);
    } else run.phase = REST;
    run.frame = 0;
}

static void score_match(void)
{
    if (run.combo < 99) ++run.combo;
    if (run.combo > run.peak) run.peak = run.combo;
    unsigned bonus = 0;
    for (int i = 0; i < GEM_CELLS; ++i) {
        if ((run.matches.clear >> i & 1) && run.board.cells[i].power) bonus += 35;
        if (run.matches.power[i]) bonus += 20;
    }
    uint32_t gain = (run.matches.count * 15 + bonus) * run.combo;
    run.score = UINT32_MAX - run.score < gain ? UINT32_MAX : run.score + gain;
    run.phase = FLASH;
    run.frame = 0;
    audio_play(run.combo > 1 || bonus ? SFX_SPARK : SFX_POP);
}

static void step_animation(void)
{
    unsigned frame = ++run.frame;
    if (run.phase == DEAL && frame >= DEAL_FRAMES) {
        settle();
    } else if (run.phase == SWAP && frame >= SWAP_FRAMES) {
        gem_swap(&run.board, run.swap_a, run.swap_b);
        run.matches = gem_matches(&run.board, run.swap_b, run.swap_a);
        if (!run.matches.count) {
            run.phase = RETURN;
            run.frame = 0;
            audio_play(SFX_CANCEL);
            return;
        }
        if (run.mode == ORBIT) run.gravity = (run.gravity + 1) % 4;
        if (run.moves) --run.moves;
        run.combo = 0;
        score_match();
    } else if (run.phase == RETURN && frame >= SWAP_FRAMES) {
        gem_swap(&run.board, run.swap_a, run.swap_b);
        settle();
    } else if (run.phase == FLASH && frame >= FLASH_FRAMES) {
        gem_collapse(&run.board, &run.matches, (GemGravity)run.gravity, run.distance);
        run.phase = FALL;
        run.frame = 0;
    } else if (run.phase == FALL && frame >= FALL_FRAMES) {
        run.matches = gem_matches(&run.board, -1, -1);
        if (run.matches.count) score_match();
        else settle();
    }
}

static void pick(int at)
{
    if (selected == at) {
        selected = -1;
    } else if (gem_adjacent(selected, at)) {
        run.swap_a = (uint8_t)selected;
        run.swap_b = (uint8_t)at;
        run.phase = SWAP;
        run.frame = 0;
        selected = -1;
        hint_frames = 0;
        audio_play(SFX_MENU);
    } else {
        selected = at;
        audio_play(SFX_MENU);
    }
}

static void step(Input input)
{
    unsigned key = input.pressed;
    uint32_t now = sceKernelGetSystemTimeLow(), elapsed = now - tick;
    tick = now;
#ifdef __3DS__
    int tapped = bottom_touch_tap();
#endif
    if (picking) {
#ifdef __3DS__
        if (tapped >= MODE_TAP && tapped < MODE_TAP + MODE_COUNT) {
            begin((unsigned)(tapped - MODE_TAP), 0, 0);
            return;
        }
#endif
        if (key & PSP_CTRL_UP) mode_choice = (mode_choice + MODE_COUNT - 1) % MODE_COUNT;
        else if (key & PSP_CTRL_DOWN) mode_choice = (mode_choice + 1) % MODE_COUNT;
        if (key & PSP_CTRL_CROSS) begin(mode_choice, 0, 0);
        return;
    }
    if (is_ended()) {
        if (key & PSP_CTRL_CROSS) begin(run.mode, run.stage + (goal_met() && run.stage < UINT16_MAX), 0);
        else if (key & PSP_CTRL_LTRIGGER) { mode_choice = run.mode; picker_date = local_date(); picking = true; }
        return;
    }
    if (key & PSP_CTRL_START) { paused = !paused; if (paused) set_record(); return; }
    if (paused) return;
    if (key & PSP_CTRL_RTRIGGER) perspective = !perspective;
    if (key & PSP_CTRL_LTRIGGER) {
        set_record();
        mode_choice = run.mode;
        picker_date = local_date();
        picking = true;
        return;
    }
    if (run.mode == SURGE && run.phase != DEAL)
        run.clock = elapsed < run.clock ? run.clock - elapsed : 0;
    if (hint_frames) --hint_frames;
    if (run.phase != REST) { step_animation(); return; }
    if (run.mode == SURGE && !run.clock) { settle(); return; }
    if (key & PSP_CTRL_SQUARE) {
        if (gem_hint(&run.board, &hint_a, &hint_b)) { hint_frames = 120; audio_play(SFX_MENU); }
        return;
    }
#ifdef __3DS__
    if (tapped >= GEM_TAP && tapped < GEM_TAP + GEM_CELLS) {
        cursor = tapped - GEM_TAP;
        pick(cursor);
        return;
    }
#endif
    if ((key & PSP_CTRL_LEFT) && cursor % GEM_SIDE) --cursor;
    else if ((key & PSP_CTRL_RIGHT) && cursor % GEM_SIDE < GEM_SIDE - 1) ++cursor;
    else if ((key & PSP_CTRL_UP) && cursor >= GEM_SIDE) cursor -= GEM_SIDE;
    else if ((key & PSP_CTRL_DOWN) && cursor < GEM_CELLS - GEM_SIDE) cursor += GEM_SIDE;
    if (key & PSP_CTRL_CROSS) pick(cursor);
    else if (key & PSP_CTRL_CIRCLE) selected = -1;
}

static Color shade(Color color, unsigned weight)
{
    unsigned r = (color & 31) * weight / 100, g = (color >> 5 & 63) * weight / 100, b = (color >> 11) * weight / 100;
    return (Color)((r > 31 ? 31 : r) | (g > 63 ? 63 : g) << 5 | (b > 31 ? 31 : b) << 11);
}

static DrawTriangle mesh[GEM_CELLS * 48] __attribute__((aligned(16)));
static unsigned triangles;

static void tri(DrawPoint a, DrawPoint b, DrawPoint c, Color color)
{
    if (triangles < sizeof(mesh) / sizeof(mesh[0]))
        mesh[triangles++] = (DrawTriangle){{draw_vertex(a, color), draw_vertex(b, color), draw_vertex(c, color)}};
}

static void gem_shape(float x, float y, float size, unsigned color, bool raised)
{
    unsigned sides = gem_sides[color];
    DrawPoint top[8], bottom[8], inset[8];
    static DrawPoint unit[GEM_COLORS + 1][8];
    static bool ready;
    if (!ready) {
        for (unsigned c = 1; c <= GEM_COLORS; ++c)
            for (unsigned i = 0; i < gem_sides[c]; ++i) {
                float angle = i * tau / gem_sides[c] + (c == 6 ? tau / 8 : 0);
                unit[c][i] = (DrawPoint){cosf(angle), sinf(angle)};
            }
        ready = true;
    }
    Color tone = gems[color];
    for (unsigned i = 0; i < sides; ++i) {
        float dx = unit[color][i].x * size, dy = unit[color][i].y * size * (raised ? .80f : 1);
        top[i] = (DrawPoint){x + dx, y + dy};
        bottom[i] = (DrawPoint){x + dx, y + dy + size * .30f};
        inset[i] = (DrawPoint){x + dx * .56f - size * .10f, y + dy * .56f - size * .13f};
    }
    if (!raised) {
        DrawPoint center = {x - size * .10f, y - size * .13f};
        for (unsigned i = 0; i < sides; ++i)
            tri(top[i], top[(i + 1) % sides], center, shade(tone, (i * 6 / sides) * 14 + 65));
        return;
    }
    {
        for (unsigned i = 0; i < sides; ++i) {
            unsigned j = (i + 1) % sides;
            if (top[j].x > top[i].x) continue;
            Color edge = shade(tone, 39 + i * 5);
            tri(top[i], bottom[i], top[j], edge);
            tri(top[j], bottom[i], bottom[j], edge);
        }
    }
    for (unsigned i = 0; i < sides; ++i) {
        unsigned j = (i + 1) % sides;
        unsigned light = (i * 6 / sides) * 14 + 60;
        tri(top[i], top[j], inset[i], shade(tone, light));
        tri(top[j], inset[j], inset[i], shade(tone, light + 16));
        tri(inset[i], inset[j], (DrawPoint){x - size * .10f, y - size * .13f}, shade(tone, 110));
    }
}

void gem_cover(int x, int y, int width, int height, bool focused)
{
    ui_card(x, y, width, height, focused);
    rect(x + 2, y + 2, width - 4, height - 4, RGB(15, 26, 53));
    triangles = 0;
    if (width < 105) {
        float size = height * .19f;
        gem_shape(x + width * .37f, y + height * .37f, size, 4, true);
        gem_shape(x + width * .59f, y + height * .29f, size, 5, true);
        gem_shape(x + width * .70f, y + height * .44f, size, 3, true);
        gpu_triangles(&(DrawTriangleBatch){mesh, triangles, BATCH_SOLID}, 1);
        const char *name = "Bedazzled";
        int text_width = label_width(1, name);
        int text_x = text_width <= width - 10 ? x + (width - text_width) / 2 : x + 5;
        ui_label_fit(text_x, y + height - 16, x + width - 5 - text_x, UI_TEXT, name);
    } else {
        float size = height * .24f;
        gem_shape(x + width * .71f, y + height * .29f, size, 4, true);
        gem_shape(x + width * .86f, y + height * .53f, size, 5, true);
        gem_shape(x + width * .67f, y + height * .70f, size, 3, true);
        gpu_triangles(&(DrawTriangleBatch){mesh, triangles, BATCH_SOLID}, 1);
        ui_label_fit(x + 8, y + height / 2 - 6, width * 3 / 5 - 12, UI_TEXT, "Bedazzled");
    }
}

static void draw_grid(int left, int top, int cell, bool raised)
{
    int edge = GEM_SIDE * cell;
    rect(left - 3, top - 3, edge + 6, edge + 6, RGB(58, 74, 108));
    for (int at = 0; at < GEM_CELLS; ++at) {
        int x = left + at % GEM_SIDE * cell, y = top + at / GEM_SIDE * cell;
        rect(x, y, cell - 1, cell - 1, (at % GEM_SIDE + at / GEM_SIDE) % 2 ? RGB(28, 42, 68) : RGB(33, 48, 76));
    }
    triangles = 0;
    int dx[] = {0, 1, 0, -1}, dy[] = {-1, 0, 1, 0};
    float progress = run.phase == FALL ? (float)run.frame / FALL_FRAMES :
                     (float)run.frame / SWAP_FRAMES;
    for (int at = 0; at < GEM_CELLS; ++at) {
        Gem gem = run.board.cells[at];
        if (!gem.color || gem.color > GEM_COLORS) continue;
        float x = left + (at % GEM_SIDE + .5f) * cell, y = top + (at / GEM_SIDE + .5f) * cell;
        float size = cell * .39f;
        if ((run.phase == SWAP || run.phase == RETURN) && (at == run.swap_a || at == run.swap_b)) {
            int to = at == run.swap_a ? run.swap_b : run.swap_a;
            x += (to % GEM_SIDE - at % GEM_SIDE) * cell * progress;
            y += (to / GEM_SIDE - at / GEM_SIDE) * cell * progress;
            y -= sinf(progress * tau / 2) * (at == run.swap_a ? 3 : -3);
        } else if (run.phase == FALL) {
            float lift = (1 - progress * progress) * run.distance[at] * cell;
            x += lift * dx[run.gravity];
            y += lift * dy[run.gravity];
            if (x < left + size || x > left + edge - size || y < top + size || y > top + edge - size) continue;
        } else if (run.phase == DEAL) {
            float growth = (run.frame - (at / GEM_SIDE + at % GEM_SIDE) * .7f) / 10;
            if (growth <= 0) continue;
            size *= growth < 1 ? growth : 1;
        } else if (run.phase == FLASH && (run.matches.clear >> at & 1)) {
            float flash = (float)run.frame / FLASH_FRAMES;
            size *= 1 + sinf(flash * tau / 2) * .30f - flash * .44f;
        }
        if (raised) disk((int)x + 1, (int)y + (int)(size * .45f), (int)size, RGB(16, 23, 44));
        gem_shape(x, y - (raised ? size * .14f : 0), size, gem.color, raised);
        if (gem.power) {
            float bar = size * .49f, thick = size * .13f;
            if (gem.power != GEM_COLUMN) {
                DrawPoint a = {x-bar, y-thick}, b = {x+bar,y-thick}, c = {x+bar,y+thick}, d = {x-bar,y+thick};
                tri(a,b,c,UI_TEXT); tri(a,c,d,UI_TEXT);
            }
            if (gem.power != GEM_ROW) {
                DrawPoint a = {x-thick,y-bar}, b = {x+thick,y-bar}, c = {x+thick,y+bar}, d = {x-thick,y+bar};
                tri(a,b,c,UI_TEXT); tri(a,c,d,UI_TEXT);
            }
        }
    }
    gpu_triangles(&(DrawTriangleBatch){mesh, triangles, BATCH_SOLID}, 1);
    if (run.phase == FLASH) {
        static DrawPoint spark[GEM_CELLS][5];
        static bool ready;
        if (!ready) {
            for (int i = 0; i < GEM_CELLS; ++i)
                for (int k = 0; k < 5; ++k) {
                    float angle = k * tau / 5 + i;
                    spark[i][k] = (DrawPoint){cosf(angle), sinf(angle)};
                }
            ready = true;
        }
        float t = (float)run.frame / FLASH_FRAMES;
        for (int i = 0; i < GEM_CELLS; ++i) {
            if (!(run.matches.clear >> i & 1)) continue;
            int x = left + i % GEM_SIDE * cell + cell / 2, y = top + i / GEM_SIDE * cell + cell / 2;
            Color color = shade(gems[run.board.cells[i].color], (unsigned)(145 - 65 * t));
            for (int k = 0; k < 5; ++k) {
                disk(x + (int)(spark[i][k].x * t * cell), y + (int)(spark[i][k].y * t * cell), t < .5f ? 2 : 1, color);
            }
        }
    }
    if (run.phase == REST) {
        if (hint_frames) {
            outline(left + hint_a % GEM_SIDE * cell, top + hint_a / GEM_SIDE * cell, cell-1, cell-1, UI_ACCENT);
            outline(left + hint_b % GEM_SIDE * cell, top + hint_b / GEM_SIDE * cell, cell-1, cell-1, UI_ACCENT);
        }
        int x = left + cursor % GEM_SIDE * cell, y = top + cursor / GEM_SIDE * cell;
        outline(x, y, cell - 1, cell - 1, UI_TEXT);
        if (selected >= 0) {
            x = left + selected % GEM_SIDE * cell; y = top + selected / GEM_SIDE * cell;
            outline(x + 1, y + 1, cell - 3, cell - 3, RGB(255, 201, 91));
            outline(x + 2, y + 2, cell - 5, cell - 5, RGB(255, 201, 91));
        }
    }
}

static void mode_rows(int x, int y, int w, int step, bool touch)
{
    for (unsigned i = 0; i < MODE_COUNT; ++i) {
        int top = y + (int)i * step;
        ui_card(x, top, w, step - 4, i == mode_choice);
        int scale = label_width(2, names[i]) <= w - 20 ? 2 : 1;
        label(x + 10, top + (step - (scale == 2 ? 20 : 12)) / 2, scale, UI_TEXT, names[i]);
#ifdef __3DS__
        if (touch) bottom_touch_zone(x, top, w, step - 4, MODE_TAP + (int)i);
#else
        (void)touch;
#endif
    }
}

#ifdef __3DS__
static void bottom_modes(int top, int bottom)
{
    mode_rows(10, top + 2, BOTTOM_W - 20, (bottom - top - 2) / MODE_COUNT, true);
}

static void bottom_board(int top, int bottom)
{
    int cell = (bottom - top - 8) / GEM_SIDE;
    int left = (BOTTOM_W - cell * GEM_SIDE) / 2;
    int start = top + 4;
    bottom_screen_caption(run.phase == REST ? "Tap two adjacent gems to swap." : "Bedazzled");
    draw_grid(left, start, cell, false);
    if (run.phase == REST)
        for (int i = 0; i < GEM_CELLS; ++i)
            bottom_touch_zone(left + i % GEM_SIDE * cell, start + i / GEM_SIDE * cell, cell, cell, GEM_TAP + i);
}
#endif

static void draw(MenuAction focus)
{
    gpu_begin();
    for (int y = 0; y < HEIGHT; y += 6)
        rect(0, y, WIDTH, 6, RGB(13 + y / 30, 20 + y / 24, 42 + y / 12));
    rect(0, 0, WIDTH, 33, RGB(21, 35, 61));
    rect(0, 0, 4, 33, RGB(119, 209, 255));
    label(14, 8, 2, UI_TEXT, "Bedazzled");
    if (picking) {
        mode_rows(16, 48, 183, 36, false);
        ui_panel(214, 48, 248, 170);
        label(225, 59, 2, UI_TEXT, names[mode_choice]);
        ui_wrap(225, 89, 220, 5, UI_TEXT, rules[mode_choice]);
        unsigned best = mode_choice == DAILY
                      ? (records.daily_date == picker_date ? records.daily_best : 0)
                      : records.best[mode_choice];
        char text[32];
        snprintf(text, sizeof(text), "Best score: %u", best);
        ui_label_fit(225, 184, 216, UI_ACCENT, text);
#ifdef __3DS__
        bottom_screen_panel(bottom_modes);
#endif
        control_guide(250, (const ControlHint[]){{BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_CONFIRM, "Play"},
                    {BUTTON_BACK, "Back"}}, 3);
        return;
    }

    int cell = HINT_STRIP_SHOWN ? 23 : 28;
    int left = (WIDTH - GEM_SIDE * cell) / 2, top = 42;
    draw_grid(left, top, cell, perspective);
    char text[40];
    ui_label_fit(16, 54, left - 23, UI_ACCENT, names[run.mode]);
    snprintf(text, sizeof(text), "Score: %u", (unsigned)run.score);
    ui_label_fit(16, 75, left - 23, UI_TEXT, text);
    if (run.mode == SURVEY) {
        snprintf(text, sizeof(text), "Target: %u", target());
        ui_label_fit(16, 96, left - 23, UI_TEXT, text);
        snprintf(text, sizeof(text), "Sector %u", run.stage + 1u);
        ui_label_fit(16, 117, left - 23, UI_MUTED, text);
    }
    if (run.mode == ORBIT) {
        static const Button directions[] = {BUTTON_DPAD_DOWN, BUTTON_DPAD_LEFT, BUTTON_DPAD_UP, BUTTON_DPAD_RIGHT};
        prompt(16, 95, directions[run.gravity], UI_TEXT, "Gravity");
    }
    int right = left + GEM_SIDE * cell + 14, space = WIDTH - right - 10;
    if (run.mode == SURGE) {
        unsigned secs = (run.clock + 999999) / 1000000;
        snprintf(text, sizeof(text), "%u:%02u", secs / 60, secs % 60);
        label(right, 52, 2, secs < 15 ? RGB(255, 131, 122) : UI_ACCENT, text);
    } else if (run.mode != ZEN) {
        snprintf(text, sizeof(text), "Moves left: %u", (unsigned)run.moves);
        ui_label_fit(right, 54, space, UI_TEXT, text);
    }
    if (run.combo >= 2 && (run.phase == FLASH || run.phase == FALL)) {
        snprintf(text, sizeof(text), "Combo x%u", (unsigned)run.combo);
        ui_label_fit(right, 81, space, RGB(255, 210, 100), text);
    } else if (run.peak >= 2) {
        snprintf(text, sizeof(text), "Best chain: %u", (unsigned)run.peak);
        ui_label_fit(right, 81, space, UI_MUTED, text);
    }

    if (paused || is_ended()) {
        const char *status = paused ? "Paused" : goal_met() ? "Sector cleared" :
                             run.mode == SURGE ? "Time expired" : "Out of moves";
        snprintf(text, sizeof(text), "Score: %u", (unsigned)run.score);
        if (!paused) ui_menu_primary = goal_met() ? "Next sector" : "Play again";
        ui_game_menu("Bedazzled", status, text, paused, false, focus);
        ui_menu_primary = NULL;
        return;
    }
#ifdef __3DS__
    bottom_screen_panel(bottom_board);
    bottom_screen_compact_hints((const ControlHint[]){{BUTTON_SQUARE, "Hint"}, {BUTTON_L, "Game modes"},
                               {BUTTON_R, perspective ? "2D" : "3D"}, {BUTTON_START, "Pause"}}, 4);
#else
    control_guide(250, (const ControlHint[]){{BUTTON_DPAD, "Move"}, {BUTTON_CONFIRM, "Select / swap"},
                {BUTTON_SQUARE, "Hint"}, {BUTTON_L, "Game modes"}, {BUTTON_R, perspective ? "2D" : "3D"},
                {BUTTON_START, "Pause"}}, 6);
#endif
}

static void after_load(void)
{
    read_records();
    if (run.mode >= MODE_COUNT || run.gravity > GEM_RIGHT || run.phase > FINISHED ||
        run.swap_a >= GEM_CELLS || run.swap_b >= GEM_CELLS || run.clock > 90000000 ||
        run.frame > DEAL_FRAMES || run.matches.count > GEM_CELLS ||
        ((run.phase == SWAP || run.phase == RETURN) && !gem_adjacent(run.swap_a, run.swap_b))) {
        begin(SURVEY, 0, 0);
    }
    for (int i = 0; i < GEM_CELLS; ++i) {
        if (!run.board.cells[i].color || run.board.cells[i].color > GEM_COLORS ||
            run.board.cells[i].power > GEM_NOVA || run.matches.power[i] > GEM_NOVA ||
            run.distance[i] > GEM_SIDE) {
            begin(SURVEY, 0, 0);
            break;
        }
    }
    seed_stream = run.seed;
    mode_choice = run.mode;
    cursor = GEM_SIDE * 4 + 3;
    selected = hint_a = hint_b = -1;
    hint_frames = 0;
    picking = false;
    paused = run.phase != FINISHED;
    tick = sceKernelGetSystemTimeLow();
    audio_music(MUSIC_PATHS);
}

static void describe(char *name, char *detail)
{
    snprintf(name, 24, "Bedazzled");
    snprintf(detail, 40, "%s", names[run.mode]);
}

static const SaveRegion saved[] = {SAVE_REGION(run)};
static const SaveHooks hooks = {.version = 1, .regions = saved, .count = 1,
                                .after_load = after_load, .describe = describe};

const Game gem_game = {
    "Bedazzled", "Swap gems, build chains, and change gravity.",
    start, step, draw, is_paused, is_ended, is_picking, &hooks
};
