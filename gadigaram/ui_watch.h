#pragma once

#include <lvgl.h>
#include "hw_manager.h"

lv_obj_t *ui_watch_create();
void ui_watch_update(const GadTime &t, const GadPowerInfo &pwr);
