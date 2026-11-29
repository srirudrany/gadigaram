#include "ui_chrono.h"
#include "gadigaram_theme.h"
#include "audio_engine.h"

enum ChronoTab {
  TAB_SW = 0,
  TAB_TIMER,
  TAB_ALARM,
  TAB_STEPS
};

static lv_obj_t *s_scr = nullptr;
static lv_obj_t *s_tab_btns[4] = { nullptr };
static lv_obj_t *s_panels[4] = { nullptr };
static ChronoTab s_cur_tab = TAB_SW;

// --- Pedometer & Essentials UI ---
static lv_obj_t *s_steps_lbl = nullptr;
static lv_obj_t *s_steps_bar = nullptr;
static lv_obj_t *s_steps_meta_lbl = nullptr;
static lv_obj_t *s_chime_btn = nullptr;
static lv_obj_t *s_chime_lbl = nullptr;
static lv_obj_t *s_move_btn = nullptr;
static lv_obj_t *s_move_lbl = nullptr;

// --- Stopwatch state ---
static bool s_sw_running = false;
static uint32_t s_sw_start_ms = 0;
static uint32_t s_sw_accum_ms = 0;
static lv_obj_t *s_sw_lbl = nullptr;
static lv_obj_t *s_sw_btn_lbl = nullptr;
static lv_obj_t *s_sw_laps_lbl = nullptr;
static char s_lap_lines[3][24] = { "", "", "" };
static int s_lap_count = 0;

// --- Timer state ---
static bool s_tm_running = false;
static uint32_t s_tm_set_sec = 60;
static uint32_t s_tm_rem_ms = 60000;
static uint32_t s_tm_last_ms = 0;
static bool s_tm_ringing = false;
static lv_obj_t *s_tm_lbl = nullptr;
static lv_obj_t *s_tm_btn_lbl = nullptr;
static lv_obj_t *s_tm_status_lbl = nullptr;

// --- Alarm state ---
static bool s_al_enabled = false;
static int s_al_hour = 7;
static int s_al_min = 30;
static bool s_al_ringing = false;
static uint8_t s_al_last_fired_min = 255;
static lv_obj_t *s_al_lbl = nullptr;
static lv_obj_t *s_al_btn_lbl = nullptr;
static lv_obj_t *s_al_btn = nullptr;
static lv_obj_t *s_al_status_lbl = nullptr;

static uint32_t s_last_chime_ms = 0;
static uint32_t s_last_ui_ms = 0;

static void select_tab(ChronoTab tab) {
  s_cur_tab = tab;
  for (int i = 0; i < 4; i++) {
    bool active = (i == (int)tab);
    if (s_panels[i]) {
      if (active) lv_obj_clear_flag(s_panels[i], LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(s_panels[i], LV_OBJ_FLAG_HIDDEN);
    }
    if (s_tab_btns[i]) {
      lv_obj_set_style_bg_color(s_tab_btns[i], active ? LV_COL_ORANGE : LV_COL_SLATE, 0);
      lv_obj_set_style_border_color(s_tab_btns[i], active ? LV_COL_ORANGE : LV_COL_BORDER, 0);
      lv_obj_t *lbl = lv_obj_get_child(s_tab_btns[i], 0);
      if (lbl) lv_obj_set_style_text_color(lbl, active ? LV_COL_VOID : LV_COL_CHALK, 0);
    }
  }
}

static void tab_btn_cb(lv_event_t *e) {
  gadigaram_notify_activity();
  select_tab((ChronoTab)(intptr_t)lv_event_get_user_data(e));
}

static void back_home_cb(lv_event_t *) {
  s_tm_ringing = false;
  s_al_ringing = false;
  gadigaram_switch_screen(SCR_WATCH);
}

// --- Stopwatch Callbacks ---
static uint32_t sw_total_ms() {
  return s_sw_accum_ms + (s_sw_running ? (millis() - s_sw_start_ms) : 0);
}

static void sw_start_pause_cb(lv_event_t *) {
  gadigaram_notify_activity();
  if (s_sw_running) {
    s_sw_accum_ms += (millis() - s_sw_start_ms);
    s_sw_running = false;
  } else {
    s_sw_start_ms = millis();
    s_sw_running = true;
  }
  lv_label_set_text(s_sw_btn_lbl, s_sw_running ? "PAUSE" : "START");
}

static void sw_lap_cb(lv_event_t *) {
  gadigaram_notify_activity();
  uint32_t ms = sw_total_ms();
  s_lap_count++;
  strncpy(s_lap_lines[2], s_lap_lines[1], sizeof(s_lap_lines[2]));
  strncpy(s_lap_lines[1], s_lap_lines[0], sizeof(s_lap_lines[1]));
  snprintf(s_lap_lines[0], sizeof(s_lap_lines[0]), "L%02d  %02lu:%02lu.%lu",
           s_lap_count, (unsigned long)((ms / 60000) % 100),
           (unsigned long)((ms / 1000) % 60), (unsigned long)((ms / 100) % 10));
  char all[96];
  snprintf(all, sizeof(all), "%s\n%s\n%s", s_lap_lines[0], s_lap_lines[1], s_lap_lines[2]);
  lv_label_set_text(s_sw_laps_lbl, all);
}

static void sw_reset_cb(lv_event_t *) {
  gadigaram_notify_activity();
  s_sw_running = false;
  s_sw_accum_ms = 0;
  s_lap_count = 0;
  s_lap_lines[0][0] = s_lap_lines[1][0] = s_lap_lines[2][0] = '\0';
  lv_label_set_text(s_sw_btn_lbl, "START");
  lv_label_set_text(s_sw_lbl, "00:00.0");
  lv_label_set_text(s_sw_laps_lbl, "NO LAPS RECORDED");
}

// --- Timer Callbacks ---
static void refresh_timer_ui() {
  uint32_t sec = (s_tm_rem_ms + 999) / 1000;
  char buf[16];
  snprintf(buf, sizeof(buf), "%02lu:%02lu", (unsigned long)(sec / 60), (unsigned long)(sec % 60));
  lv_label_set_text(s_tm_lbl, buf);
  if (s_tm_ringing) {
    lv_label_set_text(s_tm_status_lbl, "TIMER DONE! TAP STOP");
    lv_obj_set_style_text_color(s_tm_status_lbl, LV_COL_ORANGE, 0);
    lv_label_set_text(s_tm_btn_lbl, "STOP");
  } else {
    lv_label_set_text(s_tm_status_lbl, s_tm_running ? "COUNTING DOWN..." : "SET DURATION");
    lv_obj_set_style_text_color(s_tm_status_lbl, s_tm_running ? LV_COL_SAND : LV_COL_MUTED, 0);
    lv_label_set_text(s_tm_btn_lbl, s_tm_running ? "PAUSE" : "START");
  }
}

static void tm_adjust_cb(lv_event_t *e) {
  gadigaram_notify_activity();
  s_tm_ringing = false;
  if (s_tm_running) return;
  int delta = (int)(intptr_t)lv_event_get_user_data(e);
  int next = (int)s_tm_set_sec + delta;
  s_tm_set_sec = (uint32_t)constrain(next, 10, 5999);
  s_tm_rem_ms = s_tm_set_sec * 1000UL;
  refresh_timer_ui();
}

static void tm_start_cb(lv_event_t *) {
  gadigaram_notify_activity();
  if (s_tm_ringing) {
    s_tm_ringing = false;
    s_tm_rem_ms = s_tm_set_sec * 1000UL;
    refresh_timer_ui();
    return;
  }
  if (s_tm_running) {
    s_tm_running = false;
  } else {
    if (s_tm_rem_ms == 0) s_tm_rem_ms = s_tm_set_sec * 1000UL;
    s_tm_last_ms = millis();
    s_tm_running = true;
  }
  refresh_timer_ui();
}

static void tm_reset_cb(lv_event_t *) {
  gadigaram_notify_activity();
  s_tm_running = false;
  s_tm_ringing = false;
  s_tm_rem_ms = s_tm_set_sec * 1000UL;
  refresh_timer_ui();
}

// --- Alarm Callbacks ---
static void refresh_alarm_ui() {
  char buf[12];
  snprintf(buf, sizeof(buf), "%02d:%02d", s_al_hour, s_al_min);
  lv_label_set_text(s_al_lbl, buf);
  if (s_al_ringing) {
    lv_label_set_text(s_al_status_lbl, "ALARM RINGING!");
    lv_obj_set_style_text_color(s_al_status_lbl, LV_COL_ORANGE, 0);
    lv_label_set_text(s_al_btn_lbl, "DISMISS");
    lv_obj_set_style_bg_color(s_al_btn, LV_COL_ORANGE, 0);
  } else {
    lv_label_set_text(s_al_status_lbl, s_al_enabled ? "ALARM ARMED" : "ALARM OFF");
    lv_obj_set_style_text_color(s_al_status_lbl, s_al_enabled ? LV_COL_OLIVE : LV_COL_MUTED, 0);
    lv_label_set_text(s_al_btn_lbl, s_al_enabled ? "ALARM: ON" : "ALARM: OFF");
    lv_obj_set_style_bg_color(s_al_btn, s_al_enabled ? LV_COL_OLIVE : LV_COL_SLATE, 0);
  }
}

static void al_adj_cb(lv_event_t *e) {
  gadigaram_notify_activity();
  s_al_ringing = false;
  int code = (int)(intptr_t)lv_event_get_user_data(e);
  if (code == 1) s_al_hour = (s_al_hour + 1) % 24;
  else if (code == -1) s_al_hour = (s_al_hour + 23) % 24;
  else if (code == 2) s_al_min = (s_al_min + 1) % 60;
  else if (code == -2) s_al_min = (s_al_min + 59) % 60;
  else if (code == 5) s_al_min = (s_al_min + 5) % 60;
  refresh_alarm_ui();
}

static void al_toggle_cb(lv_event_t *) {
  gadigaram_notify_activity();
  if (s_al_ringing) {
    s_al_ringing = false;
    s_al_enabled = false;
  } else {
    s_al_enabled = !s_al_enabled;
    s_al_last_fired_min = 255;
  }
  refresh_alarm_ui();
}

// --- Pedometer & Always-On Essentials Callbacks ---
static void refresh_steps_ui() {
  if (!s_steps_lbl) return;
  GadActivityInfo act = hw_get_activity();
  char buf[24];
  snprintf(buf, sizeof(buf), "%lu", (unsigned long)act.steps);
  lv_label_set_text(s_steps_lbl, buf);

  int pct = (int)min((uint32_t)100, (act.steps * 100UL) / max((uint32_t)1, act.goal_steps));
  lv_bar_set_value(s_steps_bar, pct, LV_ANIM_ON);

  char mbuf[64];
  snprintf(mbuf, sizeof(mbuf), "%.2f KM  ·  %lu KCAL  ·  IDLE %uM",
           act.distance_km, (unsigned long)act.calories, (unsigned)act.idle_minutes);
  lv_label_set_text(s_steps_meta_lbl, mbuf);

  bool ch = hw_get_hourly_chime();
  lv_label_set_text(s_chime_lbl, ch ? "CHIME: ON" : "CHIME: OFF");
  lv_obj_set_style_border_color(s_chime_btn, ch ? LV_COL_OLIVE : LV_COL_BORDER, 0);

  bool mv = hw_get_move_alert();
  lv_label_set_text(s_move_lbl, mv ? "MOVE: ON" : "MOVE: OFF");
  lv_obj_set_style_border_color(s_move_btn, mv ? LV_COL_SAND : LV_COL_BORDER, 0);
}

static void chime_toggle_cb(lv_event_t *) {
  gadigaram_notify_activity();
  hw_set_hourly_chime(!hw_get_hourly_chime());
  refresh_steps_ui();
}

static void move_toggle_cb(lv_event_t *) {
  gadigaram_notify_activity();
  hw_set_move_alert(!hw_get_move_alert());
  refresh_steps_ui();
}

static void steps_reset_cb(lv_event_t *) {
  gadigaram_notify_activity();
  hw_reset_steps();
  refresh_steps_ui();
}

static lv_obj_t *make_panel(lv_obj_t *parent) {
  lv_obj_t *p = lv_obj_create(parent);
  lv_obj_set_pos(p, 20, 114);
  lv_obj_set_size(p, GAD_W - 40, 366);
  lv_obj_set_style_bg_opa(p, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(p, 0, 0);
  lv_obj_set_style_pad_all(p, 0, 0);
  lv_obj_clear_flag(p, LV_OBJ_FLAG_SCROLLABLE);
  return p;
}

lv_obj_t *ui_chrono_create() {
  s_scr = lv_obj_create(NULL);
  gad_style_screen(s_scr, COL_VOID_HEX);

  // Top Bar (inset cleanly for rounded AMOLED corners)
  lv_obj_t *btn_home = gad_create_tile_btn(s_scr, 28, 20, 76, 32, "< HOME",
                                           &lv_font_montserrat_12, COL_SLATE_HEX, COL_SAND_HEX, COL_BORDER_HEX);
  lv_obj_set_style_radius(btn_home, 14, 0);
  lv_obj_add_event_cb(btn_home, back_home_cb, LV_EVENT_CLICKED, NULL);

  lv_obj_t *hdr = lv_label_create(s_scr);
  lv_label_set_text(hdr, "CHRONO SUITE");
  lv_obj_set_style_text_font(hdr, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(hdr, LV_COL_CHALK, 0);
  lv_obj_set_style_text_letter_space(hdr, 2, 0);
  lv_obj_align(hdr, LV_ALIGN_TOP_MID, 18, 28);

  // 4 Mode Tabs (y = 66..102): SW, TIMER, ALARM, STEPS
  const char *tnames[4] = { "SW", "TIMER", "ALARM", "STEPS" };
  const int tw = 86;
  const int tgap = 6;
  const int tx0 = (GAD_W - (4 * tw + 3 * tgap)) / 2;
  for (int i = 0; i < 4; i++) {
    s_tab_btns[i] = gad_create_tile_btn(s_scr, tx0 + i * (tw + tgap), 66, tw, 36,
                                        tnames[i], &lv_font_montserrat_12, COL_SLATE_HEX, COL_CHALK_HEX, COL_BORDER_HEX);
    lv_obj_set_style_radius(s_tab_btns[i], 12, 0);
    lv_obj_add_event_cb(s_tab_btns[i], tab_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
  }

  // ================= PANEL 0: STOPWATCH =================
  s_panels[0] = make_panel(s_scr);

  lv_obj_t *sw_well = lv_obj_create(s_panels[0]);
  lv_obj_set_pos(sw_well, 0, 8);
  lv_obj_set_size(sw_well, 370, 108);
  lv_obj_set_style_radius(sw_well, 14, 0);
  lv_obj_set_style_bg_color(sw_well, LV_COL_WELL, 0);
  lv_obj_set_style_border_color(sw_well, LV_COL_BORDER, 0);
  lv_obj_set_style_border_width(sw_well, 1, 0);
  lv_obj_clear_flag(sw_well, LV_OBJ_FLAG_SCROLLABLE);

  s_sw_lbl = lv_label_create(sw_well);
  lv_label_set_text(s_sw_lbl, "00:00.0");
  lv_obj_set_style_text_font(s_sw_lbl, &lv_font_montserrat_48, 0);
  lv_obj_set_style_text_color(s_sw_lbl, LV_COL_CHALK, 0);
  lv_obj_center(s_sw_lbl);

  s_sw_laps_lbl = lv_label_create(s_panels[0]);
  lv_label_set_text(s_sw_laps_lbl, "NO LAPS RECORDED");
  lv_obj_set_width(s_sw_laps_lbl, 350);
  lv_obj_set_style_text_align(s_sw_laps_lbl, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_font(s_sw_laps_lbl, &lv_font_montserrat_16, 0);
  lv_obj_set_style_text_color(s_sw_laps_lbl, LV_COL_SAND, 0);
  lv_obj_align(s_sw_laps_lbl, LV_ALIGN_TOP_MID, 0, 134);

  lv_obj_t *b_sw_go = gad_create_tile_btn(s_panels[0], 0, 240, 178, 66, "START",
                                          &lv_font_montserrat_18, COL_ORANGE_HEX, COL_VOID_HEX, COL_ORANGE_HEX);
  lv_obj_set_style_radius(b_sw_go, 14, 0);
  s_sw_btn_lbl = lv_obj_get_child(b_sw_go, 0);
  lv_obj_add_event_cb(b_sw_go, sw_start_pause_cb, LV_EVENT_CLICKED, NULL);

  lv_obj_t *b_sw_lap = gad_create_tile_btn(s_panels[0], 190, 240, 84, 66, "LAP",
                                           &lv_font_montserrat_14, COL_SLATE_HEX, COL_SAND_HEX, COL_BORDER_HEX);
  lv_obj_set_style_radius(b_sw_lap, 14, 0);
  lv_obj_add_event_cb(b_sw_lap, sw_lap_cb, LV_EVENT_CLICKED, NULL);

  lv_obj_t *b_sw_rst = gad_create_tile_btn(s_panels[0], 284, 240, 86, 66, "RST",
                                           &lv_font_montserrat_14, COL_SLATE_HEX, COL_TERRA_HEX, COL_BORDER_HEX);
  lv_obj_set_style_radius(b_sw_rst, 14, 0);
  lv_obj_add_event_cb(b_sw_rst, sw_reset_cb, LV_EVENT_CLICKED, NULL);

  // ================= PANEL 1: TIMER =================
  s_panels[1] = make_panel(s_scr);

  lv_obj_t *tm_well = lv_obj_create(s_panels[1]);
  lv_obj_set_pos(tm_well, 0, 8);
  lv_obj_set_size(tm_well, 370, 114);
  lv_obj_set_style_radius(tm_well, 14, 0);
  lv_obj_set_style_bg_color(tm_well, LV_COL_WELL, 0);
  lv_obj_set_style_border_color(tm_well, LV_COL_BORDER, 0);
  lv_obj_set_style_border_width(tm_well, 1, 0);
  lv_obj_clear_flag(tm_well, LV_OBJ_FLAG_SCROLLABLE);

  s_tm_lbl = lv_label_create(tm_well);
  lv_label_set_text(s_tm_lbl, "01:00");
  lv_obj_set_style_text_font(s_tm_lbl, &lv_font_montserrat_48, 0);
  lv_obj_set_style_text_color(s_tm_lbl, LV_COL_ORANGE, 0);
  lv_obj_align(s_tm_lbl, LV_ALIGN_CENTER, 0, -10);

  s_tm_status_lbl = lv_label_create(tm_well);
  lv_label_set_text(s_tm_status_lbl, "SET DURATION");
  lv_obj_set_style_text_font(s_tm_status_lbl, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(s_tm_status_lbl, LV_COL_MUTED, 0);
  lv_obj_align(s_tm_status_lbl, LV_ALIGN_BOTTOM_MID, 0, -8);

  // Quick preset adjust buttons
  const char *plbl[4] = { "-1m", "+30s", "+1m", "+5m" };
  const int pval[4] = { -60, 30, 60, 300 };
  for (int i = 0; i < 4; i++) {
    lv_obj_t *pb = gad_create_tile_btn(s_panels[1], i * 94, 142, 86, 54, plbl[i],
                                       &lv_font_montserrat_16, COL_SLATE_HEX, COL_CHALK_HEX, COL_BORDER_HEX);
    lv_obj_set_style_radius(pb, 12, 0);
    lv_obj_add_event_cb(pb, tm_adjust_cb, LV_EVENT_CLICKED, (void *)(intptr_t)pval[i]);
  }

  lv_obj_t *b_tm_go = gad_create_tile_btn(s_panels[1], 0, 224, 240, 68, "START",
                                          &lv_font_montserrat_18, COL_ORANGE_HEX, COL_VOID_HEX, COL_ORANGE_HEX);
  lv_obj_set_style_radius(b_tm_go, 14, 0);
  s_tm_btn_lbl = lv_obj_get_child(b_tm_go, 0);
  lv_obj_add_event_cb(b_tm_go, tm_start_cb, LV_EVENT_CLICKED, NULL);

  lv_obj_t *b_tm_rst = gad_create_tile_btn(s_panels[1], 252, 224, 118, 68, "RESET",
                                           &lv_font_montserrat_14, COL_SLATE_HEX, COL_TERRA_HEX, COL_BORDER_HEX);
  lv_obj_set_style_radius(b_tm_rst, 14, 0);
  lv_obj_add_event_cb(b_tm_rst, tm_reset_cb, LV_EVENT_CLICKED, NULL);

  // ================= PANEL 2: ALARM =================
  s_panels[2] = make_panel(s_scr);

  lv_obj_t *al_well = lv_obj_create(s_panels[2]);
  lv_obj_set_pos(al_well, 0, 8);
  lv_obj_set_size(al_well, 370, 114);
  lv_obj_set_style_radius(al_well, 14, 0);
  lv_obj_set_style_bg_color(al_well, LV_COL_WELL, 0);
  lv_obj_set_style_border_color(al_well, LV_COL_BORDER, 0);
  lv_obj_set_style_border_width(al_well, 1, 0);
  lv_obj_clear_flag(al_well, LV_OBJ_FLAG_SCROLLABLE);

  s_al_lbl = lv_label_create(al_well);
  lv_label_set_text(s_al_lbl, "07:30");
  lv_obj_set_style_text_font(s_al_lbl, &lv_font_montserrat_48, 0);
  lv_obj_set_style_text_color(s_al_lbl, LV_COL_SAND, 0);
  lv_obj_align(s_al_lbl, LV_ALIGN_CENTER, 0, -10);

  s_al_status_lbl = lv_label_create(al_well);
  lv_label_set_text(s_al_status_lbl, "ALARM OFF");
  lv_obj_set_style_text_font(s_al_status_lbl, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(s_al_status_lbl, LV_COL_MUTED, 0);
  lv_obj_align(s_al_status_lbl, LV_ALIGN_BOTTOM_MID, 0, -8);

  const char *albl[4] = { "HR -", "HR +", "MIN -", "MIN +" };
  const int acode[4] = { -1, 1, -2, 2 };
  for (int i = 0; i < 4; i++) {
    lv_obj_t *ab = gad_create_tile_btn(s_panels[2], i * 94, 142, 86, 54, albl[i],
                                       &lv_font_montserrat_14, COL_SLATE_HEX, COL_CHALK_HEX, COL_BORDER_HEX);
    lv_obj_set_style_radius(ab, 12, 0);
    lv_obj_add_event_cb(ab, al_adj_cb, LV_EVENT_CLICKED, (void *)(intptr_t)acode[i]);
  }

  s_al_btn = gad_create_tile_btn(s_panels[2], 24, 224, 322, 68, "ALARM: OFF",
                                 &lv_font_montserrat_18, COL_SLATE_HEX, COL_CHALK_HEX, COL_SAND_HEX);
  lv_obj_set_style_radius(s_al_btn, 14, 0);
  s_al_btn_lbl = lv_obj_get_child(s_al_btn, 0);
  lv_obj_add_event_cb(s_al_btn, al_toggle_cb, LV_EVENT_CLICKED, NULL);

  // ================= PANEL 3: ALWAYS-ON PEDOMETER & ESSENTIALS =================
  s_panels[3] = make_panel(s_scr);

  lv_obj_t *st_well = lv_obj_create(s_panels[3]);
  lv_obj_set_pos(st_well, 0, 8);
  lv_obj_set_size(st_well, 370, 128);
  lv_obj_set_style_radius(st_well, 14, 0);
  lv_obj_set_style_bg_color(st_well, LV_COL_WELL, 0);
  lv_obj_set_style_border_color(st_well, LV_COL_BORDER, 0);
  lv_obj_set_style_border_width(st_well, 1, 0);
  lv_obj_clear_flag(st_well, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *st_hdr = lv_label_create(st_well);
  lv_label_set_text(st_hdr, "ALWAYS-ON PEDOMETER  ·  GOAL 8,000");
  lv_obj_set_style_text_font(st_hdr, &lv_font_montserrat_10, 0);
  lv_obj_set_style_text_color(st_hdr, LV_COL_SAND, 0);
  lv_obj_align(st_hdr, LV_ALIGN_TOP_MID, 0, 6);

  s_steps_lbl = lv_label_create(st_well);
  lv_label_set_text(s_steps_lbl, "0");
  lv_obj_set_style_text_font(s_steps_lbl, &lv_font_montserrat_48, 0);
  lv_obj_set_style_text_color(s_steps_lbl, LV_COL_CHALK, 0);
  lv_obj_align(s_steps_lbl, LV_ALIGN_CENTER, 0, -4);

  s_steps_bar = lv_bar_create(st_well);
  lv_obj_set_size(s_steps_bar, 324, 8);
  lv_obj_align(s_steps_bar, LV_ALIGN_BOTTOM_MID, 0, -10);
  lv_bar_set_range(s_steps_bar, 0, 100);
  lv_obj_set_style_radius(s_steps_bar, 4, LV_PART_MAIN);
  lv_obj_set_style_radius(s_steps_bar, 4, LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(s_steps_bar, LV_COL_SLATE, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_steps_bar, LV_COL_ORANGE, LV_PART_INDICATOR);

  s_steps_meta_lbl = lv_label_create(s_panels[3]);
  lv_label_set_text(s_steps_meta_lbl, "0.00 KM  ·  0 KCAL  ·  IDLE 0M");
  lv_obj_set_style_text_font(s_steps_meta_lbl, &lv_font_montserrat_12, 0);
  lv_obj_set_style_text_color(s_steps_meta_lbl, LV_COL_SAND, 0);
  lv_obj_align(s_steps_meta_lbl, LV_ALIGN_TOP_MID, 0, 148);

  // Always-On Background Essentials Toggles (work even when display is asleep!)
  s_chime_btn = gad_create_tile_btn(s_panels[3], 0, 178, 178, 56, "CHIME: ON",
                                    &lv_font_montserrat_14, COL_SLATE_HEX, COL_CHALK_HEX, COL_OLIVE_HEX);
  lv_obj_set_style_radius(s_chime_btn, 12, 0);
  s_chime_lbl = lv_obj_get_child(s_chime_btn, 0);
  lv_obj_add_event_cb(s_chime_btn, chime_toggle_cb, LV_EVENT_CLICKED, NULL);

  s_move_btn = gad_create_tile_btn(s_panels[3], 192, 178, 178, 56, "MOVE: ON",
                                   &lv_font_montserrat_14, COL_SLATE_HEX, COL_CHALK_HEX, COL_SAND_HEX);
  lv_obj_set_style_radius(s_move_btn, 12, 0);
  s_move_lbl = lv_obj_get_child(s_move_btn, 0);
  lv_obj_add_event_cb(s_move_btn, move_toggle_cb, LV_EVENT_CLICKED, NULL);

  lv_obj_t *b_st_rst = gad_create_tile_btn(s_panels[3], 60, 248, 250, 52, "RESET TODAY'S STEPS",
                                           &lv_font_montserrat_12, COL_SLATE_HEX, COL_TERRA_HEX, COL_BORDER_HEX);
  lv_obj_set_style_radius(b_st_rst, 12, 0);
  lv_obj_add_event_cb(b_st_rst, steps_reset_cb, LV_EVENT_CLICKED, NULL);

  select_tab(TAB_SW);
  refresh_timer_ui();
  refresh_alarm_ui();
  refresh_steps_ui();
  return s_scr;
}

bool chrono_background_tick(const GadTime &t) {
  uint32_t now = millis();
  bool triggered = false;

  // Timer countdown
  if (s_tm_running) {
    uint32_t dt = now - s_tm_last_ms;
    s_tm_last_ms = now;
    if (dt >= s_tm_rem_ms) {
      s_tm_rem_ms = 0;
      s_tm_running = false;
      s_tm_ringing = true;
      triggered = true;
      select_tab(TAB_TIMER);
    } else {
      s_tm_rem_ms -= dt;
    }
  }

  // Alarm check against RTC
  if (s_al_enabled && !s_al_ringing) {
    if ((int)t.hour == s_al_hour && (int)t.minute == s_al_min && t.minute != s_al_last_fired_min) {
      s_al_last_fired_min = t.minute;
      s_al_ringing = true;
      triggered = true;
      select_tab(TAB_ALARM);
    }
  }

  // Audible chime pulse while ringing
  if ((s_tm_ringing || s_al_ringing) && (now - s_last_chime_ms >= 900)) {
    s_last_chime_ms = now;
    audio_play_ui_chime(s_al_ringing ? 1046 : 880, 140);
  }

  return triggered;
}

bool chrono_has_active_timer_or_alarm() {
  return s_tm_running || s_al_enabled || s_tm_ringing || s_al_ringing;
}

void ui_chrono_update() {
  uint32_t now = millis();
  if (now - s_last_ui_ms < 80) return;
  s_last_ui_ms = now;

  if (s_cur_tab == TAB_SW && s_sw_running) {
    uint32_t ms = sw_total_ms();
    char buf[16];
    snprintf(buf, sizeof(buf), "%02lu:%02lu.%lu",
             (unsigned long)((ms / 60000) % 100),
             (unsigned long)((ms / 1000) % 60),
             (unsigned long)((ms / 100) % 10));
    lv_label_set_text(s_sw_lbl, buf);
  } else if (s_cur_tab == TAB_TIMER) {
    refresh_timer_ui();
  } else if (s_cur_tab == TAB_ALARM) {
    refresh_alarm_ui();
  } else if (s_cur_tab == TAB_STEPS) {
    refresh_steps_ui();
  }
}
