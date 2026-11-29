#include "hw_manager.h"
#include <Wire.h>
#include <FS.h>
#include <SD_MMC.h>
#include <Preferences.h>
#include <WiFi.h>
#include "pin_config.h"
#include "Arduino_GFX_Library.h"
#include "Arduino_DriveBus_Library.h"
#include "SensorPCF85063.hpp"
#include "SensorQMI8658.hpp"
#include "XPowersLib.h"
#include "HWCDC.h"

HWCDC USBSerial;

// CO5300 QSPI AMOLED with verified col_offset1 = 22
static Arduino_DataBus *s_bus = new Arduino_ESP32QSPI(
  LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);

static Arduino_CO5300 *s_gfx = new Arduino_CO5300(
  s_bus, LCD_RESET, 0 /* rotation */, LCD_WIDTH, LCD_HEIGHT,
  22 /* col_offset1 */, 0, 0, 0);

// FT3168 capacitive touch over I2C
static std::shared_ptr<Arduino_IIC_DriveBus> s_iic_bus =
  std::make_shared<Arduino_HWIIC>(IIC_SDA, IIC_SCL, &Wire);

static void IRAM_ATTR ft3168_isr(void);

static std::unique_ptr<Arduino_IIC> s_touch(
  new Arduino_FT3x68(s_iic_bus, FT3168_DEVICE_ADDRESS,
                     DRIVEBUS_DEFAULT_VALUE, TP_INT, ft3168_isr));

static void IRAM_ATTR ft3168_isr(void) {
  s_touch->IIC_Interrupt_Flag = true;
}

static SensorPCF85063 s_rtc;
static bool s_rtc_ok = false;

static SensorQMI8658 s_imu;
static bool s_imu_ok = false;

static XPowersPMU s_pmu;
static bool s_pmu_ok = false;

// Always-on background essentials state (runs continuously even during sleep!)
static uint32_t s_steps_nvs_base = 0;
static uint32_t s_steps_hw_last = 0;
static uint32_t s_steps_total = 0;
static uint8_t s_steps_day = 0;
static uint32_t s_last_step_move_ms = 0;
static uint32_t s_last_nvs_save_ms = 0;
static uint32_t s_last_imu_poll_ms = 0;
static bool s_hourly_chime_en = true;
static bool s_move_alert_en = true;
static uint8_t s_last_chime_hour = 255;
static bool s_low_batt_warned = false;
static uint8_t s_pending_bg_alert = 0; // 1=hourly, 2=move, 3=lowbatt

static lv_display_t *s_disp = nullptr;
static lv_color_t *s_draw_buf = nullptr;
static bool s_frame_dirty = true;

static volatile bool s_sleeping = false;
static volatile bool s_wake_event = false;
static uint32_t s_last_touch_ms = 0;
static bool s_touch_was_down = false;
static bool s_swallow_until_release = false;

static bool s_sd_ok = false;
static uint64_t s_sd_mb = 0;
static GadConfig s_cfg = {};
static GadPowerInfo s_pwr = { 85, 4050, false, true };

static bool s_pwr_short_evt = false;
static bool s_boot_evt = false;
static bool s_last_boot_state = true;
static uint32_t s_last_pwr_poll_ms = 0;
static volatile bool s_ntp_synced = false;
static volatile bool s_ntp_task_running = false;

static const char *PIN_SALT = "GADIGARAM_V2_SALT_7262";
static const uint8_t PIN_SCHEMA_VER = 2;

#if __has_include("secrets.h")
#include "secrets.h"
#else
#define DEFAULT_PIN        "1234"
#define DEFAULT_WIFI_SSID  ""
#define DEFAULT_WIFI_PASS  ""
#define DEFAULT_GEMINI_KEY ""
#endif

static uint8_t s_user_brightness = 215;

static uint32_t lv_millis_cb(void) {
  return millis();
}

static void lv_disp_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
  LV_UNUSED(area);
  LV_UNUSED(px_map);
  s_frame_dirty = true;
  lv_disp_flush_ready(disp);
}

// CO5300 requires even start coords and odd end coords
static void lv_rounder_cb(lv_event_t *e) {
  lv_area_t *area = (lv_area_t *)lv_event_get_param(e);
  area->x1 = (area->x1 >> 1) << 1;
  area->y1 = (area->y1 >> 1) << 1;
  area->x2 = ((area->x2 >> 1) << 1) + 1;
  area->y2 = ((area->y2 >> 1) << 1) + 1;
}

static void lv_touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data) {
  LV_UNUSED(indev);

  int32_t fingers = s_touch->IIC_Read_Device_Value(
    s_touch->Arduino_IIC_Touch::Value_Information::TOUCH_FINGER_NUMBER);
  bool pressed = (fingers > 0) || s_touch->IIC_Interrupt_Flag;

  if (pressed) {
    s_touch->IIC_Interrupt_Flag = false;
    int32_t tx = s_touch->IIC_Read_Device_Value(
      s_touch->Arduino_IIC_Touch::Value_Information::TOUCH_COORDINATE_X);
    int32_t ty = s_touch->IIC_Read_Device_Value(
      s_touch->Arduino_IIC_Touch::Value_Information::TOUCH_COORDINATE_Y);

    if (tx >= 0 && tx < LCD_WIDTH && ty >= 0 && ty < LCD_HEIGHT) {
      s_last_touch_ms = millis();

      // If sleeping, consume touch strictly as a wake trigger
      if (s_sleeping) {
        s_wake_event = true;
        s_swallow_until_release = true;
        data->state = LV_INDEV_STATE_REL;
        s_touch_was_down = true;
        return;
      }

      if (s_swallow_until_release) {
        data->state = LV_INDEV_STATE_REL;
        s_touch_was_down = true;
        return;
      }

      data->point.x = tx;
      data->point.y = ty;
      data->state = LV_INDEV_STATE_PR;
      s_touch_was_down = true;
      return;
    }
  }

  s_touch_was_down = false;
  s_swallow_until_release = false;
  data->state = LV_INDEV_STATE_REL;
}

// Compact FIPS-180-4 SHA-256 for salted PIN hashing (zero external header dependencies)
static inline uint32_t sha_rotr(uint32_t x, uint32_t n) { return (x >> n) | (x << (32 - n)); }

static void sha256_bytes(const uint8_t *data, size_t len, uint8_t out[32]) {
  static const uint32_t K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
  };
  uint32_t H[8] = {
    0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
    0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19
  };
  uint8_t block[64];
  size_t off = 0;
  uint64_t bitlen = (uint64_t)len * 8ULL;

  auto compress = [&](const uint8_t b[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
      w[i] = ((uint32_t)b[i*4] << 24) | ((uint32_t)b[i*4+1] << 16) | ((uint32_t)b[i*4+2] << 8) | b[i*4+3];
    }
    for (int i = 16; i < 64; i++) {
      uint32_t s0 = sha_rotr(w[i-15], 7) ^ sha_rotr(w[i-15], 18) ^ (w[i-15] >> 3);
      uint32_t s1 = sha_rotr(w[i-2], 17) ^ sha_rotr(w[i-2], 19) ^ (w[i-2] >> 10);
      w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint32_t a=H[0],b0=H[1],c=H[2],d=H[3],e=H[4],f=H[5],g=H[6],h=H[7];
    for (int i = 0; i < 64; i++) {
      uint32_t S1 = sha_rotr(e, 6) ^ sha_rotr(e, 11) ^ sha_rotr(e, 25);
      uint32_t ch = (e & f) ^ ((~e) & g);
      uint32_t t1 = h + S1 + ch + K[i] + w[i];
      uint32_t S0 = sha_rotr(a, 2) ^ sha_rotr(a, 13) ^ sha_rotr(a, 22);
      uint32_t maj = (a & b0) ^ (a & c) ^ (b0 & c);
      uint32_t t2 = S0 + maj;
      h=g; g=f; f=e; e=d+t1; d=c; c=b0; b0=a; a=t1+t2;
    }
    H[0]+=a; H[1]+=b0; H[2]+=c; H[3]+=d; H[4]+=e; H[5]+=f; H[6]+=g; H[7]+=h;
  };

  while (len - off >= 64) { compress(data + off); off += 64; }
  size_t rem = len - off;
  memset(block, 0, 64);
  if (rem) memcpy(block, data + off, rem);
  block[rem] = 0x80;
  if (rem >= 56) { compress(block); memset(block, 0, 64); }
  for (int i = 0; i < 8; i++) block[56 + i] = (uint8_t)(bitlen >> (56 - i * 8));
  compress(block);

  for (int i = 0; i < 8; i++) {
    out[i*4]   = (H[i] >> 24) & 0xFF;
    out[i*4+1] = (H[i] >> 16) & 0xFF;
    out[i*4+2] = (H[i] >> 8) & 0xFF;
    out[i*4+3] = H[i] & 0xFF;
  }
}

static void sha256_salted(const char *pin, char out_hex[65]) {
  String combined = String(PIN_SALT) + String(pin);
  uint8_t hash[32];
  sha256_bytes((const uint8_t *)combined.c_str(), combined.length(), hash);
  for (int i = 0; i < 32; i++) {
    snprintf(out_hex + i * 2, 3, "%02x", hash[i]);
  }
  out_hex[64] = '\0';
}

void hw_set_pin(const char *pin) {
  char hex[65];
  sha256_salted(pin, hex);
  Preferences prefs;
  if (prefs.begin("gadigaram", false)) {
    prefs.putString("pin_hash", hex);
    prefs.end();
  }
}

bool hw_verify_pin(const char *pin) {
  Preferences prefs;
  String stored = "";
  if (prefs.begin("gadigaram", true)) {
    stored = prefs.getString("pin_hash", "");
    prefs.end();
  }
  if (stored.length() != 64) {
    hw_set_pin(DEFAULT_PIN);
    char def_hex[65];
    sha256_salted(DEFAULT_PIN, def_hex);
    stored = String(def_hex);
  }
  char entered_hex[65];
  sha256_salted(pin, entered_hex);
  return stored.equalsIgnoreCase(entered_hex);
}

static void parse_sd_config() {
  memset(&s_cfg, 0, sizeof(s_cfg));
  // Load built-in Gadigaram defaults first
  strncpy(s_cfg.wifi_ssid, DEFAULT_WIFI_SSID, sizeof(s_cfg.wifi_ssid) - 1);
  strncpy(s_cfg.wifi_pass, DEFAULT_WIFI_PASS, sizeof(s_cfg.wifi_pass) - 1);
  strncpy(s_cfg.gemini_api_key, DEFAULT_GEMINI_KEY, sizeof(s_cfg.gemini_api_key) - 1);
  s_cfg.has_wifi = (strlen(s_cfg.wifi_ssid) > 0);
  s_cfg.has_gemini = (strlen(s_cfg.gemini_api_key) > 0);

  if (!s_sd_ok) return;

  File f = SD_MMC.open("/gadigaram.cfg", FILE_READ);
  if (!f) return;

  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    if (line.length() == 0 || line.startsWith("#")) continue;
    int eq = line.indexOf('=');
    if (eq <= 0) continue;
    String key = line.substring(0, eq);
    String val = line.substring(eq + 1);
    key.trim();
    val.trim();

    if (key.equalsIgnoreCase("WIFI_SSID")) {
      strncpy(s_cfg.wifi_ssid, val.c_str(), sizeof(s_cfg.wifi_ssid) - 1);
    } else if (key.equalsIgnoreCase("WIFI_PASS")) {
      strncpy(s_cfg.wifi_pass, val.c_str(), sizeof(s_cfg.wifi_pass) - 1);
    } else if (key.equalsIgnoreCase("GEMINI_API_KEY")) {
      strncpy(s_cfg.gemini_api_key, val.c_str(), sizeof(s_cfg.gemini_api_key) - 1);
    } else if (key.equalsIgnoreCase("PIN") && val.length() == 4) {
      hw_set_pin(val.c_str());
    }
  }
  f.close();
  s_cfg.has_wifi = (strlen(s_cfg.wifi_ssid) > 0);
  s_cfg.has_gemini = (strlen(s_cfg.gemini_api_key) > 0);
}

static uint8_t calc_weekday(int y, int m, int d) {
  // Sakamoto's algorithm: 0=SUN .. 6=SAT
  static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  if (m < 3) y -= 1;
  return (uint8_t)((y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7);
}

static void init_rtc_compile_time_if_needed() {
  if (!s_rtc_ok) return;
  RTC_DateTime dt = s_rtc.getDateTime();
  if (dt.getYear() >= 2025 && dt.getYear() <= 2099 && dt.getMonth() >= 1 && dt.getMonth() <= 12) {
    return;
  }
  // Parse __DATE__ ("Nov 28 2026") and __TIME__ ("07:20:00")
  const char *months = "JanFebMarAprMayJunJulAugSepOctNovDec";
  char mstr[4] = {0};
  int day = 28, year = 2026, hh = 10, mm = 9, ss = 0;
  sscanf(__DATE__, "%3s %d %d", mstr, &day, &year);
  sscanf(__TIME__, "%d:%d:%d", &hh, &mm, &ss);
  const char *p = strstr(months, mstr);
  int month = p ? ((p - months) / 3 + 1) : 11;
  s_rtc.setDateTime(year, month, day, hh, mm, ss);
}

bool hw_init() {
  USBSerial.begin(115200);
  delay(80);
  USBSerial.println("\n=== GADIGARAM OS BOOT ===");

  pinMode(0, INPUT_PULLUP); // BOOT button

  // 1. Display
  if (!s_gfx->begin()) {
    USBSerial.println("[HW] CO5300 display init failed!");
  }
  s_gfx->fillScreen(RGB565_BLACK);
  s_gfx->setBrightness(215);

  // 2. Shared I2C Bus
  Wire.begin(IIC_SDA, IIC_SCL);
  Wire.setClock(400000);

  // 3. Touch Controller (FT3168)
  for (int tries = 0; tries < 5; tries++) {
    if (s_touch->begin()) {
      s_touch->IIC_Write_Device_State(
        s_touch->Arduino_IIC_Touch::Device::TOUCH_POWER_MODE,
        s_touch->Arduino_IIC_Touch::Device_Mode::TOUCH_POWER_MONITOR);
      USBSerial.println("[HW] FT3168 touch ready");
      break;
    }
    delay(150);
  }

  // 4. PMIC (AXP2101) - NOTE: never touch GPIO35 (octal PSRAM DQS!)
  if (s_pmu.begin(Wire, AXP2101_SLAVE_ADDRESS, IIC_SDA, IIC_SCL)) {
    s_pmu_ok = true;
    s_pmu.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
    s_pmu.setChargeTargetVoltage(XPOWERS_AXP2101_CHG_VOL_4V2);
    s_pmu.clearIrqStatus();
    s_pmu.enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ);
    s_pmu.enableBattDetection();
    s_pmu.enableVbusVoltageMeasure();
    s_pmu.enableBattVoltageMeasure();
    s_pmu.enableSystemVoltageMeasure();
    USBSerial.println("[HW] AXP2101 PMIC ready");
  } else {
    USBSerial.println("[HW] AXP2101 PMIC not detected");
  }

  // 5. RTC (PCF85063)
  if (s_rtc.begin(Wire, IIC_SDA, IIC_SCL)) {
    s_rtc_ok = true;
    init_rtc_compile_time_if_needed();
    USBSerial.println("[HW] PCF85063 RTC ready");
  } else {
    USBSerial.println("[HW] PCF85063 RTC not detected");
  }

  // 5b. 6-Axis IMU + Always-On Hardware Pedometer (QMI8658)
  if (s_imu.begin(Wire, QMI8658_L_SLAVE_ADDRESS, IIC_SDA, IIC_SCL) ||
      s_imu.begin(Wire, QMI8658_H_SLAVE_ADDRESS, IIC_SDA, IIC_SCL)) {
    s_imu_ok = true;
    s_imu.configAccelerometer(SensorQMI8658::ACC_RANGE_4G,
                              SensorQMI8658::ACC_ODR_125Hz,
                              SensorQMI8658::LPF_MODE_0);
    s_imu.enableAccelerometer();
    // Wrist-tuned hardware step detector (counts continuously in silicon even during sleep!)
    s_imu.configPedometer(0x0032, 0x00CC, 0x0066, 0x00C8, 0x14, 0x04, 0x00, 0x02);
    s_imu.enablePedometer();
    USBSerial.println("[HW] QMI8658 IMU + Hardware Pedometer ready");
  } else {
    USBSerial.println("[HW] QMI8658 IMU not detected");
  }

  // Restore today's persisted steps & always-on essential preferences from NVS
  {
    GadTime boot_t = hw_get_time();
    Preferences ep;
    if (ep.begin("gad_ess", true)) {
      s_hourly_chime_en = ep.getBool("chime", true);
      s_move_alert_en   = ep.getBool("move", true);
      uint8_t saved_day = ep.getUChar("day", boot_t.day);
      if (saved_day == boot_t.day) {
        s_steps_nvs_base = ep.getULong("steps", 0);
      } else {
        s_steps_nvs_base = 0;
      }
      ep.end();
    }
    s_steps_day = boot_t.day;
    s_steps_total = s_steps_nvs_base;
    s_last_step_move_ms = millis();
  }

  // 6. 32GB SD Card (SD_MMC 1-bit mode) + config defaults
  SD_MMC.setPins(SDMMC_CLK, SDMMC_CMD, SDMMC_DATA);
  if (SD_MMC.begin("/sdcard", true)) {
    uint8_t cardType = SD_MMC.cardType();
    if (cardType != CARD_NONE) {
      s_sd_ok = true;
      s_sd_mb = SD_MMC.cardSize() / (1024ULL * 1024ULL);
      USBSerial.printf("[HW] SD Card mounted: %llu MB\n", s_sd_mb);
    }
  } else {
    USBSerial.println("[HW] SD Card mount failed");
  }
  parse_sd_config();

  // 7. Ensure PIN hash (7262) exists in NVS and migrate from v1 if needed
  Preferences prefs;
  if (prefs.begin("gadigaram", false)) {
    uint8_t ver = prefs.getUChar("pin_ver", 0);
    if (ver != PIN_SCHEMA_VER || !prefs.isKey("pin_hash")) {
      prefs.putUChar("pin_ver", PIN_SCHEMA_VER);
      prefs.end();
      hw_set_pin(DEFAULT_PIN);
    } else {
      prefs.end();
    }
  }

  // 8. LVGL v9 + full-screen PSRAM direct framebuffer
  lv_init();
  lv_tick_set_cb(lv_millis_cb);

  uint32_t buf_bytes = (uint32_t)LCD_WIDTH * LCD_HEIGHT * 2;
  s_draw_buf = (lv_color_t *)heap_caps_malloc(buf_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!s_draw_buf) {
    s_draw_buf = (lv_color_t *)heap_caps_malloc(buf_bytes, MALLOC_CAP_8BIT);
  }
  if (!s_draw_buf) {
    USBSerial.println("[HW] FATAL: LVGL framebuffer alloc failed!");
    return false;
  }
  memset(s_draw_buf, 0, buf_bytes);

  s_disp = lv_display_create(LCD_WIDTH, LCD_HEIGHT);
  lv_display_set_flush_cb(s_disp, lv_disp_flush_cb);
  lv_display_set_buffers(s_disp, s_draw_buf, NULL, buf_bytes, LV_DISPLAY_RENDER_MODE_DIRECT);
  lv_display_add_event_cb(s_disp, lv_rounder_cb, LV_EVENT_INVALIDATE_AREA, NULL);

  lv_indev_t *indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, lv_touch_read_cb);

  s_last_touch_ms = millis();
  return true;
}

void hw_tick() {
  uint32_t now = millis();

  // Poll BOOT button (active LOW)
  bool boot_state = digitalRead(0);
  if (s_last_boot_state && !boot_state) {
    s_boot_evt = true;
    s_last_touch_ms = now;
  }
  s_last_boot_state = boot_state;

  // Poll AXP2101 over I2C every 250 ms
  if (s_pmu_ok && (now - s_last_pwr_poll_ms >= 250)) {
    s_last_pwr_poll_ms = now;
    uint32_t status = s_pmu.getIrqStatus();
    if (s_pmu.isPekeyShortPressIrq()) {
      s_pwr_short_evt = true;
      s_last_touch_ms = now;
    }
    if (status) {
      s_pmu.clearIrqStatus();
    }

    s_pwr.vbus_in = s_pmu.isVbusIn();
    s_pwr.charging = s_pmu.isCharging();
    s_pwr.battery_mv = s_pmu.getBattVoltage();
    if (s_pmu.isBatteryConnect()) {
      s_pwr.battery_percent = constrain(s_pmu.getBatteryPercent(), 0, 100);
    } else {
      s_pwr.battery_percent = 100;
    }

    // Always-on Low-Battery Guard (works even during sleep)
    if (!s_pwr.charging && s_pwr.battery_percent <= 15 && !s_low_batt_warned) {
      s_low_batt_warned = true;
      s_pending_bg_alert = 3;
    } else if (s_pwr.charging || s_pwr.battery_percent >= 22) {
      s_low_batt_warned = false;
    }
  }

  // Poll QMI8658 hardware pedometer & always-on essentials every 1000 ms (works even when display is off/asleep!)
  if (now - s_last_imu_poll_ms >= 1000) {
    s_last_imu_poll_ms = now;
    GadTime t = hw_get_time();

    // Midnight auto-reset of daily step counter
    if (t.day != s_steps_day && s_steps_day != 0) {
      s_steps_day = t.day;
      s_steps_nvs_base = 0;
      s_steps_hw_last = 0;
      s_steps_total = 0;
      if (s_imu_ok) s_imu.clearPedometerCounter();
      Preferences ep;
      if (ep.begin("gad_ess", false)) {
        ep.putUChar("day", s_steps_day);
        ep.putULong("steps", 0);
        ep.end();
      }
    }

    if (s_imu_ok) {
      uint32_t hw_steps = s_imu.getPedometerCounter();
      if (hw_steps != s_steps_hw_last) {
        s_steps_hw_last = hw_steps;
        s_steps_total = s_steps_nvs_base + hw_steps;
        s_last_step_move_ms = now;
      }
      // Persist steps to NVS every 30s when changed
      if (now - s_last_nvs_save_ms >= 30000) {
        s_last_nvs_save_ms = now;
        Preferences ep;
        if (ep.begin("gad_ess", false)) {
          ep.putUChar("day", s_steps_day);
          ep.putULong("steps", s_steps_total);
          ep.end();
        }
      }
    }

    // Always-on Hourly Chime (vintage watch Sonnerie, 08:00 - 22:00)
    if (s_hourly_chime_en && t.minute == 0 && t.second <= 2 && t.hour >= 8 && t.hour <= 22) {
      if (t.hour != s_last_chime_hour) {
        s_last_chime_hour = t.hour;
        if (s_pending_bg_alert == 0) s_pending_bg_alert = 1;
      }
    }

    // Always-on Sedentary / Move Reminder (45 min without steps, 09:00 - 21:00)
    if (s_move_alert_en && t.hour >= 9 && t.hour <= 21) {
      uint32_t idle_min = (now - s_last_step_move_ms) / 60000UL;
      if (idle_min >= 45) {
        s_last_step_move_ms = now; // reset timer for next 45-min window
        if (s_pending_bg_alert == 0) s_pending_bg_alert = 2;
      }
    }
  }
}

void hw_flush_display() {
  if (s_frame_dirty && s_draw_buf) {
    s_frame_dirty = false;
    s_gfx->draw16bitRGBBitmap(0, 0, (uint16_t *)s_draw_buf, LCD_WIDTH, LCD_HEIGHT);
  }
}

void hw_set_brightness(uint8_t level) {
  s_user_brightness = constrain(level, 30, 255);
  if (!s_sleeping) {
    s_gfx->setBrightness(s_user_brightness);
  }
}

uint8_t hw_get_brightness() {
  return s_user_brightness;
}

void hw_fade_brightness(uint8_t from_lvl, uint8_t to_lvl, uint16_t duration_ms) {
  const int steps = 12;
  uint16_t step_ms = max((uint16_t)4, (uint16_t)(duration_ms / steps));
  for (int i = 1; i <= steps; i++) {
    float t = (float)i / (float)steps;
    // Cubic ease-out for Apple-like natural OLED dimming/swelling
    float e = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    uint8_t lvl = (uint8_t)roundf(from_lvl + (to_lvl - from_lvl) * e);
    s_gfx->setBrightness(lvl);
    delay(step_ms);
  }
}

void hw_enter_sleep_power() {
  s_sleeping = true;
  // Silky cubic ease-out OLED dim to Always-On brightness
  hw_fade_brightness(s_user_brightness, 32, 180);
  // Turn off speaker amp & WiFi to save power (unless initial NTP sync is in progress)
  digitalWrite(46, LOW);
  if (!s_ntp_task_running && WiFi.getMode() != WIFI_OFF) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  }
  // Drop CPU clock to 80 MHz during sleep
  setCpuFrequencyMhz(80);
}

void hw_exit_sleep_power() {
  setCpuFrequencyMhz(240);
  s_sleeping = false;
  s_last_touch_ms = millis();
  // Silky cubic ease-out OLED wake swell
  hw_fade_brightness(32, s_user_brightness, 150);
}

bool hw_is_sleeping() {
  return s_sleeping;
}

void hw_set_sleeping(bool sleeping) {
  s_sleeping = sleeping;
}

uint32_t hw_last_touch_ms() {
  return s_last_touch_ms;
}

void hw_reset_inactivity() {
  s_last_touch_ms = millis();
}

bool hw_consume_wake_event() {
  if (s_wake_event) {
    s_wake_event = false;
    return true;
  }
  return false;
}

static void ntp_sync_task(void *param) {
  LV_UNUSED(param);
  if (!s_cfg.has_wifi) {
    s_ntp_task_running = false;
    vTaskDelete(NULL);
    return;
  }

  USBSerial.printf("[NTP] Connecting to Wi-Fi: %s\n", s_cfg.wifi_ssid);
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(s_cfg.wifi_ssid, s_cfg.wifi_pass);
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && (millis() - t0) < 10000) {
      vTaskDelay(pdMS_TO_TICKS(200));
    }
  }

  if (WiFi.status() == WL_CONNECTED) {
    USBSerial.println("[NTP] Wi-Fi connected, syncing IST (UTC+5:30)...");
    configTime(19800, 0, "pool.ntp.org", "time.google.com", "time.nist.gov");
    struct tm timeinfo;
    if (getLocalTime(&timeinfo, 6000)) {
      uint16_t yr = timeinfo.tm_year + 1900;
      uint8_t mo = timeinfo.tm_mon + 1;
      uint8_t dy = timeinfo.tm_mday;
      uint8_t hr = timeinfo.tm_hour;
      uint8_t mn = timeinfo.tm_min;
      uint8_t sc = timeinfo.tm_sec;
      if (s_rtc_ok) {
        s_rtc.setDateTime(yr, mo, dy, hr, mn, sc);
      }
      s_ntp_synced = true;
      USBSerial.printf("[NTP] RTC synced: %04u-%02u-%02u %02u:%02u:%02u\n", yr, mo, dy, hr, mn, sc);
    } else {
      USBSerial.println("[NTP] Time sync timeout");
    }
  } else {
    USBSerial.println("[NTP] Wi-Fi connect failed");
  }

  s_ntp_task_running = false;
  if (s_sleeping && WiFi.getMode() != WIFI_OFF) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  }
  vTaskDelete(NULL);
}

void hw_start_ntp_sync_async() {
  if (s_ntp_task_running || !s_cfg.has_wifi) return;
  s_ntp_task_running = true;
  xTaskCreatePinnedToCore(ntp_sync_task, "gad_ntp", 6144, NULL, 1, NULL, 0);
}

bool hw_time_is_synced() {
  return s_ntp_synced;
}

GadTime hw_get_time() {
  GadTime t = { 2026, 11, 28, 10, 9, 0, 6 };
  if (s_rtc_ok) {
    RTC_DateTime dt = s_rtc.getDateTime();
    t.year = dt.getYear();
    t.month = dt.getMonth();
    t.day = dt.getDay();
    t.hour = dt.getHour();
    t.minute = dt.getMinute();
    t.second = dt.getSecond();
    t.weekday = calc_weekday(t.year, t.month, t.day);
  } else {
    uint32_t s = millis() / 1000;
    t.second = s % 60;
    t.minute = (9 + (s / 60)) % 60;
    t.hour = (10 + (s / 3600)) % 24;
  }
  return t;
}

GadPowerInfo hw_get_power() {
  return s_pwr;
}

bool hw_sd_mounted() {
  return s_sd_ok;
}

uint64_t hw_sd_size_mb() {
  return s_sd_mb;
}

const GadConfig &hw_get_config() {
  return s_cfg;
}

bool hw_consume_pwr_short_press() {
  if (s_pwr_short_evt) {
    s_pwr_short_evt = false;
    return true;
  }
  return false;
}

bool hw_consume_boot_press() {
  if (s_boot_evt) {
    s_boot_evt = false;
    return true;
  }
  return false;
}

GadActivityInfo hw_get_activity() {
  GadActivityInfo info;
  info.steps = s_steps_total;
  info.goal_steps = 8000;
  info.distance_km = (float)s_steps_total * 0.00074f; // ~0.74 m average stride
  info.calories = (uint32_t)((float)s_steps_total * 0.042f);
  info.idle_minutes = (uint16_t)((millis() - s_last_step_move_ms) / 60000UL);
  info.imu_ready = s_imu_ok;
  return info;
}

void hw_reset_steps() {
  s_steps_nvs_base = 0;
  s_steps_hw_last = 0;
  s_steps_total = 0;
  s_last_step_move_ms = millis();
  if (s_imu_ok) s_imu.clearPedometerCounter();
  Preferences ep;
  if (ep.begin("gad_ess", false)) {
    ep.putULong("steps", 0);
    ep.end();
  }
}

bool hw_get_hourly_chime() { return s_hourly_chime_en; }

void hw_set_hourly_chime(bool en) {
  s_hourly_chime_en = en;
  Preferences ep;
  if (ep.begin("gad_ess", false)) {
    ep.putBool("chime", en);
    ep.end();
  }
}

bool hw_get_move_alert() { return s_move_alert_en; }

void hw_set_move_alert(bool en) {
  s_move_alert_en = en;
  s_last_step_move_ms = millis();
  Preferences ep;
  if (ep.begin("gad_ess", false)) {
    ep.putBool("move", en);
    ep.end();
  }
}

uint8_t hw_consume_bg_alert() {
  uint8_t a = s_pending_bg_alert;
  s_pending_bg_alert = 0;
  return a;
}
