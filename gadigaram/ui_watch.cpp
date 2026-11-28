#include "ui_watch.h"
#include "gadigaram_theme.h"
#include "ui_chrono.h"
#include <math.h>

// Centerpiece round analog dial (360 x 360 centered on 410 x 502)
#define DIAL_SIZE 360
#define DIAL_CX   (DIAL_SIZE / 2)
#define DIAL_CY   (DIAL_SIZE / 2)
#define SCREEN_CX (GAD_W / 2)
#define SCREEN_CY (GAD_H / 2)

static lv_obj_t *s_scr = nullptr;
static lv_obj_t *s_bg_canvas = nullptr;
static uint16_t *s_bg_buf = nullptr;

static lv_obj_t *s_dial_canvas = nullptr;
static uint16_t *s_dial_buf = nullptr;

static lv_obj_t *s_date_lbl = nullptr;
static lv_obj_t *s_chrono_dot = nullptr;
static lv_obj_t *s_batt_val_lbl = nullptr;
static lv_obj_t *s_h24_val_lbl = nullptr;
static lv_obj_t *s_day_val_lbl = nullptr;

static int s_pressed_corner = -1; // -1 none, 0=TL, 1=TR, 2=BL, 3=BR
static uint8_t s_last_sec = 255;
static uint8_t s_last_day = 255;

static const uint32_t CORNER_COLORS[4] = {
  0xC89646, // 0 TL: CTRL   - Warm Champagne Gold
  0xD95A1E, // 1 TR: MUSIC  - TE International Burnt Orange
  0xD95A1E, // 2 BL: GEMINI - TE International Burnt Orange
  0xC89646  // 3 BR: CALC   - Warm Champagne Gold
};

static const ScreenId CORNER_TARGETS[4] = {
  SCR_CTRL, SCR_MUSIC, SCR_GEMINI, SCR_CALC
};

static inline void px_set(uint16_t *buf, int w, int h, int x, int y, uint16_t c) {
  if ((unsigned)x < (unsigned)w && (unsigned)y < (unsigned)h) {
    buf[y * w + x] = c;
  }
}

static inline float smoothstepf(float edge0, float edge1, float x) {
  float t = constrain((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

static inline float sdf_smax(float a, float b, float k) {
  float h = max(k - fabsf(a - b), 0.0f) / k;
  return max(a, b) + h * h * k * 0.25f;
}

static inline uint16_t blend565(uint16_t bg, uint16_t fg, float a) {
  if (a <= 0.0f) return bg;
  if (a >= 1.0f) return fg;
  uint8_t br = (bg >> 11) & 0x1F, bgc = (bg >> 5) & 0x3F, bb = bg & 0x1F;
  uint8_t fr = (fg >> 11) & 0x1F, fgc = (fg >> 5) & 0x3F, fb = fg & 0x1F;
  uint8_t r = (uint8_t)(br + (fr - br) * a);
  uint8_t g = (uint8_t)(bgc + (fgc - bgc) * a);
  uint8_t b = (uint8_t)(bb + (fb - bb) * a);
  return (r << 11) | (g << 5) | b;
}

static void fill_circle(uint16_t *buf, int w, int h, int cx, int cy, int r, uint16_t c) {
  int r2 = r * r;
  for (int dy = -r; dy <= r; dy++) {
    int yy = cy + dy;
    if ((unsigned)yy >= (unsigned)h) continue;
    for (int dx = -r; dx <= r; dx++) {
      if (dx * dx + dy * dy <= r2) {
        int xx = cx + dx;
        if ((unsigned)xx < (unsigned)w) buf[yy * w + xx] = c;
      }
    }
  }
}

static void draw_circle_ring(uint16_t *buf, int w, int h, int cx, int cy, int r, int thickness, uint16_t c) {
  int ro2 = r * r;
  int ri = max(0, r - thickness);
  int ri2 = ri * ri;
  for (int dy = -r; dy <= r; dy++) {
    int yy = cy + dy;
    if ((unsigned)yy >= (unsigned)h) continue;
    for (int dx = -r; dx <= r; dx++) {
      int d2 = dx * dx + dy * dy;
      if (d2 <= ro2 && d2 >= ri2) {
        int xx = cx + dx;
        if ((unsigned)xx < (unsigned)w) buf[yy * w + xx] = c;
      }
    }
  }
}

static void draw_thick_line(uint16_t *buf, int w, int h, float x0, float y0, float x1, float y1, float half_w, uint16_t c) {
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
    if (ir <= 0) px_set(buf, w, h, px, py, c);
    else fill_circle(buf, w, h, px, py, ir, c);
  }
}

// Signed distance (< 0 inside) for each of the 4 corner spandrels on the unified 410x502 canvas
static float corner_spandrel_sdf(int sx, int sy, int cid) {
  float mx = (cid == 1 || cid == 3) ? (float)(GAD_W - 1 - sx) : (float)sx;
  float my = (cid == 2 || cid == 3) ? (float)(GAD_H - 1 - sy) : (float)sy;

  const float margin = 6.0f;
  const float bezel_r = 82.0f;
  const float dial_moat_r = 183.0f;
  const float x_cut = (cid == 0 || cid == 1) ? 148.0f : 196.0f;
  const float y_cut = 165.0f;

  // 1. Physical 2.06" AMOLED curved corner boundary
  float d_left = margin - mx;
  float d_top  = margin - my;
  float d_outer = max(d_left, d_top);
  if (mx < margin + bezel_r && my < margin + bezel_r) {
    float dx = (margin + bezel_r) - mx;
    float dy = (margin + bezel_r) - my;
    d_outer = sqrtf(dx * dx + dy * dy) - bezel_r;
  }

  // 2. Concave circular arc hugging the central dial
  float dcx = (float)sx - (float)SCREEN_CX;
  float dcy = (float)sy - (float)SCREEN_CY;
  float d_dial = dial_moat_r - sqrtf(dcx * dcx + dcy * dcy);

  // 3. Smoothly filleted leg cuts
  float d_right = mx - x_cut;
  float d_bot   = my - y_cut;

  float d_box = sdf_smax(d_outer, sdf_smax(d_right, d_bot, 24.0f), 20.0f);
  return sdf_smax(d_box, d_dial, 18.0f);
}

// Renders the ENTIRE 410x502 seamless Apple x TE ambient chassis + 4 luminous gold/orange corners
// Zero rectangular canvas seams, zero awkward black spots!
static void render_unified_background() {
  if (!s_bg_buf) return;

  const uint16_t col_void = rgb888_to_565(0x0E0D0C);
  const uint16_t col_halo = rgb888_to_565(0x2A1F14); // Warm bronze ambient dial halo
  const uint16_t col_press_hi = rgb888_to_565(0xFFF3DC);

  for (int sy = 0; sy < GAD_H; sy++) {
    float dcy = (float)sy - (float)SCREEN_CY;
    for (int sx = 0; sx < GAD_W; sx++) {
      float dcx = (float)sx - (float)SCREEN_CX;
      float r2 = dcx * dcx + dcy * dcy;

      // Skip pixels strictly inside the opaque circular dial (r < 174) for speed
      if (r2 < 174.0f * 174.0f) {
        s_bg_buf[sy * GAD_W + sx] = col_void;
        continue;
      }

      float dist = sqrtf(r2);

      // 1. Continuous warm bronze ambient halo radiating smoothly around the entire dial
      float halo_t = 1.0f - smoothstepf(176.0f, 265.0f, dist);
      uint16_t px = blend565(col_void, col_halo, halo_t * 0.72f);

      // 2. Determine which quadrant's corner spandrel governs this pixel
      int cid = (sx >= SCREEN_CX ? 1 : 0) + (sy >= SCREEN_CY ? 2 : 0);
      float d = corner_spandrel_sdf(sx, sy, cid);

      // Generous 32px smooth blur feathering into the warm ambient halo (no harsh edges!)
      if (d < 22.0f) {
        bool pressed = (cid == s_pressed_corner);
        uint32_t hex = CORNER_COLORS[cid];
        uint8_t ar = (hex >> 16) & 0xFF;
        uint8_t ag = (hex >> 8) & 0xFF;
        uint8_t ab = hex & 0xFF;

        uint16_t core_hi = rgb888_to_565(hex);
        uint16_t core_lo = rgb888_to_565(((uint32_t)(ar * 58 / 100) << 16) |
                                         ((uint32_t)(ag * 52 / 100) << 8) |
                                         (ab * 46 / 100));

        float grad = smoothstepf(178.0f, 285.0f, dist);
        uint16_t body = blend565(core_hi, core_lo, grad * 0.6f);
        if (pressed) body = blend565(body, col_press_hi, 0.42f);

        // Smooth inner core + soft ambient outer feather
        float core_w = 1.0f - smoothstepf(-12.0f, 8.0f, d);
        float aura_w = (1.0f - smoothstepf(-6.0f, 22.0f, d)) * 0.30f;
        float alpha = constrain(core_w * (pressed ? 0.96f : 0.80f) + aura_w * (1.0f - core_w), 0.0f, 1.0f);

        // Subtle satin frosted highlight along the concave dial arc
        float arc_sheen = (dist < 196.0f && d < 2.0f && d > -10.0f) ? 0.22f : 0.0f;
        uint16_t lit = blend565(body, col_press_hi, arc_sheen);

        px = blend565(px, lit, alpha);
      }

      s_bg_buf[sy * GAD_W + sx] = px;
    }
  }

  lv_obj_invalidate(s_bg_canvas);
}

static int hit_test_corner(int x, int y) {
  float dx = (float)x - (float)SCREEN_CX;
  float dy = (float)y - (float)SCREEN_CY;
  // Ignore taps inside the circular dial
  if (dx * dx + dy * dy < 176.0f * 176.0f) return -1;
  // Ignore top-center Chrono pill area
  if (y < 60 && x > 142 && x < 268) return -1;
  return (x >= SCREEN_CX ? 1 : 0) + (y >= SCREEN_CY ? 2 : 0);
}

static void bg_touch_cb(lv_event_t *e) {
  lv_event_code_t code = lv_event_get_code(e);
  lv_indev_t *indev = lv_indev_active();
  lv_point_t pt = { SCREEN_CX, SCREEN_CY };
  if (indev) lv_indev_get_point(indev, &pt);

  if (code == LV_EVENT_PRESSED) {
    int cid = hit_test_corner(pt.x, pt.y);
    if (cid != s_pressed_corner) {
      s_pressed_corner = cid;
      render_unified_background();
    }
  } else if (code == LV_EVENT_PRESS_LOST || code == LV_EVENT_RELEASED) {
    if (s_pressed_corner != -1) {
      s_pressed_corner = -1;
      render_unified_background();
    }
  } else if (code == LV_EVENT_CLICKED) {
    int cid = hit_test_corner(pt.x, pt.y);
    if (s_pressed_corner != -1) {
      s_pressed_corner = -1;
      render_unified_background();
    }
    if (cid >= 0 && cid < 4) {
      gadigaram_open_submenu(CORNER_TARGETS[cid]);
    }
  }
}

static void draw_subdial(uint16_t *buf, int cx, int cy, int r, int num_ticks, float hand_angle_rad, uint16_t hand_col, uint16_t ring_col) {
  const uint16_t sub_bg = rgb888_to_565(0x101318);
  const uint16_t sub_in = rgb888_to_565(0x1D222C);
  fill_circle(buf, DIAL_SIZE, DIAL_SIZE, cx, cy, r, sub_bg);
  draw_circle_ring(buf, DIAL_SIZE, DIAL_SIZE, cx, cy, r, 2, ring_col);
  draw_circle_ring(buf, DIAL_SIZE, DIAL_SIZE, cx, cy, r - 3, 1, sub_in);

  for (int i = 0; i < num_ticks; i++) {
    float a = (i * (360.0f / (float)num_ticks) - 90.0f) * 0.01745329f;
    bool major = (num_ticks == 7) ? true : (i % 3 == 0);
    float r_in = major ? (r - 9) : (r - 5);
    float r_out = r - 2;
    uint16_t tc = major ? rgb888_to_565(0xD4AF6A) : rgb888_to_565(0x6E7785);
    draw_thick_line(buf, DIAL_SIZE, DIAL_SIZE,
                    cx + cosf(a) * r_in, cy + sinf(a) * r_in,
                    cx + cosf(a) * r_out, cy + sinf(a) * r_out, 0, tc);
  }
  draw_thick_line(buf, DIAL_SIZE, DIAL_SIZE,
                  cx, cy,
                  cx + cosf(hand_angle_rad) * (r - 10), cy + sinf(hand_angle_rad) * (r - 10),
                  1.2f, hand_col);
  fill_circle(buf, DIAL_SIZE, DIAL_SIZE, cx, cy, 3, rgb888_to_565(0xD4AF6A));
}

static void render_analog_dial(const GadTime &t, int batt_pct) {
  if (!s_dial_buf) return;

  const uint16_t col_midnight  = rgb888_to_565(0x141820);
  const uint16_t col_sunburst  = rgb888_to_565(0x1D2330);
  const uint16_t col_chapter   = rgb888_to_565(0x0E1117);
  const uint16_t col_brass     = rgb888_to_565(0xD4AF6A);
  const uint16_t col_brass_dim = rgb888_to_565(0x7A6642);
  const uint16_t col_lume      = rgb888_to_565(0xF2ECE0);
  const uint16_t col_steel     = rgb888_to_565(0x5A82B8);
  const uint16_t col_racing_gr = rgb888_to_565(0x4F9B74);
  const uint16_t col_chrono_or = rgb888_to_565(0xE85D22);

  for (int i = 0; i < DIAL_SIZE * DIAL_SIZE; i++) s_dial_buf[i] = C565_VOID;

  fill_circle(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 175, col_chapter);
  fill_circle(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 146, col_midnight);
  fill_circle(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 96, col_sunburst);
  draw_circle_ring(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 178, 3, col_brass);
  draw_circle_ring(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 173, 2, col_brass_dim);
  draw_circle_ring(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 145, 1, rgb888_to_565(0x2B3242));

  for (int i = 0; i < 60; i++) {
    float a = (i * 6.0f - 90.0f) * 0.01745329f;
    bool is_cardinal = (i % 15 == 0);
    bool is_five = (i % 5 == 0);
    float r_out = 168.0f;
    float r_in = is_cardinal ? 150.0f : (is_five ? 154.0f : 161.0f);
    uint16_t tc = is_cardinal ? col_lume : (is_five ? col_brass : rgb888_to_565(0x5A6373));
    float hw = is_cardinal ? 2.0f : (is_five ? 1.2f : 0.0f);
    draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                    DIAL_CX + cosf(a) * r_in, DIAL_CY + sinf(a) * r_in,
                    DIAL_CX + cosf(a) * r_out, DIAL_CY + sinf(a) * r_out,
                    hw, tc);
  }

  // Left (9 o'clock): BATT
  float batt_ang = ((batt_pct / 100.0f) * 300.0f - 240.0f) * 0.01745329f;
  draw_subdial(s_dial_buf, DIAL_CX - 68, DIAL_CY + 6, 36, 12, batt_ang,
               batt_pct <= 20 ? col_chrono_or : col_racing_gr,
               batt_pct <= 20 ? col_chrono_or : rgb888_to_565(0x3B6E54));

  // Right (3 o'clock): 24H
  float h24_ang = (((t.hour + t.minute / 60.0f) / 24.0f) * 360.0f - 90.0f) * 0.01745329f;
  draw_subdial(s_dial_buf, DIAL_CX + 68, DIAL_CY + 6, 36, 12, h24_ang, col_steel, rgb888_to_565(0x3B567A));

  // Bottom (6 o'clock): DAY OF WEEK
  float day_ang = ((t.weekday % 7) * (360.0f / 7.0f) - 90.0f) * 0.01745329f;
  draw_subdial(s_dial_buf, DIAL_CX, DIAL_CY + 74, 34, 7, day_ang, col_chrono_or, col_brass_dim);

  // Main Hour Hand
  float hour_ang = (((t.hour % 12) + t.minute / 60.0f) * 30.0f - 90.0f) * 0.01745329f;
  draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                  DIAL_CX - cosf(hour_ang) * 16.0f, DIAL_CY - sinf(hour_ang) * 16.0f,
                  DIAL_CX + cosf(hour_ang) * 88.0f, DIAL_CY + sinf(hour_ang) * 88.0f,
                  4.2f, col_brass);
  draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                  DIAL_CX + cosf(hour_ang) * 14.0f, DIAL_CY + sinf(hour_ang) * 14.0f,
                  DIAL_CX + cosf(hour_ang) * 72.0f, DIAL_CY + sinf(hour_ang) * 72.0f,
                  1.3f, col_lume);

  // Main Minute Hand
  float min_ang = ((t.minute + t.second / 60.0f) * 6.0f - 90.0f) * 0.01745329f;
  draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                  DIAL_CX - cosf(min_ang) * 20.0f, DIAL_CY - sinf(min_ang) * 20.0f,
                  DIAL_CX + cosf(min_ang) * 128.0f, DIAL_CY + sinf(min_ang) * 128.0f,
                  3.0f, col_lume);
  draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                  DIAL_CX + cosf(min_ang) * 16.0f, DIAL_CY + sinf(min_ang) * 16.0f,
                  DIAL_CX + cosf(min_ang) * 110.0f, DIAL_CY + sinf(min_ang) * 110.0f,
                  0.8f, col_midnight);

  // Sweep Second Hand
  float sec_ang = (t.second * 6.0f - 90.0f) * 0.01745329f;
  draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                  DIAL_CX - cosf(sec_ang) * 26.0f, DIAL_CY - sinf(sec_ang) * 26.0f,
                  DIAL_CX + cosf(sec_ang) * 146.0f, DIAL_CY + sinf(sec_ang) * 146.0f,
                  1.0f, col_chrono_or);

  // Center pinion cap
  fill_circle(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 8, col_brass);
  fill_circle(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 3, col_midnight);

  lv_obj_invalidate(s_dial_canvas);
}

static void chrono_pill_cb(lv_event_t *) {
  gadigaram_open_submenu(SCR_CHRONO);
}

static void place_corner_label(int x, int y, const char *title, const char *sub) {
  lv_obj_t *dot = lv_obj_create(s_bg_canvas);
  lv_obj_set_size(dot, 5, 5);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(dot, lv_color_hex(0xFFF6E6), 0);
  lv_obj_set_style_border_width(dot, 0, 0);
  lv_obj_clear_flag(dot, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
  lv_obj_set_pos(dot, x + 20, y - 10);

  lv_obj_t *t = lv_label_create(s_bg_canvas);
  lv_label_set_text(t, title);
  lv_obj_set_style_text_font(t, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(t, lv_color_hex(0xFFF8EC), 0);
  lv_obj_set_style_text_letter_space(t, 1, 0);
  lv_obj_set_pos(t, x, y);

  lv_obj_t *s = lv_label_create(s_bg_canvas);
  lv_label_set_text(s, sub);
  lv_obj_set_style_text_font(s, &lv_font_montserrat_8, 0);
  lv_obj_set_style_text_color(s, lv_color_hex(0xEFE0C6), 0);
  lv_obj_set_style_text_letter_space(s, 1, 0);
  lv_obj_set_pos(s, x, y + 15);
}

lv_obj_t *ui_watch_create() {
  s_scr = lv_obj_create(NULL);
  gad_style_screen(s_scr, COL_VOID_HEX);

  // --- 1. Unified Full-Screen 410x502 Seamless Ambient + Corner Canvas ---
  s_bg_buf = (uint16_t *)heap_caps_malloc(GAD_W * GAD_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s_bg_buf) {
    s_bg_canvas = lv_canvas_create(s_scr);
    lv_canvas_set_buffer(s_bg_canvas, s_bg_buf, GAD_W, GAD_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_bg_canvas, 0, 0);
    lv_obj_add_flag(s_bg_canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_bg_canvas, bg_touch_cb, LV_EVENT_ALL, NULL);

    render_unified_background();

    // Place crisp typography inside the luminous warm core of all 4 corners
    place_corner_label(40, 46, "CTRL", "PANEL");
    place_corner_label(GAD_W - 92, 46, "MUSIC", "AUDIO");
    place_corner_label(36, GAD_H - 68, "GEMINI", "LIVE AI");
    place_corner_label(GAD_W - 88, GAD_H - 68, "CALC", "MATH");
  }

  // --- 2. Centerpiece Circular Analog Chronometer Dial ---
  s_dial_buf = (uint16_t *)heap_caps_malloc(DIAL_SIZE * DIAL_SIZE * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s_dial_buf) {
    s_dial_canvas = lv_canvas_create(s_scr);
    lv_canvas_set_buffer(s_dial_canvas, s_dial_buf, DIAL_SIZE, DIAL_SIZE, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_dial_canvas, (GAD_W - DIAL_SIZE) / 2, (GAD_H - DIAL_SIZE) / 2);
    lv_obj_set_style_radius(s_dial_canvas, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(s_dial_canvas, true, 0);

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

    lv_obj_t *dial_tag = lv_label_create(s_dial_canvas);
    lv_label_set_text(dial_tag, "GADIGARAM");
    lv_obj_set_style_text_font(dial_tag, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(dial_tag, LV_COL_SAND, 0);
    lv_obj_set_style_text_letter_space(dial_tag, 2, 0);
    lv_obj_align(dial_tag, LV_ALIGN_TOP_MID, 0, 56);

    // Sub-dial labels & live values
    lv_obj_t *b_tag = lv_label_create(s_dial_canvas);
    lv_label_set_text(b_tag, "BATT");
    lv_obj_set_style_text_font(b_tag, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(b_tag, LV_COL_SAND, 0);
    lv_obj_set_pos(b_tag, DIAL_CX - 84, DIAL_CY - 45);

    s_batt_val_lbl = lv_label_create(s_dial_canvas);
    lv_label_set_text(s_batt_val_lbl, "85%");
    lv_obj_set_style_text_font(s_batt_val_lbl, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(s_batt_val_lbl, LV_COL_CHALK, 0);
    lv_obj_set_pos(s_batt_val_lbl, DIAL_CX - 82, DIAL_CY + 17);

    lv_obj_t *h_tag = lv_label_create(s_dial_canvas);
    lv_label_set_text(h_tag, "24H");
    lv_obj_set_style_text_font(h_tag, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(h_tag, LV_COL_SAND, 0);
    lv_obj_set_pos(h_tag, DIAL_CX + 56, DIAL_CY - 45);

    s_h24_val_lbl = lv_label_create(s_dial_canvas);
    lv_label_set_text(s_h24_val_lbl, "12H");
    lv_obj_set_style_text_font(s_h24_val_lbl, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(s_h24_val_lbl, LV_COL_CHALK, 0);
    lv_obj_set_pos(s_h24_val_lbl, DIAL_CX + 54, DIAL_CY + 17);

    lv_obj_t *d_tag = lv_label_create(s_dial_canvas);
    lv_label_set_text(d_tag, "DAY");
    lv_obj_set_style_text_font(d_tag, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(d_tag, LV_COL_ORANGE, 0);
    lv_obj_align(d_tag, LV_ALIGN_CENTER, 0, 26);

    s_day_val_lbl = lv_label_create(s_dial_canvas);
    lv_label_set_text(s_day_val_lbl, "SAT");
    lv_obj_set_style_text_font(s_day_val_lbl, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(s_day_val_lbl, LV_COL_CHALK, 0);
    lv_obj_align(s_day_val_lbl, LV_ALIGN_CENTER, 0, 86);
  }

  // --- 3. Top-Center Date & Chrono Pill ---
  lv_obj_t *date_btn = lv_btn_create(s_scr);
  lv_obj_set_size(date_btn, 108, 38);
  lv_obj_align(date_btn, LV_ALIGN_TOP_MID, 0, 12);
  lv_obj_set_style_radius(date_btn, 19, 0);
  lv_obj_set_style_bg_color(date_btn, lv_color_hex(0x282015), 0);
  lv_obj_set_style_border_color(date_btn, lv_color_hex(0xC89646), 0);
  lv_obj_set_style_border_width(date_btn, 1, 0);
  lv_obj_set_style_border_opa(date_btn, LV_OPA_60, 0);
  lv_obj_set_style_shadow_width(date_btn, 0, 0);
  lv_obj_set_style_translate_y(date_btn, 2, LV_STATE_PRESSED);
  lv_obj_clear_flag(date_btn, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(date_btn, chrono_pill_cb, LV_EVENT_CLICKED, NULL);

  s_date_lbl = lv_label_create(date_btn);
  lv_label_set_text(s_date_lbl, "28 NOV");
  lv_obj_set_style_text_font(s_date_lbl, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(s_date_lbl, LV_COL_SAND, 0);
  lv_obj_set_style_text_letter_space(s_date_lbl, 2, 0);
  lv_obj_align(s_date_lbl, LV_ALIGN_CENTER, 0, -5);

  lv_obj_t *ch_sub = lv_label_create(date_btn);
  lv_label_set_text(ch_sub, "CHRONO");
  lv_obj_set_style_text_font(ch_sub, &lv_font_montserrat_8, 0);
  lv_obj_set_style_text_color(ch_sub, LV_COL_MUTED, 0);
  lv_obj_set_style_text_letter_space(ch_sub, 1, 0);
  lv_obj_align(ch_sub, LV_ALIGN_CENTER, 0, 8);

  s_chrono_dot = lv_obj_create(date_btn);
  lv_obj_set_size(s_chrono_dot, 6, 6);
  lv_obj_set_style_radius(s_chrono_dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(s_chrono_dot, LV_COL_ORANGE, 0);
  lv_obj_set_style_border_width(s_chrono_dot, 0, 0);
  lv_obj_align(s_chrono_dot, LV_ALIGN_TOP_RIGHT, -6, 6);
  lv_obj_add_flag(s_chrono_dot, LV_OBJ_FLAG_HIDDEN);

  return s_scr;
}

void ui_watch_update(const GadTime &t, const GadPowerInfo &pwr) {
  static const char *DAYS[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
  static const char *MONTHS[12] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                    "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };

  if (t.day != s_last_day) {
    s_last_day = t.day;
    char dbuf[16];
    int m = constrain((int)t.month, 1, 12) - 1;
    snprintf(dbuf, sizeof(dbuf), "%02u %s", t.day, MONTHS[m]);
    lv_label_set_text(s_date_lbl, dbuf);
    lv_label_set_text(s_day_val_lbl, DAYS[t.weekday % 7]);
  }

  if (t.second != s_last_sec) {
    s_last_sec = t.second;
    render_analog_dial(t, pwr.battery_percent);

    char buf[12];
    snprintf(buf, sizeof(buf), "%d%%", pwr.battery_percent);
    lv_label_set_text(s_batt_val_lbl, buf);

    snprintf(buf, sizeof(buf), "%02uH", t.hour);
    lv_label_set_text(s_h24_val_lbl, buf);

    lv_label_set_text(s_day_val_lbl, DAYS[t.weekday % 7]);

    if (chrono_has_active_timer_or_alarm()) {
      lv_obj_clear_flag(s_chrono_dot, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(s_chrono_dot, LV_OBJ_FLAG_HIDDEN);
    }
  }
}
