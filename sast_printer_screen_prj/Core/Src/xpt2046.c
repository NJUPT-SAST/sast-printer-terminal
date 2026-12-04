#include "xpt2046.h"
#include <stddef.h>

enum
{
    XPT_READ_X = 0xd0,
    XPT_READ_Y = 0x90,
    XPT_READ_Z1 = 0xb0,
    XPT_READ_Z2 = 0xc0,
    XPT_SAMPLE_COUNT = 5,
};

static bool ReadChannel(const Xpt2046Bus *bus, uint8_t command, uint16_t *value)
{
    /* 12-bit differential reads, with PD0 = 0 to restore PENIRQ. */
    const uint8_t tx[3] = {command, 0, 0};
    uint8_t rx[3];

    if (!bus->transfer(tx, rx))
    {
        return false;
    }
    *value = (uint16_t)((((uint32_t)rx[1] << 8) | rx[2]) >> 3) & 0x0fffu;
    return true;
}

static uint16_t Median(uint16_t samples[XPT_SAMPLE_COUNT])
{
    for (size_t i = 1; i < XPT_SAMPLE_COUNT; ++i)
    {
        const uint16_t value = samples[i];
        size_t j = i;
        while (j > 0 && samples[j - 1] > value)
        {
            samples[j] = samples[j - 1];
            --j;
        }
        samples[j] = value;
    }
    return samples[XPT_SAMPLE_COUNT / 2];
}

Xpt2046State Xpt2046_Read(const Xpt2046Bus *bus, Xpt2046Point *point)
{
    *point = (Xpt2046Point){0};
    if (bus == NULL)
    {
        return XPT2046_DISABLED;
    }
    uint16_t z1;
    uint16_t z2;
    /* A conversion with PD0 = 0 also puts the chip in its IRQ-ready state after power-up. */
    if (!ReadChannel(bus, XPT_READ_Z1, &z1) || !ReadChannel(bus, XPT_READ_Z2, &z2))
    {
        return XPT2046_IO_ERROR;
    }
    if ((bus->pen_down != NULL && !bus->pen_down()) || z1 < 64u || z1 > 4031u || z2 <= z1)
    {
        return XPT2046_RELEASED;
    }

    uint16_t xs[XPT_SAMPLE_COUNT];
    uint16_t ys[XPT_SAMPLE_COUNT];
    for (size_t i = 0; i < XPT_SAMPLE_COUNT; ++i)
    {
        if (!ReadChannel(bus, XPT_READ_X, &xs[i]) || !ReadChannel(bus, XPT_READ_Y, &ys[i]))
        {
            return XPT2046_IO_ERROR;
        }
    }
    if (bus->pen_down != NULL && !bus->pen_down())
    {
        return XPT2046_RELEASED;
    }
    point->x = Median(xs);
    point->y = Median(ys);
    return XPT2046_PRESSED;
}
