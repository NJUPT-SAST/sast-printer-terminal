#ifndef DISPLAY_SCANOUT_H
#define DISPLAY_SCANOUT_H

#include <stdbool.h>
#include <stdint.h>

/* Half-open bounds in the native scan order. */
typedef struct
{
    uint16_t left;
    uint16_t top;
    uint16_t right;
    uint16_t bottom;
} DisplayScanRect;

typedef struct
{
    uint32_t submitted;
    uint32_t presented;
    uint32_t dma_rects;
    uint32_t dma_pixels;
    uint32_t upload_rects;
    uint32_t upload_pixels;
    uint32_t cpu_rects;
    uint32_t dma_faults;
    uint32_t wait_timeouts;
    uint32_t last_blank_cycles;
    uint32_t max_blank_cycles;
    uint32_t last_sync_cycles;
    uint32_t max_sync_cycles;
} DisplayPresentStats;

extern volatile DisplayPresentStats g_display_present;

void DisplayScanout_Init(void);
void DisplayScanout_Poll(void);
bool DisplayScanout_IsWritable(void);
volatile uint16_t *DisplayScanout_WaitBack(void);
/* Finish a staged upload before changing its source pixels. */
void DisplayScanout_FinishUpload(void);
void DisplayScanout_Upload(const uint16_t *pixels, uint32_t stride, DisplayScanRect rect);
void DisplayScanout_MarkDirty(DisplayScanRect rect);
void DisplayScanout_Submit(void);

#endif
