#include "celebrate.h"
#include "arcade.h"
#include "audio.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { PIECES = 140, CARD_FRAMES = 200, POP_FRAMES = 12, FOLD_FRAMES = 10 };

typedef struct {
    float x, y, vx, vy, spin, spin_speed, sway;
    uint8_t w, h, color, alive;
} Confetti;

static Confetti confetti[PIECES];
static char headline[32], detail[48];
static unsigned delay, age, spawned;
static bool running, card_on, losing;
static uint32_t seed = 0x2545f491u;

static float random_unit(void)
{
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    return (seed >> 8) / 16777216.f;
}

static Color mix_color(Color a, Color b, float t)
{
    int w = (int)(t * 32 + .5f), v = 32 - w;
    return (Color)((((a & 31) * v + (b & 31) * w) >> 5) | ((((a >> 5 & 63) * v + (b >> 5 & 63) * w) >> 5) << 5) |
                   ((((a >> 11) * v + (b >> 11) * w) >> 5) << 11));
}

static const Color colors[] = {
    RGB(240, 192, 100), RGB(255, 112, 96), RGB(112, 200, 255), RGB(126, 226, 160),
    RGB(255, 150, 214), RGB(255, 246, 220), RGB(190, 140, 255),
};

void celebrate_start(const char *head, const char *line, unsigned delay_frames)
{
    snprintf(headline, sizeof(headline), "%s", head ? head : "You win!");
    snprintf(detail, sizeof(detail), "%s", line ? line : "");
    memset(confetti, 0, sizeof(confetti));
    delay = delay_frames;
    age = spawned = 0;
    running = card_on = true;
    losing = false;
}

void celebrate_lose(const char *head, const char *line, unsigned delay_frames)
{
    celebrate_start(head ? head : "You lose!", line, delay_frames);
    losing = true;
}

void celebrate_dismiss(void)
{
    if (card_on && age < CARD_FRAMES - FOLD_FRAMES) age = CARD_FRAMES - FOLD_FRAMES;
}

void celebrate_stop(void)
{
    running = card_on = false;
    delay = 0;
}

bool celebrate_card_shown(void) { return running && card_on && !delay; }
bool celebrate_card_pending(void) { return running && card_on; }

static void spawn(Confetti *c, bool burst)
{
    c->alive = 1;
    c->x = burst ? (random_unit() < .5f ? 20 : WIDTH - 20) : random_unit() * WIDTH;
    c->y = burst ? HEIGHT * .55f : -10 - random_unit() * 30;
    if (burst) {
        /* two party poppers firing up and in from the lower corners */
        float side = c->x < WIDTH / 2 ? 1 : -1;
        c->vx = side * (1.5f + random_unit() * 3.2f);
        c->vy = -5.5f - random_unit() * 3.5f;
    } else {
        c->vx = (random_unit() - .5f) * .8f;
        c->vy = .6f + random_unit() * 1.2f;
    }
    c->spin = random_unit() * 6.28f;
    c->spin_speed = .12f + random_unit() * .22f;
    c->sway = random_unit() * 6.28f;
    c->w = 3 + (uint8_t)(random_unit() * 3);
    c->h = 5 + (uint8_t)(random_unit() * 4);
    c->color = (uint8_t)(random_unit() * (sizeof(colors) / sizeof(colors[0])));
}

/* A raindrop: grey-blue, straight down, slower than confetti. */
static void spawn_rain(Confetti *c)
{
    c->alive = 1;
    c->x = random_unit() * WIDTH;
    c->y = -10 - random_unit() * 40;
    c->vx = 0;
    c->vy = 1.6f + random_unit() * 1.2f;
    c->spin = c->spin_speed = c->sway = 0;
    c->w = 1;
    c->h = 4 + (uint8_t)(random_unit() * 5);
    c->color = 0;
}

/* A glum face the size of the cup: round, two dot eyes, a frown. */
static void glum_face(int x, int y, Color color, Color dark)
{
    const int s = 3;
    static const char *const face[12] = {
        "....oooo....",
        "..oo....oo..",
        ".o........o.",
        ".o..o..o..o.",
        "o...o..o...o",
        "o..........o",
        "o...oooo...o",
        "o..o....o..o",
        ".oo......oo.",
        ".o........o.",
        "..oo....oo..",
        "....oooo....",
    };
    for (int r = 0; r < 12; ++r)
        for (int c = 0; c < 12; ++c)
            if (face[r][c] == 'o') rect(x + c * s, y + r * s, s, s, color);
    (void)dark;
}

/* The cup from the achievements, three times the size. */
static void big_cup(int x, int y, Color color)
{
    const int s = 3;
    rect(x, y, 12 * s, 2 * s, color);
    rect(x + 1 * s, y + 2 * s, 10 * s, 4 * s, color);
    rect(x + 2 * s, y + 6 * s, 8 * s, 2 * s, color);
    rect(x + 4 * s, y + 8 * s, 4 * s, 2 * s, color);
    rect(x + 5 * s, y + 10 * s, 2 * s, 2 * s, color);
    rect(x + 3 * s, y + 12 * s, 6 * s, 2 * s, color);
    rect(x - 2 * s, y + 1 * s, 2 * s, 4 * s, color);
    rect(x + 12 * s, y + 1 * s, 2 * s, 4 * s, color);
    /* a glint */
    rect(x + 3 * s, y + 2 * s + 1, s, 3 * s, RGB(255, 240, 200));
}

static void draw_card(void)
{
    if (age >= CARD_FRAMES) { card_on = false; return; }
    float open = age < POP_FRAMES ? age / (float)POP_FRAMES
               : age > CARD_FRAMES - FOLD_FRAMES ? (CARD_FRAMES - age) / (float)FOLD_FRAMES : 1;
    /* overshoot on the way in, so it pops */
    float grow = age < POP_FRAMES ? open * (1 + .25f * sinf(open * 3.14159f)) : open;
    const int full_w = 300, full_h = 116;
    int w = (int)(full_w * grow), h = (int)(full_h * (age < POP_FRAMES ? fminf(1, grow * 1.1f) : open));
    if (w < 4 || h < 4) return;
    int x = (WIDTH - w) / 2, y = 120 - h / 2;
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(0, 0, 0));
    if (losing) {
        /* slate, with a dull red edge; the headline droops as it settles */
        const Color edge = RGB(200, 86, 86), slate = RGB(24, 26, 34);
        rect(x - 2, y - 2, w + 4, h + 4, RGB(70, 34, 38));
        rect(x, y, w, h, slate);
        rect(x, y, w, 2, edge);
        rect(x, y + h - 2, w, 2, edge);
        rect(x, y, 2, h, edge);
        rect(x + w - 2, y, 2, h, edge);
        if (open > .9f) {
            int cx = WIDTH / 2;
            glum_face(cx - 18, y + 10, RGB(150, 160, 186), slate);
            int sag = age < 60 ? (int)(age / 15) : 4;
            ui_center(cx, y + 58 + sag, 3, RGB(236, 112, 112), headline);
            if (detail[0]) ui_center(cx, y + 96, 1, UI_MUTED, detail);
        }
        return;
    }
    const Color gold = RGB(240, 192, 100), deep = RGB(18, 22, 32);
    rect(x - 2, y - 2, w + 4, h + 4, RGB(120, 86, 34));
    rect(x, y, w, h, deep);
    rect(x, y, w, 2, gold);
    rect(x, y + h - 2, w, 2, gold);
    rect(x, y, 2, h, gold);
    rect(x + w - 2, y, 2, h, gold);
    /* rays behind the cup, turning slowly */
    if (open > .9f) {
        int cx = WIDTH / 2, cy = y + 30;
        for (int i = 0; i < 12; ++i) {
            float a = i * .5236f + age * .02f;
            for (int k = 3; k < 7; ++k) {
                int px = cx + (int)(cosf(a) * k * 6), py = cy + (int)(sinf(a) * k * 4);
                rect(px, py, 2, 2, mix_color(gold, deep, k / 8.f));
            }
        }
        big_cup(cx - 18, y + 10, gold);
        /* the headline shimmers between gold and white */
        float shimmer = .5f + .5f * sinf(age * .15f);
        ui_center(cx, y + 62, 3, mix_color(gold, RGB(255, 250, 235), shimmer), headline);
        if (detail[0]) ui_center(cx, y + 96, 1, UI_MUTED, detail);
    }
}

void celebrate_draw(void)
{
    if (!running) return;
    if (delay) {
        if (--delay == 0) audio_play(losing ? SFX_SAD_HORN : SFX_CONFETTI);
        return;
    }
    if (losing) {
        /* a light, steady drizzle while the card is up */
        if (age < 170)
            for (unsigned i = 0; i < PIECES; ++i)
                if (!confetti[i].alive) { spawn_rain(&confetti[i]); break; }
    } else {
        /* poppers on the first frame, then a steady fall from the top for two seconds */
        if (age == 0)
            for (unsigned i = 0; i < 50; ++i) spawn(&confetti[i], true);
        if (age < 130)
            for (unsigned n = 0; n < 2; ++n)
                for (unsigned i = 0; i < PIECES; ++i)
                    if (!confetti[i].alive) { spawn(&confetti[i], false); break; }
    }
    if (card_on) draw_card();
    unsigned live = 0;
    for (unsigned i = 0; i < PIECES; ++i) {
        Confetti *c = &confetti[i];
        if (!c->alive) continue;
        ++live;
        if (losing) {
            c->y += c->vy;
            if (c->y > HEIGHT + 10) { c->alive = 0; continue; }
            rect((int)c->x, (int)c->y, 1, c->h, RGB(120, 134, 160));
            continue;
        }
        c->vy += .09f;
        if (c->vy > 2.2f) c->vy = 2.2f;
        c->vx *= .985f;
        c->sway += .07f;
        c->x += c->vx + sinf(c->sway) * .6f;
        c->y += c->vy;
        c->spin += c->spin_speed;
        if (c->y > HEIGHT + 10) { c->alive = 0; continue; }
        /* a flat piece turning over: its width swings with the spin */
        float turn = fabsf(cosf(c->spin));
        int w = (int)(c->w * turn + .5f);
        if (w < 1) w = 1;
        Color color = colors[c->color];
        if (turn < .35f) color = mix_color(color, RGB(0, 0, 0), .35f);
        rect((int)c->x - w / 2, (int)c->y, w, c->h, color);
    }
    ++age;
    if (!live && !card_on && age > 20) running = false;
}
