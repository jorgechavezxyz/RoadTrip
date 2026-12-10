/* 3DS stand-in for the PSP battery query (psppower.h). */
#ifndef ROADTRIP_3DS_PSPPOWER_H
#define ROADTRIP_3DS_PSPPOWER_H

/* Battery charge, 0-100 in steps the 3DS reports (it has five levels), or -1. */
int scePowerGetBatteryLifePercent(void);

#endif
