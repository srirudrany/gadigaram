#include "ui_music.h"
#include "gadigaram_theme.h"
#include "audio_engine.h"
#include <math.h>

#define VINYL_W 356
#define VINYL_H 184

static lv_obj_t *s_scr = nullptr;
static lv_obj_t *s_idx_lbl = nullptr;
static lv_obj_t *s_vol_lbl = nullptr;
static lv_obj_t *s_title_lbl = nullptr;
static lv_obj_t *s_sub_lbl = nullptr;
static lv_obj_t *s_elapsed_lbl = nullptr;
static lv_obj_t *s_total_lbl = nullptr;
static lv_obj_t *s_slider = nullptr;
static lv_obj_t *s_play_btn_lbl = nullptr;
static lv_obj_t *s_shuf_btn = nullptr;
static lv_obj_t *s_rpt_btn = nullptr;

static lv_obj_t *s_canvas = nullptr;
static uint16_t *s_canvas_buf = nullptr;

static float s_vinyl_angle = 0.0f;
static uint32_t s_last_anim_ms = 0;
static int s_last_track_idx = -1;
static bool s_dragging_slider = false;

static inline void vpx(int x, int y, uint16_t c) {
  if ((unsigned)x < VINYL_W && (unsigned)y < VINYL_H) s_canvas_buf[y * VINYL_W + x] = c;
}

static void vrect(int x, int y, int w, int h, uint16_t c) {
  for (int yy = y; yy < y + h; yy++) {
    if ((unsigned)yy >= VINYL_H) continue;
    for (int xx = x; xx < x + w; xx++) {
      if ((unsigned)xx < VINYL_W) s_canvas_buf[yy * VINYL_W + xx] = c;
    }
  }
}

static void render_vinyl_frame(bool playing, uint8_t rms) {
  if (!s_canvas_buf) return;

  // Retro warm cream/chalk card background (inspired by attached image)
  const uint16_t card_bg = rgb888_to_565(0xDCD6C8);
  const uint16_t dark_vinyl = rgb888_to_565(0x161513);
  const uint16_t groove = rgb888_to_565(0x2C2A26);
  const uint16_t sheen = rgb888_to_565(0x4A463F);

  for (int i = 0; i < VINYL_W * VINYL_H; i++) s_canvas_buf[i] = card_bg;

  // Inner subtle border
  vrect(0, 0, VINYL_W, 2, C565_BORDER);
  vrect(0, VINYL_H - 2, VINYL_W, 2, C565_BORDER);
  vrect(0, 0, 2, VINYL_H, C565_BORDER);
  vrect(VINYL_W - 2, 0, 2, VINYL_H, C565_BORDER);

  // Pixel-art vinyl disc centered at (130, 96) with 4px pixel quantization
  const int cx = 128;
  const int cy = 94;
  const int r_outer = 74;
  const int r_label = 25;
  const int r_hole = 6;

  for (int py = cy - r_outer; py <= cy + r_outer; py += 4) {
    for (int px = cx - r_outer; px <= cx + r_outer; px += 4) {
      int dx = px - cx;
      int dy = py - cy;
      int d2 = dx * dx + dy * dy;
      if (d2 > r_outer * r_outer) continue;

      uint16_t col = dark_vinyl;
      if (d2 <= r_hole * r_hole) {
        col = card_bg;
      } else if (d2 <= r_label * r_label) {
        col = C565_ORANGE;
      } else {
        float dist = sqrtf((float)d2);
        float ang = atan2f((float)dy, (float)dx) - s_vinyl_angle;
        float s = sinf(ang * 2.0f);
        if (s > 0.78f && dist > 30.0f && dist < 68.0f) {
          col = sheen;
        } else if (((int)dist / 8) % 2 == 0) {
          col = groove;
        }
      }
      vrect(px, py, 4, 4, col);
    }
  }

  // Pixel-art tonearm pivot (top-right of vinyl)
  int piv_x = 228;
  int piv_y = 32;
  vrect(piv_x - 8, piv_y - 8, 16, 16, dark_vinyl);
  vrect(piv_x - 4, piv_y - 4, 8, 8, C565_SAND);

  // Tonearm angle swings onto vinyl when playing
  float arm_ang = playing ? 2.18f : 1.72f;
  for (int step = 0; step < 94; step += 4) {
    int ax = piv_x + (int)(cosf(arm_ang) * step);
    int ay = piv_y + (int)(sinf(arm_ang) * step);
    vrect((ax / 4) * 4, (ay / 4) * 4, 5, 5, dark_vinyl);
  }
  int head_x = piv_x + (int)(cosf(arm_ang) * 96);
  int head_y = piv_y + (int)(sinf(arm_ang) * 96);
  vrect((head_x / 4) * 4 - 4, (head_y / 4) * 4 - 4, 12, 12, C565_ORANGE);

  // Right-side industrial vertical audio level meter (6 bars)
  int mx0 = 266;
  int my_bot = 160;
  int bar_w = 10;
  int bar_gap = 4;
  int max_segs = 12;

  for (int b = 0; b < 6; b++) {
    int level = playing ? constrain((int)rms + (int)(sinf(s_vinyl_angle * 3.0f + b * 1.1f) * 22.0f), 8, 100) : 4;
    int lit = (level * max_segs) / 100;
    for (int s = 0; s < max_segs; s++) {
      int bx = mx0 + b * (bar_w + bar_gap);
      int by = my_bot - (s + 1) * 10;
      uint16_t c = rgb888_to_565(0xC6BFB0);
      if (s < lit) {
        c = (s >= 9) ? C565_ORANGE : ((s >= 6) ? C565_SAND : C565_OLIVE);
      }
      vrect(bx, by, bar_w, 7, c);
    }
  }

  lv_obj_invalidate(s_canvas);
}

static void back_home_cb(lv_event_t *) {
  gadigaram_switch_screen(SCR_WATCH);
}

static void vol_down_cb(lv_event_t *) {
  audio_set_volume(audio_get_volume() - 10);
}

static void vol_up_cb(lv_event_t *) {
  audio_set_volume(audio_get_volume() + 10);
}

static void play_cb(lv_event_t *) { audio_toggle_play(); }
static void next_cb(lv_event_t *) { audio_next(); }
static void prev_cb(lv_event_t *) { audio_prev(); }
static void shuf_cb(lv_event_t *) { audio_toggle_shuffle(); }
static void rpt_cb(lv_event_t *)  { audio_toggle_repeat(); }

static void slider_cb(lv_event_t *e) {
  lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_PRESSING) {
    s_dragging_slider = true;
  } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_VALUE_CHANGED) {
    if (code == LV_EVENT_RELEASED) {
      s_dragging_slider = false;
      int val = lv_slider_get_value(s_slider);
      audio_seek_percent(val);
    }
  }
}

lv_obj_t *ui_music_create() {
  s_scr = lv_obj_create(NULL);
  gad_style_screen(s_scr, COL_VOID_HEX);

  // Top Bar (inset cleanly inside curved AMOLED corners)
  lv_obj_t *btn_home = gad_create_tile_btn(s_scr, 28, 18, 74, 30, "< HOME",
                                           &lv_font_montserrat_12, COL_SLATE_HEX, COL_SAND_HEX, COL_BORDER_HEX);
  lv_obj_set_style_radius(btn_home, 14, 0);
  lv_obj_add_event_cb(btn_home, back_home_cb, LV_EVENT_CLICKED, NULL);

  lv_obj_t *hdr = lv_label_create(s_scr);
  lv_label_set_text(hdr, "GADIGARAM AUDIO");
  lv_obj_set_style_text_font(hdr, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(hdr, LV_COL_CHALK, 0);
  lv_obj_set_style_text_letter_space(hdr, 2, 0);
  lv_obj_align(hdr, LV_ALIGN_TOP_MID, 4, 25);

  s_idx_lbl = lv_label_create(s_scr);
  lv_label_set_text(s_idx_lbl, "01/01");
  lv_obj_set_style_text_font(s_idx_lbl, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(s_idx_lbl, LV_COL_MUTED, 0);
  lv_obj_align(s_idx_lbl, LV_ALIGN_TOP_RIGHT, -28, 25);

  // Artwork & Vinyl/Meter Frame (y = 52..236)
  s_canvas_buf = (uint16_t *)heap_caps_malloc(VINYL_W * VINYL_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s_canvas_buf) {
    s_canvas = lv_canvas_create(s_scr);
    lv_canvas_set_buffer(s_canvas, s_canvas_buf, VINYL_W, VINYL_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_canvas, (GAD_W - VINYL_W) / 2, 52);
    lv_obj_set_style_radius(s_canvas, 8, 0);
    lv_obj_set_style_clip_corner(s_canvas, true, 0);
  }

  // Track Metadata (y = 248..310)
  s_title_lbl = lv_label_create(s_scr);
  lv_label_set_text(s_title_lbl, "A WALK // SYNTH");
  lv_label_set_long_mode(s_title_lbl, LV_LABEL_LONG_SCROLL_CIRCULAR);
  lv_obj_set_width(s_title_lbl, 356);
  lv_obj_set_style_text_align(s_title_lbl, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_font(s_title_lbl, &lv_font_montserrat_22, 0);
  lv_obj_set_style_text_color(s_title_lbl, LV_COL_CHALK, 0);
  lv_obj_align(s_title_lbl, LV_ALIGN_TOP_MID, 0, 248);

  s_sub_lbl = lv_label_create(s_scr);
  lv_label_set_text(s_sub_lbl, "GADIGARAM · TF AUDIO");
  lv_obj_set_style_text_font(s_sub_lbl, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(s_sub_lbl, LV_COL_SAND, 0);
  lv_obj_set_style_text_letter_space(s_sub_lbl, 2, 0);
  lv_obj_align(s_sub_lbl, LV_ALIGN_TOP_MID, 0, 280);

  // Volume Mini-Strip (y = 308..336)
  lv_obj_t *b_vdn = gad_create_tile_btn(s_scr, 114, 306, 44, 28, "V-",
                                        &lv_font_montserrat_12, COL_SLATE_HEX, COL_MUTED_HEX, COL_BORDER_HEX);
  lv_obj_add_event_cb(b_vdn, vol_down_cb, LV_EVENT_CLICKED, NULL);

  s_vol_lbl = lv_label_create(s_scr);
  lv_label_set_text(s_vol_lbl, "VOL 72%");
  lv_obj_set_style_text_font(s_vol_lbl, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(s_vol_lbl, LV_COL_MUTED, 0);
  lv_obj_align(s_vol_lbl, LV_ALIGN_TOP_MID, 0, 313);

  lv_obj_t *b_vup = gad_create_tile_btn(s_scr, 252, 306, 44, 28, "V+",
                                        &lv_font_montserrat_12, COL_SLATE_HEX, COL_SAND_HEX, COL_BORDER_HEX);
  lv_obj_add_event_cb(b_vup, vol_up_cb, LV_EVENT_CLICKED, NULL);

  // Scrubber & Timestamps (y = 348..392)
  s_slider = lv_slider_create(s_scr);
  lv_obj_set_size(s_slider, 356, 8);
  lv_obj_align(s_slider, LV_ALIGN_TOP_MID, 0, 352);
  lv_slider_set_range(s_slider, 0, 100);
  lv_obj_set_style_bg_color(s_slider, lv_color_hex(0x2A2723), LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_slider, LV_COL_ORANGE, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(s_slider, LV_COL_CHALK, LV_PART_KNOB);
  lv_obj_set_style_pad_all(s_slider, 5, LV_PART_KNOB);
  lv_obj_add_event_cb(s_slider, slider_cb, LV_EVENT_ALL, NULL);

  s_elapsed_lbl = lv_label_create(s_scr);
  lv_label_set_text(s_elapsed_lbl, "0:00");
  lv_obj_set_style_text_font(s_elapsed_lbl, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(s_elapsed_lbl, LV_COL_MUTED, 0);
  lv_obj_set_pos(s_elapsed_lbl, 27, 370);

  s_total_lbl = lv_label_create(s_scr);
  lv_label_set_text(s_total_lbl, "3:00");
  lv_obj_set_style_text_font(s_total_lbl, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(s_total_lbl, LV_COL_MUTED, 0);
  lv_obj_align(s_total_lbl, LV_ALIGN_TOP_RIGHT, -27, 370);

  // 5 Industrial Transport Controls (y = 406..478)
  const int ty = 408;
  const int th = 64;
  s_shuf_btn = gad_create_tile_btn(s_scr, 16, ty, 58, th, "SHF",
                                   &lv_font_montserrat_12, COL_SLATE_HEX, COL_MUTED_HEX, COL_BORDER_HEX);
  lv_obj_add_event_cb(s_shuf_btn, shuf_cb, LV_EVENT_CLICKED, NULL);

  lv_obj_t *b_prev = gad_create_tile_btn(s_scr, 82, ty, 66, th, "|<",
                                         &lv_font_montserrat_20, COL_SLATE_HEX, COL_CHALK_HEX, COL_BORDER_HEX);
  lv_obj_add_event_cb(b_prev, prev_cb, LV_EVENT_CLICKED, NULL);

  lv_obj_t *b_play = gad_create_tile_btn(s_scr, 156, ty, 98, th, "PLAY",
                                         &lv_font_montserrat_18, COL_ORANGE_HEX, COL_VOID_HEX, COL_ORANGE_HEX);
  s_play_btn_lbl = lv_obj_get_child(b_play, 0);
  lv_obj_add_event_cb(b_play, play_cb, LV_EVENT_CLICKED, NULL);

  lv_obj_t *b_next = gad_create_tile_btn(s_scr, 262, ty, 66, th, ">|",
                                         &lv_font_montserrat_20, COL_SLATE_HEX, COL_CHALK_HEX, COL_BORDER_HEX);
  lv_obj_add_event_cb(b_next, next_cb, LV_EVENT_CLICKED, NULL);

  s_rpt_btn = gad_create_tile_btn(s_scr, 336, ty, 58, th, "RPT",
                                  &lv_font_montserrat_12, COL_SLATE_HEX, COL_MUTED_HEX, COL_BORDER_HEX);
  lv_obj_add_event_cb(s_rpt_btn, rpt_cb, LV_EVENT_CLICKED, NULL);

  render_vinyl_frame(false, 0);
  return s_scr;
}

void ui_music_update() {
  uint32_t now = millis();
  if (now - s_last_anim_ms < 60) return;
  s_last_anim_ms = now;

  bool playing = audio_is_playing();
  if (playing) {
    s_vinyl_angle += 0.14f;
    if (s_vinyl_angle > 6.283185f) s_vinyl_angle -= 6.283185f;
  }
  render_vinyl_frame(playing, audio_get_rms_level());

  int idx = audio_current_index();
  int cnt = audio_track_count();
  if (idx != s_last_track_idx) {
    s_last_track_idx = idx;
    const AudioTrackInfo *t = audio_current_track();
    if (t) {
      lv_label_set_text(s_title_lbl, t->title);
      lv_label_set_text(s_sub_lbl, t->subtitle);
    }
    char ibuf[16];
    snprintf(ibuf, sizeof(ibuf), "%02d/%02d", idx + 1, max(1, cnt));
    lv_label_set_text(s_idx_lbl, ibuf);
  }

  lv_label_set_text(s_play_btn_lbl, playing ? "PAUSE" : "PLAY");

  char vbuf[16];
  snprintf(vbuf, sizeof(vbuf), "VOL %d%%", audio_get_volume());
  lv_label_set_text(s_vol_lbl, vbuf);

  uint32_t el = audio_elapsed_sec();
  uint32_t tot = max((uint32_t)1, audio_total_sec());
  char tbuf[16];
  snprintf(tbuf, sizeof(tbuf), "%lu:%02lu", (unsigned long)(el / 60), (unsigned long)(el % 60));
  lv_label_set_text(s_elapsed_lbl, tbuf);
  snprintf(tbuf, sizeof(tbuf), "%lu:%02lu", (unsigned long)(tot / 60), (unsigned long)(tot % 60));
  lv_label_set_text(s_total_lbl, tbuf);

  if (!s_dragging_slider) {
    int pct = (int)min((uint32_t)100, (el * 100) / tot);
    lv_slider_set_value(s_slider, pct, LV_ANIM_OFF);
  }

  // Highlight active shuffle / repeat buttons
  lv_obj_set_style_border_color(s_shuf_btn, audio_is_shuffle() ? LV_COL_SAND : LV_COL_BORDER, 0);
  lv_obj_set_style_border_color(s_rpt_btn, audio_is_repeat() ? LV_COL_SAND : LV_COL_BORDER, 0);
}
