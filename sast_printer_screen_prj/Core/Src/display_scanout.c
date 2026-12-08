#include "display_scanout.h"
#include "ltdc.h"
#include "panel_memory.h"
#include <stddef.h>

enum
{
    MAX_DIRTY_RECTS = 8,
    DMA_MIN_PIXELS = 1024,
    /* A full-frame DMA2D copy shares SDRAM with LTDC. */
    DMA_TIMEOUT_MS = 60,
    BUFFER_TIMEOUT_MS = 100,
    DMA_RGB565 = 2,
};

typedef enum
{
    SCANOUT_WRITABLE,
    SCANOUT_WAIT_VBLANK,
    SCANOUT_MIRRORING,
} ScanoutState;

volatile DisplayPresentStats g_display_present;
static volatile uint16_t *front = PANEL_FRAMEBUFFER;
static volatile uint16_t *back = PANEL_FRAMEBUFFER_BACK;
static ScanoutState state;
static DisplayScanRect dirty[MAX_DIRTY_RECTS];
static uint32_t dirty_count;
static uint32_t mirror_index;
typedef struct
{
    const volatile uint16_t *source;
    volatile uint16_t *destination;
    uint32_t source_stride;
    uint32_t destination_stride;
    uint32_t width;
    uint32_t height;
} PixelCopy;

static PixelCopy dma_copy;
static uint32_t dma_started;
static uint32_t swap_started;
static uint32_t mirror_started;

static uint32_t AreaPixels(DisplayScanRect rect)
{
    return (uint32_t)(rect.right - rect.left) * (uint32_t)(rect.bottom - rect.top);
}

static DisplayScanRect Union(DisplayScanRect a, DisplayScanRect b)
{
    return (DisplayScanRect){
        a.left < b.left ? a.left : b.left,
        a.top < b.top ? a.top : b.top,
        a.right > b.right ? a.right : b.right,
        a.bottom > b.bottom ? a.bottom : b.bottom,
    };
}

static uint32_t IntersectionPixels(DisplayScanRect a, DisplayScanRect b)
{
    const uint16_t left = a.left > b.left ? a.left : b.left;
    const uint16_t top = a.top > b.top ? a.top : b.top;
    const uint16_t right = a.right < b.right ? a.right : b.right;
    const uint16_t bottom = a.bottom < b.bottom ? a.bottom : b.bottom;
    return left < right && top < bottom
               ? (uint32_t)(right - left) * (uint32_t)(bottom - top)
               : 0;
}

void DisplayScanout_MarkDirty(DisplayScanRect rect)
{
    for (uint32_t i = 0; i < dirty_count;)
    {
        const DisplayScanRect combined = Union(rect, dirty[i]);
        if (AreaPixels(combined) == AreaPixels(rect) + AreaPixels(dirty[i]) -
                                        IntersectionPixels(rect, dirty[i]))
        {
            rect = combined;
            --dirty_count;
            dirty[i] = dirty[dirty_count];
            i = 0;
        }
        else
        {
            ++i;
        }
    }
    if (dirty_count == MAX_DIRTY_RECTS)
    {
        /* The buffers were equal before drawing, so copying gaps is safe. */
        for (uint32_t i = 0; i < dirty_count; ++i)
        {
            rect = Union(rect, dirty[i]);
        }
        dirty_count = 0;
    }
    dirty[dirty_count++] = rect;
}

static uint32_t Offset(DisplayScanRect rect)
{
    return (uint32_t)rect.top * PANEL_FRAME_STRIDE + rect.left;
}

static void CopyCpu(PixelCopy copy)
{
    for (uint32_t y = 0; y < copy.height; ++y)
    {
        for (uint32_t x = 0; x < copy.width; ++x)
        {
            copy.destination[y * copy.destination_stride + x] =
                copy.source[y * copy.source_stride + x];
        }
    }
    ++g_display_present.cpu_rects;
}

static void StartDmaCopy(PixelCopy copy)
{
    dma_copy = copy;
    __DSB();
    DMA2D->IFCR = DMA2D_IFCR_CTCIF | DMA2D_IFCR_CTEIF | DMA2D_IFCR_CCEIF;
    DMA2D->CR = 0; /* Memory-to-memory, one owner, no interrupt handler. */
    DMA2D->FGMAR = (uint32_t)(uintptr_t)copy.source;
    DMA2D->OMAR = (uint32_t)(uintptr_t)copy.destination;
    DMA2D->FGOR = copy.source_stride - copy.width;
    DMA2D->OOR = copy.destination_stride - copy.width;
    DMA2D->FGPFCCR = DMA_RGB565;
    DMA2D->OPFCCR = DMA_RGB565;
    DMA2D->NLR = (copy.width << DMA2D_NLR_PL_Pos) | copy.height;
    dma_started = HAL_GetTick();
    DMA2D->CR = DMA2D_CR_START;
}

static bool DmaCopyComplete(void)
{
    if (dma_copy.source == NULL)
    {
        return true;
    }
    const uint32_t flags = DMA2D->ISR;
    if ((flags & (DMA2D_ISR_TEIF | DMA2D_ISR_CEIF)) != 0 ||
        ((flags & DMA2D_ISR_TCIF) == 0 && HAL_GetTick() - dma_started >= DMA_TIMEOUT_MS))
    {
        __HAL_RCC_DMA2D_FORCE_RESET();
        __HAL_RCC_DMA2D_RELEASE_RESET();
        ++g_display_present.dma_faults;
        CopyCpu(dma_copy);
    }
    else if ((flags & DMA2D_ISR_TCIF) == 0)
    {
        return false;
    }
    else if (state == SCANOUT_MIRRORING)
    {
        ++g_display_present.dma_rects;
        g_display_present.dma_pixels += dma_copy.width * dma_copy.height;
    }
    else
    {
        ++g_display_present.upload_rects;
        g_display_present.upload_pixels += dma_copy.width * dma_copy.height;
    }
    dma_copy.source = NULL;
    return true;
}

void DisplayScanout_FinishUpload(void)
{
    while (!DmaCopyComplete())
    {
    }
}

void DisplayScanout_Upload(const uint16_t *pixels, uint32_t stride, DisplayScanRect rect)
{
    StartDmaCopy((PixelCopy){
        pixels, back + Offset(rect), stride, PANEL_FRAME_STRIDE,
        rect.right - rect.left, rect.bottom - rect.top,
    });
}

static void FinishMirror(void)
{
    if (!DmaCopyComplete())
    {
        return;
    }

    while (mirror_index < dirty_count)
    {
        const DisplayScanRect rect = dirty[mirror_index++];
        const uint32_t offset = Offset(rect);
        const PixelCopy copy = {
            front + offset, back + offset, PANEL_FRAME_STRIDE, PANEL_FRAME_STRIDE,
            rect.right - rect.left, rect.bottom - rect.top,
        };
        if (AreaPixels(rect) >= DMA_MIN_PIXELS)
        {
            StartDmaCopy(copy);
            return;
        }
        CopyCpu(copy);
    }

    __DSB();
    dirty_count = 0;
    const uint32_t elapsed = DWT->CYCCNT - mirror_started;
    g_display_present.last_sync_cycles = elapsed;
    if (elapsed > g_display_present.max_sync_cycles)
    {
        g_display_present.max_sync_cycles = elapsed;
    }
    state = SCANOUT_WRITABLE;
}

void DisplayScanout_Init(void)
{
    __HAL_RCC_DMA2D_CLK_ENABLE();
    /* RRIE enables the reload flag. The LTDC IRQ stays masked in NVIC. */
    LTDC->IER |= LTDC_IER_RRIE;
}

void DisplayScanout_Poll(void)
{
    if (state == SCANOUT_WAIT_VBLANK)
    {
        if ((LTDC->ISR & LTDC_ISR_RRIF) == 0)
        {
            return;
        }
        LTDC->ICR = LTDC_ICR_CRRIF;

        volatile uint16_t *const previous_front = front;
        front = back;
        back = previous_front;
        hltdc.LayerCfg[0].FBStartAdress = (uint32_t)(uintptr_t)front;
        ++g_display_present.presented;

        const uint32_t elapsed = DWT->CYCCNT - swap_started;
        g_display_present.last_blank_cycles = elapsed;
        if (elapsed > g_display_present.max_blank_cycles)
        {
            g_display_present.max_blank_cycles = elapsed;
        }
        mirror_started = DWT->CYCCNT;
        mirror_index = 0;
        state = SCANOUT_MIRRORING;
    }
    if (state == SCANOUT_MIRRORING)
    {
        FinishMirror();
    }
}

bool DisplayScanout_IsWritable(void)
{
    return state == SCANOUT_WRITABLE;
}

volatile uint16_t *DisplayScanout_WaitBack(void)
{
    if (DisplayScanout_IsWritable())
    {
        return back;
    }
    const uint32_t start = HAL_GetTick();
    while (!DisplayScanout_IsWritable())
    {
        DisplayScanout_Poll();
        if (!DisplayScanout_IsWritable() && HAL_GetTick() - start >= BUFFER_TIMEOUT_MS)
        {
            ++g_display_present.wait_timeouts;
            return NULL;
        }
    }
    return back;
}

void DisplayScanout_Submit(void)
{
    if (dirty_count != 0)
    {
        DisplayScanout_FinishUpload();
        __DSB();
        LTDC->ICR = LTDC_ICR_CRRIF;
        LTDC_Layer1->CFBAR = (uint32_t)(uintptr_t)back;
        swap_started = DWT->CYCCNT;
        LTDC->SRCR = LTDC_SRCR_VBR;
        ++g_display_present.submitted;
        state = SCANOUT_WAIT_VBLANK;
    }
}
