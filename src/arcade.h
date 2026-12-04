#ifndef ARCADE_H
#define ARCADE_H

#include <stdint.h>
#include <stdbool.h>

enum { WIDTH = 480, HEIGHT = 272, STRIDE = 512 };
typedef uint16_t Color;
#define RGB(r,g,b) ((Color)(((r) >> 3) | (((g) >> 2) << 5) | (((b) >> 3) << 11)))
#define UI_BG RGB(72, 73, 75)
#define UI_CARD RGB(43, 44, 46)
#define UI_FOCUS RGB(62, 63, 66)
#define UI_BORDER RGB(156, 158, 162)
#define UI_TEXT RGB(248, 248, 249)
#define UI_MUTED RGB(200, 201, 205)

typedef struct {
    float x, y;
    float analog_x, analog_y;
    unsigned held, pressed;
} Input;

typedef enum { DIFFICULTY_EASY, DIFFICULTY_NORMAL, DIFFICULTY_HARD, DIFFICULTY_COUNT } Difficulty;

typedef struct {
    const char *name;
    const char *description;
    void (*start)(uint32_t seed, Difficulty difficulty);
    void (*step)(Input input);
    void (*draw)(void);
    bool (*pause_menu_open)(void);
    bool (*run_ended)(void);
} Game;

extern const Game coil_game;
extern const Game mote_game;
extern const Game tank_game;

typedef enum {
    BUTTON_CONFIRM, BUTTON_BACK, BUTTON_START, BUTTON_STICK, BUTTON_DPAD, BUTTON_SQUARE,
    BUTTON_R, BUTTON_TRIANGLE, BUTTON_L, BUTTON_DIRECTION
} Button;

typedef struct { Button button; const char *action; } ControlHint;

void draw_init(void);
void present(void);
#ifdef PERF_HUD
extern uint32_t present_copy_us; /* time spent copying the last frame to VRAM */
#endif
void rect(int x, int y, int w, int h, Color color);
/* Copy pixels [x0, x1) of an already drawn row onto another row. */
void copy_row(int from_y, int to_y, int x0, int x1);
void half_tint_rect(int x, int y, int w, int h, Color color);
void disk(int x, int y, int radius, Color color);
/* Draw a square texture clipped to a circle of the given radius. */
void disk_texture(int x, int y, int radius, const Color *texels, int side);
void tile_span(int x0, int x1, int y, const Color *texture_row, int width,
               int texture_x, unsigned step);
void light_disk(int x, int y, int radius, Color light);
void label(int x, int y, int scale, Color color, const char *text);
int label_width(int scale, const char *text);
int button_icon(int x, int y, Button button, Color color);
void prompt(int x, int y, Button button, Color color, const char *action);
void control_guide(int y, const ControlHint *hints, unsigned count);
void ui_center(int x, int y, int scale, Color color, const char *text);
void ui_card(int x, int y, int width, int height, bool focused);
void ui_game_menu(const char *game, const char *title, bool paused, bool stats);

#endif
