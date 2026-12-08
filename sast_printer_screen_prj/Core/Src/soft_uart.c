#include "soft_uart.h"
#include "stm32f429xx.h"

enum {
    TX_PIN = 1u << 13, RX_PIN = 1u << 14,
    RX_MASK = SOFT_UART_RX_CAPACITY - 1, TX_MASK = SOFT_UART_TX_CAPACITY - 1,
};

static bool RxHigh(void)
{
    return (GPIOB->IDR & RX_PIN) != 0;
}

static void SetTx(bool high)
{
    GPIOB->BSRR = high ? TX_PIN : TX_PIN << 16;
}

static void FinishRx(SoftUart *uart)
{
    uart->rx_step = 0;
    TIM2->DIER &= ~TIM_DIER_CC1IE;
    EXTI->PR = RX_PIN;
    EXTI->IMR |= RX_PIN;
}

static void SampleRx(SoftUart *uart)
{
    const uint32_t deadline = TIM2->CCR1;
    const bool high = RxHigh();
    const uint8_t step = uart->rx_step;
    if ((int32_t)(TIM2->CNT - deadline) > (int32_t)(uart->ticks / 3u) ||
        (step == 1u && high) || (step == 10u && !high)) {
        ++uart->rx_errors;
        FinishRx(uart);
        return;
    }
    if (step == 10u) {
        const uint16_t head = uart->rx_head;
        const uint16_t next = (head + 1u) & RX_MASK;
        if (next != uart->rx_tail) {
            uart->rx[head] = uart->rx_byte;
            __DMB();
            uart->rx_head = next;
        } else {
            ++uart->rx_overflow;
        }
        FinishRx(uart);
        return;
    }
    if (step > 1u && high) {
        uart->rx_byte |= (uint8_t)(1u << (step - 2u));
    }
    ++uart->rx_step;
    TIM2->CCR1 = deadline + uart->ticks;
}

static void AdvanceTx(SoftUart *uart)
{
    const uint32_t deadline = TIM2->CCR2;
    const uint32_t now = TIM2->CNT;
    if (uart->tx_bits != 0 && (int32_t)(now - deadline) > (int32_t)(uart->ticks / 3u)) {
        ++uart->tx_errors;
        uart->tx_bits = 0;
        SetTx(true);
        TIM2->CCR2 = now + uart->ticks;
        return;
    }
    if (uart->tx_bits == 0) {
        const uint16_t tail = uart->tx_tail;
        if (tail == uart->tx_head) {
            TIM2->DIER &= ~TIM_DIER_CC2IE;
            uart->tx_active = false;
            return;
        }
        __DMB();
        uart->tx_word = (uint16_t)(0x200u | ((uint16_t)uart->tx[tail] << 1));
        __DMB();
        uart->tx_tail = (tail + 1u) & TX_MASK;
        uart->tx_bits = 10;
        TIM2->CCR2 = now + uart->ticks;
    } else {
        TIM2->CCR2 = deadline + uart->ticks;
    }
    SetTx((uart->tx_word & 1u) != 0);
    uart->tx_word >>= 1;
    --uart->tx_bits;
}

void SoftUart_Init(SoftUart *uart, uint32_t timer_hz)
{
    uart->rx_head = uart->rx_tail = uart->tx_head = uart->tx_tail = 0;
    uart->rx_errors = uart->rx_overflow = uart->tx_errors = 0;
    uart->rx_step = uart->tx_bits = 0;
    uart->tx_active = false;
    uart->ticks = (timer_hz + SOFT_UART_BAUD / 2u) / SOFT_UART_BAUD;

    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN;
    RCC->APB1ENR |= RCC_APB1ENR_TIM2EN;
    RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    (void)RCC->AHB1ENR;
    (void)RCC->APB1ENR;
    (void)RCC->APB2ENR;

    SetTx(true);
    GPIOB->OTYPER &= ~TX_PIN;
    GPIOB->OSPEEDR = (GPIOB->OSPEEDR & ~(3u << 26)) | (1u << 26);
    GPIOB->PUPDR = (GPIOB->PUPDR & ~((3u << 26) | (3u << 28))) | (1u << 28);
    GPIOB->MODER = (GPIOB->MODER & ~((3u << 26) | (3u << 28))) | (1u << 26);

    RCC->APB1RSTR |= RCC_APB1RSTR_TIM2RST;
    RCC->APB1RSTR &= ~RCC_APB1RSTR_TIM2RST;
    TIM2->ARR = UINT32_MAX;
    TIM2->CR1 = TIM_CR1_CEN;

    EXTI->IMR &= ~RX_PIN;
    SYSCFG->EXTICR[3] = (SYSCFG->EXTICR[3] & ~(0xfu << 8)) | (1u << 8);
    EXTI->RTSR &= ~RX_PIN;
    EXTI->FTSR |= RX_PIN;
    EXTI->PR = RX_PIN;
    EXTI->IMR |= RX_PIN;
}

void SoftUart_Service(SoftUart *uart)
{
    const uint32_t due = TIM2->SR & TIM2->DIER & (TIM_SR_CC1IF | TIM_SR_CC2IF);
    if (due != 0) {
        TIM2->SR = ~due;
    }
    if ((due & TIM_SR_CC1IF) != 0) {
        SampleRx(uart);
    }
    if ((due & TIM_SR_CC2IF) != 0) {
        AdvanceTx(uart);
    }
    if (uart->rx_step == 0 && (EXTI->PR & RX_PIN) != 0) {
        const uint32_t now = TIM2->CNT;
        EXTI->PR = RX_PIN;
        if (!RxHigh()) {
            EXTI->IMR &= ~RX_PIN;
            uart->rx_byte = 0;
            uart->rx_step = 1;
            TIM2->CCR1 = now + (uart->ticks + 1u) / 2u;
            TIM2->SR = ~TIM_SR_CC1IF;
            TIM2->DIER |= TIM_DIER_CC1IE;
        }
    }
}

bool SoftUart_Read(SoftUart *uart, uint8_t *byte)
{
    const uint16_t tail = uart->rx_tail;
    if (tail == uart->rx_head) {
        return false;
    }
    __DMB();
    *byte = uart->rx[tail];
    __DMB();
    uart->rx_tail = (tail + 1u) & RX_MASK;
    return true;
}

size_t SoftUart_TxSpace(const SoftUart *uart)
{
    return (uart->tx_tail - uart->tx_head - 1u) & TX_MASK;
}

bool SoftUart_Write(SoftUart *uart, const uint8_t *bytes, size_t length)
{
    if (length == 0 || length > SoftUart_TxSpace(uart)) {
        return false;
    }
    uint16_t head = uart->tx_head;
    for (size_t i = 0; i < length; ++i) {
        uart->tx[head] = bytes[i];
        head = (head + 1u) & TX_MASK;
    }

    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    __DMB();
    uart->tx_head = head;
    if (!uart->tx_active) {
        uart->tx_active = true;
        TIM2->CCR2 = TIM2->CNT + uart->ticks;
        TIM2->SR = ~TIM_SR_CC2IF;
        TIM2->DIER |= TIM_DIER_CC2IE;
    }
    __set_PRIMASK(primask);
    return true;
}
