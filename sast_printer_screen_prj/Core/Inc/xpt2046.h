#ifndef XPT2046_H
#define XPT2046_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    bool (*transfer)(const uint8_t tx[3], uint8_t rx[3]);
    bool (*pen_down)(void);
} Xpt2046Bus;

typedef struct
{
    uint16_t x;
    uint16_t y;
} Xpt2046Point;

typedef enum
{
    XPT2046_DISABLED,
    XPT2046_RELEASED,
    XPT2046_PRESSED,
    XPT2046_IO_ERROR,
} Xpt2046State;

Xpt2046State Xpt2046_Read(const Xpt2046Bus *bus, Xpt2046Point *point);

#endif
