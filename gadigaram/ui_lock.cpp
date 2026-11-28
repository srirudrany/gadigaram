#include "ui_lock.h"
#include "gadigaram_theme.h"
#include "hw_manager.h"

static lv_obj_t *s_scr = nullptr;
static lv_obj_t *s_status_lbl = nullptr;
static lv_obj_t *s_dots_cont = nullptr;
static lv_obj_t *s_dots[4] = {nullptr};

static char s_pin[5] = {0};
static int s_len = 0;
static int s_fail_count = 0;
static uint32_t s_lockout_until_ms = 0;
static ScreenId s_pending_target = SCR_WATCH;

void ui_lock_set_target(ScreenId target) {
  s_pending_target = target;
}

static void lock_cancel_cb(lv_event_t *) {
  ui_lock_reset();
  gadigaram_switch_screen(SCR_WATCH);
}

static void update_dots(bool error_flash) {
  for (int i = 0; i < 4; i++) {
    if (!s_dots[i]) continue;
    if (error_flash) {
      lv_obj_set_style_bg_color(s_dots[i], LV_COL_TERRA, 0);
      lv_obj_set_style_bg_opa(s_dots[i], LV_OPA_COVER, 0);
      lv_obj_set_style_border_color(s_dots[i], LV_COL_TERRA, 0);
    } else if (i < s_len) {
      lv_obj_set_style_bg_color(s_dots[i], LV_COL_ORANGE, 0);
      lv_obj_set_style_bg_opa(s_dots[i], LV_OPA_COVER, 0);
      lv_obj_set_style_border_color(s_dots[i], LV_COL_ORANGE, 0);
    } else {
      lv_obj_set_style_bg_opa(s_dots[i], LV_OPA_TRANSP, 0);
      lv_obj_set_style_border_color(s_dots[i], lv_color_hex(COL_BORDER_DIM_HEX), 0);
    }
  }
}

static void shake_anim_cb(void *var, int32_t v) {
  lv_obj_set_style_translate_x((lv_obj_t *)var, v, 0);
}

static void trigger_wrong_pin() {
  update_dots(true);
  s_fail_count++;
  if (s_fail_count >= 5) {
    s_lockout_until_ms = millis() + 8000;
    lv_label_set_text(s_status_lbl, "LOCKOUT // WAIT 8S");
  } else {
    lv_label_set_text(s_status_lbl, "INVALID CODE // RETRY");
  }
  lv_obj_set_style_text_color(s_status_lbl, LV_COL_TERRA, 0);

  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, s_dots_cont);
  lv_anim_set_values(&a, -8, 8);
  lv_anim_set_duration(&a, 45);
  lv_anim_set_playback_duration(&a, 45);
  lv_anim_set_repeat_count(&a, 2);
  lv_anim_set_exec_cb(&a, shake_anim_cb);
  lv_anim_set_completed_cb(&a, [](lv_anim_t *) {
    lv_obj_set_style_translate_x(s_dots_cont, 0, 0);
    s_len = 0;
    s_pin[0] = '\0';
    update_dots(false);
  });
  lv_anim_start(&a);
}

static void submit_pin() {
  if (millis() < s_lockout_until_ms) {
    lv_label_set_text(s_status_lbl, "LOCKOUT ACTIVE");
    return;
  }
  if (s_len < 4) return;
  s_pin[4] = '\0';
  if (hw_verify_pin(s_pin)) {
    s_fail_count = 0;
    ScreenId dest = s_pending_target;
    s_pending_target = SCR_WATCH;
    ui_lock_reset();
    gadigaram_switch_screen(dest);
  } else {
    trigger_wrong_pin();
  }
}

static void keypad_btn_cb(lv_event_t *e) {
  if (millis() < s_lockout_until_ms) {
    lv_label_set_text(s_status_lbl, "LOCKOUT ACTIVE");
    return;
  }

  intptr_t code = (intptr_t)lv_event_get_user_data(e);
  if (code == -1) {
    // CLR / Backspace
    if (s_len > 0) {
      s_len--;
      s_pin[s_len] = '\0';
    }
    lv_label_set_text(s_status_lbl, "LOCKED // ENTER CODE");
    lv_obj_set_style_text_color(s_status_lbl, LV_COL_MUTED, 0);
    update_dots(false);
  } else if (code == -2) {
    // OK
    submit_pin();
  } else if (code >= 0 && code <= 9) {
    if (s_len < 4) {
      int idx = s_len;
      s_pin[s_len++] = (char)('0' + code);
      s_pin[s_len] = '\0';
      lv_label_set_text(s_status_lbl, "LOCKED // ENTER CODE");
      lv_obj_set_style_text_color(s_status_lbl, LV_COL_MUTED, 0);
      update_dots(false);

      // Apple-style spring pop animation on the newly filled PIN dot
      if (s_dots[idx]) {
        lv_obj_set_style_transform_pivot_x(s_dots[idx], 10, 0);
        lv_obj_set_style_transform_pivot_y(s_dots[idx], 10, 0);
        lv_anim_t pop;
        lv_anim_init(&pop);
        lv_anim_set_var(&pop, s_dots[idx]);
        lv_anim_set_values(&pop, 140, 256);
        lv_anim_set_duration(&pop, 140);
        lv_anim_set_path_cb(&pop, lv_anim_path_overshoot);
        lv_anim_set_exec_cb(&pop, [](void *var, int32_t v) {
          lv_obj_set_style_transform_scale((lv_obj_t *)var, v, 0);
        });
        lv_anim_start(&pop);
      }

      if (s_len == 4) {
        submit_pin();
      }
    }
  }
}

void ui_lock_reset() {
  s_len = 0;
  s_pin[0] = '\0';
  if (s_status_lbl) {
    lv_label_set_text(s_status_lbl, "LOCKED // ENTER CODE");
    lv_obj_set_style_text_color(s_status_lbl, LV_COL_MUTED, 0);
  }
  update_dots(false);
}

lv_obj_t *ui_lock_create() {
  s_scr = lv_obj_create(NULL);
  gad_style_screen(s_scr, COL_VOID_HEX);

  // Back button inset safely inside rounded AMOLED corner
  lv_obj_t *btn_back = gad_create_tile_btn(s_scr, 28, 20, 72, 32, "< BACK",
                                           &lv_font_montserrat_12, COL_SLATE_HEX, COL_SAND_HEX, COL_BORDER_HEX);
  lv_obj_set_style_radius(btn_back, 14, 0);
  lv_obj_add_event_cb(btn_back, lock_cancel_cb, LV_EVENT_CLICKED, NULL);

  // Header
  lv_obj_t *title = lv_label_create(s_scr);
  lv_label_set_text(title, "GADIGARAM");
  lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(title, LV_COL_CHALK, 0);
  lv_obj_set_style_text_letter_space(title, 4, 0);
  lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 20);

  s_status_lbl = lv_label_create(s_scr);
  lv_label_set_text(s_status_lbl, "LOCKED // ENTER CODE");
  lv_obj_set_style_text_font(s_status_lbl, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(s_status_lbl, LV_COL_MUTED, 0);
  lv_obj_set_style_text_letter_space(s_status_lbl, 2, 0);
  lv_obj_align(s_status_lbl, LV_ALIGN_TOP_MID, 0, 48);

  // 4 PIN slots
  s_dots_cont = lv_obj_create(s_scr);
  lv_obj_set_size(s_dots_cont, 160, 32);
  lv_obj_align(s_dots_cont, LV_ALIGN_TOP_MID, 0, 78);
  lv_obj_set_style_bg_opa(s_dots_cont, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(s_dots_cont, 0, 0);
  lv_obj_set_style_pad_all(s_dots_cont, 0, 0);
  lv_obj_clear_flag(s_dots_cont, LV_OBJ_FLAG_SCROLLABLE);

  for (int i = 0; i < 4; i++) {
    s_dots[i] = lv_obj_create(s_dots_cont);
    lv_obj_set_size(s_dots[i], 20, 20);
    lv_obj_set_pos(s_dots[i], 14 + i * 38, 6);
    lv_obj_set_style_radius(s_dots[i], LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(s_dots[i], 2, 0);
    lv_obj_clear_flag(s_dots[i], LV_OBJ_FLAG_SCROLLABLE);
  }
  update_dots(false);

  // 3 x 4 Tactile Industrial Keypad Matrix (y = 130..476)
  const int kw = 114;
  const int kh = 76;
  const int gap = 10;
  const int x0 = (GAD_W - (3 * kw + 2 * gap)) / 2;
  const int y0 = 132;

  const char *labels[12] = {
    "1", "2", "3",
    "4", "5", "6",
    "7", "8", "9",
    "CLR", "0", "OK"
  };
  const int codes[12] = {
    1, 2, 3,
    4, 5, 6,
    7, 8, 9,
    -1, 0, -2
  };

  for (int i = 0; i < 12; i++) {
    int r = i / 3;
    int c = i % 3;
    int x = x0 + c * (kw + gap);
    int y = y0 + r * (kh + gap);

    uint32_t bg = COL_SLATE_HEX;
    uint32_t fg = COL_CHALK_HEX;
    uint32_t br = COL_BORDER_HEX;
    const lv_font_t *fnt = &lv_font_montserrat_28;

    if (codes[i] == -1) {
      fg = COL_TERRA_HEX;
      fnt = &lv_font_montserrat_18;
    } else if (codes[i] == -2) {
      bg = COL_ORANGE_HEX;
      fg = COL_VOID_HEX;
      br = COL_ORANGE_HEX;
      fnt = &lv_font_montserrat_18;
    }

    lv_obj_t *btn = gad_create_tile_btn(s_scr, x, y, kw, kh, labels[i], fnt, bg, fg, br);
    lv_obj_add_event_cb(btn, keypad_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)codes[i]);
  }

  return s_scr;
}
