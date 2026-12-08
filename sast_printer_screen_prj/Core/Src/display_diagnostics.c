#include "display_diagnostics.h"
#include "display_scanout.h"
#include "lvgl_port.h"
#include "ltdc.h"
#include "panel.h"
#include "panel_memory.h"
#include "printer_fonts.h"
#include "printer_ui.h"
#include "touch_board.h"
#include "touch_calibration.h"
#include "touch_calibration_store.h"
#include "usart.h"
#include "w25q32.h"
#include <stdio.h>
#include <stdlib.h>

#ifndef PRINTER_SCREEN_DIAGNOSTIC
#define PRINTER_SCREEN_DIAGNOSTIC 0
#endif

enum
{
    TARGET_INSET = 24,
    TARGET_COUNT = TOUCH_CALIBRATION_POINT_COUNT,
    TOUCH_PERIOD_MS = 20,
    LOG_PERIOD_MS = 5000,
    BAR_WIDTH = 216,
    BAR_GAP = 12,
    BAR_START = (PANEL_UI_WIDTH - 3 * BAR_WIDTH - 2 * BAR_GAP) / 2,
    BACKGROUND = 0x152330,
    FOREGROUND = 0xffffff,
    ACCENT = 0x48d6ed,
    TARGET_COLOR = 0xffff00,
};

/* Keep the saved points in native landscape coordinates as the viewport moves. */
static const ScreenPoint targets[TARGET_COUNT] = {
    {TARGET_INSET, TARGET_INSET},
    {PANEL_LANDSCAPE_WIDTH - 1 - TARGET_INSET, TARGET_INSET},
    {TARGET_INSET, PANEL_LANDSCAPE_HEIGHT - 1 - TARGET_INSET},
    {PANEL_LANDSCAPE_WIDTH - 1 - TARGET_INSET, PANEL_LANDSCAPE_HEIGHT - 1 - TARGET_INSET},
    {PANEL_LANDSCAPE_WIDTH / 2, PANEL_LANDSCAPE_HEIGHT / 2},
};

typedef enum
{
    DISPLAY_BOOT_SDRAM = 1,
    DISPLAY_BOOT_SDRAM_FAILED,
    DISPLAY_BOOT_PANEL,
    DISPLAY_BOOT_LTDC,
    DISPLAY_BOOT_READY,
    DISPLAY_BOOT_LVGL_FAILED,
} DisplayBootState;

/* These are also readable over SWD. */
volatile DisplayBootState g_display_boot_state;
volatile uint32_t g_display_ltdc_errors;
volatile uint32_t g_lvgl_click_count;
volatile struct
{
    Xpt2046State state;
    Xpt2046Point raw;
    ScreenPoint pixel;
    uint8_t calibration_step;
    bool calibrated;
} g_touch_debug;

static const Xpt2046Bus *touch_bus;
static Xpt2046Point calibration_points[TARGET_COUNT];
static TouchCalibration calibration;
static size_t target_index;
static unsigned int pressed_polls;
static bool calibrated;
static bool touch_pressed;
static ScreenPoint pointer;
static uint32_t last_touch_poll;
static uint32_t last_log_tick;
static uint32_t reported_frames;
static lv_indev_t *touch_input;
static lv_obj_t *calibration_cross;
static lv_obj_t *status_label;
static lv_obj_t *touch_dot;
static lv_obj_t *counter_button;
static lv_obj_t *counter_label;

static int32_t ClampCoordinate(int32_t value, int32_t limit)
{
    if (value < 0)
    {
        return 0;
    }
    return value < limit ? value : limit - 1;
}

static lv_obj_t *CreateRectangle(lv_obj_t *parent, int32_t x, int32_t y,
                                 int32_t width, int32_t height, uint32_t color)
{
    lv_obj_t *rectangle = lv_obj_create(parent);
    lv_obj_remove_style_all(rectangle);
    lv_obj_remove_flag(rectangle, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(rectangle, x, y);
    lv_obj_set_size(rectangle, width, height);
    lv_obj_set_style_bg_color(rectangle, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(rectangle, LV_OPA_COVER, 0);
    return rectangle;
}

static void ShowCalibrationPoint(bool retry)
{
    if (touch_bus == NULL)
    {
        lv_label_set_text(status_label, "Touch controller unavailable");
        return;
    }
    lv_obj_set_pos(calibration_cross, targets[target_index].x - 10,
                   targets[target_index].y - 10);
    lv_obj_remove_flag(calibration_cross, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text_fmt(status_label, "%s (%u/%u)",
                          retry ? "Calibration failed. Touch the yellow cross again"
                                : "Touch and release the yellow cross",
                          (unsigned int)target_index + 1, (unsigned int)TARGET_COUNT);
}

static void ButtonClicked(lv_event_t *event)
{
    (void)event;
    ++g_lvgl_click_count;
    lv_label_set_text_fmt(counter_label, "Count: %lu", (unsigned long)g_lvgl_click_count);
}

static void ShowCalibrated(void)
{
    lv_obj_add_flag(calibration_cross, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_state(counter_button, LV_STATE_DISABLED);
    lv_label_set_text(status_label, "Calibrated. Drag on the screen or tap the counter.");
}

static void CreateDiagnosticsPage(void)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(screen, lv_color_hex(BACKGROUND), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);

    CreateRectangle(screen, 0, 0, PANEL_UI_WIDTH, 1, FOREGROUND);
    CreateRectangle(screen, 0, 0, 1, PANEL_UI_HEIGHT, FOREGROUND);
    CreateRectangle(screen, PANEL_UI_WIDTH - 1, 0, 1, PANEL_UI_HEIGHT, FOREGROUND);
    CreateRectangle(screen, 0, PANEL_UI_HEIGHT - 1, PANEL_UI_WIDTH, 1, TARGET_COLOR);

    CreateRectangle(screen, 5, 5, 8, 8, FOREGROUND);
    CreateRectangle(screen, PANEL_UI_WIDTH - 13, 5, 8, 8, FOREGROUND);
    CreateRectangle(screen, 5, PANEL_UI_HEIGHT - 13, 8, 8, FOREGROUND);
    CreateRectangle(screen, PANEL_UI_WIDTH - 13, PANEL_UI_HEIGHT - 13, 8, 8, FOREGROUND);

    lv_obj_t *title = lv_label_create(screen);
    lv_obj_set_style_text_color(title, lv_color_hex(FOREGROUND), 0);
    lv_label_set_text_fmt(title, "LVGL diagnostics  |  %u x %u RGB565",
                          (unsigned int)PANEL_UI_WIDTH, (unsigned int)PANEL_UI_HEIGHT);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 55);

    status_label = lv_label_create(screen);
    lv_obj_set_style_text_color(status_label, lv_color_hex(ACCENT), 0);
    lv_obj_align(status_label, LV_ALIGN_TOP_MID, 0, 87);
    lv_obj_set_width(status_label, 700);
    lv_obj_set_style_text_align(status_label, LV_TEXT_ALIGN_CENTER, 0);

    CreateRectangle(screen, BAR_START, 145, BAR_WIDTH, 72, 0xff0000);
    CreateRectangle(screen, BAR_START + BAR_WIDTH + BAR_GAP, 145, BAR_WIDTH, 72, 0x00ff00);
    CreateRectangle(screen, BAR_START + 2 * (BAR_WIDTH + BAR_GAP), 145, BAR_WIDTH, 72, 0x0000ff);

    counter_button = lv_button_create(screen);
    lv_obj_set_size(counter_button, 188, 54);
    lv_obj_align(counter_button, LV_ALIGN_BOTTOM_MID, 0, -68);
    lv_obj_set_style_bg_color(counter_button, lv_color_hex(0x334b61), LV_STATE_DISABLED);
    lv_obj_set_style_bg_color(counter_button, lv_color_hex(0x26638c), 0);
    lv_obj_set_style_bg_color(counter_button, lv_color_hex(0x178493), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(counter_button, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(counter_button, 8, 0);
    lv_obj_add_state(counter_button, LV_STATE_DISABLED);
    lv_obj_add_event_cb(counter_button, ButtonClicked, LV_EVENT_CLICKED, NULL);

    counter_label = lv_label_create(counter_button);
    lv_obj_set_style_text_color(counter_label, lv_color_hex(FOREGROUND), 0);
    lv_label_set_text(counter_label, "Count: 0");
    lv_obj_center(counter_label);

    calibration_cross = CreateRectangle(screen, 0, 0, 21, 21, TARGET_COLOR);
    lv_obj_set_style_bg_opa(calibration_cross, LV_OPA_TRANSP, 0);
    CreateRectangle(calibration_cross, 0, 9, 21, 3, TARGET_COLOR);
    CreateRectangle(calibration_cross, 9, 0, 3, 21, TARGET_COLOR);
    lv_obj_add_flag(calibration_cross, LV_OBJ_FLAG_HIDDEN);
    touch_dot = CreateRectangle(screen, 0, 0, 9, 9, ACCENT);
    lv_obj_add_flag(touch_dot, LV_OBJ_FLAG_HIDDEN);
    if (calibrated)
    {
        ShowCalibrated();
    }
    else
    {
        ShowCalibrationPoint(false);
    }
    lv_obj_invalidate(screen);
}

static void StartPrinterUi(void)
{
    lv_obj_t *screen = lv_screen_active();
    lv_obj_clean(screen);
    touch_dot = NULL;
    PrinterUi_Init(screen);
    DebugUart_Write("[UI] Printer terminal preview ready\r\n");
}

static bool ReadFontPack(void *context, uint32_t offset, void *data, size_t bytes)
{
    (void)context;
    return W25Q32_Read(offset, data, bytes) == W25Q32_OK;
}

static void MountPrinterFonts(void)
{
    volatile uint32_t *const scratch = PANEL_FONT_WORKSPACE;
    const uint32_t end = PRINTER_FONTS_WORKSPACE_BYTES / sizeof(*scratch) - 1u;
    const uint16_t front = PANEL_FRAMEBUFFER[0];
    const uint16_t back = PANEL_FRAMEBUFFER_BACK[0];
    scratch[0] = 0x12487ABDu;
    scratch[end] = 0xEDB78542u;
    __DSB();
    const uint32_t start = HAL_GetTick();
    if (scratch[0] == 0x12487ABDu && scratch[end] == 0xEDB78542u &&
        PANEL_FRAMEBUFFER[0] == front && PANEL_FRAMEBUFFER_BACK[0] == back &&
        PrinterFonts_Mount(ReadFontPack, NULL, W25Q32_CAPACITY_BYTES,
                           PANEL_FONT_WORKSPACE, PRINTER_FONTS_WORKSPACE_BYTES))
    {
        char log[110];
        snprintf(log, sizeof(log), "[FONT] W25Q32 bytes=%lu glyphs=%lu mount_ms=%lu\r\n",
                 (unsigned long)PrinterFonts_PackBytes(),
                 (unsigned long)PrinterFonts_CompleteGlyphs(),
                 (unsigned long)(HAL_GetTick() - start));
        DebugUart_Write(log);
    }
    else
    {
        DebugUart_Write("[FONT] Using built-in UI subset\r\n");
    }
}

static bool CalibrationMatchesTargets(void)
{
    if (!TouchCalibration_Set(&calibration, calibration_points, targets))
    {
        return false;
    }
    for (size_t i = 3; i < TARGET_COUNT; ++i)
    {
        const ScreenPoint mapped = TouchCalibration_Map(&calibration, calibration_points[i]);
        if (abs(mapped.x - targets[i].x) > 25 || abs(mapped.y - targets[i].y) > 25)
        {
            return false;
        }
    }
    return true;
}

static void CollectCalibrationPoint(Xpt2046State state, Xpt2046Point raw)
{
    if (state == XPT2046_PRESSED)
    {
        if (pressed_polls < 2)
        {
            ++pressed_polls;
        }
        if (pressed_polls == 2)
        {
            calibration_points[target_index] = raw;
        }
        return;
    }

    const bool accepted = state == XPT2046_RELEASED && pressed_polls == 2;
    pressed_polls = 0;
    if (!accepted)
    {
        return;
    }

    ++target_index;
    bool retry = false;
    if (target_index == TARGET_COUNT)
    {
        calibrated = CalibrationMatchesTargets();
        if (calibrated)
        {
            if (PRINTER_SCREEN_DIAGNOSTIC)
            {
                ShowCalibrated();
            }
            else
            {
                StartPrinterUi();
            }
            DebugUart_Write(TouchCalibrationStore_Save(calibration_points)
                                ? "[TOUCH] Calibration saved\r\n"
                                : "[TOUCH] Calibration active, Flash save failed\r\n");
        }
        else
        {
            target_index = 0;
            retry = true;
        }
    }
    if (!calibrated)
    {
        ShowCalibrationPoint(retry);
    }
    g_touch_debug.calibration_step = (uint8_t)target_index;
    g_touch_debug.calibrated = calibrated;
}

static void PollTouch(void)
{
    Xpt2046Point raw;
    const Xpt2046State state = Xpt2046_Read(touch_bus, &raw);
    g_touch_debug.state = state;
    g_touch_debug.raw = raw;
    if (!calibrated)
    {
        CollectCalibrationPoint(state, raw);
        return;
    }

    if (state == XPT2046_PRESSED)
    {
        ScreenPoint next = TouchCalibration_Map(&calibration, raw);
        next.x = ClampCoordinate(next.x, PANEL_UI_WIDTH);
        next.y = ClampCoordinate(next.y, PANEL_UI_HEIGHT);
        if (touch_dot != NULL && (!touch_pressed || next.x != pointer.x || next.y != pointer.y))
        {
            lv_obj_set_pos(touch_dot, next.x - 4, next.y - 4);
        }
        if (touch_dot != NULL && !touch_pressed)
        {
            lv_obj_remove_flag(touch_dot, LV_OBJ_FLAG_HIDDEN);
        }
        touch_pressed = true;
        pointer = next;
        g_touch_debug.pixel = next;
        return;
    }

    if (touch_pressed)
    {
        if (state == XPT2046_IO_ERROR)
        {
            /* Cancel gestures interrupted by a failed read. */
            lv_indev_reset(touch_input, NULL);
        }
        if (touch_dot != NULL)
        {
            lv_obj_add_flag(touch_dot, LV_OBJ_FLAG_HIDDEN);
        }
        touch_pressed = false;
        g_touch_debug.pixel = (ScreenPoint){-1, -1};
    }
}

static void ReadPointer(lv_indev_t *input, lv_indev_data_t *data)
{
    (void)input;
    data->point.x = pointer.x;
    data->point.y = pointer.y;
    data->state = touch_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void FailLvgl(void)
{
    g_display_boot_state = DISPLAY_BOOT_LVGL_FAILED;
    DebugUart_Write("[LVGL] Initialization failed\r\n");
    Error_Handler();
}

static void LogLvgl(lv_log_level_t level, const char *message)
{
    (void)level;
    DebugUart_Write(message);
}

static uint32_t CyclesToUs(uint32_t cycles)
{
    return cycles / (SystemCoreClock / 1000000u);
}

static void ReportRefresh(uint32_t tick)
{
    if (g_display_present.presented == 0 || g_lvgl_refresh.frames == reported_frames ||
        (reported_frames != 0 && tick - last_log_tick < LOG_PERIOD_MS))
    {
        return;
    }
    lv_mem_monitor_t mem;
    char log[224];
    lv_mem_monitor(&mem);
    snprintf(log, sizeof(log),
             "[LVGL] frames=%lu first_px=%lu first_us=%lu last_px=%lu chunks=%lu "
             "total_us=%lu copy_us=%lu heap_peak=%lu ltdc=0x%lx\r\n",
             (unsigned long)g_lvgl_refresh.frames, (unsigned long)g_lvgl_refresh.first_pixels,
             (unsigned long)CyclesToUs(g_lvgl_refresh.first_cycles),
             (unsigned long)g_lvgl_refresh.last_pixels, (unsigned long)g_lvgl_refresh.last_flushes,
             (unsigned long)CyclesToUs(g_lvgl_refresh.last_cycles),
             (unsigned long)CyclesToUs(g_lvgl_refresh.last_copy_cycles),
             (unsigned long)mem.max_used, (unsigned long)g_display_ltdc_errors);
    DebugUart_Write(log);
    snprintf(log, sizeof(log),
             "[PRESENT] queued=%lu shown=%lu dma_rects=%lu dma_px=%lu cpu_rects=%lu "
             "upload_rects=%lu upload_px=%lu blank_us=%lu sync_us=%lu wait_fail=%lu dma_fail=%lu\r\n",
             (unsigned long)g_display_present.submitted, (unsigned long)g_display_present.presented,
             (unsigned long)g_display_present.dma_rects, (unsigned long)g_display_present.dma_pixels,
             (unsigned long)g_display_present.cpu_rects,
             (unsigned long)g_display_present.upload_rects, (unsigned long)g_display_present.upload_pixels,
             (unsigned long)CyclesToUs(g_display_present.last_blank_cycles),
             (unsigned long)CyclesToUs(g_display_present.last_sync_cycles),
             (unsigned long)g_display_present.wait_timeouts, (unsigned long)g_display_present.dma_faults);
    DebugUart_Write(log);
    reported_frames = g_lvgl_refresh.frames;
    last_log_tick = tick;
}

void DisplayDiagnostics_Init(void)
{
    g_display_boot_state = DISPLAY_BOOT_SDRAM;
    if (!PanelMemory_Init())
    {
        g_display_boot_state = DISPLAY_BOOT_SDRAM_FAILED;
        DebugUart_Write("[SDRAM] Initialization or read/write check failed\r\n");
        Error_Handler();
    }

    g_display_boot_state = DISPLAY_BOOT_PANEL;
    Panel_Init();
    for (uint32_t i = 0; i < PANEL_FRAME_STRIDE * PANEL_FRAME_ROWS; ++i)
    {
        PANEL_FRAMEBUFFER[i] = 0;
        PANEL_FRAMEBUFFER_BACK[i] = 0;
    }
    __DSB();

    g_display_boot_state = DISPLAY_BOOT_LTDC;
    MX_LTDC_Init();
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    lv_init();
    lv_log_register_print_cb(LogLvgl);
    lv_tick_set_cb(HAL_GetTick);
    if (!PRINTER_SCREEN_DIAGNOSTIC)
    {
        MountPrinterFonts();
    }
    lv_display_t *display = LvglDisplay_Init();
    if (display == NULL)
    {
        FailLvgl();
    }

    touch_bus = TouchBoard_GetBus();
    g_touch_debug.state = touch_bus != NULL ? XPT2046_RELEASED : XPT2046_DISABLED;
    g_touch_debug.pixel = (ScreenPoint){-1, -1};
    if (touch_bus != NULL)
    {
        calibrated = TouchCalibrationStore_Load(calibration_points) && CalibrationMatchesTargets();
        if (calibrated)
        {
            target_index = TARGET_COUNT;
            g_touch_debug.calibration_step = TARGET_COUNT;
            g_touch_debug.calibrated = true;
            DebugUart_Write("[TOUCH] Saved calibration loaded\r\n");
        }
        touch_input = lv_indev_create();
        if (touch_input == NULL)
        {
            FailLvgl();
        }
        lv_indev_set_type(touch_input, LV_INDEV_TYPE_POINTER);
        lv_indev_set_display(touch_input, display);
        lv_indev_set_read_cb(touch_input, ReadPointer);
    }
    if (PRINTER_SCREEN_DIAGNOSTIC || (touch_bus != NULL && !calibrated))
    {
        CreateDiagnosticsPage();
    }
    else
    {
        StartPrinterUi();
    }
    g_display_boot_state = DISPLAY_BOOT_READY;
}

void DisplayDiagnostics_Poll(void)
{
    const uint32_t now = HAL_GetTick();
    const uint32_t errors = hltdc.Instance->ISR & (LTDC_FLAG_FU | LTDC_FLAG_TE);
    if (errors != 0)
    {
        const uint32_t new_errors = errors & ~g_display_ltdc_errors;
        g_display_ltdc_errors |= errors;
        __HAL_LTDC_CLEAR_FLAG(&hltdc, errors);
        if (new_errors != 0)
        {
            DebugUart_Write("[LTDC] FIFO underrun or transfer error\r\n");
        }
    }
    LvglDisplay_Poll();
    if (touch_bus != NULL && now - last_touch_poll >= TOUCH_PERIOD_MS)
    {
        last_touch_poll = now;
        PollTouch();
    }
    lv_timer_handler();
    LvglDisplay_Poll();
    ReportRefresh(now);
}
