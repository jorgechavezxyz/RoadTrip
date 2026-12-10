/* 3DS stand-in for the small part of the PSP SDK's pspctrl.h that Roadtrip
 * uses: the button bits the games test, and a pad read that maps the 3DS
 * controls onto them (platform_3ds.c). Game code stays the same on both. */
#ifndef ROADTRIP_3DS_PSPCTRL_H
#define ROADTRIP_3DS_PSPCTRL_H

enum {
    PSP_CTRL_SELECT = 0x000001, PSP_CTRL_START = 0x000008,
    PSP_CTRL_UP = 0x000010, PSP_CTRL_RIGHT = 0x000020, PSP_CTRL_DOWN = 0x000040, PSP_CTRL_LEFT = 0x000080,
    PSP_CTRL_LTRIGGER = 0x000100, PSP_CTRL_RTRIGGER = 0x000200,
    PSP_CTRL_TRIANGLE = 0x001000, PSP_CTRL_CIRCLE = 0x002000, PSP_CTRL_CROSS = 0x004000, PSP_CTRL_SQUARE = 0x008000,
};
enum { PSP_CTRL_MODE_DIGITAL = 0, PSP_CTRL_MODE_ANALOG = 1 };

typedef struct {
    unsigned int TimeStamp;
    unsigned int Buttons;
    unsigned char Lx, Ly; /* 0..255, centre 128, down is larger */
    unsigned char Rsrv[6];
} SceCtrlData;

/* A = Cross, B = Circle, X = Triangle, Y = Square, L/ZL and R/ZR the
 * triggers, Circle Pad the analog nub, plus buttons touched on the bottom screen. */
int sceCtrlPeekBufferPositive(SceCtrlData *pad, int count);
static inline int sceCtrlSetSamplingMode(int mode) { (void)mode; return 0; }

#endif
