#include <stdint.h>

#include "stm32f429xx.h"
#include "fifo.h"
#include "soft_uart.h"

enum {
    BRIDGE_CLOCK_HZ = 84000000,
    BRIDGE_PCLK1_HZ = BRIDGE_CLOCK_HZ / 2,
    READY_MAGIC = 0x42524745,
};

typedef struct {
    uint32_t forwarded;
    uint32_t bad_rx;
    uint32_t overrun;
    uint32_t overflow;
} DirectionStatus;

typedef struct {
    uint32_t ready;
    DirectionStatus to_esp;
    DirectionStatus to_host;
    uint32_t software_tx_errors;
} BridgeStatus;

_Static_assert(sizeof(BridgeStatus) == 10u * sizeof(uint32_t), "Unexpected SWD diagnostics layout");
static volatile BridgeStatus *const status = (volatile BridgeStatus *)0x20003f00u;

static void ClearCounters(volatile DirectionStatus *counters)
{
    counters->forwarded = 0;
    counters->bad_rx = 0;
    counters->overrun = 0;
    counters->overflow = 0;
}

static void InitPins(GPIO_TypeDef *gpio, unsigned tx, unsigned rx, unsigned af)
{
    const uint32_t pins = (1u << tx) | (1u << rx);
    const uint32_t mask = (3u << (tx * 2u)) | (3u << (rx * 2u));
    gpio->OTYPER &= ~pins;
    gpio->OSPEEDR = (gpio->OSPEEDR & ~mask) | (1u << (tx * 2u)) | (1u << (rx * 2u));
    gpio->PUPDR = (gpio->PUPDR & ~mask) | (1u << (rx * 2u));

    const unsigned tx_af = (tx % 8u) * 4u;
    const unsigned rx_af = (rx % 8u) * 4u;
    gpio->AFR[tx / 8u] = (gpio->AFR[tx / 8u] & ~(0xfu << tx_af)) | (af << tx_af);
    gpio->AFR[rx / 8u] = (gpio->AFR[rx / 8u] & ~(0xfu << rx_af)) | (af << rx_af);
    gpio->MODER = (gpio->MODER & ~mask) | (2u << (tx * 2u)) | (2u << (rx * 2u));
}

static void InitClock(void)
{
    RCC->CR |= RCC_CR_HSION;
    while ((RCC->CR & RCC_CR_HSIRDY) == 0) {}
    RCC->CFGR &= ~RCC_CFGR_SW;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_HSI) {}
    RCC->CR &= ~RCC_CR_PLLON;
    while ((RCC->CR & RCC_CR_PLLRDY) != 0) {}
    /* 16 MHz HSI / 16 * 336 / 4, with APB1 divided by two. */
    RCC->PLLCFGR = (RCC->PLLCFGR & ~(RCC_PLLCFGR_PLLM | RCC_PLLCFGR_PLLN |
                                   RCC_PLLCFGR_PLLP | RCC_PLLCFGR_PLLQ | RCC_PLLCFGR_PLLSRC)) |
                   (16u << RCC_PLLCFGR_PLLM_Pos) | (336u << RCC_PLLCFGR_PLLN_Pos) |
                   (1u << RCC_PLLCFGR_PLLP_Pos) | (7u << RCC_PLLCFGR_PLLQ_Pos);
    FLASH->ACR = (FLASH->ACR & ~FLASH_ACR_LATENCY) | FLASH_ACR_LATENCY_2WS;
    while ((FLASH->ACR & FLASH_ACR_LATENCY) != FLASH_ACR_LATENCY_2WS) {}
    RCC->CFGR = (RCC->CFGR & ~(RCC_CFGR_HPRE | RCC_CFGR_PPRE1 | RCC_CFGR_PPRE2)) |
                RCC_CFGR_PPRE1_DIV2;
    RCC->DCKCFGR &= ~RCC_DCKCFGR_TIMPRE;
    RCC->CR |= RCC_CR_PLLON;
    while ((RCC->CR & RCC_CR_PLLRDY) == 0) {}
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) {}
}

static void InitHostUart(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN;
    RCC->APB1ENR |= RCC_APB1ENR_USART3EN;
    (void)RCC->AHB1ENR;
    (void)RCC->APB1ENR;
    RCC->APB1RSTR |= RCC_APB1RSTR_USART3RST;
    RCC->APB1RSTR &= ~RCC_APB1RSTR_USART3RST;

    // The reset UART defaults provide 8N1, oversampling by 16 and no flow control.
    USART3->BRR = (BRIDGE_PCLK1_HZ + SOFT_UART_BAUD / 2u) / SOFT_UART_BAUD;
    USART3->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE;
    InitPins(GPIOB, 10, 11, 7);
}

static void ReadHost(Fifo *queue, volatile DirectionStatus *counters)
{
    const uint32_t corrupt = USART_SR_PE | USART_SR_FE | USART_SR_NE;
    const uint32_t flags = USART3->SR;
    if ((flags & (USART_SR_RXNE | USART_SR_ORE | corrupt)) != 0) {
        // Reading SR then DR clears UART errors. An overrun can leave a valid byte in DR.
        const uint8_t byte = (uint8_t)USART3->DR;
        if ((flags & USART_SR_ORE) != 0) {
            ++counters->overrun;
        }
        if ((flags & corrupt) != 0) {
            ++counters->bad_rx;
        } else if ((flags & USART_SR_RXNE) != 0 && !FifoPush(queue, byte)) {
            ++counters->overflow;
        }
    }

}

__attribute__((used, section(".text.entry"), noreturn))
void Loader(void)
{
    __disable_irq();
    SysTick->CTRL = 0;
    status->ready = 0;
    ClearCounters(&status->to_esp);
    ClearCounters(&status->to_host);
    status->software_tx_errors = 0;
    Fifo to_esp;
    SoftUart esp;
    to_esp.head = to_esp.tail = 0;
    InitClock();
    InitHostUart();
    SoftUart_Init(&esp, BRIDGE_CLOCK_HZ);
    __DMB();
    status->ready = READY_MAGIC;

    for (;;) {
        uint8_t byte;
        SoftUart_Service(&esp);
        ReadHost(&to_esp, &status->to_esp);
        if (SoftUart_TxSpace(&esp) != 0 && FifoPop(&to_esp, &byte)) {
            (void)SoftUart_Write(&esp, &byte, 1);
            ++status->to_esp.forwarded;
        }
        if ((USART3->SR & USART_SR_TXE) != 0 && SoftUart_Read(&esp, &byte)) {
            USART3->DR = byte;
            ++status->to_host.forwarded;
        }
        status->to_host.bad_rx = esp.rx_errors;
        status->to_host.overflow = esp.rx_overflow;
        status->software_tx_errors = esp.tx_errors;
    }
}
