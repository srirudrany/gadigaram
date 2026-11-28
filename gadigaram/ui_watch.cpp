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

// Sculpted right-angle triangle corner spandrel canvas dimensions
#define CORN_W 154
#define CORN_H 138

struct CornerBtn {
  lv_obj_t *canvas;
  uint16_t *buf;
  int x0;
  int y0;
  int corner_id; // 0=TL, 1=TR, 2=BL, 3=BR
  uint32_t accent_hex;
  ScreenId target;
  bool pressed;
};

static lv_obj_t *s_scr = nullptr;
static lv_obj_t *s_dial_canvas = nullptr;
static uint16_t *s_dial_buf = nullptr;

static CornerBtn s_corners[4] = {};

static lv_obj_t *s_date_lbl = nullptr;
static lv_obj_t *s_chrono_dot = nullptr;
static lv_obj_t *s_batt_val_lbl = nullptr;
static lv_obj_t *s_h24_val_lbl = nullptr;
static lv_obj_t *s_day_val_lbl = nullptr;

static uint8_t s_last_sec = 255;
static uint8_t s_last_day = 255;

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

// Polynomial smooth-max for silky industrial fillets at every triangle tip & arc junction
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

// Signed distance (< 0 inside) for a smoothly filleted right-angle spandrel
// molded to BOTH the physical 2.06" AMOLED corner curvature (bezel_r=82) AND the central dial (R=186)
static float corner_spandrel_sdf(int sx, int sy, int cid) {
  float mx = (cid == 1 || cid == 3) ? (float)(GAD_W - 1 - sx) : (float)sx;
  float my = (cid == 2 || cid == 3) ? (float)(GAD_H - 1 - sy) : (float)sy;

  const float margin = 8.0f;
  const float bezel_r = 82.0f;
  const float dial_moat_r = 186.0f;
  const float x_cut = (cid == 0 || cid == 1) ? 148.0f : 162.0f;
  const float y_cut = 142.0f;

  // 1. Curved outer bezel boundary matching the physical 2.06" AMOLED glass radius
  float d_left = margin - mx;
  float d_top  = margin - my;
  float d_outer = max(d_left, d_top);
  if (mx < margin + bezel_r && my < margin + bezel_r) {
    float dx = (margin + bezel_r) - mx;
    float dy = (margin + bezel_r) - my;
    d_outer = sqrtf(dx * dx + dy * dy) - bezel_r;
  }

  // 2. Concave circular hypotenuse concentric with the central dial
  float dcx = (float)sx - (float)SCREEN_CX;
  float dcy = (float)sy - (float)SCREEN_CY;
  float d_dial = dial_moat_r - sqrtf(dcx * dcx + dcy * dcy);

  // 3. Smoothly filleted leg terminations
  float d_right = mx - x_cut;
  float d_bot   = my - y_cut;

  float d_box = sdf_smax(d_outer, sdf_smax(d_right, d_bot, 16.0f), 16.0f);
  return sdf_smax(d_box, d_dial, 16.0f);
}

static inline float smoothstepf(float edge0, float edge1, float x) {
  float t = constrain((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

static void render_corner_spandrel(CornerBtn &cb) {
  if (!cb.buf) return;

  const uint16_t bg_void = C565_VOID;

  // Apple x Teenage Engineering warm metallic gold & international burnt-orange palette
  // accent_hex carries the button's signature warm core color (gold or burnt orange)
  uint8_t ar = (cb.accent_hex >> 16) & 0xFF;
  uint8_t ag = (cb.accent_hex >> 8) & 0xFF;
  uint8_t ab = cb.accent_hex & 0xFF;

  // Deep warm shadow tone for vertical metallic sheen
  uint16_t core_hi = rgb888_to_565(cb.accent_hex);
  uint16_t core_lo = rgb888_to_565(((uint32_t)(ar * 55 / 100) << 16) |
                                   ((uint32_t)(ag * 50 / 100) << 8) |
                                   (ab * 45 / 100));
  uint16_t press_hi = rgb888_to_565(0xFFF3DC);

  for (int ly = 0; ly < CORN_H; ly++) {
    int sy = cb.y0 + ly;
    // Soft metallic sheen gradient across the button face
    float grad_t = (float)ly / (float)(CORN_H - 1);
    if (cb.corner_id >= 2) grad_t = 1.0f - grad_t; // light source toward dial center
    uint16_t body_col = blend565(core_hi, core_lo, grad_t * 0.65f);
    if (cb.pressed) body_col = blend565(body_col, press_hi, 0.45f);

    for (int lx = 0; lx < CORN_W; lx++) {
      int sx = cb.x0 + lx;
      float d = corner_spandrel_sdf(sx, sy, cb.corner_id);

      // Soft 16px Gaussian-like Hermite blur feathering seamlessly into the OLED void background
      // d <= -14: full luminous warm gold/orange core
      // d in (-14 .. +6): silky blurred glow dissolving into #0C0B0A
      if (d >= 6.0f) {
        cb.buf[ly * CORN_W + lx] = bg_void;
      } else {
        float feather = 1.0f - smoothstepf(-14.0f, 6.0f, d);
        // Subtle specular frosted-glass rim highlight near the concave dial arc
        float dcx = (float)sx - (float)SCREEN_CX;
        float dcy = (float)sy - (float)SCREEN_CY;
        float dial_dist = sqrtf(dcx * dcx + dcy * dcy);
        float arc_sheen = (dial_dist < 198.0f && d < 0.0f && d > -10.0f) ? 0.25f : 0.0f;

        uint16_t lit_col = blend565(body_col, press_hi, arc_sheen);
        // Soft ambient halo intensity curve so it feels backlit & organic
        float glow_alpha = feather * (cb.pressed ? 0.96f : 0.78f);
        cb.buf[ly * CORN_W + lx] = blend565(bg_void, lit_col, glow_alpha);
      }
    }
  }

  lv_obj_invalidate(cb.canvas);
}

static void corner_event_cb(lv_event_t *e) {
  CornerBtn *cb = (CornerBtn *)lv_event_get_user_data(e);
  lv_event_code_t code = lv_event_get_code(e);

  if (code == LV_EVENT_PRESSED) {
    cb->pressed = true;
    render_corner_spandrel(*cb);
  } else if (code == LV_EVENT_PRESS_LOST || code == LV_EVENT_RELEASED) {
    if (cb->pressed) {
      cb->pressed = false;
      render_corner_spandrel(*cb);
    }
  } else if (code == LV_EVENT_CLICKED) {
    cb->pressed = false;
    render_corner_spandrel(*cb);
    // Verify the click landed inside the triangle (not the dead dial-moat corner)
    lv_indev_t *indev = lv_indev_active();
    if (indev) {
      lv_point_t pt;
      lv_indev_get_point(indev, &pt);
      if (corner_spandrel_sdf(pt.x, pt.y, cb->corner_id) <= 10.0f) {
        gadigaram_open_submenu(cb->target);
      }
    } else {
      gadigaram_open_submenu(cb->target);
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

  // Luxury Horological Palette: Midnight Enamel Sunburst, Champagne Brass, Super-LumiNova Cream,
  // British Racing Green, Sapphire Steel, and Chronograph Burnt Orange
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

  // Outer machined champagne-brass bezel, dark chapter ring, & radial midnight enamel dial plate
  fill_circle(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 175, col_chapter);
  fill_circle(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 146, col_midnight);
  fill_circle(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 96, col_sunburst);
  draw_circle_ring(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 178, 3, col_brass);
  draw_circle_ring(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 173, 2, col_brass_dim);
  draw_circle_ring(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 145, 1, rgb888_to_565(0x2B3242));

  // 60 precision radial tick marks on dark chapter ring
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

  // Three horological sub-registers with distinct luxury watch accent colors:
  // Left (9 o'clock): Battery reserve gauge (British Racing Green -> Chrono Orange under 20%)
  float batt_ang = ((batt_pct / 100.0f) * 300.0f - 240.0f) * 0.01745329f;
  draw_subdial(s_dial_buf, DIAL_CX - 68, DIAL_CY + 6, 36, 12, batt_ang,
               batt_pct <= 20 ? col_chrono_or : col_racing_gr,
               batt_pct <= 20 ? col_chrono_or : rgb888_to_565(0x3B6E54));

  // Right (3 o'clock): 24-hour register (Sapphire Steel Blue)
  float h24_ang = (((t.hour + t.minute / 60.0f) / 24.0f) * 360.0f - 90.0f) * 0.01745329f;
  draw_subdial(s_dial_buf, DIAL_CX + 68, DIAL_CY + 6, 36, 12, h24_ang, col_steel, rgb888_to_565(0x3B567A));

  // Bottom (6 o'clock): Day-of-Week register (Chronograph Burnt Orange)
  float day_ang = ((t.weekday % 7) * (360.0f / 7.0f) - 90.0f) * 0.01745329f;
  draw_subdial(s_dial_buf, DIAL_CX, DIAL_CY + 74, 34, 7, day_ang, col_chrono_or, col_brass_dim);

  // Main Hour Hand (brushed champagne brass with lume center fill)
  float hour_ang = (((t.hour % 12) + t.minute / 60.0f) * 30.0f - 90.0f) * 0.01745329f;
  draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                  DIAL_CX - cosf(hour_ang) * 16.0f, DIAL_CY - sinf(hour_ang) * 16.0f,
                  DIAL_CX + cosf(hour_ang) * 88.0f, DIAL_CY + sinf(hour_ang) * 88.0f,
                  4.2f, col_brass);
  draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                  DIAL_CX + cosf(hour_ang) * 14.0f, DIAL_CY + sinf(hour_ang) * 14.0f,
                  DIAL_CX + cosf(hour_ang) * 72.0f, DIAL_CY + sinf(hour_ang) * 72.0f,
                  1.3f, col_lume);

  // Main Minute Hand (sleek Super-LumiNova cream with dark spine)
  float min_ang = ((t.minute + t.second / 60.0f) * 6.0f - 90.0f) * 0.01745329f;
  draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                  DIAL_CX - cosf(min_ang) * 20.0f, DIAL_CY - sinf(min_ang) * 20.0f,
                  DIAL_CX + cosf(min_ang) * 128.0f, DIAL_CY + sinf(min_ang) * 128.0f,
                  3.0f, col_lume);
  draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                  DIAL_CX + cosf(min_ang) * 16.0f, DIAL_CY + sinf(min_ang) * 16.0f,
                  DIAL_CX + cosf(min_ang) * 110.0f, DIAL_CY + sinf(min_ang) * 110.0f,
                  0.8f, col_midnight);

  // Razor-thin Chronograph Burnt-Orange Sweep Second Hand
  float sec_ang = (t.second * 6.0f - 90.0f) * 0.01745329f;
  draw_thick_line(s_dial_buf, DIAL_SIZE, DIAL_SIZE,
                  DIAL_CX - cosf(sec_ang) * 26.0f, DIAL_CY - sinf(sec_ang) * 26.0f,
                  DIAL_CX + cosf(sec_ang) * 146.0f, DIAL_CY + sinf(sec_ang) * 146.0f,
                  1.0f, col_chrono_or);

  // Center champagne-brass pinion cap
  fill_circle(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 8, col_brass);
  fill_circle(s_dial_buf, DIAL_SIZE, DIAL_SIZE, DIAL_CX, DIAL_CY, 3, col_midnight);

  lv_obj_invalidate(s_dial_canvas);
}

static void chrono_pill_cb(lv_event_t *) {
  gadigaram_open_submenu(SCR_CHRONO);
}

static void create_corner_spandrel(int idx, int x0, int y0, const char *title, const char *sub,
                                   uint32_t accent_hex, ScreenId target,
                                   int lbl_x, int lbl_y) {
  CornerBtn &cb = s_corners[idx];
  cb.x0 = x0;
  cb.y0 = y0;
  cb.corner_id = idx;
  cb.accent_hex = accent_hex;
  cb.target = target;
  cb.pressed = false;
  cb.buf = (uint16_t *)heap_caps_malloc(CORN_W * CORN_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

  if (!cb.buf) return;

  cb.canvas = lv_canvas_create(s_scr);
  lv_canvas_set_buffer(cb.canvas, cb.buf, CORN_W, CORN_H, LV_COLOR_FORMAT_RGB565);
  lv_obj_set_pos(cb.canvas, x0, y0);
  lv_obj_add_flag(cb.canvas, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(cb.canvas, corner_event_cb, LV_EVENT_ALL, &cb);

  render_corner_spandrel(cb);

  // Crisp high-contrast Apple x TE typography nestled in the luminous warm core
  lv_obj_t *dot = lv_obj_create(cb.canvas);
  lv_obj_set_size(dot, 5, 5);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(dot, lv_color_hex(0xFFF6E6), 0);
  lv_obj_set_style_border_width(dot, 0, 0);
  lv_obj_clear_flag(dot, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
  lv_obj_set_pos(dot, lbl_x + 20, lbl_y - 10);

  lv_obj_t *t = lv_label_create(cb.canvas);
  lv_label_set_text(t, title);
  lv_obj_set_style_text_font(t, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(t, lv_color_hex(0xFFF8EC), 0);
  lv_obj_set_style_text_letter_space(t, 1, 0);
  lv_obj_set_pos(t, lbl_x, lbl_y);

  lv_obj_t *s = lv_label_create(cb.canvas);
  lv_label_set_text(s, sub);
  lv_obj_set_style_text_font(s, &lv_font_montserrat_8, 0);
  lv_obj_set_style_text_color(s, lv_color_hex(0xE8D8BE), 0);
  lv_obj_set_style_text_letter_space(s, 1, 0);
  lv_obj_set_pos(s, lbl_x, lbl_y + 15);
}

lv_obj_t *ui_watch_create() {
  s_scr = lv_obj_create(NULL);
  gad_style_screen(s_scr, COL_VOID_HEX);

  // --- 1. Four Cohesive Apple x Teenage Engineering Soft-Feathered Gold & Burnt-Orange Corners ---
  // Top-Left: CTRL (Warm Brushed Champagne Gold)
  create_corner_spandrel(0, 0, 0, "CTRL", "PANEL", 0xC89646, SCR_CTRL, 38, 44);

  // Top-Right: MUSIC (Teenage Engineering International Burnt Orange)
  create_corner_spandrel(1, GAD_W - CORN_W, 0, "MUSIC", "AUDIO", 0xD95A1E, SCR_MUSIC, 66, 44);

  // Bottom-Left: GEMINI (Teenage Engineering International Burnt Orange)
  create_corner_spandrel(2, 0, GAD_H - CORN_H, "GEMINI", "LIVE AI", 0xD95A1E, SCR_GEMINI, 34, 72);

  // Bottom-Right: CALC (Warm Brushed Champagne Gold)
  create_corner_spandrel(3, GAD_W - CORN_W, GAD_H - CORN_H, "CALC", "MATH", 0xC89646, SCR_CALC, 72, 72);

  // --- 2. Centerpiece Full-Screen Round Analog Chronometer Dial ---
  s_dial_buf = (uint16_t *)heap_caps_malloc(DIAL_SIZE * DIAL_SIZE * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s_dial_buf) {
    s_dial_canvas = lv_canvas_create(s_scr);
    lv_canvas_set_buffer(s_dial_canvas, s_dial_buf, DIAL_SIZE, DIAL_SIZE, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_dial_canvas, (GAD_W - DIAL_SIZE) / 2, (GAD_H - DIAL_SIZE) / 2);
    // Clip dial canvas to a true circle so its square bounding box never covers the corner buttons!
    lv_obj_set_style_radius(s_dial_canvas, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(s_dial_canvas, true, 0);

    // Crisp cardinal numerals (12, 3, 6, 9)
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
    // Left sub-dial: BATT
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

    // Right sub-dial: 24H
    lv_obj_t *h_tag = lv_label_create(s_dial_canvas);
    lv_label_set_text(h_tag, "24H");
    lv_obj_set_style_text_font(h_tag, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(h_tag, LV_COL_SAND, 0);
    lv_obj_set_pos(h_tag, DIAL_CX + 56, DIAL_CY - 45);

    s_h24_val_lbl = lv_label_create(s_dial_canvas);
    lv_label_set_text(s_h24_val_lbl, "11H");
    lv_obj_set_style_text_font(s_h24_val_lbl, &lv_font_montserrat_10, 0);
    lv_obj_set_style_text_color(s_h24_val_lbl, LV_COL_CHALK, 0);
    lv_obj_set_pos(s_h24_val_lbl, DIAL_CX + 54, DIAL_CY + 17);

    // Bottom sub-dial: DAY OF WEEK (replaces seconds sub-dial)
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

  // --- 3. Top-Center Date & Chrono Pill (Warm Frosted Amber-Gold Glass) ---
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
    // Top pill shows date ONLY (day of week is on the 6 o'clock sub-dial!)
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
