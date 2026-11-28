#pragma once

#include <Arduino.h>
#include <lvgl.h>

// Display dimensions (Waveshare ESP32-S3-Touch-AMOLED-2.06)
#define GAD_W 410
#define GAD_H 502

// Earthy Retrofuturistic Palette (RGB888 hex for LVGL)
#define COL_VOID_HEX        0x0C0B0A  // Void Chassis Black
#define COL_PURE_BLACK_HEX  0x000000  // Pure OLED Off
#define COL_SLATE_HEX       0x1A1917  // Anodized Slate (cards/keys)
#define COL_SLATE_HI_HEX    0x252320  // Pressed/elevated tile
#define COL_WELL_HEX        0x141311  // Recessed display well
#define COL_BORDER_HEX      0x2E2B27  // Hairline industrial border
#define COL_BORDER_DIM_HEX  0x3A3632  // Empty slot border
#define COL_CHALK_HEX       0xE8E2D5  // Raw Aluminum / Chalk
#define COL_MUTED_HEX       0x9C9589  // Secondary labels
#define COL_SAND_HEX        0xC9A66B  // Warm Sand / Brass
#define COL_ORANGE_HEX      0xE86A24  // TE Burnt Orange
#define COL_OLIVE_HEX       0x6E785E  // Muted Olive
#define COL_TERRA_HEX       0xB85D3B  // Terracotta

// RGB565 helpers for direct canvas drawing
static inline uint16_t rgb888_to_565(uint32_t hex) {
  uint8_t r = (hex >> 16) & 0xFF;
  uint8_t g = (hex >> 8) & 0xFF;
  uint8_t b = hex & 0xFF;
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

#define C565_VOID    rgb888_to_565(COL_VOID_HEX)
#define C565_BLACK   0x0000
#define C565_SLATE   rgb888_to_565(COL_SLATE_HEX)
#define C565_WELL    rgb888_to_565(COL_WELL_HEX)
#define C565_BORDER  rgb888_to_565(COL_BORDER_HEX)
#define C565_CHALK   rgb888_to_565(COL_CHALK_HEX)
#define C565_MUTED   rgb888_to_565(COL_MUTED_HEX)
#define C565_SAND    rgb888_to_565(COL_SAND_HEX)
#define C565_ORANGE  rgb888_to_565(COL_ORANGE_HEX)
#define C565_OLIVE   rgb888_to_565(COL_OLIVE_HEX)
#define C565_TERRA   rgb888_to_565(COL_TERRA_HEX)

// LVGL color helpers
#define LV_COL_VOID       lv_color_hex(COL_VOID_HEX)
#define LV_COL_BLACK      lv_color_hex(COL_PURE_BLACK_HEX)
#define LV_COL_SLATE      lv_color_hex(COL_SLATE_HEX)
#define LV_COL_SLATE_HI   lv_color_hex(COL_SLATE_HI_HEX)
#define LV_COL_WELL       lv_color_hex(COL_WELL_HEX)
#define LV_COL_BORDER     lv_color_hex(COL_BORDER_HEX)
#define LV_COL_CHALK      lv_color_hex(COL_CHALK_HEX)
#define LV_COL_MUTED      lv_color_hex(COL_MUTED_HEX)
#define LV_COL_SAND       lv_color_hex(COL_SAND_HEX)
#define LV_COL_ORANGE     lv_color_hex(COL_ORANGE_HEX)
#define LV_COL_OLIVE      lv_color_hex(COL_OLIVE_HEX)
#define LV_COL_TERRA      lv_color_hex(COL_TERRA_HEX)

enum ScreenId {
  SCR_SLEEP = 0,
  SCR_LOCK,
  SCR_WATCH,
  SCR_CTRL,
  SCR_MUSIC,
  SCR_GEMINI,
  SCR_CALC,
  SCR_CHRONO
};

// Navigation API implemented in gadigaram.ino
void gadigaram_switch_screen(ScreenId id);
void gadigaram_open_submenu(ScreenId target);
ScreenId gadigaram_current_screen();
void gadigaram_notify_activity();

// Shared helper to style a screen root with Void Black & no scrollbars
static inline void gad_style_screen(lv_obj_t *scr, uint32_t bg_hex = COL_VOID_HEX) {
  lv_obj_set_style_bg_color(scr, lv_color_hex(bg_hex), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(scr, 0, 0);
  lv_obj_set_style_border_width(scr, 0, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
}

// Shared helper for crisp industrial tactile buttons
static inline lv_obj_t *gad_create_tile_btn(lv_obj_t *parent, int x, int y, int w, int h,
                                            const char *text, const lv_font_t *font,
                                            uint32_t bg_hex = COL_SLATE_HEX,
                                            uint32_t text_hex = COL_CHALK_HEX,
                                            uint32_t border_hex = COL_BORDER_HEX) {
  lv_obj_t *btn = lv_btn_create(parent);
  lv_obj_set_pos(btn, x, y);
  lv_obj_set_size(btn, w, h);
  lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_radius(btn, 8, 0);
  lv_obj_set_style_bg_color(btn, lv_color_hex(bg_hex), 0);
  lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(btn, lv_color_hex(border_hex), 0);
  lv_obj_set_style_border_width(btn, 1, 0);
  lv_obj_set_style_shadow_width(btn, 0, 0);
  lv_obj_set_style_pad_all(btn, 0, 0);

  // Apple-like tactile compression & highlight on press
  lv_obj_set_style_bg_color(btn, lv_color_hex(COL_SLATE_HI_HEX), LV_STATE_PRESSED);
  lv_obj_set_style_border_color(btn, lv_color_hex(COL_SAND_HEX), LV_STATE_PRESSED);
  lv_obj_set_style_transform_pivot_x(btn, w / 2, 0);
  lv_obj_set_style_transform_pivot_y(btn, h / 2, 0);
  lv_obj_set_style_transform_scale(btn, 240, LV_STATE_PRESSED); // ~94% spring press

  static const lv_style_prop_t tr_props[] = {
    LV_STYLE_TRANSFORM_SCALE_X, LV_STYLE_TRANSFORM_SCALE_Y,
    LV_STYLE_BG_COLOR, LV_STYLE_BORDER_COLOR, LV_STYLE_PROP_INV
  };
  static lv_style_transition_dsc_t tr_dsc;
  static bool tr_init = false;
  if (!tr_init) {
    lv_style_transition_dsc_init(&tr_dsc, tr_props, lv_anim_path_overshoot, 110, 0, NULL);
    tr_init = true;
  }
  lv_obj_set_style_transition(btn, &tr_dsc, 0);
  lv_obj_set_style_transition(btn, &tr_dsc, LV_STATE_PRESSED);

  lv_obj_t *lbl = lv_label_create(btn);
  lv_label_set_text(lbl, text);
  lv_obj_set_style_text_font(lbl, font, 0);
  lv_obj_set_style_text_color(lbl, lv_color_hex(text_hex), 0);
  lv_obj_center(lbl);
  return btn;
}
