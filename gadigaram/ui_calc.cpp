#include "ui_calc.h"
#include "gadigaram_theme.h"
#include <math.h>

static lv_obj_t *s_scr = nullptr;
static lv_obj_t *s_expr_lbl = nullptr;
static lv_obj_t *s_main_lbl = nullptr;

static double s_acc = 0.0;
static char s_op = 0;
static char s_entry[24] = "0";
static char s_expr[48] = "";
static bool s_new_entry = true;
static bool s_error = false;

static void format_double(double v, char *out, size_t len) {
  if (isnan(v) || isinf(v)) {
    strncpy(out, "ERR", len - 1);
    out[len - 1] = '\0';
    return;
  }
  if (fabs(v) >= 1e10 || (fabs(v) > 0 && fabs(v) < 1e-6)) {
    snprintf(out, len, "%.4e", v);
    return;
  }
  snprintf(out, len, "%.6f", v);
  // Trim trailing zeros after decimal point
  char *dot = strchr(out, '.');
  if (dot) {
    char *end = out + strlen(out) - 1;
    while (end > dot && *end == '0') *end-- = '\0';
    if (end == dot) *end = '\0';
  }
  if (strcmp(out, "-0") == 0) strcpy(out, "0");
}

static void refresh_display() {
  lv_label_set_text(s_expr_lbl, s_expr);
  lv_label_set_text(s_main_lbl, s_error ? "ERR" : s_entry);

  size_t n = strlen(s_entry);
  if (n > 11) {
    lv_obj_set_style_text_font(s_main_lbl, &lv_font_montserrat_26, 0);
  } else if (n > 8) {
    lv_obj_set_style_text_font(s_main_lbl, &lv_font_montserrat_34, 0);
  } else {
    lv_obj_set_style_text_font(s_main_lbl, &lv_font_montserrat_44, 0);
  }
}

static double apply_op(double a, double b, char op) {
  switch (op) {
    case '+': return a + b;
    case '-': return a - b;
    case '*': return a * b;
    case '/':
      if (fabs(b) < 1e-12) { s_error = true; return 0.0; }
      return a / b;
    default: return b;
  }
}

static const char *op_symbol(char op) {
  switch (op) {
    case '+': return "+";
    case '-': return "-";
    case '*': return "x";
    case '/': return "/";
    default: return "";
  }
}

static void calc_key_cb(lv_event_t *e) {
  const char *k = (const char *)lv_event_get_user_data(e);
  if (!k) return;

  if (strcmp(k, "AC") == 0) {
    s_acc = 0.0;
    s_op = 0;
    strcpy(s_entry, "0");
    s_expr[0] = '\0';
    s_new_entry = true;
    s_error = false;
    refresh_display();
    return;
  }

  if (s_error) {
    s_error = false;
    strcpy(s_entry, "0");
    s_new_entry = true;
  }

  if ((k[0] >= '0' && k[0] <= '9') || k[0] == '.') {
    if (s_new_entry) {
      if (k[0] == '.') strcpy(s_entry, "0.");
      else { s_entry[0] = k[0]; s_entry[1] = '\0'; }
      s_new_entry = false;
    } else {
      if (k[0] == '.' && strchr(s_entry, '.') != nullptr) return;
      if (strlen(s_entry) < 13) {
        if (strcmp(s_entry, "0") == 0 && k[0] != '.') {
          s_entry[0] = k[0];
          s_entry[1] = '\0';
        } else {
          strncat(s_entry, k, 1);
        }
      }
    }
  } else if (strcmp(k, "+/-") == 0) {
    double v = atof(s_entry);
    format_double(-v, s_entry, sizeof(s_entry));
  } else if (strcmp(k, "%") == 0) {
    double v = atof(s_entry) / 100.0;
    format_double(v, s_entry, sizeof(s_entry));
    s_new_entry = true;
  } else if (k[0] == '+' || k[0] == '-' || k[0] == '*' || k[0] == '/') {
    double cur = atof(s_entry);
    if (s_op && !s_new_entry) {
      s_acc = apply_op(s_acc, cur, s_op);
      format_double(s_acc, s_entry, sizeof(s_entry));
    } else {
      s_acc = cur;
    }
    s_op = k[0];
    char abuf[24];
    format_double(s_acc, abuf, sizeof(abuf));
    snprintf(s_expr, sizeof(s_expr), "%s %s", abuf, op_symbol(s_op));
    s_new_entry = true;
  } else if (k[0] == '=') {
    if (s_op) {
      double cur = atof(s_entry);
      char abuf[24], bbuf[24];
      format_double(s_acc, abuf, sizeof(abuf));
      format_double(cur, bbuf, sizeof(bbuf));
      snprintf(s_expr, sizeof(s_expr), "%s %s %s =", abuf, op_symbol(s_op), bbuf);
      s_acc = apply_op(s_acc, cur, s_op);
      format_double(s_acc, s_entry, sizeof(s_entry));
      s_op = 0;
      s_new_entry = true;
    }
  }

  refresh_display();
}

static void back_home_cb(lv_event_t *) {
  gadigaram_switch_screen(SCR_WATCH);
}

lv_obj_t *ui_calc_create() {
  s_scr = lv_obj_create(NULL);
  gad_style_screen(s_scr, COL_VOID_HEX);

  // Top Bar (inset cleanly inside curved AMOLED corners)
  lv_obj_t *btn_home = gad_create_tile_btn(s_scr, 28, 16, 74, 28, "< HOME",
                                           &lv_font_montserrat_12, COL_SLATE_HEX, COL_SAND_HEX, COL_BORDER_HEX);
  lv_obj_set_style_radius(btn_home, 14, 0);
  lv_obj_add_event_cb(btn_home, back_home_cb, LV_EVENT_CLICKED, NULL);

  lv_obj_t *title = lv_label_create(s_scr);
  lv_label_set_text(title, "CALCULATOR");
  lv_obj_set_style_text_font(title, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(title, LV_COL_MUTED, 0);
  lv_obj_set_style_text_letter_space(title, 3, 0);
  lv_obj_align(title, LV_ALIGN_TOP_MID, 16, 22);

  // Recessed Amber LED Display Well (y = 46..148)
  lv_obj_t *well = lv_obj_create(s_scr);
  lv_obj_set_pos(well, 14, 46);
  lv_obj_set_size(well, GAD_W - 28, 102);
  lv_obj_set_style_radius(well, 10, 0);
  lv_obj_set_style_bg_color(well, LV_COL_WELL, 0);
  lv_obj_set_style_bg_opa(well, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(well, LV_COL_BORDER, 0);
  lv_obj_set_style_border_width(well, 1, 0);
  lv_obj_set_style_pad_all(well, 10, 0);
  lv_obj_clear_flag(well, LV_OBJ_FLAG_SCROLLABLE);

  s_expr_lbl = lv_label_create(well);
  lv_label_set_text(s_expr_lbl, "");
  lv_obj_set_width(s_expr_lbl, GAD_W - 52);
  lv_obj_set_style_text_align(s_expr_lbl, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_style_text_font(s_expr_lbl, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(s_expr_lbl, LV_COL_MUTED, 0);
  lv_obj_align(s_expr_lbl, LV_ALIGN_TOP_RIGHT, 0, 2);

  s_main_lbl = lv_label_create(well);
  lv_label_set_text(s_main_lbl, "0");
  lv_obj_set_width(s_main_lbl, GAD_W - 52);
  lv_obj_set_style_text_align(s_main_lbl, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_style_text_font(s_main_lbl, &lv_font_montserrat_44, 0);
  // Classic glowing Braun/TE warm burnt-orange LED readout (like attached image!)
  lv_obj_set_style_text_color(s_main_lbl, LV_COL_ORANGE, 0);
  lv_obj_align(s_main_lbl, LV_ALIGN_BOTTOM_RIGHT, 0, -2);

  // 4 x 5 Tactile Braun/TE Key Grid (y = 158..490)
  const int kw = 90;
  const int kh = 60;
  const int gap = 7;
  const int x0 = (GAD_W - (4 * kw + 3 * gap)) / 2;
  const int y0 = 158;

  struct KeyDef { const char *lbl; const char *cmd; int col; int row; int span; uint32_t bg; uint32_t fg; uint32_t br; };
  static const KeyDef KEYS[] = {
    { "AC",  "AC",  0, 0, 1, COL_SLATE_HEX,  COL_TERRA_HEX, COL_BORDER_HEX },
    { "+/-", "+/-", 1, 0, 1, COL_SLATE_HEX,  COL_MUTED_HEX, COL_BORDER_HEX },
    { "%",   "%",   2, 0, 1, COL_SLATE_HEX,  COL_MUTED_HEX, COL_BORDER_HEX },
    { "/",   "/",   3, 0, 1, COL_SLATE_HEX,  COL_SAND_HEX,  COL_BORDER_HEX },

    { "7",   "7",   0, 1, 1, 0x1E1C1A,       COL_CHALK_HEX, COL_BORDER_HEX },
    { "8",   "8",   1, 1, 1, 0x1E1C1A,       COL_CHALK_HEX, COL_BORDER_HEX },
    { "9",   "9",   2, 1, 1, 0x1E1C1A,       COL_CHALK_HEX, COL_BORDER_HEX },
    { "x",   "*",   3, 1, 1, COL_SLATE_HEX,  COL_SAND_HEX,  COL_BORDER_HEX },

    { "4",   "4",   0, 2, 1, 0x1E1C1A,       COL_CHALK_HEX, COL_BORDER_HEX },
    { "5",   "5",   1, 2, 1, 0x1E1C1A,       COL_CHALK_HEX, COL_BORDER_HEX },
    { "6",   "6",   2, 2, 1, 0x1E1C1A,       COL_CHALK_HEX, COL_BORDER_HEX },
    { "-",   "-",   3, 2, 1, COL_SLATE_HEX,  COL_SAND_HEX,  COL_BORDER_HEX },

    { "1",   "1",   0, 3, 1, 0x1E1C1A,       COL_CHALK_HEX, COL_BORDER_HEX },
    { "2",   "2",   1, 3, 1, 0x1E1C1A,       COL_CHALK_HEX, COL_BORDER_HEX },
    { "3",   "3",   2, 3, 1, 0x1E1C1A,       COL_CHALK_HEX, COL_BORDER_HEX },
    { "+",   "+",   3, 3, 1, COL_SLATE_HEX,  COL_SAND_HEX,  COL_BORDER_HEX },

    { "0",   "0",   0, 4, 2, 0x1E1C1A,       COL_CHALK_HEX, COL_BORDER_HEX },
    { ".",   ".",   2, 4, 1, 0x1E1C1A,       COL_CHALK_HEX, COL_BORDER_HEX },
    { "=",   "=",   3, 4, 1, COL_ORANGE_HEX, COL_VOID_HEX,  COL_ORANGE_HEX }
  };

  for (size_t i = 0; i < sizeof(KEYS) / sizeof(KEYS[0]); i++) {
    const KeyDef &kd = KEYS[i];
    int x = x0 + kd.col * (kw + gap);
    int y = y0 + kd.row * (kh + gap);
    int w = kd.span * kw + (kd.span - 1) * gap;
    const lv_font_t *fnt = (strlen(kd.lbl) > 1) ? &lv_font_montserrat_18 : &lv_font_montserrat_26;
    lv_obj_t *btn = gad_create_tile_btn(s_scr, x, y, w, kh, kd.lbl, fnt, kd.bg, kd.fg, kd.br);
    lv_obj_add_event_cb(btn, calc_key_cb, LV_EVENT_CLICKED, (void *)kd.cmd);
  }

  return s_scr;
}
