#include "board.h"
#include "audio.h"
#include "board_bot.h"
#include "table_match.h"
#include <math.h>
#include <pspctrl.h>
#include <pspkernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { float x, y, z; } Point3;
typedef struct { float height, radius; } Ring;
typedef enum {
    PLAYING, PLAYER_WON, BOT_WON, DRAW_STALEMATE, DRAW_MATERIAL, DRAW_REPETITION, DRAW_QUIET
} Result;

enum { HISTORY_SIZE = 128, RING_SIDES = 16 };
enum { CUE_MOVE = 1, CUE_LANDING = 2, CUE_CAPTURE = 4 };
static BoardPosition position;
static BoardMove legal[BOARD_MOVE_MAX], last_move;
static uint64_t history[HISTORY_SIZE];
static unsigned legal_count, history_turn;
static BoardMode mode;
static unsigned bot_level = 5;
static BoardTitle game_choice;
static bool local_players, handoff, flipped;
static bool recent_squares[BOARD_SQUARES];

void board_select_game(BoardTitle game, unsigned level, bool two_players)
{
    game_choice = game;
    bot_level = level;
    local_players = two_players;
}

static bool extended(void) { return game_choice >= BOARD_TITLE_XIANGQI; }
static Result result;
static int cursor, selected, promotion_square, promotion_choice;
static unsigned repeated_direction, repeat_wait, bot_frames;
static bool bot_started, in_check;
static bool paused, overhead, have_last, mesh_dirty;
static uint32_t random_state;
enum { SURFACE_TRIANGLES = 1024, SHADOW_TRIANGLES = 1280, MARK_TRIANGLES = 3200 };
typedef struct {
    DrawTriangle *buffers[2];
    unsigned capacity, count, slot;
} BoardMesh;
static DrawTriangle surface_triangles[2][SURFACE_TRIANGLES] __attribute__((aligned(16)));
static DrawTriangle shadow_triangles[2][SHADOW_TRIANGLES] __attribute__((aligned(16)));
static DrawTriangle mark_triangles[2][MARK_TRIANGLES] __attribute__((aligned(16)));
static DrawTriangle piece_triangles[2][MAX_BOARD_TRIANGLES] __attribute__((aligned(16)));
static BoardMesh surface_mesh = {{surface_triangles[0], surface_triangles[1]}, SURFACE_TRIANGLES, 0, 0};
static BoardMesh shadow_mesh = {{shadow_triangles[0], shadow_triangles[1]}, SHADOW_TRIANGLES, 0, 0};
static BoardMesh mark_mesh = {{mark_triangles[0], mark_triangles[1]}, MARK_TRIANGLES, 0, 0};
static BoardMesh piece_mesh = {{piece_triangles[0], piece_triangles[1]}, MAX_BOARD_TRIANGLES, 0, 0};
static BoardMesh *mesh;
static int8_t drawn_cells[TABLE_MAX];
static bool drawn_dead[TABLE_MAX], camera_dirty;
static DrawPoint file_labels[9], rank_labels[10], face_labels[TABLE_MAX];
static const Piece promotions[] = {QUEEN, ROOK, BISHOP, KNIGHT};
static const char *const piece_names[] = {
    "", "Pawn", "Knight", "Bishop", "Rook", "Queen", "King", "Checker", "Crowned checker"
};
static const Color paper = RGB(247, 231, 194);
static const Color gold = RGB(240, 192, 100);
static const Color muted = RGB(181, 166, 141);
static const Color move_color = RGB(115, 216, 185);
static const Color capture_color = RGB(255, 128, 87);

static void prepare_turn(void)
{
    legal_count = board_moves(&position, mode, legal);
    in_check = mode == BOARD_CHESS && board_in_check(&position, position.side);
    if (!legal_count) {
        if (mode == BOARD_CHESS && !in_check)
            result = DRAW_STALEMATE;
        else
            result = position.side == BOARD_LIGHT ? BOT_WON : PLAYER_WON;
    } else if (mode == BOARD_CHESS && board_draw_material(&position)) {
        result = DRAW_MATERIAL;
    } else if (position.quiet >= (mode == BOARD_CHESS ? 100u : 80u)) {
        result = DRAW_QUIET;
    }

    if (position.chain < 0 && result == PLAYING) {
        uint64_t key = board_position_key(&position);
        unsigned span = history_turn < position.quiet ? history_turn : position.quiet;
        unsigned matches = 1;
        for (unsigned ago = 1; ago <= span; ++ago)
            if (key == history[(history_turn - ago) % HISTORY_SIZE]) ++matches;
        history[history_turn++ % HISTORY_SIZE] = key;
        if (matches >= 3) result = DRAW_REPETITION;
    }

    bot_started = false;
    bot_frames = 0;
}

static void start_match(void)
{
    board_start(&position, mode);
    history_turn = 0;
    cursor = mode == BOARD_CHESS ? 52 : 42;
    selected = promotion_square = -1;
    promotion_choice = 0;
    repeated_direction = repeat_wait = 0;
    result = PLAYING;
    have_last = paused = false;
    memset(recent_squares, 0, sizeof(recent_squares));
    mesh_dirty = true;
    prepare_turn();
}

static void play_move(BoardMove move)
{
    int previous_side = position.side;
    bool continuation = position.chain >= 0;
    bool capture = position.squares[move.to] || (move.flags & (MOVE_PASSANT | MOVE_JUMP));
    if (!continuation) memset(recent_squares, 0, sizeof(recent_squares));
    int first_square = continuation ? last_move.from : move.from;
    recent_squares[move.from] = recent_squares[move.to] = true;
    if (move.flags & MOVE_JUMP)
        recent_squares[(move.from + move.to) / 2] = true;
    if (move.flags & MOVE_PASSANT)
        recent_squares[move.to + 8 * previous_side] = true;
    if (move.flags & MOVE_CASTLE) {
        bool short_side = move.to > move.from;
        int rook = move.from + (short_side ? 3 : -4);
        recent_squares[rook] = recent_squares[move.from + (short_side ? 1 : -1)] = true;
    }
    board_play(&position, mode, move);
    last_move = move;
    last_move.from = first_square;
    have_last = true;
    if (local_players && position.side != previous_side) handoff = true;
    promotion_square = -1;
    selected = local_players || position.side == BOARD_LIGHT ? position.chain : -1;
    if (selected >= 0) cursor = selected;
    mesh_dirty = true;
    prepare_turn();
    audio_play(capture ? SFX_WOOD_TAKE : SFX_WOOD_MOVE);
    if (result != PLAYING)
        audio_play(result == PLAYER_WON || (local_players && result == BOT_WON) ? SFX_BOARD_WIN :
                   result == BOT_WON ? SFX_BOARD_LOSS : SFX_DRAW);
    else if (move.promote)
        audio_play(SFX_UPGRADE);
    else if (in_check)
        audio_play(SFX_CHECK);
}

static void place_bot_move(void)
{
    ++bot_frames;
    if (legal_count == 1) {
        if (bot_frames >= 12) play_move(legal[0]);
        return;
    }
    uint32_t started = sceKernelGetSystemTimeLow();
    if (!bot_started) {
        random_state = random_state * 1664525u + 1013904223u;
        board_bot_start(&position, mode, legal, legal_count, bot_level, random_state,
                        history, HISTORY_SIZE, history_turn);
        bot_started = true;
    }
    bool finished = false;
    /* Keep rendering and input active even during a long search. */
    for (unsigned i = 0; i < 45 && sceKernelGetSystemTimeLow() - started < 2600; ++i)
        if ((finished = board_bot_work(4))) break;
    if ((finished && bot_frames >= 14) || bot_frames >= 24 + 39 * bot_level)
        play_move(board_bot_best_move());
}

static unsigned cursor_direction(Input input)
{
    const unsigned arrows = PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT;
    unsigned dir = input.held & arrows;
    if (!dir || (dir & (dir - 1))) {
        repeated_direction = 0;
        return 0;
    }
    if (dir != repeated_direction) {
        repeated_direction = dir;
        repeat_wait = 15;
        return dir;
    }
    if (repeat_wait && --repeat_wait == 0) {
        repeat_wait = 5;
        return dir;
    }
    return 0;
}

static bool selectable(int square)
{
    for (unsigned i = 0; i < legal_count; ++i)
        if (legal[i].from == square) return true;
    return false;
}

static void confirm_square(void)
{
    if (selected == cursor && position.chain < 0) {
        selected = -1;
        audio_play(SFX_CANCEL);
        return;
    }
    for (unsigned i = 0; i < legal_count; ++i) {
        BoardMove move = legal[i];
        if (move.from != selected || move.to != cursor) continue;
        if (mode == BOARD_CHESS && move.promote) {
            promotion_square = cursor;
            promotion_choice = 0;
        } else {
            play_move(move);
        }
        return;
    }
    if (selectable(cursor)) {
        selected = cursor;
        audio_play(SFX_PICK_UP);
    }
}

static void move_cues(uint8_t cues[BOARD_SQUARES])
{
    if (result != PLAYING || (!local_players && position.side != BOARD_LIGHT) || selected < 0) return;
    for (unsigned i = 0; i < legal_count; ++i) {
        BoardMove move = legal[i];
        if (move.from != selected) continue;
        if (move.flags & MOVE_JUMP) {
            cues[move.to] |= CUE_LANDING;
            cues[(move.from + move.to) / 2] |= CUE_CAPTURE;
        } else if (move.flags & MOVE_PASSANT) {
            cues[move.to] |= CUE_LANDING;
            cues[move.to + 8 * position.side] |= CUE_CAPTURE;
        } else {
            cues[move.to] |= position.squares[move.to] ? CUE_CAPTURE : CUE_MOVE;
        }
    }
}

static bool match_finished(void)
{
    return extended() ? table_view()->result != TABLE_LIVE : result != PLAYING;
}

static bool run_ended(void)
{
    return !handoff && match_finished();
}

static void begin_selected(void)
{
    handoff = flipped = false;
    camera_dirty = true;
    if (extended()) {
        paused = false;
        repeated_direction = repeat_wait = 0;
        mesh_dirty = true;
        random_state = random_state * 1664525u + 1013904223u;
        table_match_start((TableGame)(game_choice - BOARD_TITLE_XIANGQI), bot_level,
                          random_state, local_players);
    } else {
        mode = game_choice == BOARD_TITLE_CHESS ? BOARD_CHESS : BOARD_CHECKERS;
        start_match();
        audio_music(mode == BOARD_CHESS ? MUSIC_CHESS : MUSIC_CHECKERS);
    }
}

static void open_game(uint32_t seed, Difficulty value)
{
    (void)value;
    random_state = seed ? seed : 1;
    overhead = false;
    begin_selected();
}

static int active_side(void)
{
    return extended() ? table_view()->position.side : position.side;
}

static unsigned board_direction(unsigned direction)
{
    if (!flipped) return direction;
    switch (direction) {
    case PSP_CTRL_UP: return PSP_CTRL_DOWN;
    case PSP_CTRL_DOWN: return PSP_CTRL_UP;
    case PSP_CTRL_LEFT: return PSP_CTRL_RIGHT;
    case PSP_CTRL_RIGHT: return PSP_CTRL_LEFT;
    default: return 0;
    }
}

static void step(Input input)
{
    if (handoff) {
        if (input.pressed & PSP_CTRL_CROSS) {
            handoff = false;
            bool back = active_side() == BOARD_DARK;
            camera_dirty |= flipped != back;
            flipped = back;
            if (extended()) table_reveal_turn();
            else cursor = last_move.to;
            repeat_wait = 0;
            repeated_direction = input.held & (PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT);
            mesh_dirty = true;
            audio_play(SFX_CONFIRM);
        }
        return;
    }
    if (run_ended()) {
        if (input.pressed & PSP_CTRL_CROSS) begin_selected();
        return;
    }
    if (input.pressed & PSP_CTRL_START) {
        paused = !paused;
        return;
    }
    if (paused) return;
    PERF_PLAY_STEP();

    if (input.pressed & PSP_CTRL_TRIANGLE) {
        overhead = !overhead;
        camera_dirty = true;
        audio_play(SFX_MENU);
    }
    if (extended()) {
        int previous_side = active_side();
        if (table_match_step(input, board_direction(cursor_direction(input)))) mesh_dirty = true;
        if (local_players && active_side() != previous_side) handoff = true;
        return;
    }
    if (!local_players && position.side == BOARD_DARK) {
        place_bot_move();
        return;
    }

    unsigned direction = cursor_direction(input);
    if (promotion_square >= 0) {
        if (direction & PSP_CTRL_LEFT) promotion_choice = (promotion_choice + 3) % 4;
        if (direction & PSP_CTRL_RIGHT) promotion_choice = (promotion_choice + 1) % 4;
        if (input.pressed & PSP_CTRL_CIRCLE) promotion_square = -1;
        if (promotion_square >= 0 && (input.pressed & PSP_CTRL_CROSS)) {
            for (unsigned i = 0; i < legal_count; ++i) {
                BoardMove move = legal[i];
                if (move.from == selected && move.to == promotion_square &&
                    move.promote == promotions[promotion_choice]) {
                    play_move(move);
                    return;
                }
            }
        }
        return;
    }

    direction = board_direction(direction);
    int x = cursor % 8, y = cursor / 8;
    if ((direction & PSP_CTRL_LEFT) && x > 0) --x;
    if ((direction & PSP_CTRL_RIGHT) && x < 7) ++x;
    if ((direction & PSP_CTRL_UP) && y > 0) --y;
    if ((direction & PSP_CTRL_DOWN) && y < 7) ++y;
    int next_cursor = y * 8 + x;
    if (cursor != next_cursor || (input.pressed & (PSP_CTRL_CROSS | PSP_CTRL_CIRCLE))) mesh_dirty = true;
    cursor = next_cursor;
    if ((input.pressed & PSP_CTRL_CIRCLE) && position.chain < 0 && selected >= 0) {
        selected = -1;
        audio_play(SFX_CANCEL);
    }
    if (input.pressed & PSP_CTRL_CROSS) confirm_square();
}

static DrawPoint project(Point3 point)
{
    if (flipped) {
        point.x = -point.x;
        point.z = -point.z;
    }
    bool angled = !extended() && mode == BOARD_CHECKERS && !overhead;
    float x = angled ? point.x * .995f - point.z * .10f : point.x;
    float z = angled ? point.z * .995f + point.x * .10f : point.z;
    float rise = overhead ? .84f : angled ? .68f : .72f;
    float slope = overhead ? .32f : angled ? .60f : .55f;
    float scale = (overhead ? 444.f : angled ? 430.f : 451.f) /
                  (13.0f + z * slope - point.y * rise);
    return (DrawPoint){198 + x * scale, 120 - (z * rise + point.y * slope) * scale};
}

static bool visible_face(DrawPoint a, DrawPoint b, DrawPoint c)
{
    return (b.x - a.x) * (c.y - a.y) < (b.y - a.y) * (c.x - a.x);
}

static void colored_triangle(DrawPoint a, DrawPoint b, DrawPoint c, Color ca, Color cb, Color cc)
{
    if (mesh->count < mesh->capacity)
        mesh->buffers[mesh->slot][mesh->count++] = (DrawTriangle){{draw_vertex(a, ca), draw_vertex(b, cb), draw_vertex(c, cc)}};
}

static void triangle(DrawPoint a, DrawPoint b, DrawPoint c, Color color, bool cull)
{
    if (!cull || visible_face(a, b, c)) colored_triangle(a, b, c, color, color, color);
}

static void quad(Point3 a, Point3 b, Point3 c, Point3 d, Color color, bool cull)
{
    DrawPoint pa = project(a), pb = project(b), pc = project(c), pd = project(d);
    triangle(pa, pb, pc, color, cull);
    triangle(pa, pc, pd, color, cull);
}

static void surface(float x0, float z0, float x1, float z1, float y, Color color)
{
    quad((Point3){x0, y, z0}, (Point3){x1, y, z0}, (Point3){x1, y, z1},
         (Point3){x0, y, z1}, color, false);
}

static Color mix(Color a, Color b, float fraction)
{
    int weight = (int)(fraction * 32 + .5f), inverse = 32 - weight;
    unsigned r = ((a & 31) * inverse + (b & 31) * weight + 16) >> 5;
    unsigned g = (((a >> 5 & 63) * inverse + (b >> 5 & 63) * weight + 16) >> 5);
    unsigned blue = ((a >> 11) * inverse + (b >> 11) * weight + 16) >> 5;
    return (Color)(r | g << 5 | blue << 11);
}

static void graded_quad(Point3 a, Point3 b, Point3 c, Point3 d, Color ca, Color cb, Color cc, Color cd,
                        bool cull)
{
    DrawPoint pa = project(a), pb = project(b), pc = project(c), pd = project(d);
    if (!cull || visible_face(pa, pb, pc)) colored_triangle(pa, pb, pc, ca, cb, cc);
    if (!cull || visible_face(pa, pc, pd)) colored_triangle(pa, pc, pd, ca, cc, cd);
}

static void rim(float outer, float inner, float height, Color color)
{
    surface(-outer, -outer, outer, -inner, height, color);
    surface(-outer, inner, outer, outer, height, color);
    surface(-outer, -inner, -inner, inner, height, color);
    surface(inner, -inner, outer, inner, height, color);
}

static const float circle[RING_SIDES][2] = {
    {1,0}, {.924f,.383f}, {.707f,.707f}, {.383f,.924f}, {0,1},
    {-.383f,.924f}, {-.707f,.707f}, {-.924f,.383f}, {-1,0},
    {-.924f,-.383f}, {-.707f,-.707f}, {-.383f,-.924f}, {0,-1},
    {.383f,-.924f}, {.707f,-.707f}, {.924f,-.383f}
};

static Point3 ring_point(Point3 center, Ring ring, unsigned index)
{
    return (Point3){center.x + ring.radius * circle[index][0], center.y + ring.height,
                    center.z + ring.radius * circle[index][1]};
}

static void round_top(Point3 center, Ring ring, Color color)
{
    DrawPoint first = project(ring_point(center, ring, 0));
    DrawPoint last = project(ring_point(center, ring, 1));
    const unsigned sides = RING_SIDES;
    for (unsigned i = 2; i < sides; ++i) {
        DrawPoint next = project(ring_point(center, ring, i));
        triangle(first, last, next, color, false);
        last = next;
    }
}

static Color piece_color(int side, unsigned shade)
{
    static const Color ivory[] = {
        RGB(101,79,48), RGB(151,123,79), RGB(199,173,118), RGB(234,214,163), RGB(255,244,204)
    };
    static const Color walnut[] = {
        RGB(34,27,28), RGB(59,46,47), RGB(86,69,65), RGB(120,100,91), RGB(163,144,128)
    };
    static const Color red[] = {
        RGB(55,13,17), RGB(98,22,24), RGB(154,36,32), RGB(194,53,42), RGB(235,108,77)
    };
    static const Color charcoal[] = {
        RGB(21,22,25), RGB(37,40,46), RGB(66,67,73), RGB(99,101,105), RGB(144,145,146)
    };
    if (mode == BOARD_CHECKERS) return side == BOARD_LIGHT ? red[shade] : charcoal[shade];
    return side == BOARD_LIGHT ? ivory[shade] : walnut[shade];
}

static void ring_normal(const Ring *rings, unsigned count, unsigned row, float *radial, float *up)
{
    Ring below = rings[row ? row - 1 : row];
    Ring above = rings[row + 1 < count ? row + 1 : row];
    float dy = above.height - below.height;
    float dr = below.radius - above.radius;
    float length = sqrtf(dy * dy + dr * dr);
    *radial = dy / length;
    *up = dr / length;
}

static float ring_light(unsigned i, float radial, float up)
{
    float across = -.54f * circle[i][0] - .48f * circle[i][1];
    if (flipped) across = -across;
    float diffuse = fmaxf(0, radial * across + .69f * up);
    return diffuse * (.79f + .21f * diffuse);
}

static Color turned_color(int side, float light)
{
    float shade = .47f + light * 3.45f;
    unsigned floor = (unsigned)shade;
    return mix(piece_color(side, floor), piece_color(side, floor + 1), shade - floor);
}

static void ring_band(const DrawPoint low[RING_SIDES], const DrawPoint high[RING_SIDES],
                      const Color lower[RING_SIDES], const Color upper[RING_SIDES])
{
    for (unsigned i = 0; i < RING_SIDES; ++i) {
        unsigned j = (i + 1) % RING_SIDES;
        if (visible_face(low[i], low[j], high[j]))
            colored_triangle(low[i], low[j], high[j], lower[i], lower[j], upper[j]);
        if (visible_face(low[i], high[j], high[i]))
            colored_triangle(low[i], high[j], high[i], lower[i], upper[j], upper[i]);
    }
}

static void shaded_top(Point3 center, Ring ring, const Color rim_colors[RING_SIDES], Color fill)
{
    center.y += ring.height;
    DrawPoint mid = project(center);
    ring.height = 0;
    DrawPoint first = project(ring_point(center, ring, 0));
    DrawPoint previous = first;
    for (unsigned i = 1; i < RING_SIDES; ++i) {
        DrawPoint next = project(ring_point(center, ring, i));
        colored_triangle(mid, previous, next, fill, rim_colors[i - 1], rim_colors[i]);
        previous = next;
    }
    colored_triangle(mid, previous, first, fill, rim_colors[RING_SIDES - 1], rim_colors[0]);
}

static void turned(Point3 center, const Ring *rings, unsigned count, int side)
{
    Color lower[RING_SIDES], upper[RING_SIDES];
    DrawPoint low[RING_SIDES], high[RING_SIDES];
    for (unsigned row = 0; row < count; ++row) {
        float radial, up;
        ring_normal(rings, count, row, &radial, &up);
        for (unsigned i = 0; i < RING_SIDES; ++i) {
            float light = ring_light(i, radial, up);
            upper[i] = turned_color(side, row == 0 ? light * .57f : light);
            high[i] = project(ring_point(center, rings[row], i));
        }
        if (row) ring_band(low, high, lower, upper);
        memcpy(low, high, sizeof(low));
        memcpy(lower, upper, sizeof(lower));
    }
    for (unsigned i = 0; i < RING_SIDES; ++i)
        upper[i] = mix(upper[i], piece_color(side, 4), .52f);
    shaded_top(center, rings[count - 1], upper, mix(piece_color(side, 3), piece_color(side, 4), .74f));
}

static void block(Point3 p, float half_x, float half_z, float height, int side)
{
    float x0 = p.x - half_x, x1 = p.x + half_x, z0 = p.z - half_z, z1 = p.z + half_z;
    float y0 = p.y, y1 = p.y + height;
    quad((Point3){x0,y0,z0}, (Point3){x1,y0,z0}, (Point3){x1,y1,z0},
         (Point3){x0,y1,z0}, piece_color(side, 2), false);
    quad((Point3){x0,y0,z1}, (Point3){x0,y0,z0}, (Point3){x0,y1,z0},
         (Point3){x0,y1,z1}, piece_color(side, 3), true);
    quad((Point3){x1,y0,z0}, (Point3){x1,y0,z1}, (Point3){x1,y1,z1},
         (Point3){x1,y1,z0}, piece_color(side, 1), true);
    surface(x0, z0, x1, z1, y1, piece_color(side, 4));
}

static void knight(Point3 center, int side)
{
    static const float silhouette[][2] = {
        {-.24f,.19f}, {.22f,.19f}, {.22f,.43f}, {.31f,.58f}, {.25f,.75f},
        {.12f,.87f}, {.13f,.98f}, {-.01f,.88f}, {-.23f,.79f}, {-.34f,.66f},
        {-.33f,.56f}, {-.16f,.54f}, {-.02f,.62f}, {-.12f,.41f}
    };
    enum { POINTS = sizeof(silhouette) / sizeof(silhouette[0]) };
    Point3 front[POINTS], back[POINTS];
    for (unsigned i = 0; i < POINTS; ++i) {
        front[i] = (Point3){center.x + silhouette[i][0], silhouette[i][1], center.z + (flipped ? .13f : -.13f)};
        back[i] = front[i];
        back[i].z = center.z + (flipped ? -.13f : .13f);
    }
    for (unsigned i = 0; i < POINTS; ++i) {
        unsigned j = (i + 1) % POINTS;
        quad(front[j], front[i], back[i], back[j], piece_color(side, 3), false);
    }
    DrawPoint middle = project((Point3){center.x + .06f, .63f, center.z + (flipped ? .13f : -.13f)});
    for (unsigned i = 0; i < POINTS; ++i) {
        unsigned j = (i + 1) % POINTS;
        triangle(middle, project(front[i]), project(front[j]), piece_color(side, 2 + (i >= 5 && i <= 9)), false);
    }
    DrawPoint eye = project((Point3){center.x - .12f, .76f, center.z + (flipped ? .131f : -.131f)});
    triangle((DrawPoint){eye.x-1,eye.y}, (DrawPoint){eye.x+2,eye.y-1},
             (DrawPoint){eye.x+1,eye.y+1}, piece_color(side, 0), false);
}

static void miniature(int piece, Point3 center)
{
    int side = piece > 0 ? BOARD_LIGHT : BOARD_DARK;
    static const Ring pawn[] = {{0,.30f},{.045f,.34f},{.075f,.33f},{.14f,.25f},{.27f,.125f},
                                {.43f,.09f},{.47f,.145f},{.53f,.177f},{.63f,.172f},{.72f,.105f},{.745f,.035f}};
    static const Ring foot[] = {{0,.32f},{.04f,.36f},{.085f,.35f},{.13f,.30f},{.19f,.24f}};
    static const Ring bishop[] = {{.17f,.24f},{.52f,.12f},{.57f,.24f},{.63f,.21f},
                                  {.72f,.145f},{.79f,.215f},{.94f,.12f},{1.04f,.035f}};
    static const Ring rook[] = {{.17f,.24f},{.30f,.20f},{.60f,.21f},{.65f,.31f},{.77f,.31f}};
    static const Ring queen[] = {{.17f,.25f},{.54f,.14f},{.59f,.27f},{.67f,.21f},
                                 {.78f,.19f},{.96f,.29f},{1.01f,.20f}};
    static const Ring king[] = {{.17f,.26f},{.56f,.15f},{.63f,.30f},{.70f,.25f},
                                {.83f,.21f},{.94f,.30f},{1.02f,.15f}};
    static const Ring checker[] = {{0,.377f},{.032f,.414f},{.064f,.414f},{.076f,.397f},
                                   {.097f,.414f},{.131f,.413f},{.172f,.365f}};
    static const Ring crowned[] = {{0,.377f},{.032f,.414f},{.115f,.414f},{.143f,.369f},
                                   {.158f,.373f},{.193f,.413f},{.272f,.413f},{.315f,.365f}};
    int kind = abs(piece);
    if (kind == MAN || kind == CROWN) {
        if (kind == CROWN) {
            turned(center, crowned, sizeof(crowned) / sizeof(*crowned), side);
            center.y += .143f;
        } else {
            turned(center, checker, sizeof(checker) / sizeof(*checker), side);
        }
        round_top(center, (Ring){.179f,.291f}, piece_color(side, 2));
        round_top(center, (Ring){.183f,.216f}, piece_color(side, 3));
        if (kind == CROWN) {
            surface(center.x-.11f,center.z-.035f,center.x+.11f,center.z+.035f,center.y+.188f,
                    piece_color(side, 0));
            surface(center.x-.035f,center.z-.11f,center.x+.035f,center.z+.11f,center.y+.188f,
                    piece_color(side, 0));
        }
        return;
    }
    if (kind == PAWN) {
        turned(center, pawn, sizeof(pawn) / sizeof(*pawn), side);
        return;
    }
    turned(center, foot, sizeof(foot) / sizeof(*foot), side);
    switch (kind) {
    case KNIGHT: knight(center, side); break;
    case BISHOP: {
        turned(center, bishop, sizeof(bishop) / sizeof(*bishop), side);
        DrawPoint a = project((Point3){center.x - .02f, .87f, center.z + (flipped ? .157f : -.157f)});
        DrawPoint b = project((Point3){center.x + .102f, .97f, center.z + (flipped ? .085f : -.085f)});
        triangle(a, b, (DrawPoint){b.x + 1.5f,b.y + 1}, piece_color(side, 0), false);
        break;
    }
    case ROOK:
        turned(center, rook, sizeof(rook) / sizeof(*rook), side);
        for (int x = -1; x <= 1; x += 2)
            for (int z = -1; z <= 1; z += 2)
                block((Point3){center.x + x*.178f,.77f,center.z + z*.178f}, .071f, .072f, .12f, side);
        break;
    case QUEEN:
        turned(center, queen, sizeof(queen) / sizeof(*queen), side);
        for (unsigned i = 0; i < RING_SIDES; i += RING_SIDES / 4) {
            Point3 tip = ring_point(center, (Ring){.98f,.21f}, i);
            block(tip, .045f, .045f, .11f, side);
        }
        break;
    case KING:
        turned(center, king, sizeof(king) / sizeof(*king), side);
        block((Point3){center.x,1.01f,center.z}, .055f, .066f, .25f, side);
        block((Point3){center.x,1.14f,center.z}, .156f, .060f, .062f, side);
        break;
    }
}

static void ring_mark(Point3 center, float inner, float outer, Color color)
{
    const unsigned sides = RING_SIDES;
    for (unsigned i = 0; i < sides; ++i) {
        unsigned j = i + 1 == sides ? 0 : i + 1;
        quad(ring_point(center, (Ring){0,inner}, i), ring_point(center, (Ring){0,outer}, i),
             ring_point(center, (Ring){0,outer}, j), ring_point(center, (Ring){0,inner}, j), color, false);
    }
}

static void floor_outline(float x, float z, float inset, float width, Color color)
{
    float low = inset, high = 1 - inset;
    surface(x+low,z+low,x+high,z+low+width,0,color);
    surface(x+low,z+high-width,x+high,z+high,0,color);
    surface(x+low,z+low+width,x+low+width,z+high-width,0,color);
    surface(x+high-width,z+low+width,x+high,z+high-width,0,color);
}

static void wood_square(int at, Color base)
{
    float x = at % 8 - 4, z = 3 - at / 8;
    Color light = RGB(252,224,181), shade = RGB(65,41,28);
    unsigned grain = (unsigned)at * 2654435761u;
    Color near = mix(base, shade, .07f + (grain >> 29) * .009f);
    Color far = mix(base, light, .075f + (grain >> 29) * .009f);
    graded_quad((Point3){x,0,z}, (Point3){x+1,0,z}, (Point3){x+1,0,z+1}, (Point3){x,0,z+1},
                near, base, far, mix(base, light, .07f), false);
    for (unsigned i = 0; i < 5; ++i) {
        grain = grain * 1664525u + 1013904223u;
        float start = .10f + .175f * i + (grain >> 29) * .009f;
        float end = start + ((int)(grain >> 26 & 7) - 3) * .017f;
        float width = .018f + (grain >> 23 & 3) * .009f;
        Color streak = mix(base, i & 1 ? light : shade, .09f + (grain >> 20 & 3) * .027f);
        graded_quad((Point3){x+start,0,z}, (Point3){x+start+width,0,z},
                    (Point3){x+end+width,0,z+1}, (Point3){x+end,0,z+1},
                    streak, mix(streak, base, .38f), mix(streak, far, .55f), mix(streak, far, .42f), false);
    }
}

static Point3 table_center(int at, int w, int h)
{
    return (Point3){(at % w + .5f) * 8 / w - 4, 0, 4 - (at / w + .5f) * 8 / h};
}

static void board_line(Point3 a, Point3 b, float width, Color color)
{
    float dx = b.x - a.x, dz = b.z - a.z;
    float length = sqrtf(dx * dx + dz * dz);
    float x = dz * width / length, z = -dx * width / length;
    quad((Point3){a.x-x,a.y,a.z-z}, (Point3){a.x+x,a.y,a.z+z},
         (Point3){b.x+x,b.y,b.z+z}, (Point3){b.x-x,b.y,b.z-z}, color, false);
}

static void grid_line(Point3 a, Point3 b, float width, Color color)
{
    DrawPoint p = project(a), q = project(b);
    float dx = q.x - p.x, dy = q.y - p.y;
    float scale = (width * .5f) / sqrtf(dx * dx + dy * dy);
    DrawPoint tangent = {dx * scale, dy * scale};
    /* Extend by half the width so ink meets at intersections and outer corners. */
    DrawPoint start = {p.x - tangent.x, p.y - tangent.y};
    DrawPoint end = {q.x + tangent.x, q.y + tangent.y};
    DrawPoint tl = {start.x - tangent.y, start.y + tangent.x};
    DrawPoint tr = {start.x + tangent.y, start.y - tangent.x};
    DrawPoint br = {end.x + tangent.y, end.y - tangent.x};
    DrawPoint bl = {end.x - tangent.y, end.y + tangent.x};
    triangle(tl, tr, br, color, false);
    triangle(tl, br, bl, color, false);
}

static void table_grid(TableGame game, int w, int h)
{
    bool reversi = game == REVERSI;
    Color wood = game == GO ? RGB(199,144,78) : RGB(199,150,99);
    Color ink = reversi ? RGB(10,61,47) : RGB(79,50,32);
    for (int col = 0; col < w; ++col) {
        float x = -4 + col * 8.f / w, right = -4 + (col + 1) * 8.f / w;
        Color base = reversi ? RGB(38,119,84) : mix(wood, ink, (col % 3) * .045f);
        Color near = mix(base, ink, .12f);
        graded_quad((Point3){x,0,-4}, (Point3){right,0,-4}, (Point3){right,0,4},
                    (Point3){x,0,4}, near, near, base, base, false);
        if (!reversi) {
            for (int strand = 1; strand <= 4; ++strand) {
                float mid = x + (right - x) * (.16f * strand + .05f);
                board_line((Point3){mid,0,-4}, (Point3){mid + .09f,0,4},
                           .008f, mix(base, ink, .09f + .04f * (strand % 2)));
            }
        }
    }

    bool squares = game == SHOGI || reversi;
    float left = squares ? -4 : table_center(0,w,h).x;
    float right = -left, far = squares ? 4 : table_center(0,w,h).z;
    for (int row = 0; row <= h - !squares; ++row) {
        float z = squares ? 4 - row * 8.f / h : table_center(row*w,w,h).z;
        grid_line((Point3){left,0,z}, (Point3){right,0,z}, 1.45f, ink);
    }
    for (int col = 0; col <= w - !squares; ++col) {
        float x = squares ? -4 + col * 8.f / w : table_center(col,w,h).x;
        if (game == XIANGQI && col > 0 && col < w - 1) {
            float river = table_center(4*w,w,h).z;
            grid_line((Point3){x,0,-far}, (Point3){x,0,-river}, 1.45f, ink);
            grid_line((Point3){x,0,river}, (Point3){x,0,far}, 1.45f, ink);
        } else {
            grid_line((Point3){x,0,-far}, (Point3){x,0,far}, 1.45f, ink);
        }
    }
    if (game == XIANGQI) {
        for (int start = 0; start <= 7 * w; start += 7 * w) {
            grid_line(table_center(start+3,w,h), table_center(start+2*w+5,w,h), 1.45f, ink);
            grid_line(table_center(start+5,w,h), table_center(start+2*w+3,w,h), 1.45f, ink);
        }
    } else if (game == GO) {
        const int stars[] = {20,24,40,56,60};
        for (unsigned i = 0; i < sizeof(stars)/sizeof(stars[0]); ++i)
            round_top(table_center(stars[i],w,h), (Ring){0,.055f}, ink);
    } else if (game == REVERSI) {
        for (int z = -2; z <= 2; z += 4)
            for (int x = -2; x <= 2; x += 4)
                round_top((Point3){x,0,z}, (Ring){0,.048f}, ink);
    }
}

static void table_disk(Point3 center, float radius, float height, Color base, Color top, bool rounded)
{
    Ring rings[] = {
        {0, radius * .89f}, {height * .37f, radius},
        {height * .73f, radius * (rounded ? .91f : .98f)},
        {height, radius * (rounded ? .63f : .88f)}
    };
    Color lower[RING_SIDES], upper[RING_SIDES];
    DrawPoint low[RING_SIDES], high[RING_SIDES];
    Color specular = mix(top, RGB(255, 248, 232), rounded ? .29f : .11f);
    const unsigned count = sizeof(rings) / sizeof(*rings);
    for (unsigned row = 0; row < count; ++row) {
        float radial, up;
        ring_normal(rings, count, row, &radial, &up);
        for (unsigned i = 0; i < RING_SIDES; ++i) {
            upper[i] = mix(base, specular, .23f * row + .31f * ring_light(i, radial, up));
            high[i] = project(ring_point(center, rings[row], i));
        }
        if (row) ring_band(low, high, lower, upper);
        memcpy(low, high, sizeof(low));
        memcpy(lower, upper, sizeof(lower));
    }
    shaded_top(center, rings[count - 1], upper, specular);
}

static void shogi_tile(Point3 center, int piece)
{
    static const float coordinates[5][2] = {
        {-.32f,-.31f}, {.32f,-.31f}, {.25f,.19f}, {0,.36f}, {-.25f,.19f}
    };
    float scale = abs(piece) == S_KING ? 1 : abs(piece) == S_PAWN ? .83f : .93f;
    float facing = piece > 0 ? 1 : -1;
    Point3 top[5], rim_points[5], bottom[5];
    for (unsigned i = 0; i < 5; ++i) {
        float dx = facing * coordinates[i][0] * scale;
        float dz = facing * coordinates[i][1] * scale;
        top[i] = (Point3){center.x + dx * .92f, .155f - dz * .15f * facing, center.z + dz * .92f};
        bottom[i] = (Point3){center.x + dx, 0, center.z + dz};
        rim_points[i] = (Point3){bottom[i].x, top[i].y - .04f, bottom[i].z};
    }
    Color wood = piece > 0 ? RGB(246,209,142) : RGB(207,164,108);
    for (unsigned i = 0; i < 5; ++i) {
        unsigned j = (i + 1) % 5;
        Color shadow = mix(wood,RGB(67,37,25),.59f);
        Color edge = mix(wood,RGB(103,60,30),.31f + (i % 3) * .11f);
        graded_quad(bottom[i],bottom[j],rim_points[j],rim_points[i],shadow,shadow,edge,edge,true);
        graded_quad(rim_points[i],rim_points[j],top[j],top[i],edge,edge,wood,wood,true);
    }
    for (unsigned i = 1; i < 4; ++i) {
        colored_triangle(project(top[0]),project(top[i]),project(top[i+1]),
                         mix(wood,RGB(137,82,40),.26f),wood,
                         mix(wood,RGB(255,233,182),.40f));
    }
    for (int i = 0; i < 4; ++i) {
        float across = -.19f + i * .12f;
        Point3 a = {center.x + facing * across * scale, .195f, center.z - facing * .243f * scale};
        Point3 b = {center.x + facing * (across + .015f) * scale, .133f, center.z + facing * .14f * scale};
        board_line(a,b,.006f,mix(wood,RGB(112,67,35),.13f));
    }
}

static void build_table_marks(void)
{
    const TableView *view = table_view();
    int w = table_width(view->game), h = table_height(view->game);
    bool active = !view->result && (local_players || view->position.side > 0 || view->review);
    bool intersections = view->game == XIANGQI || view->game == GO;
    for (int at = 0; at < w * h; ++at) {
        Point3 p = table_center(at,w,h);
        if (view->have_last && (at == view->last.to || at == view->last.from))
            ring_mark(p,.375f,.399f,RGB(240,176,81));
        else if (local_players && view->last_affected[at])
            ring_mark(p,.353f,.395f,RGB(208,149,73));
        if (!active) continue;
        if (!view->review && (view->hints[at] & TABLE_MARK_TAKE))
            ring_mark(p,.381f,.417f,capture_color);
        if (!view->review && (view->hints[at] & TABLE_MARK_MOVE) && (view->game != GO || at == view->cursor)) {
            round_top(p,(Ring){0,.12f},RGB(30,83,65));
            round_top(p,(Ring){0,.078f},move_color);
        }
        if (at == view->selected)
            ring_mark(p,.382f,.421f,move_color);
        if (at == view->cursor) {
            float x = 3.94f / w, z = 3.93f / h;
            if (intersections) { x *= .97f; z *= .97f; }
            Color cursor_color = view->dead[at] ? capture_color : gold;
            surface(p.x-x,p.z-z,p.x+x,p.z-z+.035f,0,cursor_color);
            surface(p.x-x,p.z+z-.035f,p.x+x,p.z+z,0,cursor_color);
            surface(p.x-x,p.z-z,p.x-x+.035f,p.z+z,0,cursor_color);
            surface(p.x+x-.035f,p.z-z,p.x+x,p.z+z,0,cursor_color);
        }
        if (view->dead[at]) {
            board_line((Point3){p.x-.15f,0,p.z-.15f},(Point3){p.x+.15f,0,p.z+.15f},.028f,capture_color);
            board_line((Point3){p.x-.15f,0,p.z+.15f},(Point3){p.x+.15f,0,p.z-.15f},.028f,capture_color);
        }
    }
}

static void build_table_pieces(void)
{
    const TableView *view = table_view();
    int w = table_width(view->game), h = table_height(view->game);
    float radius = view->game == XIANGQI ? .337f : view->game == REVERSI ? .376f : .319f;
    mesh = &shadow_mesh;
    for (int at = 0; at < w * h; ++at) {
        if (!view->position.cells[at] || view->dead[at]) continue;
        Point3 p = table_center(at,w,h);
        p.x += flipped ? -.047f : .047f;
        p.z += flipped ? .050f : -.050f;
        round_top(p, (Ring){0,radius+.025f}, view->game == REVERSI ? RGB(23,86,58) : RGB(135,87,53));
    }
    mesh = &piece_mesh;
    for (int i = 0; i < w * h; ++i) {
        int at = flipped ? w * h - 1 - i : i;
        int piece = view->position.cells[at];
        if (!piece || view->dead[at]) continue;
        Point3 p = table_center(at,w,h);
        if (view->game == SHOGI) {
            shogi_tile(p,piece);
        } else if (view->game == XIANGQI) {
            table_disk(p,radius,.198f,piece > 0 ? RGB(122,42,29) : RGB(79,51,33),
                       piece > 0 ? RGB(239,190,128) : RGB(226,203,170),false);
            p.y = .199f;
            ring_mark(p,.228f,.247f,piece > 0 ? RGB(160,43,28) : RGB(74,55,41));
        } else {
            bool go = view->game == GO;
            table_disk(p,radius,go ? .18f : .13f,piece > 0 ? RGB(29,31,34) : RGB(172,164,145),
                       piece > 0 ? RGB(58,65,72) : RGB(248,237,216),go);
        }
    }
}

static void project_board_labels(void)
{
    bool tables = extended();
    TableGame game = table_view()->game;
    int w = tables ? table_width(game) : 8, h = tables ? table_height(game) : 8;
    float edge = tables ? 4.13f : 4.15f;
    if (!flipped) edge = -edge;
    for (int i = 0; i < w; ++i) {
        float x = tables ? table_center(i,w,h).x : i - 3.5f;
        file_labels[i] = project((Point3){x,.03f,edge});
    }
    for (int i = 0; i < h; ++i) {
        float z = tables ? table_center(i*w,w,h).z : 3.5f - i;
        rank_labels[i] = project((Point3){edge,.03f,z});
    }
    if (tables && (game == XIANGQI || game == SHOGI)) {
        for (int at = 0; at < w * h; ++at) {
            Point3 p = table_center(at,w,h);
            p.y = game == XIANGQI ? .20f : .16f;
            face_labels[at] = project(p);
        }
    }
}

static void draw_board_labels(void)
{
    bool tables = extended();
    const TableView *view = table_view();
    int w = tables ? table_width(view->game) : 8, h = tables ? table_height(view->game) : 8;
    for (int i = 0; i < w; ++i) {
        char text[] = {(char)('a' + i),0};
        ui_center((int)file_labels[i].x,(int)file_labels[i].y-4,1,paper,text);
    }
    for (int i = 0; i < h; ++i) {
        int rank = h - i;
        char text[] = {(char)(rank == 10 ? '1' : '0' + rank), rank == 10 ? '0' : 0, 0};
        ui_center((int)rank_labels[i].x,(int)rank_labels[i].y-4,1,paper,text);
    }
    if (tables && (view->game == XIANGQI || view->game == SHOGI)) {
        for (int at = 0; at < w * h; ++at) {
            int piece = view->position.cells[at];
            if (!piece) continue;
            DrawPoint face = face_labels[at];
            Color ink = (view->game == XIANGQI && piece > 0) || (view->game == SHOGI && abs(piece) >= S_TOKIN)
                        ? RGB(134,35,26) : RGB(52,34,24);
            ui_center((int)face.x,(int)face.y-4,1,ink,table_piece_symbol(view->game,piece));
        }
    }
}

static void board_frame(void)
{
    const float outer = 4.36f, edge = 4.29f;
    float x = flipped ? -outer : outer, face_x = flipped ? -edge : edge;
    float z = -x, face_z = -face_x;
    quad((Point3){-outer,-.25f,z}, (Point3){outer,-.25f,z},
         (Point3){outer,-.07f,z}, (Point3){-outer,-.07f,z}, RGB(66,43,27), false);
    quad((Point3){x,-.25f,-outer}, (Point3){x,-.25f,outer},
         (Point3){x,-.07f,outer}, (Point3){x,-.07f,-outer}, RGB(54,35,22), false);
    quad((Point3){-outer,-.07f,z}, (Point3){outer,-.07f,z},
         (Point3){edge,0,face_z}, (Point3){-edge,0,face_z}, RGB(173,122,75), false);
    quad((Point3){x,-.07f,-outer}, (Point3){x,-.07f,outer},
         (Point3){face_x,0,edge}, (Point3){face_x,0,-edge}, RGB(134,91,53), false);
    rim(edge, 4.22f, 0, RGB(164,113,68));
    rim(4.22f, 4.045f, 0, RGB(110,72,43));
    rim(4.045f, 4.0f, 0, RGB(214,164,103));
}

static void reset_mesh(BoardMesh *layer)
{
    /* The previous frame may still be reading the current slot. */
    layer->slot ^= 1;
    layer->count = 0;
}

static void build_surface(void)
{
    reset_mesh(&surface_mesh);
    mesh = &surface_mesh;
    board_frame();
    if (extended()) {
        TableGame game = table_view()->game;
        table_grid(game, table_width(game), table_height(game));
        return;
    }
    /* A continuous base prevents dark cracks between quantized tile edges. */
    surface(-4, -4, 4, 4, 0, RGB(215,184,134));
    for (int at = 0; at < 64; ++at) {
        bool dark = (at / 8 + at % 8) & 1;
        wood_square(at, dark ? RGB(122,85,58) : RGB(215,184,134));
    }
}

static void build_classic_marks(void)
{
    bool active = result == PLAYING && (local_players || position.side == BOARD_LIGHT);
    uint8_t cues[64] = {0};
    move_cues(cues);
    for (int at = 0; at < 64; ++at) {
        float x = at % 8 - 4, z = 3 - at / 8;
        Point3 center = {x+.5f,0,z+.5f};
        bool recent = have_last && (local_players ? recent_squares[at] :
                                   (last_move.from == at || last_move.to == at));
        if (recent) floor_outline(x, z, .025f, .055f, RGB(244,188,89));
        if (cues[at] & CUE_CAPTURE) ring_mark(center, .432f, .487f, capture_color);
        if (cues[at] & CUE_LANDING) ring_mark(center, .112f, .184f, capture_color);
        else if (cues[at] & CUE_MOVE) {
            round_top(center, (Ring){0,.159f}, RGB(31,80,68));
            round_top(center, (Ring){0,.112f}, move_color);
        }
        if (active && at == selected) floor_outline(x, z, .035f, .043f, move_color);
        if (active && at == cursor) floor_outline(x, z, .115f, .044f, gold);
    }
}

static void build_classic_pieces(void)
{
    mesh = &shadow_mesh;
    for (int at = 0; at < 64; ++at) {
        if (!position.squares[at]) continue;
        Point3 center = {at % 8 - 3.5f, 0, 3.5f - at / 8};
        bool dark = (at / 8 + at % 8) & 1;
        Color tile = dark ? RGB(119,83,58) : RGB(207,178,132);
        round_top((Point3){center.x + (flipped ? -.12f : .12f), 0, center.z + (flipped ? .073f : -.073f)},
                  (Ring){0,mode == BOARD_CHESS ? .386f : .418f}, mix(tile, RGB(56,38,29), .36f));
        round_top((Point3){center.x + (flipped ? -.058f : .058f), 0, center.z + (flipped ? .042f : -.042f)},
                  (Ring){0,mode == BOARD_CHESS ? .34f : .383f}, mix(tile, RGB(55,37,29), .65f));
    }
    mesh = &piece_mesh;
    /* Draw far pieces first in screen order, including the oblique view. */
    for (int i = 0; i < BOARD_SQUARES; ++i) {
        int at = mode == BOARD_CHECKERS && !overhead ? i ^ 7 : i;
        if (flipped) at = BOARD_SQUARES - 1 - at;
        if (position.squares[at])
            miniature(position.squares[at], (Point3){at % 8 - 3.5f,0,3.5f - at / 8});
    }
}

static void update_board_meshes(void)
{
    const TableView *view = table_view();
    bool tables = extended();
    const int8_t *cells = tables ? view->position.cells : position.squares;
    size_t count = tables ? sizeof(view->position.cells) : sizeof(position.squares);
    if (camera_dirty) {
        build_surface();
        project_board_labels();
    }
    if (camera_dirty || memcmp(drawn_cells, cells, count) ||
        (tables && memcmp(drawn_dead, view->dead, sizeof(drawn_dead)))) {
        reset_mesh(&shadow_mesh);
        reset_mesh(&piece_mesh);
        if (tables) build_table_pieces();
        else build_classic_pieces();
        memcpy(drawn_cells, cells, count);
        if (tables) memcpy(drawn_dead, view->dead, sizeof(drawn_dead));
    }
    if (camera_dirty || mesh_dirty) {
        reset_mesh(&mark_mesh);
        mesh = &mark_mesh;
        if (tables) build_table_marks();
        else build_classic_marks();
    }
    camera_dirty = mesh_dirty = false;
}

const char *board_title_name(BoardTitle choice)
{
    if (choice >= BOARD_TITLE_XIANGQI) return table_names[choice - BOARD_TITLE_XIANGQI];
    return choice == BOARD_TITLE_CHESS ? "Chess" : "Checkers";
}

static const char *result_text(void)
{
    static const char *const text[] = {
        "", "You win", "Bot wins", "Stalemate", "Insufficient material", "Repeated position", "No progress"
    };
    return text[result];
}

void board_panel_header(const char *game, unsigned level)
{
    char text[16];
    ui_panel(BOARD_PANEL_X, 13, BOARD_PANEL_W, 239);
    int scale = label_width(2, game) <= BOARD_PANEL_INNER ? 2 : 1;
    label(BOARD_PANEL_TEXT, scale == 2 ? 23 : 27, scale, paper, game);
    if (local_players) snprintf(text, sizeof(text), "2 players");
    else snprintf(text, sizeof(text), "Bot level %u", level);
    label(BOARD_PANEL_TEXT, 46, 1, muted, text);
    rect(BOARD_PANEL_TEXT, 62, BOARD_PANEL_INNER, 1, UI_BORDER);
}

void board_panel_detail(int y, Color color, const char *text)
{
    char first[40];
    if (label_width(1, text) <= BOARD_PANEL_INNER) {
        label(BOARD_PANEL_TEXT, y, 1, color, text);
        return;
    }

    size_t split = 0;
    for (size_t i = 0; text[i] && i < sizeof(first) - 1; ++i) {
        first[i] = text[i];
        first[i + 1] = 0;
        if (label_width(1, first) > BOARD_PANEL_INNER) break;
        if (text[i] == ' ') split = i;
    }
    if (!split) return;
    first[split] = 0;
    label(BOARD_PANEL_TEXT, y, 1, color, first);
    label(BOARD_PANEL_TEXT, y + 12, 1, color, text + split + 1);
}

void board_panel_result(const char *title, const char *detail, MenuAction focus)
{
    label(BOARD_PANEL_TEXT, 76, 1, gold, title);
    board_panel_detail(98, muted, detail);
    ui_action(BOARD_PANEL_X + 4, 135, BOARD_PANEL_W - 8, 25,
              "Retry", BUTTON_CONFIRM, focus == MENU_PRIMARY);
    ui_action(BOARD_PANEL_X + 4, 165, BOARD_PANEL_W - 8, 25,
              "Title", BUTTON_BACK, focus == MENU_PICKER);
}

static void draw_match_panel(MenuAction focus)
{
    char text[32];
    const int x = BOARD_PANEL_TEXT;
    board_panel_header(board_title_name(game_choice), bot_level);
    if (result != PLAYING) {
        const char *title = result >= DRAW_STALEMATE ? "Draw" :
                            !local_players ? result_text() :
                            result == PLAYER_WON ? "Player 1 wins" : "Player 2 wins";
        const char *detail = result >= DRAW_STALEMATE ? result_text() :
                             mode == BOARD_CHESS ? "Checkmate" : "";
        board_panel_result(title, detail, focus);
        return;
    }

    bool light = position.side == BOARD_LIGHT;
    bool human = local_players || light;
    const char *turn = local_players ? (light ? "Player 1 turn" : "Player 2 turn") :
                       light ? "Your turn" : "Bot thinking";
    label(x, 76, 1, human ? gold : paper, turn);
    if (in_check)
        label(x, 94, 1, capture_color, human ? "In check" : "Bot in check");
    else if (position.chain >= 0) label(x, 94, 1, gold, "Jump again");
    else if (mode == BOARD_CHECKERS && legal_count && (legal[0].flags & MOVE_JUMP))
        label(x, 94, 1, gold, "Must capture");
    else label(x, 94, 1, muted, mode == BOARD_CHESS ? (light ? "Play white" : "Play black") :
                               light ? "Play red" : "Play dark");

    if (promotion_square >= 0) {
        label(x, 120, 1, paper, "Promote pawn");
        for (int i = 0; i < 4; ++i) {
            int left = x + (i % 2) * 31;
            int top = 136 + (i / 2) * 21;
            static const char *const initials[] = {"Q","R","B","N"};
            ui_card(left, top, 27, 18, i == promotion_choice);
            ui_center(left + 13, top + 4, 1, paper, initials[i]);
        }
        label(x, 181, 1, gold, piece_names[promotions[promotion_choice]]);
        prompt(x, 200, BUTTON_CONFIRM, paper, "Promote");
        prompt(x, 223, BUTTON_BACK, muted, "Cancel");
        return;
    }

    int piece = abs(position.squares[cursor]);
    snprintf(text, sizeof(text), "%c%d  %s", 'a' + cursor % 8, 8 - cursor / 8,
             piece == CROWN ? "Crown" : piece_names[piece]);
    board_panel_detail(119, paper, text);
    if (have_last) {
        snprintf(text, sizeof(text), "%c%d - %c%d", 'a' + last_move.from % 8,
                 8 - last_move.from / 8, 'a' + last_move.to % 8, 8 - last_move.to / 8);
        label(x, 146, 1, muted, text);
    }
    if (human) {
        prompt(x, 166, BUTTON_CONFIRM, paper, selected >= 0 ? "Move" : "Select");
        if (selected >= 0 && position.chain < 0) prompt(x, 184, BUTTON_BACK, muted, "Cancel");
    }
    prompt(x, 205, BUTTON_TRIANGLE, muted, "View");
    prompt(x - 2, 226, BUTTON_START, muted, "Pause");
}

static void draw_handoff(void)
{
    bool second = active_side() == BOARD_DARK;
    const Color blue = RGB(128, 193, 249);
    rect(0, 0, WIDTH, HEIGHT, UI_BG);
    ui_panel(36, 22, 408, 224);
    ui_center(WIDTH / 2, 45, 1, UI_MUTED, board_title_name(game_choice));
    disk(233, 76, 6, blue);
    disk(233, 76, 4, UI_CARD);
    disk(248, 78, 5, blue);
    disk(248, 78, 3, UI_CARD);
    disk(233, 91, 9, blue);
    disk(248, 92, 7, blue);
    disk(233, 92, 6, UI_CARD);
    disk(248, 93, 4, UI_CARD);
    rect(223, 93, 34, 9, UI_CARD);
    const char *title = match_finished() ? "Match complete" :
                        extended() && table_view()->review ? "Review the score" :
                        second ? "Player 2's turn" : "Player 1's turn";
    ui_center(WIDTH / 2, 110, 3, UI_TEXT, title);
    ui_center(WIDTH / 2, 157, 1, UI_MUTED,
              second ? "Pass the PSP to Player 2" : "Pass the PSP to Player 1");
    ui_action(175, 184, 130, 27, "Continue", BUTTON_CONFIRM, true);
}

static void draw(MenuAction focus)
{
    if (handoff) {
        draw_handoff();
        return;
    }
    if (paused) {
        ui_game_menu(board_title_name(game_choice), "Paused", true, false, focus);
        return;
    }
    if (!run_ended()) PERF_PLAY_DRAW();
    gpu_begin();
    rect(0, 0, WIDTH, HEIGHT, mode == BOARD_CHESS ? RGB(15,19,23) : RGB(15,26,34));
    if (camera_dirty || mesh_dirty) update_board_meshes();
    const DrawTriangleBatch layers[] = {
        {surface_mesh.buffers[surface_mesh.slot], surface_mesh.count},
        {shadow_mesh.buffers[shadow_mesh.slot], shadow_mesh.count},
        {mark_mesh.buffers[mark_mesh.slot], mark_mesh.count},
        {piece_mesh.buffers[piece_mesh.slot], piece_mesh.count},
    };
    gpu_triangles(layers, sizeof(layers) / sizeof(*layers));
    draw_board_labels();
    if (extended()) table_draw_panel(focus);
    else draw_match_panel(focus);
}

static bool pause_menu_open(void) { return paused; }

const Game board_game = {
    "Board games", "Six classic games", open_game, step, draw,
    pause_menu_open, run_ended, NULL
};
