#ifndef TOUCH_CALIBRATION_STORE_H
#define TOUCH_CALIBRATION_STORE_H

#include "xpt2046.h"

enum { TOUCH_CALIBRATION_POINT_COUNT = 5 };

bool TouchCalibrationStore_Load(Xpt2046Point points[TOUCH_CALIBRATION_POINT_COUNT]);
bool TouchCalibrationStore_Save(const Xpt2046Point points[TOUCH_CALIBRATION_POINT_COUNT]);

#endif
