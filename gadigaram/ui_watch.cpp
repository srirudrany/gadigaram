#include "ui_watch.h"
#include "gadigaram_theme.h"
#include "ui_chrono.h"
#include <math.h>

// Centerpiece round analog dial sized cleanly so 4 molded corner buttons wrap around it
// without ever clipping against the curved 2.06" AMOLED screen corners.
#define DIAL_SIZE 352
#define DIAL_CX   (DIAL_SIZE / 2)
#define DIAL_CY   (DIAL_SIZE / 2)

static lv_obj_t *s_scr = nullptr;
static lv_obj_t *s_dial_canvas = nullptr;
static uint16_t *s_dial_buf = nullptr;

// Readable sub-dial & date labels
static lv_obj_t *s_date_lbl = nullptr;
static lv_obj_t *s_chrono_dot = nullptr;
static lv_obj_t *s_batt_val_lbl = nullptr;
static lv_obj_t *s_h24_val_lbl = nullptr;
static lv_obj_t *s_sec_val_lbl = nullptr;

static uint8_t s_last_sec = 255;
static uint8_t s_last_day = 255;

static inline void px_set(uint16_t *buf, int x, int y, uint16_t c) {
  if ((unsigned)x < DIAL_SIZE && (unsigned)y < DIAL_SIZE) {
    buf[y * DIAL_SIZE + x] = c;
  }
}

static void fill_circle(uint16_t *buf, int cx, int cy, int r, uint16_t c) {
  int r2 = r * r;
  for (int dy = -r; dy <= r; dy++) {
    int yy = cy + dy;
    if ((unsigned)yy >= DIAL_SIZE) continue;
    for (int dx = -r; dx <= r; dx++) {
      if (dx * dx + dy * dy <= r2) {
        int xx = cx + dx;
        if ((unsigned)xx < DIAL_SIZE) buf[yy * DIAL_SIZE + xx] = c;
      }
    }
  }
}

static void draw_circle_ring(uint16_t *buf, int cx, int cy, int r, int thickness, uint16_t c) {
  int ro2 = r * r;
  int ri = max(0, r - thickness);
  int ri2 = ri * ri;
  for (int dy = -r; dy <= r; dy++) {
    int yy = cy + dy;
    if ((unsigned)yy >= DIAL_SIZE) continue;
    for (int dx = -r; dx <= r; dx++) {
      int d2 = dx * dx + dy * dy;
      if (d2 <= ro2 && d2 >= ri2) {
        int xx = cx + dx;
        if ((unsigned)xx < DIAL_SIZE) buf[yy * DIAL_SIZE + xx] = c;
      }
    }
  }
}

static void draw_thick_line(uint16_t *buf, float x0, float y0, float x1, float y1, float half_w, uint16_t c) {
  float dx = x1 - x0;
  float dy = y1 - y0;
  float len = sqrtf(dx * dx + dy * dy);
  if (len < 0.5f) return;
  int steps = (int)ceilf(len * 1.4f);
  int ir = (int)ceilf(half_w);
  for (int i = 0; i <= steps; i++) {
    float t = (float)i / (float)steps;
    int px = (int)roundf(x0 + dx * t);
    int py = (int)roundf(y0 + dy * t);
    if (ir <= 0) px_set(buf, px, py, c);
    else fill_circle(buf, px, py, ir, c);
  }
}

static void draw_subdial(uint16_t *buf, int cx, int cy, int r, float hand_angle_rad, uint16_t hand_col) {
  fill_circle(buf, cx, cy, r, C565_VOID);
  draw_circle_ring(buf, cx, cy, r, 2, C565_BORDER);
  draw_circle_ring(buf, cx, cy, r - 3, 1, rgb888_to_565(0x282521));

  for (int i = 0; i < 12; i++) {
    float a = (i * 30.0f - 90.0f) * 0.01745329f;
    float r_in = (i % 3 == 0) ? (r - 9) : (r - 5);
    float r_out = r - 2;
    uint16_t tc = (i % 3 == 0) ? C565_SAND : C565_MUTED;
    draw_thick_line(buf,
                    cx + cosf(a) * r_in, cy + sinf(a) * r_in,
                    cx + cosf(a) * r_out, cy + sinf(a) * r_out, 0, tc);
  }
  draw_thick_line(buf, cx, cy,
                  cx + cosf(hand_angle_rad) * (r - 10), cy + sinf(hand_angle_rad) * (r - 10),
                  1.2f, hand_col);
  fill_circle(buf, cx, cy, 3, C565_SAND);
}

static void render_analog_dial(const GadTime &t, int batt_pct) {
  if (!s_dial_buf) return;
  for (int i = 0; i < DIAL_SIZE * DIAL_SIZE; i++) s_dial_buf[i] = C565_VOID;

  // Outer machined bezel & recessed chronometer plate
  fill_circle(s_dial_buf, DIAL_CX, DIAL_CY, 172, C565_WELL);
  draw_circle_ring(s_dial_buf, DIAL_CX, DIAL_CY, 174, 2, C565_SAND);
  draw_circle_ring(s_dial_buf, DIAL_CX, DIAL_CY, 170, 2, C565_BORDER);
  draw_circle_ring(s_dial_buf, DIAL_CX, DIAL_CY, 140, 1, rgb888_to_565(0x272521));

  // 60 precision radial tick marks
  for (int i = 0; i < 60; i++) {
    float a = (i * 6.0f - 90.0f) * 0.01745329f;
    bool is_cardinal = (i % 15 == 0);
    bool is_five = (i % 5 == 0);
    float r_out = 164.0f;
    float r_in = is_cardinal ? 148.0f : (is_five ? 152.0f : 158.0f);
    uint16_t tc = is_cardinal ? C565_CHALK : (is_five ? C565_SAND : C565_MUTED);
    float hw = is_cardinal ? 1.8f : (is_five ? 1.0f : 0.0f);
    draw_thick_line(s_dial_buf,
                    DIAL_CX + cosf(a) * r_in, DIAL_CY + sinf(a) * r_in,
                    DIAL_CX + cosf(a) * r_out, DIAL_CY + sinf(a) * r_out,
                    hw, tc);
  }

  // Three horological sub-registers
  // Left (9 o'clock): Battery reserve gauge
  float batt_ang = ((batt_pct / 100.0f) * 300.0f - 240.0f) * 0.01745329f;
  draw_subdial(s_dial_buf, DIAL_CX - 66, DIAL_CY + 6, 35, batt_ang,
               batt_pct <= 20 ? C565_ORANGE : C565_SAND);

  // Right (3 o'clock): 24-hour register
  float h24_ang = (((t.hour + t.minute / 60.0f) / 24.0f) * 360.0f - 90.0f) * 0.01745329f;
  draw_subdial(s_dial_buf, DIAL_CX + 66, DIAL_CY + 6, 35, h24_ang, C565_CHALK);

  // Bottom (6 o'clock): Sub-seconds register
  float sec_ang = (t.second * 6.0f - 90.0f) * 0.01745329f;
  draw_subdial(s_dial_buf, DIAL_CX, DIAL_CY + 72, 33, sec_ang, C565_ORANGE);

  // Main Hour Hand (tapered brushed sand with dark center channel)
  float hour_ang = (((t.hour % 12) + t.minute / 60.0f) * 30.0f - 90.0f) * 0.01745329f;
  draw_thick_line(s_dial_buf,
                  DIAL_CX - cosf(hour_ang) * 16.0f, DIAL_CY - sinf(hour_ang) * 16.0f,
                  DIAL_CX + cosf(hour_ang) * 86.0f, DIAL_CY + sinf(hour_ang) * 86.0f,
                  4.0f, C565_SAND);
  draw_thick_line(s_dial_buf,
                  DIAL_CX + cosf(hour_ang) * 12.0f, DIAL_CY + sinf(hour_ang) * 12.0f,
                  DIAL_CX + cosf(hour_ang) * 70.0f, DIAL_CY + sinf(hour_ang) * 70.0f,
                  1.0f, C565_VOID);

  // Main Minute Hand (long, crisp chalk profile)
  float min_ang = ((t.minute + t.second / 60.0f) * 6.0f - 90.0f) * 0.01745329f;
  draw_thick_line(s_dial_buf,
                  DIAL_CX - cosf(min_ang) * 20.0f, DIAL_CY - sinf(min_ang) * 20.0f,
                  DIAL_CX + cosf(min_ang) * 126.0f, DIAL_CY + sinf(min_ang) * 126.0f,
                  2.8f, C565_CHALK);
  draw_thick_line(s_dial_buf,
                  DIAL_CX + cosf(min_ang) * 16.0f, DIAL_CY + sinf(min_ang) * 16.0f,
                  DIAL_CX + cosf(min_ang) * 108.0f, DIAL_CY + sinf(min_ang) * 108.0f,
                  0.7f, C565_VOID);

  // Razor-thin Burnt-Orange Sweep Second Hand
  draw_thick_line(s_dial_buf,
                  DIAL_CX - cosf(sec_ang) * 26.0f, DIAL_CY - sinf(sec_ang) * 26.0f,
                  DIAL_CX + cosf(sec_ang) * 142.0f, DIAL_CY + sinf(sec_ang) * 142.0f,
                  1.0f, C565_ORANGE);

  // Center brass pinion cap
  fill_circle(s_dial_buf, DIAL_CX, DIAL_CY, 8, C565_SAND);
  fill_circle(s_dial_buf, DIAL_CX, DIAL_CY, 3, C565_VOID);

  lv_obj_invalidate(s_dial_canvas);
}

static void corner_shortcut_cb(lv_event_t *e) {
  ScreenId target = (ScreenId)(intptr_t)lv_event_get_user_data(e);
  // Password (7262) is requested only when opening a sub-menu
  gadigaram_open_submenu(target);
}

// Sculpted luxury horological corner capsule molded safely inside the rounded AMOLED bezel
// and curved cleanly around the circular dial
static lv_obj_t *make_molded_corner_btn(lv_obj_t *parent, int x, int y, const char *title,
                                        const char *sub, uint32_t accent_hex, bool align_right,
                                        ScreenId target) {
  lv_obj_t *btn = lv_btn_create(parent);
  lv_obj_set_pos(btn, x, y);
  lv_obj_set_size(btn, 108, 46);
  lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);

  // Pill curvature hugs both the rounded display bezel and the dial perimeter
  lv_obj_set_style_radius(btn, 23, 0);
  lv_obj_set_style_bg_color(btn, lv_color_hex(0x22201C), 0);
  lv_obj_set_style_bg_grad_color(btn, lv_color_hex(0x131210), 0);
  lv_obj_set_style_bg_grad_dir(btn, LV_GRAD_DIR_VER, 0);
  lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(btn, lv_color_hex(accent_hex), 0);
  lv_obj_set_style_border_width(btn, 2, 0);
  lv_obj_set_style_border_opa(btn, LV_OPA_70, 0);
  lv_obj_set_style_shadow_width(btn, 0, 0);
  lv_obj_set_style_pad_all(btn, 0, 0);

  // Mechanical pressed feedback
  lv_obj_set_style_bg_color(btn, lv_color_hex(0x2E2A24), LV_STATE_PRESSED);
  lv_obj_set_style_border_opa(btn, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_set_style_translate_y(btn, 2, LV_STATE_PRESSED);

  // Glowing miniature status jewel dot
  lv_obj_t *dot = lv_obj_create(btn);
  lv_obj_set_size(dot, 7, 7);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(dot, lv_color_hex(accent_hex), 0);
  lv_obj_set_style_border_width(dot, 0, 0);
  lv_obj_clear_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_align(dot, align_right ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, align_right ? -12 : 12, 0);

  lv_obj_t *lbl = lv_label_create(btn);
  lv_label_set_text(lbl, title);
  lv_obj_set_style_text_font(lbl, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(lbl, LV_COL_CHALK, 0);
  lv_obj_set_style_text_letter_space(lbl, 1, 0);
  lv_obj_align(lbl, align_right ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, align_right ? -26 : 26, -6);

  lv_obj_t *slbl = lv_label_create(btn);
  lv_label_set_text(slbl, sub);
  lv_obj_set_style_text_font(slbl, &lv_font_montserrat_8, 0);
  lv_obj_set_style_text_color(slbl, lv_color_hex(accent_hex), 0);
  lv_obj_set_style_text_letter_space(slbl, 1, 0);
  lv_obj_align(slbl, align_right ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, align_right ? -26 : 26, 8);

  lv_obj_add_event_cb(btn, corner_shortcut_cb, LV_EVENT_CLICKED, (void *)(intptr_t)target);
  return btn;
}

lv_obj_t *ui_watch_create() {
  s_scr = lv_obj_create(NULL);
  gad_style_screen(s_scr, COL_VOID_HEX);

  // --- Centerpiece Full-Screen Round Analog Chronometer Dial ---
  s_dial_buf = (uint16_t *)heap_caps_malloc(DIAL_SIZE * DIAL_SIZE * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s_dial_buf) {
    s_dial_canvas = lv_canvas_create(s_scr);
    lv_canvas_set_buffer(s_dial_canvas, s_dial_buf, DIAL_SIZE, DIAL_SIZE, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_dial_canvas, (GAD_W - DIAL_SIZE) / 2, (GAD_H - DIAL_SIZE) / 2);

    // Crisp cardinal numerals (12, 3, 6, 9) for instant readability
    const char *nums[4] = { "12", "3", "6", "9" };
    const lv_align_t algn[4] = { LV_ALIGN_TOP_MID, LV_ALIGN_RIGHT_MID, LV_ALIGN_BOTTOM_MID, LV_ALIGN_LEFT_MID };
    const int ox[4] = { 0, -28, 0, 28 };
    const int oy[4] = { 26, 0, -26, 0 };
    for (int i = 0; i < 4; i++) {
      lv_obj_t *n = lv_label_create(s_dial_canvas);
      lv_label_set_text(n, nums[i]);
      lv_obj_set_style_text_font(n, &lv_font_montserrat_14, 0);
      lv_obj_set_style_text_color(n, LV_COL_CHALK, 0);
      lv_obj_align(n, algn[i], ox[i], oy[i]);
    }

    // Horological branding at 12 o'clock
    lv_obj_t *dial_tag = lv_label_create(s_dial_canvas);
    lv_label_set_text(dial_tag, "GADIGARAM");
    lv_obj_set_style_text_font(dial_tag, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(dial_tag, LV_COL_SAND, 0);
    lv_obj_set_style_text_letter_space(dial_tag, 2, 0);
    lv_obj_align(dial_tag, LV_ALIGN_TOP_MID, 0, 56);

    // --- READABLE SUB-DIAL LABELS & LIVE VALUES ---
    // Left sub-dial (Battery): centered at (DIAL_CX - 66, DIAL_CY + 6)
    lv_obj_t *b_tag = lv_label_create(s_dial_canvas);
    lv_label_set_text(b_tag, "BATT");
    lv_obj_set_style_text_font(b_tag, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(b_tag, LV_COL_SAND, 0);
    lv_obj_set_pos(b_tag, DIAL_CX - 82, DIAL_CY - 44);

    s_batt_val_lbl = lv_label_create(s_dial_canvas);
    lv_label_set_text(s_batt_val_lbl, "85%");
    lv_obj_set_style_text_font(s_batt_val_lbl, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(s_batt_val_lbl, LV_COL_CHALK, 0);
    lv_obj_set_pos(s_batt_val_lbl, DIAL_CX - 80, DIAL_CY + 16);

    // Right sub-dial (24H): centered at (DIAL_CX + 66, DIAL_CY + 6)
    lv_obj_t *h_tag = lv_label_create(s_dial_canvas);
    lv_label_set_text(h_tag, "24H");
    lv_obj_set_style_text_font(h_tag, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(h_tag, LV_COL_SAND, 0);
    lv_obj_set_pos(h_tag, DIAL_CX + 54, DIAL_CY - 44);

    s_h24_val_lbl = lv_label_create(s_dial_canvas);
    lv_label_set_text(s_h24_val_lbl, "08H");
    lv_obj_set_style_text_font(s_h24_val_lbl, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(s_h24_val_lbl, LV_COL_CHALK, 0);
    lv_obj_set_pos(s_h24_val_lbl, DIAL_CX + 52, DIAL_CY + 16);

    // Bottom sub-dial (Seconds): centered at (DIAL_CX, DIAL_CY + 72)
    lv_obj_t *s_tag = lv_label_create(s_dial_canvas);
    lv_label_set_text(s_tag, "SEC");
    lv_obj_set_style_text_font(s_tag, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(s_tag, LV_COL_ORANGE, 0);
    lv_obj_align(s_tag, LV_ALIGN_CENTER, 0, 26);

    s_sec_val_lbl = lv_label_create(s_dial_canvas);
    lv_label_set_text(s_sec_val_lbl, "00");
    lv_obj_set_style_text_font(s_sec_val_lbl, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(s_sec_val_lbl, LV_COL_CHALK, 0);
    lv_obj_align(s_sec_val_lbl, LV_ALIGN_CENTER, 0, 84);
  }

  // --- Top-Center Tactile Date / Chrono Pill (opens Stopwatch, Timer & Alarm!) ---
  lv_obj_t *date_btn = lv_btn_create(s_scr);
  lv_obj_set_size(date_btn, 126, 36);
  lv_obj_align(date_btn, LV_ALIGN_TOP_MID, 0, 24);
  lv_obj_set_style_radius(date_btn, 18, 0);
  lv_obj_set_style_bg_color(date_btn, LV_COL_SLATE, 0);
  lv_obj_set_style_border_color(date_btn, LV_COL_BORDER, 0);
  lv_obj_set_style_border_width(date_btn, 1, 0);
  lv_obj_set_style_shadow_width(date_btn, 0, 0);
  lv_obj_set_style_translate_y(date_btn, 2, LV_STATE_PRESSED);
  lv_obj_clear_flag(date_btn, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(date_btn, corner_shortcut_cb, LV_EVENT_CLICKED, (void *)(intptr_t)SCR_CHRONO);

  s_date_lbl = lv_label_create(date_btn);
  lv_label_set_text(s_date_lbl, "SAT 28 NOV");
  lv_obj_set_style_text_font(s_date_lbl, &lv_font_montserrat_10, 0);
  lv_obj_set_style_text_color(s_date_lbl, LV_COL_SAND, 0);
  lv_obj_set_style_text_letter_space(s_date_lbl, 1, 0);
  lv_obj_align(s_date_lbl, LV_ALIGN_CENTER, 0, -5);

  lv_obj_t *ch_sub = lv_label_create(date_btn);
  lv_label_set_text(ch_sub, "TIMER · ALARM");
  lv_obj_set_style_text_font(ch_sub, &lv_font_montserrat_8, 0);
  lv_obj_set_style_text_color(ch_sub, LV_COL_MUTED, 0);
  lv_obj_align(ch_sub, LV_ALIGN_CENTER, 0, 7);

  s_chrono_dot = lv_obj_create(date_btn);
  lv_obj_set_size(s_chrono_dot, 6, 6);
  lv_obj_set_style_radius(s_chrono_dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(s_chrono_dot, LV_COL_ORANGE, 0);
  lv_obj_set_style_border_width(s_chrono_dot, 0, 0);
  lv_obj_align(s_chrono_dot, LV_ALIGN_TOP_RIGHT, -6, 6);
  lv_obj_add_flag(s_chrono_dot, LV_OBJ_FLAG_HIDDEN);

  // --- 4 Fancy Molded Corner Shortcuts (safe inside curved AMOLED corners & outside dial) ---
  // Top-Left: iOS Shortcuts / Control Center (Wi-Fi, Bluetooth, Audio, Brightness)
  make_molded_corner_btn(s_scr, 28, 22, "CTRL", "IOS PANEL", COL_SAND_HEX, false, SCR_CTRL);

  // Top-Right: SD Card Music Player
  make_molded_corner_btn(s_scr, GAD_W - 136, 22, "MUSIC", "TF AUDIO", COL_OLIVE_HEX, true, SCR_MUSIC);

  // Bottom-Left: Gemini Live AI
  make_molded_corner_btn(s_scr, 28, GAD_H - 68, "GEMINI", "LIVE AI", COL_ORANGE_HEX, false, SCR_GEMINI);

  // Bottom-Right: Retro Calculator
  make_molded_corner_btn(s_scr, GAD_W - 136, GAD_H - 68, "CALC", "COMPUTE", COL_SAND_HEX, true, SCR_CALC);

  return s_scr;
}

void ui_watch_update(const GadTime &t, const GadPowerInfo &pwr) {
  static const char *DAYS[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
  static const char *MONTHS[12] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                    "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };

  if (t.day != s_last_day) {
    s_last_day = t.day;
    char dbuf[20];
    int m = constrain((int)t.month, 1, 12) - 1;
    snprintf(dbuf, sizeof(dbuf), "%s %02u %s", DAYS[t.weekday % 7], t.day, MONTHS[m]);
    lv_label_set_text(s_date_lbl, dbuf);
  }

  if (t.second != s_last_sec) {
    s_last_sec = t.second;
    render_analog_dial(t, pwr.battery_percent);

    char buf[12];
    snprintf(buf, sizeof(buf), "%d%%", pwr.battery_percent);
    lv_label_set_text(s_batt_val_lbl, buf);

    snprintf(buf, sizeof(buf), "%02uH", t.hour);
    lv_label_set_text(s_h24_val_lbl, buf);

    snprintf(buf, sizeof(buf), "%02u", t.second);
    lv_label_set_text(s_sec_val_lbl, buf);

    if (chrono_has_active_timer_or_alarm()) {
      lv_obj_clear_flag(s_chrono_dot, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(s_chrono_dot, LV_OBJ_FLAG_HIDDEN);
    }
  }
}
