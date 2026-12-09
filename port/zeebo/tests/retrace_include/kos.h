#pragma once
/* Test-only video declarations; scheduling and IRQ services use re4_kos.c. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "re4_kos.h"
#define DM_320x240 1
#define DM_640x480 2
#define PM_RGB565 0
extern "C" void vid_set_mode(int,int);
extern "C" uint32_t vid_border_color(uint8_t,uint8_t,uint8_t);
