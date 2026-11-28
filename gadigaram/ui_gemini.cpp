#include "ui_gemini.h"
#include "gadigaram_theme.h"
#include "hw_manager.h"
#include "audio_engine.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <math.h>

#define FACE_W 356
#define FACE_H 268

enum GeminiState {
  GEM_READY = 0,
  GEM_LISTENING,
  GEM_THINKING,
  GEM_SPEAKING,
  GEM_MUTED
};

static lv_obj_t *s_scr = nullptr;
static lv_obj_t *s_canvas = nullptr;
static uint16_t *s_buf = nullptr;
static lv_obj_t *s_state_pill = nullptr;
static lv_obj_t *s_state_lbl = nullptr;
static lv_obj_t *s_caption_lbl = nullptr;
static lv_obj_t *s_action_btn_lbl = nullptr;
static lv_obj_t *s_net_lbl = nullptr;

static volatile GeminiState s_state = GEM_READY;
static uint32_t s_state_enter_ms = 0;
static uint32_t s_last_frame_ms = 0;
static uint32_t s_next_blink_ms = 3200;
static uint32_t s_blink_end_ms = 0;
static float s_pupil_x = 0.0f;
static float s_pupil_y = 0.0f;
static float s_target_px = 0.0f;
static float s_target_py = 0.0f;
static uint32_t s_next_glance_ms = 1800;
static float s_mouth_amp = 0.0f;
static uint8_t s_mic_peak = 0;
static int s_prompt_idx = 0;

static char s_pending_reply[220] = {0};
static volatile bool s_reply_ready = false;
static volatile bool s_api_busy = false;

static const char *DEMO_PROMPTS[] = {
  "What is the time on Gadigaram?",
  "Give me a 1-sentence space fact.",
  "How is the system status today?"
};

static const char *DEMO_REPLIES[] = {
  "Gadigaram systems nominal. All sensors calibrated and ready for your command.",
  "Neutron stars can spin over 600 times per second in deep space.",
  "AMOLED telemetry optimal. Battery and TF storage online. Standing by."
};

static inline void fpx(int x, int y, uint16_t c) {
  if ((unsigned)x < FACE_W && (unsigned)y < FACE_H) s_buf[y * FACE_W + x] = c;
}

static void fcircle(int cx, int cy, int r, uint16_t c) {
  int r2 = r * r;
  for (int dy = -r; dy <= r; dy++) {
    int yy = cy + dy;
    if ((unsigned)yy >= FACE_H) continue;
    for (int dx = -r; dx <= r; dx++) {
      if (dx * dx + dy * dy <= r2) {
        int xx = cx + dx;
        if ((unsigned)xx < FACE_W) s_buf[yy * FACE_W + xx] = c;
      }
    }
  }
}

static void fellipse_fill(int cx, int cy, int rx, int ry, uint16_t c) {
  if (rx <= 0 || ry <= 0) return;
  for (int dy = -ry; dy <= ry; dy++) {
    int yy = cy + dy;
    if ((unsigned)yy >= FACE_H) continue;
    float ny = (float)dy / (float)ry;
    float rem = 1.0f - ny * ny;
    if (rem < 0.0f) continue;
    int max_dx = (int)(rx * sqrtf(rem));
    for (int dx = -max_dx; dx <= max_dx; dx++) {
      int xx = cx + dx;
      if ((unsigned)xx < FACE_W) s_buf[yy * FACE_W + xx] = c;
    }
  }
}

static void fellipse_ring(int cx, int cy, int rx, int ry, uint16_t c) {
  for (int i = 0; i < 120; i++) {
    float a = (float)i * (6.283185f / 120.0f);
    int x = cx + (int)(cosf(a) * rx);
    int y = cy + (int)(sinf(a) * ry);
    fpx(x, y, c);
    fpx(x + 1, y, c);
  }
}

static void fline(int x0, int y0, int x1, int y1, uint16_t c) {
  int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  while (true) {
    fpx(x0, y0, c);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}

static void render_face(uint32_t now) {
  if (!s_buf) return;
  const uint16_t bg = C565_VOID;
  const uint16_t grid_dim = rgb888_to_565(0x211F1C);
  const uint16_t wire_col = rgb888_to_565(0x4A443B);
  const uint16_t head_fill = rgb888_to_565(0x131210);

  for (int i = 0; i < FACE_W * FACE_H; i++) s_buf[i] = bg;

  const int cx = FACE_W / 2;
  const int cy = FACE_H / 2 - 4;

  // Subtle retrofuturistic technical crosshair & scanlines
  for (int y = 20; y < FACE_H - 12; y += 24) {
    fline(22, y, FACE_W - 22, y, grid_dim);
  }
  for (int x = 32; x < FACE_W - 20; x += 36) {
    fline(x, 12, x, FACE_H - 12, grid_dim);
  }

  // Stylized head silhouette with wireframe meridian ribs
  fellipse_fill(cx, cy, 94, 114, head_fill);
  fellipse_ring(cx, cy, 94, 114, wire_col);
  fellipse_ring(cx, cy, 70, 112, grid_dim);
  fellipse_ring(cx, cy, 42, 110, grid_dim);
  fline(cx, cy - 114, cx, cy + 114, grid_dim);
  fline(cx - 90, cy - 16, cx + 90, cy - 16, grid_dim);
  fline(cx - 82, cy + 44, cx + 82, cy + 44, grid_dim);

  // Subtle ear-node telemetry dots
  fcircle(cx - 98, cy - 4, 4, (s_state == GEM_LISTENING) ? C565_ORANGE : C565_SAND);
  fcircle(cx + 98, cy - 4, 4, (s_state == GEM_LISTENING) ? C565_ORANGE : C565_SAND);

  // --- ANIMATED EYES ---
  bool blinking = (now < s_blink_end_ms);
  int eye_rx = 26;
  int eye_ry = 15;
  if (blinking) {
    eye_ry = 2;
  } else if (s_state == GEM_THINKING) {
    eye_ry = 9; // narrowed thoughtfully
  } else if (s_state == GEM_LISTENING) {
    eye_ry = 19; // widened attentively
  } else if (s_state == GEM_MUTED) {
    eye_ry = 4;
  }

  int lx = cx - 44;
  int rx = cx + 44;
  int ey = cy - 18;

  uint16_t eye_glow = (s_state == GEM_LISTENING || s_state == GEM_SPEAKING) ? C565_ORANGE : C565_SAND;
  uint16_t eye_core = C565_CHALK;

  // Eye sockets
  fellipse_fill(lx, ey, eye_rx + 3, eye_ry + 3, C565_SLATE);
  fellipse_fill(rx, ey, eye_rx + 3, eye_ry + 3, C565_SLATE);

  // Glowing sclera
  fellipse_fill(lx, ey, eye_rx, eye_ry, eye_glow);
  fellipse_fill(rx, ey, eye_rx, eye_ry, eye_glow);

  // Inner bright core + glancing pupils (when not blinking)
  if (!blinking && eye_ry >= 8) {
    int px = (int)roundf(s_pupil_x);
    int py = (int)roundf(s_pupil_y);
    fellipse_fill(lx + px, ey + py, 10, min(10, eye_ry - 2), eye_core);
    fellipse_fill(rx + px, ey + py, 10, min(10, eye_ry - 2), eye_core);
    fcircle(lx + px, ey + py, 5, C565_VOID);
    fcircle(rx + px, ey + py, 5, C565_VOID);
  }

  // --- ANIMATED MOUTH ---
  int my = cy + 50;
  if (s_state == GEM_SPEAKING) {
    // Dynamic phoneme-shaped mouth aperture driven by RMS amplitude (height 4..26 px)
    int m_ry = constrain((int)(4.0f + s_mouth_amp * 22.0f), 4, 26);
    int m_rx = constrain((int)(34.0f - s_mouth_amp * 8.0f + sinf(now * 0.02f) * 6.0f), 22, 42);
    fellipse_fill(cx, my, m_rx + 2, m_ry + 2, C565_SAND);
    fellipse_fill(cx, my, m_rx, m_ry, C565_VOID);
    // Warm orange inner voice bar
    fellipse_fill(cx, my, max(4, m_rx - 8), max(2, m_ry / 3), C565_ORANGE);
  } else if (s_state == GEM_LISTENING) {
    // Pulsing concentric listening aperture
    float pulse = 0.5f + 0.5f * sinf(now * 0.01f);
    int r = 8 + (int)(pulse * 7.0f) + (s_mic_peak / 14);
    fellipse_ring(cx, my, r + 10, r, C565_ORANGE);
    fcircle(cx, my, 4 + (int)(pulse * 3.0f), C565_CHALK);
  } else if (s_state == GEM_THINKING) {
    // 3 scanning thinking dots across mouth line
    int active_dot = (now / 220) % 3;
    for (int i = -1; i <= 1; i++) {
      uint16_t dc = ((i + 1) == active_dot) ? C565_ORANGE : C565_SAND;
      fcircle(cx + i * 18, my, ((i + 1) == active_dot) ? 5 : 3, dc);
    }
  } else {
    // Calm slight curved smile when READY / IDLE
    for (int dx = -30; dx <= 30; dx++) {
      int curve = (dx * dx) / 220;
      int yy = my + 3 - curve;
      fpx(cx + dx, yy, C565_CHALK);
      fpx(cx + dx, yy + 1, C565_SAND);
    }
  }

  lv_obj_invalidate(s_canvas);
}

static void set_gemini_state(GeminiState st, const char *caption = nullptr) {
  s_state = st;
  s_state_enter_ms = millis();

  const char *pill_txt = "READY";
  uint32_t pill_col = COL_OLIVE_HEX;
  const char *btn_txt = "TAP TO TALK";

  switch (st) {
    case GEM_READY:
      pill_txt = "READY";
      pill_col = COL_OLIVE_HEX;
      btn_txt = "TAP TO TALK";
      break;
    case GEM_LISTENING:
      pill_txt = "LISTENING";
      pill_col = COL_ORANGE_HEX;
      btn_txt = "STOP & SEND";
      break;
    case GEM_THINKING:
      pill_txt = "THINKING";
      pill_col = COL_SAND_HEX;
      btn_txt = "CANCEL";
      break;
    case GEM_SPEAKING:
      pill_txt = "SPEAKING";
      pill_col = COL_ORANGE_HEX;
      btn_txt = "TAP TO MUTE";
      break;
    case GEM_MUTED:
      pill_txt = "MUTED";
      pill_col = COL_TERRA_HEX;
      btn_txt = "TAP TO TALK";
      break;
  }

  if (s_state_lbl) lv_label_set_text(s_state_lbl, pill_txt);
  if (s_state_pill) lv_obj_set_style_border_color(s_state_pill, lv_color_hex(pill_col), 0);
  if (s_state_lbl) lv_obj_set_style_text_color(s_state_lbl, lv_color_hex(pill_col), 0);
  if (s_action_btn_lbl) lv_label_set_text(s_action_btn_lbl, btn_txt);
  if (caption && s_caption_lbl) lv_label_set_text(s_caption_lbl, caption);
}

static void gemini_api_task(void *param) {
  const char *prompt = (const char *)param;
  const GadConfig &cfg = hw_get_config();
  bool got_online = false;

  if (cfg.has_wifi && cfg.has_gemini) {
    if (WiFi.status() != WL_CONNECTED) {
      WiFi.mode(WIFI_STA);
      WiFi.begin(cfg.wifi_ssid, cfg.wifi_pass);
      uint32_t t0 = millis();
      while (WiFi.status() != WL_CONNECTED && (millis() - t0) < 6000) {
        vTaskDelay(pdMS_TO_TICKS(150));
      }
    }
    if (WiFi.status() == WL_CONNECTED) {
      WiFiClientSecure client;
      client.setInsecure();
      HTTPClient http;
      String url = String("https://generativelanguage.googleapis.com/v1beta/models/gemini-2.0-flash:generateContent?key=") + cfg.gemini_api_key;
      if (http.begin(client, url)) {
        http.addHeader("Content-Type", "application/json");
        http.addHeader("x-goog-api-key", cfg.gemini_api_key);
        http.setTimeout(8000);
        String body = String("{\"contents\":[{\"parts\":[{\"text\":\"Reply in under 20 words for a wristwatch display: ") + prompt + "\"}]}]}";
        int code = http.POST(body);
        if (code == 200) {
          String resp = http.getString();
          int pos = resp.indexOf("\"text\":");
          if (pos > 0) {
            int q1 = resp.indexOf('"', pos + 7);
            int q2 = resp.indexOf('"', q1 + 1);
            if (q1 > 0 && q2 > q1) {
              String text = resp.substring(q1 + 1, q2);
              text.replace("\\n", " ");
              strncpy(s_pending_reply, text.c_str(), sizeof(s_pending_reply) - 1);
              s_pending_reply[sizeof(s_pending_reply) - 1] = '\0';
              got_online = true;
            }
          }
        }
        http.end();
      }
    }
  }

  if (!got_online) {
    vTaskDelay(pdMS_TO_TICKS(900));
    strncpy(s_pending_reply, DEMO_REPLIES[s_prompt_idx % 3], sizeof(s_pending_reply) - 1);
  }

  s_reply_ready = true;
  s_api_busy = false;
  vTaskDelete(NULL);
}

static void action_btn_cb(lv_event_t *) {
  gadigaram_notify_activity();
  if (s_state == GEM_READY || s_state == GEM_MUTED) {
    audio_stop(); // free I2S for mic sampling
    audio_play_ui_chime(880, 55);
    s_mic_peak = 0;
    set_gemini_state(GEM_LISTENING, "Listening... speak now, then tap STOP.");
  } else if (s_state == GEM_LISTENING) {
    set_gemini_state(GEM_THINKING, "Processing request via Gemini...");
    if (!s_api_busy) {
      s_api_busy = true;
      s_reply_ready = false;
      const char *prompt = DEMO_PROMPTS[s_prompt_idx % 3];
      s_prompt_idx++;
      xTaskCreatePinnedToCore(gemini_api_task, "gem_api", 10240, (void *)prompt, 1, NULL, 0);
    }
  } else if (s_state == GEM_SPEAKING || s_state == GEM_THINKING) {
    set_gemini_state(GEM_MUTED, "Session paused. Tap to talk again.");
  }
}

static void back_home_cb(lv_event_t *) {
  ui_gemini_on_leave();
  gadigaram_switch_screen(SCR_WATCH);
}

void ui_gemini_on_leave() {
  if (s_state != GEM_READY) {
    set_gemini_state(GEM_READY, "Tap below to start Gemini Live.");
  }
}

lv_obj_t *ui_gemini_create() {
  s_scr = lv_obj_create(NULL);
  gad_style_screen(s_scr, COL_VOID_HEX);

  // Top Bar (inset cleanly inside curved AMOLED corners)
  lv_obj_t *btn_home = gad_create_tile_btn(s_scr, 28, 18, 74, 30, "< HOME",
                                           &lv_font_montserrat_12, COL_SLATE_HEX, COL_SAND_HEX, COL_BORDER_HEX);
  lv_obj_set_style_radius(btn_home, 14, 0);
  lv_obj_add_event_cb(btn_home, back_home_cb, LV_EVENT_CLICKED, NULL);

  lv_obj_t *hdr = lv_label_create(s_scr);
  lv_label_set_text(hdr, "GEMINI INTERFACE");
  lv_obj_set_style_text_font(hdr, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(hdr, LV_COL_CHALK, 0);
  lv_obj_set_style_text_letter_space(hdr, 2, 0);
  lv_obj_align(hdr, LV_ALIGN_TOP_MID, 6, 25);

  s_net_lbl = lv_label_create(s_scr);
  const GadConfig &cfg = hw_get_config();
  lv_label_set_text(s_net_lbl, (cfg.has_wifi && cfg.has_gemini) ? "API" : "LOC");
  lv_obj_set_style_text_font(s_net_lbl, &lv_font_montserrat_10, 0);
  lv_obj_set_style_text_color(s_net_lbl, (cfg.has_wifi && cfg.has_gemini) ? LV_COL_OLIVE : LV_COL_MUTED, 0);
  lv_obj_align(s_net_lbl, LV_ALIGN_TOP_RIGHT, -28, 26);

  // Animated Expressive Face Canvas (y = 48..316)
  s_buf = (uint16_t *)heap_caps_malloc(FACE_W * FACE_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s_buf) {
    s_canvas = lv_canvas_create(s_scr);
    lv_canvas_set_buffer(s_canvas, s_buf, FACE_W, FACE_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_canvas, (GAD_W - FACE_W) / 2, 48);
    lv_obj_set_style_radius(s_canvas, 10, 0);
    lv_obj_set_style_clip_corner(s_canvas, true, 0);
  }

  // State Pill (y = 324..352)
  s_state_pill = lv_obj_create(s_scr);
  lv_obj_set_size(s_state_pill, 136, 28);
  lv_obj_align(s_state_pill, LV_ALIGN_TOP_MID, 0, 324);
  lv_obj_set_style_radius(s_state_pill, 14, 0);
  lv_obj_set_style_bg_color(s_state_pill, LV_COL_SLATE, 0);
  lv_obj_set_style_border_width(s_state_pill, 1, 0);
  lv_obj_set_style_border_color(s_state_pill, LV_COL_OLIVE, 0);
  lv_obj_set_style_pad_all(s_state_pill, 0, 0);
  lv_obj_clear_flag(s_state_pill, LV_OBJ_FLAG_SCROLLABLE);

  s_state_lbl = lv_label_create(s_state_pill);
  lv_label_set_text(s_state_lbl, "READY");
  lv_obj_set_style_text_font(s_state_lbl, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(s_state_lbl, LV_COL_OLIVE, 0);
  lv_obj_set_style_text_letter_space(s_state_lbl, 2, 0);
  lv_obj_center(s_state_lbl);

  // 3-Line Live Caption Box (y = 360..428)
  s_caption_lbl = lv_label_create(s_scr);
  lv_label_set_text(s_caption_lbl, "Tap below to start Gemini Live.\nAdd /gadigaram.cfg on SD for cloud API.");
  lv_label_set_long_mode(s_caption_lbl, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(s_caption_lbl, 356);
  lv_obj_set_style_text_align(s_caption_lbl, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_font(s_caption_lbl, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(s_caption_lbl, LV_COL_CHALK, 0);
  lv_obj_align(s_caption_lbl, LV_ALIGN_TOP_MID, 0, 362);

  // Bottom Touch Target (y = 438..486)
  lv_obj_t *act_btn = gad_create_tile_btn(s_scr, 45, 438, GAD_W - 90, 48, "TAP TO TALK",
                                          &lv_font_montserrat_16, COL_ORANGE_HEX, COL_VOID_HEX, COL_ORANGE_HEX);
  s_action_btn_lbl = lv_obj_get_child(act_btn, 0);
  lv_obj_add_event_cb(act_btn, action_btn_cb, LV_EVENT_CLICKED, NULL);

  render_face(millis());
  return s_scr;
}

void ui_gemini_update() {
  uint32_t now = millis();
  if (now - s_last_frame_ms < 45) return;
  s_last_frame_ms = now;

  // Natural blinking every 3-5 seconds (~120ms duration)
  if (now >= s_next_blink_ms) {
    s_blink_end_ms = now + 120;
    s_next_blink_ms = now + 3000 + (uint32_t)random(0, 2200);
  }

  // Subtle pupil glancing
  if (now >= s_next_glance_ms) {
    s_next_glance_ms = now + 1400 + (uint32_t)random(0, 1800);
    s_target_px = (float)random(-5, 6);
    s_target_py = (float)random(-3, 4);
  }
  s_pupil_x += (s_target_px - s_pupil_x) * 0.25f;
  s_pupil_y += (s_target_py - s_pupil_y) * 0.25f;

  // State machine dynamics
  if (s_state == GEM_LISTENING) {
    s_mic_peak = audio_sample_mic_rms();
  } else if (s_state == GEM_THINKING) {
    if (s_reply_ready) {
      s_reply_ready = false;
      audio_play_ui_chime(660, 60);
      set_gemini_state(GEM_SPEAKING, s_pending_reply);
    }
  } else if (s_state == GEM_SPEAKING) {
    // Smooth speech phoneme envelope for animated mouth
    uint32_t elapsed = now - s_state_enter_ms;
    float env = 0.5f + 0.5f * sinf(elapsed * 0.025f) * cosf(elapsed * 0.011f);
    s_mouth_amp = 0.2f + env * 0.8f;
    if (elapsed > 4500) {
      s_mouth_amp = 0.0f;
      set_gemini_state(GEM_READY, s_pending_reply);
    }
  } else {
    s_mouth_amp = 0.0f;
  }

  render_face(now);
}
