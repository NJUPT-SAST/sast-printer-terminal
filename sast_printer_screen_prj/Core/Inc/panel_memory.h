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
    PANEL_LANDSCAPE_WIDTH = PANEL_SCAN_HEIGHT,
    PANEL_LANDSCAPE_HEIGHT = PANEL_SCAN_WIDTH,
    /* Visible viewport confirmed on the physical panel. */
    PANEL_UI_WIDTH = PANEL_LANDSCAPE_WIDTH - 14,
    PANEL_UI_HEIGHT = PANEL_LANDSCAPE_HEIGHT - 2,
};

#define PANEL_FRAMEBUFFER ((volatile uint16_t *)(uintptr_t)0xD0000000u)
#define PANEL_FRAMEBUFFER_BACK ((volatile uint16_t *)(uintptr_t)0xD0100000u)
#define PANEL_FONT_WORKSPACE ((void *)(uintptr_t)0xD0200000u)

/* Convert a logical landscape position into an offset in either scan buffer. */
static inline uint32_t PanelMemory_LandscapeOffset(uint32_t x, uint32_t y)
{
    const uint32_t native_x = PANEL_SCAN_WIDTH - 1u - y;
    return x * PANEL_FRAME_STRIDE + native_x;
}

bool PanelMemory_Init(void);

#endif
