#ifndef TOUCH_BOARD_H
#define TOUCH_BOARD_H

#include "xpt2046.h"

/* Set TOUCH_HW_SPI_HANDLE to the verified CubeMX SPI handle, if used. */
const Xpt2046Bus *TouchBoard_GetBus(void);

#endif
