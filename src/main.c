#include "arcade.h"
#include <math.h>
#include <stddef.h>
#include <pspctrl.h>
#include <pspkernel.h>
#include <psppower.h>

PSP_MODULE_INFO("Pocket Arcade", PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER);

static const Game *const games[] = { &coil_game, &mote_game, &tank_game };
enum { GAME_COUNT = sizeof(games) / sizeof(games[0]) };
static const char *const difficulty_names[DIFFICULTY_COUNT] = {"Easy", "Normal", "Hard"};

static int exit_callback(int arg1, int arg2, void *arg)
{
    (void)arg1;
    (void)arg2;
    (void)arg;
    sceKernelExitGame();
    return 0;
}

static int callback_thread(SceSize args, void *arg)
{
    (void)args;
    (void)arg;
    int callback = sceKernelCreateCallback("Exit", exit_callback, NULL);
    if (callback >= 0)
        sceKernelRegisterExitCallback(callback);
    sceKernelSleepThreadCB();
    return 0;
}

static Input read_input(void)
{
    SceCtrlData pad;
    static Input last_input;
    if (sceCtrlPeekBufferPositive(&pad, 1) != 1) {
        Input input = last_input;
        input.pressed = 0;
        return input;
    }
    Input input = {
        .x = ((int)pad.Lx - 128) / 128.0f,
        .y = ((int)pad.Ly - 128) / 128.0f,
        .held = pad.Buttons,
        .pressed = pad.Buttons & ~last_input.held
    };
    if (input.x * input.x + input.y * input.y < 0.055f)
        input.x = input.y = 0;
    input.analog_x = input.x;
    input.analog_y = input.y;
    if (pad.Buttons & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT | PSP_CTRL_UP | PSP_CTRL_DOWN)) {
        input.x = !!(pad.Buttons & PSP_CTRL_RIGHT) - !!(pad.Buttons & PSP_CTRL_LEFT);
        input.y = !!(pad.Buttons & PSP_CTRL_DOWN) - !!(pad.Buttons & PSP_CTRL_UP);
    }
    last_input = input;
    return input;
}

static unsigned launcher_direction(Input input, bool *stick_held, unsigned *dpad_latched)
{
    const unsigned dpad = PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT;
    unsigned held = input.held & dpad;
    float x = fabsf(input.analog_x), y = fabsf(input.analog_y);
    float deflection = fmaxf(x, y);
    if (deflection < 0.32f) *stick_held = false;
    if (!held) *dpad_latched = 0;
    if (held) {
        if (deflection >= 0.32f) *stick_held = true;
        /* A diagonal D-pad press has no unambiguous picker action: wait until the
         * thumb settles on one direction, and fire each direction once per hold
         * so rolling through a diagonal can't trigger the other picker. */
        if ((held & (held - 1)) != 0 || (held & *dpad_latched)) return 0;
        *dpad_latched = held;
        return held;
    }
    if (*stick_held || deflection < 0.60f || fabsf(x - y) < 0.15f) return 0;
    *stick_held = true;
    return x > y ? (input.analog_x < 0 ? PSP_CTRL_LEFT : PSP_CTRL_RIGHT)
                 : (input.analog_y < 0 ? PSP_CTRL_UP : PSP_CTRL_DOWN);
}

#ifdef PERF_HUD
#include <stdio.h>
/* Debug overlay: average and worst step/draw/copy time in microseconds over
 * each 30-frame window. Build with -DPERF_HUD=ON. */
static void perf_hud(uint32_t step_us, uint32_t draw_us)
{
    enum { WINDOW = 30 };
    static uint32_t sum[3], peak[3], shown_avg[3], shown_peak[3], frames;
    uint32_t sample[3] = {step_us, draw_us, present_copy_us};
    for (int i = 0; i < 3; ++i) {
        sum[i] += sample[i];
        if (sample[i] > peak[i]) peak[i] = sample[i];
    }
    if (++frames == WINDOW) {
        for (int i = 0; i < 3; ++i) {
            shown_avg[i] = sum[i] / WINDOW;
            shown_peak[i] = peak[i];
            sum[i] = peak[i] = 0;
        }
        frames = 0;
    }
    char text[64];
    snprintf(text, sizeof(text), "STEP %u/%u  DRAW %u/%u  COPY %u/%u us",
             (unsigned)shown_avg[0], (unsigned)shown_peak[0], (unsigned)shown_avg[1],
             (unsigned)shown_peak[1], (unsigned)shown_avg[2], (unsigned)shown_peak[2]);
    rect(0, HEIGHT - 12, WIDTH, 12, RGB(0, 0, 0));
    label(4, HEIGHT - 10, 1, RGB(255, 255, 0), text);
}
#endif

static void draw_launcher(int selected, Difficulty difficulty)
{
    rect(0, 0, WIDTH, HEIGHT, UI_BG);
    ui_center(WIDTH / 2, 21, 3, UI_TEXT, "Pocket Arcade");
    for (int i = 0; i < GAME_COUNT; ++i) {
        int y = 65 + i * 36;
        ui_card(127, y, 226, 34, i == selected);
        ui_center(WIDTH / 2, y + 2, 2, UI_TEXT, games[i]->name);
        ui_center(WIDTH / 2, y + 23, 1, UI_MUTED, games[i]->description);
    }
    ui_center(WIDTH / 2, 180, 1, UI_MUTED, "Bot difficulty");
    for (int i = 0; i < DIFFICULTY_COUNT; ++i) {
        int x = 127 + i * 76;
        bool active = i == (int)difficulty;
        ui_card(x, 195, 74, 25, active);
        ui_center(x + 37, 204, 1, active ? UI_TEXT : UI_MUTED, difficulty_names[i]);
    }
    control_guide(242, (const ControlHint[]){
        {BUTTON_DIRECTION, "Up/down game   Left/right difficulty"},
        {BUTTON_CONFIRM, "Play"}, {BUTTON_BACK, "Quit"}
    }, 3);
}

int main(void)
{
    int thread = sceKernelCreateThread("Exit thread", callback_thread, 0x11, 0x1000, 0, NULL);
    if (thread >= 0)
        sceKernelStartThread(thread, 0, NULL);
    /* Run at the PSP's full 333MHz instead of the 222MHz default. */
    scePowerSetClockFrequency(333, 333, 166);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    draw_init();

    const Game *current = NULL;
    int selected = 0;
    Difficulty difficulty[GAME_COUNT];
    for (int i = 0; i < GAME_COUNT; ++i) difficulty[i] = DIFFICULTY_NORMAL;
    bool stick_held = false;
    unsigned dpad_latched = 0;
    for (;;) {
        Input input = read_input();
        bool launched = false;
        bool returned_to_launcher =
            current && (((input.pressed & PSP_CTRL_CIRCLE) && current->pause_menu_open()) ||
                        ((input.pressed & PSP_CTRL_START) && current->run_ended()));
        if (returned_to_launcher) {
            current = NULL;
            stick_held = fabsf(input.analog_x) >= 0.32f || fabsf(input.analog_y) >= 0.32f;
            /* Directions still held from gameplay must not move the pickers. */
            dpad_latched = input.held & (PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT);
        } else if (!current) {
            if (input.pressed & PSP_CTRL_CIRCLE) break;
            unsigned direction = launcher_direction(input, &stick_held, &dpad_latched);
            if (direction & PSP_CTRL_DOWN) selected = (selected + 1) % GAME_COUNT;
            else if (direction & PSP_CTRL_UP) selected = (selected + GAME_COUNT - 1) % GAME_COUNT;
            else if (direction & PSP_CTRL_LEFT)
                difficulty[selected] = (difficulty[selected] + DIFFICULTY_COUNT - 1) % DIFFICULTY_COUNT;
            else if (direction & PSP_CTRL_RIGHT)
                difficulty[selected] = (difficulty[selected] + 1) % DIFFICULTY_COUNT;
            if (input.pressed & PSP_CTRL_CROSS) {
                current = games[selected];
                current->start(sceKernelGetSystemTimeLow(), difficulty[selected]);
                launched = true;
            }
        }
#ifdef PERF_HUD
        uint32_t t0 = sceKernelGetSystemTimeLow();
#endif
        if (current && !launched) current->step(input);
#ifdef PERF_HUD
        uint32_t t1 = sceKernelGetSystemTimeLow();
#endif
        if (current) current->draw();
        else draw_launcher(selected, difficulty[selected]);
#ifdef PERF_HUD
        uint32_t t2 = sceKernelGetSystemTimeLow();
        perf_hud(t1 - t0, t2 - t1);
#endif
        present();
    }
    sceKernelExitGame();
    return 0;
}
