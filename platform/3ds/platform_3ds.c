/* Start-up, controls, clock and battery on the 3DS. */
#include "platform_3ds.h"
#include "audio.h"
#include <3ds.h>
#include <citro3d.h>
#include <pspctrl.h>
#include <pspkernel.h>
#include <psppower.h>
#include <psprtc.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* Saves sit here whether the game was started as a .3dsx or a .cia. */
#ifdef BENCH
#define SAVE_FOLDER "sdmc:/3ds/Roadtrip-bench" /* the benchmark's trophies and scores stay out of the game's */
#else
#define SAVE_FOLDER "sdmc:/3ds/Roadtrip"
#endif

static bool ptmu_ready;
static aptHookCookie apt_cookie;
static volatile bool suspended;

/* The HOME menu or a shut lid: the game pauses itself when it comes back. */
static void on_apt(APT_HookType hook, void *param)
{
    (void)param;
    if (hook == APTHOOK_ONSUSPEND || hook == APTHOOK_ONSLEEP) suspended = true;
}

bool platform_take_suspend(void)
{
    bool was = suspended;
    suspended = false;
    return was;
}

void platform_init(void)
{
    /* New 3DS: 804 MHz and the extra cache. Does nothing on an Old 3DS. */
    osSetSpeedupEnable(true);
    gfxInitDefault();
    gfxSet3D(false);
#ifdef WIDE_TOP
    /* Hold both shoulders while launching for a standard-width session. */
    hidScanInput();
    const u32 shoulder_keys = KEY_L | KEY_R;
    if ((hidKeysHeld() & shoulder_keys) != shoulder_keys && R_SUCCEEDED(cfguInit())) {
        u8 model;
        if (R_SUCCEEDED(CFGU_GetSystemModel(&model)) && model <= CFG_MODEL_N2DSXL && model != CFG_MODEL_2DS)
            gfxSetWide(true);
        cfguExit();
    }
#endif
    ptmu_ready = R_SUCCEEDED(ptmuInit());
    mkdir("sdmc:/3ds", 0777);
    mkdir(SAVE_FOLDER, 0777);
    chdir(SAVE_FOLDER "/");
    /* sleep with the lid shut, like other games */
    aptSetSleepAllowed(true);
    aptHook(&apt_cookie, on_apt, NULL);
}

_Noreturn void platform_exit(void)
{
    audio_exit();
    C3D_Fini();
    if (ptmu_ready) ptmuExit();
    gfxExit();
    exit(0);
}

uint32_t sceKernelGetSystemTimeLow(void)
{
    /* the system tick runs at SYSCLOCK_ARM11 (268 MHz) */
    return (uint32_t)(svcGetSystemTick() / (SYSCLOCK_ARM11 / 1000000));
}

int sceCtrlPeekBufferPositive(SceCtrlData *pad, int count)
{
    (void)count;
    hidScanInput();
    u32 keys = hidKeysHeld();
    unsigned buttons = 0;
    static const struct { u32 key; unsigned psp; } map[] = {
        {KEY_A, PSP_CTRL_CROSS}, {KEY_B, PSP_CTRL_CIRCLE}, {KEY_X, PSP_CTRL_TRIANGLE}, {KEY_Y, PSP_CTRL_SQUARE},
        {KEY_L, PSP_CTRL_LTRIGGER}, {KEY_ZL, PSP_CTRL_LTRIGGER}, {KEY_R, PSP_CTRL_RTRIGGER}, {KEY_ZR, PSP_CTRL_RTRIGGER},
        {KEY_START, PSP_CTRL_START}, {KEY_SELECT, PSP_CTRL_SELECT},
        {KEY_DUP, PSP_CTRL_UP}, {KEY_DDOWN, PSP_CTRL_DOWN}, {KEY_DLEFT, PSP_CTRL_LEFT}, {KEY_DRIGHT, PSP_CTRL_RIGHT},
        /* the C-stick (New 3DS, New 2DS XL) works as the D-pad: Diep aims with it */
        {KEY_CSTICK_UP, PSP_CTRL_UP}, {KEY_CSTICK_DOWN, PSP_CTRL_DOWN},
        {KEY_CSTICK_LEFT, PSP_CTRL_LEFT}, {KEY_CSTICK_RIGHT, PSP_CTRL_RIGHT},
    };
    for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); ++i)
        if (keys & map[i].key) buttons |= map[i].psp;
    bottom_screen_pressed_buttons(buttons);
    buttons |= bottom_screen_touch_buttons();
    circlePosition stick;
    hidCircleRead(&stick);
    /* The Circle Pad reaches about 155 each way; the PSP nub reads 0..255 with down larger. */
    int x = stick.dx * 128 / 150, y = -stick.dy * 128 / 150;
    /* a drag on the lower screen's touch stick stands in for an idle Circle Pad */
    float touch_x, touch_y;
    if (x * x + y * y < 30 * 30 && bottom_touch_stick_read(&touch_x, &touch_y)) {
        x = (int)(touch_x * 127);
        y = (int)(touch_y * 127);
    }
    if (x < -128) x = -128;
    if (x > 127) x = 127;
    if (y < -128) y = -128;
    if (y > 127) y = 127;
    pad->TimeStamp = sceKernelGetSystemTimeLow();
    pad->Buttons = buttons;
    pad->Lx = (unsigned char)(x + 128);
    pad->Ly = (unsigned char)(y + 128);
    return 1;
}

int sceRtcGetCurrentClockLocalTime(ScePspDateTime *out)
{
    time_t now = time(NULL); /* the 3DS keeps local time */
    struct tm *t = gmtime(&now);
    if (!t) return -1;
    out->year = (unsigned short)(t->tm_year + 1900);
    out->month = (unsigned short)(t->tm_mon + 1);
    out->day = (unsigned short)t->tm_mday;
    out->hour = (unsigned short)t->tm_hour;
    out->minute = (unsigned short)t->tm_min;
    out->second = (unsigned short)t->tm_sec;
    out->microsecond = 0;
    return 0;
}

int scePowerGetBatteryLifePercent(void)
{
    u8 level = 0;
    if (!ptmu_ready || R_FAILED(PTMU_GetBatteryLevel(&level))) return -1;
    static const int percent[] = {0, 5, 25, 50, 75, 100};
    return percent[level > 5 ? 5 : level];
}
