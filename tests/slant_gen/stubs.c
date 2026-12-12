/* Host stand-ins for the PSP side, enough to build src/slant.c's track
 * generator into a plain program. Nothing here draws or plays anything. */
#include "arcade.h"
#include "audio.h"
const char *ui_menu_primary;
void audio_play(SoundEffect e) { (void)e; }
void audio_music(MusicTrack m) { (void)m; }
void celebrate_start(const char *a, const char *b, unsigned d) { (void)a; (void)b; (void)d; }
void celebrate_lose(const char *a, const char *b, unsigned d) { (void)a; (void)b; (void)d; }
void half_tint_rect(int x, int y, int w, int h, Color c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
void rect(int x, int y, int w, int h, Color c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
void gpu_begin(void) {}
const void *make_texture(const Color *t, int w, int h) { (void)w; (void)h; return t; }
void gpu_scene_begin(const float p[16], const float v[16]) { (void)p; (void)v; }
void gpu_scene_triangles(SceneTexture t, SceneBlend b, const SceneVertex *v, unsigned n) { (void)t; (void)b; (void)v; (void)n; }
void gpu_scene_end(void) {}
void label(int x, int y, int s, Color c, const char *t) { (void)x; (void)y; (void)s; (void)c; (void)t; }
int label_width(int s, const char *t) { (void)s; (void)t; return 8; }
void control_guide(int y, const ControlHint *h, unsigned n) { (void)y; (void)h; (void)n; }
void gameplay_guide(int y, const ControlHint *h, unsigned n) { (void)y; (void)h; (void)n; }
void ui_center(int x, int y, int s, Color c, const char *t) { (void)x; (void)y; (void)s; (void)c; (void)t; }
void ui_card(int x, int y, int w, int h, bool f) { (void)x; (void)y; (void)w; (void)h; (void)f; }
void ui_game_menu(const char *g, const char *t, const char *d, bool p, bool s, MenuAction f) { (void)g; (void)t; (void)d; (void)p; (void)s; (void)f; }

void label_face(UiFontFace f, int x, int y, int s, Color c, const char *t) { (void)f; label(x, y, s, c, t); }

int plain_label_width(int s, const char *t) { return label_width(s, t); }
