#include "puzzles.h"

#include "audio.h"
#include "flow_modes.h"
#include "flow_view.h"
#include "mahjong_view.h"
#include "mahjong_modes.h"
#include "savestate.h"
#include "warehouse_modes.h"
#include "warehouse_view.h"
#include <pspctrl.h>
#include <pspkernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __3DS__
#include "platform_3ds.h"
#endif

enum { UNDO_CAPACITY = 64, PUZZLE_TAP = 200, MJ_PAGE_BACK = 312, MJ_PAGE_FORWARD, MJ_MENU_TAP = 400, FLOW_MENU_TAP = 500, CRATE_MENU_TAP = 600 };

typedef struct { int x, y, cell_w, cell_h, cols, rows; } PuzzleGrid;
#ifdef __3DS__
static PuzzleGrid touch_grid;
static bool pipe_drag;
static int drag_cell;
#endif
typedef struct {
    PuzzleBoard board;
    uint16_t moves;
    uint8_t cursor;
    int8_t active;
} PuzzlePosition;

typedef struct {
    PuzzlePosition position;
    uint32_t seed;
    uint8_t level;
} PuzzleSave;

static PuzzleKind kind;
static PuzzleSave session;
static PuzzlePosition history[UNDO_CAPACITY];
static uint16_t undo_count, undo_head;
static bool paused, picking, has_level, redraw_notice;
static bool mahjong_3d = true, flow_3d = true, crate_3d = true;

typedef enum { CRATE_MODES_MENU, CRATE_CLASSIC_MENU, CRATE_SIZE_MENU, CRATE_STAGE_MENU,
               CRATE_TOOLS_MENU, CRATE_RECORDS_MENU } CratePage;
static CratePage crate_page, crate_return;
static CrateRun crate;
static CrateProfile crate_profile;
static unsigned crate_choice, crate_setup, crate_par, stuck_crates;
static bool dead_squares[WAREHOUSE_CELLS], crate_show_dead, crate_save_failed;
static uint32_t crate_tick;

typedef enum { FLOW_MODES_MENU, FLOW_CLASSIC_MENU, FLOW_SIZE_MENU, FLOW_STAGE_MENU,
               FLOW_TOOLS_MENU, FLOW_RECORDS_MENU } FlowPage;
static FlowPage flow_page, flow_return;
static FlowRun flow;
static FlowProfile flow_profile;
static PipeBoard flow_answer;
static uint32_t flow_tick, flow_hint_until;
static unsigned flow_choice, flow_setup, flow_clear_frames;
static int flow_hint;
static bool flow_save_failed;

typedef enum { MJ_MODES, MJ_LAYOUTS, MJ_STAGES, MJ_TOOLS, MJ_GALLERY, MJ_RECORDS } MahjongPage;
static MahjongPage mahjong_page, gallery_return;
static MahjongRun mahjong;
static MahjongProfile profile;
static uint32_t mahjong_tick, hint_until;
static int hint_first, hint_second;
static unsigned starting_pairs, clear_frames, reward_coins;
static unsigned menu_choice, setup_mode;
static bool profile_write_failed;
static uint32_t seed_stream;

static Color pipe_color(unsigned index) { return flow_color(flow_profile.palette, index); }
static const Color tile_colors[] = {RGB(167, 71, 64), RGB(32, 110, 95), RGB(59, 87, 150)};
static const Color floor_color = RGB(38, 56, 62);

static uint32_t next_seed(void)
{
    seed_stream = seed_stream * 1664525u + 1013904223u;
    return seed_stream;
}

static void update_crate_warnings(void)
{
    stuck_crates = warehouse_stuck(&session.position.board.warehouse, dead_squares);
}

static void reset_position(void)
{
    session.position = (PuzzlePosition){.active = -1};
    if (kind == PUZZLE_FLOW)
        flow_generate(&session.position.board.pipe, &flow_answer, &flow, session.level, session.seed);
    else if (kind == PUZZLE_MAHJONG && mahjong.format && session.level == PUZZLE_RANDOM)
        mahjong_build(&session.position.board.tile, &mahjong, session.seed);
    else if (kind == PUZZLE_WAREHOUSE)
        crate_par = crate_make(&session.position.board.warehouse, &crate, session.level, session.seed);
    else
        puzzle_build(&session.position.board, kind, session.level, session.seed);
    if (kind == PUZZLE_FLOW) {
        session.position.cursor = session.position.board.pipe.ends[0][0];
        flow_view_deal();
        flow_hint = -1;
    } else if (kind == PUZZLE_MAHJONG) {
        mahjong_view_deal();
        hint_first = hint_second = -1;
        for (int i = 0; i < TILE_CELLS; ++i)
            if (tile_free(&session.position.board.tile, i)) {
                session.position.cursor = (uint8_t)(i % TILE_LAYER);
                break;
            }
    } else if (kind == PUZZLE_WAREHOUSE) {
        session.position.cursor = session.position.board.warehouse.player;
        warehouse_dead_squares(&session.position.board.warehouse, dead_squares);
        update_crate_warnings();
        warehouse_view_reset();
    }
    redraw_notice = false;
}

static void start_level(unsigned level)
{
    session.level = (uint8_t)level;
    session.seed = next_seed();
    undo_head = undo_count = 0;
    picking = false;
    has_level = true;
    reset_position();
}

static unsigned remaining_pairs(void)
{
    unsigned n = 0;
    for (int i = 0; i < TILE_CELLS; ++i) n += session.position.board.tile.face[i] != 0;
    return n / 2;
}

static void use_mahjong_music(void)
{
    static const MusicTrack tracks[MJ_MUSIC] = {MUSIC_MAHJONG, MUSIC_MAHJONG_RAIN, MUSIC_MAHJONG_LANTERNS};
    audio_music(tracks[profile.music]);
}

static uint32_t daily_stamp(void)
{
    uint16_t year;
    uint8_t month, day, hour, minute;
    if (!save_clock(&year, &month, &day, &hour, &minute)) return 20000101;
    return year * 10000u + month * 100u + day;
}

static void begin_crate(unsigned mode, unsigned level, unsigned boxes, unsigned stage)
{
    crate = (CrateRun){.mode = (uint8_t)mode, .boxes = (uint8_t)boxes, .stage = (uint16_t)stage, .format = 1};
    if (mode == CRATE_DAILY) crate.date = daily_stamp();
    start_level(level);
    crate_tick = sceKernelGetSystemTimeLow();
    audio_music(MUSIC_CRATES);
}

static void begin_flow(unsigned mode, unsigned level, unsigned size, unsigned round)
{
    flow = (FlowRun){.mode = (uint8_t)mode, .size = (uint8_t)size, .round = (uint16_t)round, .format = 1};
    if (mode == FLOW_DAILY) flow.date = daily_stamp();
    start_level(level);
    flow_clear_frames = 0;
    flow_tick = sceKernelGetSystemTimeLow();
    audio_music(MUSIC_PATHS);
}

static void start_mahjong_board(unsigned mode, unsigned layout, unsigned stage)
{
    mahjong = (MahjongRun){.mode = (uint8_t)mode, .layout = (uint8_t)layout, .stage = (uint16_t)stage, .format = 2};
    session.level = PUZZLE_RANDOM;
    session.seed = next_seed();
    if (mode == MJ_DAILY) {
        mahjong.daily_stamp = daily_stamp();
        session.seed = mahjong.daily_stamp ^ 0xd6a11933u;
    }
    undo_head = undo_count = 0;
    picking = false;
    has_level = true;
    reset_position();
    starting_pairs = remaining_pairs();
    clear_frames = reward_coins = 0;
    mahjong_tick = sceKernelGetSystemTimeLow();
    use_mahjong_music();
}

#ifdef BENCH
void puzzle_bench_warehouse(void)
{
    begin_crate(CRATE_CAMPAIGN, PUZZLE_RANDOM, 3, CRATE_STAGES - 1);
}

void puzzle_bench_flow(void)
{
    begin_flow(FLOW_ZEN, PUZZLE_RANDOM, PIPE_SIDE_MAX, 0);
}

void puzzle_bench_mahjong(void)
{
    start_mahjong_board(MJ_CLASSIC, MJ_RANDOM, 0);
}
#endif

static void start_puzzle(PuzzleKind title, uint32_t seed)
{
    kind = title;
    seed_stream = seed;
    start_level(0);
    picking = true;
    has_level = false;
#ifdef __3DS__
    pipe_drag = false;
#endif
    paused = false;
    audio_music(MUSIC_MENU);
}

static void start_flow(uint32_t seed, Difficulty difficulty)
{
    (void)difficulty;
    flow = (FlowRun){0};
    start_puzzle(PUZZLE_FLOW, seed);
    flow_load(&flow_profile);
    flow_page = FLOW_MODES_MENU;
    flow_choice = flow_setup = 0;
    flow_clear_frames = 0;
    flow_save_failed = false;
    flow_tick = sceKernelGetSystemTimeLow();
}
static void start_mahjong(uint32_t seed, Difficulty difficulty)
{
    (void)difficulty;
    mahjong = (MahjongRun){0};
    start_puzzle(PUZZLE_MAHJONG, seed);
    mahjong_profile_load(&profile);
    mahjong_page = MJ_MODES;
    menu_choice = setup_mode = 0;
    profile_write_failed = false;
    mahjong_tick = sceKernelGetSystemTimeLow();
}
static void start_warehouse(uint32_t seed, Difficulty difficulty)
{
    (void)difficulty;
    crate = (CrateRun){0};
    start_puzzle(PUZZLE_WAREHOUSE, seed);
    crate_profile_load(&crate_profile);
    crate_page = CRATE_MODES_MENU;
    crate_choice = crate_setup = 0;
    crate_show_dead = crate_save_failed = false;
    crate_tick = sceKernelGetSystemTimeLow();
}

static void remember(PuzzlePosition previous, unsigned moves)
{
    history[undo_head] = previous;
    undo_head = (undo_head + 1) % UNDO_CAPACITY;
    if (undo_count < UNDO_CAPACITY) ++undo_count;
    unsigned total = (unsigned)session.position.moves + moves;
    session.position.moves = (uint16_t)(total > UINT16_MAX ? UINT16_MAX : total);
    if (kind == PUZZLE_FLOW) {
        unsigned spent = flow.spent + moves;
        flow.spent = (uint16_t)(spent > UINT16_MAX ? UINT16_MAX : spent);
    }
    redraw_notice = false;
}

static bool same_crates(const WarehouseBoard *a, const WarehouseBoard *b)
{
    return a->count == b->count && !memcmp(a->box, b->box, a->count);
}

static void undo(void)
{
    if (!undo_count || (kind == PUZZLE_FLOW && flow.finished) ||
        (kind == PUZZLE_WAREHOUSE && crate.finished) || (kind == PUZZLE_MAHJONG &&
                        ((mahjong.mode == MJ_CHALLENGE && mahjong.undos >= MJ_UNDO_LIMIT) || mahjong.cleared))) {
        audio_play(SFX_DENIED);
        return;
    }
    if (kind == PUZZLE_MAHJONG && mahjong.undos < UINT8_MAX) ++mahjong.undos;
    if (kind == PUZZLE_FLOW && flow.undos < UINT8_MAX) ++flow.undos;
    undo_head = (undo_head + UNDO_CAPACITY - 1) % UNDO_CAPACITY;
    if (kind == PUZZLE_WAREHOUSE) {
        bool reversed_push = !same_crates(&session.position.board.warehouse, &history[undo_head].board.warehouse);
        if (reversed_push && crate.pushes) --crate.pushes;
        if (crate.assists < UINT8_MAX) ++crate.assists;
    }
    session.position = history[undo_head];
    if (kind == PUZZLE_WAREHOUSE) {
        update_crate_warnings();
        warehouse_view_reset();
    }
    --undo_count;
    if (kind == PUZZLE_FLOW) {
        flow_view_clear();
        flow_hint = -1;
    }
    if (kind == PUZZLE_MAHJONG) {
        mahjong_view_clear();
        hint_first = hint_second = -1;
    }
    redraw_notice = false;
    audio_play(SFX_CANCEL);
}

static void undo_last_push(void)
{
    if (crate.finished) { audio_play(SFX_DENIED); return; }
    const PuzzlePosition *later = &session.position;
    for (unsigned n = 1; n <= undo_count; ++n) {
        unsigned at = (undo_head + UNDO_CAPACITY - n) % UNDO_CAPACITY;
        const PuzzlePosition *earlier = &history[at];
        /* Old slots could contain the position from before a Retry. */
        if (earlier->moves >= later->moves && later->moves != UINT16_MAX) break;
        later = earlier;
        if (same_crates(&session.position.board.warehouse, &earlier->board.warehouse)) continue;
        undo_head = (at + 1) % UNDO_CAPACITY;
        undo_count -= (uint16_t)(n - 1);
        undo();
        picking = false;
        return;
    }
    audio_play(SFX_DENIED);
}

static int active_tile(const TileBoard *board, int cell)
{
    return board->face[cell + TILE_LAYER] ? cell + TILE_LAYER : cell;
}

static void do_select(void)
{
    PuzzlePosition *position = &session.position;
    PuzzlePosition previous = *position;
    if (kind == PUZZLE_FLOW) {
        if (position->active >= 0) {
            position->active = -1;
            audio_play(SFX_CONFIRM);
            return;
        }
        int pair;
        if (!pipe_begin(&position->board.pipe, position->cursor, &pair)) {
            audio_play(SFX_DENIED);
            return;
        }
        position->active = (int8_t)pair;
        if (memcmp(&previous.board.pipe, &position->board.pipe, sizeof(PipeBoard))) remember(previous, 1);
        audio_play(SFX_CONFIRM);
    } else if (kind == PUZZLE_MAHJONG) {
        int tile = active_tile(&position->board.tile, position->cursor);
        if (!tile_free(&position->board.tile, tile)) {
            audio_play(SFX_DENIED);
        } else if (position->active < 0 || tile == position->active) {
            position->active = (int8_t)(tile == position->active ? -1 : tile);
            audio_play(SFX_CONFIRM);
        } else if (tile_match(&position->board.tile, position->active, tile)) {
            mahjong_view_match(position->active, tile, previous.board.tile.face[tile]);
            if (mahjong.mode == MJ_GRAVITY) {
                tile_drop(&position->board.tile);
                mahjong_view_drop(&previous.board.tile, &position->board.tile);
            }
            hint_first = hint_second = -1;
            position->active = -1;
            remember(previous, 1);
            audio_play(SFX_WOOD_TAKE);
        } else if (mahjong.mode == MJ_MEMORY && mahjong.elapsed_us > 5000000u) {
            hint_first = tile;
            hint_second = -1;
            hint_until = mahjong.elapsed_us + 750000u;
            audio_play(SFX_DENIED);
        } else {
            position->active = (int8_t)tile;
            audio_play(SFX_CONFIRM);
        }
    }
}

static unsigned flow_cell_count(void)
{
    unsigned side = session.position.board.pipe.side;
    return side * side;
}

static bool flow_over(void)
{
    if (flow.finished) return false;
    unsigned seconds = flow_time_limit(&flow, session.position.board.pipe.side);
    unsigned moves = flow_move_limit(&flow, flow_cell_count());
    return (seconds && flow.elapsed_us >= seconds * 1000000u) || (moves && flow.spent >= moves);
}

static void crate_motion(PuzzlePosition previous, const uint8_t *route, unsigned moves)
{
    WarehouseBoard *now = &session.position.board.warehouse;
    const WarehouseBoard *before = &previous.board.warehouse;
    bool push = !same_crates(before, now);
    bool dock = false;
    if (push) {
        if (crate.pushes < UINT16_MAX) ++crate.pushes;
        if (crate.spent < UINT16_MAX) ++crate.spent;
        for (unsigned i = 0; i < now->count; ++i)
            dock |= before->box[i] != now->box[i] && now->terrain[now->box[i]] == WAREHOUSE_TARGET;
    }
    session.position.cursor = now->player;
    remember(previous, moves);
    warehouse_view_motion(before, now, route, moves);
    update_crate_warnings();
    audio_play(dock ? SFX_STAT_APPLIED : push ? SFX_WOOD_MOVE : SFX_MENU);
}

static void move_cursor(int dx, int dy)
{
    if (kind == PUZZLE_FLOW && flow_over()) return;
    PuzzlePosition *position = &session.position;
    PuzzlePosition previous = *position;
    if (kind == PUZZLE_WAREHOUSE) {
        if (!warehouse_move(&position->board.warehouse, dx, dy)) return;
        crate_motion(previous, NULL, 1);
        return;
    }
    int width = kind == PUZZLE_MAHJONG ? TILE_W : position->board.pipe.side;
    int height = kind == PUZZLE_MAHJONG ? TILE_H : width;
    int next = puzzle_neighbor(position->cursor, width, height, dx, dy);
    if (next < 0) return;
    if (kind == PUZZLE_FLOW && position->active >= 0) {
        if (!pipe_extend(&position->board.pipe, position->active, next)) {
            audio_play(SFX_DENIED);
            return;
        }
        if (pipe_connected(&position->board.pipe, (unsigned)position->active)) {
            flow_view_connect((unsigned)position->active);
            position->active = -1;
            audio_play(SFX_PATH_LINK);
        }
        remember(previous, 1);
    }
    position->cursor = (uint8_t)next;
}

#ifdef __3DS__
static void touch_cell(int cell)
{
    PuzzlePosition *position = &session.position;
    int cols = touch_grid.cols;
    if (cell < 0 || cell >= cols * touch_grid.rows) return;
    if (kind == PUZZLE_WAREHOUSE) {
        PuzzlePosition previous = *position;
        uint8_t route[WAREHOUSE_CELLS];
        unsigned moves = warehouse_tap_route(&position->board.warehouse, cell, route);
        if (moves) crate_motion(previous, route, moves);
    } else if (kind == PUZZLE_MAHJONG || position->active < 0 || cell == position->cursor) {
        position->cursor = (uint8_t)cell;
        do_select();
    } else {
        int dx = cell % cols - position->cursor % cols, dy = cell / cols - position->cursor / cols;
        /* Fill any straight cells skipped between touch samples. A diagonal
         * sample alone does not tell us which side of the corner was touched. */
        if (dx && dy) return;
        int distance = abs(dx) + abs(dy);
        dx = (dx > 0) - (dx < 0);
        dy = (dy > 0) - (dy < 0);
        while (distance-- && position->active >= 0) {
            int before = position->cursor;
            move_cursor(dx, dy);
            if (position->cursor == before) break;
        }
    }
}

static void switch_touched_pipe(int cell)
{
    PuzzlePosition *position = &session.position;
    const PipeBoard *board = &position->board.pipe;
    for (unsigned p = 0; p < board->pairs; ++p)
        if ((int)p != position->active && (board->ends[p][0] == cell || board->ends[p][1] == cell)) {
            position->active = -1;
            break;
        }
}

static bool puzzle_touch_step(int tapped)
{
    if (tapped >= PUZZLE_TAP && tapped < PUZZLE_TAP + WAREHOUSE_CELLS) {
        drag_cell = tapped - PUZZLE_TAP;
        if (kind == PUZZLE_FLOW && session.position.active >= 0) switch_touched_pipe(drag_cell);
        touch_cell(drag_cell);
        pipe_drag = kind == PUZZLE_FLOW && session.position.active >= 0 && drag_cell == session.position.cursor;
        return true;
    }
    if (!pipe_drag) return false;
    int x, y;
    if (!bottom_touch_position(&x, &y) || session.position.active < 0) {
        pipe_drag = false;
        return false;
    }
    x -= touch_grid.x;
    y -= touch_grid.y;
    if (x >= 0 && x < touch_grid.cols * touch_grid.cell_w &&
        y >= 0 && y < touch_grid.rows * touch_grid.cell_h) {
        int cell = y / touch_grid.cell_h * touch_grid.cols + x / touch_grid.cell_w;
        if (cell != drag_cell) {
            drag_cell = cell;
            if (cell != session.position.cursor) touch_cell(cell);
        }
    }
    return true;
}
#endif

/* Repeat a held direction to cross the larger boards without repeated taps.
 * Menus keep the normal press-only behavior. */
static unsigned play_direction(Input input)
{
    static unsigned last, frames;
    unsigned held = input.held & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT | PSP_CTRL_UP | PSP_CTRL_DOWN);
    if (!held || (held & (held - 1))) {
        last = frames = 0;
        return 0;
    }
    if (held != last || (input.pressed & held)) {
        last = held;
        frames = 0;
        return input.pressed & held;
    }
    ++frames;
    return frames >= 18 && (frames - 18) % 6 == 0 ? held : 0;
}

enum { MJ_HINT_ACTION, MJ_SHUFFLE_ACTION, MJ_RETRY_ACTION, MJ_MODES_ACTION, MJ_COLLECTION_ACTION, MJ_TOOL_COUNT };
static const char *const tools_labels[MJ_TOOL_COUNT] = {"Hint", "Shuffle", "Retry", "Game modes", "Collection"};
enum { COLLECTION_MUSIC = MJ_SKINS * 2, COLLECTION_TITLES = COLLECTION_MUSIC + MJ_MUSIC,
       COLLECTION_COUNT = COLLECTION_TITLES + 3 };
static const char *const collection_labels[COLLECTION_COUNT] = {
    "Ivory tiles", "Glacier tiles", "Rose tiles", "Jade table", "Midnight table", "Plum table",
    "Courtyard", "Rain on Jade", "Paper Lanterns", "Apprentice", "Tile Keeper", "Jade Master"
};
static const unsigned cosmetic_cost[] = {0, 25, 50};

static void save_profile(void)
{
    profile_write_failed = !mahjong_profile_save(&profile);
}

static void retry_mahjong(void)
{
    mahjong.elapsed_us = 0;
    mahjong.hints = mahjong.undos = mahjong.shuffles = mahjong.cleared = 0;
    clear_frames = reward_coins = 0;
    undo_head = undo_count = 0;
    reset_position();
    picking = false;
    redraw_notice = true;
    audio_play(SFX_CANCEL);
}

static void open_mahjong_page(MahjongPage page, unsigned focus)
{
    mahjong_page = page;
    menu_choice = focus;
    picking = true;
    audio_play(SFX_MENU);
}

static bool tool_available(unsigned action)
{
    if (action == MJ_HINT_ACTION) return !mahjong.cleared && !mahjong_timed_out(&mahjong) &&
        (mahjong.mode != MJ_CHALLENGE || mahjong.hints < MJ_HINT_LIMIT);
    if (action == MJ_SHUFFLE_ACTION) return !mahjong.cleared && !mahjong_timed_out(&mahjong) &&
        mahjong.mode != MJ_GRAVITY && mahjong.mode != MJ_ZEN && (mahjong.mode != MJ_CHALLENGE || mahjong.shuffles < MJ_SHUFFLE_LIMIT);
    return true;
}

static void use_tool(unsigned action)
{
    if (!tool_available(action)) {
        audio_play(SFX_DENIED);
        return;
    }
    PuzzlePosition *position = &session.position;
    if (action == MJ_HINT_ACTION) {
        if (!tile_hint(&position->board.tile, &hint_first, &hint_second)) {
            audio_play(SFX_DENIED);
            return;
        }
        if (mahjong.hints < UINT8_MAX) ++mahjong.hints;
        hint_until = mahjong.elapsed_us + 3500000u;
        picking = false;
        audio_play(SFX_CONFIRM);
    } else if (action == MJ_SHUFFLE_ACTION) {
        PuzzlePosition previous = *position;
        if (!tile_shuffle(&position->board.tile, session.seed + mahjong.shuffles + mahjong.elapsed_us)) {
            audio_play(SFX_DENIED);
            return;
        }
        if (mahjong.shuffles < UINT8_MAX) ++mahjong.shuffles;
        hint_first = hint_second = -1;
        position->active = -1;
        mahjong_view_deal();
        remember(previous, 0);
        picking = false;
        audio_play(SFX_CARD_SHUFFLE);
    } else if (action == MJ_RETRY_ACTION) {
        retry_mahjong();
    } else if (action == MJ_MODES_ACTION) {
        open_mahjong_page(MJ_MODES, mahjong.mode);
    } else {
        gallery_return = MJ_TOOLS;
        open_mahjong_page(MJ_GALLERY, 0);
    }
}

typedef struct { bool unlocked, equipped; unsigned cost; } CollectionItem;

static CollectionItem collection_item(unsigned index)
{
    if (index >= COLLECTION_TITLES) {
        unsigned title = index - COLLECTION_TITLES;
        return (CollectionItem){title < mahjong_titles_unlocked(&profile), profile.title == title, 0};
    }
    if (index >= COLLECTION_MUSIC) {
        unsigned track = index - COLLECTION_MUSIC;
        return (CollectionItem){track < mahjong_music_unlocked(&profile), profile.music == track, 0};
    }
    unsigned skin = index % MJ_SKINS;
    bool tile = index < MJ_SKINS;
    unsigned owned = tile ? profile.sets : profile.backgrounds;
    return (CollectionItem){(owned & (1u << skin)) != 0, (tile ? profile.skin : profile.background) == skin,
                            cosmetic_cost[skin]};
}

static void equip_item(unsigned index)
{
    CollectionItem item = collection_item(index);
    if (index >= COLLECTION_MUSIC) {
        if (!item.unlocked) { audio_play(SFX_DENIED); return; }
        if (index >= COLLECTION_TITLES) profile.title = (uint8_t)(index - COLLECTION_TITLES);
        else {
            profile.music = (uint8_t)(index - COLLECTION_MUSIC);
            use_mahjong_music();
        }
    } else {
        unsigned skin = index % MJ_SKINS;
        bool tile = index < MJ_SKINS;
        if (!item.unlocked) {
            if (profile.coins < item.cost) { audio_play(SFX_DENIED); return; }
            profile.coins -= item.cost;
            if (tile) profile.sets |= 1u << skin;
            else profile.backgrounds |= 1u << skin;
        }
        if (tile) profile.skin = (uint8_t)skin;
        else profile.background = (uint8_t)skin;
    }
    save_profile();
    audio_play(SFX_CONFIRM);
}

static unsigned mahjong_menu_count(void)
{
    switch (mahjong_page) {
    case MJ_MODES: return MJ_MODE_COUNT + 1;
    case MJ_LAYOUTS: return MJ_LAYOUT_COUNT;
    case MJ_STAGES: return mahjong_adventure_unlocked(&profile) + 1;
    case MJ_TOOLS: return MJ_TOOL_COUNT;
    case MJ_GALLERY: return sizeof(collection_labels) / sizeof(collection_labels[0]);
    case MJ_RECORDS: return MJ_MODE_COUNT;
    }
    return 0;
}

/* Wrapped vertical movement stays in the selected column on short last rows. */
static unsigned move_menu_choice(unsigned choice, unsigned total, unsigned direction, bool list)
{
    int stride = list ? 1 : 2;
    int delta = direction == PSP_CTRL_LEFT ? -1 : direction == PSP_CTRL_RIGHT ? 1 :
                direction == PSP_CTRL_UP ? -stride : direction == PSP_CTRL_DOWN ? stride : 0;
    if (total < 2 || !delta) return choice;
    unsigned next = (unsigned)((int)choice + (int)total + delta) % total;
    if (!list && (direction & (PSP_CTRL_UP | PSP_CTRL_DOWN)) && next % 2 != choice % 2)
        next = (next + (delta < 0 ? total - 1 : 1)) % total;
    return next;
}

static void step_mahjong_menu(Input input, int tapped)
{
    unsigned keys = input.pressed;
    unsigned total = mahjong_menu_count();
    unsigned direction = menu_dpad_press(input);
    bool list = mahjong_page == MJ_STAGES || mahjong_page == MJ_RECORDS;
    int page_delta = 0;
    if (mahjong_page == MJ_LAYOUTS) {
        if (tapped == MJ_PAGE_BACK || (keys & PSP_CTRL_LTRIGGER)) page_delta = -1;
        else if (tapped == MJ_PAGE_FORWARD || (keys & PSP_CTRL_RTRIGGER)) page_delta = 1;
    }
    if (page_delta) {
        int pages = (MJ_LAYOUT_COUNT + MJ_LAYOUT_PAGE_SIZE - 1) / MJ_LAYOUT_PAGE_SIZE;
        int current = (int)menu_choice / MJ_LAYOUT_PAGE_SIZE;
        menu_choice = (unsigned)((current + pages + page_delta) % pages) * MJ_LAYOUT_PAGE_SIZE;
        audio_play(SFX_MENU);
    } else {
        unsigned next = move_menu_choice(menu_choice, total, direction, list);
        if (next != menu_choice) audio_play(SFX_MENU);
        menu_choice = next;
    }
    if (tapped >= MJ_MENU_TAP && (unsigned)(tapped - MJ_MENU_TAP) < total) {
        menu_choice = (unsigned)(tapped - MJ_MENU_TAP);
        keys |= PSP_CTRL_CROSS;
    }
    if (keys & PSP_CTRL_CIRCLE) {
        if (mahjong_page == MJ_RECORDS) open_mahjong_page(MJ_GALLERY, 0);
        else if (mahjong_page == MJ_GALLERY) open_mahjong_page(gallery_return, 0);
        else if (mahjong_page == MJ_LAYOUTS || mahjong_page == MJ_STAGES) open_mahjong_page(MJ_MODES, setup_mode);
        else picking = false;
        return;
    }
    if ((keys & PSP_CTRL_RTRIGGER) && mahjong_page == MJ_GALLERY) {
        open_mahjong_page(MJ_RECORDS, has_level ? mahjong.mode : 0);
        return;
    }
    if (!(keys & PSP_CTRL_CROSS)) return;
    switch (mahjong_page) {
    case MJ_MODES:
        if (menu_choice == MJ_MODE_COUNT) {
            gallery_return = MJ_MODES;
            open_mahjong_page(MJ_GALLERY, 0);
        } else {
            setup_mode = menu_choice;
            if (mahjong_choose_layout(setup_mode)) open_mahjong_page(MJ_LAYOUTS, 0);
            else if (setup_mode == MJ_ADVENTURE) open_mahjong_page(MJ_STAGES, mahjong_adventure_unlocked(&profile));
            else start_mahjong_board(setup_mode, MJ_RANDOM, 0);
        }
        break;
    case MJ_LAYOUTS: start_mahjong_board(setup_mode, menu_choice, 0); break;
    case MJ_STAGES: start_mahjong_board(MJ_ADVENTURE, MJ_RANDOM, menu_choice); break;
    case MJ_TOOLS: use_tool(menu_choice); break;
    case MJ_GALLERY: equip_item(menu_choice); break;
    case MJ_RECORDS: break;
    }
}

static void advance_mahjong(void)
{
    if (mahjong.mode == MJ_ADVENTURE && mahjong.stage + 1 == MJ_ADVENTURE_LEVELS)
        open_mahjong_page(MJ_MODES, MJ_ADVENTURE);
    else if (mahjong.mode == MJ_DAILY)
        open_mahjong_page(MJ_MODES, MJ_DAILY);
    else
        start_mahjong_board(mahjong.mode, mahjong.layout, mahjong.stage < UINT16_MAX ? mahjong.stage + 1u : mahjong.stage);
}

static void record_mahjong_clear(void)
{
    if (mahjong.cleared) return;
    mahjong.cleared = 1;
    clear_frames = 0;
    reward_coins = mahjong_reward(&profile, &mahjong, session.seed, starting_pairs);
    save_profile();
    audio_play(SFX_BOARD_WIN);
}

enum { FLOW_TOOL_HINT, FLOW_TOOL_RETRY, FLOW_TOOL_MODES, FLOW_TOOL_RECORDS, FLOW_TOOL_COUNT };
static const char *const flow_tools[FLOW_TOOL_COUNT] = {"Hint", "Retry", "Game modes", "Records"};

static void open_flow_page(FlowPage page, unsigned focus)
{
    flow_page = page;
    flow_choice = focus;
    picking = true;
#ifdef __3DS__
    pipe_drag = false;
#endif
    audio_play(SFX_MENU);
}

static void show_flow_hint(void)
{
    if (flow.finished || flow_over()) {
        audio_play(SFX_DENIED);
        return;
    }
    int pair = flow_hint_pair(&session.position.board.pipe, &flow_answer, session.position.active);
    if (pair < 0) {
        audio_play(SFX_DENIED);
        return;
    }
    if (flow_hint != pair && flow.hints < UINT8_MAX) ++flow.hints;
    flow_hint = pair;
    flow_hint_until = flow.elapsed_us + 7000000u;
    picking = false;
    audio_play(SFX_CONFIRM);
}

static void retry_flow(void)
{
    flow.elapsed_us = 0;
    flow.spent = flow.hints = flow.undos = flow.finished = 0;
    flow_clear_frames = undo_head = undo_count = 0;
    reset_position();
    picking = false;
    redraw_notice = true;
    audio_play(SFX_CANCEL);
}

static unsigned flow_menu_count(void)
{
    switch (flow_page) {
    case FLOW_MODES_MENU: return FLOW_MODE_COUNT + 1;
    case FLOW_CLASSIC_MENU: return PUZZLE_RANDOM + 1;
    case FLOW_SIZE_MENU: return 4;
    case FLOW_STAGE_MENU: return flow_unlocked_stage(&flow_profile) + 1;
    case FLOW_TOOLS_MENU: return FLOW_TOOL_COUNT;
    case FLOW_RECORDS_MENU: return FLOW_PALETTES;
    }
    return 1;
}

static void choose_flow_palette(unsigned index)
{
    if (index >= flow_unlocked_palettes(&flow_profile)) {
        audio_play(SFX_DENIED);
        return;
    }
    flow_profile.palette = (uint8_t)index;
    flow_save_failed = !flow_save(&flow_profile);
    audio_play(SFX_CONFIRM);
}

static void step_flow_menu(Input input, int tapped)
{
    unsigned key = input.pressed;
    unsigned direction = menu_dpad_press(input);
    unsigned total = flow_menu_count();
    unsigned next = move_menu_choice(flow_choice, total, direction, flow_page == FLOW_STAGE_MENU);
    if (next != flow_choice) audio_play(SFX_MENU);
    flow_choice = next;
    if (tapped >= FLOW_MENU_TAP && (unsigned)(tapped - FLOW_MENU_TAP) < total) {
        flow_choice = (unsigned)(tapped - FLOW_MENU_TAP);
        key |= PSP_CTRL_CROSS;
    }
    if (key & PSP_CTRL_CIRCLE) {
        if (flow_page == FLOW_CLASSIC_MENU || flow_page == FLOW_SIZE_MENU || flow_page == FLOW_STAGE_MENU)
            open_flow_page(FLOW_MODES_MENU, flow_setup);
        else if (flow_page == FLOW_RECORDS_MENU)
            open_flow_page(flow_return, flow_return == FLOW_TOOLS_MENU ? FLOW_TOOL_RECORDS : FLOW_MODE_COUNT);
        else if (has_level) picking = false;
        return;
    }
    if (!(key & PSP_CTRL_CROSS)) return;
    switch (flow_page) {
    case FLOW_MODES_MENU:
        flow_setup = flow_choice;
        if (flow_setup == FLOW_CLASSIC) open_flow_page(FLOW_CLASSIC_MENU, 0);
        else if (flow_setup == FLOW_ZEN || flow_setup == FLOW_TIME || flow_setup == FLOW_PRECISION)
            open_flow_page(FLOW_SIZE_MENU, 0);
        else if (flow_setup == FLOW_CAMPAIGN) open_flow_page(FLOW_STAGE_MENU, flow_unlocked_stage(&flow_profile));
        else if (flow_setup == FLOW_MODE_COUNT) {
            flow_return = FLOW_MODES_MENU;
            open_flow_page(FLOW_RECORDS_MENU, flow_profile.palette);
        } else begin_flow(flow_setup, PUZZLE_RANDOM, 0, 0);
        break;
    case FLOW_CLASSIC_MENU: begin_flow(FLOW_CLASSIC, flow_choice, 0, 0); break;
    case FLOW_SIZE_MENU: begin_flow(flow_setup, PUZZLE_RANDOM, flow_choice < 3 ? 5 + flow_choice : 0, 0); break;
    case FLOW_STAGE_MENU: begin_flow(FLOW_CAMPAIGN, PUZZLE_RANDOM, 0, flow_choice); break;
    case FLOW_TOOLS_MENU:
        if (flow_choice == FLOW_TOOL_HINT) show_flow_hint();
        else if (flow_choice == FLOW_TOOL_RETRY) retry_flow();
        else if (flow_choice == FLOW_TOOL_MODES) open_flow_page(FLOW_MODES_MENU, flow.mode);
        else {
            flow_return = FLOW_TOOLS_MENU;
            open_flow_page(FLOW_RECORDS_MENU, flow_profile.palette);
        }
        break;
    case FLOW_RECORDS_MENU: choose_flow_palette(flow_choice); break;
    }
}

static void advance_flow(void)
{
    if (flow.mode == FLOW_DAILY || (flow.mode == FLOW_CAMPAIGN && flow.round + 1 == FLOW_STAGES)) {
        open_flow_page(FLOW_MODES_MENU, flow.mode);
    } else {
        unsigned level = session.level < PUZZLE_RANDOM ? session.level + 1u : PUZZLE_RANDOM;
        unsigned round = flow.round < UINT16_MAX - 1 ? flow.round + 1u : flow.round;
        begin_flow(flow.mode, level, flow.size, round);
    }
}

static void record_flow_clear(void)
{
    if (flow.finished) return;
    flow.finished = 1;
    flow_clear_frames = 0;
    flow_hint = -1;
    flow_view_win();
    uint32_t key = flow.mode == FLOW_CLASSIC && session.level < PUZZLE_RANDOM ?
                   0xf6713c3au + session.level : session.seed;
    flow_record(&flow_profile, &flow, flow_cell_count(), session.position.moves, key);
    flow_save_failed = !flow_save(&flow_profile);
    audio_play(SFX_BOARD_WIN);
}

static bool flow_actions(unsigned key, bool solved)
{
    if (key & PSP_CTRL_RTRIGGER) {
        flow_3d = !flow_3d;
        audio_play(SFX_MENU);
        return true;
    }
    if (key & PSP_CTRL_LTRIGGER) {
        open_flow_page(FLOW_TOOLS_MENU, 0);
        return true;
    }
    if ((key & PSP_CTRL_TRIANGLE) || (flow_over() && (key & PSP_CTRL_CROSS))) {
        retry_flow();
        return true;
    }
    if (flow_over()) return true;
    if (solved && (key & PSP_CTRL_CROSS)) {
        advance_flow();
        return true;
    }
    return false;
}

enum { CRATE_TOOL_UNDO_PUSH, CRATE_TOOL_HAZARDS, CRATE_TOOL_RETRY, CRATE_TOOL_MODES,
       CRATE_TOOL_RECORDS, CRATE_TOOL_COUNT };
static const char *const crate_tools[CRATE_TOOL_COUNT] = {
    "Undo last push", "Show dead squares", "Retry", "Game modes", "Records & themes"
};

static const char *crate_limit_notice(void)
{
    if (crate.finished) return NULL;
    unsigned pushes = crate_push_budget(&crate, crate_par);
    if (pushes && crate.spent >= pushes) return "Out of pushes";
    unsigned seconds = crate_time_budget(&crate, session.position.board.warehouse.count);
    return seconds && crate.elapsed_us >= seconds * 1000000u ? "Time expired" : NULL;
}

static void open_crate_page(CratePage page, unsigned focus)
{
    crate_page = page;
    crate_choice = focus;
    picking = true;
    audio_play(SFX_MENU);
}

static void retry_crate(void)
{
    crate.elapsed_us = 0;
    crate.pushes = crate.spent = crate.assists = crate.finished = 0;
    undo_head = undo_count = 0;
    reset_position();
    picking = false;
    redraw_notice = true;
    audio_play(SFX_CANCEL);
}

static unsigned crate_menu_count(void)
{
    switch (crate_page) {
    case CRATE_MODES_MENU: return CRATE_MODE_COUNT + 1;
    case CRATE_CLASSIC_MENU: return PUZZLE_RANDOM + 1;
    case CRATE_SIZE_MENU: return 3;
    case CRATE_STAGE_MENU: return crate_unlocked(&crate_profile) + 1;
    case CRATE_TOOLS_MENU: return CRATE_TOOL_COUNT;
    case CRATE_RECORDS_MENU: return CRATE_THEMES;
    }
    return 1;
}

static void step_crate_menu(Input input, int tapped)
{
    unsigned key = input.pressed, direction = menu_dpad_press(input);
    unsigned total = crate_menu_count();
    unsigned next = move_menu_choice(crate_choice, total, direction, crate_page == CRATE_STAGE_MENU);
    if (next != crate_choice) audio_play(SFX_MENU);
    crate_choice = next;
    if (tapped >= CRATE_MENU_TAP && (unsigned)(tapped - CRATE_MENU_TAP) < total) {
        crate_choice = (unsigned)(tapped - CRATE_MENU_TAP);
        key |= PSP_CTRL_CROSS;
    }
    if (key & PSP_CTRL_CIRCLE) {
        if (crate_page == CRATE_CLASSIC_MENU || crate_page == CRATE_SIZE_MENU || crate_page == CRATE_STAGE_MENU)
            open_crate_page(CRATE_MODES_MENU, crate_setup);
        else if (crate_page == CRATE_RECORDS_MENU)
            open_crate_page(crate_return, crate_return == CRATE_TOOLS_MENU ? CRATE_TOOL_RECORDS : CRATE_MODE_COUNT);
        else if (has_level) picking = false;
        return;
    }
    if (!(key & PSP_CTRL_CROSS)) return;
    switch (crate_page) {
    case CRATE_MODES_MENU:
        crate_setup = crate_choice;
        if (crate_setup == CRATE_CLASSIC) open_crate_page(CRATE_CLASSIC_MENU, 0);
        else if (crate_setup == CRATE_CAMPAIGN) open_crate_page(CRATE_STAGE_MENU, crate_unlocked(&crate_profile));
        else if (crate_setup == CRATE_DAILY) begin_crate(crate_setup, PUZZLE_RANDOM, 0, 0);
        else if (crate_setup == CRATE_MODE_COUNT) {
            crate_return = CRATE_MODES_MENU;
            open_crate_page(CRATE_RECORDS_MENU, crate_profile.theme);
        } else open_crate_page(CRATE_SIZE_MENU, 0);
        break;
    case CRATE_CLASSIC_MENU: begin_crate(CRATE_CLASSIC, crate_choice, 0, 0); break;
    case CRATE_SIZE_MENU: begin_crate(crate_setup, PUZZLE_RANDOM, crate_choice < 2 ? 2 + crate_choice : 0, 0); break;
    case CRATE_STAGE_MENU: begin_crate(CRATE_CAMPAIGN, PUZZLE_RANDOM, 0, crate_choice); break;
    case CRATE_TOOLS_MENU:
        if (crate_choice == CRATE_TOOL_UNDO_PUSH) undo_last_push();
        else if (crate_choice == CRATE_TOOL_HAZARDS) {
            crate_show_dead = !crate_show_dead;
            picking = false;
            audio_play(SFX_CONFIRM);
        } else if (crate_choice == CRATE_TOOL_RETRY) retry_crate();
        else if (crate_choice == CRATE_TOOL_MODES) open_crate_page(CRATE_MODES_MENU, crate.mode);
        else {
            crate_return = CRATE_TOOLS_MENU;
            open_crate_page(CRATE_RECORDS_MENU, crate_profile.theme);
        }
        break;
    case CRATE_RECORDS_MENU:
        if (crate_choice < crate_themes(&crate_profile)) {
            crate_profile.theme = (uint8_t)crate_choice;
            crate_save_failed = !crate_profile_save(&crate_profile);
            audio_play(SFX_CONFIRM);
        } else audio_play(SFX_DENIED);
        break;
    }
}

static void advance_crate(void)
{
    if (crate.mode == CRATE_DAILY || (crate.mode == CRATE_CAMPAIGN && crate.stage + 1 == CRATE_STAGES)) {
        open_crate_page(CRATE_MODES_MENU, crate.mode);
    } else {
        unsigned level = session.level < PUZZLE_RANDOM ? session.level + 1u : PUZZLE_RANDOM;
        unsigned stage = crate.stage < UINT16_MAX ? crate.stage + 1u : crate.stage;
        begin_crate(crate.mode, level, crate.boxes, stage);
    }
}

static void record_crate_clear(void)
{
    if (crate.finished) return;
    crate.finished = 1;
    warehouse_view_win();
    crate_record(&crate_profile, &crate, session.level, session.seed, crate_par);
    crate_save_failed = !crate_profile_save(&crate_profile);
    audio_play(SFX_BOARD_WIN);
}

static bool crate_actions(unsigned key, bool solved)
{
    if (key & PSP_CTRL_RTRIGGER) {
        crate_3d = !crate_3d;
        audio_play(SFX_MENU);
        return true;
    }
    if (key & PSP_CTRL_LTRIGGER) {
        open_crate_page(CRATE_TOOLS_MENU, 0);
        return true;
    }
    if ((key & PSP_CTRL_TRIANGLE) || (crate_limit_notice() && (key & PSP_CTRL_CROSS))) {
        retry_crate();
        return true;
    }
    if (crate_limit_notice()) return true;
    if (key & PSP_CTRL_SELECT) {
        undo_last_push();
        return true;
    }
    if (solved && (key & PSP_CTRL_CROSS)) {
        advance_crate();
        return true;
    }
    return false;
}

static void step_puzzle(Input input)
{
    unsigned key = input.pressed;
    uint32_t elapsed = 0;
    uint32_t *last = kind == PUZZLE_FLOW ? &flow_tick : kind == PUZZLE_MAHJONG ? &mahjong_tick : &crate_tick;
    uint32_t now = sceKernelGetSystemTimeLow();
    elapsed = now - *last;
    *last = now;
#ifdef __3DS__
    int tapped = bottom_touch_tap();
#else
    int tapped = -1;
#endif
    if (picking) {
        if (kind == PUZZLE_FLOW) step_flow_menu(input, tapped);
        else if (kind == PUZZLE_MAHJONG) step_mahjong_menu(input, tapped);
        else step_crate_menu(input, tapped);
        return;
    }
    if (key & PSP_CTRL_START) {
        paused = !paused;
#ifdef __3DS__
        pipe_drag = false;
#endif
        audio_play(SFX_MENU);
        return;
    }
    if (paused) return;
    if (kind == PUZZLE_WAREHOUSE) {
        warehouse_view_step();
        if (!crate.finished && !crate_limit_notice() && elapsed <= 250000u && crate.elapsed_us < 3600000000u)
            crate.elapsed_us += elapsed;
    }
    if (kind == PUZZLE_FLOW) {
        flow_view_step();
        if (!flow.finished && !flow_over() && elapsed <= 250000u && flow.elapsed_us < 3600000000u)
            flow.elapsed_us += elapsed;
        if (flow_hint >= 0 && flow.elapsed_us >= flow_hint_until) flow_hint = -1;
        if (flow.finished && flow.mode == FLOW_ENDLESS && ++flow_clear_frames >= 105) {
            advance_flow();
            return;
        }
    }
    if (kind == PUZZLE_MAHJONG) {
        mahjong_view_step();
        if (!mahjong.cleared && !mahjong_timed_out(&mahjong) && elapsed <= 250000u &&
            mahjong.elapsed_us < 3600000000u) mahjong.elapsed_us += elapsed;
        if (hint_first >= 0 && mahjong.elapsed_us >= hint_until) hint_first = hint_second = -1;
        if (mahjong.cleared && mahjong.mode == MJ_ENDLESS && ++clear_frames >= 85) {
            advance_mahjong();
            return;
        }
        if (key & PSP_CTRL_RTRIGGER) {
            mahjong_3d = !mahjong_3d;
            audio_play(SFX_MENU);
            return;
        }
    }
    unsigned direction = play_direction(input);
    bool solved = puzzle_solved(&session.position.board, kind);
#ifdef __3DS__
    if (key & (PSP_CTRL_SQUARE | PSP_CTRL_TRIANGLE | PSP_CTRL_CIRCLE)) pipe_drag = false;
#endif
    if (kind == PUZZLE_FLOW && flow_actions(key, solved)) return;
    if (kind == PUZZLE_WAREHOUSE && crate_actions(key, solved)) return;
    if (kind == PUZZLE_MAHJONG && (key & PSP_CTRL_LTRIGGER)) {
        open_mahjong_page(MJ_TOOLS, 0);
    } else if (kind == PUZZLE_MAHJONG && ((key & PSP_CTRL_TRIANGLE) || (mahjong_timed_out(&mahjong) && (key & PSP_CTRL_CROSS)))) {
        retry_mahjong();
    } else if (kind == PUZZLE_MAHJONG && mahjong_timed_out(&mahjong)) {
        return;
    } else if (key & PSP_CTRL_SQUARE) {
        undo();
    } else if (solved && (key & PSP_CTRL_CROSS)) {
        advance_mahjong();
    } else if (!solved) {
#ifdef __3DS__
        if (!puzzle_touch_step(tapped))
#endif
        {
            if (key & PSP_CTRL_CIRCLE) session.position.active = -1;
            else if (key & PSP_CTRL_CROSS) do_select();
            else if (direction & PSP_CTRL_LEFT) move_cursor(-1, 0);
            else if (direction & PSP_CTRL_RIGHT) move_cursor(1, 0);
            else if (direction & PSP_CTRL_UP) move_cursor(0, -1);
            else if (direction & PSP_CTRL_DOWN) move_cursor(0, 1);
        }
        if (puzzle_solved(&session.position.board, kind)) {
            if (kind == PUZZLE_MAHJONG) record_mahjong_clear();
            else if (kind == PUZZLE_FLOW) record_flow_clear();
            else record_crate_clear();
        }
    }
}

static void draw_connection(int x, int y, int next_x, int next_y, int weight, Color color)
{
    if (next_x < x) { int swap = next_x; next_x = x; x = swap; }
    if (next_y < y) { int swap = next_y; next_y = y; y = swap; }
    rect(x - weight / 2, y - weight / 2, next_x - x + weight, next_y - y + weight, color);
}

/* Two layout units stay visible on the native 3DS screen at fractional scale. */
static void puzzle_outline(int x, int y, int w, int h, Color color)
{
    rect(x, y, w, 2, color);
    rect(x, y + h - 2, w, 2, color);
    rect(x, y + 2, 2, h - 4, color);
    rect(x + w - 2, y + 2, 2, h - 4, color);
}

static void puzzle_mark(int x, int y, int face, int size, Color color)
{
    if (face == 0) disk(x, y, size, color);
    else if (face == 1) {
        rect(x - size, y - 1, size * 2 + 1, 3, color);
        rect(x - 1, y - size, 3, size * 2 + 1, color);
    } else {
        puzzle_outline(x - size, y - size, size * 2 + 1, size * 2 + 1, color);
    }
}

static PuzzleGrid fit_grid(int x, int y, int w, int h)
{
    int cols, rows, aspect;
    if (kind == PUZZLE_FLOW) {
        cols = rows = session.position.board.pipe.side;
        aspect = 109;
    } else if (kind == PUZZLE_MAHJONG) {
        cols = TILE_W;
        rows = TILE_H;
        aspect = 111;
    } else {
        cols = WAREHOUSE_W;
        rows = WAREHOUSE_H;
        aspect = 134;
    }

    int cell_h = h / rows;
    int cell_w = cell_h * aspect / 100;
    if (cell_w * cols > w) {
        cell_w = w / cols;
        cell_h = cell_w * 100 / aspect;
    }
    return (PuzzleGrid){x + (w - cell_w * cols) / 2, y + (h - cell_h * rows) / 2,
                       cell_w, cell_h, cols, rows};
}

static void draw_pipe(PuzzleGrid grid)
{
    const PipeBoard *board = &session.position.board.pipe;
    int w = grid.cell_w, h = grid.cell_h, side = grid.cols;
    for (int row = 0; row < side; ++row)
        for (int col = 0; col < side; ++col) {
            Color ground = (row + col) % 2 ? RGB(30, 50, 65) : RGB(37, 57, 72);
            rect(grid.x + col * w, grid.y + row * h, w - 2, h - 2, ground);
        }
    for (unsigned p = 0; p < board->pairs; ++p) {
        Color c = pipe_color(p);
        int weight = h / 3;
        for (unsigned i = 1; i < board->length[p]; ++i) {
            int a = board->path[p][i - 1], b = board->path[p][i];
            draw_connection(grid.x + (a % side) * w + w / 2, grid.y + (a / side) * h + h / 2,
                            grid.x + (b % side) * w + w / 2, grid.y + (b / side) * h + h / 2, weight, c);
        }
        for (int i = 0; i < 2; ++i) {
            int cell = board->ends[p][i];
            int cx = grid.x + (cell % side) * w + w / 2, cy = grid.y + (cell / side) * h + h / 2;
            int radius = h * 2 / 5;
            char number[] = {(char)('1' + p), 0};
            disk(cx, cy, radius, c);
            int scale = h >= 23 ? 2 : 1;
            ui_center(cx, cy - 4 * scale, scale, UI_BG, number);
        }
    }
    if (flow_hint >= 0) {
        unsigned length = flow_answer.length[flow_hint];
        for (unsigned i = 1; i < length; ++i) {
            int a = flow_answer.path[flow_hint][i - 1], b = flow_answer.path[flow_hint][i];
            int ax = grid.x + a % side * w + w / 2, ay = grid.y + a / side * h + h / 2;
            int bx = grid.x + b % side * w + w / 2, by = grid.y + b / side * h + h / 2;
            for (int d = 1; d <= 3; ++d)
                disk(ax + (bx - ax) * d / 4, ay + (by - ay) * d / 4, 2, RGB(255, 236, 147));
        }
    }
    int at = session.position.cursor;
    int active = session.position.active;
    puzzle_outline(grid.x + at % side * w, grid.y + at / side * h, w, h,
                   active >= 0 ? pipe_color(active) : UI_TEXT);
}

static void draw_tile(int x, int y, int w, int h, unsigned face, bool free, bool active, bool hidden, bool hinted)
{
    int suit = (int)(face - 1) / 9;
    Color mark = free ? tile_colors[suit] : RGB(89, 77, 58);
    static const Color finishes[MJ_SKINS] = {RGB(255, 239, 198), RGB(222, 240, 253), RGB(255, 228, 205)};
    Color paper = free ? finishes[profile.skin] : RGB(188, 173, 138);
    Color rim = active ? UI_ACCENT : free ? RGB(171, 140, 96) : RGB(119, 102, 75);
    int depth = h / 8;
    rect(x + 2, y + 3, w, h, RGB(12, 21, 24));
    rect(x, y, w, h, rim);
    rect(x + 2, y + 2, w - 4, h - depth - 2, paper);
    rect(x + 3, y + 3, w - 6, 2, free ? RGB(255, 249, 226) : RGB(200, 185, 148));

    if (hidden) {
        rect(x + 2, y + 2, w - 4, h - depth - 2, RGB(48, 90, 83));
        puzzle_mark(x + w / 2, y + h / 2 - 1, 2, h / 7, RGB(137, 183, 150));
        return;
    }
    char number[] = {(char)('1' + (face - 1) % 9), 0};
    int scale = h >= 22 && w >= 24 ? 2 : 1;
    int cy = y + (h - depth) / 2, cx = x + w / 2;
    if (w >= 24) {
        ui_center(cx - w / 5, cy - 4 * scale, scale, mark, number);
        puzzle_mark(cx + w / 5, cy, suit, w >= 45 ? 6 : 4, mark);
    } else {
        ui_center(cx, y + 3, 1, mark, number);
        puzzle_mark(cx, y + h - depth - 5, suit, 3, mark);
    }
    if (active || hinted) puzzle_outline(x, y, w, h, active ? RGB(102, 232, 185) : RGB(255, 205, 84));
}

static bool memory_hidden(void)
{
    return mahjong.mode == MJ_MEMORY && mahjong.elapsed_us > 5000000u;
}

static void draw_face(const TileBoard *board, int cell, int x, int y, int w, int h)
{
    bool active = session.position.active == cell;
    bool hinted = hint_first == cell || hint_second == cell;
    draw_tile(x, y, w, h, board->face[cell], tile_free(board, cell), active,
              memory_hidden() && !active && !hinted, hinted);
}

static void draw_tiles(PuzzleGrid grid)
{
    const TileBoard *board = &session.position.board.tile;
    int w = grid.cell_w, h = grid.cell_h;
    static const Color mat[MJ_SKINS][2] = {
        {RGB(34, 72, 62), RGB(29, 65, 57)}, {RGB(37, 66, 111), RGB(32, 58, 98)},
        {RGB(97, 53, 78), RGB(87, 46, 68)}
    };
    for (int at = 0; at < TILE_LAYER; ++at) {
        int x = grid.x + at % TILE_W * w, y = grid.y + at / TILE_W * h;
        rect(x + 1, y + 1, w - 2, h - 2, mat[profile.background][(at % TILE_W + at / TILE_W) % 2]);
        if (board->face[at])
            draw_face(board, at, x + 2, y + 3, w - 6, h - 6);
    }
    for (int at = 0; at < TILE_LAYER; ++at) {
        int upper = at + TILE_LAYER;
        if (board->face[upper])
            draw_face(board, upper, grid.x + at % TILE_W * w + 4, grid.y + at / TILE_W * h - 1, w - 6, h - 6);
    }
    int at = session.position.cursor;
    puzzle_outline(grid.x + at % TILE_W * w, grid.y + at / TILE_W * h - 1, w, h, UI_TEXT);
}

static void draw_warehouse(PuzzleGrid grid)
{
    const WarehouseBoard *board = &session.position.board.warehouse;
    int w = grid.cell_w, h = grid.cell_h;
    for (int at = 0; at < WAREHOUSE_CELLS; ++at) {
        int x = grid.x + at % WAREHOUSE_W * w, y = grid.y + at / WAREHOUSE_W * h;
        bool target = board->terrain[at] == WAREHOUSE_TARGET;
        bool wall = board->terrain[at] == WAREHOUSE_WALL;
        Color ground = warehouse_floor_color(crate_profile.theme, (at % WAREHOUSE_W + at / WAREHOUSE_W) % 2);
        rect(x, y, w - 2, h - 2, wall ? warehouse_wall_color(crate_profile.theme) : ground);
        if (crate_show_dead && !wall && dead_squares[at]) {
            rect(x + w / 2 - 3, y + h / 2 - 1, 6, 2, RGB(234, 123, 91));
            rect(x + w / 2 - 1, y + h / 2 - 3, 2, 6, RGB(234, 123, 91));
        }
        if (wall) {
            rect(x + 1, y + 1, w - 4, 2, RGB(114, 135, 150));
            rect(x + w / 2, y + h / 2, w / 2 - 2, 2, UI_BORDER);
        }
        if (target) {
            int radius = h / 4;
            puzzle_mark(x + w / 2, y + h / 2, 2, radius, UI_ACCENT);
            disk(x + w / 2, y + h / 2, 2, UI_ACCENT);
        }
        int crate_at = warehouse_box(board, at);
        if (crate_at >= 0) {
            bool blocked = (stuck_crates & (1u << crate_at)) != 0;
            Color box = blocked ? RGB(222, 92, 72) : target ? RGB(114, 210, 151) : RGB(240, 173, 88);
            const Color frame = RGB(42, 35, 29);
            rect(x + 2, y + 3, w - 5, h - 5, frame);
            rect(x + 3, y + 2, w - 7, h - 6, box);
            if (target || blocked) {
                puzzle_mark(x + w / 2, y + h / 2, target ? 2 : 1, h / 6, frame);
            } else {
                puzzle_outline(x + 5, y + 4, w - 11, h - 10, frame);
                rect(x + w / 2 - 1, y + 4, 2, h - 10, frame);
            }
        }
        if (at == board->player) {
            disk(x + w / 2, y + h / 2 + 1, h / 3 + 1, UI_BG);
            disk(x + w / 2, y + h / 2, h / 3, RGB(109, 191, 249));
            disk(x + w / 2, y + h / 2 - h / 10, h / 8 + 1, UI_TEXT);
        }
    }
}

static void draw_board(PuzzleGrid grid, bool top)
{
    if (top && kind == PUZZLE_WAREHOUSE && crate_3d) {
        warehouse_view_draw((WarehouseViewport){grid.x, grid.y, grid.cell_w, grid.cell_h},
                            &session.position.board.warehouse, crate_profile.theme,
                            crate_show_dead ? dead_squares : NULL, stuck_crates);
        return;
    }
    if (top && kind == PUZZLE_FLOW && flow_3d) {
        flow_view_draw((FlowViewport){grid.x, grid.y, grid.cell_w, grid.cell_h},
                       &session.position.board.pipe, &flow_answer, session.position.cursor,
                       session.position.active, flow_hint, flow_profile.palette);
        return;
    }
    if (top && kind == PUZZLE_MAHJONG && mahjong_3d) {
        mahjong_view_draw((MahjongViewport){grid.x, grid.y, grid.cell_w, grid.cell_h},
                          &session.position.board.tile, session.position.cursor, session.position.active,
                          hint_first, hint_second, memory_hidden(), profile.skin, profile.background);
        return;
    }
    rect(grid.x - 5, grid.y - 5, grid.cols * grid.cell_w + 8,
         grid.rows * grid.cell_h + 8, kind == PUZZLE_MAHJONG ? RGB(20, 45, 40) : RGB(13, 22, 30));
    if (kind == PUZZLE_FLOW) draw_pipe(grid);
    else if (kind == PUZZLE_MAHJONG) draw_tiles(grid);
    else draw_warehouse(grid);
}

static void level_name(char text[32], unsigned level)
{
    if (level < PUZZLE_RANDOM) snprintf(text, 32, "Level %u", level + 1);
    else snprintf(text, 32, "Random level");
}

static void progress_text(char text[40])
{
    const PuzzleBoard *board = &session.position.board;
    unsigned progress = 0;
    if (kind == PUZZLE_FLOW) {
        for (unsigned p = 0; p < board->pipe.pairs; ++p) progress += pipe_connected(&board->pipe, p);
        snprintf(text, 40, "Paths: %u/%u", progress, (unsigned)board->pipe.pairs);
    } else if (kind == PUZZLE_MAHJONG) {
        for (int at = 0; at < TILE_CELLS; ++at) progress += board->tile.face[at] != 0;
        snprintf(text, 40, "Pairs left: %u", progress / 2);
    } else {
        for (unsigned i = 0; i < board->warehouse.count; ++i)
            progress += board->warehouse.terrain[board->warehouse.box[i]] == WAREHOUSE_TARGET;
        snprintf(text, 40, "Crates: %u/%u", progress, (unsigned)board->warehouse.count);
    }
}

static void draw_menu_label(int x, int y, int w, int h, Color color, const char *text)
{
    if (h >= 26 && label_width(2, text) <= w) label(x, y + (h - 16) / 2, 2, color, text);
    else ui_label_fit(x, y + (h - 9) / 2, w, color, text);
}

static const char *crate_menu_title(void)
{
    switch (crate_page) {
    case CRATE_MODES_MENU: return "Game modes";
    case CRATE_CLASSIC_MENU: return "Choose a level";
    case CRATE_SIZE_MENU: return "Crate count";
    case CRATE_STAGE_MENU: return "Campaign";
    case CRATE_TOOLS_MENU: return "Tools";
    case CRATE_RECORDS_MENU: return "Records & themes";
    }
    return "";
}

static void crate_entry_text(char text[48], unsigned i)
{
    switch (crate_page) {
    case CRATE_MODES_MENU:
        snprintf(text, 48, "%s", i < CRATE_MODE_COUNT ? crate_mode_names[i] : "Records & themes");
        break;
    case CRATE_CLASSIC_MENU: level_name(text, i); break;
    case CRATE_SIZE_MENU:
        if (i < 2) snprintf(text, 48, "%u crates", 2 + i);
        else snprintf(text, 48, "Random count");
        break;
    case CRATE_STAGE_MENU: snprintf(text, 48, "Stage %u / %u", i + 1, CRATE_STAGES); break;
    case CRATE_TOOLS_MENU:
        snprintf(text, 48, "%s", i == CRATE_TOOL_HAZARDS && crate_show_dead ? "Hide dead squares" : crate_tools[i]);
        break;
    case CRATE_RECORDS_MENU: snprintf(text, 48, "%s", crate_theme_names[i]); break;
    }
}

static void draw_crate_entries(int x, int y, int width, int height, bool touch)
{
    if (crate_page == CRATE_STAGE_MENU) {
        char text[48];
        ui_card(x, y, width, height, true);
        crate_entry_text(text, crate_choice);
        ui_center(x + width / 2, y + 23, 2, UI_TEXT, text);
        snprintf(text, sizeof(text), "Stars: %u / 3", (unsigned)crate_profile.stars[crate_choice]);
        ui_center(x + width / 2, y + 60, 1, UI_ACCENT, text);
        static unsigned last_stage = UINT16_MAX;
        static WarehouseBoard stage;
        if (last_stage != crate_choice) {
            const CrateRun next = {.mode = CRATE_CAMPAIGN, .stage = (uint16_t)crate_choice};
            crate_make(&stage, &next, PUZZLE_RANDOM, 0);
            last_stage = crate_choice;
        }
        int u = (height - 86) / WAREHOUSE_H;
        if (u > 12) u = 12;
        int left = x + (width - u * WAREHOUSE_W) / 2, top = y + 79;
        for (int i = 0; i < WAREHOUSE_CELLS; ++i) {
            Color c = stage.terrain[i] == WAREHOUSE_WALL ? warehouse_wall_color(crate_profile.theme) :
                      stage.terrain[i] == WAREHOUSE_TARGET ? UI_ACCENT : warehouse_floor_color(crate_profile.theme, false);
            if (warehouse_box(&stage, i) >= 0) c = RGB(240,173,88);
            if (i == stage.player) c = RGB(98,192,229);
            rect(left + i % WAREHOUSE_W * u, top + i / WAREHOUSE_W * u, u - 1, u - 1, c);
        }
#ifdef __3DS__
        if (touch) bottom_touch_zone(x, y, width, height, CRATE_MENU_TAP + (int)crate_choice);
#endif
        return;
    }
    unsigned count = crate_menu_count();
    int row_h = height / (((int)count + 1) / 2), col_w = (width - 5) / 2;
    if (row_h > 66) row_h = 66;
    for (unsigned i = 0; i < count; ++i) {
        int left = x + (int)(i % 2) * (col_w + 5), top = y + (int)(i / 2) * row_h;
        char text[48];
        crate_entry_text(text, i);
        ui_card(left, top, col_w, row_h - 5, i == crate_choice);
        if (crate_page == CRATE_RECORDS_MENU) {
            bool open = i < crate_themes(&crate_profile);
            ui_label_fit(left + 8, top + 9, col_w - 16, UI_TEXT, text);
            rect(left + 8, top + 25, 32, 10, warehouse_floor_color(i, false));
            rect(left + 43, top + 25, 32, 10, warehouse_wall_color(i));
            const char *status = !open ? "Locked" : crate_profile.theme == i ? "Equipped" : "Unlocked";
            ui_label_fit(left + 8, top + 41, col_w - 16, open ? UI_ACCENT : UI_MUTED, status);
        } else draw_menu_label(left + 8, top, col_w - 16, row_h - 5, UI_TEXT, text);
#ifdef __3DS__
        if (touch) bottom_touch_zone(left, top, col_w, row_h - 5, CRATE_MENU_TAP + (int)i);
#endif
    }
#ifndef __3DS__
    (void)touch;
#endif
}

#ifdef __3DS__
static void crate_bottom_menu(int top, int bottom)
{
    draw_crate_entries(8, top + 4, BOTTOM_W - 16, bottom - top - 7, true);
}
#endif

static void draw_crate_menu(int guide_y)
{
    ui_wrap(16, 57, 128, 3, UI_ACCENT, crate_menu_title());
    const char *detail = NULL;
    if (crate_page == CRATE_MODES_MENU)
        detail = crate_choice < CRATE_MODE_COUNT ? crate_mode_help[crate_choice] : "See your progress and change colors.";
    else if (crate_page == CRATE_STAGE_MENU || crate_page == CRATE_SIZE_MENU)
        detail = crate_mode_help[crate_setup];
    else if (crate_page == CRATE_TOOLS_MENU && crate_choice == CRATE_TOOL_HAZARDS)
        detail = "Crates pushed onto these squares cannot reach a goal.";
    else if (crate_page == CRATE_RECORDS_MENU) {
        char text[48];
        unsigned total = 0;
        for (unsigned i = 0; i < CRATE_STAGES; ++i) total += crate_profile.stars[i];
        snprintf(text, sizeof(text), "Stars: %u / %u", total, CRATE_STAGES * 3u);
        ui_label_fit(16, 92, 126, UI_ACCENT, text);
        unsigned best = crate_profile.best_pushes[has_level ? crate.mode : CRATE_CAMPAIGN];
        if (best) {
            snprintf(text, sizeof(text), "Fewest pushes: %u", best);
            ui_label_fit(16, 112, 126, UI_TEXT, text);
        }
        unsigned seconds = (crate_profile.daily_best + 999999u) / 1000000u;
        if (seconds) {
            snprintf(text, sizeof(text), "Daily best: %u:%02u", seconds / 60, seconds % 60);
            ui_label_fit(16, 132, 126, UI_TEXT, text);
        }
        ui_wrap(16, 154, 126, 3, UI_MUTED, "Themes unlock at 3 and 10 clears.");
        if (crate_save_failed) ui_label_fit(16, 210, 126, UI_TEXT, "Could not save progress");
    }
    if (detail) ui_wrap(16, 91, 126, 6, UI_TEXT, detail);
    draw_crate_entries(154, 50, 310, HINT_STRIP_SHOWN ? 185 : HEIGHT - 63, false);
#ifdef __3DS__
    bottom_screen_panel(crate_bottom_menu);
#endif
    control_guide(guide_y, (const ControlHint[]){
        {crate_page == CRATE_STAGE_MENU ? BUTTON_DPAD_VERTICAL : BUTTON_DPAD, "Choose"},
        {BUTTON_CONFIRM, crate_page == CRATE_RECORDS_MENU ? "Equip" : "Select"},
        {BUTTON_BACK, "Back"}
    }, 3);
}

static const char *flow_menu_title(void)
{
    switch (flow_page) {
    case FLOW_MODES_MENU: return "Game modes";
    case FLOW_CLASSIC_MENU: return "Choose a level";
    case FLOW_SIZE_MENU: return "Grid size";
    case FLOW_STAGE_MENU: return "Campaign";
    case FLOW_TOOLS_MENU: return "Tools";
    case FLOW_RECORDS_MENU: return "Records & themes";
    }
    return "";
}

static void flow_menu_label(char text[48], unsigned index)
{
    switch (flow_page) {
    case FLOW_MODES_MENU:
        snprintf(text, 48, "%s", index < FLOW_MODE_COUNT ? flow_mode_names[index] : "Records & themes");
        break;
    case FLOW_CLASSIC_MENU: level_name(text, index); break;
    case FLOW_SIZE_MENU:
        if (index < 3) snprintf(text, 48, "%u x %u", 5 + index, 5 + index);
        else snprintf(text, 48, "Random size");
        break;
    case FLOW_TOOLS_MENU: snprintf(text, 48, "%s", flow_tools[index]); break;
    case FLOW_RECORDS_MENU: snprintf(text, 48, "%s", flow_palette_names[index]); break;
    case FLOW_STAGE_MENU: snprintf(text, 48, "Stage %u / %u", index + 1, FLOW_STAGES); break;
    }
}

static void draw_flow_entries(int x, int y, int width, int height, bool touch)
{
    if (flow_page == FLOW_STAGE_MENU) {
        char text[48];
        ui_card(x, y, width, height, true);
        flow_menu_label(text, flow_choice);
        ui_center(x + width / 2, y + 24, 2, UI_TEXT, text);
        snprintf(text, sizeof(text), "Stars: %u / 3", (unsigned)flow_profile.stars[flow_choice]);
        ui_center(x + width / 2, y + 66, 1, UI_ACCENT, text);
        unsigned side = 5 + flow_choice / 10;
        snprintf(text, sizeof(text), "%u x %u", side, side);
        ui_center(x + width / 2, y + 86, 1, UI_TEXT, text);
        PipeBoard preview;
        const FlowRun example = {.mode = FLOW_CAMPAIGN, .round = (uint16_t)flow_choice};
        flow_generate(&preview, NULL, &example, PUZZLE_RANDOM, 0);
        int tile = (height - 111) / (int)side;
        if (tile > 13) tile = 13;
        int left = x + (width - tile * (int)side) / 2, top = y + 103;
        for (unsigned row = 0; row < side; ++row)
            for (unsigned col = 0; col < side; ++col)
                rect(left + (int)col * tile, top + (int)row * tile, tile - 1, tile - 1, floor_color);
        for (unsigned pair = 0; pair < preview.pairs; ++pair)
            for (int end = 0; end < 2; ++end) {
                unsigned at = preview.ends[pair][end];
                disk(left + (int)(at % side) * tile + tile / 2, top + (int)(at / side) * tile + tile / 2,
                     tile / 3, pipe_color(pair));
            }
#ifdef __3DS__
        if (touch) bottom_touch_zone(x, y, width, height, FLOW_MENU_TAP + (int)flow_choice);
#endif
        return;
    }
    unsigned count = flow_menu_count();
    int rows = ((int)count + 1) / 2;
    int col_w = (width - 5) / 2;
    int step = height / rows;
    if (step > 66) step = 66;
    for (unsigned at = 0; at < count; ++at) {
        int left = x + (int)(at % 2) * (col_w + 5), top = y + (int)(at / 2) * step;
        char text[48];
        flow_menu_label(text, at);
        ui_card(left, top, col_w, step - 5, at == flow_choice);
        if (flow_page == FLOW_RECORDS_MENU) {
            bool owns = at < flow_unlocked_palettes(&flow_profile);
            ui_label_fit(left + 8, top + 10, col_w - 16, UI_TEXT, text);
            for (unsigned i = 0; i < PIPE_PAIRS; ++i)
                rect(left + 9 + (int)i * 11, top + 27, 8, 8, flow_color(at, i));
            const char *status = !owns ? "Locked" : at == flow_profile.palette ? "Equipped" : "Unlocked";
            ui_label_fit(left + 8, top + 43, col_w - 16, owns ? UI_ACCENT : UI_MUTED, status);
        } else {
            draw_menu_label(left + 9, top, col_w - 18, step - 5, UI_TEXT, text);
        }
#ifdef __3DS__
        if (touch) bottom_touch_zone(left, top, col_w, step - 5, FLOW_MENU_TAP + (int)at);
#endif
    }
#ifndef __3DS__
    (void)touch;
#endif
}

static void draw_flow_summary(int x, int y, int width)
{
    char text[48];
    unsigned total = 0;
    for (int i = 0; i < FLOW_STAGES; ++i) total += flow_profile.stars[i];
    snprintf(text, sizeof(text), "Stars: %u / %u", total, FLOW_STAGES * 3u);
    ui_label_fit(x, y, width, UI_ACCENT, text);
    snprintf(text, sizeof(text), "Best chain: %u", (unsigned)flow_profile.best_endless);
    ui_label_fit(x, y + 20, width, UI_TEXT, text);
    unsigned seconds = (flow_profile.daily_best_us + 999999u) / 1000000u;
    if (seconds) {
        snprintf(text, sizeof(text), "Daily best: %u:%02u", seconds / 60, seconds % 60);
        ui_label_fit(x, y + 40, width, UI_TEXT, text);
    }
    unsigned best = (flow_profile.best_us[has_level ? flow.mode : FLOW_CAMPAIGN] + 999999u) / 1000000u;
    if (best) {
        snprintf(text, sizeof(text), "Best: %u:%02u", best / 60, best % 60);
        ui_label_fit(x, y + 59, width, UI_TEXT, text);
    }
    ui_wrap(x, y + 81, width, 4, UI_MUTED, "Themes unlock at 3 and 10 clears.");
    if (flow_save_failed) ui_label_fit(x, y + 130, width, UI_TEXT, "Could not save progress");
}

#ifdef __3DS__
static void flow_bottom_menu(int top, int bottom)
{
    draw_flow_entries(8, top + 4, BOTTOM_W - 16, bottom - top - 7, true);
}
#endif

static void draw_flow_menu(int guide_y)
{
    ui_wrap(16, 57, 128, 3, UI_ACCENT, flow_menu_title());
    const char *detail = NULL;
    if (flow_page == FLOW_MODES_MENU)
        detail = flow_choice < FLOW_MODE_COUNT ? flow_mode_help[flow_choice] : "See your progress and change colors.";
    else if (flow_page == FLOW_RECORDS_MENU) draw_flow_summary(16, 91, 126);
    else if (flow_page == FLOW_SIZE_MENU || flow_page == FLOW_STAGE_MENU) detail = flow_mode_help[flow_setup];
    else if (flow_page == FLOW_TOOLS_MENU && flow_choice == FLOW_TOOL_HINT) detail = "A hint shows one possible route.";
    if (detail) ui_wrap(16, 91, 126, 6, UI_TEXT, detail);
    draw_flow_entries(154, 50, 310, HINT_STRIP_SHOWN ? 185 : HEIGHT - 63, false);
#ifdef __3DS__
    bottom_screen_panel(flow_bottom_menu);
#endif
    control_guide(guide_y, (const ControlHint[]){
        {flow_page == FLOW_STAGE_MENU ? BUTTON_DPAD_VERTICAL : BUTTON_DPAD, "Choose"},
        {BUTTON_CONFIRM, flow_page == FLOW_RECORDS_MENU ? "Equip" : "Select"},
        {BUTTON_BACK, "Back"}
    }, 3);
}

static const char *mahjong_menu_title(void)
{
    switch (mahjong_page) {
    case MJ_MODES: return "Game modes";
    case MJ_LAYOUTS: return "Choose a layout";
    case MJ_STAGES: return "Adventure";
    case MJ_TOOLS: return "Tools";
    case MJ_GALLERY: return "Collection";
    case MJ_RECORDS: return "Records";
    }
    return "";
}

static const char *mahjong_menu_name(unsigned index)
{
    if (mahjong_page == MJ_MODES) return index < MJ_MODE_COUNT ? mahjong_mode_names[index] : "Collection";
    if (mahjong_page == MJ_TOOLS) return tools_labels[index];
    return collection_labels[index];
}

static void collection_sample(unsigned index, int x, int y, bool unlocked)
{
    static const Color samples[MJ_SKINS * 2] = {
        RGB(255, 239, 198), RGB(222, 240, 253), RGB(255, 228, 205),
        RGB(43, 119, 94), RGB(53, 88, 156), RGB(137, 65, 108)
    };
    if (index >= COLLECTION_TITLES) {
        Color color = unlocked ? RGB(246, 207, 99) : UI_MUTED;
        disk(x + 7, y + 5, 6, color);
        disk(x + 7, y + 5, 3, UI_BG);
        rect(x + 5, y + 10, 4, 4, color);
        return;
    }
    if (index >= COLLECTION_MUSIC) {
        rect(x + 5, y, 3, 10, unlocked ? UI_ACCENT : UI_MUTED);
        disk(x + 3, y + 9, 3, unlocked ? UI_ACCENT : UI_MUTED);
        rect(x + 6, y, 6, 2, unlocked ? UI_ACCENT : UI_MUTED);
        return;
    }
    rect(x, y, 15, 13, samples[index]);
    if (index < MJ_SKINS) puzzle_mark(x + 7, y + 6, (int)index, 3, UI_BG);
    if (!unlocked) half_tint_rect(x, y, 15, 13, UI_BG);
}

static void layout_preview(unsigned layout, int x, int y, int cell)
{
    uint8_t rows[TILE_H * 2];
    if (!mahjong_layout_rows(layout, rows)) {
        ui_center(x + TILE_W * cell / 2, y + TILE_H * cell / 2 - 5, 1, UI_ACCENT, "?");
        return;
    }
    for (int row = 0; row < TILE_H; ++row) {
        for (int col = 0; col < TILE_W; ++col) {
            unsigned bit = 1u << col;
            if (!(rows[row] & bit)) continue;
            bool stacked = (rows[row + TILE_H] & bit) != 0;
            int left = x + col * cell, top = y + row * cell;
            rect(left, top, cell - 1, cell - 1, stacked ? RGB(243, 215, 143) : UI_ACCENT);
            if (stacked && cell >= 6) rect(left + 1, top + cell - 3, cell - 3, 1, RGB(136, 98, 55));
        }
    }
}

static void layout_caption(char text[48], unsigned index)
{
    unsigned variant = mahjong_layout_variant(index);
    if (variant) snprintf(text, 48, "%s #%u", mahjong_layout_name(index), variant);
    else snprintf(text, 48, "%s", mahjong_layout_name(index));
}

static void draw_layout_library(int x, int y, int width, int height, bool touch)
{
    enum { ROWS = MJ_LAYOUT_PAGE_SIZE / 2 };
    int row_h = (height - 24) / ROWS, col_w = (width - 4) / 2;
    unsigned page = menu_choice / MJ_LAYOUT_PAGE_SIZE;
    unsigned first = page * MJ_LAYOUT_PAGE_SIZE;
    for (unsigned slot = 0; slot < MJ_LAYOUT_PAGE_SIZE && first + slot < MJ_LAYOUT_COUNT; ++slot) {
        unsigned layout = first + slot;
        int left = x + (int)(slot % 2) * (col_w + 4), top = y + (int)(slot / 2) * row_h;
        ui_card(left, top, col_w, row_h - 4, layout == menu_choice);
        int cell = row_h >= 38 ? 5 : 4;
        int preview_width = TILE_W * cell;
        layout_preview(layout, left + 8, top + (row_h - 4 - cell * TILE_H) / 2, cell);
        char caption[48];
        layout_caption(caption, layout);
        ui_label_fit(left + 15 + preview_width, top + 6, col_w - 22 - preview_width, UI_TEXT, caption);
        if (layout != MJ_RANDOM) {
            unsigned stars = profile.layout_stars[layout];
            snprintf(caption, sizeof(caption), "Stars: %u / 3", stars);
            ui_label_fit(left + 15 + preview_width, top + 17, col_w - 22 - preview_width, stars ? UI_ACCENT : UI_MUTED, caption);
        }
#ifdef __3DS__
        if (touch) bottom_touch_zone(left, top, col_w, row_h - 4, MJ_MENU_TAP + (int)layout);
#endif
    }
    int nav_y = y + row_h * ROWS;
    char page_text[32];
    unsigned pages = (MJ_LAYOUT_COUNT + MJ_LAYOUT_PAGE_SIZE - 1) / MJ_LAYOUT_PAGE_SIZE;
    snprintf(page_text, sizeof(page_text), "Page %u / %u", page + 1, pages);
    ui_center(x + width / 2, nav_y + 7, 1, UI_TEXT, page_text);
    const int nav_w = 55;
    ui_card(x, nav_y, nav_w, 22, false);
    button_icon(x + 17, nav_y + 4, BUTTON_L, UI_TEXT);
    ui_card(x + width - nav_w, nav_y, nav_w, 22, false);
    button_icon(x + width - nav_w + 17, nav_y + 4, BUTTON_R, UI_TEXT);
#ifdef __3DS__
    if (touch) {
        bottom_touch_zone(x, nav_y, nav_w, 22, MJ_PAGE_BACK);
        bottom_touch_zone(x + width - nav_w, nav_y, nav_w, 22, MJ_PAGE_FORWARD);
    }
#else
    (void)touch;
#endif
}

static void draw_mahjong_entries(int x, int y, int width, int height, bool touch)
{
    if (mahjong_page == MJ_LAYOUTS) {
        draw_layout_library(x, y, width, height, touch);
        return;
    }
    if (mahjong_page == MJ_STAGES || mahjong_page == MJ_RECORDS) {
        const unsigned mode = menu_choice;
        char text[48];
        if (mahjong_page == MJ_STAGES) {
            unsigned stars = profile.stars[mode];
            snprintf(text, sizeof(text), "Stage %u / %u", mode + 1, MJ_ADVENTURE_LEVELS);
            ui_card(x, y, width, height, true);
            ui_center(x + width / 2, y + 24, 2, UI_TEXT, text);
            snprintf(text, sizeof(text), "Stars: %u / 3", stars);
            ui_center(x + width / 2, y + 61, 1, UI_ACCENT, text);
            ui_center(x + width / 2, y + height - 31, 1, UI_MUTED, "Choose");
        } else {
            ui_card(x, y, width, height, false);
            ui_center(x + width / 2, y + 12, 2, UI_TEXT, mahjong_mode_names[mode]);
            if (profile.best_seconds[mode]) {
                unsigned seconds = profile.best_seconds[mode];
                snprintf(text, sizeof(text), "Best: %u:%02u", seconds / 60, seconds % 60);
                ui_label_fit(x + 10, y + 43, width - 20, UI_TEXT, text);
                snprintf(text, sizeof(text), "Score: %u", (unsigned)profile.best_score[mode]);
                ui_label_fit(x + 10, y + 59, width - 20, UI_TEXT, text);
            } else ui_label_fit(x + 10, y + 45, width - 20, UI_MUTED, "No clears yet");
            static const char *const feats[] = {"First clear", "Perfect board", "Ten clears", "Daily clear"};
            int line = y + 84;
            for (unsigned f = 0; f < sizeof(feats) / sizeof(feats[0]); ++f) {
                bool unlocked = (profile.feats & (1u << f)) != 0;
                rect(x + 10, line + 2, 6, 6, unlocked ? UI_ACCENT : UI_BORDER);
                ui_label_fit(x + 23, line, width - 33, unlocked ? UI_TEXT : UI_MUTED, feats[f]);
                line += 15;
            }
        }
        return;
    }
    unsigned total = mahjong_menu_count();
    int columns = 2, rows = ((int)total + columns - 1) / columns;
    int row_h = height / rows, col_w = (width - 4) / columns;
    if (row_h > 55) row_h = 55;
    for (unsigned at = 0; at < total; ++at) {
        int left = x + (int)(at % columns) * (col_w + 4);
        int top = y + (int)(at / columns) * row_h;
        bool focus = at == menu_choice;
        ui_card(left, top, col_w, row_h - 4, focus);
        const char *title = mahjong_menu_name(at);
        Color text = mahjong_page == MJ_TOOLS && !tool_available(at) ? UI_MUTED : UI_TEXT;
        int title_room = col_w - (mahjong_page == MJ_GALLERY ? 36 : 18);
        if (mahjong_page != MJ_GALLERY) {
            draw_menu_label(left + 9, top, title_room, row_h - 4, text, title);
        } else {
            ui_label_fit(left + 9, top + (row_h <= 29 ? 3 : 5), title_room, text, title);
            CollectionItem item = collection_item(at);
            collection_sample(at, left + col_w - 22, top + 5, item.unlocked);
            char price[32];
            snprintf(price, sizeof(price), "%u coins", item.cost);
            const char *detail = item.equipped ? "Equipped" : item.unlocked ? "Unlocked" : item.cost ? price : "Locked";
            if (row_h >= 27)
                ui_label_fit(left + 9, top + (row_h <= 29 ? 12 : 16), title_room,
                             item.unlocked ? UI_ACCENT : UI_MUTED, detail);
        }
#ifdef __3DS__
        if (touch) bottom_touch_zone(left, top, col_w, row_h - 4, MJ_MENU_TAP + (int)at);
#else
        (void)touch;
#endif
    }
}

static void draw_mahjong_sidebar(int top)
{
    const char *detail = NULL;
    char text[48];
    if (mahjong_page == MJ_MODES) {
        if (menu_choice < MJ_MODE_COUNT) detail = mahjong_mode_help[menu_choice];
        else detail = "Tile sets, tables and music.";
        ui_label_fit(16, top + 88, 126, UI_ACCENT, collection_labels[COLLECTION_TITLES + profile.title]);
    } else if (mahjong_page == MJ_LAYOUTS) {
        layout_preview(menu_choice, 27, top + 5, 12);
        layout_caption(text, menu_choice);
        ui_label_fit(16, top + 70, 126, UI_TEXT, text);
        unsigned mastered = 0;
        for (unsigned i = 0; i < MJ_LAYOUT_COUNT; ++i) mastered += profile.layout_stars[i] == 3;
        snprintf(text, sizeof(text), "Mastered: %u / %u", mastered, MJ_LAYOUT_COUNT - 1);
        ui_label_fit(16, top + 91, 126, UI_ACCENT, text);
    } else if (mahjong_page == MJ_STAGES) {
        detail = mahjong_mode_help[MJ_ADVENTURE];
    } else if (mahjong_page == MJ_TOOLS && mahjong.mode == MJ_CHALLENGE) {
        snprintf(text, sizeof(text), "Hints: %u", mahjong.hints < MJ_HINT_LIMIT ? (unsigned)MJ_HINT_LIMIT - mahjong.hints : 0u);
        ui_label_fit(16, top, 126, UI_TEXT, text);
        snprintf(text, sizeof(text), "Shuffles: %u", mahjong.shuffles < MJ_SHUFFLE_LIMIT ? (unsigned)MJ_SHUFFLE_LIMIT - mahjong.shuffles : 0u);
        ui_label_fit(16, top + 17, 126, UI_TEXT, text);
        snprintf(text, sizeof(text), "Undos: %u", mahjong.undos < MJ_UNDO_LIMIT ? (unsigned)MJ_UNDO_LIMIT - mahjong.undos : 0u);
        ui_label_fit(16, top + 34, 126, UI_TEXT, text);
    } else if (mahjong_page == MJ_GALLERY || mahjong_page == MJ_RECORDS) {
        snprintf(text, sizeof(text), "%u coins", (unsigned)profile.coins);
        ui_label_fit(16, top, 126, UI_ACCENT, text);
        ui_label_fit(16, top + 21, 126, UI_TEXT, collection_labels[COLLECTION_TITLES + profile.title]);
        if (mahjong_page == MJ_GALLERY) {
            ui_wrap(16, top + 45, 126, 3, UI_MUTED, "Music unlocks at 5 and 15 clears.");
            if (profile_write_failed) ui_wrap(16, top + 93, 126, 3, UI_TEXT, "Could not save collection");
        }
    }
    if (detail) ui_wrap(16, top, 126, 6, UI_TEXT, detail);
}

#ifdef __3DS__
static void mahjong_bottom_menu(int top, int bottom)
{
    draw_mahjong_entries(8, top + 4, BOTTOM_W - 16, bottom - top - 7, true);
}
#endif

static void draw_mahjong_menu(int guide_y)
{
    ui_wrap(16, 57, 128, 3, UI_ACCENT, mahjong_menu_title());
    draw_mahjong_sidebar(92);
    draw_mahjong_entries(154, 50, 310, HINT_STRIP_SHOWN ? 185 : HEIGHT - 63, false);
    ControlHint hints[] = {
        {BUTTON_DPAD, "Choose"},
        {BUTTON_CONFIRM, mahjong_page == MJ_GALLERY ? "Equip / Buy" : "Select"},
        {BUTTON_BACK, "Back"}, {BUTTON_R, "Records"}
    };
#ifdef __3DS__
    if (mahjong_page != MJ_STAGES && mahjong_page != MJ_RECORDS)
        hints[0] = (ControlHint){BUTTON_DPAD_VERTICAL, ""};
    bottom_screen_panel(mahjong_bottom_menu);
#endif
    if (mahjong_page == MJ_RECORDS) {
        control_guide(guide_y, (const ControlHint[]){{BUTTON_DPAD_HORIZONTAL, "Mode"}, {BUTTON_BACK, "Back"}}, 2);
    } else if (mahjong_page == MJ_GALLERY) {
        control_guide(guide_y, hints + 1, 3);
    } else {
        control_guide(guide_y, hints, 3);
    }
}

#ifdef __3DS__
static const char *touch_help(void)
{
    if (kind == PUZZLE_FLOW) return "Tap or trace a path.";
    if (kind == PUZZLE_MAHJONG) return "Tap two matching tiles.";
    return "Tap to walk or push.";
}

static void puzzle_bottom_board(int top, int bottom)
{
    bool solved = puzzle_solved(&session.position.board, kind);
    bool wide = kind == PUZZLE_MAHJONG;
    bool is_flow = kind == PUZZLE_FLOW;
    const char *crate_limit = !wide && !is_flow ? crate_limit_notice() : NULL;
    bool expired = wide ? mahjong_timed_out(&mahjong) : is_flow ? flow_over() : crate_limit != NULL;
    touch_grid = fit_grid(7, top + 5, BOTTOM_W - 14, bottom - top - 8);
    draw_board(touch_grid, false);
    if (!solved && !expired) {
        for (int row = 0; row < touch_grid.rows; ++row)
            for (int col = 0; col < touch_grid.cols; ++col)
                bottom_touch_zone(touch_grid.x + col * touch_grid.cell_w, touch_grid.y + row * touch_grid.cell_h,
                                  touch_grid.cell_w, touch_grid.cell_h, PUZZLE_TAP + row * touch_grid.cols + col);
    }
    const char *help = crate_limit ? crate_limit :
                       expired ? (is_flow && flow.mode == FLOW_PRECISION ? "Out of moves" : "Time expired") :
                       solved ? "Puzzle solved!" :
                       is_flow && flow_hint >= 0 ? "A hint shows one possible route." :
                       !is_flow && !wide && stuck_crates ? "Crate stuck. Undo the last push." : touch_help();
    bottom_screen_caption(help);
}
#endif

static void draw_flow_key(PuzzleGrid grid)
{
    const PipeBoard *board = &session.position.board.pipe;
    int y = grid.y + (grid.rows * grid.cell_h - 108) / 2;
    int x = grid.x / 2;
    for (unsigned p = 0; p < board->pairs; ++p) {
        int cx = x + (p % 2 ? 15 : -15), cy = y + (int)(p / 2) * 27 + 13;
        bool connected = pipe_connected(board, p);
        Color color = pipe_color(p);
        char number[] = {(char)('1' + p), 0};
        disk(cx, cy, 10, color);
        if (!connected) disk(cx, cy, 7, UI_BG);
        ui_center(cx, cy - 4, 1, connected ? UI_BG : UI_TEXT, number);
    }
    int right = grid.x + grid.cols * grid.cell_w + 14;
    ui_wrap(right, y + 19, WIDTH - right - 12, 5, UI_MUTED, "Connect pairs and fill every square.");
    unsigned filled = 0;
    for (unsigned p = 0; p < board->pairs; ++p) filled += board->length[p];
    char text[32];
    snprintf(text, sizeof(text), "Grid: %u%%", filled * 100u / flow_cell_count());
    ui_label_fit(right, y + 90, WIDTH - right - 12, UI_ACCENT, text);
}

static void draw_puzzle(MenuAction focus)
{
    gpu_begin();
    rect(0, 0, WIDTH, HEIGHT, UI_BG);
    const int guide_y = HEIGHT - 18;
    if (!picking) {
        int board_bottom = HINT_STRIP_SHOWN ? guide_y - 12 : HEIGHT - 8;
        int board_top = kind == PUZZLE_WAREHOUSE && crate_3d ? 43 : 39;
        PuzzleGrid grid = fit_grid(12, board_top, WIDTH - 24, board_bottom - board_top);
        draw_board(grid, true);
        if (kind == PUZZLE_FLOW) draw_flow_key(grid);
    }

    rect(0, 0, WIDTH, 34, UI_CARD);
    Color accent = kind == PUZZLE_FLOW ? pipe_color(1) : kind == PUZZLE_MAHJONG ? UI_ACCENT : flow_color(0, 2);
    rect(0, 0, 4, 34, accent);
    const char *title = puzzle_games[kind].name;
    if (picking || label_width(2, title) <= 180) label(14, 8, 2, UI_TEXT, title);
    else ui_label_fit(14, 12, 180, UI_TEXT, title);
    if (picking) {
        if (kind == PUZZLE_FLOW) {
            draw_flow_menu(guide_y);
            return;
        }
        if (kind == PUZZLE_MAHJONG) {
            draw_mahjong_menu(guide_y);
            return;
        }
        draw_crate_menu(guide_y);
        return;
    }

    bool solved = puzzle_solved(&session.position.board, kind);
    char text[40];
    char level[48];
    bool is_mahjong = kind == PUZZLE_MAHJONG, is_flow = kind == PUZZLE_FLOW;
    bool is_crate = !is_mahjong && !is_flow;
    const char *crate_limit = is_crate ? crate_limit_notice() : NULL;
    bool expired = is_mahjong ? mahjong_timed_out(&mahjong) : is_flow ? flow_over() : crate_limit != NULL;
    if (is_mahjong) {
        ui_label_fit(204, 5, 142, accent, mahjong_mode_names[mahjong.mode]);
        if (mahjong.mode == MJ_TIME) {
            unsigned left = mahjong_time_limit(&mahjong);
            unsigned used = mahjong.elapsed_us / 1000000;
            left = left > used ? left - used : 0;
            snprintf(level, sizeof(level), "%u:%02u", left / 60, left % 60);
        } else if (mahjong.mode == MJ_ADVENTURE || mahjong.mode == MJ_ENDLESS) {
            snprintf(level, sizeof(level), "Board %u", mahjong.stage + 1u);
        } else if (mahjong.mode == MJ_DAILY) {
            snprintf(level, sizeof(level), "%04u-%02u-%02u", (unsigned)(mahjong.daily_stamp / 10000),
                     (unsigned)(mahjong.daily_stamp / 100 % 100), (unsigned)(mahjong.daily_stamp % 100));
        } else if (session.level < PUZZLE_RANDOM) level_name(level, session.level);
        else layout_caption(level, (mahjong.mode == MJ_MINI || mahjong.mode == MJ_GRAVITY) ?
                            mahjong.layout : mahjong_layout_for_seed(&mahjong, session.seed));
        if (!solved || paused) ui_label_fit(204, 19, 142, UI_TEXT, level);
    } else if (is_flow) {
        ui_label_fit(204, 5, 142, accent, flow_mode_names[flow.mode]);
        unsigned side = session.position.board.pipe.side;
        if (flow.mode == FLOW_TIME) {
            unsigned seconds = flow_time_limit(&flow, side), used = flow.elapsed_us / 1000000u;
            seconds = seconds > used ? seconds - used : 0;
            snprintf(level, sizeof(level), "%u:%02u", seconds / 60, seconds % 60);
        } else if (flow.mode == FLOW_PRECISION) {
            unsigned limit = flow_move_limit(&flow, flow_cell_count());
            snprintf(level, sizeof(level), "Moves left: %u", limit > flow.spent ? limit - flow.spent : 0u);
        } else if (flow.mode == FLOW_CAMPAIGN || flow.mode == FLOW_ENDLESS) {
            snprintf(level, sizeof(level), "Board %u", flow.round + 1u);
        } else if (flow.mode == FLOW_DAILY) {
            snprintf(level, sizeof(level), "%04u-%02u-%02u", (unsigned)(flow.date / 10000u), (unsigned)(flow.date / 100u % 100u), (unsigned)(flow.date % 100u));
        } else level_name(level, session.level);
        ui_label_fit(204, 19, 142, UI_TEXT, level);
    } else {
        ui_label_fit(204, 5, 142, accent, crate_mode_names[crate.mode]);
        if (crate.mode == CRATE_TRIAL) {
            unsigned budget = crate_push_budget(&crate, crate_par);
            snprintf(level, sizeof(level), "Pushes left: %u", budget > crate.spent ? budget - crate.spent : 0u);
        } else if (crate.mode == CRATE_RUSH) {
            unsigned limit = crate_time_budget(&crate, session.position.board.warehouse.count);
            unsigned used = (unsigned)(crate.elapsed_us / 1000000u);
            unsigned seconds = limit > used ? limit - used : 0;
            snprintf(level, sizeof(level), "%u:%02u", seconds / 60, seconds % 60);
        } else if (crate.mode == CRATE_DAILY) {
            snprintf(level, sizeof(level), "%04u-%02u-%02u", (unsigned)(crate.date / 10000u),
                     (unsigned)(crate.date / 100u % 100u), (unsigned)(crate.date % 100u));
        } else if (crate.mode == CRATE_CAMPAIGN) {
            snprintf(level, sizeof(level), "Board %u", crate.stage + 1u);
        } else level_name(level, session.level);
        ui_label_fit(204, 19, 142, UI_TEXT, level);
    }
    const char *notice = crate_limit ? crate_limit : expired ? (is_flow && flow.mode == FLOW_PRECISION ? "Out of moves" : "Time expired") :
                         solved ? "Puzzle solved!" : redraw_notice ? "Level restarted" : NULL;
    if (notice) {
        if (is_mahjong && solved && !paused) {
            ui_label_fit(204, 19, 142, accent, notice);
            snprintf(text, sizeof(text), "Stars: %u / 3", mahjong_stars(&mahjong, starting_pairs));
            ui_label_fit(354, 5, 113, accent, text);
            if (reward_coins) {
                snprintf(text, sizeof(text), "+%u coins", reward_coins);
                ui_label_fit(354, 19, 113, UI_TEXT, text);
            }
        } else if (solved && !paused) {
            ui_label_fit(354, 5, 113, accent, notice);
            unsigned stars = is_crate ? crate_stars(&crate, crate_par) :
                             flow_stars(&flow, flow_cell_count(), session.position.moves);
            snprintf(text, sizeof(text), "Stars: %u / 3", stars);
            ui_label_fit(354, 19, 113, UI_TEXT, text);
        } else if (!paused) ui_label_fit(354, 12, 113, accent, notice);
    } else {
        progress_text(text);
        ui_label_fit(354, 5, 113, accent, text);
        if (is_crate) snprintf(text, sizeof(text), "Pushes: %u", (unsigned)crate.pushes);
        else snprintf(text, sizeof(text), "Moves: %u", (unsigned)session.position.moves);
        ui_label_fit(354, 19, 113, UI_TEXT, is_crate && stuck_crates ? "Crate stuck" : text);
    }

    if (paused) {
        snprintf(text, sizeof(text), "Moves: %u", (unsigned)session.position.moves);
        ui_game_menu(puzzle_games[kind].name, "Paused", text, true, false, focus);
    } else if (expired) {
        control_guide(guide_y, (const ControlHint[]){
            {BUTTON_CONFIRM, "Retry"}, {BUTTON_L, "Tools"}, {BUTTON_START, "Pause"}
        }, 3);
#ifdef __3DS__
        bottom_screen_panel(puzzle_bottom_board);
#endif
    } else if (solved) {
        bool back_to_modes = is_mahjong ? mahjong.mode == MJ_DAILY ||
                                (mahjong.mode == MJ_ADVENTURE && mahjong.stage + 1 == MJ_ADVENTURE_LEVELS) :
                             is_flow ? flow.mode == FLOW_DAILY ||
                                (flow.mode == FLOW_CAMPAIGN && flow.round + 1 == FLOW_STAGES) :
                             crate.mode == CRATE_DAILY ||
                                (crate.mode == CRATE_CAMPAIGN && crate.stage + 1 == CRATE_STAGES);
        control_guide(guide_y, (const ControlHint[]){
            {BUTTON_CONFIRM, back_to_modes ? "Game modes" : "Next board"}, {BUTTON_L, "Tools"}, {BUTTON_START, "Pause"}
        }, 3);
#ifdef __3DS__
        bottom_screen_panel(puzzle_bottom_board);
#endif
    } else {
#ifdef __3DS__
        bottom_screen_panel(puzzle_bottom_board);
        bool perspective = is_mahjong ? mahjong_3d : is_flow ? flow_3d : crate_3d;
        bottom_screen_compact_hints((const ControlHint[]){
            {BUTTON_SQUARE, "Undo"}, {BUTTON_L, "Tools"},
            {BUTTON_R, perspective ? "2D" : "3D"}, {BUTTON_START, "Pause"}
        }, 4);
#else
        const char *action = kind == PUZZLE_MAHJONG ? "Match" : session.position.active < 0 ? "Select" : "Finish";
        ControlHint hints[] = {
            {BUTTON_CONFIRM, action}, {BUTTON_DPAD, "Move"}, {BUTTON_SQUARE, "Undo"},
            {BUTTON_TRIANGLE, "Retry"}, {BUTTON_L, "Levels"}, {BUTTON_START, "Pause"}
        };
        if (is_mahjong || is_flow) {
            bool perspective = is_mahjong ? mahjong_3d : flow_3d;
            hints[1] = (ControlHint){BUTTON_R, perspective ? "2D" : "3D"};
            hints[4].action = "Tools";
        }
        if (is_crate) {
            hints[0] = (ControlHint){BUTTON_DPAD, "Move"};
            hints[1] = (ControlHint){BUTTON_R, crate_3d ? "2D" : "3D"};
            hints[4].action = "Tools";
        }
        control_guide(guide_y, hints, 6);
#endif
    }
}

static bool puzzle_paused(void) { return paused; }
static bool puzzle_ended(void) { return false; }
static bool puzzle_picking(void)
{
    return picking && !has_level && (kind != PUZZLE_MAHJONG || mahjong_page == MJ_MODES) &&
           (kind != PUZZLE_FLOW || flow_page == FLOW_MODES_MENU) &&
           (kind != PUZZLE_WAREHOUSE || crate_page == CRATE_MODES_MENU);
}

static void puzzle_loaded(void)
{
    paused = true;
    picking = false;
    has_level = true;
    redraw_notice = false;
    if (undo_count > UNDO_CAPACITY || undo_head >= UNDO_CAPACITY) undo_head = undo_count = 0;
    seed_stream = session.seed;
    if (kind == PUZZLE_FLOW) {
        if (flow.mode >= FLOW_MODE_COUNT) flow.mode = FLOW_CLASSIC;
        if (flow.mode == FLOW_CAMPAIGN && flow.round >= FLOW_STAGES) flow.round = 0;
        PipeBoard initial;
        flow_generate(&initial, &flow_answer, &flow, session.level, session.seed);
        if (!flow.format) flow.spent = session.position.moves;
        if (puzzle_solved(&session.position.board, kind)) flow.finished = 1;
        flow_hint = -1;
        flow_clear_frames = 0;
        flow_tick = sceKernelGetSystemTimeLow();
        flow_view_clear();
        audio_music(MUSIC_PATHS);
    } else if (kind == PUZZLE_MAHJONG) {
        PuzzleBoard initial;
        if (mahjong.mode >= MJ_MODE_COUNT) mahjong.mode = MJ_CLASSIC;
        if (mahjong.layout >= MJ_LAYOUT_COUNT) mahjong.layout = MJ_RANDOM;
        if (mahjong.mode == MJ_ADVENTURE && mahjong.stage >= MJ_ADVENTURE_LEVELS) mahjong.stage = 0;
        if (!mahjong.format || session.level < PUZZLE_RANDOM) {
            puzzle_build(&initial, kind, session.level, session.seed);
        } else {
            mahjong_build(&initial.tile, &mahjong, session.seed);
        }
        starting_pairs = 0;
        for (int at = 0; at < TILE_CELLS; ++at) starting_pairs += initial.tile.face[at] != 0;
        starting_pairs /= 2;
        if (puzzle_solved(&session.position.board, kind)) mahjong.cleared = 1;
        hint_first = hint_second = -1;
        clear_frames = reward_coins = 0;
        mahjong_tick = sceKernelGetSystemTimeLow();
        mahjong_view_clear();
        use_mahjong_music();
    } else {
        if (crate.mode >= CRATE_MODE_COUNT) crate.mode = CRATE_CLASSIC;
        if (crate.mode == CRATE_CAMPAIGN && crate.stage >= CRATE_STAGES) crate.stage = 0;
        WarehouseBoard initial;
        crate_par = crate_make(&initial, &crate, session.level, session.seed);
        if (!crate.format) {
            const PuzzlePosition *later = &session.position;
            for (unsigned n = 1; n <= undo_count; ++n) {
                const PuzzlePosition *earlier = &history[(undo_head + UNDO_CAPACITY - n) % UNDO_CAPACITY];
                if (earlier->moves >= later->moves && later->moves != UINT16_MAX) break;
                crate.pushes += !same_crates(&later->board.warehouse, &earlier->board.warehouse);
                later = earlier;
            }
            crate.spent = crate.pushes;
            crate.format = 1;
        }
        if (puzzle_solved(&session.position.board, kind)) crate.finished = 1;
        crate_tick = sceKernelGetSystemTimeLow();
        warehouse_dead_squares(&session.position.board.warehouse, dead_squares);
        update_crate_warnings();
        warehouse_view_reset();
        audio_music(MUSIC_CRATES);
    }
}

static void puzzle_describe(char *name, char *detail)
{
    snprintf(name, 24, "%s", puzzle_games[kind].name);
    if (kind == PUZZLE_FLOW && flow.format)
        snprintf(detail, 40, "%s", flow_mode_names[flow.mode]);
    else if (kind == PUZZLE_MAHJONG && mahjong.format && session.level == PUZZLE_RANDOM)
        snprintf(detail, 40, "%s", mahjong_mode_names[mahjong.mode]);
    else if (kind == PUZZLE_WAREHOUSE && crate.format)
        snprintf(detail, 40, "%s", crate_mode_names[crate.mode]);
    else level_name(detail, session.level);
}

static const SaveRegion puzzle_regions[] = {
    SAVE_REGION(session), SAVE_REGION(history), SAVE_REGION(undo_count), SAVE_REGION(undo_head)
};
static const SaveRegion crate_regions[] = {SAVE_REGION(crate)};
static const SaveHooks crate_saves = {
    .version = 1, .regions = puzzle_regions, .count = sizeof(puzzle_regions) / sizeof(puzzle_regions[0]),
    .after_load = puzzle_loaded, .describe = puzzle_describe,
    .appended = crate_regions, .appended_count = 1
};

static const SaveRegion flow_regions[] = {SAVE_REGION(flow)};
static const SaveHooks flow_saves = {
    .version = 1, .regions = puzzle_regions, .count = sizeof(puzzle_regions) / sizeof(puzzle_regions[0]),
    .after_load = puzzle_loaded, .describe = puzzle_describe,
    .appended = flow_regions, .appended_count = 1
};

static const SaveRegion mahjong_regions[] = {SAVE_REGION(mahjong)};
static const SaveHooks mahjong_saves = {
    .version = 1, .regions = puzzle_regions, .count = sizeof(puzzle_regions) / sizeof(puzzle_regions[0]),
    .after_load = puzzle_loaded, .describe = puzzle_describe,
    .appended = mahjong_regions, .appended_count = 1
};

const Game puzzle_games[PUZZLE_COUNT] = {
    [PUZZLE_FLOW] = {"Color Paths", "Join pairs and fill the grid.", start_flow,
                     step_puzzle, draw_puzzle, puzzle_paused, puzzle_ended, puzzle_picking, &flow_saves},
    [PUZZLE_MAHJONG] = {"Mahjong Match", "Clear the board by matching exposed tiles.", start_mahjong,
                        step_puzzle, draw_puzzle, puzzle_paused, puzzle_ended, puzzle_picking, &mahjong_saves},
    [PUZZLE_WAREHOUSE] = {"Crate Shift", "Push crates onto their marked squares.", start_warehouse,
                          step_puzzle, draw_puzzle, puzzle_paused, puzzle_ended, puzzle_picking, &crate_saves}
};
