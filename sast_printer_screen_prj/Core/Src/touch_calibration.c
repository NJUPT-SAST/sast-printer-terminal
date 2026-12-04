#include "touch_calibration.h"

bool TouchCalibration_Set(TouchCalibration *calibration, const Xpt2046Point raw[3],
                          const ScreenPoint screen[3])
{
    const int32_t dx1 = (int32_t)raw[1].x - raw[0].x;
    const int32_t dy1 = (int32_t)raw[1].y - raw[0].y;
    const int32_t dx2 = (int32_t)raw[2].x - raw[0].x;
    const int32_t dy2 = (int32_t)raw[2].y - raw[0].y;
    const int32_t determinant = dx1 * dy2 - dy1 * dx2;
    /* Reject repeated touches or nearly collinear calibration points. */
    if (determinant > -50000 && determinant < 50000)
    {
        return false;
    }

    *calibration = (TouchCalibration){
        .origin = raw[0],
        .screen = {screen[0], screen[1], screen[2]},
        .dx1 = dx1,
        .dy1 = dy1,
        .dx2 = dx2,
        .dy2 = dy2,
        .determinant = determinant,
    };
    return true;
}

ScreenPoint TouchCalibration_Map(const TouchCalibration *calibration, Xpt2046Point raw)
{
    const int32_t dx = (int32_t)raw.x - calibration->origin.x;
    const int32_t dy = (int32_t)raw.y - calibration->origin.y;
    const int64_t u = dx * calibration->dy2 - dy * calibration->dx2;
    const int64_t v = calibration->dx1 * dy - calibration->dy1 * dx;
    const ScreenPoint *screen = calibration->screen;
    return (ScreenPoint){
        .x = screen[0].x + (int32_t)((u * (screen[1].x - screen[0].x)
                                    + v * (screen[2].x - screen[0].x)) / calibration->determinant),
        .y = screen[0].y + (int32_t)((u * (screen[1].y - screen[0].y)
                                    + v * (screen[2].y - screen[0].y)) / calibration->determinant),
    };
}
