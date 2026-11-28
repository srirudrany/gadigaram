#pragma once

#include <lvgl.h>
#include "gadigaram_theme.h"

lv_obj_t *ui_lock_create();
void ui_lock_reset();
void ui_lock_set_target(ScreenId target);
