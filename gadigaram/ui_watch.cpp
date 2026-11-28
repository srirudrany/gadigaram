#include "ui_watch.h"
#include "gadigaram_theme.h"
#include "ui_chrono.h"
#include <math.h>

// Centerpiece round mechanical dial (360 x 360 centered on 410 x 502)
#define DIAL_SIZE 360
#define DIAL_CX   (DIAL_SIZE / 2)
#define DIAL_CY   (DIAL_SIZE / 2)
#define SCREEN_CX (GAD_W / 2)
#define SCREEN_CY (GAD_H / 2)

// Timeless Vintage Monochrome Horological Palette (matches attached reference image)
#define VINT_INK_HEX       0x0D0C0A  // Deep Etched Ink Black
#define VINT_PARCH_HEX     0xD8CEB8  // Aged Bone / Vintage Parchment
#define VINT_PARCH_LO_HEX  0xC5BAA2  // Subtle Aged Paper / Brass Patina
#define VINT_PATINA_HEX    0x7E7562  // Etched Mechanical Hairline / Mid-tone
#define VINT_DARK_HEX      0x221F1A  // Recessed Dial Well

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

static lv_obj_t *s_corner_lbls[4] = { nullptr };
static lv_obj_t *s_corner_subs[4] = { nullptr };

static int s_pressed_corner = -1; // -1 none, 0=TL, 1=TR, 2=BL, 3=BR
static uint8_t s_last_sec = 255;
static uint8_t s_last_day = 255;
static uint32_t s_sec_anchor_ms = 0;
static uint32_t s_last_draw_ms = 0;
static uint32_t s_wake_anim_start_ms = 0;
static bool s_wake_anim_active = false;

void ui_watch_trigger_wake_anim() {
  s_wake_anim_start_ms = millis();
  s_wake_anim_active = true;
  if (s_dial_canvas) {
    lv_obj_set_style_transform_pivot_x(s_dial_canvas, DIAL_CX, 0);
    lv_obj_set_style_transform_pivot_y(s_dial_canvas, DIAL_CY, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_dial_canvas);
    lv_anim_set_values(&a, 244, 256); // Subtle Apple Watch wake scale-in (95% -> 100%)
    lv_anim_set_duration(&a, 260);
    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
    lv_anim_set_exec_cb(&a, [](void *var, int32_t v) {
      lv_obj_set_style_transform_scale((lv_obj_t *)var, v, 0);
    });
    lv_anim_start(&a);
  }
}

static const ScreenId CORNER_TARGETS[4] = {
  SCR_CTRL, SCR_MUSIC, SCR_GEMINI, SCR_CALC
};

static inline void px_set(uint16_t *buf, int w, int h, int x, int y, uint16_t c) {
  if ((unsigned)x < (unsigned)w && (unsigned)y < (unsigned)h) {
    buf[y * w + x] = c;
  }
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

// Signed distance (< 0 inside) of the unified rounded vintage parchment watch plate
// Matches the physical 2.06" AMOLED glass curvature (margin=8, radius=82)
static float outer_plate_sdf(int sx, int sy) {
  const float margin = 8.0f;
  const float r = 82.0f;
  float hx = (GAD_W * 0.5f) - margin - r;
  float hy = (GAD_H * 0.5f) - margin - r;
  float qx = fabsf((float)sx - (GAD_W * 0.5f)) - hx;
  float qy = fabsf((float)sy - (GAD_H * 0.5f)) - hy;
  float ox = max(qx, 0.0f);
  float oy = max(qy, 0.0f);
  return sqrtf(ox * ox + oy * oy) + min(max(qx, qy), 0.0f) - r;
}

// Renders the vintage engraved aged-parchment full-screen instrument plate
// with etched dark-ink corner spandrel divisions and classic mechanical framing
static void render_vintage_plate() {
  if (!s_bg_buf) return;

  const uint16_t col_ink      = rgb888_to_565(VINT_INK_HEX);
  const uint16_t col_parch    = rgb888_to_565(VINT_PARCH_HEX);
  const uint16_t col_parch_lo = rgb888_to_565(VINT_PARCH_LO_HEX);
  const uint16_t col_patina   = rgb888_to_565(VINT_PATINA_HEX);

  for (int sy = 0; sy < GAD_H; sy++) {
    float dcy = (float)sy - (float)SCREEN_CY;
    for (int sx = 0; sx < GAD_W; sx++) {
      float dcx = (float)sx - (float)SCREEN_CX;
      float r2 = dcx * dcx + dcy * dcy;

      // Inside circular dial area -> dark ink base (dial canvas sits on top)
      if (r2 < 177.0f * 177.0f) {
        s_bg_buf[sy * GAD_W + sx] = col_ink;
        continue;
      }

      float d_plate = outer_plate_sdf(sx, sy);
      if (d_plate > 0.0f) {
        // Pure ink black outside the vintage plate edge
        s_bg_buf[sy * GAD_W + sx] = col_ink;
        continue;
      }

      float dist = sqrtf(r2);
      int cid = (sx >= SCREEN_CX ? 1 : 0) + (sy >= SCREEN_CY ? 2 : 0);
      bool is_pressed = (cid == s_pressed_corner);

      // Subtle vintage paper grain / stipple texture (timeless printed-engraving feel)
      bool grain = (((sx * 7 + sy * 13) & 31) == 0);
      uint16_t px = is_pressed ? col_ink : (grain ? col_parch_lo : col_parch);

      // Crisp double-etched outer bezel rule matching the display curvature
      if (d_plate > -3.0f) {
        px = col_ink;
      } else if (d_plate > -6.0f && d_plate <= -4.5f) {
        px = is_pressed ? col_parch : col_patina;
      }

      // Crisp double-etched circular bezel framing the central chronometer dial
      if (dist >= 177.0f && dist < 181.0f) {
        px = col_ink;
      } else if (dist >= 184.0f && dist < 186.0f) {
        px = is_pressed ? col_parch : col_ink;
      }

      // Etched vintage corner divider hairlines (vertical & horizontal ticks separating the 4 corners)
      bool on_top_div = (sy < 68 && (sx == 146 || sx == 264));
      bool on_bot_div = (sy > GAD_H - 68 && (sx == SCREEN_CX));
      bool on_mid_div = (abs(sy - SCREEN_CY) <= 1 && dist >= 186.0f);
      if (on_top_div || on_bot_div || on_mid_div) {
        px = col_ink;
      }

      s_bg_buf[sy * GAD_W + sx] = px;
    }
  }

  // Update corner text polarity when pressed (vintage e-ink invert effect)
  for (int i = 0; i < 4; i++) {
    bool inv = (i == s_pressed_corner);
    if (s_corner_lbls[i]) {
      lv_obj_set_style_text_color(s_corner_lbls[i], lv_color_hex(inv ? VINT_PARCH_HEX : VINT_INK_HEX), 0);
    }
    if (s_corner_subs[i]) {
      lv_obj_set_style_text_color(s_corner_subs[i], lv_color_hex(inv ? VINT_PARCH_LO_HEX : VINT_PATINA_HEX), 0);
    }
  }

  lv_obj_invalidate(s_bg_canvas);
}

static int hit_test_corner(int x, int y) {
  float dx = (float)x - (float)SCREEN_CX;
  float dy = (float)y - (float)SCREEN_CY;
  if (dx * dx + dy * dy < 178.0f * 178.0f) return -1;
  if (y < 64 && x > 146 && x < 264) return -1;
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
      render_vintage_plate();
    }
  } else if (code == LV_EVENT_PRESS_LOST || code == LV_EVENT_RELEASED) {
    if (s_pressed_corner != -1) {
      s_pressed_corner = -1;
      render_vintage_plate();
    }
  } else if (code == LV_EVENT_CLICKED) {
    int cid = hit_test_corner(pt.x, pt.y);
    if (s_pressed_corner != -1) {
      s_pressed_corner = -1;
      render_vintage_plate();
    }
    if (cid >= 0 && cid < 4) {
      gadigaram_open_submenu(CORNER_TARGETS[cid]);
    }
  }
}

static void draw_vintage_subdial(uint16_t *buf, int cx, int cy, int r, int num_ticks, float hand_angle_rad) {
  const uint16_t col_ink    = rgb888_to_565(VINT_INK_HEX);
  const uint16_t col_parch  = rgb888_to_565(VINT_PARCH_HEX);
  const uint16_t col_patina = rgb888_to_565(VINT_PATINA_HEX);

  fill_circle(buf, DIAL_SIZE, DIAL_SIZE, cx, cy, r, col_ink);
  draw_circle_ring(buf, DIAL_SIZE, DIAL_SIZE, cx, cy, r, 2, col_parch);
  draw_circle_ring(buf, DIAL_SIZE, DIAL_SIZE, cx, cy, r - 4, 1, col_patina);

  for (int i = 0; i < num_ticks; i++) {
    float a = (i * (360.0f / (float)num_ticks) - 90.0f) * 0.01745329f;
    bool major = (num_ticks == 7) ? true : (i % 3 == 0);
    float r_in = major ? (r - 10) : (r - 6);
    float r_out = r - 2;
    draw_thick_line(buf, DIAL_SIZE, DIAL_SIZE,
                    cx + cosf(a) * r_in, cy + sinf(a) * r_in,
                    cx + cosf(a) * r_out, cy + sinf(a) * r_out,
                    0, major ? col_parch : col_patina);
  }
  // Classic slender parchment sub-hand
  draw_thick_line(buf, DIAL_SIZE, DIAL_SIZE,
                  cx, cy,
                  cx + cosf(hand_angle_rad) * (r - 10), cy + sinf(hand_angle_rad) * (r - 10),
                  1.2f, col_parch);
  fill_circle(buf, DIAL_SIZE, DIAL_SIZE, cx, cy, 3, col_parch);
  fill_circle(buf, DIAL_SIZE, DIAL_SIZE, cx, cy, 1, col_ink);
}

// Timeless engraved mechanical chronometer dial with 20 FPS Swiss Spring-Drive sweep
// and subtle rotating inner escapement ring + Apple spring-overshoot wake choreography
static void render_analog_dial(const GadTime &t, float frac_sec, int batt_pct) {
  if (!s_dial_buf) return;

  const uint16_t col_ink      = rgb888_to_565(VINT_INK_HEX);
  const uint16_t col_dark     = rgb888_to_565(VINT_DARK_HEX);
  const uint16_t col_parch    = rgb888_to_565(VINT_PARCH_HEX);
  const uint16_t col_parch_lo = rgb888_to_565(VINT_PARCH_LO_HEX);
  const uint16_t col_patina   = rgb888_to_565(VINT_PATINA_HEX);

  for (int i = 0; i < DIAL_SIZE * DIAL_SIZE; i++) s_dial_buf[i] = col_ink;

  // Concentric engraved vintage railroad minute track & mechanical rings
  fill_circle(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 176, col_parch);
  fill_circle(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 169, col_ink);
  fill_circle(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 148, col_dark);
  draw_circle_ring(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 149, 2, col_parch);
  draw_circle_ring(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 142, 1, col_patina);
  draw_circle_ring(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 108, 1, rgb888_to_565(0x3A352C));

  // Subtle live rotating engraved inner gear/escapement ticks (moves smoothly with seconds)
  float smooth_sec = (float)t.second + frac_sec;
  float gear_phase = smooth_sec * 0.10472f; // 1 rev per minute
  const uint16_t col_gear = rgb888_to_565(0x4A4337);
  for (int i = 0; i < 24; i++) {
    float ga = gear_phase + (i * 15.0f) * 0.01745329f;
    draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                    DIAL_CX + cosf(ga) * 103.0f, DIAL_CY + sinf(ga) * 103.0f,
                    DIAL_CX + cosf(ga) * 108.0f, DIAL_CY + sinf(ga) * 108.0f,
                    0, col_gear);
  }

  // 60 fine engraved ticks on the outer ink chapter ring
  for (int i = 0; i < 60; i++) {
    float a = (i * 6.0f - 90.0f) * 0.01745329f;
    bool is_cardinal = (i % 15 == 0);
    bool is_five = (i % 5 == 0);
    float r_out = 167.0f;
    float r_in = is_cardinal ? 151.0f : (is_five ? 154.0f : 160.0f);
    uint16_t tc = is_cardinal ? col_parch : (is_five ? col_parch_lo : col_patina);
    float hw = is_cardinal ? 2.0f : (is_five ? 1.2f : 0.0f);
    draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                    DIAL_CX + cosf(a) * r_in, DIAL_CY + sinf(a) * r_in,
                    DIAL_CX + cosf(a) * r_out, DIAL_CY + sinf(a) * r_out,
                    hw, tc);
  }

  // Spring-overshoot wake choreography (hands glide & settle smoothly on wake!)
  float wake_offset_rad = 0.0f;
  if (s_wake_anim_active) {
    uint32_t dt = millis() - s_wake_anim_start_ms;
    if (dt >= 380) {
      s_wake_anim_active = false;
    } else {
      float p = (float)dt / 380.0f;
      // Damped harmonic spring settling to 0
      wake_offset_rad = expf(-5.5f * p) * cosf(p * 7.5f) * 0.32f;
    }
  }

  // Three classic recessed monochrome mechanical sub-dials:
  float batt_ang = ((batt_pct / 100.0f) * 300.0f - 240.0f) * 0.01745329f - wake_offset_rad;
  draw_vintage_subdial(s_dial_buf, DIAL_CX - 66, DIAL_CY + 6, 36, 12, batt_ang);

  float h24_ang = (((t.hour + t.minute / 60.0f) / 24.0f) * 360.0f - 90.0f) * 0.01745329f - wake_offset_rad;
  draw_vintage_subdial(s_dial_buf, DIAL_CX + 66, DIAL_CY + 6, 36, 12, h24_ang);

  float day_ang = ((t.weekday % 7) * (360.0f / 7.0f) - 90.0f) * 0.01745329f - wake_offset_rad;
  draw_vintage_subdial(s_dial_buf, DIAL_CX, DIAL_CY + 72, 34, 7, day_ang);

  // Classic Vintage Skeletonized Hour Hand
  float hour_ang = (((t.hour % 12) + t.minute / 60.0f) * 30.0f - 90.0f) * 0.01745329f - wake_offset_rad * 0.5f;
  draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                  DIAL_CX - cosf(hour_ang) * 16.0f, DIAL_CY - sinf(hour_ang) * 16.0f,
                  DIAL_CX + cosf(hour_ang) * 86.0f, DIAL_CY + sinf(hour_ang) * 86.0f,
                  4.5f, col_parch);
  draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                  DIAL_CX + cosf(hour_ang) * 14.0f, DIAL_CY + sinf(hour_ang) * 14.0f,
                  DIAL_CX + cosf(hour_ang) * 70.0f, DIAL_CY + sinf(hour_ang) * 70.0f,
                  1.5f, col_ink);

  // Classic Vintage Tapered Minute Hand
  float min_ang = ((t.minute + smooth_sec / 60.0f) * 6.0f - 90.0f) * 0.01745329f - wake_offset_rad * 0.8f;
  draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                  DIAL_CX - cosf(min_ang) * 20.0f, DIAL_CY - sinf(min_ang) * 20.0f,
                  DIAL_CX + cosf(min_ang) * 126.0f, DIAL_CY + sinf(min_ang) * 126.0f,
                  3.2f, col_parch);
  draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                  DIAL_CX + cosf(min_ang) * 18.0f, DIAL_CY + sinf(min_ang) * 18.0f,
                  DIAL_CX + cosf(min_ang) * 108.0f, DIAL_CY + sinf(min_ang) * 108.0f,
                  1.0f, col_ink);

  // Silky 20 FPS Spring-Drive Sweep Second Hand
  float sec_ang = (smooth_sec * 6.0f - 90.0f) * 0.01745329f - wake_offset_rad * 1.4f;
  draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                  DIAL_CX - cosf(sec_ang) * 28.0f, DIAL_CY - sinf(sec_ang) * 28.0f,
                  DIAL_CX + cosf(sec_ang) * 144.0f, DIAL_CY + sinf(sec_ang) * 144.0f,
                  0.8f, col_parch_lo);

  // Machined Center Pinion
  fill_circle(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 8, col_parch);
  fill_circle(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 3, col_ink);

  lv_obj_invalidate(s_dial_canvas);
}

static void chrono_pill_cb(lv_event_t *) {
  gadigaram_open_submenu(SCR_CHRONO);
}

static void place_corner_engraving(int idx, int x, int y, const char *title, const char *sub) {
  lv_obj_t *t = lv_label_create(s_bg_canvas);
  lv_label_set_text(t, title);
  lv_obj_set_style_text_font(t, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(t, lv_color_hex(VINT_INK_HEX), 0);
  lv_obj_set_style_text_letter_space(t, 1, 0);
  lv_obj_set_pos(t, x, y);
  s_corner_lbls[idx] = t;

  lv_obj_t *s = lv_label_create(s_bg_canvas);
  lv_label_set_text(s, sub);
  lv_obj_set_style_text_font(s, &lv_font_montserrat_8, 0);
  lv_obj_set_style_text_color(s, lv_color_hex(VINT_PATINA_HEX), 0);
  lv_obj_set_style_text_letter_space(s, 1, 0);
  lv_obj_set_pos(s, x, y + 15);
  s_corner_subs[idx] = s;
}

lv_obj_t *ui_watch_create() {
  s_scr = lv_obj_create(NULL);
  gad_style_screen(s_scr, VINT_INK_HEX);

  // --- 1. Full-Screen Timeless Vintage Parchment & Ink Engraved Plate ---
  s_bg_buf = (uint16_t *)heap_caps_malloc(GAD_W * GAD_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s_bg_buf) {
    s_bg_canvas = lv_canvas_create(s_scr);
    lv_canvas_set_buffer(s_bg_canvas, s_bg_buf, GAD_W, GAD_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_bg_canvas, 0, 0);
    lv_obj_add_flag(s_bg_canvas, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_bg_canvas, bg_touch_cb, LV_EVENT_ALL, NULL);

    // Engraved dark-ink corner shortcut labels inside the 4 parchment spandrels
    place_corner_engraving(0, 44, 42, "CTRL", "PANEL");
    place_corner_engraving(1, GAD_W - 96, 42, "MUSIC", "AUDIO");
    place_corner_engraving(2, 40, GAD_H - 68, "GEMINI", "LIVE AI");
    place_corner_engraving(3, GAD_W - 92, GAD_H - 68, "CALC", "MATH");

    render_vintage_plate();
  }

  // --- 2. Centerpiece Circular Vintage Mechanical Dial ---
  s_dial_buf = (uint16_t *)heap_caps_malloc(DIAL_SIZE * DIAL_SIZE * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s_dial_buf) {
    s_dial_canvas = lv_canvas_create(s_scr);
    lv_canvas_set_buffer(s_dial_canvas, s_dial_buf, DIAL_SIZE, DIAL_SIZE, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_dial_canvas, (GAD_W - DIAL_SIZE) / 2, (GAD_H - DIAL_SIZE) / 2);
    lv_obj_set_style_radius(s_dial_canvas, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(s_dial_canvas, true, 0);

    // Cardinal numerals in aged bone
    const char *nums[4] = { "12", "3", "6", "9" };
    const lv_align_t algn[4] = { LV_ALIGN_TOP_MID, LV_ALIGN_RIGHT_MID, LV_ALIGN_BOTTOM_MID, LV_ALIGN_LEFT_MID };
    const int ox[4] = { 0, -28, 0, 28 };
    const int oy[4] = { 26, 0, -26, 0 };
    for (int i = 0; i < 4; i++) {
      lv_obj_t *n = lv_label_create(s_dial_canvas);
      lv_label_set_text(n, nums[i]);
      lv_obj_set_style_text_font(n, &lv_font_montserrat_14, 0);
      lv_obj_set_style_text_color(n, lv_color_hex(VINT_PARCH_HEX), 0);
      lv_obj_align(n, algn[i], ox[i], oy[i]);
    }

    // Engraved horological house name
    lv_obj_t *dial_tag = lv_label_create(s_dial_canvas);
    lv_label_set_text(dial_tag, "GADIGARAM");
    lv_obj_set_style_text_font(dial_tag, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(dial_tag, lv_color_hex(VINT_PARCH_HEX), 0);
    lv_obj_set_style_text_letter_space(dial_tag, 3, 0);
    lv_obj_align(dial_tag, LV_ALIGN_TOP_MID, 0, 56);

    // Readable sub-dial labels & live values in vintage parchment
    lv_obj_t *b_tag = lv_label_create(s_dial_canvas);
    lv_label_set_text(b_tag, "BATT");
    lv_obj_set_style_text_font(b_tag, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(b_tag, lv_color_hex(VINT_PARCH_LO_HEX), 0);
    lv_obj_set_pos(b_tag, DIAL_CX - 82, DIAL_CY - 45);

    s_batt_val_lbl = lv_label_create(s_dial_canvas);
    lv_label_set_text(s_batt_val_lbl, "85%");
    lv_obj_set_style_text_font(s_batt_val_lbl, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(s_batt_val_lbl, lv_color_hex(VINT_PARCH_HEX), 0);
    lv_obj_set_pos(s_batt_val_lbl, DIAL_CX - 80, DIAL_CY + 17);

    lv_obj_t *h_tag = lv_label_create(s_dial_canvas);
    lv_label_set_text(h_tag, "24H");
    lv_obj_set_style_text_font(h_tag, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(h_tag, lv_color_hex(VINT_PARCH_LO_HEX), 0);
    lv_obj_set_pos(h_tag, DIAL_CX + 54, DIAL_CY - 45);

    s_h24_val_lbl = lv_label_create(s_dial_canvas);
    lv_label_set_text(s_h24_val_lbl, "12H");
    lv_obj_set_style_text_font(s_h24_val_lbl, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(s_h24_val_lbl, lv_color_hex(VINT_PARCH_HEX), 0);
    lv_obj_set_pos(s_h24_val_lbl, DIAL_CX + 52, DIAL_CY + 17);

    lv_obj_t *d_tag = lv_label_create(s_dial_canvas);
    lv_label_set_text(d_tag, "DAY");
    lv_obj_set_style_text_font(d_tag, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(d_tag, lv_color_hex(VINT_PARCH_LO_HEX), 0);
    lv_obj_align(d_tag, LV_ALIGN_CENTER, 0, 26);

    s_day_val_lbl = lv_label_create(s_dial_canvas);
    lv_label_set_text(s_day_val_lbl, "SAT");
    lv_obj_set_style_text_font(s_day_val_lbl, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(s_day_val_lbl, lv_color_hex(VINT_PARCH_HEX), 0);
    lv_obj_align(s_day_val_lbl, LV_ALIGN_CENTER, 0, 84);
  }

  // --- 3. Top-Center Engraved Date & Chrono Cartouche (date only, no day of week) ---
  lv_obj_t *date_btn = lv_btn_create(s_scr);
  lv_obj_set_size(date_btn, 108, 38);
  lv_obj_align(date_btn, LV_ALIGN_TOP_MID, 0, 16);
  lv_obj_set_style_radius(date_btn, 6, 0);
  lv_obj_set_style_bg_color(date_btn, lv_color_hex(VINT_INK_HEX), 0);
  lv_obj_set_style_border_color(date_btn, lv_color_hex(VINT_PATINA_HEX), 0);
  lv_obj_set_style_border_width(date_btn, 1, 0);
  lv_obj_set_style_shadow_width(date_btn, 0, 0);
  lv_obj_set_style_translate_y(date_btn, 1, LV_STATE_PRESSED);
  lv_obj_clear_flag(date_btn, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(date_btn, chrono_pill_cb, LV_EVENT_CLICKED, NULL);

  s_date_lbl = lv_label_create(date_btn);
  lv_label_set_text(s_date_lbl, "28 NOV");
  lv_obj_set_style_text_font(s_date_lbl, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(s_date_lbl, lv_color_hex(VINT_PARCH_HEX), 0);
  lv_obj_set_style_text_letter_space(s_date_lbl, 2, 0);
  lv_obj_align(s_date_lbl, LV_ALIGN_CENTER, 0, -5);

  lv_obj_t *ch_sub = lv_label_create(date_btn);
  lv_label_set_text(ch_sub, "CHRONO");
  lv_obj_set_style_text_font(ch_sub, &lv_font_montserrat_8, 0);
  lv_obj_set_style_text_color(ch_sub, lv_color_hex(VINT_PATINA_HEX), 0);
  lv_obj_set_style_text_letter_space(ch_sub, 1, 0);
  lv_obj_align(ch_sub, LV_ALIGN_CENTER, 0, 8);

  s_chrono_dot = lv_obj_create(date_btn);
  lv_obj_set_size(s_chrono_dot, 5, 5);
  lv_obj_set_style_radius(s_chrono_dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(s_chrono_dot, LV_COL_ORANGE, 0);
  lv_obj_set_style_border_width(s_chrono_dot, 0, 0);
  lv_obj_align(s_chrono_dot, LV_ALIGN_TOP_RIGHT, -5, 5);
  lv_obj_add_flag(s_chrono_dot, LV_OBJ_FLAG_HIDDEN);

  return s_scr;
}

void ui_watch_update(const GadTime &t, const GadPowerInfo &pwr) {
  static const char *DAYS[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
  static const char *MONTHS[12] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                    "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };

  uint32_t now = millis();

  if (t.day != s_last_day) {
    s_last_day = t.day;
    char dbuf[16];
    int m = constrain((int)t.month, 1, 12) - 1;
    snprintf(dbuf, sizeof(dbuf), "%02u %s", t.day, MONTHS[m]);
    lv_label_set_text(s_date_lbl, dbuf);
    lv_label_set_text(s_day_val_lbl, DAYS[t.weekday % 7]);
  }

  // Anchor sub-second phase on every RTC second transition
  if (t.second != s_last_sec) {
    s_last_sec = t.second;
    s_sec_anchor_ms = now;

    char buf[12];
    snprintf(buf, sizeof(buf), "%d%%", pwr.battery_percent);
    lv_label_set_text(s_batt_val_lbl, buf);

    snprintf(buf, sizeof(buf), "%02uH", t.hour);
    lv_label_set_text(s_h24_val_lbl, buf);

    lv_label_set_text(s_day_val_lbl, DAYS[t.weekday % 7]);
  }

  // Smooth 20 FPS mechanical Spring-Drive sweep & breathing active chrono dot
  if (now - s_last_draw_ms >= 50) {
    s_last_draw_ms = now;
    float frac = min(0.99f, (float)(now - s_sec_anchor_ms) / 1000.0f);
    render_analog_dial(t, frac, pwr.battery_percent);

    if (chrono_has_active_timer_or_alarm()) {
      lv_obj_clear_flag(s_chrono_dot, LV_OBJ_FLAG_HIDDEN);
      uint8_t opa = (uint8_t)(120 + 135 * (0.5f + 0.5f * sinf(now * 0.005f)));
      lv_obj_set_style_bg_opa(s_chrono_dot, opa, 0);
    } else {
      lv_obj_add_flag(s_chrono_dot, LV_OBJ_FLAG_HIDDEN);
    }
  }
}
