#ifndef LVGL_PORT_H
#define LVGL_PORT_H

#include "lvgl.h"

typedef struct
{
    uint32_t frames;
    uint32_t first_pixels;
    uint32_t first_cycles;
    uint32_t last_pixels;
    uint32_t last_flushes;
    uint32_t last_cycles;
    uint32_t last_copy_cycles;
} LvglRefreshStats;

extern volatile LvglRefreshStats g_lvgl_refresh;

lv_display_t *LvglDisplay_Init(void);
void LvglDisplay_Poll(void);

#endif
