/* 3DS stand-in for the PSP kernel calls Roadtrip uses outside main.c. */
#ifndef ROADTRIP_3DS_PSPKERNEL_H
#define ROADTRIP_3DS_PSPKERNEL_H
#include <stdint.h>

typedef unsigned int SceSize;
typedef int SceUID;

/* Microseconds since start-up, wrapping like the PSP's 32-bit clock. */
uint32_t sceKernelGetSystemTimeLow(void);

#endif
