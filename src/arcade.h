#ifndef ARCADE_H
#define ARCADE_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __3DS__
/* Shared layouts use a 480-unit width. Match the top screen's aspect so
 * the same scale maps both axes onto its native pixels. */
enum { TOP_W = 400, TOP_H = 240 };
enum { WIDTH = 480, HEIGHT = WIDTH * TOP_H / TOP_W, STRIDE = 512 };
#else
enum { WIDTH = 480, HEIGHT = 272, STRIDE = 512 };
#endif
typedef uint16_t Color;
#define RGB(r,g,b) ((Color)(((r) >> 3) | (((g) >> 2) << 5) | (((b) >> 3) << 11)))
#define UI_BG RGB(19, 24, 30)
#define UI_CARD RGB(30, 37, 44)
#define UI_FOCUS RGB(44, 57, 63)
#define UI_BORDER RGB(63, 77, 85)
#define UI_ACCENT RGB(153, 217, 192)
#define UI_TEXT RGB(247, 243, 232)
#define UI_MUTED RGB(172, 183, 188)
#define UI_RETURN_TO_TITLE "Return to Title"
#include "button_names.h"

typedef struct {
    float x, y;
    float analog_x, analog_y;
    unsigned held, pressed;
} Input;

unsigned menu_dpad_press(Input input);

typedef enum { DIFFICULTY_EASY, DIFFICULTY_NORMAL, DIFFICULTY_HARD, DIFFICULTY_COUNT } Difficulty;
/* In-game menu rows. MENU_RESTART ("New match") only appears after an arena run ends;
 * MENU_STATS only in the Diep pause menu; MENU_SAVE ("Save or load") in every pause menu. */
typedef enum { MENU_PRIMARY, MENU_STATS, MENU_RESTART, MENU_SAVE, MENU_PICKER, MENU_ACTION_COUNT } MenuAction;

/* Player options from the launcher's Options panel, saved with the settings. */
typedef struct {
    bool fast_cards;     /* quicker card animations and bot turns */
    bool board_warnings; /* check and threatened-piece marks in board games */
    bool kill_feed;      /* "You ate ..." lines in the arena games */
    uint8_t board_theme; /* BoardTheme: colours of the 3D boards */
} ArcadeOptions;
typedef enum { THEME_WALNUT, THEME_MARBLE, THEME_TOURNAMENT, THEME_MIDNIGHT, THEME_COUNT } BoardTheme;
extern const char *const board_theme_names[THEME_COUNT];
extern ArcadeOptions arcade_options;

/* Save states (savestate.c). A game's state is a list of memory regions,
 * written and read back byte for byte. Regions must hold no pointers, or
 * after_load must repair them: the program may load at another address. */
typedef struct { void *data; uint32_t size; } SaveRegion;
#define SAVE_REGION(variable) {&(variable), (uint32_t)sizeof(variable)}
typedef struct SaveHooks {
    /* Bump for incompatible changes and register the previous layout below. */
    uint16_t version;
    const SaveRegion *regions;
    unsigned count;
    /* Optional, before regions are written (turn pointers into indices). */
    void (*before_save)(void);
    /* Optional, instead of the game's start() before the regions are read:
     * get the game ready to have its state replaced. */
    void (*before_load)(void);
    /* After the regions are read: rebuild caches, fix pointers, music. */
    void (*after_load)(void);
    /* What the slot shows: which game (24 chars) and its progress (40). */
    void (*describe)(char *name, char *detail);
    /* A second list, for state kept in another file (saved after regions). */
    const SaveRegion *extra;
    unsigned extra_count;
    /* Optional trailing regions. Files written before these were added can
     * still load, with the trailing regions zeroed before after_load(). */
    const SaveRegion *appended;
    unsigned appended_count;
    /* Older layouts in a linked list. Read into staging fields and convert
     * them with migrate before the current game's after_load runs. */
    const struct SaveHooks *legacy;
    void (*migrate)(void);
} SaveHooks;

typedef struct {
    const char *name;
    const char *description;
    void (*start)(uint32_t seed, Difficulty difficulty);
    void (*step)(Input input);
    void (*draw)(MenuAction focus);
    bool (*pause_menu_open)(void);
    bool (*run_ended)(void);
    bool (*setup_menu_open)(void);
    const SaveHooks *save;
} Game;

extern const Game coil_game;
extern const Game mote_game;
extern const Game tank_game;
extern const Game board_game;

typedef enum {
    BUTTON_CONFIRM, BUTTON_BACK, BUTTON_START, BUTTON_STICK, BUTTON_DPAD, BUTTON_SQUARE,
    BUTTON_R, BUTTON_TRIANGLE, BUTTON_L, BUTTON_DIRECTION,
    BUTTON_DPAD_LEFT, BUTTON_DPAD_RIGHT, BUTTON_DPAD_UP, BUTTON_DPAD_DOWN,
    BUTTON_DPAD_HORIZONTAL, BUTTON_DPAD_VERTICAL, BUTTON_SELECT
} Button;

typedef struct { Button button; const char *action; } ControlHint;

void draw_init(void);
void present(void);
#ifdef PERF_LOG
void perf_split_mark(unsigned section);
void perf_play_mark(unsigned flag);
const char *coil_perf_phase(void);
const char *mote_perf_phase(void);
const char *tank_perf_phase(void);
#define PERF_SPLIT(section) perf_split_mark(section)
#define PERF_PLAY_STEP() perf_play_mark(1)
#define PERF_PLAY_DRAW() perf_play_mark(2)
#else
#define PERF_SPLIT(section) ((void)0)
#define PERF_PLAY_STEP() ((void)0)
#define PERF_PLAY_DRAW() ((void)0)
#endif
/* The arena games' stress tests (Select switches them): in timing builds
 * and the benchmark. */
#if defined(PERF_HUD) || defined(BENCH)
#define STRESS_TESTS 1
#endif
#ifdef PERF_HUD
extern uint32_t present_us; /* GPU time of the last frame, or of copying it to video memory */
#endif
/* Copy a packed RGB565 image into a CPU frame. */
void blit_cpu_image(int x, int y, int w, int h, const Color *source);
void rect(int x, int y, int w, int h, Color color);
void outline(int x, int y, int width, int height, Color color);
void half_tint_rect(int x, int y, int w, int h, Color color);
void disk(int x, int y, int radius, Color color);
/* Draw a square texture clipped to a circle of the given radius. */
void disk_texture(int x, int y, int radius, const Color *texels, int side);
void light_disk(int x, int y, int radius, Color light);
/* GPU frames. After gpu_begin(), rect(), half_tint_rect(), disk(),
 * light_disk(), label() and the UI helpers built on them are drawn by the GPU
 * straight into the next frame until present(). The frame starts out
 * undefined, so draw a background first. Nothing else may be drawn then. */
void gpu_begin(void);
enum { MAX_BOARD_TRIANGLES = 16000 };
typedef struct { float x, y; } DrawPoint;
/* Packed GU_TRANSFORM_2D triangles. */
typedef struct { uint32_t color; float x, y, z; } DrawVertex;
typedef struct { DrawVertex vertices[3]; } DrawTriangle;
static inline DrawVertex draw_vertex(DrawPoint point, Color color)
{
    unsigned r = color & 31, g = (color >> 5) & 63, b = color >> 11;
    uint32_t rgba = 0xff000000u | (b << 3 | b >> 2) << 16 | (g << 2 | g >> 4) << 8 | (r << 3 | r >> 2);
    return (DrawVertex){rgba, point.x, point.y, 0};
}
static inline DrawVertex draw_vertex_alpha(DrawPoint point, Color color, float alpha)
{
    DrawVertex v = draw_vertex(point, color);
    unsigned a = alpha <= 0 ? 0 : alpha >= 1 ? 255 : (unsigned)(alpha * 255 + .5f);
    v.color = (v.color & 0xffffffu) | (uint32_t)a << 24;
    return v;
}
/* blend: 0 draws solid, BATCH_ALPHA blends by vertex alpha, BATCH_ADD adds light. */
enum { BATCH_SOLID, BATCH_ALPHA, BATCH_ADD };
typedef struct { const DrawTriangle *triangles; unsigned count; unsigned blend; } DrawTriangleBatch;
/* Transient mesh data can be reused as soon as the call returns. */
void gpu_triangles(const DrawTriangleBatch *batches, unsigned count);
/* For callers that keep their own mesh buffers alive through the GPU frame. */
void gpu_triangles_persistent(const DrawTriangleBatch *batches, unsigned count);
typedef struct {
    DrawPoint corners[4];
    uint16_t u, v, width, height;
} DrawTexturedQuad;
void gpu_textured_quads(const void *texture, int width, int height,
                        const DrawTexturedQuad *quads, unsigned count);
/* Load a side x side texture (side a power of two, 8 to 64) into video
 * memory for disk_image(): its colours, transparent outside the inscribed
 * circle. Returns NULL on invalid dimensions or when video memory is full.
 * Video memory is never freed, so load each texture once. */
const void *make_disk_image(const Color *texels, int side);
/* The GPU counterpart of disk_texture(), for images from make_disk_image(). */
void disk_image(int x, int y, int radius, const void *image, int side);
/* For this GPU frame only, smooth disks and disk images drawn magnified, so
 * huge ones keep round edges. Costs GPU time on large sprites: opt in sparingly. */
void gpu_filter_disks(bool on);
/* Load a width x height texture (powers of two, each 8 to 512) into video
 * memory for texture_rect(). Texels must be word aligned. Returns NULL on
 * invalid input or when video memory is full. Load each texture once. */
const void *make_texture(const Color *texels, int width, int height);
/* In a GPU frame, fill [x0, x1) x [y0, y1) with a texture from make_texture(),
 * repeating, with coordinates from (u0, v0) to (u1, v1) in texels. */
void texture_rect(int x0, int y0, int x1, int y1, const void *texture, int width, int height,
                  float u0, float v0, float u1, float v1);
/* Load a width x height 8-bit texture (powers of two, 16 aligned) whose
 * texels index a 256-entry RGBA palette, for scene drawing. Load once. */
const void *make_indexed_texture(const uint8_t *indices, int width, int height);
/* 3D scenes, inside a GPU frame. Between gpu_scene_begin() and
 * gpu_scene_end(), triangles go through the column-major projection and view
 * matrices. There is no depth buffer: they are painted in call order.
 * Texture coordinates run from 0 to 1 across the texture. */
typedef struct { float u, v; uint32_t color; float x, y, z; } SceneVertex;
/* With a palette, texels come from make_indexed_texture(); without one, from make_texture(). */
typedef struct { const void *texels; const void *clut; int width, height; } SceneTexture;
typedef enum { SCENE_OPAQUE, SCENE_BLEND, SCENE_ADD } SceneBlend;
void gpu_scene_begin(const float projection[16], const float view[16]);
/* Copies the vertices: they need not outlive the call. */
void gpu_scene_triangles(SceneTexture texture, SceneBlend blend, const SceneVertex *vertices, unsigned count);
void gpu_scene_end(void);
typedef enum { UI_FONT_UNSET, UI_FONT_NORMAL, UI_FONT_DYSLEXIC } UiFontFace;
extern UiFontFace ui_font_preference;
void label_face(UiFontFace face, int x, int y, int scale, Color color, const char *text);
void label(int x, int y, int scale, Color color, const char *text);
int plain_label_width(int scale, const char *text);
int label_width(int scale, const char *text);
int button_icon(int x, int y, Button button, Color color);
void prompt(int x, int y, Button button, Color color, const char *action);
int button_width(Button button);
int ui_wrap(int x, int y, int width, int lines, Color color, const char *text);
void ui_center_fit(int x, int y, int width, Color color, const char *text);
void ui_label_fit(int x, int y, int width, Color color, const char *text);
void control_guide(int y, const ControlHint *hints, unsigned count);
void gameplay_guide(int y, const ControlHint *hints, unsigned count);
/* In-game control hints fade after the opening seconds on the PSP, where
 * they cover play. The 3DS shows them on its lower screen, so they stay. */
#ifdef __3DS__
#define GUIDE_STAYS 1
#else
#define GUIDE_STAYS 0
#endif
/* The strip under y 240 that holds the control hints on the PSP. The 3DS
 * shows the hints on its lower screen, so nothing is drawn there. */
#ifdef __3DS__
#define HINT_STRIP_SHOWN 0
#else
#define HINT_STRIP_SHOWN 1
#endif
void ui_center(int x, int y, int scale, Color color, const char *text);
void ui_tabs(int y, int tab_width, const char *const *names, unsigned count, unsigned active);
void ui_card(int x, int y, int width, int height, bool focused);
void ui_panel(int x, int y, int width, int height);
void ui_action(int x, int y, int width, int height, const char *text, Button button, bool focused);
/* Overrides "Respawn" on the next run-ended menu; NULL keeps it. */
extern const char *ui_menu_primary;
/* Whether a run-ended menu offers "New match" (only the arenas have one). */
extern bool ui_menu_restart;
/* Whether the next pause menu offers "Save or load" (set by the main loop). */
extern bool ui_menu_save;
void ui_game_menu(const char *game, const char *title, const char *detail, bool paused, bool stats,
                  MenuAction focus);

#endif
