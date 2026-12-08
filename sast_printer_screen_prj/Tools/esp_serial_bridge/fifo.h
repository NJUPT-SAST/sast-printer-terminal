#ifndef ESP_SERIAL_BRIDGE_FIFO_H
#define ESP_SERIAL_BRIDGE_FIFO_H

#include <stdbool.h>
#include <stdint.h>

enum { FIFO_CAPACITY = 1024 };

typedef struct {
    uint8_t bytes[FIFO_CAPACITY];
    uint16_t head;
    uint16_t tail;
} Fifo;

static inline bool FifoPush(Fifo *fifo, uint8_t byte)
{
    const uint16_t next = (fifo->head + 1u) & (FIFO_CAPACITY - 1u);
    if (next == fifo->tail) {
        return false;
    }
    fifo->bytes[fifo->head] = byte;
    fifo->head = next;
    return true;
}

static inline bool FifoPop(Fifo *fifo, uint8_t *byte)
{
    if (fifo->head == fifo->tail) {
        return false;
    }
    *byte = fifo->bytes[fifo->tail];
    fifo->tail = (fifo->tail + 1u) & (FIFO_CAPACITY - 1u);
    return true;
}

#endif
