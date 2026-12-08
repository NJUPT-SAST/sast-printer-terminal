#ifndef PRINTER_PREVIEW_LV_CONF_H
#define PRINTER_PREVIEW_LV_CONF_H

#include "../../Core/Inc/lv_conf.h"

#undef LV_ASSERT_HANDLER_INCLUDE
#undef LV_ASSERT_HANDLER
#define LV_ASSERT_HANDLER_INCLUDE <stdlib.h>
#define LV_ASSERT_HANDLER abort();
#undef LV_USE_OS
#define LV_USE_OS LV_OS_WINDOWS
#undef LV_MEM_SIZE
#define LV_MEM_SIZE (256 * 1024U)
#define LV_USE_WINDOWS 1

#endif
