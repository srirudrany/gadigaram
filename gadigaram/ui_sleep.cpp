#include "ui_sleep.h"
#include "gadigaram_theme.h"
#include <math.h>

// Minimal full-screen Always-On Analog Clock on pure #000000 black
#define AOD_SIZE 356
#define AOD_CX   (AOD_SIZE / 2)
#define AOD_CY   (AOD_SIZE / 2)

static lv_obj_t *s_scr = nullptr;
static lv_obj_t *s_canvas = nullptr;
static uint16_t *s_buf = nullptr;
static uint8_t s_last_min = 255;

static inline void apx(int x, int y, uint16_t c) {
  if ((unsigned)x < AOD_SIZE && (unsigned)y < AOD_SIZE) {
    s_buf[y * AOD_SIZE + x] = c;
  }
}

static void acircle(int cx, int cy, int r, uint16_t c) {
  int r2 = r * r;
  for (int dy = -r; dy <= r; dy++) {
    int yy = cy + dy;
    if ((unsigned)yy >= AOD_SIZE) continue;
    for (int dx = -r; dx <= r; dx++) {
      if (dx * dx + dy * dy <= r2) {
        int xx = cx + dx;
        if ((unsigned)xx < AOD_SIZE) s_buf[yy * AOD_SIZE + xx] = c;
      }
    }
  }
}

static void aline(float x0, float y0, float x1, float y1, float hw, uint16_t c) {
  float dx = x1 - x0, dy = y1 - y0;
  float len = sqrtf(dx * dx + dy * dy);
  if (len < 0.5f) return;
  int steps = (int)ceilf(len * 1.4f);
  int ir = (int)ceilf(hw);
  for (int i = 0; i <= steps; i++) {
    float t = (float)i / (float)steps;
    int px = (int)roundf(x0 + dx * t);
    int py = (int)roundf(y0 + dy * t);
    if (ir <= 0) apx(px, py, c);
    else acircle(px, py, ir, c);
  }
}

static void render_aod_analog(const GadTime &t) {
  if (!s_buf) return;
  // Pure OLED black (#000000)
  memset(s_buf, 0, AOD_SIZE * AOD_SIZE * 2);

  // Subtle burn-in pixel shift (+/- 2 px) each minute
  int ox = ((t.minute % 5) - 2);
  int oy = (((t.minute / 5) % 5) - 2);
  int cx = AOD_CX + ox;
  int cy = AOD_CY + oy;

  const uint16_t dim_tick = rgb888_to_565(0x4A453D);
  const uint16_t dim_card = rgb888_to_565(0x7D7568);
  const uint16_t dim_hour = rgb888_to_565(0x9A845C);
  const uint16_t dim_min  = rgb888_to_565(0xACA599);

  // Minimal 12 hour markers only
  for (int i = 0; i < 12; i++) {
    float a = (i * 30.0f - 90.0f) * 0.01745329f;
    bool card = (i % 3 == 0);
    float r_out = 166.0f;
    float r_in = card ? 148.0f : 156.0f;
    aline(cx + cosf(a) * r_in, cy + sinf(a) * r_in,
          cx + cosf(a) * r_out, cy + sinf(a) * r_out,
          card ? 1.5f : 0.8f, card ? dim_card : dim_tick);
  }

  // Hour hand
  float h_ang = (((t.hour % 12) + t.minute / 60.0f) * 30.0f - 90.0f) * 0.01745329f;
  aline(cx, cy, cx + cosf(h_ang) * 92.0f, cy + sinf(h_ang) * 92.0f, 3.0f, dim_hour);

  // Minute hand
  float m_ang = (t.minute * 6.0f - 90.0f) * 0.01745329f;
  aline(cx, cy, cx + cosf(m_ang) * 136.0f, cy + sinf(m_ang) * 136.0f, 2.0f, dim_min);

  // Center pin
  acircle(cx, cy, 6, dim_hour);
  acircle(cx, cy, 2, C565_BLACK);

  lv_obj_invalidate(s_canvas);
}

lv_obj_t *ui_sleep_create() {
  s_scr = lv_obj_create(NULL);
  gad_style_screen(s_scr, COL_PURE_BLACK_HEX);

  s_buf = (uint16_t *)heap_caps_malloc(AOD_SIZE * AOD_SIZE * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s_buf) {
    s_canvas = lv_canvas_create(s_scr);
    lv_canvas_set_buffer(s_canvas, s_buf, AOD_SIZE, AOD_SIZE, LV_COLOR_FORMAT_RGB565);
    lv_obj_center(s_canvas);
  }

  return s_scr;
}

void ui_sleep_update(const GadTime &t) {
  if (!s_canvas) return;
  if (t.minute != s_last_min) {
    s_last_min = t.minute;
    render_aod_analog(t);
  }
}
