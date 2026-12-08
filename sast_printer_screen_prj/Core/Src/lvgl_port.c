#include "lvgl_port.h"
#include "display_scanout.h"
#include "main.h"
#include "panel_memory.h"

typedef uint32_t PackedPixels __attribute__((may_alias));

enum { DRAW_ROWS = 32, MIN_UPLOAD_PIXELS = 1024 };

/* LVGL's software renderer uses CCM. DMA2D only reads the AHB SRAM buffer. */
LV_ATTRIBUTE_MEM_ALIGN __attribute__((section(".bss.lvgl_draw")))
static uint16_t draw_buffer[PANEL_UI_WIDTH * DRAW_ROWS];
LV_ATTRIBUTE_MEM_ALIGN static uint16_t staging_buffer[PANEL_UI_WIDTH * DRAW_ROWS];

volatile LvglRefreshStats g_lvgl_refresh;
static uint32_t refresh_start;
static uint32_t frame_pixels;
static uint32_t frame_flushes;
static uint32_t frame_copy_cycles;
static bool frame_rejected;
static bool repaint_pending;

static void WriteRotatedRect(volatile uint16_t *back, const lv_area_t *area, const uint8_t *pixels,
                             uint32_t stride, int32_t left, int32_t top,
                             int32_t right, int32_t bottom)
{
    const uint32_t height = (uint32_t)(bottom - top + 1);
    const uint32_t last_row = (uint32_t)(bottom - area->y1) * stride;

    /* Group adjacent native pixels into one aligned FMC write when possible. */
    for (int32_t x = left; x <= right; ++x)
    {
        volatile uint16_t *dest = back + PanelMemory_LandscapeOffset(x, bottom);
        uint32_t offset = last_row + (uint32_t)(x - area->x1) * sizeof(uint16_t);
        uint32_t remaining = height;
        if (((uintptr_t)dest & 2u) != 0)
        {
            *dest++ = *(const uint16_t *)(pixels + offset);
            offset -= stride;
            --remaining;
        }

        while (remaining >= 2)
        {
            const uint32_t first = *(const uint16_t *)(pixels + offset);
            const uint32_t second = *(const uint16_t *)(pixels + offset - stride);
            *(volatile PackedPixels *)dest = first | (second << 16);
            dest += 2;
            offset -= 2u * stride;
            remaining -= 2;
        }
        if (remaining != 0)
        {
            *dest = *(const uint16_t *)(pixels + offset);
        }
    }
}


static void WriteStagedRect(const uint8_t *source, uint32_t source_stride, uint32_t rows,
                            uint32_t cols, uint32_t destination_stride)
{
    for (uint32_t row = 0; row < rows; ++row)
    {
        PackedPixels *dest = (PackedPixels *)(staging_buffer + row * destination_stride);
        uint32_t offset = row * sizeof(uint16_t) + (cols - 1u) * source_stride;
        for (uint32_t col = 1; col < cols; col += 2)
        {
            const uint32_t a = *(const uint16_t *)(source + offset);
            const uint32_t b = *(const uint16_t *)(source + offset - source_stride);
            *dest++ = a | (b << 16);
            offset -= 2u * source_stride;
        }
        if ((cols & 1u) != 0)
        {
            *(uint16_t *)dest = *(const uint16_t *)(source + offset);
        }
    }
}

static void Flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
    const int32_t left = area->x1 < 0 ? 0 : area->x1;
    const int32_t top = area->y1 < 0 ? 0 : area->y1;
    const int32_t right = area->x2 >= PANEL_UI_WIDTH ? PANEL_UI_WIDTH - 1 : area->x2;
    const int32_t bottom = area->y2 >= PANEL_UI_HEIGHT ? PANEL_UI_HEIGHT - 1 : area->y2;

    if (!frame_rejected && left <= right && top <= bottom)
    {
        volatile uint16_t *const back = DisplayScanout_WaitBack();
        if (back == NULL)
        {
            frame_rejected = true;
            repaint_pending = true;
        }
        else
        {
            const uint32_t start = DWT->CYCCNT;
            const uint32_t stride = lv_display_get_buf_active(display)->header.stride;
            const uint32_t rows = (uint32_t)(right - left + 1);
            const uint32_t cols = (uint32_t)(bottom - top + 1);
            const uint32_t staging_stride = (cols + 1u) & ~1u;
            const DisplayScanRect rect = {
                (uint16_t)(PANEL_SCAN_WIDTH - 1 - bottom), (uint16_t)left,
                (uint16_t)(PANEL_SCAN_WIDTH - top), (uint16_t)(right + 1),
            };
            DisplayScanout_FinishUpload();
            if (cols * rows >= MIN_UPLOAD_PIXELS &&
                staging_stride * rows <= sizeof(staging_buffer) / sizeof(staging_buffer[0]))
            {
                const uint8_t *source = pixels + (uint32_t)(top - area->y1) * stride +
                                        (uint32_t)(left - area->x1) * sizeof(uint16_t);
                WriteStagedRect(source, stride, rows, cols, staging_stride);
                DisplayScanout_Upload(staging_buffer, staging_stride, rect);
            }
            else
            {
                WriteRotatedRect(back, area, pixels, stride, left, top, right, bottom);
            }
            frame_copy_cycles += DWT->CYCCNT - start;
            frame_pixels += rows * cols;
            ++frame_flushes;
            DisplayScanout_MarkDirty(rect);
        }
    }
    if (!frame_rejected && lv_display_flush_is_last(display))
    {
        const uint32_t start = DWT->CYCCNT;
        DisplayScanout_Submit();
        frame_copy_cycles += DWT->CYCCNT - start;
    }
    lv_display_flush_ready(display);
}

static void RefreshStarted(lv_event_t *event)
{
    (void)event;
    refresh_start = DWT->CYCCNT;
    frame_pixels = 0;
    frame_flushes = 0;
    frame_copy_cycles = 0;
    frame_rejected = false;
}

static void RefreshFinished(lv_event_t *event)
{
    (void)event;
    if (frame_flushes == 0)
    {
        return;
    }

    const uint32_t cycles = DWT->CYCCNT - refresh_start;
    if (g_lvgl_refresh.frames == 0)
    {
        g_lvgl_refresh.first_pixels = frame_pixels;
        g_lvgl_refresh.first_cycles = cycles;
    }
    g_lvgl_refresh.last_pixels = frame_pixels;
    g_lvgl_refresh.last_flushes = frame_flushes;
    g_lvgl_refresh.last_cycles = cycles;
    g_lvgl_refresh.last_copy_cycles = frame_copy_cycles;
    ++g_lvgl_refresh.frames;
}

lv_display_t *LvglDisplay_Init(void)
{
    DisplayScanout_Init();
    lv_display_t *display = lv_display_create(PANEL_UI_WIDTH, PANEL_UI_HEIGHT);
    if (display != NULL)
    {
        lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
        lv_display_set_buffers(display, draw_buffer, NULL, sizeof(draw_buffer),
                               LV_DISPLAY_RENDER_MODE_PARTIAL);
        lv_display_set_flush_cb(display, Flush);
        lv_display_add_event_cb(display, RefreshStarted, LV_EVENT_REFR_START, NULL);
        lv_display_add_event_cb(display, RefreshFinished, LV_EVENT_REFR_READY, NULL);
    }
    return display;
}

void LvglDisplay_Poll(void)
{
    DisplayScanout_Poll();
    if (repaint_pending && DisplayScanout_IsWritable())
    {
        repaint_pending = false;
        lv_obj_invalidate(lv_screen_active());
    }
}
