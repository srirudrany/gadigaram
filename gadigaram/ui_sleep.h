#pragma once

#include <lvgl.h>
#include "hw_manager.h"

lv_obj_t *ui_sleep_create();
void ui_sleep_update(const GadTime &t);
