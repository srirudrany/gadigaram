#pragma once

#include <Arduino.h>
#include <lvgl.h>
#include "gadigaram_theme.h"

struct GadTime {
  uint16_t year;
  uint8_t month;
  uint8_t day;
  uint8_t hour;
  uint8_t minute;
  uint8_t second;
  uint8_t weekday; // 0=SUN .. 6=SAT
};

struct GadConfig {
  char wifi_ssid[64];
  char wifi_pass[64];
  char gemini_api_key[128];
  bool has_wifi;
  bool has_gemini;
};

struct GadPowerInfo {
  int battery_percent;
  int battery_mv;
  bool charging;
  bool vbus_in;
};

// Initialize display, touch, PMIC, RTC, SD card, NVS security, and LVGL
bool hw_init();

// Periodic hardware tick (polls AXP2101 PWR button, BOOT button, battery telemetry)
void hw_tick();

// Flush LVGL framebuffer to CO5300 AMOLED
void hw_flush_display();

// Display brightness & smooth OLED sleep/wake fades
void hw_set_brightness(uint8_t level);
uint8_t hw_get_brightness();
void hw_fade_brightness(uint8_t from_lvl, uint8_t to_lvl, uint16_t duration_ms);
void hw_enter_sleep_power();
void hw_exit_sleep_power();
bool hw_is_sleeping();
void hw_set_sleeping(bool sleeping);

// Touch-to-wake and 5-second inactivity tracking
uint32_t hw_last_touch_ms();
void hw_reset_inactivity();
bool hw_consume_wake_event();

// RTC time & NTP internet sync
GadTime hw_get_time();
void hw_start_ntp_sync_async();
bool hw_time_is_synced();

// Power telemetry
GadPowerInfo hw_get_power();

// SD card status & config
bool hw_sd_mounted();
uint64_t hw_sd_size_mb();
const GadConfig &hw_get_config();

// PIN security (salted SHA-256 in ESP32 NVS)
bool hw_verify_pin(const char *pin);
void hw_set_pin(const char *pin);

// Physical button events (consumed once)
bool hw_consume_pwr_short_press();
bool hw_consume_boot_press();

// Always-on background essentials (QMI8658 hardware pedometer, hourly chime, move alert, low-batt guard)
struct GadActivityInfo {
  uint32_t steps;
  uint32_t goal_steps;
  float distance_km;
  uint32_t calories;
  uint16_t idle_minutes;
  bool imu_ready;
};

GadActivityInfo hw_get_activity();
void hw_reset_steps();
bool hw_get_hourly_chime();
void hw_set_hourly_chime(bool en);
bool hw_get_move_alert();
void hw_set_move_alert(bool en);
// Returns 0=none, 1=hourly chime, 2=move reminder, 3=low battery warning
uint8_t hw_consume_bg_alert();
