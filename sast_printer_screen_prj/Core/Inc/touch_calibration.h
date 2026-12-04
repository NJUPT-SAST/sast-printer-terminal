#ifndef TOUCH_CALIBRATION_H
#define TOUCH_CALIBRATION_H

#include "xpt2046.h"

typedef struct
{
    int32_t x;
    int32_t y;
} ScreenPoint;

typedef struct
{
    Xpt2046Point origin;
    ScreenPoint screen[3];
    int32_t dx1;
    int32_t dy1;
    int32_t dx2;
    int32_t dy2;
    int32_t determinant;
} TouchCalibration;

bool TouchCalibration_Set(TouchCalibration *calibration, const Xpt2046Point raw[3],
                          const ScreenPoint screen[3]);
ScreenPoint TouchCalibration_Map(const TouchCalibration *calibration, Xpt2046Point raw);

#endif
