#include "arcade.h"
#include <stddef.h>
#include <pspctrl.h>
#include <pspkernel.h>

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
    static unsigned previous;
    SceCtrlData pad = {0};
    sceCtrlPeekBufferPositive(&pad, 1);
    Input input = {
        .x = ((int)pad.Lx - 128) / 128.0f,
        .y = ((int)pad.Ly - 128) / 128.0f,
        .held = pad.Buttons,
        .pressed = pad.Buttons & ~previous
    };
    previous = pad.Buttons;
    if (input.x * input.x + input.y * input.y < 0.055f)
        input.x = input.y = 0;
    input.analog_x = input.x;
    input.analog_y = input.y;
    if (pad.Buttons & (PSP_CTRL_LEFT | PSP_CTRL_RIGHT | PSP_CTRL_UP | PSP_CTRL_DOWN)) {
        input.x = !!(pad.Buttons & PSP_CTRL_RIGHT) - !!(pad.Buttons & PSP_CTRL_LEFT);
        input.y = !!(pad.Buttons & PSP_CTRL_DOWN) - !!(pad.Buttons & PSP_CTRL_UP);
    }
    return input;
}

static void draw_launcher(int selected, Difficulty difficulty)
{
    rect(0, 0, WIDTH, HEIGHT, UI_BG);
    ui_center(WIDTH / 2, 21, 3, UI_TEXT, "Pocket Arcade");
    for (int i = 0; i < GAME_COUNT; ++i) {
        int y = 65 + i * 36;
        ui_card(127, y, 226, 32, i == selected);
        ui_center(WIDTH / 2, y + 4, 2, UI_TEXT, games[i]->name);
        ui_center(WIDTH / 2, y + 20, 1, UI_MUTED, games[i]->description);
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
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    draw_init();

    const Game *current = NULL;
    int selected = 0;
    Difficulty difficulty[GAME_COUNT];
    for (int i = 0; i < GAME_COUNT; ++i) difficulty[i] = DIFFICULTY_NORMAL;
    bool stick_held = false;
    for (;;) {
        Input input = read_input();
        bool stick_active = input.analog_x < -0.45f || input.analog_x > 0.45f ||
                            input.analog_y < -0.45f || input.analog_y > 0.45f;
        if (current && (((input.pressed & PSP_CTRL_CIRCLE) && current->pause_menu_open()) ||
                        ((input.pressed & PSP_CTRL_START) && current->run_ended()))) {
            current = NULL;
            input.pressed = 0;
            stick_held = stick_active;
        }
        if (!current) {
            if (input.pressed & PSP_CTRL_CIRCLE) break;
            unsigned direction = input.pressed & (PSP_CTRL_UP | PSP_CTRL_DOWN |
                                                 PSP_CTRL_LEFT | PSP_CTRL_RIGHT);
            if (!direction && stick_active && !stick_held) {
                float x = input.analog_x, y = input.analog_y;
                direction = x * x > y * y ? (x < 0 ? PSP_CTRL_LEFT : PSP_CTRL_RIGHT)
                                          : (y < 0 ? PSP_CTRL_UP : PSP_CTRL_DOWN);
            }
            if (direction & PSP_CTRL_DOWN) selected = (selected + 1) % GAME_COUNT;
            else if (direction & PSP_CTRL_UP) selected = (selected + GAME_COUNT - 1) % GAME_COUNT;
            else if (direction & PSP_CTRL_LEFT)
                difficulty[selected] = (difficulty[selected] + DIFFICULTY_COUNT - 1) % DIFFICULTY_COUNT;
            else if (direction & PSP_CTRL_RIGHT)
                difficulty[selected] = (difficulty[selected] + 1) % DIFFICULTY_COUNT;
            if (input.pressed & PSP_CTRL_CROSS) {
                current = games[selected];
                current->start(sceKernelGetSystemTimeLow(), difficulty[selected]);
                input.pressed = 0;
            }
        }
        stick_held = stick_active;
        if (current) {
            current->step(input);
            current->draw();
        } else {
            draw_launcher(selected, difficulty[selected]);
        }
        present();
    }
    sceKernelExitGame();
    return 0;
}
