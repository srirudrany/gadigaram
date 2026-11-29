/*
 * GADIGARAM OS — Retrofuturistic Full-Screen Analog Watch OS
 * Hardware: Waveshare ESP32-S3-Touch-AMOLED-2.06 (410x502 CO5300 + FT3168 + AXP2101 + PCF85063 + ES8311 + 32GB SD)
 * Controls: Pure Touch (No Swipes), Centerpiece Analog Dial + Molded Corner Shortcuts,
 *           Stopwatch / Timer / Alarm Suite, Touch-to-Wake, 5-Second Autosleep (Analog AOD), Sub-Menu PIN (7262)
 */

#include <Arduino.h>
#include <lvgl.h>
#include "gadigaram_theme.h"
#include "hw_manager.h"
#include "audio_engine.h"
#include "ui_sleep.h"
#include "ui_lock.h"
#include "ui_watch.h"
#include "ui_ctrl.h"
#include "ui_music.h"
#include "ui_gemini.h"
#include "ui_calc.h"
#include "ui_chrono.h"

#define AUTOSLEEP_TIMEOUT_MS 5000UL

static lv_obj_t *s_screens[8] = { nullptr };
static ScreenId s_cur_screen = SCR_WATCH;
static bool s_submenu_unlocked = false;

void gadigaram_notify_activity() {
  hw_reset_inactivity();
}

ScreenId gadigaram_current_screen() {
  return s_cur_screen;
}

void gadigaram_switch_screen(ScreenId id) {
  if (id < SCR_SLEEP || id > SCR_CHRONO || !s_screens[id]) return;

  if (s_cur_screen == SCR_GEMINI && id != SCR_GEMINI) {
    ui_gemini_on_leave();
  }

  // Unlock submenu session whenever PIN succeeds from SCR_LOCK
  if (s_cur_screen == SCR_LOCK && id != SCR_LOCK && id != SCR_WATCH && id != SCR_SLEEP) {
    s_submenu_unlocked = true;
  }

  ScreenId prev = s_cur_screen;
  s_cur_screen = id;

  // Fluid watchOS-style directional screen transitions
  if (id == SCR_SLEEP) {
    lv_screen_load(s_screens[id]);
  } else if (prev == SCR_SLEEP && id == SCR_WATCH) {
    lv_screen_load_anim(s_screens[id], LV_SCR_LOAD_ANIM_FADE_IN, 160, 0, false);
    ui_watch_trigger_wake_anim();
  } else if (id == SCR_WATCH) {
    // Returning home slides smoothly back from the left
    lv_screen_load_anim(s_screens[id], LV_SCR_LOAD_ANIM_MOVE_RIGHT, 190, 0, false);
  } else if (id == SCR_LOCK) {
    // Passcode sheet rises smoothly from bottom like iOS/watchOS
    lv_screen_load_anim(s_screens[id], LV_SCR_LOAD_ANIM_OVER_TOP, 190, 0, false);
  } else {
    // Entering an app glides smoothly in from the right
    lv_screen_load_anim(s_screens[id], LV_SCR_LOAD_ANIM_MOVE_LEFT, 190, 0, false);
  }
  hw_reset_inactivity();
}

void gadigaram_open_submenu(ScreenId target) {
  if (s_submenu_unlocked) {
    gadigaram_switch_screen(target);
  } else {
    ui_lock_set_target(target);
    ui_lock_reset();
    gadigaram_switch_screen(SCR_LOCK);
  }
}

static void enter_sleep_mode() {
  if (hw_is_sleeping()) return;
  // Re-lock sub-menus on sleep so opening any sub-menu after wake requires PIN 7262
  s_submenu_unlocked = false;
  audio_on_sleep();
  ui_gemini_on_leave();
  ui_sleep_update(hw_get_time());
  s_cur_screen = SCR_SLEEP;
  lv_screen_load(s_screens[SCR_SLEEP]);
  lv_timer_handler();
  hw_flush_display();
  hw_enter_sleep_power();
}

static void wake_from_sleep() {
  hw_exit_sleep_power();
  gadigaram_switch_screen(SCR_WATCH);
}

void setup() {
  if (!hw_init()) {
    while (true) delay(1000);
  }

  audio_init();
  hw_start_ntp_sync_async();

  // Build all 8 screens once in PSRAM for instant, zero-stutter switching
  s_screens[SCR_SLEEP]  = ui_sleep_create();
  s_screens[SCR_LOCK]   = ui_lock_create();
  s_screens[SCR_WATCH]  = ui_watch_create();
  s_screens[SCR_CTRL]   = ui_ctrl_create();
  s_screens[SCR_MUSIC]  = ui_music_create();
  s_screens[SCR_GEMINI] = ui_gemini_create();
  s_screens[SCR_CALC]   = ui_calc_create();
  s_screens[SCR_CHRONO] = ui_chrono_create();

  GadTime t = hw_get_time();
  GadPowerInfo pwr = hw_get_power();
  ui_sleep_update(t);
  ui_watch_update(t, pwr);

  s_submenu_unlocked = false;
  s_cur_screen = SCR_WATCH;
  lv_screen_load(s_screens[SCR_WATCH]);
  lv_timer_handler();
  hw_flush_display();
  hw_reset_inactivity();
  Serial.println("[OS] Gadigaram UI ready");
}

void loop() {
  hw_tick();
  lv_timer_handler();

  GadTime now_t = hw_get_time();

  // Background timer & alarm engine (runs even during sleep and wakes watch on alert!)
  if (chrono_background_tick(now_t)) {
    if (hw_is_sleeping()) {
      hw_exit_sleep_power();
    }
    s_submenu_unlocked = true;
    gadigaram_switch_screen(SCR_CHRONO);
  }

  // Always-on background essentials chimes (run even when display is off/asleep!)
  uint8_t bg_alert = hw_consume_bg_alert();
  if (bg_alert == 1) {
    // Classic vintage hourly Sonnerie double-chime
    audio_play_ui_chime(880, 90);
    delay(70);
    audio_play_ui_chime(1174, 120);
  } else if (bg_alert == 2) {
    // Gentle 45-minute Move / Stand-Up reminder
    audio_play_ui_chime(660, 100);
    delay(80);
    audio_play_ui_chime(880, 110);
  } else if (bg_alert == 3) {
    // Low-battery guard alert (<= 15%)
    audio_play_ui_chime(440, 150);
    delay(90);
    audio_play_ui_chime(330, 180);
  }

  // Touch-to-wake handling
  if (hw_consume_wake_event()) {
    wake_from_sleep();
  }

  // Physical side buttons
  if (hw_consume_pwr_short_press()) {
    if (hw_is_sleeping()) wake_from_sleep();
    else enter_sleep_mode();
  }
  if (hw_consume_boot_press()) {
    if (hw_is_sleeping()) wake_from_sleep();
    else gadigaram_switch_screen(SCR_WATCH);
  }

  // 5-second autosleep after touch inactivity
  if (!hw_is_sleeping() && (millis() - hw_last_touch_ms() >= AUTOSLEEP_TIMEOUT_MS)) {
    enter_sleep_mode();
  }

  // Update active screen only
  if (hw_is_sleeping()) {
    ui_sleep_update(now_t);
  } else if (s_cur_screen == SCR_WATCH) {
    ui_watch_update(now_t, hw_get_power());
  } else if (s_cur_screen == SCR_CTRL) {
    ui_ctrl_update();
  } else if (s_cur_screen == SCR_MUSIC) {
    ui_music_update();
  } else if (s_cur_screen == SCR_GEMINI) {
    ui_gemini_update();
  } else if (s_cur_screen == SCR_CHRONO) {
    ui_chrono_update();
  }

  hw_flush_display();
  delay(hw_is_sleeping() ? 40 : 8);
}
