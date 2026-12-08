#include "esp_uart.h"
#include "printer_link.h"
#include "soft_uart.h"
#include "main.h"

enum { RX_BUDGET = 128 };
static SoftUart uart;
static uint32_t rx_faults;

static bool Send(const uint8_t *frame, size_t length)
{
    return SoftUart_Write(&uart, frame, length);
}

void TIM2_IRQHandler(void)
{
    SoftUart_Service(&uart);
}

void EXTI15_10_IRQHandler(void)
{
    SoftUart_Service(&uart);
}

void EspUart_Init(void)
{
    const uint32_t pclk = HAL_RCC_GetPCLK1Freq();
    const uint32_t hclk = HAL_RCC_GetHCLKFreq();
    const uint32_t divider = hclk / pclk;
    uint32_t timer_hz = divider == 1u ? pclk : pclk * 2u;
    if ((RCC->DCKCFGR & RCC_DCKCFGR_TIMPRE) != 0) {
        timer_hz = divider <= 4u ? hclk : pclk * 4u;
    }
    SoftUart_Init(&uart, timer_hz);
    rx_faults = 0;
    PrinterLink_Init(Send, HAL_GetTick());
    HAL_NVIC_SetPriority(TIM2_IRQn, 2, 0);
    HAL_NVIC_SetPriority(EXTI15_10_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(TIM2_IRQn);
    HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);
}

void EspUart_Poll(void)
{
    const uint32_t now = HAL_GetTick();
    for (unsigned n = 0; n < RX_BUDGET; ++n) {
        const uint32_t faults = uart.rx_errors + uart.rx_overflow;
        if (faults != rx_faults) {
            uart.rx_tail = uart.rx_head;
            rx_faults = faults;
            PrinterLink_DiscardRx();
        }
        uint8_t byte;
        if (!SoftUart_Read(&uart, &byte)) {
            break;
        }
        PrinterLink_Receive(byte, now);
    }
    PrinterLink_Poll(now);
}
