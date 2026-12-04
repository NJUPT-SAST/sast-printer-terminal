#include "display_diagnostics.h"
#include "ltdc.h"
#include "panel.h"
#include "panel_memory.h"
#include "touch_board.h"
#include "touch_calibration.h"
#include "usart.h"
#include <stddef.h>
#include <stdlib.h>

enum
{
    RED = 0xf800, GREEN = 0x07e0, BLUE = 0x001f, WHITE = 0xffff,
    BLACK = 0x0000, CYAN = 0x07ff, MAGENTA = 0xf81f, YELLOW = 0xffe0,
    TARGET_INSET = 24, CROSS_SIZE = 9, TARGET_COUNT = 5,
    HEARTBEAT_WIDTH = 36, HEARTBEAT_HEIGHT = 12,
    HEARTBEAT_X = (PANEL_UI_WIDTH - HEARTBEAT_WIDTH) / 2, HEARTBEAT_Y = 72,
};

static const ScreenPoint targets[TARGET_COUNT] = {
    {TARGET_INSET, TARGET_INSET},
    {PANEL_UI_WIDTH - 1 - TARGET_INSET, TARGET_INSET},
    {TARGET_INSET, PANEL_UI_HEIGHT - 1 - TARGET_INSET},
    {PANEL_UI_WIDTH - 1 - TARGET_INSET, PANEL_UI_HEIGHT - 1 - TARGET_INSET},
    {PANEL_UI_WIDTH / 2, PANEL_UI_HEIGHT / 2},
};

typedef enum
{
    DISPLAY_BOOT_SDRAM = 1,
    DISPLAY_BOOT_SDRAM_FAILED,
    DISPLAY_BOOT_PANEL,
    DISPLAY_BOOT_LTDC,
    DISPLAY_BOOT_READY,
} DisplayBootState;

/* Diagnostic state is readable over SWD without allocating a serial port. */
volatile DisplayBootState g_display_boot_state;
volatile uint32_t g_display_ltdc_errors;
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
static Xpt2046Point pending_point;
static unsigned int pressed_polls;
static bool calibrated;
static bool heartbeat;
static bool pointer_visible;
static ScreenPoint pointer;
static uint32_t last_heartbeat;
static uint32_t last_touch_poll;

static int32_t Clamp(int32_t value, int32_t low, int32_t high)
{
    if (value < low)
    {
        return low;
    }
    return value > high ? high : value;
}

static uint16_t BackgroundPixel(int32_t x, int32_t y)
{
    static const uint16_t bars[] = {RED, GREEN, BLUE, WHITE, BLACK, CYAN, MAGENTA, YELLOW};
    if (y == PANEL_UI_HEIGHT - 1)
    {
        return YELLOW;
    }
    if (x == PANEL_UI_WIDTH - 1)
    {
        return MAGENTA;
    }
    if (x == 0 || y == 0)
    {
        return WHITE;
    }
    if (x == 1 || y == 1 || x == PANEL_UI_WIDTH - 2 || y == PANEL_UI_HEIGHT - 2)
    {
        return BLACK;
    }
    if (x >= HEARTBEAT_X && x < HEARTBEAT_X + HEARTBEAT_WIDTH
        && y >= HEARTBEAT_Y && y < HEARTBEAT_Y + HEARTBEAT_HEIGHT)
    {
        return heartbeat ? WHITE : BLACK;
    }
    if (touch_bus != NULL)
    {
        for (size_t i = 0; i < TARGET_COUNT; ++i)
        {
            const int32_t dx = abs(x - targets[i].x);
            const int32_t dy = abs(y - targets[i].y);
            if ((dx == 0 && dy <= CROSS_SIZE) || (dy == 0 && dx <= CROSS_SIZE))
            {
                return !calibrated && i == target_index ? YELLOW : WHITE;
            }
            if ((dx <= 1 && dy <= CROSS_SIZE + 1) || (dy <= 1 && dx <= CROSS_SIZE + 1))
            {
                return BLACK;
            }
        }
    }
    const size_t bar_count = sizeof(bars) / sizeof(bars[0]);
    return bars[(size_t)x * bar_count / PANEL_UI_WIDTH];
}

static void PaintBackground(int32_t left, int32_t top, int32_t right, int32_t bottom)
{
    left = Clamp(left, 0, PANEL_UI_WIDTH);
    right = Clamp(right, 0, PANEL_UI_WIDTH);
    top = Clamp(top, 0, PANEL_UI_HEIGHT);
    bottom = Clamp(bottom, 0, PANEL_UI_HEIGHT);
    if (top >= bottom)
    {
        return;
    }

    /* Walk each native row in increasing SDRAM address order. */
    for (int32_t x = left; x < right; ++x)
    {
        volatile uint16_t *pixel = PanelMemory_LandscapePixel(x, bottom - 1);
        for (int32_t y = bottom; y > top; --y)
        {
            *pixel++ = BackgroundPixel(x, y - 1);
        }
    }
}

static void PaintAround(ScreenPoint point)
{
    PaintBackground(point.x - CROSS_SIZE - 1, point.y - CROSS_SIZE - 1,
                    point.x + CROSS_SIZE + 2, point.y + CROSS_SIZE + 2);
}

static void PaintPointer(void)
{
    for (int32_t x = Clamp(pointer.x - CROSS_SIZE, 0, PANEL_UI_WIDTH - 1);
         x <= Clamp(pointer.x + CROSS_SIZE, 0, PANEL_UI_WIDTH - 1); ++x)
    {
        *PanelMemory_LandscapePixel(x, pointer.y) = (uint16_t)~BackgroundPixel(x, pointer.y);
    }
    for (int32_t y = Clamp(pointer.y - CROSS_SIZE, 0, PANEL_UI_HEIGHT - 1);
         y <= Clamp(pointer.y + CROSS_SIZE, 0, PANEL_UI_HEIGHT - 1); ++y)
    {
        *PanelMemory_LandscapePixel(pointer.x, y) = (uint16_t)~BackgroundPixel(pointer.x, y);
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
            pending_point = raw;
            ++pressed_polls;
        }
        return;
    }

    if (state == XPT2046_RELEASED && pressed_polls == 2)
    {
        const size_t previous = target_index;
        calibration_points[target_index++] = pending_point;
        if (target_index == TARGET_COUNT)
        {
            calibrated = CalibrationMatchesTargets();
            if (!calibrated)
            {
                target_index = 0;
            }
        }
        PaintAround(targets[previous]);
        if (!calibrated)
        {
            PaintAround(targets[target_index]);
        }
    }
    pressed_polls = 0;
}

static bool PollTouch(void)
{
    Xpt2046Point raw;
    const Xpt2046State state = Xpt2046_Read(touch_bus, &raw);
    g_touch_debug.state = state;
    g_touch_debug.raw = raw;

    if (!calibrated)
    {
        CollectCalibrationPoint(state, raw);
        g_touch_debug.calibration_step = (uint8_t)target_index;
        g_touch_debug.calibrated = calibrated;
        return false;
    }

    ScreenPoint next = {-1, -1};
    if (state == XPT2046_PRESSED)
    {
        next = TouchCalibration_Map(&calibration, raw);
        next.x = Clamp(next.x, 0, PANEL_UI_WIDTH - 1);
        next.y = Clamp(next.y, 0, PANEL_UI_HEIGHT - 1);
    }
    g_touch_debug.pixel = next;
    const bool visible = state == XPT2046_PRESSED;
    if (visible == pointer_visible && (!visible || (pointer.x == next.x && pointer.y == next.y)))
    {
        return false;
    }
    if (pointer_visible)
    {
        PaintAround(pointer);
    }
    pointer_visible = visible;
    pointer = next;
    return true;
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
    touch_bus = TouchBoard_GetBus();
    g_touch_debug.state = touch_bus != NULL ? XPT2046_RELEASED : XPT2046_DISABLED;
    g_touch_debug.pixel = (ScreenPoint){-1, -1};
    PaintBackground(0, 0, PANEL_UI_WIDTH, PANEL_UI_HEIGHT);
    __DSB();

    g_display_boot_state = DISPLAY_BOOT_LTDC;
    MX_LTDC_Init();
    g_display_boot_state = DISPLAY_BOOT_READY;
}

void DisplayDiagnostics_Poll(void)
{
    const uint32_t now = HAL_GetTick();
    const uint32_t errors = hltdc.Instance->ISR & (LTDC_FLAG_FU | LTDC_FLAG_TE);
    if (errors != 0)
    {
        g_display_ltdc_errors |= errors;
        __HAL_LTDC_CLEAR_FLAG(&hltdc, errors);
    }

    bool redraw_pointer = false;
    if (touch_bus != NULL && now - last_touch_poll >= 20u)
    {
        last_touch_poll = now;
        redraw_pointer = PollTouch();
    }
    if (now - last_heartbeat >= 500u)
    {
        last_heartbeat = now;
        heartbeat = !heartbeat;
        PaintBackground(HEARTBEAT_X, HEARTBEAT_Y, HEARTBEAT_X + HEARTBEAT_WIDTH,
                        HEARTBEAT_Y + HEARTBEAT_HEIGHT);
        redraw_pointer = true;
    }
    if (pointer_visible && redraw_pointer)
    {
        PaintPointer();
    }
}
