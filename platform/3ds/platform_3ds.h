#ifndef PLATFORM_3DS_H
#define PLATFORM_3DS_H
/* The 3DS side of Roadtrip: start-up, the two screens, touch, and exit. */
#include "arcade.h"

/* Services, New 3DS speed, the save folder, then the GPU (draw_init). */
void platform_init(void);
/* True once after the HOME menu or sleep (the game should pause). */
bool platform_take_suspend(void);
/* Stops sound and the GPU and returns to the Home Menu or launcher. */
_Noreturn void platform_exit(void);
void audio_exit(void);

/* ---- Drawing targets (draw_3ds.c) ----
 * The top screen shows the game's 480x272 frame scaled to fit (400x227).
 * Between bottom_begin() and bottom_end() the same drawing calls go to the
 * bottom screen instead, at 320x240 and 1:1. */
enum { BOTTOM_W = 320, BOTTOM_H = 240 };
void bottom_begin(void);
void bottom_end(void);
bool drawing_bottom(void);
/* Shift later rectangles, text and images by (dx, dy); (0, 0) turns it off.
 * Lets a game draw a panel laid out for the PSP screen somewhere else. */
void draw_translate(int dx, int dy);
/* blit_cpu_image() drawn at another size, smoothed. */
void blit_cpu_image_scaled(int x, int y, int w, int h, int source_w, int source_h, const Color *source);

/* ---- Bottom screen (bottom_3ds.c) ---- */
/* Which game is running, or NULL for the launcher. Called once a frame. */
void bottom_screen_set_game(const Game *game);
/* The menu's one-line description of a game (launcher.c). */
const char *launcher_blurb(const Game *game);
/* The controls of this frame's screen: shown as touch buttons below. */
void bottom_screen_hints(const ControlHint *hints, unsigned count);
void bottom_screen_compact_hints(const ControlHint *hints, unsigned count);
void bottom_screen_caption(const char *caption);
/* A pause or end menu is up this frame (ui_game_menu); panels drawn after
 * it in the same frame read it, and so does the next frame's input. */
void bottom_screen_menu_shown(void);
bool bottom_screen_menu_open(void);
/* A game may draw its own panel in the area between the header and the
 * buttons: x 0..320, y BOTTOM_PANEL_TOP..bottom_panel_bottom(). It is called
 * inside bottom_begin()/bottom_end(). Set each frame from the game's draw(). */
enum { BOTTOM_PANEL_TOP = 26 };
typedef void (*BottomPanel)(int top, int bottom);
void bottom_screen_panel(BottomPanel panel);
/* Draw the bottom screen (from present()). */
void bottom_screen_draw(void);
/* Buttons touched on the bottom screen, as PSP_CTRL_* bits (held this frame).
 * Also notes a tap on a touch zone, for bottom_touch_tap(). */
unsigned bottom_screen_touch_buttons(void);
/* The real buttons held this frame, so the touch buttons light up with them. */
void bottom_screen_pressed_buttons(unsigned psp_bits);
/* The buttons held by a touch (not the real buttons) this frame. */
unsigned bottom_touch_held_buttons(void);

/* Touch zones: a panel marks areas while it draws (in bottom-screen pixels);
 * in the next frame's step, bottom_touch_tap() gives the id of the one the
 * stylus landed on this frame, or -1. Ids are the panel's own. */
void bottom_touch_zone(int x, int y, int w, int h, int id);
int bottom_touch_tap(void);
/* The current stylus point, after a panel has accepted its initial tap. */
bool bottom_touch_position(int *x, int *y);
/* A touch stick: a drag that starts in this area steers like the Circle
 * Pad, measured from where the stylus landed. Marked while drawing, like a
 * zone. bottom_touch_stick_read() gives the direction, -1..1 each way. */
void bottom_touch_stick(int x, int y, int w, int h);
bool bottom_touch_stick_read(float *x, float *y);

/* Fill an area of the bottom screen with the standard panel look. */
void bottom_box(int x, int y, int w, int h);

#endif
