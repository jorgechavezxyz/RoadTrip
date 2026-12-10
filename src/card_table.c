#include "card_table.h"
#include "arcade.h"
#include "card_rules.h"
#include "audio.h"
#include <math.h>
#include <string.h>

/* Art from tools/make_card_art.swift, included by card_art.S. */
extern const uint8_t card_standard_idx[], card_standard_pal[], card_color_idx[], card_color_pal[];
extern const uint16_t table_wood_565[], room_wood_565[];

enum { ATLAS = 512, TABLE_SEGMENTS = 40, TABLE_RINGS = 6 };
static const float pi = 3.14159265f;
static const float table_radius = 7.8f;
static const Vec3 light = {0.0f, 14.0f, 1.0f};

typedef struct {
    int tile_w, tile_h, columns, back, shadow, margin;
    float card_w, card_h;
} DeckArt;

static const DeckArt deck_art[] = {
    [TABLE_DECK_STANDARD] = {56, 80, 9, 52, 53, 8, 1.0f, 80.0f / 56.0f},
    [TABLE_DECK_COLOR] = {50, 72, 10, 58, 59, 7, 1.0f, 72.0f / 50.0f},
};

typedef struct {
    CardPose from, to, now;
    float order_from, order_to, order, lift, yaw_turn;
    uint16_t t, duration, delay;
    uint8_t flags;
    bool fresh, placed, big;
    bool secret; /* bound for a place where the viewer sees its back: never show the face */
} Actor;

static Actor actors[TABLE_MAX_CARDS];
static unsigned placed_list[TABLE_MAX_CARDS], placed_count;
static TableDeck deck;
static TableView view;
static unsigned deal_gap = 6;
static bool layout_pending;
static float projection[16], view_matrix[16], view_projection[16];
static Vec3 eye;
static const void *deck_texture[2], *wood_texture, *room_texture;

/* The shuffle shown before every deal: a stand-in deck of SHOW_CARDS backs
 * riffles twice and is cut, then the real cards take over. Two riffles
 * and a cut, each a list of where every slot of the stack lands. */
enum { SHOW_CARDS = 26, SHOW_HALF = SHOW_CARDS / 2 };
static unsigned show_t, show_riffle, show_cut, show_len, show_round;
static uint8_t show_land[2][SHOW_CARDS];
static float show_jitter[SHOW_CARDS];
static CardPose show_deck;

typedef struct { Vec3 centre; float yaw, size; bool target; } Slot;
static unsigned pulse_frame; /* counts drawn frames, for pulsing outlines */
static Slot slots[16];
static unsigned slot_count;

/* ---- small vector and matrix helpers ---- */

static Vec3 v3(float x, float y, float z) { return (Vec3){x, y, z}; }
static Vec3 add(Vec3 a, Vec3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static Vec3 sub(Vec3 a, Vec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static Vec3 mul(Vec3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static Vec3 cross(Vec3 a, Vec3 b)
{
    return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static Vec3 normal(Vec3 a) { return mul(a, 1.0f / sqrtf(dot(a, a))); }
static float lerp(float a, float b, float t) { return a + (b - a) * t; }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Column-major, as the GE and OpenGL expect: m[column * 4 + row]. */
static void multiply(float out[16], const float a[16], const float b[16])
{
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            float sum = 0;
            for (int k = 0; k < 4; ++k) sum += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = sum;
        }
}

/* Overhead framing: the camera looks down along a fixed slant at `fit_target`
 * from `fit_distance` away, eased towards whatever table_fit_overhead() asked. */
static const float slant_y = 9.4f, slant_z = 4.4f;
static Vec3 fit_target = {0, 0, 0.35f}, wanted_target = {0, 0, 0.35f};
static float fit_distance = 11.29f, wanted_distance = 11.29f;
static bool fit_eased;

static void look(Vec3 from, Vec3 target, float fov);

static void set_camera(TableView which)
{
    if (which == TABLE_VIEW_OVERHEAD) {
        Vec3 slant = normal(v3(0, slant_y, slant_z));
        look(add(fit_target, mul(slant, fit_distance)), fit_target, 44);
    } else {
        look(v3(0, 7.6f, 10.6f), v3(0, 0, 1.0f), 44);
    }
}

static void look(Vec3 from, Vec3 target, float fov)
{
    eye = from;
    Vec3 f = normal(sub(target, eye)), s = normal(cross(f, v3(0, 1, 0))), u = cross(s, f);
    float m[16] = {
        s.x, u.x, -f.x, 0,
        s.y, u.y, -f.y, 0,
        s.z, u.z, -f.z, 0,
        -dot(s, eye), -dot(u, eye), dot(f, eye), 1,
    };
    memcpy(view_matrix, m, sizeof(m));
    float near = 0.5f, far = 60.0f, aspect = (float)WIDTH / HEIGHT;
    float t = 1.0f / tanf(fov * pi / 360.0f);
    float p[16] = {
        t / aspect, 0, 0, 0,
        0, t, 0, 0,
        0, 0, (far + near) / (near - far), -1,
        0, 0, 2 * far * near / (near - far), 0,
    };
    memcpy(projection, p, sizeof(p));
    multiply(view_projection, projection, view_matrix);
}

/* Bring the overhead camera as close as it can while the table rectangle
 * [left, right] x [top, bottom] (z grows towards the player) stays inside the
 * screen box [x0, x1] x [y0, y1]. The camera eases there over a few frames. */
void table_fit_overhead(float left, float right, float top, float bottom,
                        float x0, float y0, float x1, float y1)
{
    Vec3 slant = normal(v3(0, slant_y, slant_z));
    Vec3 target = v3((left + right) * 0.5f, 0, (top + bottom) * 0.5f);
    Vec3 corners[4] = {v3(left, 0.05f, top), v3(right, 0.05f, top), v3(left, 0.05f, bottom),
                       v3(right, 0.05f, bottom)};
    float near = 4, far = 40;
    for (int step = 0; step < 18; ++step) {
        float d = (near + far) * 0.5f;
        look(add(target, mul(slant, d)), target, 44);
        bool fits = true;
        for (int k = 0; k < 4 && fits; ++k) {
            float x, y;
            fits = table_project(corners[k], &x, &y) && x >= x0 && x <= x1 && y >= y0 && y <= y1;
        }
        if (fits) far = d; else near = d;
    }
    wanted_distance = far;
    wanted_target = target;
    if (!fit_eased) {
        fit_distance = wanted_distance;
        fit_target = wanted_target;
        fit_eased = true;
    }
    set_camera(view);
}

/* Ease the overhead camera one frame towards its fitted place. */
static void ease_camera(void)
{
    if (view != TABLE_VIEW_OVERHEAD) return;
    fit_distance += (wanted_distance - fit_distance) * 0.12f;
    fit_target = add(fit_target, mul(sub(wanted_target, fit_target), 0.12f));
    set_camera(view);
}

bool table_project(Vec3 p, float *x, float *y)
{
    const float *m = view_projection;
    float cx = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
    float cy = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
    float cw = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
    if (cw <= 0.01f) return false;
    *x = WIDTH * 0.5f * (1 + cx / cw);
    *y = HEIGHT * 0.5f * (1 - cy / cw);
    return true;
}

float table_order(Vec3 p)
{
    Vec3 d = sub(p, eye);
    return -sqrtf(dot(d, d));
}

float table_card_height(void) { return deck_art[deck].card_h; }

/* ---- textures ---- */

static void load_textures(void)
{
    if (!wood_texture) wood_texture = make_texture(table_wood_565, 256, 256);
    if (!room_texture) room_texture = make_texture(room_wood_565, 128, 128);
    if (!deck_texture[deck])
        deck_texture[deck] = make_indexed_texture(deck == TABLE_DECK_COLOR ? card_color_idx : card_standard_idx,
                                                  ATLAS, ATLAS);
}

static SceneTexture deck_scene_texture(void)
{
    return (SceneTexture){deck_texture[deck], deck == TABLE_DECK_COLOR ? card_color_pal : card_standard_pal,
                          ATLAS, ATLAS};
}

static int face_tile(unsigned card)
{
    if (deck == TABLE_DECK_STANDARD) return (int)card;
    int suit = color_suit(card), kind = color_kind(card);
    if (suit < 0) return 56 + kind - COLOR_WILD;
    return suit * 14 + kind;
}

static void tile_uv(int tile, float uv[4])
{
    const DeckArt *art = &deck_art[deck];
    float x = (float)((tile % art->columns) * (art->tile_w + 1));
    float y = (float)((tile / art->columns) * (art->tile_h + 1));
    uv[0] = (x + 0.5f) / ATLAS;
    uv[1] = (y + 0.5f) / ATLAS;
    uv[2] = (x + art->tile_w - 0.5f) / ATLAS;
    uv[3] = (y + art->tile_h - 0.5f) / ATLAS;
}

/* ---- poses ---- */

typedef struct { Vec3 right, up, normal; } Frame;

static Frame pose_frame(const CardPose *pose)
{
    float st = sinf(pose->tilt), ct = cosf(pose->tilt);
    Vec3 r = v3(1, 0, 0), u = v3(0, st, -ct), n = v3(0, ct, st);
    float sr = sinf(pose->roll), cr = cosf(pose->roll);
    Vec3 r2 = add(mul(r, cr), mul(u, sr)), u2 = sub(mul(u, cr), mul(r, sr));
    float sf = sinf(pose->flip), cf = cosf(pose->flip);
    Vec3 r3 = sub(mul(r2, cf), mul(n, sf)), n3 = add(mul(n, cf), mul(r2, sf));
    float sy = sinf(pose->yaw), cy = cosf(pose->yaw);
    Frame f;
    Vec3 in[3] = {r3, u2, n3}, *out[3] = {&f.right, &f.up, &f.normal};
    for (int i = 0; i < 3; ++i) *out[i] = v3(in[i].x * cy + in[i].z * sy, in[i].y, -in[i].x * sy + in[i].z * cy);
    return f;
}

void table_axes(const CardPose *pose, Vec3 *right, Vec3 *up, Vec3 *facing)
{
    Frame f = pose_frame(pose);
    *right = f.right;
    *up = f.up;
    *facing = f.normal;
}

static float wrap_angle(float a)
{
    while (a > pi) a -= 2 * pi;
    while (a < -pi) a += 2 * pi;
    return a;
}

static bool pose_differs(const CardPose *a, const CardPose *b)
{
    Vec3 d = sub(a->pos, b->pos);
    return dot(d, d) > 1e-5f || fabsf(a->tilt - b->tilt) > 1e-3f || fabsf(wrap_angle(a->yaw - b->yaw)) > 1e-3f ||
           fabsf(a->roll - b->roll) > 1e-3f || fabsf(a->flip - b->flip) > 1e-3f || fabsf(a->size - b->size) > 1e-3f;
}

void table_set_deal_gap(unsigned frames) { deal_gap = frames; }

void table_set_view(TableView which)
{
    view = which;
    set_camera(view);
}

static void start_show(CardPose deck_pose)
{
    show_deck = deck_pose;
    bool fast = arcade_options.fast_cards;
    show_riffle = fast ? 26 : 46;
    show_cut = fast ? 20 : 36;
    show_len = 2 * show_riffle + show_cut;
    show_t = 0;
    uint32_t r = 0x9E3779B9u * ++show_round;
    for (int k = 0; k < 2; ++k) {
        /* release from the bottom of each half, one or two at a time */
        unsigned left = 0, right = 0, j = 0;
        bool from_left = (r >> 7) & 1;
        while (j < SHOW_CARDS) {
            r = r * 1664525u + 1013904223u;
            unsigned run = 1 + ((r >> 20) % 3 == 0);
            for (unsigned n = 0; n < run && j < SHOW_CARDS; ++n) {
                if (from_left ? left >= SHOW_HALF : right >= SHOW_CARDS - SHOW_HALF) break;
                if (from_left) show_land[k][left++] = (uint8_t)j++;
                else show_land[k][SHOW_HALF + right++] = (uint8_t)j++;
            }
            if (left >= SHOW_HALF) from_left = false;
            else if (right >= SHOW_CARDS - SHOW_HALF) from_left = true;
            else from_left = !from_left;
        }
    }
    for (int i = 0; i < SHOW_CARDS; ++i) {
        r = r * 1664525u + 1013904223u;
        show_jitter[i] = ((r >> 16 & 255) / 255.f - .5f) * 0.22f;
    }
}

static bool showing(void) { return show_t < show_len; }
bool table_shuffling(void) { return showing(); }

void table_reset(TableDeck which, TableView v, CardPose deck_pose)
{
    deck = which;
    if (deck_pose.size <= 0) deck_pose.size = 1;
    fit_eased = false; /* a new deal frames itself at once */
    table_set_view(v);
    float order = table_order(deck_pose.pos);
    for (unsigned i = 0; i < TABLE_MAX_CARDS; ++i)
        actors[i] = (Actor){.from = deck_pose, .to = deck_pose, .now = deck_pose,
                            .order_from = order, .order_to = order, .order = order, .fresh = true};
    layout_pending = true;
    placed_count = 0;
    start_show(deck_pose);
}

void table_begin(void)
{
    for (unsigned i = 0; i < placed_count; ++i) actors[placed_list[i]].placed = false;
    placed_count = 0;
    slot_count = 0;
}

void table_place(unsigned card, CardPose pose, float order, unsigned flags, unsigned deal_slot)
{
    if (card >= TABLE_MAX_CARDS) return;
    Actor *a = &actors[card];
    if (!a->placed) placed_list[placed_count++] = card;
    a->placed = true;
    a->flags = (uint8_t)flags;
    if (pose.size <= 0) pose.size = 1;
    if (flags & TABLE_INSTANT) {
        a->from = a->to = a->now = pose;
        a->order_from = a->order_to = a->order = order;
        a->t = a->delay = a->duration = 0;
        a->lift = 0;
        a->big = a->secret = a->fresh = false;
        return;
    }
    if (!pose_differs(&pose, &a->to)) {
        a->order_to = order;
        if (a->t >= a->delay + a->duration) a->order = order;
        return;
    }
    a->from = a->now;
    a->order_from = a->order;
    a->to = pose;
    /* A card moving into someone else's hand, or face down, would otherwise
     * turn its face towards the camera part way through the flight, as its
     * tilt and flip change together. Hide the face for the whole move. */
    a->secret = dot(pose_frame(&pose).normal, sub(eye, pose.pos)) <= 0;
    a->order_to = order;
    a->yaw_turn = wrap_angle(pose.yaw - a->from.yaw);
    float distance = sqrtf(dot(sub(pose.pos, a->from.pos), sub(pose.pos, a->from.pos)));
    float turn = fabsf(pose.flip - a->from.flip) + fabsf(a->yaw_turn) * 0.5f + fabsf(pose.tilt - a->from.tilt) * 0.5f;
    /* Unhurried, so every move can be followed: about a second across the table. */
    float frames = 12 + distance * 6.5f + turn * 9;
    if (arcade_options.fast_cards) frames *= 0.55f;
    a->duration = (uint16_t)clampf(frames, arcade_options.fast_cards ? 7 : 12, 78);
    a->lift = distance > 1.0f ? clampf(distance * 0.16f, 0.2f, 1.3f) : 0;
    /* turning over where it lies: a little hop, so it is seen to flip */
    if (fabsf(pose.flip - a->from.flip) > 2.5f && distance < 1.0f) {
        a->lift = 0.5f;
        frames += 6;
        a->duration = (uint16_t)clampf(frames, arcade_options.fast_cards ? 9 : 16, 78);
    }
    a->big = distance > 0.6f || turn > 0.5f;
    a->delay = a->fresh ? (uint16_t)(deal_slot * deal_gap) : 0;
    a->fresh = false;
    a->t = 0;
}

void table_slot(Vec3 centre, float yaw, float size)
{
    if (slot_count < sizeof(slots) / sizeof(slots[0])) slots[slot_count++] = (Slot){centre, yaw, size, false};
}

void table_target_slot(Vec3 centre, float yaw, float size)
{
    if (slot_count < sizeof(slots) / sizeof(slots[0])) slots[slot_count++] = (Slot){centre, yaw, size, true};
}

static float pulse(void) { return 0.5f + 0.5f * sinf(pulse_frame * 0.16f); }

void table_gather(CardPose deck_pose)
{
    if (deck_pose.size <= 0) deck_pose.size = 1;
    unsigned saved_gap = deal_gap;
    /* the whole table sweeps in within about a second and a half */
    deal_gap = placed_count > 60 ? 1 : 2;
    float order = table_order(deck_pose.pos);
    unsigned count = placed_count, cards[TABLE_MAX_CARDS];
    memcpy(cards, placed_list, count * sizeof(cards[0]));
    for (unsigned k = 0; k < count; ++k) {
        /* last placed (nearest the top) first, stacking up on the deck */
        unsigned card = cards[count - 1 - k];
        Actor *a = &actors[card];
        CardPose pose = deck_pose;
        pose.pos.y += .006f * k;
        pose.yaw += ((card * 2654435761u >> 24) / 255.f - .5f) * .12f; /* a slightly squared-up pile */
        a->fresh = true;
        a->to.pos.x += 1; /* force a new flight even if it already sits there */
        table_place(card, pose, order + .001f * k, 0, k);
    }
    deal_gap = saved_gap;
}

bool table_gathering(void)
{
    for (unsigned i = 0; i < placed_count; ++i) {
        const Actor *a = &actors[placed_list[i]];
        if (a->t < a->delay + a->duration) return true;
    }
    return false;
}

bool table_busy(void)
{
    if (layout_pending || showing()) return true;
    for (unsigned i = 0; i < placed_count; ++i) {
        const Actor *a = &actors[placed_list[i]];
        if (a->big && a->t < a->delay + a->duration) return true;
    }
    return false;
}

/* Frames since a dealt card last made a sound, so a fast deal is a patter, not a roar. */
static unsigned deal_quiet;

static void advance(Actor *a)
{
    unsigned end = a->delay + a->duration;
    if (a->t < end) ++a->t;
    if (a->delay && a->t == a->delay + 1 && deal_quiet >= 3) {
        audio_play(SFX_CARD_DEAL);
        deal_quiet = 0;
    }
    if (a->t >= end) {
        a->now = a->to;
        a->order = a->order_to;
        return;
    }
    float x = a->t <= a->delay ? 0 : (float)(a->t - a->delay) / a->duration;
    float e = x * x * x * (x * (6 * x - 15) + 10); /* smootherstep: gentle start and landing */
    float arc = 4 * e * (1 - e);
    a->now.pos = add(a->from.pos, mul(sub(a->to.pos, a->from.pos), e));
    a->now.pos.y += a->lift * arc;
    a->now.tilt = lerp(a->from.tilt, a->to.tilt, e);
    a->now.yaw = a->from.yaw + a->yaw_turn * e;
    a->now.roll = lerp(a->from.roll, a->to.roll, e);
    a->now.flip = lerp(a->from.flip, a->to.flip, e);
    a->now.size = lerp(a->from.size, a->to.size, e);
    a->order = lerp(a->order_from, a->order_to, e) + (a->lift > 0 ? 40 * arc : 0);
}

/* ---- geometry ---- */

static uint32_t grey(float k, float alpha)
{
    unsigned c = (unsigned)(clampf(k, 0, 1) * 255), a = (unsigned)(clampf(alpha, 0, 1) * 255);
    return a << 24 | c << 16 | c << 8 | c;
}

static uint32_t tint(unsigned r, unsigned g, unsigned b, float alpha)
{
    unsigned a = (unsigned)(clampf(alpha, 0, 1) * 255);
    return a << 24 | b << 16 | g << 8 | r;
}

/* Two triangles from four corners in reading order (top left, top right,
 * bottom right, bottom left) and a texel rectangle. */
static unsigned quad(SceneVertex *out, const Vec3 c[4], const float uv[4], uint32_t color)
{
    static const uint8_t order[6] = {0, 1, 2, 0, 2, 3};
    for (int i = 0; i < 6; ++i) {
        int k = order[i];
        out[i] = (SceneVertex){k == 1 || k == 2 ? uv[2] : uv[0], k >= 2 ? uv[3] : uv[1], color,
                               c[k].x, c[k].y, c[k].z};
    }
    return 6;
}

static void card_corners(const CardPose *pose, const Frame *f, float sx, float sy, Vec3 c[4])
{
    const DeckArt *art = &deck_art[deck];
    float size = pose->size > 0 ? pose->size : 1;
    sx *= size;
    sy *= size;
    Vec3 r = mul(f->right, art->card_w * 0.5f * sx), u = mul(f->up, art->card_h * 0.5f * sy);
    c[0] = add(sub(pose->pos, r), u);
    c[1] = add(add(pose->pos, r), u);
    c[2] = sub(add(pose->pos, r), u);
    c[3] = sub(sub(pose->pos, r), u);
}

enum { TABLE_VERTICES = TABLE_SEGMENTS * (TABLE_RINGS * 2 - 1) * 3, RIM_VERTICES = TABLE_SEGMENTS * 6 };
static SceneVertex table_vertices[TABLE_VERTICES], rim_vertices[RIM_VERTICES];

static float table_light(float x, float z)
{
    float d = x * x + (z - 1.0f) * (z - 1.0f);
    return clampf(0.46f + 0.62f * expf(-d / 26.0f), 0, 1);
}

static SceneVertex table_vertex(float radius, float angle)
{
    float x = radius * sinf(angle), z = radius * cosf(angle);
    return (SceneVertex){0.5f + x * 0.16f, 0.5f + z * 0.16f, grey(table_light(x, z), 1), x, 0, z};
}

static void build_table(void)
{
    unsigned n = 0;
    for (int s = 0; s < TABLE_SEGMENTS; ++s) {
        float a0 = 2 * pi * s / TABLE_SEGMENTS, a1 = 2 * pi * (s + 1) / TABLE_SEGMENTS;
        for (int ring = 0; ring < TABLE_RINGS; ++ring) {
            float r0 = table_radius * ring / TABLE_RINGS, r1 = table_radius * (ring + 1) / TABLE_RINGS;
            if (ring == 0) {
                table_vertices[n++] = table_vertex(0, 0);
                table_vertices[n++] = table_vertex(r1, a0);
                table_vertices[n++] = table_vertex(r1, a1);
                continue;
            }
            SceneVertex q[4] = {table_vertex(r0, a0), table_vertex(r0, a1), table_vertex(r1, a1), table_vertex(r1, a0)};
            table_vertices[n++] = q[0]; table_vertices[n++] = q[1]; table_vertices[n++] = q[2];
            table_vertices[n++] = q[0]; table_vertices[n++] = q[2]; table_vertices[n++] = q[3];
        }
        /* the rim: darker, lit a little from the front */
        float x0 = table_radius * sinf(a0), z0 = table_radius * cosf(a0);
        float x1 = table_radius * sinf(a1), z1 = table_radius * cosf(a1);
        float k = 0.3f + 0.25f * clampf(cosf((a0 + a1) * 0.5f), 0, 1);
        float u0 = (float)s / TABLE_SEGMENTS * 6, u1 = (float)(s + 1) / TABLE_SEGMENTS * 6, depth = 0.55f;
        SceneVertex top0 = {u0, 0, grey(k, 1), x0, 0, z0}, top1 = {u1, 0, grey(k, 1), x1, 0, z1};
        SceneVertex low0 = {u0, 0.12f, grey(k * 0.7f, 1), x0, -depth, z0}, low1 = {u1, 0.12f, grey(k * 0.7f, 1), x1, -depth, z1};
        SceneVertex *rim = &rim_vertices[s * 6];
        rim[0] = top0; rim[1] = top1; rim[2] = low1;
        rim[3] = top0; rim[4] = low1; rim[5] = low0;
    }
}

/* ---- drawing ---- */

enum { MAX_SCENE = 1800 };
static SceneVertex scene[MAX_SCENE];

static void draw_background(void)
{
    /* log walls, dimmed so the lit table stands out */
    texture_rect(0, 0, WIDTH, HEIGHT, room_texture, 128, 128, 0, 0, WIDTH * 0.75f, HEIGHT * 0.75f);
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(18, 12, 8));
}

/* A card's shadow on the table, softer and fainter the higher the card is; 0 if it falls off the table. */
static unsigned shadow_quad(const CardPose *now, SceneVertex *out, const float shadow_uv[4], float grow_x, float grow_y)
{
    float height = now->pos.y;
    if (height > 5.5f) return 0;
    Frame f = pose_frame(now);
    float spread = 1 + height * 0.12f;
    Vec3 c[4];
    card_corners(now, &f, grow_x * spread, grow_y * spread, c);
    for (int k = 0; k < 4; ++k) {
        float y = c[k].y < light.y - 0.5f ? c[k].y : light.y - 0.5f;
        float s = light.y / (light.y - y);
        c[k] = v3(light.x + (c[k].x - light.x) * s, 0.004f, light.z + (c[k].z - light.z) * s);
        if (c[k].x * c[k].x + c[k].z * c[k].z > table_radius * table_radius) return 0;
    }
    return quad(out, c, shadow_uv, grey(0, 0.5f * clampf(1 - height / 5.5f, 0, 1)));
}

static void draw_actor(const Actor *a, unsigned card, SceneTexture cards, const float shadow_uv[4],
                       float grow_x, float grow_y);

/* ---- the shuffle ---- */

static float smooth(float x) { x = clampf(x, 0, 1); return x * x * (3 - 2 * x); }

/* A spot beside the deck: dx across it, dy up, in card widths at the deck's size and turn. */
static CardPose show_spot(float dx, float dy, float yaw, float flip)
{
    CardPose p = show_deck;
    float size = show_deck.size > 0 ? show_deck.size : 1, c = cosf(show_deck.yaw), s = sinf(show_deck.yaw);
    p.pos.x += c * dx * size;
    p.pos.z -= s * dx * size;
    p.pos.y += dy;
    p.yaw += yaw;
    p.flip = flip;
    return p;
}

static CardPose mix(CardPose a, CardPose b, float e)
{
    CardPose p = a;
    p.pos = add(a.pos, mul(sub(b.pos, a.pos), e));
    p.yaw = lerp(a.yaw, b.yaw, e);
    p.flip = lerp(a.flip, b.flip, e);
    return p;
}

static const float show_step = 0.36f / SHOW_CARDS, show_side = 1.1f, show_lift = 0.22f, show_bend = 0.36f;

/* Riffle k (0 or 1) for the card in slot p of the stack, x through the riffle. */
static CardPose riffle_pose(int k, unsigned p, float x)
{
    bool left = p < SHOW_HALF;
    unsigned q = left ? p : p - SHOW_HALF, j = show_land[k][p];
    float side = left ? -show_side : show_side, flip = show_deck.flip + (left ? -show_bend : show_bend);
    float splay = left ? 0.1f : -0.1f;
    CardPose home = show_spot(0, p * show_step, 0, show_deck.flip);
    const float split_end = 0.22f, drop = 0.1f, drops = 0.5f;
    float release = split_end + drops * j / (SHOW_CARDS - 1);
    if (x < release) {
        /* cards of this half already released, so the half sinks as it empties */
        unsigned gone = 0;
        for (unsigned i = left ? 0 : SHOW_HALF; i < (left ? SHOW_HALF : SHOW_CARDS); ++i)
            if (split_end + drops * show_land[k][i] / (SHOW_CARDS - 1) <= x) ++gone;
        float height = show_lift + ((float)q - (gone < q ? gone : q)) * show_step;
        CardPose held = show_spot(side, height, splay, flip);
        if (x >= split_end) return held;
        /* the split: the stack parts into two halves that lift at their inner edges */
        CardPose split = show_spot(side, show_lift + q * show_step, splay, flip);
        return mix(home, split, smooth(x / split_end));
    }
    CardPose from = show_spot(side, show_lift, splay, flip);
    CardPose landed = show_spot(0, j * show_step, show_jitter[j], show_deck.flip);
    if (x < release + drop) {
        float e = (x - release) / drop;
        CardPose p2 = mix(from, landed, smooth(e));
        p2.pos.y = lerp(from.pos.y, landed.pos.y, e * e); /* it falls */
        return p2;
    }
    /* squared up with a tap at the end */
    float square = smooth((x - 0.84f) / 0.16f);
    CardPose done = landed;
    done.yaw = lerp(landed.yaw, show_deck.yaw, square);
    return done;
}

/* The cut: the top part slides aside, the bottom part arcs over onto it, and the deck slides home. */
static CardPose cut_pose(unsigned p, float x)
{
    const unsigned cut = SHOW_CARDS / 2 - 2;
    bool top = p >= cut;
    unsigned to = top ? p - cut : p + (SHOW_CARDS - cut);
    float home_x = 0, aside = show_side * 1.15f;
    float slide_back = smooth((x - 0.74f) / 0.26f), back_x = lerp(aside, home_x, slide_back);
    if (top) {
        float out = smooth(x / 0.3f);
        float drop = smooth((x - 0.08f) / 0.25f);
        return show_spot(lerp(home_x, x < 0.74f ? aside : back_x, x < 0.74f ? out : 1),
                         lerp(p * show_step, to * show_step, drop), 0, show_deck.flip);
    }
    if (x < 0.32f) return show_spot(home_x, p * show_step, 0, show_deck.flip);
    float e = smooth((x - 0.32f) / 0.4f);
    if (e < 1) {
        CardPose a = show_spot(home_x, p * show_step, 0, show_deck.flip);
        CardPose b = show_spot(aside, to * show_step, 0, show_deck.flip);
        CardPose m = mix(a, b, e);
        m.pos.y += 0.9f * 4 * e * (1 - e);
        m.flip += 0.35f * 4 * e * (1 - e); /* tipped as it is carried over */
        return m;
    }
    return show_spot(back_x, to * show_step, 0, show_deck.flip);
}

static CardPose show_pose(unsigned card)
{
    unsigned slot = card;
    if (show_t < show_riffle) return riffle_pose(0, slot, (float)show_t / show_riffle);
    slot = show_land[0][slot];
    if (show_t < 2 * show_riffle) return riffle_pose(1, slot, (float)(show_t - show_riffle) / show_riffle);
    slot = show_land[1][slot];
    return cut_pose(slot, (float)(show_t - 2 * show_riffle) / show_cut);
}

void table_draw(void)
{
    load_textures();
    if (!table_vertices[0].color) build_table();
    if (!projection[0]) set_camera(view);
    layout_pending = false;
    ease_camera();
    ++deal_quiet;
    ++pulse_frame;
    bool show = showing();
    if (show) {
        if (show_t == 0 || show_t == show_riffle) audio_play(SFX_CARD_SHUFFLE);
        if (show_t == 2 * show_riffle + show_cut * 7 / 10) audio_play(SFX_CARD_DEAL);
        ++show_t;
    } else {
        for (unsigned i = 0; i < placed_count; ++i) advance(&actors[placed_list[i]]);
    }
    /* sort the placed cards back to front */
    for (unsigned i = 1; i < placed_count; ++i) {
        unsigned card = placed_list[i];
        float key = actors[card].order;
        unsigned j = i;
        while (j && actors[placed_list[j - 1]].order > key) { placed_list[j] = placed_list[j - 1]; --j; }
        placed_list[j] = card;
    }

    draw_background();
    gpu_scene_begin(projection, view_matrix);
    SceneTexture wood = {wood_texture, NULL, 256, 256};
    gpu_scene_triangles(wood, SCENE_OPAQUE, rim_vertices, RIM_VERTICES);
    gpu_scene_triangles(wood, SCENE_OPAQUE, table_vertices, TABLE_VERTICES);

    const DeckArt *art = &deck_art[deck];
    SceneTexture cards = deck_scene_texture();
    float shadow_uv[4];
    tile_uv(art->shadow, shadow_uv);
    float grow_x = (float)art->tile_w / (art->tile_w - 2 * art->margin);
    float grow_y = (float)art->tile_h / (art->tile_h - 2 * art->margin);
    unsigned n = 0;

    /* empty pile places */
    for (unsigned i = 0; i < slot_count && n + 6 <= MAX_SCENE; ++i) {
        CardPose pose = {slots[i].centre, 0, slots[i].yaw, 0, 0, slots[i].size};
        Frame f = pose_frame(&pose);
        Vec3 c[4];
        float grow = slots[i].target ? 1.04f + 0.05f * pulse() : 1.02f;
        card_corners(&pose, &f, grow_x * grow, grow_y * grow, c);
        n += quad(&scene[n], c, shadow_uv, slots[i].target ? tint(120, 240, 190, 0.35f + 0.4f * pulse()) :
                                                              tint(255, 236, 190, 0.22f));
    }
    if (n) gpu_scene_triangles(cards, SCENE_ADD, scene, n);
    n = 0;

    /* shadows on the table, softer and fainter the higher the card is */
    CardPose show_now[SHOW_CARDS];
    unsigned show_order[SHOW_CARDS];
    if (show) {
        for (unsigned i = 0; i < SHOW_CARDS; ++i) {
            show_now[i] = show_pose(i);
            /* bottom first: a higher card lies over a lower one */
            unsigned j = i;
            while (j && show_now[show_order[j - 1]].pos.y > show_now[i].pos.y) { show_order[j] = show_order[j - 1]; --j; }
            show_order[j] = i;
        }
        for (unsigned i = 0; i < SHOW_CARDS && n + 6 <= MAX_SCENE; ++i)
            n += shadow_quad(&show_now[i], &scene[n], shadow_uv, grow_x, grow_y);
    }
    for (unsigned i = 0; i < placed_count && n + 6 <= MAX_SCENE && !show; ++i) {
        const Actor *a = &actors[placed_list[i]];
        if (a->flags & (TABLE_HIDDEN | TABLE_NO_SHADOW) && a->t >= a->delay + a->duration) continue;
        if (a->flags & TABLE_HIDDEN) continue;
        n += shadow_quad(&a->now, &scene[n], shadow_uv, grow_x, grow_y);
    }
    if (n) gpu_scene_triangles(cards, SCENE_BLEND, scene, n);

    if (show) {
        for (unsigned i = 0; i < SHOW_CARDS; ++i) {
            Actor stand_in = {.now = show_now[show_order[i]], .secret = true};
            draw_actor(&stand_in, 0, cards, shadow_uv, grow_x, grow_y);
        }
        gpu_scene_end();
        return;
    }

    /* the cards, back to front, each with its edge and any highlight */
    for (unsigned i = 0; i < placed_count; ++i) {
        const Actor *a = &actors[placed_list[i]];
        if (a->flags & TABLE_HIDDEN) continue;
        draw_actor(a, placed_list[i], cards, shadow_uv, grow_x, grow_y);
    }
    gpu_scene_end();
}

static void draw_actor(const Actor *a, unsigned card, SceneTexture cards, const float shadow_uv[4],
                       float grow_x, float grow_y)
{
    const DeckArt *art = &deck_art[deck];
    unsigned n = 0;
    {
        Frame f = pose_frame(&a->now);
        Vec3 c[4], to_eye = sub(eye, a->now.pos);
        bool face = dot(f.normal, to_eye) > 0;
        bool show_face = face && !a->secret;
        Vec3 lit_normal = face ? f.normal : mul(f.normal, -1);
        float k = 0.86f + 0.2f * clampf(dot(lit_normal, normal(sub(light, a->now.pos))), 0, 1);
        if (a->flags & TABLE_TARGET) {
            float grow = 1.12f + 0.06f * pulse();
            card_corners(&a->now, &f, grow_x * grow, grow_y * (grow - 0.03f), c);
            n += quad(&scene[n], c, shadow_uv, tint(120, 240, 190, 0.35f + 0.45f * pulse()));
            gpu_scene_triangles(cards, SCENE_ADD, scene, n);
            n = 0;
        }
        if (a->flags & (TABLE_GLOW | TABLE_MARK)) {
            card_corners(&a->now, &f, grow_x * 1.1f, grow_y * 1.07f, c);
            uint32_t color = a->flags & TABLE_GLOW ? tint(255, 200, 80, 0.75f) : tint(110, 230, 180, 0.6f);
            n += quad(&scene[n], c, shadow_uv, color);
            gpu_scene_triangles(cards, SCENE_ADD, scene, n);
            n = 0;
        }
        /* a sliver of paper edge, so piles and flat cards have some thickness */
        if (f.normal.y > 0.5f || f.normal.y < -0.5f) {
            CardPose under = a->now;
            under.pos.y -= 0.022f;
            float edge_uv[4];
            tile_uv(art->back, edge_uv);
            card_corners(&under, &f, 1, 1, c);
            n += quad(&scene[n], c, edge_uv, grey(0.42f * k, 1));
        }
        float uv[4];
        tile_uv(show_face ? face_tile(card) : art->back, uv);
        card_corners(&a->now, &f, 1, 1, c);
        n += quad(&scene[n], c, uv, grey(k, 1));
        gpu_scene_triangles(cards, SCENE_BLEND, scene, n);
    }
}

/* ---- Save states ----
 * Every card's pose and flight, the shuffle in progress and the camera, so
 * a loaded card game looks just as it was. Plain data: no pointers. */
const SaveRegion card_table_save_regions[CARD_TABLE_SAVE_REGIONS] = {
    SAVE_REGION(actors), SAVE_REGION(placed_list), SAVE_REGION(placed_count), SAVE_REGION(deck),
    SAVE_REGION(view), SAVE_REGION(deal_gap), SAVE_REGION(layout_pending), SAVE_REGION(show_t),
    SAVE_REGION(show_riffle), SAVE_REGION(show_cut), SAVE_REGION(show_len), SAVE_REGION(show_round),
    SAVE_REGION(show_land), SAVE_REGION(show_jitter), SAVE_REGION(show_deck), SAVE_REGION(pulse_frame),
    SAVE_REGION(slots), SAVE_REGION(slot_count), SAVE_REGION(fit_target), SAVE_REGION(wanted_target),
    SAVE_REGION(fit_distance), SAVE_REGION(wanted_distance), SAVE_REGION(fit_eased), SAVE_REGION(deal_quiet),
};

void table_after_load(void)
{
    if (placed_count > TABLE_MAX_CARDS) placed_count = TABLE_MAX_CARDS;
    if (slot_count > sizeof(slots) / sizeof(slots[0])) slot_count = 0;
    set_camera(view);
}
