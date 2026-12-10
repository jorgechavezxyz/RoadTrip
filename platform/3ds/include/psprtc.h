/* 3DS stand-in for the PSP's local clock (psprtc.h). */
#ifndef ROADTRIP_3DS_PSPRTC_H
#define ROADTRIP_3DS_PSPRTC_H

typedef struct {
    unsigned short year, month, day, hour, minute, second;
    unsigned int microsecond;
} ScePspDateTime;

/* The console's local time. Returns 0, or a negative number on failure. */
int sceRtcGetCurrentClockLocalTime(ScePspDateTime *time);

#endif
