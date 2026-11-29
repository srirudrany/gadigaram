#include "ui_ctrl.h"
#include "gadigaram_theme.h"
#include "hw_manager.h"
#include "audio_engine.h"
#include <WiFi.h>
#include "esp_bt.h"

static lv_obj_t *s_scr = nullptr;

static lv_obj_t *s_wifi_tile = nullptr;
static lv_obj_t *s_wifi_sub = nullptr;
static lv_obj_t *s_bt_tile = nullptr;
static lv_obj_t *s_bt_sub = nullptr;
static lv_obj_t *s_aud_tile = nullptr;
static lv_obj_t *s_aud_sub = nullptr;
static lv_obj_t *s_pwr_sub = nullptr;

static lv_obj_t *s_bri_slider = nullptr;
static lv_obj_t *s_bri_val = nullptr;
static lv_obj_t *s_vol_slider = nullptr;
static lv_obj_t *s_vol_val = nullptr;

static bool s_wifi_en = false;
static bool s_bt_en = false;
static bool s_muted = false;
static int s_saved_vol = 72;
static uint32_t s_last_upd_ms = 0;

static void style_toggle_tile(lv_obj_t *tile, bool active, uint32_t active_col) {
  if (!tile) return;
  lv_obj_set_style_bg_color(tile, active ? lv_color_hex(0x26221C) : LV_COL_SLATE, 0);
  lv_obj_set_style_border_color(tile, active ? lv_color_hex(active_col) : LV_COL_BORDER, 0);
  lv_obj_set_style_border_width(tile, active ? 2 : 1, 0);
}

static void wifi_tile_cb(lv_event_t *) {
  gadigaram_notify_activity();
  s_wifi_en = !s_wifi_en;
  const GadConfig &cfg = hw_get_config();
  if (s_wifi_en && cfg.has_wifi) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(cfg.wifi_ssid, cfg.wifi_pass);
    lv_label_set_text(s_wifi_sub, "CONNECTING...");
    hw_start_ntp_sync_async();
  } else {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    lv_label_set_text(s_wifi_sub, "OFF");
  }
  style_toggle_tile(s_wifi_tile, s_wifi_en, COL_OLIVE_HEX);
}

static void bt_tile_cb(lv_event_t *) {
  gadigaram_notify_activity();
  s_bt_en = !s_bt_en;
  if (s_bt_en) {
    btStart();
    lv_label_set_text(s_bt_sub, "BLE ACTIVE");
  } else {
    btStop();
    lv_label_set_text(s_bt_sub, "OFF");
  }
  style_toggle_tile(s_bt_tile, s_bt_en, COL_SAND_HEX);
}

static void aud_tile_cb(lv_event_t *) {
  gadigaram_notify_activity();
  s_muted = !s_muted;
  if (s_muted) {
    s_saved_vol = audio_get_volume();
    audio_set_volume(0);
    lv_label_set_text(s_aud_sub, "MUTED");
  } else {
    audio_set_volume(s_saved_vol > 0 ? s_saved_vol : 70);
    char b[16];
    snprintf(b, sizeof(b), "ON · %d%%", audio_get_volume());
    lv_label_set_text(s_aud_sub, b);
  }
  style_toggle_tile(s_aud_tile, !s_muted, COL_ORANGE_HEX);
}

static void bri_slider_cb(lv_event_t *e) {
  gadigaram_notify_activity();
  int v = lv_slider_get_value((lv_obj_t *)lv_event_get_target(e));
  hw_set_brightness((uint8_t)v);
  int pct = ((v - 30) * 100) / (255 - 30);
  char b[12];
  snprintf(b, sizeof(b), "%d%%", constrain(pct, 1, 100));
  lv_label_set_text(s_bri_val, b);
}

static void vol_slider_cb(lv_event_t *e) {
  gadigaram_notify_activity();
  int v = lv_slider_get_value((lv_obj_t *)lv_event_get_target(e));
  s_muted = (v == 0);
  audio_set_volume(v);
  char b[12];
  snprintf(b, sizeof(b), "%d%%", v);
  lv_label_set_text(s_vol_val, b);
  style_toggle_tile(s_aud_tile, !s_muted, COL_ORANGE_HEX);
}

static void back_home_cb(lv_event_t *) {
  gadigaram_switch_screen(SCR_WATCH);
}

static lv_obj_t *make_ios_tile(lv_obj_t *parent, int x, int y, int w, int h,
                               const char *title, const char *sub_init,
                               uint32_t title_col, lv_obj_t **out_sub) {
  lv_obj_t *tile = lv_btn_create(parent);
  lv_obj_set_pos(tile, x, y);
  lv_obj_set_size(tile, w, h);
  lv_obj_clear_flag(tile, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_radius(tile, 18, 0);
  lv_obj_set_style_bg_color(tile, LV_COL_SLATE, 0);
  lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(tile, LV_COL_BORDER, 0);
  lv_obj_set_style_border_width(tile, 1, 0);
  lv_obj_set_style_shadow_width(tile, 0, 0);
  lv_obj_set_style_translate_y(tile, 2, LV_STATE_PRESSED);

  lv_obj_t *t = lv_label_create(tile);
  lv_label_set_text(t, title);
  lv_obj_set_style_text_font(t, &lv_font_montserrat_18, 0);
  lv_obj_set_style_text_color(t, lv_color_hex(title_col), 0);
  lv_obj_set_style_text_letter_space(t, 1, 0);
  lv_obj_align(t, LV_ALIGN_TOP_LEFT, 16, 16);

  lv_obj_t *s = lv_label_create(tile);
  lv_label_set_text(s, sub_init);
  lv_obj_set_style_text_font(s, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(s, LV_COL_MUTED, 0);
  lv_obj_align(s, LV_ALIGN_BOTTOM_LEFT, 16, -16);

  if (out_sub) *out_sub = s;
  return tile;
}

static lv_obj_t *make_ios_slider_card(lv_obj_t *parent, int y, const char *label,
                                      int min_v, int max_v, int init_v,
                                      uint32_t fill_hex, lv_obj_t **out_slider, lv_obj_t **out_val) {
  lv_obj_t *card = lv_obj_create(parent);
  lv_obj_set_pos(card, 16, y);
  lv_obj_set_size(card, GAD_W - 32, 82);
  lv_obj_set_style_radius(card, 18, 0);
  lv_obj_set_style_bg_color(card, LV_COL_SLATE, 0);
  lv_obj_set_style_border_color(card, LV_COL_BORDER, 0);
  lv_obj_set_style_border_width(card, 1, 0);
  lv_obj_set_style_pad_all(card, 0, 0);
  lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *lbl = lv_label_create(card);
  lv_label_set_text(lbl, label);
  lv_obj_set_style_text_font(lbl, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(lbl, LV_COL_SAND, 0);
  lv_obj_set_style_text_letter_space(lbl, 2, 0);
  lv_obj_set_pos(lbl, 18, 12);

  lv_obj_t *val = lv_label_create(card);
  lv_label_set_text(val, "80%");
  lv_obj_set_style_text_font(val, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(val, LV_COL_CHALK, 0);
  lv_obj_align(val, LV_ALIGN_TOP_RIGHT, -18, 12);

  // Thick iOS-style pill slider
  lv_obj_t *sl = lv_slider_create(card);
  lv_obj_set_size(sl, GAD_W - 68, 26);
  lv_obj_align(sl, LV_ALIGN_BOTTOM_MID, 0, -14);
  lv_slider_set_range(sl, min_v, max_v);
  lv_slider_set_value(sl, init_v, LV_ANIM_OFF);
  lv_obj_set_style_radius(sl, 13, LV_PART_MAIN);
  lv_obj_set_style_radius(sl, 13, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(sl, LV_COL_WELL, LV_PART_MAIN);
  lv_obj_set_style_bg_color(sl, lv_color_hex(fill_hex), LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(sl, LV_OPA_TRANSP, LV_PART_KNOB);

  *out_slider = sl;
  *out_val = val;
  return card;
}

lv_obj_t *ui_ctrl_create() {
  s_scr = lv_obj_create(NULL);
  gad_style_screen(s_scr, COL_VOID_HEX);

  // Top Bar (inset cleanly inside curved AMOLED corners)
  lv_obj_t *btn_home = gad_create_tile_btn(s_scr, 28, 20, 74, 32, "< HOME",
                                           &lv_font_montserrat_12, COL_SLATE_HEX, COL_SAND_HEX, COL_BORDER_HEX);
  lv_obj_set_style_radius(btn_home, 14, 0);
  lv_obj_add_event_cb(btn_home, back_home_cb, LV_EVENT_CLICKED, NULL);

  lv_obj_t *hdr = lv_label_create(s_scr);
  lv_label_set_text(hdr, "SHORTCUTS");
  lv_obj_set_style_text_font(hdr, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(hdr, LV_COL_CHALK, 0);
  lv_obj_set_style_text_letter_space(hdr, 3, 0);
  lv_obj_align(hdr, LV_ALIGN_TOP_MID, 14, 28);

  // 2 x 2 iOS Control Center Tiles (y = 58..284)
  const int tw = 182;
  const int th = 104;
  const int gap = 14;
  const int x0 = 16;
  const int y0 = 60;

  s_wifi_tile = make_ios_tile(s_scr, x0, y0, tw, th, "WI-FI", "OFF", COL_CHALK_HEX, &s_wifi_sub);
  lv_obj_add_event_cb(s_wifi_tile, wifi_tile_cb, LV_EVENT_CLICKED, NULL);

  s_bt_tile = make_ios_tile(s_scr, x0 + tw + gap, y0, tw, th, "BLUETOOTH", "OFF", COL_CHALK_HEX, &s_bt_sub);
  lv_obj_add_event_cb(s_bt_tile, bt_tile_cb, LV_EVENT_CLICKED, NULL);

  s_aud_tile = make_ios_tile(s_scr, x0, y0 + th + gap, tw, th, "AUDIO", "ON · 72%", COL_ORANGE_HEX, &s_aud_sub);
  lv_obj_add_event_cb(s_aud_tile, aud_tile_cb, LV_EVENT_CLICKED, NULL);
  style_toggle_tile(s_aud_tile, true, COL_ORANGE_HEX);

  make_ios_tile(s_scr, x0 + tw + gap, y0 + th + gap, tw, th, "SYSTEM", "SD 32G · OK", COL_SAND_HEX, &s_pwr_sub);

  // Two Thick iOS-style Sliders: Brightness & Audio Volume (y = 300..478)
  make_ios_slider_card(s_scr, 300, "BRIGHTNESS", 30, 255, hw_get_brightness(),
                       COL_SAND_HEX, &s_bri_slider, &s_bri_val);
  lv_obj_add_event_cb(s_bri_slider, bri_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);

  make_ios_slider_card(s_scr, 396, "AUDIO VOLUME", 0, 100, audio_get_volume(),
                       COL_ORANGE_HEX, &s_vol_slider, &s_vol_val);
  lv_obj_add_event_cb(s_vol_slider, vol_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);

  return s_scr;
}

void ui_ctrl_update() {
  uint32_t now = millis();
  if (now - s_last_upd_ms < 400) return;
  s_last_upd_ms = now;

  if (s_wifi_en) {
    wl_status_t st = WiFi.status();
    if (st == WL_CONNECTED) {
      lv_label_set_text(s_wifi_sub, hw_get_config().wifi_ssid);
    } else {
      lv_label_set_text(s_wifi_sub, "CONNECTING...");
    }
  } else {
    lv_label_set_text(s_wifi_sub, "OFF");
  }

  GadPowerInfo p = hw_get_power();
  GadActivityInfo act = hw_get_activity();
  char pbuf[36];
  snprintf(pbuf, sizeof(pbuf), "BATT %d%% · %lu STP", p.battery_percent, (unsigned long)act.steps);
  lv_label_set_text(s_pwr_sub, pbuf);

  int bri_pct = ((hw_get_brightness() - 30) * 100) / (255 - 30);
  char bbuf[12];
  snprintf(bbuf, sizeof(bbuf), "%d%%", constrain(bri_pct, 1, 100));
  lv_label_set_text(s_bri_val, bbuf);

  int vol = audio_get_volume();
  snprintf(bbuf, sizeof(bbuf), "%d%%", vol);
  lv_label_set_text(s_vol_val, bbuf);
  lv_slider_set_value(s_vol_slider, vol, LV_ANIM_OFF);
}
