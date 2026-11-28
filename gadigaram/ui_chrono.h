#pragma once

#include <lvgl.h>
#include "hw_manager.h"

lv_obj_t *ui_chrono_create();
void ui_chrono_update();

// Background tick called from main loop (even when on Watch Face or asleep)
// Returns true if a Timer or Alarm just triggered!
bool chrono_background_tick(const GadTime &t);

bool chrono_has_active_timer_or_alarm();
