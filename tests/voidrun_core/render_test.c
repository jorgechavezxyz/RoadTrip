/* Voidrun's camera and drawing, run on a computer with the drawing calls
 * stubbed out: it checks where the runner lands on screen, how fast the
 * camera turns after a Surface Shift, and how many vertices a frame sends
 * to the GPU. It does not check what the frame looks like. */
#include "../../src/runner.c"
#include <stdio.h>

const char *ui_menu_primary;
static unsigned verts, rects;
void audio_play(SoundEffect e) { (void)e; }
void audio_music(MusicTrack m) { (void)m; }
void celebrate_start(const char *a, const char *b, unsigned d) { (void)a; (void)b; (void)d; }
void celebrate_lose(const char *a, const char *b, unsigned d) { (void)a; (void)b; (void)d; }
void achievement_unlock(Achievement id) { (void)id; }
void achievement_icon(int x, int y, bool u) { (void)x; (void)y; (void)u; }
unsigned menu_dpad_press(Input input) { return input.pressed & 0xf0; }
void half_tint_rect(int x, int y, int w, int h, Color c) { (void)x; (void)y; (void)w; (void)h; (void)c; ++rects; }
void rect(int x, int y, int w, int h, Color c) { (void)x; (void)y; (void)w; (void)h; (void)c; ++rects; }
void outline(int x, int y, int w, int h, Color c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
void disk(int x, int y, int r, Color c) { (void)x; (void)y; (void)r; (void)c; }
void gpu_begin(void) {}
const void *make_texture(const Color *t, int w, int h) { (void)w; (void)h; return t; }
void gpu_scene_begin(const float p[16], const float v[16]) { (void)p; (void)v; }
void gpu_scene_triangles(SceneTexture t, SceneBlend b, const SceneVertex *v, unsigned n) { (void)t; (void)b; (void)v; verts += n; }
void gpu_scene_end(void) {}
void label(int x, int y, int s, Color c, const char *t) { (void)x; (void)y; (void)s; (void)c; (void)t; }
int label_width(int s, const char *t) { (void)s; (void)t; return 8; }
void control_guide(int y, const ControlHint *h, unsigned n) { (void)y; (void)h; (void)n; }
void gameplay_guide(int y, const ControlHint *h, unsigned n) { (void)y; (void)h; (void)n; }
void ui_center(int x, int y, int s, Color c, const char *t) { (void)x; (void)y; (void)s; (void)c; (void)t; }
void ui_card(int x, int y, int w, int h, bool f) { (void)x; (void)y; (void)w; (void)h; (void)f; }
void ui_panel(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void ui_game_menu(const char *g, const char *t, const char *d, bool p, bool s, MenuAction f) { (void)g; (void)t; (void)d; (void)p; (void)s; (void)f; }

static int failures;
#define CHECK(c, ...) do { if (!(c)) { ++failures; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void check_profile_recovery(void)
{
    save_data.shards = 321;
    save_data.crew |= 1u << 1;
    choose_runner(1);
    CHECK(pl.character == 1, "preview should show the selected runner");
    if (rename(save_path, "voidrun.bak") != 0) {
        CHECK(false, "could not simulate an interrupted replacement");
        return;
    }
    FILE *bad = fopen(save_path, "wb");
    if (!bad) {
        CHECK(false, "could not create a truncated primary profile");
        return;
    }
    fputc(0, bad);
    fclose(bad);
    load();
    CHECK(save_data.shards == 321 && save_data.character == 1,
          "backup did not restore shards and runner selection");
}

int main(void)
{
    start(7, DIFFICULTY_NORMAL);
    save_data.reserve = 0;
    endless = true;
    begin_run();
    unsigned worst = 0, frames = 0;
    float ymin = 1, ymax = 0, xmin = 1, xmax = 0;
    int shift_frame = -1, settle_frames = -1, worst_settle = 0;
    for (int f = 0; f < 60 * 120 && screen == SCREEN_PLAY && !failed; ++f) {
        /* a bot that steers round holes is beyond this test: hold right
         * now and then to force Surface Shifts, jump every second */
        Input in = {0};
        if ((f / 90) % 3 == 1) in.held |= PSP_CTRL_RIGHT;
        if (f % 60 == 0) in.pressed |= PSP_CTRL_CROSS;
        if (f % 60 < 10) in.held |= PSP_CTRL_CROSS;
        step(in);
        if (pl.out) { vr_player_recover(&pl); cam_snap = true; continue; }
        verts = 0;
        draw(MENU_PRIMARY);
        if (verts > worst) worst = verts;
        ++frames;
        if (pl.events & EV_SHIFT) { shift_frame = f; settle_frames = -1; }
        float want = atan2f(pl.gx, -pl.gy), d = want - cam_roll;
        while (d > pi) d -= 2 * pi;
        while (d < -pi) d += 2 * pi;
        if (shift_frame >= 0 && settle_frames < 0 && fabsf(d) < 0.05f) {
            settle_frames = f - shift_frame;
            if (settle_frames > worst_settle) worst_settle = settle_frames;
        }
        if (pl.grounded && f - shift_frame > 30) {
            float sx, sy;
            float fx = pl.x + pl.gx * VR_RADIUS, fy = pl.y + pl.gy * VR_RADIUS;
            if (project(world(fx, fy, pl.z), &sx, &sy, NULL)) {
                sx /= WIDTH; sy /= HEIGHT;
                if (sy < ymin) ymin = sy; if (sy > ymax) ymax = sy;
                if (sx < xmin) xmin = sx; if (sx > xmax) xmax = sx;
            }
        }
    }
    /* sprite height: one unit tall, measured at rest */
    float hx, hy, fx2, fy2;
    float fx = pl.x + pl.gx * VR_RADIUS, fy = pl.y + pl.gy * VR_RADIUS;
    project(world(fx, fy, pl.z), &fx2, &fy2, NULL);
    project(world(fx - pl.gx, fy - pl.gy, pl.z), &hx, &hy, NULL);
    printf("frames drawn %u, shifts %u\n", frames, pl.shifts);
    printf("feet on screen (grounded): x %.2f-%.2f of width, y %.2f-%.2f of height\n", xmin, xmax, ymin, ymax);
    printf("one unit at the runner is %.0f px tall; the sprite is 32 px\n", sqrtf((hx - fx2) * (hx - fx2) + (hy - fy2) * (hy - fy2)));
    printf("camera roll settles within %d frames (%.2f s) of a shift\n", worst_settle, worst_settle / 60.0f);
    printf("most scene vertices in a frame: %u (GPU pool 12288, shared with 2D)\n", worst);
    CHECK(pl.shifts >= 2, "too few shifts to judge the camera");
    CHECK(ymin > 0.72f && ymax < 0.88f, "feet should sit 75-85%% down");
    CHECK(xmin > 0.4f && xmax < 0.6f, "feet should be near the middle");
    CHECK(worst_settle > 0 && worst_settle <= 20, "camera roll too slow");
    CHECK(worst < 9000, "vertex budget");
    check_profile_recovery();
    printf(failures ? "FAILED\n" : "ok\n");
    return failures != 0;
}
