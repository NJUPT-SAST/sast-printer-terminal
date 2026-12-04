#include "touch_board.h"
#include "main.h"
#include <stddef.h>

/* The GPIO labels below match the board wiring in the IOC. */
#if defined(TOUCH_HW_SPI_HANDLE)
#include "spi.h"
#ifndef TOUCH_CS_Pin
#error "The touch SPI transport needs a verified TOUCH_CS GPIO output."
#endif
#define TOUCH_BUS_READY

static bool Transfer(const uint8_t tx[3], uint8_t rx[3])
{
    HAL_GPIO_WritePin(TOUCH_CS_GPIO_Port, TOUCH_CS_Pin, GPIO_PIN_RESET);
    const HAL_StatusTypeDef status = HAL_SPI_TransmitReceive(&TOUCH_HW_SPI_HANDLE, tx, rx, 3, 3);
    HAL_GPIO_WritePin(TOUCH_CS_GPIO_Port, TOUCH_CS_Pin, GPIO_PIN_SET);
    return status == HAL_OK;
}

#elif defined(TOUCH_CS_Pin) && defined(TOUCH_SCK_Pin) \
    && defined(TOUCH_MOSI_Pin) && defined(TOUCH_MISO_Pin)
#define TOUCH_BUS_READY
#define TOUCH_GPIO_TRANSPORT

static void HalfClockDelay(void)
{
    const uint32_t start = DWT->CYCCNT;
    const uint32_t cycles = SystemCoreClock / 1000000u;
    while (DWT->CYCCNT - start < cycles)
    {
    }
}

static bool Transfer(const uint8_t tx[3], uint8_t rx[3])
{
    HAL_GPIO_WritePin(TOUCH_CS_GPIO_Port, TOUCH_CS_Pin, GPIO_PIN_RESET);
    for (size_t i = 0; i < 3; ++i)
    {
        uint8_t value = 0;
        for (uint8_t bit = 0x80u; bit != 0; bit >>= 1)
        {
            HAL_GPIO_WritePin(TOUCH_MOSI_GPIO_Port, TOUCH_MOSI_Pin,
                              (tx[i] & bit) != 0 ? GPIO_PIN_SET : GPIO_PIN_RESET);
            HalfClockDelay();
            HAL_GPIO_WritePin(TOUCH_SCK_GPIO_Port, TOUCH_SCK_Pin, GPIO_PIN_SET);
            if (HAL_GPIO_ReadPin(TOUCH_MISO_GPIO_Port, TOUCH_MISO_Pin) == GPIO_PIN_SET)
            {
                value |= bit;
            }
            HalfClockDelay();
            HAL_GPIO_WritePin(TOUCH_SCK_GPIO_Port, TOUCH_SCK_Pin, GPIO_PIN_RESET);
        }
        rx[i] = value;
    }
    HAL_GPIO_WritePin(TOUCH_CS_GPIO_Port, TOUCH_CS_Pin, GPIO_PIN_SET);
    return true;
}
#endif

#if defined(TOUCH_BUS_READY) && defined(TOUCH_IRQ_Pin)
static bool PenDown(void)
{
    return HAL_GPIO_ReadPin(TOUCH_IRQ_GPIO_Port, TOUCH_IRQ_Pin) == GPIO_PIN_RESET;
}
#endif

const Xpt2046Bus *TouchBoard_GetBus(void)
{
#ifdef TOUCH_BUS_READY
    static const Xpt2046Bus bus = {
        .transfer = Transfer,
#ifdef TOUCH_IRQ_Pin
        .pen_down = PenDown,
#endif
    };
    HAL_GPIO_WritePin(TOUCH_CS_GPIO_Port, TOUCH_CS_Pin, GPIO_PIN_SET);
#ifdef TOUCH_GPIO_TRANSPORT
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    const uint32_t before = DWT->CYCCNT;
    __NOP();
    if (DWT->CYCCNT == before)
    {
        return NULL;
    }
    HAL_GPIO_WritePin(TOUCH_SCK_GPIO_Port, TOUCH_SCK_Pin, GPIO_PIN_RESET);
#endif
    return &bus;
#else
    return NULL;
#endif
}
