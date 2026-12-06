#ifndef ARCADE_H
#define ARCADE_H

#include <stdint.h>
#include <stdbool.h>

enum { WIDTH = 480, HEIGHT = 272, STRIDE = 512 };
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

typedef struct {
    float x, y;
    float analog_x, analog_y;
    unsigned held, pressed;
} Input;

unsigned menu_dpad_press(Input input);

typedef enum { DIFFICULTY_EASY, DIFFICULTY_NORMAL, DIFFICULTY_HARD, DIFFICULTY_COUNT } Difficulty;
typedef enum { MENU_PRIMARY, MENU_STATS, MENU_PICKER, MENU_ACTION_COUNT } MenuAction;

typedef struct {
    const char *name;
    const char *description;
    void (*start)(uint32_t seed, Difficulty difficulty);
    void (*step)(Input input);
    void (*draw)(MenuAction focus);
    bool (*pause_menu_open)(void);
    bool (*run_ended)(void);
    bool (*setup_menu_open)(void);
} Game;

extern const Game coil_game;
extern const Game mote_game;
extern const Game tank_game;
extern const Game board_game;

typedef enum {
    BUTTON_CONFIRM, BUTTON_BACK, BUTTON_START, BUTTON_STICK, BUTTON_DPAD, BUTTON_SQUARE,
    BUTTON_R, BUTTON_TRIANGLE, BUTTON_L, BUTTON_DIRECTION,
    BUTTON_DPAD_LEFT, BUTTON_DPAD_RIGHT, BUTTON_DPAD_UP, BUTTON_DPAD_DOWN,
    BUTTON_DPAD_HORIZONTAL, BUTTON_DPAD_VERTICAL
} Button;

typedef struct { Button button; const char *action; } ControlHint;

void draw_init(void);
void present(void);
#ifdef PERF_LOG
void perf_split_mark(unsigned section);
void perf_play_mark(unsigned flag);
const char *coil_perf_phase(void);
#define PERF_SPLIT(section) perf_split_mark(section)
#define PERF_PLAY_STEP() perf_play_mark(1)
#define PERF_PLAY_DRAW() perf_play_mark(2)
#else
#define PERF_SPLIT(section) ((void)0)
#define PERF_PLAY_STEP() ((void)0)
#define PERF_PLAY_DRAW() ((void)0)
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
enum { MAX_BOARD_TRIANGLES = 11500 };
typedef struct { float x, y; } DrawPoint;
/* Packed GU_TRANSFORM_2D triangles. Keep their data alive until the GPU frame completes. */
typedef struct { uint32_t color; float x, y, z; } DrawVertex;
typedef struct { DrawVertex vertices[3]; } DrawTriangle;
static inline DrawVertex draw_vertex(DrawPoint point, Color color)
{
    unsigned r = color & 31, g = (color >> 5) & 63, b = color >> 11;
    uint32_t rgba = 0xff000000u | (b << 3 | b >> 2) << 16 | (g << 2 | g >> 4) << 8 | (r << 3 | r >> 2);
    return (DrawVertex){rgba, point.x, point.y, 0};
}
typedef struct { const DrawTriangle *triangles; unsigned count; } DrawTriangleBatch;
void gpu_triangles(const DrawTriangleBatch *batches, unsigned count);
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
/* Load a width x height texture (powers of two, each 8 to 512) into video
 * memory for texture_rect(). Texels must be word aligned. Returns NULL on
 * invalid input or when video memory is full. Load each texture once. */
const void *make_texture(const Color *texels, int width, int height);
/* In a GPU frame, fill [x0, x1) x [y0, y1) with a texture from make_texture(),
 * repeating, with coordinates from (u0, v0) to (u1, v1) in texels. */
void texture_rect(int x0, int y0, int x1, int y1, const void *texture, int width, int height,
                  float u0, float v0, float u1, float v1);
void label(int x, int y, int scale, Color color, const char *text);
int label_width(int scale, const char *text);
int button_icon(int x, int y, Button button, Color color);
void prompt(int x, int y, Button button, Color color, const char *action);
void control_guide(int y, const ControlHint *hints, unsigned count);
void gameplay_guide(int y, const ControlHint *hints, unsigned count);
void ui_center(int x, int y, int scale, Color color, const char *text);
void ui_card(int x, int y, int width, int height, bool focused);
void ui_panel(int x, int y, int width, int height);
void ui_action(int x, int y, int width, int height, const char *text, Button button, bool focused);
void ui_game_menu(const char *game, const char *title, bool paused, bool stats, MenuAction focus);

#endif
