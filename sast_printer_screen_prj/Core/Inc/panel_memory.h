#ifndef PANEL_MEMORY_H
#define PANEL_MEMORY_H

#include <stdbool.h>
#include <stdint.h>

enum
{
    PANEL_SCAN_WIDTH = 480,
    PANEL_SCAN_HEIGHT = 864,
    PANEL_FRAME_STRIDE = PANEL_SCAN_WIDTH,
    PANEL_FRAME_ROWS = PANEL_SCAN_HEIGHT,
    PANEL_UI_WIDTH = PANEL_SCAN_HEIGHT,
    PANEL_UI_HEIGHT = PANEL_SCAN_WIDTH,
};

#define PANEL_FRAMEBUFFER ((volatile uint16_t *)(uintptr_t)0xD0000000u)

/* Convert a logical landscape position into a pixel in the native scan order. */
static inline volatile uint16_t *PanelMemory_LandscapePixel(uint32_t x, uint32_t y)
{
    const uint32_t native_x = PANEL_SCAN_WIDTH - 1u - y;
    return PANEL_FRAMEBUFFER + x * PANEL_FRAME_STRIDE + native_x;
}

bool PanelMemory_Init(void);

#endif
