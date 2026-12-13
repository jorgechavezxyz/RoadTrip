/* VOIDRUN: a gravity-shifting tunnel platformer. Run down polygonal tunnels
 * floating in space; touch another face and it becomes the floor. The
 * world, physics and level builder live in voidrun_world.c and
 * voidrun_levels.c (tested on a computer by tests/voidrun_core); this file
 * draws it, runs the camera and the menus, and keeps the save.
 * Everything here is original: names, pixel art, tunnels and levels. */
#include "runner.h"
#include "achievements.h"
#include "arcade.h"
#include "audio.h"
#include "celebrate.h"
#include "savestate.h"
#include "voidrun_world.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <pspctrl.h>
#ifdef __3DS__
#include "platform_3ds.h"
#define JUMP_HINT "Jump (hold)" /* fits a touch button */
#else
#define JUMP_HINT "Jump (hold: higher)"
#endif

static const float pi = 3.14159265f;

/* ---- the save ---- */

enum {
    MARK_FIRST_STEPS, MARK_WALL_WALKER, MARK_UPSIDE_DOWN, MARK_LONG_HAUL, MARK_RIM_RUNNER,
    MARK_SHARD_SWEEP, MARK_HOARDER, MARK_REGION0, /* + region index, 8 regions before Farpoint */
    MARK_FARPOINT = MARK_REGION0 + 8, MARK_FULL_CREW, MARK_SOLO, MARK_COUNT
};
static const char *const mark_names[MARK_COUNT][2] = {
    {"First Steps", "Clear Ignition"}, {"Wall Walker", "Touch every face of a tunnel in one run"},
    {"Upside Down", "Run on the ceiling"}, {"Long Haul", "Reach 1000 m Beyond the Rim"},
    {"Rim Runner", "Reach 3000 m Beyond the Rim"}, {"Shard Sweep", "Collect 50 Flux Shards in one run"},
    {"Hoarder", "Collect 1000 Flux Shards in all"}, {"First Light", "Clear the First Light region"},
    {"Frostbitten", "Clear Frostline"}, {"Unbroken", "Clear Shatterbelt"}, {"Night Owl", "Clear Umbra Passage"},
    {"Windrider", "Clear Slipstream Array"}, {"Stevedore", "Clear Cargo Reach"}, {"Twister", "Clear Helix Crossing"},
    {"Haloed", "Clear Broken Halo"}, {"Farpoint", "Clear the Starway Expedition"},
    {"Full Crew", "Unlock all fifteen runners"}, {"Solo Flight", "Clear a Farpoint level with no Reserve Crew"},
};

typedef struct {
    uint32_t magic;
    uint8_t character, reserve, dev, pad;
    unsigned shards, shards_total;
    uint16_t crew;          /* unlocked runners, one bit each */
    uint16_t pad2;
    uint8_t cleared[8];     /* 60 campaign levels, one bit each */
    uint32_t marks;
    unsigned best_m;        /* Beyond the Rim, metres */
} SaveData;
enum { SAVE_MAGIC = 0x56523033u };
static SaveData save_data;
static const char *const save_path = "voidrun.dat";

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

static void load(void)
{
    memset(&save_data, 0, sizeof(save_data));
    save_data.crew = 1;
    save_data.reserve = 1;
    if (!read_profile(save_path, &save_data, NULL))
        read_profile("voidrun.bak", &save_data, NULL);
    save_data.crew |= 1;
    if (save_data.character >= VR_CHARACTER_COUNT || !(save_data.crew >> save_data.character & 1)) save_data.character = 0;
}

static void save(void)
{
    bool damaged = false;
    read_profile(save_path, NULL, &damaged);
    save_data.magic = SAVE_MAGIC;
    save_write_record(save_path, "voidrun.tmp", "voidrun.bak", &save_data, sizeof(save_data), !damaged);
}

static bool level_cleared(int l) { return save_data.cleared[l >> 3] >> (l & 7) & 1; }
static bool region_complete(int r) { const VrRegion *g = &vr_regions[r]; return level_cleared(g->first + g->count - 1); }
static bool region_open(int r)
{
    if (r == 0) return true;
    for (int i = 0; i < 2; ++i) if (vr_regions[r].needs[i] != 255 && region_complete(vr_regions[r].needs[i])) return true;
    return false;
}
static bool level_open(int l)
{
    for (int r = 0; r < VR_REGION_COUNT; ++r) {
        const VrRegion *g = &vr_regions[r];
        if (l >= g->first && l < g->first + g->count)
            return region_open(r) && (l == g->first || level_cleared(l - 1));
    }
    return false;
}

static bool mark_banner_pending;
static char mark_banner[40];
static int mark_banner_timer;
static void earn_mark(int mark)
{
    if (save_data.marks >> mark & 1) return;
    save_data.marks |= 1u << mark;
    snprintf(mark_banner, sizeof(mark_banner), "Star Mark: %s", mark_names[mark][0]);
    mark_banner_timer = 150;
    mark_banner_pending = true;
    audio_play(SFX_TROPHY);
    save();
}

/* ---- game state ---- */

typedef enum { SCREEN_TITLE, SCREEN_CHART, SCREEN_LEVELS, SCREEN_CREW, SCREEN_MARKS, SCREEN_OPTIONS, SCREEN_PLAY } Screen;
static Screen screen;
static int title_row, chart_region, level_row, crew_row, marks_scroll, options_row;
/* Title screen: row 0 is the runner carousel, then Explore, Infinite,
 * Galaxy Map and Shop. crew_info shows a locked runner's card. */
enum { TITLE_PICKER, TITLE_EXPLORE, TITLE_INFINITE, TITLE_GALAXY, TITLE_SHOP };
static bool crew_info;
static float carousel_pos; /* eases toward crew_row; drawing only */
static unsigned frame;
static int age;              /* frames on the current screen */

static VrPlayer pl;
static bool endless, paused, failed, cleared, new_best, attract;
static int level;            /* campaign level */
static int end_timer, intro;
static float start_z;
static int reserves, reserves_used;
static bool rewind_used;
static unsigned run_shards, visited_faces;
static int visited_shape;
static int banner_timer;
static const char *banner_text;
static int flash;            /* frames of the shift flash */
static int hold;             /* frames frozen after a recovery, to get your bearings */
/* Solid ground stood on lately, a sample every quarter second: a recovery
 * goes back about two seconds, not to the edge of the hole you fell in. */
typedef struct { float x, y, z, gx, gy; } SafeSpot;
enum { SAFE_SPOTS = 12, SAFE_BACK = 8 };
static SafeSpot safe_spots[SAFE_SPOTS];
static int safe_count;
static uint32_t endless_seed;
/* Echo's duplicates: two copies split off every few seconds and run their
 * own lines, one drifting left and one right of the player's steering. You
 * can bounce off one, and if you fall a duplicate still on its feet takes
 * over. They break nothing and collect nothing (VrPlayer.ghost). */
enum { ECHOES = 2 };
static VrPlayer echoes[ECHOES];
static float echo_life[ECHOES]; /* seconds left; 0 = gone */
static float echo_wait;         /* seconds until the next pair */

/* the camera */
static float cam_roll, cam_ax, cam_ay, cam_lift;
static bool cam_snap;

static void begin_run(void)
{
    if (endless) {
        endless_seed = frame * 2654435761u + 0x51ed27u;
        vr_begin_endless(endless_seed, (int)(endless_seed >> 8) % 8);
    } else {
        vr_begin_level(level);
    }
    vr_build_to(VR_VIEW_ROWS + 6);
    vr_player_spawn(&pl, save_data.character, VR_ROW_LEN * 2.5f);
    pl.vz = 0;
    start_z = pl.z;
    paused = failed = cleared = new_best = false;
    end_timer = 0;
    intro = 40;
    reserves = save_data.reserve ? 2 : 0;
    reserves_used = 0;
    rewind_used = false;
    run_shards = 0;
    visited_faces = 1;
    visited_shape = pl.shape;
    banner_timer = 0;
    flash = 0;
    hold = 0;
    safe_count = 0;
    for (int i = 0; i < ECHOES; ++i) echo_life[i] = 0;
    echo_wait = 1.5f;
    cam_snap = true;
    screen = SCREEN_PLAY;
    attract = false;
    audio_play(SFX_CONFIRM);
}

static void begin_attract(void)
{
    vr_begin_endless(0x5eed1234u + frame, 2);
    vr_build_to(VR_VIEW_ROWS + 6);
    vr_player_spawn(&pl, save_data.character, VR_ROW_LEN * 2.5f);
    attract = true;
    cam_snap = true;
}

static void start(uint32_t seed, Difficulty difficulty)
{
    (void)difficulty;
    vr_shapes_init();
    frame = seed;
    load();
    screen = SCREEN_TITLE;
    age = 0;
    title_row = TITLE_EXPLORE;
    crew_row = save_data.character;
    crew_info = false;
    carousel_pos = crew_row;
    begin_attract();
    audio_music(MUSIC_VOIDRUN);
}

static void end_run_bookkeeping(void)
{
    save_data.shards += run_shards;
    save_data.shards_total += run_shards;
    if (save_data.shards_total >= 1000) earn_mark(MARK_HOARDER);
    save();
}

static void fail_run(void)
{
    failed = true;
    end_timer = 0;
    audio_play(SFX_SAD_HORN);
    float metres = pl.z - start_z;
    char text[40];
    if (endless) {
        if ((unsigned)metres > save_data.best_m) { save_data.best_m = (unsigned)metres; new_best = true; }
        snprintf(text, sizeof(text), "%u m", (unsigned)metres);
        if (new_best) celebrate_start("New best!", text, 50);
        else celebrate_lose("Lost in the void", text, 50);
    } else {
        snprintf(text, sizeof(text), "%s", vr_levels[level].name);
        celebrate_lose("Lost in the void", text, 50);
    }
    end_run_bookkeeping();
}

static void clear_run(void)
{
    cleared = true;
    end_timer = 0;
    audio_play(SFX_UPGRADE);
    bool first = !level_cleared(level);
    save_data.cleared[level >> 3] |= (uint8_t)(1u << (level & 7));
    if (level == 0) { earn_mark(MARK_FIRST_STEPS); achievement_unlock(ACH_RUN_FIRST); }
    for (int r = 0; r < VR_REGION_COUNT; ++r) {
        const VrRegion *g = &vr_regions[r];
        if (level == g->first + g->count - 1) {
            if (r < 8) earn_mark(MARK_REGION0 + r);
            else { earn_mark(MARK_FARPOINT); achievement_unlock(ACH_RUN_ALL); }
        }
    }
    if (vr_levels[level].region == 8 && !reserves_used) earn_mark(MARK_SOLO);
    end_run_bookkeeping();
    char text[48];
    snprintf(text, sizeof(text), "%s%s", vr_levels[level].name, first ? "" : " again");
    celebrate_start("Level clear!", text, 10);
}

/* ---- playing ---- */

static void play_events(uint32_t ev)
{
    if (ev & EV_JUMP) audio_play(SFX_POP);
    if (ev & EV_ABILITY) audio_play(SFX_EJECT);
    if (ev & EV_SHIFT) { audio_play(SFX_SPLIT); flash = 8; }
    if (ev & EV_LAND) audio_play(SFX_WOOD_MOVE);
    if (ev & EV_SHARD) {
        audio_play(SFX_SPARK);
        ++run_shards;
        if (run_shards >= 50) { earn_mark(MARK_SHARD_SWEEP); achievement_unlock(ACH_RUN_CELLS); }
    }
    if (ev & EV_FRACTURE) audio_play(SFX_BREAK);
    if (ev & EV_LAUNCH) audio_play(SFX_BOOST);
    if (ev & EV_BUMP) audio_play(SFX_HIT);
    if (ev & EV_FALL_OUT) audio_play(SFX_NEAR_MISS);
    if (ev & EV_BRIDGE) audio_play(SFX_BOOST);
}

static const VrCharacter *runner_char(void) { return &vr_characters[pl.character]; }

/* Echo: split off a pair, run them, bounce off them, take one over. */
static void update_echoes(float lateral, bool held, bool pressed)
{
    if (!(runner_char()->traits & TR_ECHO)) return;
    const float frame_dt = 2 * VR_DT;
    echo_wait -= frame_dt;
    bool any = false;
    for (int i = 0; i < ECHOES; ++i) any |= echo_life[i] > 0;
    if (!any && echo_wait <= 0 && pl.grounded && !pl.out) {
        for (int i = 0; i < ECHOES; ++i) {
            echoes[i] = pl;
            echoes[i].ghost = true;
            echo_life[i] = 4.0f;
        }
        echo_wait = 2.5f;
        audio_play(SFX_SPLIT);
    }
    for (int i = 0; i < ECHOES; ++i) {
        if (echo_life[i] <= 0) continue;
        /* they split apart for a moment, then hold parallel lines beside you */
        float bias = echo_life[i] > 3.3f ? (i ? 0.9f : -0.9f) : 0, steer = lateral + bias;
        for (int k = 0; k < 2; ++k)
            vr_player_step(&echoes[i], (VrInput){steer > 1 ? 1 : steer < -1 ? -1 : steer, held, pressed && k == 0});
        echo_life[i] -= frame_dt;
        if (echoes[i].out) echo_life[i] = 0;
        /* landing on a duplicate from above springs you off it */
        VrPlayer *e = &echoes[i];
        if (echo_life[i] > 0 && !pl.grounded && !pl.out && fabsf(e->gx - pl.gx) < 1e-3f && fabsf(e->gy - pl.gy) < 1e-3f) {
            float dx = pl.x - e->x, dy = pl.y - e->y;
            float above = -(dx * pl.gx + dy * pl.gy), side = fabsf(dx * -pl.gy + dy * pl.gx);
            float falling = pl.vx * pl.gx + pl.vy * pl.gy;
            if (above > 0.3f && above < 1.3f && side < 0.8f && fabsf(pl.z - e->z) < 0.9f && falling > 0) {
                vr_player_spring(&pl, runner_char()->jump_speed);
                audio_play(SFX_POP);
            }
        }
    }
}

/* Echo, after a fall: the duplicate still standing takes over, if any. */
static bool echo_takeover(void)
{
    if (!(runner_char()->traits & TR_ECHO)) return false;
    int best = -1;
    for (int i = 0; i < ECHOES; ++i)
        if (echo_life[i] > 0 && !echoes[i].out && (best < 0 || echoes[i].grounded)) best = i;
    if (best < 0) return false;
    unsigned shards = pl.shards, shifts = pl.shifts;
    pl = echoes[best];
    pl.ghost = false;
    pl.shards = shards;
    pl.shifts = shifts;
    for (int i = 0; i < ECHOES; ++i) echo_life[i] = 0;
    echo_wait = 2.5f;
    banner_text = "Echo takes over!";
    banner_timer = 70;
    audio_play(SFX_UPGRADE);
    return true;
}

static void recover(const char *why)
{
    if (safe_count) {
        int back = safe_count > SAFE_BACK ? SAFE_BACK : safe_count;
        const SafeSpot *s = &safe_spots[(safe_count - back) % SAFE_SPOTS];
        pl.safe_x = s->x; pl.safe_y = s->y; pl.safe_z = s->z; pl.safe_gx = s->gx; pl.safe_gy = s->gy;
        safe_count -= back - 1; /* the spots after it are ahead of you now */
    }
    vr_player_recover(&pl);
    pl.vz = 0;
    hold = 45;
    banner_text = why;
    banner_timer = 70;
    audio_play(SFX_UPGRADE);
    cam_snap = true;
}

static void update_play(Input input)
{
    if (hold > 0) { --hold; vr_tiles_update(); return; }
    float lateral = 0;
    if (input.held & PSP_CTRL_LEFT) lateral = -1;
    else if (input.held & PSP_CTRL_RIGHT) lateral = 1;
    else if (fabsf(input.analog_x) > 0.18f) lateral = (input.analog_x - (input.analog_x > 0 ? 0.18f : -0.18f)) / 0.82f;
    bool held = input.held & PSP_CTRL_CROSS, pressed = input.pressed & PSP_CTRL_CROSS;
    if (intro > 0) { --intro; lateral = 0; held = pressed = false; }
    uint32_t events = 0;
    for (int i = 0; i < 2; ++i) {
        vr_player_step(&pl, (VrInput){lateral, held, pressed && i == 0});
        events |= pl.events;
    }
    update_echoes(lateral, held, pressed);
    vr_tiles_update();
    vr_build_to(vr_row_of(pl.z) + VR_VIEW_ROWS + 4);
    play_events(events);
    if (frame % 15 == 0 && pl.grounded && !pl.out && pl.support != VT_FRACTURE && pl.support != VT_RAMP &&
        pl.support != VT_FALLING && pl.support != VT_BRIDGE && vr_tile_solid(vr_tile(vr_row_of(pl.z) + 1, pl.support_col)))
        safe_spots[safe_count++ % SAFE_SPOTS] = (SafeSpot){pl.x, pl.y, pl.z, pl.gx, pl.gy};

    /* faces touched, for Wall Walker */
    if (pl.shape != visited_shape) { visited_shape = pl.shape; visited_faces = 0; }
    if (pl.grounded && pl.face >= 0) {
        visited_faces |= 1u << pl.face;
        unsigned all = (1u << vr_shapes[pl.shape].sides) - 1;
        if (visited_faces == all) { earn_mark(MARK_WALL_WALKER); achievement_unlock(ACH_RUN_WALLS); }
        if (pl.gy > 0.95f) earn_mark(MARK_UPSIDE_DOWN);
    }
    float metres = pl.z - start_z;
    if (endless) {
        if (metres >= 1000) earn_mark(MARK_LONG_HAUL);
        if (metres >= 2000) achievement_unlock(ACH_RUN_LONG);
        if (metres >= 3000) earn_mark(MARK_RIM_RUNNER);
    } else if (vr_builder.finished && pl.z >= vr_builder.length * VR_ROW_LEN) {
        clear_run();
        return;
    }
    if (pl.out && echo_takeover()) {
        cam_snap = true;
    } else if (pl.failed) {
        if (reserves > 0) {
            --reserves;
            ++reserves_used;
            recover("Reserve Crew!");
        } else {
            fail_run();
        }
    }
}

static void update_camera(void)
{
    /* roll to the floor gravity points at, the short way, in about 0.2 s */
    float want = atan2f(pl.gx, -pl.gy), diff = want - cam_roll;
    while (diff > pi) diff -= 2 * pi;
    while (diff < -pi) diff += 2 * pi;
    float k = cam_snap ? 1 : 0.25f;
    cam_roll += diff * k;
    /* follow the feet sideways, and half of a jump's height */
    float feet_x = pl.x + pl.gx * VR_RADIUS, feet_y = pl.y + pl.gy * VR_RADIUS;
    float air = 0, dist;
    if (!pl.grounded && vr_shadow(&pl, NULL, NULL, NULL, &dist)) air = dist;
    if (pl.out) air = 0;
    float lk = cam_snap ? 1 : 0.35f;
    cam_ax += (feet_x - cam_ax) * lk;
    cam_ay += (feet_y - cam_ay) * lk;
    cam_lift += (air * 0.5f - cam_lift) * (cam_snap ? 1 : 0.2f);
    cam_snap = false;
}

static unsigned menu_dir(Input input) { return menu_dpad_press(input); }

/* Explore Mode runs the first open level not yet cleared, else the last open one. */
static int explore_level(void)
{
    int last = 0;
    for (int l = 0; l < VR_LEVEL_COUNT; ++l) {
        if (!level_open(l)) continue;
        if (!level_cleared(l)) return l;
        last = l;
    }
    return last;
}

static void choose_runner(int i)
{
    save_data.character = (uint8_t)i;
    pl.character = (uint8_t)i;
    save();
}

static bool unlock_runner(int i)
{
    const VrCharacter *c = &vr_characters[i];
    if (save_data.shards < c->cost) return false;
    save_data.shards -= c->cost;
    save_data.crew |= (uint16_t)(1u << i);
    choose_runner(i);
    if (save_data.crew == (1u << VR_CHARACTER_COUNT) - 1) earn_mark(MARK_FULL_CREW);
    return true;
}

static void step_title(Input input)
{
    unsigned dir = menu_dir(input);
    if (crew_info) {
        if (input.pressed & PSP_CTRL_CROSS) {
            if (unlock_runner(crew_row)) { crew_info = false; audio_play(SFX_UPGRADE); }
            else audio_play(SFX_DENIED);
        }
        if (input.pressed & PSP_CTRL_CIRCLE) { crew_info = false; audio_play(SFX_CANCEL); }
        return;
    }
    int was = title_row;
    if (dir & PSP_CTRL_UP) {
        title_row = title_row == TITLE_GALAXY ? TITLE_EXPLORE : title_row == TITLE_SHOP ? TITLE_GALAXY : TITLE_PICKER;
    }
    if (dir & PSP_CTRL_DOWN) {
        title_row = title_row == TITLE_PICKER ? TITLE_EXPLORE : title_row == TITLE_SHOP ? TITLE_SHOP :
                    title_row == TITLE_GALAXY ? TITLE_SHOP : TITLE_GALAXY;
    }
    if (title_row == TITLE_PICKER) {
        if (dir & PSP_CTRL_LEFT) { crew_row = (crew_row + VR_CHARACTER_COUNT - 1) % VR_CHARACTER_COUNT; audio_play(SFX_MENU); }
        if (dir & PSP_CTRL_RIGHT) { crew_row = (crew_row + 1) % VR_CHARACTER_COUNT; audio_play(SFX_MENU); }
    } else if (title_row == TITLE_EXPLORE || title_row == TITLE_INFINITE) {
        if (dir & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT)) title_row = title_row == TITLE_EXPLORE ? TITLE_INFINITE : TITLE_EXPLORE;
    }
    if (title_row != was) {
        audio_play(SFX_MENU);
        if (was == TITLE_PICKER) crew_row = save_data.character; /* the outline goes back to your runner */
    }
    if (input.pressed & PSP_CTRL_START) { screen = SCREEN_OPTIONS; options_row = 0; age = 0; audio_play(SFX_CONFIRM); return; }
    if (input.pressed & PSP_CTRL_TRIANGLE) { screen = SCREEN_MARKS; marks_scroll = 0; age = 0; audio_play(SFX_CONFIRM); return; }
    if (!(input.pressed & PSP_CTRL_CROSS)) return;
    age = 0;
    switch (title_row) {
    case TITLE_PICKER:
        if (save_data.crew >> crew_row & 1) {
            choose_runner(crew_row);
            audio_play(SFX_CONFIRM);
        } else {
            crew_info = true;
            audio_play(SFX_MENU);
        }
        break;
    case TITLE_EXPLORE: audio_play(SFX_CONFIRM); endless = false; level = explore_level(); begin_run(); break;
    case TITLE_INFINITE: audio_play(SFX_CONFIRM); endless = true; begin_run(); break;
    case TITLE_GALAXY: audio_play(SFX_CONFIRM); screen = SCREEN_CHART; break;
    default: audio_play(SFX_CONFIRM); screen = SCREEN_CREW; crew_row = save_data.character; break;
    }
}

static void step_chart(Input input)
{
    unsigned dir = menu_dir(input);
    int old = chart_region;
    if (dir & (PSP_CTRL_RIGHT | PSP_CTRL_UP)) do chart_region = (chart_region + 1) % VR_REGION_COUNT; while (!region_open(chart_region));
    if (dir & (PSP_CTRL_LEFT | PSP_CTRL_DOWN)) do chart_region = (chart_region + VR_REGION_COUNT - 1) % VR_REGION_COUNT; while (!region_open(chart_region));
    if (old != chart_region) audio_play(SFX_MENU);
    if (input.pressed & PSP_CTRL_CROSS) {
        screen = SCREEN_LEVELS;
        const VrRegion *g = &vr_regions[chart_region];
        level_row = 0;
        for (int i = 0; i < g->count; ++i) if (level_open(g->first + i)) level_row = i;
        audio_play(SFX_CONFIRM);
    }
    if (input.pressed & PSP_CTRL_CIRCLE) { screen = SCREEN_TITLE; crew_row = save_data.character; audio_play(SFX_CANCEL); }
}

static void step_levels(Input input)
{
    const VrRegion *g = &vr_regions[chart_region];
    unsigned dir = menu_dir(input);
    if (dir & (PSP_CTRL_UP | PSP_CTRL_LEFT)) { level_row = (level_row + g->count - 1) % g->count; audio_play(SFX_MENU); }
    if (dir & (PSP_CTRL_DOWN | PSP_CTRL_RIGHT)) { level_row = (level_row + 1) % g->count; audio_play(SFX_MENU); }
    if (input.pressed & PSP_CTRL_CROSS) {
        int l = g->first + level_row;
        if (level_open(l)) { endless = false; level = l; begin_run(); }
        else audio_play(SFX_DENIED);
    }
    if (input.pressed & PSP_CTRL_CIRCLE) { screen = SCREEN_CHART; audio_play(SFX_CANCEL); }
}

static void step_crew(Input input)
{
    unsigned dir = menu_dir(input);
    if (dir & PSP_CTRL_LEFT) { crew_row = (crew_row + VR_CHARACTER_COUNT - 1) % VR_CHARACTER_COUNT; audio_play(SFX_MENU); }
    if (dir & PSP_CTRL_RIGHT) { crew_row = (crew_row + 1) % VR_CHARACTER_COUNT; audio_play(SFX_MENU); }
    if (input.pressed & PSP_CTRL_CROSS) {
        if (save_data.crew >> crew_row & 1) {
            choose_runner(crew_row);
            audio_play(SFX_CONFIRM);
        } else if (unlock_runner(crew_row)) {
            audio_play(SFX_UPGRADE);
        } else {
            audio_play(SFX_DENIED);
        }
    }
    if (input.pressed & PSP_CTRL_CIRCLE) { screen = SCREEN_TITLE; crew_row = save_data.character; audio_play(SFX_CANCEL); }
}

static void step_marks(Input input)
{
    unsigned dir = menu_dir(input);
    if ((dir & PSP_CTRL_DOWN) && marks_scroll < MARK_COUNT - 8) { ++marks_scroll; audio_play(SFX_MENU); }
    if ((dir & PSP_CTRL_UP) && marks_scroll > 0) { --marks_scroll; audio_play(SFX_MENU); }
    if (input.pressed & PSP_CTRL_CIRCLE) { screen = SCREEN_TITLE; crew_row = save_data.character; audio_play(SFX_CANCEL); }
}

static void step_options(Input input)
{
    unsigned dir = menu_dir(input);
    if (dir & (PSP_CTRL_UP | PSP_CTRL_DOWN)) { options_row ^= 1; audio_play(SFX_MENU); }
    if ((dir & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT)) || (input.pressed & PSP_CTRL_CROSS)) {
        if (options_row == 0) save_data.reserve ^= 1;
        else save_data.dev ^= 1;
        save();
        audio_play(SFX_MENU);
    }
    if (input.pressed & PSP_CTRL_CIRCLE) { screen = SCREEN_TITLE; crew_row = save_data.character; audio_play(SFX_CANCEL); }
}

static void step(Input input)
{
    ++frame;
    ++age;
    if (mark_banner_timer) --mark_banner_timer;
    if (banner_timer) --banner_timer;
    if (flash) --flash;
    if (screen != SCREEN_PLAY) {
        /* the tunnel keeps flying by behind the menus */
        if (!attract) begin_attract();
        pl.z += 7.0f / 60;
        vr_build_to(vr_row_of(pl.z) + VR_VIEW_ROWS + 4);
        update_camera();
        Screen before = screen;
        switch (screen) {
        case SCREEN_TITLE: step_title(input); break;
        case SCREEN_CHART: step_chart(input); break;
        case SCREEN_LEVELS: step_levels(input); break;
        case SCREEN_CREW: step_crew(input); break;
        case SCREEN_MARKS: step_marks(input); break;
        case SCREEN_OPTIONS: step_options(input); break;
        default: break;
        }
        if (screen != before) age = 0;
        return;
    }
    if (failed || cleared) {
        ++end_timer;
        if (failed) { for (int i = 0; i < 2; ++i) vr_player_step(&pl, (VrInput){0, false, false}); }
        else pl.z += pl.vz / 60;
        vr_tiles_update();
        vr_build_to(vr_row_of(pl.z) + VR_VIEW_ROWS + 4);
        update_camera();
        /* quick restart */
        if (end_timer > 30 && (input.pressed & PSP_CTRL_CROSS)) {
            if (cleared && level + 1 < VR_LEVEL_COUNT && level_open(level + 1)) ++level;
            begin_run();
        }
        return;
    }
    if (input.pressed & PSP_CTRL_SELECT) save_data.dev ^= 1;
    if (input.pressed & PSP_CTRL_START) {
        paused = !paused;
        audio_play(paused ? SFX_PANEL : SFX_CONFIRM);
        return;
    }
    if (paused) {
        if (input.pressed & PSP_CTRL_SQUARE) { paused = false; begin_run(); }
        return;
    }
    update_play(input);
    update_camera();
}

/* ---- drawing: the camera ---- */

typedef struct { float x, y, z; } Vec3;
static Vec3 v3(float x, float y, float z) { return (Vec3){x, y, z}; }
static Vec3 sub(Vec3 a, Vec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static Vec3 mul(Vec3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
static float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static Vec3 cross(Vec3 a, Vec3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static Vec3 normal(Vec3 a) { float l = sqrtf(dot(a, a)); return l > 0 ? mul(a, 1 / l) : a; }

static float view_matrix[16], projection[16], view_projection[16];
static Vec3 eye;
static float origin_z;   /* world z of the scene's origin, to keep floats small */
static float cam_z;      /* the camera's distance down the tunnel */

static void multiply(float out[16], const float a[16], const float b[16])
{
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            float sum = 0;
            for (int k = 0; k < 4; ++k) sum += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = sum;
        }
}

static void look_at(Vec3 from, Vec3 target, Vec3 up, float fov)
{
    eye = from;
    Vec3 f = normal(sub(target, from)), s = normal(cross(f, up)), w = cross(s, f);
    float m[16] = {
        s.x, w.x, -f.x, 0,
        s.y, w.y, -f.y, 0,
        s.z, w.z, -f.z, 0,
        -dot(s, from), -dot(w, from), dot(f, from), 1,
    };
    memcpy(view_matrix, m, sizeof(m));
    float near = 0.5f, far = 140.0f, aspect = (float)WIDTH / HEIGHT, t = 1.0f / tanf(fov * pi / 360.0f);
    float p[16] = {
        t / aspect, 0, 0, 0,
        0, t, 0, 0,
        0, 0, (far + near) / (near - far), -1,
        0, 0, 2 * far * near / (near - far), 0,
    };
    memcpy(projection, p, sizeof(p));
    multiply(view_projection, projection, view_matrix);
}

/* World point: cross-section (x, y), distance down the tunnel z. */
static Vec3 world(float x, float y, float z) { return v3(x, y, -(z - origin_z)); }

static bool project(Vec3 p, float *x, float *y, float *w)
{
    const float *m = view_projection;
    float cx = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
    float cy = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
    float cw = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
    if (cw <= 0.3f) return false;
    *x = WIDTH * 0.5f * (1 + cx / cw);
    *y = HEIGHT * 0.5f * (1 - cy / cw);
    if (w) *w = cw;
    return true;
}

static void set_camera(void)
{
    /* behind and above the feet, rolled so the floor is at the bottom; the
     * runner sits near the middle, about four fifths of the way down */
    float upx = -sinf(cam_roll), upy = cosf(cam_roll);
    const float height = 2.6f, back = 6.0f;
    float ax = cam_ax - upx * cam_lift * 0, ay = cam_ay - upy * 0;
    float lift = height + cam_lift;
    float cx = ax + upx * lift, cy = ay + upy * lift;
    /* keep the camera well inside the tunnel */
    VrRow *r = vr_row(vr_row_of(pl.z));
    if (r) {
        const VrShape *s = &vr_shapes[r->shape];
        for (int i = 0; i < s->sides; ++i) {
            float ox, oy, tx, ty;
            vr_face_frame(r->shape, i, &ox, &oy, &tx, &ty);
            float room = s->apothem - (cx * ox + cy * oy);
            if (room < 1.4f) { cx -= ox * (1.4f - room); cy -= oy * (1.4f - room); }
        }
    }
    cam_z = pl.z - back;
    origin_z = floorf(pl.z / VR_ROW_LEN) * VR_ROW_LEN;
    Vec3 from = world(cx, cy, cam_z);
    Vec3 target = world(cx - upx * (0.17f + cam_lift * 0.0f), cy - upy * 0.17f, cam_z + 20);
    look_at(from, target, v3(upx, upy, 0), 70);
}

/* ---- drawing: colour ---- */

static const uint8_t palette[8][3] = {
    {0x42, 0xCF, 0xDF}, {0x41, 0x6B, 0xC9}, {0x35, 0xBF, 0xA8}, {0x85, 0x64, 0xC4},
    {0xD5, 0x9B, 0x59}, {0xCB, 0x62, 0x5D}, {0x67, 0xBC, 0x79}, {0x99, 0x9F, 0xAA},
};

static uint32_t abgr(float r, float g, float b, float a)
{
    int R = (int)r, G = (int)g, B = (int)b, A = (int)(a * 255);
    R = R < 0 ? 0 : R > 255 ? 255 : R;
    G = G < 0 ? 0 : G > 255 ? 255 : G;
    B = B < 0 ? 0 : B > 255 ? 255 : B;
    A = A < 0 ? 0 : A > 255 ? 255 : A;
    return (uint32_t)A << 24 | (uint32_t)B << 16 | (uint32_t)G << 8 | (uint32_t)R;
}

/* distance darkening: full near the runner, black at the end of the view */
static float fog(float z)
{
    float d = z - cam_z, f = 1 - (d - 10) / (VR_VIEW_ROWS * VR_ROW_LEN - 12);
    return f < 0 ? 0 : f > 1 ? 1 : f;
}

/* faces turned towards the floor's direction read slightly lighter */
static float face_light(int shape, int face)
{
    float ox, oy, tx, ty;
    vr_face_frame(shape, face, &ox, &oy, &tx, &ty);
    float down = ox * sinf(cam_roll) - oy * cosf(cam_roll);
    return 0.80f + 0.20f * down;
}

static bool lit_by_lumen(int row, int col)
{
    for (int r = row - 2; r <= row + 2; ++r) {
        VrRow *w = vr_row(r);
        if (!w) continue;
        int cols = vr_cols(w->shape);
        for (int d = -2; d <= 2; ++d) if (w->kind[((col + d) % cols + cols) % cols] == VT_LUMEN) return true;
    }
    return false;
}

static void tile_rgb(const VrRow *r, int col, float rgb[3])
{
    const uint8_t *t = palette[r->tint % 8];
    int kind = r->kind[col];
    float k = 1;
    switch (kind) {
    case VT_FRACTURE: k = r->timer[col] ? 0.55f + 0.3f * ((frame >> 1) & 1) : 0.62f; break;
    case VT_CRYO: rgb[0] = 214; rgb[1] = 244; rgb[2] = 255; return;
    case VT_THRUST: rgb[0] = 240; rgb[1] = 220; rgb[2] = 96; return;
    case VT_DRAG: rgb[0] = 120; rgb[1] = 44; rgb[2] = 60; return;
    case VT_DRIFT_L: case VT_DRIFT_R: rgb[0] = 228; rgb[1] = 150; rgb[2] = 220; return;
    case VT_LUMEN: rgb[0] = 255; rgb[1] = 246; rgb[2] = 196; return;
    case VT_BLACKOUT: {
        float dz = fabsf(r->index * VR_ROW_LEN + 1.25f - pl.z);
        float light = dz < 5 ? 0.5f * (1 - dz / 5) : 0;
        if (lit_by_lumen(r->index, col) && light < 0.45f) light = 0.45f;
        rgb[0] = 12 + t[0] * light; rgb[1] = 12 + t[1] * light; rgb[2] = 18 + t[2] * light;
        return;
    }
    case VT_RAMP: k = 1.25f; break;
    case VT_FALLING: k = 0.5f; break;
    case VT_BRIDGE: {
        /* glowing; Corsair's are gold planks. Flickers as it runs out. */
        bool pirate = vr_characters[pl.character].bridge_rows <= 3;
        float glow = r->timer[col] < 40 && (frame & 4) ? 0.55f : 0.85f + 0.15f * sinf(frame * 0.2f + r->index);
        if (pirate) {
            bool plank = (r->index + col) & 1;
            rgb[0] = 255 * glow; rgb[1] = (plank ? 186 : 150) * glow; rgb[2] = (plank ? 80 : 50) * glow;
        } else {
            rgb[0] = 120 * glow; rgb[1] = 240 * glow; rgb[2] = 255 * glow;
        }
        return;
    }
    default: break;
    }
    if (r->flags & ROW_FINISH) { rgb[0] = 255; rgb[1] = 240; rgb[2] = 170; return; }
    rgb[0] = t[0] * k; rgb[1] = t[1] * k; rgb[2] = t[2] * k;
}

/* ---- drawing: the scene ---- */

enum { MAX_SCENE = 9600 };
static SceneVertex scene[MAX_SCENE];
static unsigned scene_n, scene_peak;
static const void *white;
static Color white_texels[8 * 8] __attribute__((aligned(16)));

static SceneTexture white_texture(void)
{
    if (!white) {
        for (int i = 0; i < 64; ++i) white_texels[i] = RGB(255, 255, 255);
        white = make_texture(white_texels, 8, 8);
    }
    return (SceneTexture){white, NULL, 8, 8};
}

static void emit(Vec3 p, uint32_t c)
{
    if (scene_n >= MAX_SCENE) return;
    scene[scene_n++] = (SceneVertex){0.5f, 0.5f, c, p.x, p.y, p.z};
}
static void quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, uint32_t ca, uint32_t cb, uint32_t cc, uint32_t cd)
{
    if (scene_n + 6 > MAX_SCENE) return;
    emit(a, ca); emit(b, cb); emit(c, cc);
    emit(a, ca); emit(c, cc); emit(d, cd);
}
static void flush(SceneBlend blend)
{
    if (scene_n) gpu_scene_triangles(white_texture(), blend, scene, scene_n);
    if (scene_n > scene_peak) scene_peak = scene_n;
    scene_n = 0;
}

/* A point on a face of the tunnel at row `shape`, u along the face, h above it. */
static Vec3 face_point(int shape, int face, float u, float h, float z)
{
    float x, y;
    vr_face_point(shape, face, u, h, &x, &y);
    return world(x, y, z);
}

static void face_quad(int shape, int face, float u0, float u1, float z0, float z1, float h0, float h1,
                      const float rgb[3], float light, float alpha)
{
    float f0 = fog(z0) * light, f1 = fog(z1) * light;
    uint32_t c0 = abgr(rgb[0] * f0, rgb[1] * f0, rgb[2] * f0, alpha), c1 = abgr(rgb[0] * f1, rgb[1] * f1, rgb[2] * f1, alpha);
    quad(face_point(shape, face, u0, h0, z0), face_point(shape, face, u1, h0, z0),
         face_point(shape, face, u1, h1, z1), face_point(shape, face, u0, h1, z1), c0, c0, c1, c1);
}

static int first_row(void) { int r = vr_row_of(cam_z + 1.0f); return r < 0 ? 0 : r; }
static float near_z(void) { return cam_z + 1.0f; }

/* Collapsed tiles tumbling away, outside the shell: drawn first. */
static void draw_falling(void)
{
    int first = first_row(), last = vr_row_of(pl.z) + VR_VIEW_ROWS - 4;
    for (int row = last; row >= first; --row) {
        VrRow *r = vr_row(row);
        if (!r) continue;
        const VrShape *s = &vr_shapes[r->shape];
        for (int c = 0; c < vr_cols(r->shape); ++c) {
            if (r->kind[c] != VT_FALLING) continue;
            float t = r->timer[c] / 60.0f, drop = 0.4f + 9 * t * t;
            int face = c / s->per_face, k = c % s->per_face;
            float u0 = -s->face_width * 0.5f + k * s->tile_width, u1 = u0 + s->tile_width;
            float z0 = fmaxf(row * VR_ROW_LEN, near_z()), z1 = (row + 1) * VR_ROW_LEN;
            if (z1 <= z0) continue;
            float rgb[3];
            tile_rgb(r, c, rgb);
            float spin = t * 0.6f;
            face_quad(r->shape, face, u0 + spin, u1 - spin, z0 + spin, z1 - spin, -drop, -drop, rgb, 0.7f * (1 - t), 1);
        }
    }
    flush(SCENE_OPAQUE);
}

/* The tunnel's shell: every solid tile, merged into one quad per run of
 * like tiles across a face, so there are no grid lines. */
static void draw_shell(void)
{
    int first = first_row(), last = vr_row_of(pl.z) + VR_VIEW_ROWS - 4;
    for (int row = last; row >= first; --row) {
        VrRow *r = vr_row(row);
        if (!r) continue;
        const VrShape *s = &vr_shapes[r->shape];
        float z0 = fmaxf(row * VR_ROW_LEN, near_z()), z1 = (row + 1) * VR_ROW_LEN;
        if (z1 <= z0 || fog(z0) <= 0) continue;
        for (int face = 0; face < s->sides; ++face) {
            float light = face_light(r->shape, face);
            int t = 0;
            while (t < s->per_face) {
                int c = face * s->per_face + t, kind = r->kind[c];
                if (!vr_tile_solid(kind) || kind == VT_RAMP) { ++t; continue; }
                /* extend over neighbours that look the same */
                int end = t + 1;
                bool simple = kind != VT_BLACKOUT && !(kind == VT_FRACTURE && r->timer[c]);
                while (simple && end < s->per_face && r->kind[c + end - t] == kind && !r->timer[c + end - t]) ++end;
                float rgb[3];
                tile_rgb(r, c, rgb);
                float u0 = -s->face_width * 0.5f + t * s->tile_width, u1 = -s->face_width * 0.5f + end * s->tile_width;
                float shake = kind == VT_FRACTURE && r->timer[c] ? 0.04f * ((frame & 2) ? 1 : -1) : 0;
                face_quad(r->shape, face, u0, u1, z1, z0, shake, shake, rgb, light, 1);
                t = end;
            }
        }
        if (scene_n > MAX_SCENE - 400) flush(SCENE_OPAQUE);
    }
    flush(SCENE_OPAQUE);
}

/* Things on the shell's inner side: slopes, conveyor arrows, cracks. */
static void chevron(int shape, int face, float u, float z, float du, float dz, float size, uint32_t color)
{
    /* two arms meeting at the tip, pointing along (du, dz) */
    float pu = -dz, pz = du, w = 0.09f, h = 0.03f;
    for (int arm = -1; arm <= 1; arm += 2) {
        float bu = u - du * size + pu * size * arm, bz = z - dz * size + pz * size * arm;
        float nu = -(z - bz), nz = (u - bu), l = sqrtf(nu * nu + nz * nz);
        nu = nu / l * w; nz = nz / l * w;
        quad(face_point(shape, face, bu - nu, h, bz - nz), face_point(shape, face, bu + nu, h, bz + nz),
             face_point(shape, face, u + nu, h, z + nz), face_point(shape, face, u - nu, h, z - nz), color, color, color, color);
    }
}

static void draw_details(void)
{
    int first = first_row(), last = vr_row_of(pl.z) + 26;
    float time = frame / 60.0f;
    for (int row = last; row >= first; --row) {
        VrRow *r = vr_row(row);
        if (!r) continue;
        const VrShape *s = &vr_shapes[r->shape];
        float z0 = row * VR_ROW_LEN, z1 = z0 + VR_ROW_LEN;
        if (z0 < near_z()) continue;
        for (int c = 0; c < vr_cols(r->shape); ++c) {
            int kind = r->kind[c];
            int face = c / s->per_face, k = c % s->per_face;
            float u0 = -s->face_width * 0.5f + k * s->tile_width, u1 = u0 + s->tile_width, uc = (u0 + u1) * 0.5f;
            float f = fog(z0) * face_light(r->shape, face);
            if (kind == VT_RAMP) {
                float rgb[3];
                tile_rgb(r, c, rgb);
                face_quad(r->shape, face, u0, u1, z1, z0, VR_RAMP_RISE, 0, rgb, face_light(r->shape, face), 1);
                uint32_t side = abgr(rgb[0] * f * 0.55f, rgb[1] * f * 0.55f, rgb[2] * f * 0.55f, 1);
                for (int e = 0; e < 2; ++e) {
                    float u = e ? u1 : u0;
                    Vec3 a = face_point(r->shape, face, u, 0, z0), b = face_point(r->shape, face, u, 0, z1),
                         t = face_point(r->shape, face, u, VR_RAMP_RISE, z1);
                    emit(a, side); emit(b, side); emit(t, side);
                }
            } else if (kind >= VT_THRUST && kind <= VT_DRIFT_R) {
                /* arrows sliding the way the belt pushes, at its speed */
                uint32_t col = kind == VT_THRUST ? abgr(90 * f, 60 * f, 10 * f, 1)
                             : kind == VT_DRAG ? abgr(255 * f, 170 * f, 170 * f, 1) : abgr(90 * f, 30 * f, 90 * f, 1);
                float du = 0, dz = 1, speed = 3.0f;
                if (kind == VT_DRAG) dz = -1, speed = 2.0f;
                if (kind == VT_DRIFT_L) du = -1, dz = 0, speed = 4.0f;
                if (kind == VT_DRIFT_R) du = 1, dz = 0, speed = 4.0f;
                if (dz) {
                    float phase = fmodf(time * speed, VR_ROW_LEN * 0.5f);
                    if (dz < 0) phase = VR_ROW_LEN * 0.5f - phase;
                    for (int i = 0; i < 2; ++i) chevron(r->shape, face, uc, z0 + 0.3f + phase + i * VR_ROW_LEN * 0.5f - (dz > 0 ? 0 : 0.3f), du, dz, 0.4f, col);
                } else {
                    float span = s->tile_width, phase = fmodf(time * speed, span * 0.5f);
                    if (du < 0) phase = span * 0.5f - phase;
                    for (int i = 0; i < 2; ++i) {
                        float u = u0 + 0.2f + phase + i * span * 0.5f;
                        if (u > u1 - 0.2f) u -= span;
                        if (u < u0 + 0.1f) continue;
                        chevron(r->shape, face, u, (z0 + z1) * 0.5f, du, dz, 0.35f, col);
                    }
                }
            } else if (kind == VT_FRACTURE && row < vr_row_of(pl.z) + 18) {
                /* a jagged crack */
                uint32_t col = abgr(255 * f, 255 * f, 255 * f, 1);
                float h = 0.02f, w = 0.05f;
                float pu[4] = {u0 + 0.2f, uc - 0.1f, uc + 0.15f, u1 - 0.25f};
                float pz[4] = {z0 + 0.5f, z0 + 1.0f, z0 + 1.4f, z1 - 0.4f};
                for (int i = 0; i < 3; ++i)
                    quad(face_point(r->shape, face, pu[i] - w, h, pz[i]), face_point(r->shape, face, pu[i] + w, h, pz[i]),
                         face_point(r->shape, face, pu[i + 1] + w, h, pz[i + 1]), face_point(r->shape, face, pu[i + 1] - w, h, pz[i + 1]),
                         col, col, col, col);
            }
        }
        if (scene_n > MAX_SCENE - 300) flush(SCENE_OPAQUE);
    }
    flush(SCENE_OPAQUE);
}

static void draw_shadow(void)
{
    int face;
    float u, h, d;
    if (attract || !vr_shadow(&pl, &face, &u, &h, &d)) return;
    float size = 1 / (1 + 0.28f * d), alpha = 0.55f / (1 + 0.25f * d);
    float ru = 0.42f * size, rz = 0.36f * size;
    uint32_t c = abgr(0, 0, 0, alpha);
    Vec3 centre = face_point(pl.shape, face, u, h + 0.02f, pl.z);
    for (int i = 0; i < 12; ++i) {
        float a0 = i * 2 * pi / 12, a1 = (i + 1) * 2 * pi / 12;
        emit(centre, c);
        emit(face_point(pl.shape, face, u + cosf(a0) * ru, h + 0.02f, pl.z + sinf(a0) * rz), c);
        emit(face_point(pl.shape, face, u + cosf(a1) * ru, h + 0.02f, pl.z + sinf(a1) * rz), c);
    }
    flush(SCENE_BLEND);
}

/* Cargo Prisms on the rows in [from, to), far first. */
static void draw_boxes(int from, int to)
{
    for (int row = to - 1; row >= from; --row) {
        VrRow *r = vr_row(row);
        if (!r) continue;
        for (int b = 0; b < 2; ++b) {
            if (r->box_col[b] < 0) continue;
            int face;
            float u0, u1, z0, z1, top;
            vr_box_bounds(r, b, &face, &u0, &u1, &z0, &z1, &top);
            if (z0 < near_z()) continue;
            float f = fog(z0);
            const float base[3] = {213, 155, 89};
            /* faces: top, front, left, right; drawn far to near */
            struct { Vec3 p[4]; float k, d; } q[4];
            Vec3 a = face_point(r->shape, face, u0, 0, z0), b0 = face_point(r->shape, face, u1, 0, z0);
            Vec3 c = face_point(r->shape, face, u1, 0, z1), d = face_point(r->shape, face, u0, 0, z1);
            Vec3 at = face_point(r->shape, face, u0, top, z0), bt = face_point(r->shape, face, u1, top, z0);
            Vec3 ct = face_point(r->shape, face, u1, top, z1), dt = face_point(r->shape, face, u0, top, z1);
            q[0] = (typeof(q[0])){{at, bt, ct, dt}, 1.15f, 0};
            q[1] = (typeof(q[0])){{a, b0, bt, at}, 0.8f, 0};
            q[2] = (typeof(q[0])){{a, at, dt, d}, 0.62f, 0};
            q[3] = (typeof(q[0])){{b0, c, ct, bt}, 0.62f, 0};
            for (int i = 0; i < 4; ++i) {
                Vec3 m = mul(v3(q[i].p[0].x + q[i].p[2].x, q[i].p[0].y + q[i].p[2].y, q[i].p[0].z + q[i].p[2].z), 0.5f);
                Vec3 e = sub(m, eye);
                q[i].d = dot(e, e);
            }
            for (int i = 0; i < 4; ++i)
                for (int j = i + 1; j < 4; ++j)
                    if (q[j].d > q[i].d) { typeof(q[0]) t = q[i]; q[i] = q[j]; q[j] = t; }
            for (int i = 0; i < 4; ++i) {
                float k = q[i].k * f;
                uint32_t col = abgr(base[0] * k, base[1] * k, base[2] * k, 1);
                quad(q[i].p[0], q[i].p[1], q[i].p[2], q[i].p[3], col, col, col, col);
            }
        }
    }
    flush(SCENE_OPAQUE);
}

static void draw_stars(void)
{
    float c = cosf(-cam_roll), s = sinf(-cam_roll);
    for (int i = 0; i < 110; ++i) {
        uint32_t k = (uint32_t)i * 2654435761u;
        float x = (int)(k % 640) - 320.0f, y = (int)((k >> 10) % 640) - 320.0f;
        float rx = x * c - y * s, ry = x * s + y * c;
        int px = WIDTH / 2 + (int)rx, py = HEIGHT / 2 + (int)ry;
        if (px < 0 || py < 0 || px >= WIDTH || py >= HEIGHT) continue;
        int twinkle = (int)((frame / 9 + i) % 11);
        Color color = twinkle == 0 ? UI_TEXT : (i & 3) == 0 ? RGB(150, 170, 230) : RGB(80, 84, 120);
        int size = i % 13 == 0 ? 2 : 1;
        rect(px, py, size, size, color);
    }
}

/* ---- the runners' pixel art ----
 * Original 16x16 aliens, built from a body plan (`look`) in front view;
 * the back view seen in play hides the face and shows a stripe instead.
 * o outline, H light, h body, s shade, A accent, e eye, w glint, m mouth. */
static const char *const bodies[14][13] = {
    { /* round, twin antennae */
        "...A........A...", "...o........o...", "....o.oooo.o....", "....ooHHHHoo....",
        "...oHHHHhhhho...", "..oHHhhhhhhhso..", "..oHweehhweeso..", "..ohheehhheehso.",
        "..ohhhhhhhhhhso.", "..oAhhmmmmhhsAo.", "...oshhhhhhsso..", "....ossssssso...", ".....oooooooo...",
    },
    { /* tall cone head */
        ".......oo.......", "......oAAo......", "......oHHo......", ".....oHHhho.....",
        ".....oHhhho.....", "....oHhhhhso....", "....oweehweo....", "...oHeehheeso...",
        "...ohhhhhhhso...", "...oAhmmmhhAo...", "....oshhhhso....", "....ossssssso...", ".....ooooooo....",
    },
    { /* wide, with ear fins */
        "................", "................", ".....oooooo.....", "....oHHHHhho....",
        "oo.oHHhhhhhho.oo", "oAooHhhhhhhhooAo", "oAAoweehhweeoAAo", ".oAohheehheehoA.",
        "..oohhhhhhhhoo..", "...ohhmmmmhho...", "...oshhhhhhso...", "....osssssso....", ".....oooooo.....",
    },
    { /* one big eye, springy stalk */
        ".......AA.......", "......oAAo......", ".......oo.......", ".......oo.......",
        ".....oHHHHo.....", "....oHHhhhho....", "...oHhweeehho...", "...ohheeeeehso..",
        "...ohhheeehhso..", "...oAhhmmmhAso..", "....oshhhhhso...", ".....osssso.....", "......oooo......",
    },
    { /* crested */
        "....A..A..A.....", "....oA.A.Ao.....", ".....oAAAo......", "....ooHHHHoo....",
        "...oHHHhhhhho...", "..oHHhhhhhhhso..", "..oHweehhweeso..", "..ohheehhheehso.",
        "..ohhhhhhhhhhso.", "...ohhmmmmhhso..", "...oshhhhhhsso..", "....ossssssso...", ".....ooooooo....",
    },
    { /* 5: long ears (Rabbit) */
        "...oo......oo...", "..oAHo....oHAo..", "..oAHo....oHAo..", "..oAho....ohAo..",
        "...oho....oho...", "...ooHHHHhhoo...", "..oHweehhweeso..", "..ohheehhheehso.",
        "..ohhhhhhhhhhso.", "..oAhhhmmhhhAso.", "...oshhhhhhsso..", "....ossssssso...", ".....ooooooo....",
    },
    { /* 6: small, with a balloon on a string (Kid) */
        "..........ooo...", ".........oAAAo..", ".........oAwAo..", ".........oAAAo..",
        "..........ooo...", "....oooooo.o....", "...oHHHhhhoo....", "...oweehweeo....",
        "...oheehheeso...", "...ohhhhhhhso...", "...ohhmmmhhso...", "....osssssso....", ".....oooooo.....",
    },
    { /* 7: horseshoe magnet on its head (Magnet) */
        "....oo....oo....", "...owo....owo...", "...oAo....oAo...", "...oAAo..oAAo...",
        "....oAAAAAAo....", "...ooHHHHhhoo...", "..oHHhhhhhhhso..", "..oHweehhweeso..",
        "..ohheehhheehso.", "..ohhhhhhhhhhso.", "..oAhhmmmmhhsAo.", "...oshhhhhhsso..", "....ooooooooo...",
    },
    { /* 8: smooth dome with a visor (Echo) */
        "......oooo......", ".....oHHHHo.....", "....oHHhhhho....", "...oHHhhhhhho...",
        "...oHhhhhhhho...", "..oHhhhhhhhhso..", "..oAAAAAAAAAAo..", "..oAwwAAAAwwAo..",
        "..ohhhhhhhhhso..", "..ohhhmmmmhhso..", "...oshhhhhhso...", "....osssssso....", ".....oooooo.....",
    },
    { /* 9: hard hat with a lamp (Architect) */
        ".......oo.......", "......owwo......", ".......oo.......", "....oooooooo....",
        "...oAAAAAAAAo...", "..oAAAAAAAAAAo..", "..oooooooooooo..", "..oHweehhweeso..",
        "..ohheehhheeso..", "..ohhhhhhhhhso..", "..ohhhmmmmhhso..", "...osssssssso...", "....ooooooooo...",
    },
    { /* 10: a pumpkin with a stem and leaf (Pumpkin) */
        ".......oo.......", "......oAAo......", ".......oAo.oo...", "....oooooooAAo..",
        "...oHHhHHhHHo...", "..oHHhhHhhHhhso.", "..oHeeehhheeeso.", "..ohheehhheehso.",
        "..ohhhhhhhhhhso.", "..ohmhmhmhmhmso.", "..oshmmmmmmmhso.", "...osshsshssso..", "....ooooooooo...",
    },
    { /* 11: a wisp of a ghost with a ragged hem (Phantom) */
        "................", "......oooo......", "....ooHHHHoo....", "...oHHHHhhhho...",
        "..oHHHhhhhhhho..", "..oHHwehhhwehso.", "..oHheehhheehso.", "..ohhhhhhhhhhso.",
        "..ohhhhmmhhhhso.", "..ohhhhhhhhhhso.", "..ohshhshhshhso.", "..ososososososo.", "...o.o.o.o.o.o..",
    },
    { /* 12: three-cornered hat and an eyepatch (Corsair) */
        "................", "...oo.oooo.oo...", "..oAAoAAAAoAAo..", "..oAAAAwwAAAAo..",
        "...oAAAAAAAAo...", "..oooooooooooo..", "..oHHhhhhhhhso..", "..oHmmmmhweeso..",
        "..ohmmmhhheehso.", "..ohhhhhhhhhhso.", "..ohhhmmmmhhhso.", "...osshhhhhsso..", "....ooooooooo...",
    },
    { /* 13: bobble hat and scarf (Snowrunner) */
        ".......ww.......", "......owwo......", ".....oAAAAo.....", "....oAwAwAwo....",
        "...oAAAAAAAAo...", "...owwwwwwwwo...", "..oHweehhweeso..", "..ohheehhheeso..",
        "..ohhhhhhhhhso..", "..ohhhmmmmhhso..", "..oAAAAAAAAAAo..", "...oshhhhhhso...", "....oooooooo....",
    },
};
static const char *const legs[3][3] = {
    {"....oho..oho....", "...oho....oho...", "...oo......oo..."},
    {".....oho.oho....", ".....oho.oho....", ".....oo...oo...."},
    {"....oo....oo....", "................", "................"},
};

/* The title carousel fades runners toward its edges (sprite_shade below 1)
 * and greys out locked ones; everything else draws them as they are. */
static float sprite_shade = 1;
static bool sprite_grey;

static Color sprite_color(char ch, const VrCharacter *c)
{
    static const uint8_t outline_rgb[3] = {12, 12, 20}, eye_rgb[3] = {16, 14, 28}, white_rgb[3] = {255, 255, 255};
    const uint8_t *v;
    switch (ch) {
    case 'o': v = outline_rgb; break;
    case 'H': v = c->colors[0]; break;
    case 'h': v = c->colors[1]; break;
    case 's': v = c->colors[2]; break;
    case 'A': v = c->colors[3]; break;
    case 'e': case 'm': v = eye_rgb; break;
    case 'w': v = white_rgb; break;
    default: return RGB(255, 0, 255);
    }
    int r = v[0], g = v[1], b = v[2];
    if (sprite_grey) { int y = (r * 3 + g * 5 + b * 2) / 10; r = g = b = 40 + y / 3; }
    if (sprite_shade < 1) { r = (int)(r * sprite_shade); g = (int)(g * sprite_shade); b = (int)(b * sprite_shade); }
    return RGB(r, g, b);
}

static char sprite_cell(int look, bool back, int pose, int x, int y)
{
    if (x < 0 || x >= 16) return '.';
    const char *line = y < 13 ? bodies[look][y] : legs[pose][y - 13];
    size_t n = strlen(line);
    char ch = (size_t)x < n ? line[x] : '.';
    if (back && y < 13) {
        if (ch == 'e' || ch == 'w' || ch == 'm') ch = 'h';
        if (ch == 'h' && (x == 7 || x == 8) && y >= 5 && y <= 10) ch = 'A'; /* a stripe down the back */
    }
    return ch;
}

/* Draw a runner with its feet centred on (cx, bottom), merging runs of a colour into one rect. */
static void blit_runner_style(int character, bool back, int pose, int cx, int bottom, int px, bool ghost)
{
    const VrCharacter *c = &vr_characters[character];
    int ox = cx - 8 * px, oy = bottom - 16 * px;
    for (int y = 0; y < 16; ++y) {
        if (ghost && ((y + (int)(frame >> 2)) & 1)) continue; /* a duplicate: see-through scanlines */
        int x = 0;
        while (x < 16) {
            char ch = sprite_cell(c->look, back, pose, x, y);
            if (ch == '.') { ++x; continue; }
            int end = x + 1;
            while (end < 16 && sprite_cell(c->look, back, pose, end, y) == ch) ++end;
            rect(ox + x * px, oy + y * px, (end - x) * px, px, sprite_color(ch, c));
            x = end;
        }
    }
}

static void blit_runner(int character, bool back, int pose, int cx, int bottom, int px)
{
    blit_runner_style(character, back, pose, cx, bottom, px, false);
}

static int run_pose(void)
{
    if (!pl.grounded) return 2;
    return (int)(pl.z / 1.1f) & 1;
}

static void draw_runner(void)
{
    if (attract) return;
    float fx = pl.x + pl.gx * VR_RADIUS, fy = pl.y + pl.gy * VR_RADIUS, sx, sy;
    /* Echo's duplicates, farther ones first */
    for (int i = 0; i < ECHOES; ++i) {
        const VrPlayer *e = &echoes[i];
        float ex, ey;
        if (echo_life[i] <= 0 || e->z < pl.z - 0.5f) continue;
        if (project(world(e->x + e->gx * VR_RADIUS, e->y + e->gy * VR_RADIUS, e->z), &ex, &ey, NULL))
            blit_runner_style(pl.character, true, e->grounded ? (int)(e->z / 1.1f) & 1 : 2, (int)ex, (int)ey + 1, 2, true);
    }
    if (!project(world(fx, fy, pl.z), &sx, &sy, NULL)) return;
    /* Magnet: a dotted pull line to the shard it is drawn to */
    if (pl.pull_row >= 0 && !pl.grounded) {
        VrRow *r = vr_row(pl.pull_row);
        if (r && r->shard >= 0 && !r->shard_taken) {
            const VrShape *sh = &vr_shapes[r->shape];
            int face = r->shard / sh->per_face, t = r->shard % sh->per_face;
            float u = -sh->face_width * 0.5f + (t + 0.5f) * sh->tile_width, qx, qy, tx, ty;
            vr_face_point(r->shape, face, u, 0.8f, &qx, &qy);
            if (project(world(qx, qy, (r->index + 0.5f) * VR_ROW_LEN), &tx, &ty, NULL))
                for (int k = 1; k < 10; ++k) {
                    float f = (k + (frame & 3) * 0.25f) / 10.0f;
                    rect((int)(sx + (tx - sx) * f) - 1, (int)(sy - 16 + (ty - sy + 16) * f) - 1, 2, 2, RGB(255, 120, 120));
                }
        }
    }
    blit_runner(pl.character, true, run_pose(), (int)sx, (int)sy + 1, 2);
}

static void draw_shards(void)
{
    int first = vr_row_of(pl.z) - 1, last = vr_row_of(pl.z) + 30;
    for (int row = last; row >= first; --row) {
        VrRow *r = vr_row(row);
        if (!r || r->shard < 0 || r->shard_taken) continue;
        const VrShape *s = &vr_shapes[r->shape];
        int face = r->shard / s->per_face, k = r->shard % s->per_face;
        float u = -s->face_width * 0.5f + (k + 0.5f) * s->tile_width;
        float bob = sinf(frame * 0.1f + row) * 0.12f;
        float x, y, sx, sy, w;
        vr_face_point(r->shape, face, u, 0.75f + bob, &x, &y);
        if (!project(world(x, y, row * VR_ROW_LEN + 1.25f), &sx, &sy, &w)) continue;
        int size = (int)(40 / w);
        if (size < 1) size = 1;
        if (size > 8) size = 8;
        float f = fog(row * VR_ROW_LEN);
        if (f <= 0.05f) continue;
        Color edge = RGB((int)(66 * f), (int)(207 * f), (int)(223 * f)), core = RGB((int)(230 * f), (int)(255 * f), (int)(255 * f));
        for (int i = -size; i <= size; ++i) {
            int half = size - (i < 0 ? -i : i);
            rect((int)sx - half, (int)sy + i, 2 * half + 1, 1, edge);
        }
        if (size > 2) rect((int)sx - 1, (int)sy - size / 2, 2, size, core);
    }
}

/* ---- drawing: HUD and overlays ---- */

#ifdef __3DS__
/* The 3DS's lower screen: distance, the level's progress, shards, the
 * runners in reserve and the bridge meter, all off the tunnel view. */
static void runner_bottom_panel(int top, int bottom)
{
    (void)bottom;
    char text[48];
    float metres = pl.z - start_z;
    if (metres < 0) metres = 0;
    snprintf(text, sizeof(text), "%u m", (unsigned)metres);
    label(14, top + 8, 3, UI_TEXT, text);
    if (endless) {
        snprintf(text, sizeof(text), "Best %u m", save_data.best_m > (unsigned)metres ? save_data.best_m : (unsigned)metres);
        label(16, top + 40, 1, RGB(236, 200, 112), text);
    } else {
        label(16, top + 40, 1, UI_MUTED, vr_levels[level].name);
        float done = vr_builder.length ? (pl.z - start_z) / (vr_builder.length * VR_ROW_LEN - start_z) : 0;
        done = done < 0 ? 0 : done > 1 ? 1 : done;
        rect(16, top + 54, 288, 5, RGB(30, 34, 50));
        rect(16, top + 54, (int)(288 * done), 5, RGB(66, 207, 223));
        snprintf(text, sizeof(text), "%u%%", (unsigned)(done * 100));
        label(304 - label_width(1, text), top + 40, 1, UI_MUTED, text);
    }
    /* shards, with the diamond */
    snprintf(text, sizeof(text), "%u", run_shards);
    int x = 304 - label_width(2, text);
    label(x, top + 12, 2, RGB(140, 236, 246), text);
    for (int i = -5; i <= 5; ++i) {
        int half = 5 - (i < 0 ? -i : i);
        rect(x - 14 - half, top + 20 + i, 2 * half + 1, 1, RGB(66, 207, 223));
    }
    int row = top + 70;
    bottom_box(12, row, 296, 34);
    label(20, row + 13, 1, UI_MUTED, "Runners");
    for (int i = 0; i < reserves; ++i) blit_runner(pl.character, false, 0, 84 + i * 22, row + 27, 1); /* y is the feet */
    const VrCharacter *rc = runner_char();
    if (rc->traits & TR_BRIDGE) {
        label(176, row + 13, 1, UI_MUTED, "Bridge");
        rect(222, row + 15, 76, 5, RGB(30, 34, 50));
        rect(222, row + 15, (int)(76 * pl.energy), 5, rc->bridge_rows <= 3 ? RGB(255, 186, 80) : RGB(120, 240, 255));
    }
}
#endif

/* The stats in the corners of the tunnel view (on the 3DS they are on the
 * lower screen instead: runner_bottom_panel). */
#ifndef __3DS__
static void draw_hud_stats(const VrCharacter *rc)
{
    char text[48];
    float metres = pl.z - start_z;
    if (metres < 0) metres = 0;
    snprintf(text, sizeof(text), "%u m", (unsigned)metres);
    label(10, 8, 2, UI_TEXT, text);
    if (endless) {
        snprintf(text, sizeof(text), "Best %u m", save_data.best_m > (unsigned)metres ? save_data.best_m : (unsigned)metres);
        label(12, 30, 1, RGB(236, 200, 112), text);
    } else {
        label(12, 30, 1, UI_MUTED, vr_levels[level].name);
        float done = vr_builder.length ? (pl.z - start_z) / (vr_builder.length * VR_ROW_LEN - start_z) : 0;
        done = done < 0 ? 0 : done > 1 ? 1 : done;
        rect(12, 42, 100, 3, RGB(30, 34, 50));
        rect(12, 42, (int)(100 * done), 3, RGB(66, 207, 223));
    }
    snprintf(text, sizeof(text), "%u", run_shards);
    int x = 468 - label_width(2, text);
    label(x, 8, 2, RGB(140, 236, 246), text);
    for (int i = -4; i <= 4; ++i) { int half = 4 - (i < 0 ? -i : i); rect(x - 12 - half, 16 + i, 2 * half + 1, 1, RGB(66, 207, 223)); }
    for (int i = 0; i < reserves; ++i) blit_runner(pl.character, false, 0, 460 - i * 18, 52, 1);
    if (rc->traits & TR_BRIDGE) {
        label(362, 60, 1, UI_MUTED, "Bridge");
        rect(408, 63, 60, 4, RGB(30, 34, 50));
        rect(408, 63, (int)(60 * pl.energy), 4, rc->bridge_rows <= 3 ? RGB(255, 186, 80) : RGB(120, 240, 255));
    }
}
#endif

static void draw_hud(void)
{
    const VrCharacter *rc = runner_char();
#ifdef __3DS__
    bottom_screen_panel(runner_bottom_panel);
#else
    draw_hud_stats(rc);
#endif
    if ((rc->traits & TR_GRAVITY) && !pl.grounded && pl.float_time > 0 && pl.float_time < 1)
        rect(WIDTH / 2 - 20, 250, (int)(40 * (1 - pl.float_time)), 3, RGB(200, 160, 255));
    if (flash) {
        Color glow = RGB(150, 236, 246);
        rect(0, 0, WIDTH, 1 + flash / 3, glow);
        rect(0, HEIGHT - 1 - flash / 3, WIDTH, 1 + flash / 3, glow);
    }
    if (banner_timer && banner_text) ui_center(WIDTH / 2, 70, 2, RGB(255, 236, 160), banner_text);
    if (intro > 10) ui_center(WIDTH / 2, 96, 2, UI_TEXT, endless ? "Beyond the Rim" : vr_levels[level].name);
    if (pl.out && !failed) ui_center(WIDTH / 2, 110, 1, RGB(255, 150, 160), "Falling...");
}

static void draw_dev(void)
{
    char text[96];
    VrRow *r = vr_row(vr_row_of(pl.z));
    half_tint_rect(0, 52, 300, 52, RGB(0, 0, 0));
    snprintf(text, sizeof(text), "z %.1f row %d shape %d (%d sides) face %d", pl.z, vr_row_of(pl.z), pl.shape,
             vr_shapes[pl.shape].sides, pl.face);
    label(4, 55, 1, UI_TEXT, text);
    snprintf(text, sizeof(text), "g %.2f,%.2f  v %.1f,%.1f,%.1f  %s", pl.gx, pl.gy, pl.vx, pl.vy, pl.vz, pl.grounded ? "ground" : "air");
    label(4, 67, 1, UI_TEXT, text);
    if (r) {
        const VrSegment *s = &vr_segments[r->segment];
        static const char *const tiers[] = {"easy", "inter", "hard", "expert"};
        snprintf(text, sizeof(text), "seg %d %s (%s) shifts %u", r->segment, vr_pattern_names[s->pattern], tiers[s->tier], pl.shifts);
        label(4, 79, 1, UI_TEXT, text);
    }
    snprintf(text, sizeof(text), "scene verts %u  support %d", scene_peak, pl.support);
    label(4, 91, 1, UI_TEXT, text);
    scene_peak = 0;
}

/* ---- drawing: menus ---- */

/* The title: VOIDRUN in round, chunky strokes, each letter a few
 * polylines in a 22x32 box, drawn as overlapping disks: a dark grey pass
 * for the outline, then the medium grey fill on top. */
typedef struct { int8_t n; int8_t pt[24][2]; } TitleStroke;
typedef struct { int8_t width, strokes; TitleStroke s[3]; } TitleLetter;

static void letter_arc(TitleStroke *t, float cx, float cy, float rx, float ry, float a0, float a1, int steps)
{
    for (int i = 0; i <= steps && t->n < 24; ++i) {
        float a = a0 + (a1 - a0) * i / steps;
        t->pt[t->n][0] = (int8_t)lrintf(cx + rx * cosf(a));
        t->pt[t->n][1] = (int8_t)lrintf(cy + ry * sinf(a));
        ++t->n;
    }
}
static void letter_pt(TitleStroke *t, int x, int y) { t->pt[t->n][0] = (int8_t)x; t->pt[t->n][1] = (int8_t)y; ++t->n; }

static const TitleLetter *title_letters(void)
{
    static TitleLetter l[7];
    static bool made;
    if (made) return l;
    made = true;
    const float pi = 3.14159265f;
    memset(l, 0, sizeof(l));
    /* V */
    l[0].width = 24; l[0].strokes = 1;
    letter_pt(&l[0].s[0], 0, 0); letter_pt(&l[0].s[0], 12, 32); letter_pt(&l[0].s[0], 24, 0);
    /* O */
    l[1].width = 24; l[1].strokes = 1;
    letter_arc(&l[1].s[0], 12, 16, 12, 16, 0, 2 * pi, 22);
    /* I */
    l[2].width = 0; l[2].strokes = 1;
    letter_pt(&l[2].s[0], 0, 0); letter_pt(&l[2].s[0], 0, 32);
    /* D */
    l[3].width = 22; l[3].strokes = 1;
    letter_pt(&l[3].s[0], 0, 32); letter_pt(&l[3].s[0], 0, 0);
    letter_arc(&l[3].s[0], 6, 16, 16, 16, -pi / 2, pi / 2, 14);
    letter_pt(&l[3].s[0], 0, 32);
    /* R */
    l[4].width = 20; l[4].strokes = 2;
    letter_pt(&l[4].s[0], 0, 32); letter_pt(&l[4].s[0], 0, 0);
    letter_arc(&l[4].s[0], 9, 9, 10, 9, -pi / 2, pi / 2, 10);
    letter_pt(&l[4].s[0], 0, 18);
    letter_pt(&l[4].s[1], 9, 18); letter_pt(&l[4].s[1], 20, 32);
    /* U */
    l[5].width = 22; l[5].strokes = 1;
    letter_pt(&l[5].s[0], 0, 0);
    letter_arc(&l[5].s[0], 11, 21, 11, 11, pi, 0, 12);
    letter_pt(&l[5].s[0], 22, 0);
    /* N */
    l[6].width = 20; l[6].strokes = 1;
    letter_pt(&l[6].s[0], 0, 32); letter_pt(&l[6].s[0], 0, 0); letter_pt(&l[6].s[0], 20, 32); letter_pt(&l[6].s[0], 20, 0);
    return l;
}

static void draw_title_word(int cx, int y)
{
    enum { GAP = 15, THICK = 5, EDGE = 2 };
    const TitleLetter *l = title_letters();
    int width = 0;
    for (int i = 0; i < 7; ++i) width += l[i].width + (i ? GAP : 0);
    for (int pass = 0; pass < 2; ++pass) {
        int x = cx - width / 2;
        int radius = pass ? THICK : THICK + EDGE;
        Color color = pass ? RGB(148, 150, 156) : RGB(62, 64, 70);
        for (int i = 0; i < 7; ++i) {
            for (int k = 0; k < l[i].strokes; ++k) {
                const TitleStroke *t = &l[i].s[k];
                for (int j = 0; j + 1 < t->n; ++j) {
                    float x0 = t->pt[j][0], y0 = t->pt[j][1], x1 = t->pt[j + 1][0], y1 = t->pt[j + 1][1];
                    float len = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
                    int steps = (int)(len / 2) + 1;
                    for (int q = 0; q <= steps; ++q) {
                        float f = (float)q / steps;
                        disk(x + (int)lrintf(x0 + (x1 - x0) * f), y + (int)lrintf(y0 + (y1 - y0) * f), radius, color);
                    }
                }
            }
            x += l[i].width + GAP;
        }
    }
}

/* A box with its corners clipped by one pixel: the "slightly rounded" look. */
static void round_box(int x, int y, int w, int h, Color fill, Color edge, int thick)
{
    rect(x + 1, y, w - 2, h, edge);
    rect(x, y + 1, w, h - 2, edge);
    rect(x + thick + 1, y + thick, w - 2 * thick - 2, h - 2 * thick, fill);
    rect(x + thick, y + thick + 1, w - 2 * thick, h - 2 * thick - 2, fill);
}

static void round_outline(int x, int y, int w, int h, Color edge)
{
    rect(x + 2, y, w - 4, 1, edge);
    rect(x + 2, y + h - 1, w - 4, 1, edge);
    rect(x, y + 2, 1, h - 4, edge);
    rect(x + w - 1, y + 2, 1, h - 4, edge);
    rect(x + 1, y + 1, 1, 1, edge);
    rect(x + w - 2, y + 1, 1, 1, edge);
    rect(x + 1, y + h - 2, 1, 1, edge);
    rect(x + w - 2, y + h - 2, 1, 1, edge);
}

static void padlock(int cx, int cy)
{
    /* translucent: half-tinted, so the runner shows through */
    Color c = RGB(220, 222, 228);
    half_tint_rect(cx - 6, cy - 1, 12, 9, c);
    half_tint_rect(cx - 4, cy - 7, 2, 6, c);
    half_tint_rect(cx + 2, cy - 7, 2, 6, c);
    half_tint_rect(cx - 2, cy - 8, 4, 2, c);
    rect(cx - 1, cy + 2, 2, 3, RGB(40, 42, 48));
}

static void galaxy_icon(int cx, int cy, Color c)
{
    disk(cx, cy, 2, c);
    for (int arm = 0; arm < 2; ++arm)
        for (int i = 2; i < 14; ++i) {
            float a = i * 0.42f + arm * 3.14159f, r = 1.5f + i * 0.45f;
            rect(cx + (int)lrintf(cosf(a) * r), cy + (int)lrintf(sinf(a) * r * 0.7f), 1, 1, c);
        }
}

static void cart_icon(int cx, int cy, Color c)
{
    rect(cx - 7, cy - 5, 3, 1, c);          /* handle */
    rect(cx - 5, cy - 5, 1, 7, c);
    rect(cx - 4, cy - 3, 10, 1, c);         /* basket */
    rect(cx - 4, cy + 1, 9, 1, c);
    rect(cx + 5, cy - 3, 1, 4, c);
    rect(cx - 1, cy - 3, 1, 4, c);
    rect(cx + 2, cy - 3, 1, 4, c);
    disk(cx - 3, cy + 4, 1, c);             /* wheels */
    disk(cx + 4, cy + 4, 1, c);
}

static void title_button(int x, int y, int w, const char *text, bool focus, int icon)
{
    enum { H = 22 };
    round_box(x, y, w, H, focus ? RGB(236, 237, 240) : RGB(192, 194, 198), focus ? RGB(120, 122, 128) : RGB(84, 86, 92), focus ? 2 : 1);
    Color ink = RGB(14, 14, 18);
    int tw = label_width(1, text), iw = icon ? 18 : 0, tx = x + (w - tw - iw) / 2 + iw;
    if (icon == 1) galaxy_icon(tx - 11, y + H / 2, ink);
    if (icon == 2) cart_icon(tx - 11, y + H / 2 - 1, ink);
    label(tx, y + (H - 8) / 2, 1, ink, text);
}

static void draw_carousel(int cy)
{
    enum { SPACING = 46, SHOWN = 7 };
    /* ease toward the cursor along the shorter way round the ring */
    float n = VR_CHARACTER_COUNT, target = crew_row + n * roundf((carousel_pos - crew_row) / n);
    carousel_pos += (target - carousel_pos) * 0.3f;
    if (fabsf(target - carousel_pos) < 0.01f) carousel_pos = target;
    int first = (int)floorf(carousel_pos) - SHOWN / 2 - 1;
    for (int k = first; k <= first + SHOWN + 2; ++k) {
        float off = k - carousel_pos;
        if (fabsf(off) > SHOWN / 2 + 0.9f) continue;
        int i = ((k % VR_CHARACTER_COUNT) + VR_CHARACTER_COUNT) % VR_CHARACTER_COUNT;
        int x = WIDTH / 2 + (int)lrintf(off * SPACING);
        bool have = save_data.crew >> i & 1;
        /* full brightness in the middle five, fading to black past them */
        float shade = 1 - (fabsf(off) - 1.6f) / 2.3f;
        shade = shade > 1 ? 1 : shade < 0 ? 0 : shade;
        if (shade <= 0.02f) continue;
        if (!have) {
            int g = (int)(14 * shade);
            disk(x, cy, 16, RGB(g, g, g)); /* a faint grey glow */
            disk(x, cy, 12, RGB(g * 2, g * 2, g * 2));
        }
        sprite_shade = have ? shade : shade * 0.75f;
        sprite_grey = !have;
        blit_runner(i, false, i == crew_row && title_row == TITLE_PICKER ? (int)(frame / 8) & 1 : 0, x, cy + 16, 2);
        sprite_shade = 1;
        sprite_grey = false;
        if (!have && shade > 0.4f) padlock(x, cy + 2);
    }
    /* the cursor: a thin cyan box, brighter while the row has focus */
    round_outline(WIDTH / 2 - 21, cy - 21, 42, 42, title_row == TITLE_PICKER ? RGB(80, 240, 255) : RGB(40, 120, 132));
}

static void draw_crew_info(void)
{
    const VrCharacter *c = &vr_characters[crew_row];
    round_box(90, 70, 300, 136, RGB(20, 21, 26), RGB(84, 86, 92), 1);
    sprite_grey = true;
    blit_runner(crew_row, false, 0, 140, 160, 4);
    sprite_grey = false;
    padlock(140, 130);
    label(190, 82, 2, UI_TEXT, c->name);
    label(190, 104, 1, UI_MUTED, c->blurb);
    label(190, 122, 1, RGB(236, 200, 112), c->ability_name);
    char text[48];
    snprintf(text, sizeof(text), "Unlock: %u Flux Shards", (unsigned)c->cost);
    label(190, 150, 1, UI_TEXT, text);
    snprintf(text, sizeof(text), "You have %u", save_data.shards);
    label(190, 164, 1, save_data.shards >= c->cost ? UI_ACCENT : UI_MUTED, text);
    if (c->alternate) {
        snprintf(text, sizeof(text), "A variation of %s", vr_characters[c->alternate - 1].name);
        label(190, 184, 1, UI_MUTED, text);
    }
    control_guide(250, (const ControlHint[]){{BUTTON_CONFIRM, "Unlock"}, {BUTTON_BACK, "Close"}}, 2);
}

static void draw_title(void)
{
    rect(0, 0, WIDTH, HEIGHT, RGB(0, 0, 0));
    draw_title_word(WIDTH / 2, 20);
    draw_carousel(98);
    if (crew_info) { draw_crew_info(); return; }
    int y = 138;
    title_button(138, y, 100, "Explore Mode", title_row == TITLE_EXPLORE, 0);
    title_button(242, y, 100, "Infinite Mode", title_row == TITLE_INFINITE, 0);
    title_button(138, y + 26, 204, "Galaxy Map", title_row == TITLE_GALAXY, 1);
    title_button(138, y + 52, 204, "Shop", title_row == TITLE_SHOP, 2);
    control_guide(250, (const ControlHint[]){{BUTTON_CONFIRM, "Select"}, {BUTTON_START, "Options"}, {BUTTON_TRIANGLE, "Star Marks"}, {BUTTON_BACK, "Leave"}}, 4);
}

static void region_xy(int r, int *x, int *y)
{
    *x = 170 + vr_regions[r].x * 30;
    *y = 222 + vr_regions[r].y * 21;
}

static void draw_chart(void)
{
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(2, 3, 10));
    label(12, 8, 2, RGB(66, 207, 223), "Constellation Chart");
    /* lines between regions and the ones that open them */
    for (int r = 0; r < VR_REGION_COUNT; ++r)
        for (int k = 0; k < 2; ++k) {
            int n = vr_regions[r].needs[k];
            if (n == 255) continue;
            int x0, y0, x1, y1;
            region_xy(r, &x0, &y0);
            region_xy(n, &x1, &y1);
            int steps = 16;
            for (int i = 0; i <= steps; ++i)
                rect(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps, 2, 2, region_open(r) ? RGB(90, 110, 160) : RGB(40, 44, 64));
        }
    for (int r = 0; r < VR_REGION_COUNT; ++r) {
        int x, y;
        region_xy(r, &x, &y);
        bool open = region_open(r), done = region_complete(r), focus = r == chart_region;
        int size = focus ? 6 + ((frame / 8) & 1) : 4;
        Color c = !open ? RGB(60, 60, 80) : done ? RGB(255, 226, 120) : RGB(150, 220, 255);
        for (int i = -size; i <= size; ++i) { int half = size - (i < 0 ? -i : i); rect(x - half, y + i, 2 * half + 1, 1, c); }
        if (focus) outline(x - 10, y - 10, 21, 21, UI_ACCENT);
    }
    const VrRegion *g = &vr_regions[chart_region];
    ui_panel(318, 40, 152, 170);
    label(326, 50, 1, UI_TEXT, g->name);
    label(326, 66, 1, UI_MUTED, g->blurb);
    int done = 0;
    for (int i = 0; i < g->count; ++i) done += level_cleared(g->first + i);
    char text[40];
    snprintf(text, sizeof(text), "Levels %d / %d", done, g->count);
    label(326, 90, 1, RGB(236, 200, 112), text);
    for (int i = 0; i < g->count; ++i) {
        int l = g->first + i;
        label(326, 108 + i * 12, 1, level_cleared(l) ? RGB(255, 226, 120) : level_open(l) ? UI_TEXT : RGB(80, 84, 100),
              vr_levels[l].name);
    }
    control_guide(250, (const ControlHint[]){{BUTTON_DPAD, "Region"}, {BUTTON_CONFIRM, "Levels"}, {BUTTON_BACK, "Back"}}, 3);
}

static void draw_levels(void)
{
    const VrRegion *g = &vr_regions[chart_region];
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(2, 3, 10));
    label(12, 8, 2, RGB(66, 207, 223), g->name);
    label(14, 30, 1, UI_MUTED, g->blurb);
    for (int i = 0; i < g->count; ++i) {
        int l = g->first + i, y = 44 + i * 24;
        bool focus = i == level_row, open = level_open(l);
        ui_card(60, y, 360, 21, focus);
        char text[48];
        snprintf(text, sizeof(text), "%d. %s", l + 1, vr_levels[l].name);
        label(72, y + 7, 1, open ? (focus ? UI_TEXT : UI_MUTED) : RGB(80, 84, 100), text);
        const VrShape *s = &vr_shapes[vr_levels[l].shape];
        snprintf(text, sizeof(text), "%d sides  %d m", s->sides, (int)(vr_levels[l].rows * VR_ROW_LEN));
        label(270, y + 7, 1, UI_MUTED, open ? text : "Locked");
        if (level_cleared(l)) achievement_icon(398, y + 3, true);
    }
    control_guide(250, (const ControlHint[]){{BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_CONFIRM, "Run"}, {BUTTON_BACK, "Chart"}}, 3);
}

static void stat_bar(int x, int y, const char *name, float value)
{
    label(x, y, 1, UI_MUTED, name);
    rect(x + 70, y + 2, 100, 5, RGB(30, 34, 50));
    int w = (int)(100 * value);
    rect(x + 70, y + 2, w < 4 ? 4 : w > 100 ? 100 : w, 5, RGB(66, 207, 223));
}

static void draw_crew(void)
{
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(2, 3, 10));
    label(12, 8, 2, RGB(66, 207, 223), "Shop");
    {
        char have[32];
        snprintf(have, sizeof(have), "Flux Shards %u", save_data.shards);
        label(WIDTH - 12 - label_width(1, have), 14, 1, RGB(140, 236, 246), have);
    }
    const VrCharacter *c = &vr_characters[crew_row];
    bool owned = save_data.crew >> crew_row & 1;
    /* ten runners, then the five variations after a gap */
    for (int i = 0; i < VR_CHARACTER_COUNT; ++i) {
        int x = 14 + i * 29 + (i >= 10 ? 10 : 0);
        bool have = save_data.crew >> i & 1;
        ui_card(x, 40, 27, 30, i == crew_row);
        if (have) blit_runner(i, false, 0, x + 13, 66, 1);
        else label(x + 10, 50, 1, UI_MUTED, "?");
    }
    label(14 + 10 * 29 + 10, 74, 1, UI_MUTED, "Variations");
    ui_panel(40, 86, 400, 150);
    blit_runner(crew_row, false, (frame / 8) & 1, 110, 200, 5);
    label(180, 98, 2, UI_TEXT, c->name);
    label(180, 120, 1, UI_MUTED, c->blurb);
    stat_bar(180, 140, "Speed", (c->run_speed - 8.5f) / 4);
    stat_bar(180, 154, "Jump", (c->jump_speed - 7.4f) / 2.4f);
    stat_bar(180, 168, "Handling", (c->lat_max + c->ground_accel / 10 - 8.5f) / 4);
    label(180, 186, 1, RGB(236, 200, 112), c->ability_name);
    char text[48];
    if (owned) snprintf(text, sizeof(text), crew_row == save_data.character ? "Running" : CROSS_NAME ": run as %s", c->name);
    else snprintf(text, sizeof(text), "Unlock: %u Flux Shards (you have %u)", (unsigned)c->cost, save_data.shards);
    label(180, 210, 1, owned ? UI_ACCENT : UI_TEXT, text);
    control_guide(250, (const ControlHint[]){{BUTTON_DPAD_HORIZONTAL, "Runner"}, {BUTTON_CONFIRM, owned ? "Pick" : "Unlock"}, {BUTTON_BACK, "Back"}}, 3);
}

static void draw_marks(void)
{
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(2, 3, 10));
    label(12, 8, 2, RGB(66, 207, 223), "Star Marks");
    int have = 0;
    for (int i = 0; i < MARK_COUNT; ++i) have += save_data.marks >> i & 1;
    char text[32];
    snprintf(text, sizeof(text), "%d of %d", have, MARK_COUNT);
    label(380, 14, 1, RGB(236, 200, 112), text);
    for (int i = 0; i < 8 && marks_scroll + i < MARK_COUNT; ++i) {
        int m = marks_scroll + i, y = 36 + i * 26;
        bool got = save_data.marks >> m & 1;
        ui_card(40, y, 400, 22, false);
        achievement_icon(46, y + 4, got);
        label(68, y + 4, 1, got ? UI_TEXT : UI_MUTED, mark_names[m][0]);
        label(68, y + 13, 1, UI_MUTED, mark_names[m][1]);
    }
    control_guide(250, (const ControlHint[]){{BUTTON_DPAD_VERTICAL, "Scroll"}, {BUTTON_BACK, "Back"}}, 2);
}

static void draw_options(void)
{
    half_tint_rect(0, 0, WIDTH, HEIGHT, RGB(2, 3, 10));
    label(12, 8, 2, RGB(66, 207, 223), "Options");
    const char *names[2] = {"Reserve Crew", "Developer overlay"};
    const char *info[2] = {"Two recoveries a run after a fall (On), or none (Off)",
                           "Position, gravity, segment and vertex counts; Select toggles it in a run"};
    bool values[2] = {save_data.reserve, save_data.dev};
    for (int i = 0; i < 2; ++i) {
        int y = 60 + i * 32;
        ui_card(90, y, 300, 24, i == options_row);
        label(104, y + 8, 1, i == options_row ? UI_TEXT : UI_MUTED, names[i]);
        label(330, y + 8, 1, values[i] ? UI_ACCENT : UI_MUTED, values[i] ? "On" : "Off");
    }
    ui_center(WIDTH / 2, 140, 1, UI_MUTED, info[options_row]);
    control_guide(250, (const ControlHint[]){{BUTTON_DPAD_VERTICAL, "Choose"}, {BUTTON_CONFIRM, "Change"}, {BUTTON_BACK, "Back"}}, 3);
}

static void draw(MenuAction focus)
{
    gpu_begin();
    rect(0, 0, WIDTH, HEIGHT, RGB(3, 4, 12));
    if (screen == SCREEN_TITLE) { /* plain black: no tunnel behind the title */
        draw_title();
        if (mark_banner_timer) {
            half_tint_rect(110, 250, 260, 18, RGB(0, 0, 0));
            ui_center(WIDTH / 2, 255, 1, RGB(255, 226, 120), mark_banner);
        }
        mark_banner_pending = false;
        return;
    }
    set_camera();
    draw_stars();
    gpu_scene_begin(projection, view_matrix);
    draw_falling();
    draw_shell();
    draw_details();
    draw_shadow();
    draw_boxes(vr_row_of(pl.z) + 1, vr_row_of(pl.z) + VR_VIEW_ROWS - 4);
    gpu_scene_end();
    if (screen != SCREEN_PLAY) {
        switch (screen) {
        case SCREEN_TITLE: draw_title(); break;
        case SCREEN_CHART: draw_chart(); break;
        case SCREEN_LEVELS: draw_levels(); break;
        case SCREEN_CREW: draw_crew(); break;
        case SCREEN_MARKS: draw_marks(); break;
        case SCREEN_OPTIONS: draw_options(); break;
        default: break;
        }
    } else {
        draw_shards();
        draw_runner();
        /* prisms the runner has passed are nearer the camera: over it */
        gpu_scene_begin(projection, view_matrix);
        draw_boxes(first_row(), vr_row_of(pl.z) + 1);
        gpu_scene_end();
        draw_hud();
        if (save_data.dev) draw_dev();
        if (!paused && !failed && !cleared && (GUIDE_STAYS || pl.z - start_z < 25))
            gameplay_guide(226, (const ControlHint[]){{BUTTON_DPAD_HORIZONTAL, "Move"}, {BUTTON_CONFIRM, JUMP_HINT}, {BUTTON_START, "Pause"}}, 3);
        if (paused || ((failed || cleared) && end_timer > 30)) {
            char detail[80];
            float metres = pl.z - start_z;
            if (paused) snprintf(detail, sizeof(detail), SQUARE_NAME ": restart");
            else if (endless) snprintf(detail, sizeof(detail), "%u m   Best %u m\nFlux Shards %u", (unsigned)metres, save_data.best_m, run_shards);
            else snprintf(detail, sizeof(detail), "%s\nFlux Shards %u", vr_levels[level].name, run_shards);
            ui_menu_primary = cleared ? (level + 1 < VR_LEVEL_COUNT && level_open(level + 1) ? "Next level" : "Run again") : "Try again";
            ui_game_menu("VOIDRUN", paused ? "Paused" : cleared ? "Level clear!" : new_best ? "New best!" : "Lost in the void",
                         detail, paused, false, focus);
            ui_menu_primary = NULL;
        }
    }
    if (mark_banner_timer) {
        half_tint_rect(110, 250, 260, 18, RGB(0, 0, 0));
        ui_center(WIDTH / 2, 255, 1, RGB(255, 226, 120), mark_banner);
    }
    mark_banner_pending = false;
}

static bool pause_menu_open(void) { return screen == SCREEN_PLAY && paused && !failed && !cleared; }
static bool run_ended(void) { return screen == SCREEN_PLAY && (failed || cleared) && end_timer > 30; }
static bool setup_menu_open(void) { return screen == SCREEN_TITLE && !crew_info; }

/* ---- Save states ----
 * The run (runner, timers, recovery spots, camera) and the world it runs
 * in: the tunnel map and the level builder, which live in voidrun_world.c
 * and voidrun_levels.c. Left out: save_data (voidrun.dat: shards, unlocks,
 * bests, which a load must never roll back), the scene buffers and the
 * banner text pointer. The last three regions are filled in by save_link(). */
static SaveRegion save_regions[] = {
    SAVE_REGION(screen), SAVE_REGION(title_row), SAVE_REGION(chart_region), SAVE_REGION(level_row),
    SAVE_REGION(crew_row), SAVE_REGION(marks_scroll), SAVE_REGION(options_row), SAVE_REGION(frame),
    SAVE_REGION(age), SAVE_REGION(pl), SAVE_REGION(endless), SAVE_REGION(paused), SAVE_REGION(failed),
    SAVE_REGION(cleared), SAVE_REGION(new_best), SAVE_REGION(attract), SAVE_REGION(level),
    SAVE_REGION(end_timer), SAVE_REGION(intro), SAVE_REGION(start_z), SAVE_REGION(reserves),
    SAVE_REGION(reserves_used), SAVE_REGION(rewind_used), SAVE_REGION(run_shards),
    SAVE_REGION(visited_faces), SAVE_REGION(visited_shape), SAVE_REGION(flash), SAVE_REGION(hold),
    SAVE_REGION(safe_spots), SAVE_REGION(safe_count), SAVE_REGION(endless_seed), SAVE_REGION(cam_roll),
    SAVE_REGION(cam_ax), SAVE_REGION(cam_ay), SAVE_REGION(cam_lift), SAVE_REGION(cam_snap),
    SAVE_REGION(vr_builder), SAVE_REGION(echoes), SAVE_REGION(echo_life), SAVE_REGION(echo_wait),
    {NULL, sizeof(VrRow) * VR_RING}, {NULL, sizeof(int)}, {NULL, sizeof(int)},
};
enum { SAVE_REGION_COUNT = sizeof(save_regions) / sizeof(save_regions[0]) };

static void save_link(void)
{
    VrMemory map, counters[2];
    vr_map_memory(&map);
    vr_builder_memory(counters);
    SaveRegion *tail = &save_regions[SAVE_REGION_COUNT - 3];
    tail[0] = (SaveRegion){map.data, map.size};
    tail[1] = (SaveRegion){counters[0].data, counters[0].size};
    tail[2] = (SaveRegion){counters[1].data, counters[1].size};
}

static void save_before_load(void)
{
    save_link();
    start(frame, DIFFICULTY_NORMAL); /* loads voidrun.dat and the shapes */
}

static void save_after_load(void)
{
    banner_text = NULL;
    banner_timer = 0;
    mark_banner_timer = 0;
    mark_banner_pending = false;
    if (pl.character >= VR_CHARACTER_COUNT) pl.character = 0;
    for (int i = 0; i < ECHOES; ++i)
        if (echoes[i].character >= VR_CHARACTER_COUNT) echo_life[i] = 0;
    audio_music(MUSIC_VOIDRUN);
}

static void save_describe(char *name, char *detail)
{
    snprintf(name, 24, "Voidrun");
    if (endless) snprintf(detail, 40, "Beyond the Rim  %u m", (unsigned)(pl.z - start_z));
    else snprintf(detail, 40, "%u. %s", (unsigned)level + 1, vr_levels[level].name);
}

static const SaveHooks save_hooks = {
    .version = 2, .regions = save_regions, .count = SAVE_REGION_COUNT, .before_save = save_link,
    .before_load = save_before_load, .after_load = save_after_load, .describe = save_describe,
};

const Game runner_game = {"voidrun", "Gravity tunnel platformer", start, step, draw,
                          pause_menu_open, run_ended, setup_menu_open, &save_hooks};

/* ---- the launcher cover: a raycast tunnel with the name on it ---- */

static const uint8_t font5x7[7][7] = { /* V O I D R U N */
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0a, 0x04}, {0x0e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e},
    {0x0e, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0e}, {0x1e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1e},
    {0x1e, 0x11, 0x11, 0x1e, 0x14, 0x12, 0x11}, {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e},
    {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11},
};

const Color *runner_cover(void)
{
    static Color art[RUNNER_COVER_W * RUNNER_COVER_H];
    static bool made;
    if (made) return art;
    made = true;
    const int cx = 70, cy = 38;
    for (int y = 0; y < RUNNER_COVER_H; ++y)
        for (int x = 0; x < RUNNER_COVER_W; ++x) {
            /* a hexagonal tunnel in flat cyan, darkening with depth, holes showing stars */
            float dx = x - cx, dy = (y - cy) * 1.25f;
            float angle = atan2f(dy, dx), r = sqrtf(dx * dx + dy * dy);
            float sector = 2 * pi / 6, a = fmodf(angle + pi + sector / 2, sector) - sector / 2;
            float edge = r * cosf(a);
            if (edge < 4) { art[y * RUNNER_COVER_W + x] = RGB(3, 4, 12); continue; }
            float depth = 300 / edge, along = tanf(a);
            int tile_z = (int)(depth / 2.5f), tile_x = (int)floorf((along + 0.6f) * 2.5f);
            int face = (int)floorf((angle + pi + sector / 2) / sector);
            bool hole = ((tile_z * 7 + tile_x * 3 + face * 5) % 9) == 0 && tile_z > 3;
            float fogv = 1 - depth / 70;
            if (fogv < 0) fogv = 0;
            Color c;
            if (hole || fogv <= 0) {
                bool star = ((x * 31 + y * 17) % 53) == 0;
                c = star ? RGB(200, 200, 255) : RGB(3, 4, 12);
            } else {
                float light = 0.8f + 0.2f * (face % 2);
                c = RGB((int)(0x42 * fogv * light), (int)(0xCF * fogv * light), (int)(0xDF * fogv * light));
            }
            art[y * RUNNER_COVER_W + x] = c;
        }
    const int scale = 3, letter_w = 6 * scale, total = 7 * letter_w - scale, ox = (RUNNER_COVER_W - total) / 2, oy = 6;
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < 7; ++i)
            for (int r = 0; r < 7; ++r)
                for (int col = 0; col < 5; ++col) {
                    if (!(font5x7[i][r] >> (4 - col) & 1)) continue;
                    for (int yy = pass ? 0 : -1; yy < scale + (pass ? 0 : 1); ++yy)
                        for (int xx = (pass ? 0 : -1); xx < scale + (pass ? 0 : 1); ++xx) {
                            int px = ox + i * letter_w + col * scale + xx, py = oy + r * scale + yy;
                            if (px < 0 || py < 0 || px >= RUNNER_COVER_W || py >= RUNNER_COVER_H) continue;
                            art[py * RUNNER_COVER_W + px] = pass ? (r < 3 ? RGB(236, 250, 255) : RGB(150, 236, 246)) : RGB(8, 10, 30);
                        }
                }
    /* NOVA running away from us */
    const VrCharacter *c = &vr_characters[0];
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            char ch = sprite_cell(c->look, true, 0, x, y);
            if (ch != '.') art[(52 + y) * RUNNER_COVER_W + 62 + x] = sprite_color(ch, c);
        }
    return art;
}
