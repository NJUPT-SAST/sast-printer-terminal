#ifndef SOFT_UART_H
#define SOFT_UART_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { SOFT_UART_BAUD = 38400, SOFT_UART_RX_CAPACITY = 512, SOFT_UART_TX_CAPACITY = 128 };

/* PB13 TX and PB14 RX, using TIM2 and EXTI14. */
typedef struct {
    uint8_t rx[SOFT_UART_RX_CAPACITY], tx[SOFT_UART_TX_CAPACITY];
    volatile uint16_t rx_head, rx_tail, tx_head, tx_tail;
    volatile uint32_t rx_errors, rx_overflow, tx_errors;
    uint32_t ticks;
    uint16_t tx_word;
    uint8_t tx_bits, rx_step, rx_byte;
    bool tx_active;
} SoftUart;

void SoftUart_Init(SoftUart *uart, uint32_t timer_hz);
void SoftUart_Service(SoftUart *uart);
bool SoftUart_Read(SoftUart *uart, uint8_t *byte);
bool SoftUart_Write(SoftUart *uart, const uint8_t *bytes, size_t length);
size_t SoftUart_TxSpace(const SoftUart *uart);

#endif
