/**
 * QQS-Pro v3.2 UI — Z offset, end-of-print babystep prompt, sensor page + endstop repeatability,
 * manual delta calibration wizard. The motion side is in qqs_tools.cpp (M2003 / M2005 / M2006).
 *
 * Every Chinese string here is collected by qqs_tools/gen_assets.py (re-run it after text changes).
 * Lines that draw with F_L must keep that token on the same line as the literal.
 */
#include "../../../inc/MarlinConfig.h"

#if ENABLED(QQS_UI)

#include "qqs_ui_priv.h"
#include "qqs_tools.h"
#include "qqs_settings.h"
#include "../tft.h"
#include "../touch.h"
#include "../../../module/temperature.h"
#include "../../../module/planner.h"
#include "../../../module/motion.h"
#include "../../../module/delta.h"
#include "../../../module/stepper.h"
#include "../../../module/settings.h"
#include "../../../gcode/queue.h"
#if HAS_FILAMENT_SENSOR
  #include "../../../feature/runout.h"
#endif
#if HAS_SOUND
  #include "../../../libs/buzzer.h"
#endif

extern bool qqs_m303_done;   // module/temperature.cpp

#include "../../../MarlinCore.h"

uint8_t qqs_save_seq; bool qqs_save_ok;   // set by M500 (v3.2.31)

// Extruder page test (v3.2.31): one E-only segment at the carriages' current place, buffered directly so that the
// flow percentage, volumetric mode and the G-code E mode do not touch it; cold extrusion only while it is buffered.
bool qqs_e_dry_move(const float mm, const feedRate_t fr) {
  abce_pos_t t = planner.get_axis_positions_mm();
  t.e += mm;
  const float ef = planner.e_factor[active_extruder];
  planner.e_factor[active_extruder] = 1.0f;
  #if ENABLED(PREVENT_COLD_EXTRUSION)
    const bool cold = thermalManager.allow_cold_extrude;
    thermalManager.allow_cold_extrude = true;
  #endif
  const bool ok = planner.buffer_segment(t, fr, active_extruder);
  TERN_(PREVENT_COLD_EXTRUSION, thermalManager.allow_cold_extrude = cold);
  planner.e_factor[active_extruder] = ef;
  return ok;
}

namespace qqs {

  static bool queue_idle() { return !queue.has_commands_queued() && !planner.has_blocks_queued(); }
  static bool inject_free() { return !queue.injected_commands_P && !queue.injected_commands[0]; }

  // "0.013" / "-0.025"
  static char *f3(char *o, const float v) {
    long h = lroundf(v * 1000.0f);
    const bool neg = h < 0;
    if (neg) h = -h;
    sprintf_P(o, neg ? PSTR("-%ld.%03ld") : PSTR("%ld.%03ld"), h / 1000, h % 1000);
    return o;
  }
  // "+0.06" / "-0.06"
  static char *s2(char *o, const float v) {
    char t[16]; f2(t, ABS(v));
    sprintf_P(o, PSTR("%c%s"), v < 0 ? '-' : '+', t);
    return o;
  }

  // =========================================================================
  // Z offset (first-layer offset)
  // =========================================================================

  static float zo_pending = 0;    // taps not yet sent as M2003

  static void zo_flush(const bool save = false) {
    if (!inject_free()) return;
    char cmd[40], a[16];
    if (ABS(zo_pending) > 0.0001f) {
      sprintf_P(cmd, save ? PSTR("M2003 D%s S") : PSTR("M2003 D%s"), f2(a, zo_pending));
      queue.inject(cmd);
      zo_pending = 0;
    }
    else if (save) queue.inject(F("M500"));
  }
  static void zo_add(const float d) { zo_pending += d; zo_flush(); redraw(); }
  static void zo_m10() { zo_add(-0.10f); }
  static void zo_m05() { zo_add(-0.05f); }
  static void zo_m01() { zo_add(-0.01f); }
  static void zo_p01() { zo_add(+0.01f); }
  static void zo_p05() { zo_add(+0.05f); }
  static void zo_p10() { zo_add(+0.10f); }
  static void zo_center() {
    if (run(all_axes_homed() && all_axes_trusted() ? "G90\nG1 Z5 F3000\nG1 X0 Y0 F4800\nG1 Z0 F300" : "G28\nG90\nG1 Z5 F3000\nG1 X0 Y0 F4800\nG1 Z0 F300"))
      ui.set_status(TR("到中心 Z0：紙放噴嘴下試拉", "Center Z0: paper under nozzle"));
    redraw();
  }
  static void zo_lift() { if (run("G90\nG1 Z10 F600")) ui.set_status(TR("抬到 Z10", "Lift to Z10")); redraw(); }
  static void zo_save() {
    if (!inject_free()) { ui.set_status(TR("忙碌中，請稍候", "Busy, please wait")); redraw(); return; }
    zo_flush(true);
    wz_event(S_FIRST, true);
    ui.set_status(TR("第一層偏移已存檔", "First-layer offset saved"));
    redraw();
  }

  static void zoff_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    zo_flush();
    if (!live(next_ms, 500)) return;

    touch.clear();
    header(TR("Z 偏移", "Z Offset"), go_calib);
    canvas(0, HEADER_H, TFT_WIDTH, 92, C_BG);
    char v[24], a[16];
    const float shown = qqs_settings.layer_offset + zo_pending;
    text_c(0, 0, TFT_WIDTH, F_XL, shown == 0 ? C_TEXT : C_ACCENT, C_BG, s2(v, shown));
    text_c(0, 48, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("第一層偏移（mm）　正值＝噴頭抬高、第一層變厚", "First-layer offset (mm)  + = nozzle up, thicker"));
    sprintf_P(v, TR("高度 H %s", "Height H %s"), f2(a, delta_height - zo_pending));
    text_c(0, 68, TFT_WIDTH, F_S, C_DIM, C_BG, v);

    static const char * const lab[6] = { "−0.1", "−0.05", "−0.01", "+0.01", "+0.05", "+0.1" };
    static const screenFunc_t cb[6] = { zo_m10, zo_m05, zo_m01, zo_p01, zo_p05, zo_p10 };
    for (uint8_t i = 0; i < 6; i++) { Btn b; b.label = lab[i]; button(4 + i * 53, 128, 49, 48, b, cb[i]); }

    { Btn b; b.icon = &qqs_i18_focus_centered; b.label = TR("到中心 Z0", "Center Z0"); b.enabled = !job_active(); button(4, 182, 120, 54, b, zo_center); }
    { Btn b; b.icon = &qqs_i18_arrow_bar_up;   b.label = TR("抬起", "Lift");      b.enabled = !job_active(); button(128, 182, 84, 54, b, zo_lift); }
    { Btn b; b.icon = &qqs_i18_device_floppy;  b.label = TR("存檔", "Save"); b.fg = C_OK; b.border = C_OK; button(216, 182, 100, 54, b, zo_save); }
  }

  static bool zoff_open() { return ui.currentScreen == zoff_screen; }
  void go_zoff() {
    if (job_active()) { ui.set_status(TR("列印中請用列印畫面的 Z 微調", "Printing: use Z adjust instead")); redraw(); return; }
    zo_pending = 0;
    ui.goto_screen(zoff_screen);
  }

  // =========================================================================
  // End of a print with Z babystepping: keep it?
  // =========================================================================

  static float bsp_total = 0;

  static void bsp_no()  { ui.return_to_status(); }
  static void bsp_yes() {
    char cmd[40], a[16];
    sprintf_P(cmd, PSTR("M2003 D%s S N"), f2(a, bsp_total));
    if (!run(cmd)) return;
    char v[40];
    sprintf_P(v, TR("已存：第一層偏移 %s", "Saved: first-layer offset %s"), s2(a, qqs_settings.layer_offset + bsp_total));
    ui.set_status(v);
    ui.return_to_status();
  }

  static void bs_prompt_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 60000)) return;
    touch.clear();
    tft.fill(0, 0, TFT_WIDTH, TFT_HEIGHT, C_BG);   // entered from the status screen without a clear
    header(TR("Z 微調", "Z adjust"), bsp_no);
    canvas(0, HEADER_H, TFT_WIDTH, 116, C_BG);
    char v[48], a[16], b[16];
    sprintf_P(v, TR("這次 Z 微調 %s", "Z adjust this print %s"), s2(a, bsp_total));   // drawn with F_L
    text_c(0, 10, TFT_WIDTH, F_L, C_TEXT, C_BG, v);
    text_c(0, 48, TFT_WIDTH, F_M, C_TEXT, C_BG, TR("要存成之後的預設嗎？", "Keep it as default?"));
    sprintf_P(v, TR("第一層偏移 %s → %s", "First-layer offset %s → %s"), s2(a, qqs_settings.layer_offset), s2(b, qqs_settings.layer_offset + bsp_total));
    text_c(0, 76, TFT_WIDTH, F_S, C_MUTED, C_BG, v);
    if (QQS_DEV) text_c(0, 94, TFT_WIDTH, F_S, C_DIM, C_BG, TR("不存的話，下次列印還是原本的高度。", "If not, the next print uses the old height."));
    Btn n; n.icon = &qqs_i28_x; n.label = TR("不用", "No");
    button(4, 154, 154, 82, n, bsp_no);
    Btn y; y.icon = &qqs_i28_device_floppy; y.label = TR("存", "Save"); y.fg = C_OK; y.border = C_OK;
    button(162, 154, 154, 82, y, bsp_yes);
  }

  void open_bs_prompt(const float total) {
    bsp_total = total;
    ui.goto_screen(bs_prompt_screen);
  }

  // =========================================================================
  // Sensor page (second tab of machine info)
  // =========================================================================

  static void sensor_screen();
  static void rep_screen();

  static uint16_t sn_count[4];
  static bool sn_state[4];

  static bool sn_read(const uint8_t i) {
    switch (i) {
      case 0: return READ(X_MAX_PIN) != X_MAX_ENDSTOP_INVERTING;
      case 1: return READ(Y_MAX_PIN) != Y_MAX_ENDSTOP_INVERTING;
      case 2: return READ(Z_MAX_PIN) != Z_MAX_ENDSTOP_INVERTING;
      default: return READ(Z_MIN_PIN) != Z_MIN_ENDSTOP_INVERTING;
    }
  }

  // Called every idle: count every untriggered -> triggered edge (bounces included, that's the point).
  void sensor_poll() {
    if (ui.currentScreen != sensor_screen) return;
    bool changed = false;
    for (uint8_t i = 0; i < 4; i++) {
      const bool s = sn_read(i);
      if (s != sn_state[i]) {
        sn_state[i] = s;
        changed = true;
        if (s) {
          sn_count[i]++;
          #if HAS_SOUND
            static millis_t beep_ms = 0;
            if (ELAPSED(millis(), beep_ms)) { BUZZ(80, 2400); beep_ms = millis() + 150; }   // v3.3.3: 25 ms was not heard
          #endif
        }
      }
    }
    if (changed) redraw();
  }

  static void sn_clear() { for (uint8_t i = 0; i < 4; i++) sn_count[i] = 0; redraw(); }
  static void sn_probe_toggle() { qqs_settings.probe_installed ^= 1; if (QQS_DEV) ui.set_status(TR("要保留請到設定頁按存檔", "Save in Settings to keep it")); redraw(); }
  static void sn_rep() { rep.done = false; ui.goto_screen(rep_screen); }

  static void sensor_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 1000)) return;

    touch.clear();
    header(TR("感測器", "Sensors"), go_checks);   // v3.2.46: under Checks (no Info tabs any more)
    canvas(0, HEADER_H, TFT_WIDTH, 122, C_BG);     // the tabs' band and the gap under the tiles

    const char * const name[4] = { TR("X 塔", "X tower"), TR("Y 塔", "Y tower"), TR("Z 塔", "Z tower"), TR("探頭", "Probe") };
    for (uint8_t i = 0; i < 4; i++) {
      const int16_t x = 4 + i * 79, y = HEADER_H + 20, w = 75, h = 84;
      const bool probe = i == 3, absent = probe && !qqs_settings.probe_installed, on = sn_state[i];
      const uint16_t bg = on && !absent ? QRGB(0x1C, 0x3A, 0x2E) : C_TILE;
      canvas(x, y, w, h, bg);
      if (absent) {   // dashed frame
        for (int16_t k = 0; k < w; k += 6) { fill(k, 0, 3, 1, C_DIM); fill(k, h - 1, 3, 1, C_DIM); }
        for (int16_t k = 0; k < h; k += 6) { fill(0, k, 1, 3, C_DIM); fill(w - 1, k, 1, 3, C_DIM); }
      }
      else frame(0, 0, w, h, on ? C_OK : C_BORDER);
      text_c(0, 4, w, F_M, absent ? C_MUTED : C_TEXT, bg, name[i]);
      if (absent) {
        text_c(0, 30, w, F_S, C_DIM, bg, TR("未安裝", "Not installed"));
        text_c(0, 48, w, F_S, C_DIM, bg, on ? TR("（觸發）", "(triggered)") : TR("（未觸發）", "(open)"));
        text_c(0, 64, w, F_S, C_DIM, bg, TR("點一下切換", "Tap to toggle"));
      }
      else {
        text_c(0, 30, w, F_M, on ? C_OK : C_MUTED, bg, on ? TR("觸發", "Triggered") : TR("未觸發", "Open"));
        char c[16]; sprintf_P(c, TR("次數 %u", "Count %u"), sn_count[i]);
        text_c(0, 60, w, F_S, C_MUTED, bg, c);
      }
      if (probe) touch.add_control(BUTTON, x, y, w, h, (intptr_t)sn_probe_toggle);
    }

    canvas(0, HEADER_H + 122, TFT_WIDTH, 22, C_BG);
    if (QQS_DEV) text_c(0, 2, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("馬達已放鬆，可手推滑車。推一次跳很多次＝彈跳。", "Motors off; push by hand. Multi-count = bounce."));

    Btn c; c.icon = &qqs_i18_restore; c.label = TR("次數歸零", "Reset counts");
    button(4, 180, 154, 56, c, sn_clear);
    Btn t; t.icon = &qqs_i18_chart_line; t.label = TR("一致性測試", "Consistency"); t.fg = C_ACCENT; t.border = C_ACCENT;
    button(162, 180, 154, 56, t, sn_rep);
  }

  void go_sensors() {
    if (job_active()) { ui.set_status(TR("列印中不能開感測器頁", "Not while printing")); redraw(); return; }
    if (!run("M84")) return;           // steppers off so the carriages can be pushed by hand
    set_all_unhomed();                 // and they must be homed again before moving
    for (uint8_t i = 0; i < 4; i++) { sn_count[i] = 0; sn_state[i] = sn_read(i); }
    ui.goto_screen(sensor_screen);
  }


  // Wi-Fi tab, network setup and diagnostics: qqs_ui_wifi.cpp

  // ---- Endstop repeatability ----

  static void rep_n5()   { qqs_settings.test_count = 5;  redraw(); }
  static void rep_n10()  { qqs_settings.test_count = 10; redraw(); }
  static bool rep_told = false;               // v3.3.0: the result went to the tuning wizard
  static void rep_start(){ if (run("M2005")) { rep.running = true; rep.done = false; rep.tower = 0; rep.sample = 0; rep_told = false; } redraw(); }
  static void rep_stop() { rep.abort = true; redraw(); }
  static void rep_back() { if (rep.running) return; go_checks(); }

  static void rep_screen();
  void go_endstop_rep() {
    if (job_active()) { ui.set_status(TR("列印中不能測試", "Not while printing")); redraw(); return; }
    rep.done = false; ui.goto_screen(rep_screen);
  }

  static void rep_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 500)) return;

    touch.clear();
    header(TR("限位一致性測試", "Endstop Consistency"), rep_back);
    canvas(0, HEADER_H, TFT_WIDTH, 144, C_BG);
    char v[64], a[16];

    if (!rep.running && !rep.done) {
      if (QQS_DEV) text(10, 6,  F_S, C_TEXT, C_BG, TR("先歸零。每個塔：滑車往下 5 mm，再以 4.5 mm/s", "Homes first. Each tower: down 5 mm, then 4.5 mm/s"));
      if (QQS_DEV) text(10, 24, F_S, C_TEXT, C_BG, TR("（歸零最後一段的速度）往上碰開關，重複幾次。", "(last homing speed) up to the switch, repeated."));
      text(10, 50, F_S, C_MUTED, C_BG, TR("≤ 0.02 綠　0.02–0.04 黃　> 0.04 紅", "≤ 0.02 green  0.02–0.04 yellow  > 0.04 red"));
      text(10, 68, F_S, C_MUTED, C_BG, TR("同方向一直偏＝固定鬆動；忽高忽低＝開關或彈跳。", "Drifts one way = loose; jumps = switch or bounce."));
      text(10, 98, F_M, C_TEXT, C_BG, TR("每塔次數", "Tests per tower"));
      Btn b5;  b5.label = TR("5 次", "5x");   if (qqs_settings.test_count != 10) { b5.fg = C_ACCENT; b5.border = C_ACCENT; }
      button(110, HEADER_H + 90, 90, 40, b5, rep_n5);
      Btn b10; b10.label = TR("10 次", "10x"); if (qqs_settings.test_count == 10) { b10.fg = C_ACCENT; b10.border = C_ACCENT; }
      button(206, HEADER_H + 90, 90, 40, b10, rep_n10);
      Btn s; s.icon = &qqs_i28_player_play; s.label = TR("開始", "Start"); s.fg = C_ACCENT; s.border = C_ACCENT;
      button(4, 180, 312, 56, s, rep_start);
      return;
    }

    if (rep.done && !rep_told) {               // v3.3.0: red on any tower stops the wizard
      rep_told = true;
      bool ok = true;
      for (uint8_t t = 0; t < 3; t++) if (rep_range(t) > 0.04f) ok = false;
      wz_event(S_REP, ok);
    }
    // Results (partial while running)
    const char * const tn[3] = { TR("X 塔", "X tower"), TR("Y 塔", "Y tower"), TR("Z 塔", "Z tower") };
    for (uint8_t t = 0; t < 3; t++) {
      const int16_t y = 6 + t * 44;
      text(10, y, F_M, C_TEXT, C_BG, tn[t]);
      const bool have = rep.done || (rep.running && (t < rep.tower));
      if (!have) {
        if (rep.running && t == rep.tower) {
          sprintf_P(v, TR("測試中… 第 %u/%u 次", "Testing… %u/%u"), _MAX(rep.sample, uint8_t(1)), rep.n);
          text(70, y + 2, F_S, C_WARN, C_BG, v);
        }
        else text(70, y + 2, F_S, C_DIM, C_BG, TR("等待中", "Waiting"));
        continue;
      }
      const float r = rep_range(t), d = rep_drift(t);
      const uint16_t col = r <= 0.02f ? C_OK : (r <= 0.04f ? C_WARN : C_STOP);
      sprintf_P(v, TR("範圍 %s mm", "Range %s mm"), f3(a, r));
      text(70, y, F_M, col, C_BG, v);
      const char *diag = r <= 0.02f ? TR("穩定", "Stable") : (ABS(d) > 0.6f * r ? TR("一直往同方向偏：檢查固定、皮帶", "Drifts one way: check mounts, belts") : TR("忽高忽低：請排查傳動與定位機構", "Jumps: check drive, endstop"));
      text(70, y + 22, F_S, r <= 0.02f ? C_MUTED : col, C_BG, diag);
    }

    if (rep.running) {
      Btn s; s.icon = &qqs_i28_player_stop; s.label = rep.abort ? TR("停止中…", "Stop…") : TR("停止", "Stop"); s.fg = C_STOP; s.border = C_STOP; s.enabled = !rep.abort;
      button(4, 180, 312, 56, s, rep_stop);
    }
    else {
      Btn again; again.icon = &qqs_i28_restore; again.label = TR("再測一次", "Test again"); button(4, 180, 154, 56, again, rep_start);
      Btn back;  back.icon = &qqs_i28_check;    back.label = TR("完成", "Done");    button(162, 180, 154, 56, back, rep_back);
    }
  }

  // =========================================================================
  // Manual delta calibration
  // =========================================================================

  // v3.2.27: 13 points (centre, 6 on r120 at the towers and between them, 6 on r60) or 19 (all 12 on r120).
  // Measured round the edge, then round the inside (cal_pts in qqs_tools.cpp).
  static const uint8_t cal_order13[13] = { 0, 1, 3, 5, 7, 9, 11, 15, 16, 17, 18, 13, 14 };
  static const uint8_t cal_order19[19] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 15, 16, 17, 18, 13, 14 };
  static const uint8_t *cal_order(const uint8_t n) { return n == 19 ? cal_order19 : cal_order13; }
  static bool mm = false;                       // v3.2.44: the wizard runs as the manual mesh (below)
  static bool mm_dg = false;                    // v3.4.0: drive check: every other grid point (25), no mesh made
  static float mm_x(const uint8_t k);
  static float mm_y(const uint8_t k);
  // "中心", "邊 3", "內 2" (edge points numbered 1-12 from the X tower, inner 1-6)
  static char *cal_name(char *o, const uint8_t i) {
    if (mm) {                                   // v3.2.44: manual mesh point by its position (i = order index)
      if (!i) strcpy(o, TR("中心", "Center"));
      else sprintf_P(o, PSTR("X%d Y%d"), int(lroundf(mm_x(i))), int(lroundf(mm_y(i))));
      return o;
    }
    if (!i) strcpy(o, TR("中心", "Center"));
    else if (i <= 12) sprintf_P(o, TR("邊 %u", "Edge %u"), i);       // drawn with F_S
    else sprintf_P(o, TR("內 %u", "Inner %u"), i - 12);               // drawn with F_S
    return o;
  }

  static uint8_t cal_n = 13, cal_idx = 0, cal_round = 0, cal_fail = 0;
  static float cal_z[CAL_MAX_PTS], cal_cur = 1.5f, cal_prev = NAN;
  static bool cal_unsent = false;   // v3.2.37: cal_cur changed by a tap, M2006 Z not sent yet (cal_flush)
  static bool cal_ok = false;
  static millis_t cal_hot_ms = 0, cal_confirm_ms = 0;
  static float cal_orig_H, cal_orig_adj[3], cal_orig_R, cal_orig_ang[3];   // to undo "apply and measure again"

  static uint8_t cal_pt() { return cal_order(cal_n)[cal_idx]; }

  // ---- v3.2.44 manual mesh: the same wizard, one paper point per reachable G29 grid point ----
  // George 2026-12-12: the probe mesh keeps the same shape whatever is changed on the probe, yet the first layer
  // scrapes / floats at fixed spots. The paper at the printing height is the reference: measure every grid point.
  static uint8_t mm_ord[GRID_MAX_POINTS_X * GRID_MAX_POINTS_Y], mm_n = 0;   // i * GRID_MAX_POINTS_Y + j, measuring order
  static constexpr float MM_LIM = DELTA_PRINTABLE_RADIUS - (PROBING_MARGIN);   // the G29 grid's span on this delta
  static float mm_x(const uint8_t k) { return -MM_LIM + (mm_ord[k] / GRID_MAX_POINTS_Y) * (2 * MM_LIM / (GRID_MAX_POINTS_X - 1)); }
  static float mm_y(const uint8_t k) { return -MM_LIM + (mm_ord[k] % GRID_MAX_POINTS_Y) * (2 * MM_LIM / (GRID_MAX_POINTS_Y - 1)); }
  static float &mm_cell(const uint8_t k) { return mm_z[mm_ord[k] / GRID_MAX_POINTS_Y][mm_ord[k] % GRID_MAX_POINTS_Y]; }
  // Centre first (the reference the rest is judged against), then row by row from the front, back and forth.
  static void mm_build_order() {
    constexpr uint8_t ci = GRID_MAX_POINTS_X / 2, cj = GRID_MAX_POINTS_Y / 2;
    mm_n = 0;
    mm_ord[mm_n++] = ci * GRID_MAX_POINTS_Y + cj;
    for (uint8_t j = 0; j < GRID_MAX_POINTS_Y; j++)
      for (uint8_t n = 0; n < GRID_MAX_POINTS_X; n++) {
        const uint8_t i = (j & 1) ? GRID_MAX_POINTS_X - 1 - n : n;
        if (i == ci && j == cj) continue;
        const float x = -MM_LIM + i * (2 * MM_LIM / (GRID_MAX_POINTS_X - 1)), y = -MM_LIM + j * (2 * MM_LIM / (GRID_MAX_POINTS_Y - 1));
        if (mm_dg && ((i + j) & 1)) continue;  // v3.4.0: drive check, a checkerboard (25 of the 49)
        if (HYPOT(x, y) <= MM_LIM + 0.5f) mm_ord[mm_n++] = i * GRID_MAX_POINTS_Y + j;   // same reach as the mesh page
      }
  }
  static uint8_t pt_count() { return mm ? mm_n : cal_n; }
  // Go to this point at z (manual mesh: a grid point by X / Y; calibration: point P)
  static void cal_goto_point(const uint8_t i, const float z);
  static void pt_goto(const float z) {
    if (!mm) { cal_goto_point(cal_pt(), z); return; }
    char cmd[64], a[16], b[16], c[16];
    sprintf_P(cmd, PSTR("M2006 X%s Y%s Z%s"), f2(a, mm_x(cal_idx)), f2(b, mm_y(cal_idx)), f2(c, z));
    if (run(cmd)) { cal_cur = z; cal_unsent = false; }
  }

  // v3.2.28: the new values hardly differ from the ones this round was measured with: more rounds won't change
  // anything, what is left is the bed's shape (saved as a mesh)
  static bool cal_settled() {
    if (!cal_ok) return false;
    bool ok = ABS(cal_res.H - delta_height) < 0.02f && ABS(cal_res.R - delta_radius) < 0.05f;
    LOOP_ABC(i) ok = ok && ABS(cal_res.adj[i] - delta_endstop_adj[i]) < 0.02f && ABS(cal_res.ang[i] - delta_tower_angle_trim[i]) < 0.03f;
    return ok;
  }

  static float cal_worst() {         // largest |z| among this round's points
    float w = 0;
    for (uint8_t k = 0; k < cal_n; k++) NOLESS(w, ABS(cal_z[cal_order(cal_n)[k]]));
    return w;
  }

  static void cal_prep_screen();
  static void cal_point_screen();
  static void cal_result_screen();

  static void cal_goto_point(const uint8_t i, const float z) {
    char cmd[40], a[16];
    sprintf_P(cmd, PSTR("M2006 P%u Z%s"), i, f2(a, z));
    if (run(cmd)) { cal_cur = z; cal_unsent = false; }
  }

  // Heater targets from before the wizard raised them to 140/70: put back when leaving (0 = off).
  static int16_t cal_noz0 = 0, cal_bed0 = 0;
  static char *cal_heat_back(char *o) { sprintf_P(o, PSTR("M104 S%d\nM140 S%d"), cal_noz0, cal_bed0); return o; }

  // Leave the wizard: restore the starting values (and the heaters).
  static void cal_leave() {
    char h[32], cmd[64];
    // manual mesh (v3.2.44): the geometry was never touched, and the mesh only changes at the very end
    sprintf_P(cmd, cal_active && !mm ? PSTR("M2006 A\nM2006 S0\n%s") : PSTR("M2006 S0\n%s"), cal_heat_back(h));
    if (!run(cmd)) return;
    // v3.4.7 (GPT R4 F17): only once it is really on its way (M2006 A reads these when it runs). Before, a refused Quit
    // left the start values with the new leftover, and in round 1 that looked "settled": Save turned green.
    cal_unsent = false;   // a Z tap not sent yet is dropped with the wizard
    cal_res.H = cal_orig_H; cal_res.R = cal_orig_R;
    LOOP_ABC(i) { cal_res.adj[i] = cal_orig_adj[i]; cal_res.ang[i] = cal_orig_ang[i]; }
    if (mm) { if (mm_dg) go_dg(); else go_mesh(); } else ui.return_to_status();
  }
  // Back from the prep page (nothing started): heaters back, to the settings page.
  static void cal_prep_back() {
    char h[32];
    if (!run(cal_heat_back(h))) return;
    if (mm) { if (mm_dg) go_dg(); else go_mesh(); } else go_calib();
  }

  // ---- Prep ----

  static void cal_mode13() { cal_n = 13; redraw(); }
  static void cal_mode19() { cal_n = 19; redraw(); }

  static bool cal_hot() {
    return thermalManager.degTargetHotend(0) >= 140 && thermalManager.degTargetBed() >= 70
        && thermalManager.wholeDegHotend(0) >= 138 && thermalManager.wholeDegBed() >= 69;
  }
  static uint16_t cal_soak_left() {   // seconds
    if (!cal_hot_ms) return qqs_settings.soak_minutes * 60;
    const millis_t need = millis_t(qqs_settings.soak_minutes) * 60000UL, el = millis() - cal_hot_ms;
    return el >= need ? 0 : (need - el + 999) / 1000;
  }

  static void cal_start() {
    if (job_active() || !cal_hot() || cal_soak_left()) return;
    cal_orig_H = delta_height + qqs_settings.layer_offset;   // in the calibration frame
    LOOP_ABC(i) { cal_orig_adj[i] = delta_endstop_adj[i]; cal_orig_ang[i] = delta_tower_angle_trim[i]; }
    cal_orig_R = delta_radius;
    cal_round = 1; cal_fail = 0; cal_idx = 0; cal_prev = NAN;
    char cmd[64], a[16], b[16];
    if (mm) sprintf_P(cmd, PSTR("M2006 S1\nM2006 X%s Y%s Z1.50"), f2(a, mm_x(0)), f2(b, mm_y(0)));
    else    sprintf_P(cmd, PSTR("M2006 S1\nM2006 P%u Z1.50"), cal_pt());
    if (!run(cmd)) return;
    cal_cur = 1.5f; cal_unsent = false;
    ui.set_status(TR("歸零後到第一點…", "Homing, to the first point…"));
    ui.goto_screen(cal_point_screen);
  }

  static int8_t cal_rdy = -1;                  // v3.3.2: -1 = just opened (no beep if it was ready already)
  static void cal_prep_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (cal_hot()) { if (!cal_hot_ms) cal_hot_ms = millis(); } else cal_hot_ms = 0;
    {                                           // v3.3.2: heated and settled while waiting here: call the person
      const bool r = cal_hot() && !cal_soak_left();
      if (cal_rdy == 0 && r) TERN_(HAS_SOUND, BUZZ(500, 2400));
      cal_rdy = r;
    }
    if (!live(next_ms, 1000)) return;

    touch.clear();
    header(mm ? (mm_dg ? TR("傳動診斷", "Drive Check") : TR("手動網格", "Manual Mesh")) : TR("手動校準", "Manual"), cal_prep_back);
    canvas(0, HEADER_H, TFT_WIDTH, 100, C_BG);
    text(10, 4,  F_S, C_TEXT, C_BG, TR("1. 清理噴嘴", "1. Clean the nozzle"));
    text(10, 22, F_S, C_TEXT, C_BG, TR("2. 將影印紙放置在熱床上", "2. Put a sheet of paper on the bed"));
    text(10, 40, F_S, C_TEXT, C_BG, mm ? TR("3. 機台預熱完成後，按開始", "3. When heated, tap Start") : TR("3. 機台預熱完成後，選擇校準方式", "3. When heated, pick a method"));
    char v[48];
    const bool hot = cal_hot();
    const uint16_t soak = cal_soak_left();
    if (!hot) sprintf_P(v, TR("加熱中　噴頭 %d°/140°　熱床 %d°/70°", "Heating  hotend %d°/140°  bed %d°/70°"), thermalManager.wholeDegHotend(0), thermalManager.wholeDegBed());
    else if (soak) sprintf_P(v, TR("到溫了，穩定等待 %u:%02u", "At temp, settling %u:%02u"), soak / 60, soak % 60);
    else strcpy(v, TR("到溫了", "Ready, tap a method"));
    text(10, 68, F_M, hot && !soak ? C_OK : C_WARN, C_BG, v);

    if (mm) {                                   // v3.2.44: no method to pick, every grid point
      sprintf_P(v, TR("%u 點，約 %u 分鐘", "%u points, about %u min"), mm_n, unsigned((mm_n * 35 + 59) / 60));   // drawn with F_M
      text_c(0, 146, TFT_WIDTH, F_M, C_TEXT, C_BG, v);
    }
    else {
    Btn m4; m4.label = TR("13 點", "13 points"); m4.sub = TR("建議", "Suggested"); if (cal_n == 13) { m4.fg = C_ACCENT; m4.border = C_ACCENT; }
    button(4, 136, 154, 44, m4, cal_mode13);
    Btn m7; m7.label = TR("19 點", "19 points"); m7.sub = TR("更準", "Finer, slower"); if (cal_n == 19) { m7.fg = C_ACCENT; m7.border = C_ACCENT; }
    button(162, 136, 154, 44, m7, cal_mode19);
    }
    Btn s; s.icon = &qqs_i18_player_play; s.label = TR("開始", "Start"); s.fg = C_ACCENT; s.border = C_ACCENT; s.enabled = hot && !soak && !job_active();
    button(4, 186, 312, 50, s, cal_start);
  }

  void go_cal() {
    if (job_active()) { ui.set_status(TR("列印中不能校準", "Not while printing")); redraw(); return; }
    mm = false;
    cal_noz0 = thermalManager.degTargetHotend(0);
    cal_bed0 = thermalManager.degTargetBed();
    if (cal_noz0 < 140) thermalManager.setTargetHotend(140, 0);
    if (cal_bed0 < 70) thermalManager.setTargetBed(70);
    cal_hot_ms = 0; cal_rdy = -1;
    ui.goto_screen(cal_prep_screen);
  }

  // v3.2.44: manual mesh, from the mesh page
  void go_mm() {
    if (job_active()) { ui.set_status(TR("列印中不能建立網格", "Not while printing")); redraw(); return; }
    mm = true;
    mm_dg = false;                              // v3.4.3: before the order is built (was after: a manual mesh right
                                                // after a drive check measured only the 25 checkerboard points)
    dg_mm_ok = false;                           // v3.4.0: mm_z is cleared below
    mm_build_order();
    GRID_LOOP(i, j) mm_z[i][j] = NAN;
    ui.goto_screen(cal_prep_screen);            // first: the mesh page blocks hotend heat (the probe sits over the nozzle)
    cal_noz0 = thermalManager.degTargetHotend(0);
    cal_bed0 = thermalManager.degTargetBed();
    if (cal_noz0 < 140) thermalManager.setTargetHotend(140, 0);
    if (cal_bed0 < 70) thermalManager.setTargetBed(70);
    cal_hot_ms = 0; cal_rdy = -1;
  }
  void go_mm_dg() { go_mm(); mm_dg = true; mm_build_order(); }   // v3.4.0: drive check paper points

  // ---- Point ----

  // v3.2.37: the number follows every tap; the move is sent when the UI's G-code slot is free (cal_flush, from the
  // point screen). Taps that come while the last move is still running used to be dropped without a word (the
  // settings pages have no status bar). M2006 Z is absolute, so taps in between merge into one move.
  static void cal_flush() {
    if (!cal_unsent || !inject_free()) return;
    char cmd[32], a[16];
    sprintf_P(cmd, PSTR("M2006 Z%s"), f2(a, cal_cur));
    queue.inject(cmd);
    cal_unsent = false;
  }
  static bool cal_settled_here() { return !cal_unsent && queue_idle(); }   // the nozzle is at cal_cur
  static void cal_adj(const float d) {
    cal_cur = constrain(cal_cur + d, -2.0f, 10.0f);
    cal_unsent = true;
    cal_flush();
    redraw();
  }
  static void cal_m50() { cal_adj(-0.5f); }
  static void cal_m10() { cal_adj(-0.1f); }
  static void cal_m02() { cal_adj(-0.02f); }
  static void cal_p02() { cal_adj(+0.02f); }
  static void cal_p10() { cal_adj(+0.1f); }
  static void cal_p50() { cal_adj(+0.5f); }

  static void cal_prev_pt() {
    if (!cal_idx || !cal_settled_here()) return;
    cal_idx--;
    cal_prev = NAN;
    pt_goto((mm ? mm_cell(cal_idx) : cal_z[cal_pt()]) + 0.5f);   // come back a little above the last value
    redraw();
  }
  static void cal_rehome() {
    if (!cal_settled_here()) return;
    char cmd[64], a[16], b[16], c[16];
    if (mm) sprintf_P(cmd, PSTR("M2006 R0 X%s Y%s Z%s"), f2(b, mm_x(cal_idx)), f2(c, mm_y(cal_idx)), f2(a, cal_cur));
    else    sprintf_P(cmd, PSTR("M2006 R%u Z%s"), cal_pt(), f2(a, cal_cur));
    if (run(cmd)) { cal_prev = cal_cur; ui.set_status(TR("重新歸零後回到同一點…", "Re-homing, back to this point…")); }
    redraw();
  }
  static void cal_point_done() {
    if (!cal_settled_here()) return;
    if (mm) mm_cell(cal_idx) = cal_cur; else cal_z[cal_pt()] = cal_cur;
    cal_prev = NAN;
    if (++cal_idx < pt_count()) {
      // manual mesh: neighbours are close, start 0.4 above this one instead of at 1.5 (49 points)
      pt_goto(mm ? cal_cur + 0.4f : 1.5f);
      redraw();
      return;
    }
    if (mm) {                                   // v3.2.44: all grid points: mesh, leave the frame, leveling on
      cal_idx = mm_n - 1;
      dg_mm_sig = geo_sig(); dg_mm_ok = true;   // v3.4.0: the paper set for the drive check
      char h[32], cmd[80];
      if (mm_dg) {                              // v3.4.0: drive check: no mesh, straight to the result
        sprintf_P(cmd, PSTR("M2006 Z5\nM2006 S0\n%s"), cal_heat_back(h));
        if (!run(cmd)) return;
        go_dg_result();
        return;
      }
      sprintf_P(cmd, PSTR("M2006 Z5\nM2006 W\nM2006 S0\nM420 S1\n%s"), cal_heat_back(h));
      if (!run(cmd)) return;
      mesh_note(TR("手動網格完成，確認後按「存檔」", "Mesh done, check, then Save"));   // v3.2.45: the mesh page has no status line
      go_mesh();
      return;
    }
    // All points measured
    cal_idx = cal_n - 1;
    float zz[CAL_MAX_PTS];
    const uint8_t *ord = cal_order(cal_n);
    for (uint8_t k = 0; k < cal_n; k++) zz[k] = cal_z[ord[k]];
    cal_ok = cal_solve(zz, ord, cal_n);
    if (cal_worst() > 0.03f) cal_fail++; else cal_fail = 0;
    run("M2006 Z5");
    cal_confirm_ms = 0;
    ui.goto_screen(cal_result_screen);
  }
  static void cal_point_back() {
    // Two taps within 3 s to give up (a phantom touch shouldn't throw the measurements away)
    if (cal_confirm_ms && PENDING(millis(), cal_confirm_ms + 3000)) { cal_confirm_ms = 0; cal_leave(); return; }
    cal_confirm_ms = millis();
    ui.set_status(TR("再按「返回」放棄校準", "Tap Back again to quit"));
    redraw();
  }

  static void cal_point_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    cal_flush();
    if (!live(next_ms, 400)) return;

    touch.clear();
    char t[40], v[48], a[16], b[16];
    char nm[12];
    sprintf_P(t, TR("第 %u/%u 點：%s", "Point %u/%u: %s"), cal_idx + 1, pt_count(), cal_name(nm, mm ? cal_idx : cal_pt()));
    header(t, cal_point_back);

    const bool busy = !cal_settled_here();
    canvas(0, HEADER_H, TFT_WIDTH, 88, C_BG);
    text_c(0, 0, TFT_WIDTH, F_XL, C_TEXT, C_BG, f2(a, cal_cur));
    if (busy) text_c(0, 48, TFT_WIDTH, F_S, C_WARN, C_BG, TR("移動中…", "Moving…"));
    else      text_c(0, 48, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("噴嘴高度 Z：調到拉紙有一點阻力", "Nozzle Z: paper drags a little"));
    if (!isnan(cal_prev) && qqs_settings.show_remeasure_diff) {
      sprintf_P(v, TR("重新歸零前 %s　這點兩次相差 %s", "Before re-home %s  diff %s"), f2(a, cal_prev), s2(b, cal_cur - cal_prev));
      text_c(0, 68, TFT_WIDTH, F_S, ABS(cal_cur - cal_prev) > 0.03f ? C_WARN : C_MUTED, C_BG, v);
    }
    else if (mm) text_c(0, 68, TFT_WIDTH, F_S, C_DIM, C_BG, mm_dg ? TR("傳動診斷", "Drive check") : TR("手動網格", "Manual mesh"));
    else {
      sprintf_P(v, TR("第 %u 輪", "Round %u"), cal_round);
      text_c(0, 68, TFT_WIDTH, F_S, C_DIM, C_BG, v);
    }

    static const char * const lab[6] = { "−0.5", "−0.1", "−0.02", "+0.02", "+0.1", "+0.5" };
    static const screenFunc_t cb[6] = { cal_m50, cal_m10, cal_m02, cal_p02, cal_p10, cal_p50 };
    for (uint8_t i = 0; i < 6; i++) { Btn b_; b_.label = lab[i]; button(4 + i * 53, 124, 49, 50, b_, cb[i]); }

    Btn p; p.label = TR("上一點", "Previous"); p.enabled = cal_idx > 0 && !busy; button(4, 180, 84, 56, p, cal_prev_pt);
    Btn r; r.label = TR("重新歸零", "Re-home"); r.sub = TR("再量一次", "Again"); r.enabled = !busy; button(92, 180, 108, 56, r, cal_rehome);
    Btn d; d.icon = &qqs_i18_check; d.label = TR("這點好了", "Point done"); d.fg = C_OK; d.border = C_OK; d.enabled = !busy; button(204, 180, 112, 56, d, cal_point_done);
  }

  // ---- Result ----

  static void cal_abandon() { cal_leave(); }
  static void cal_again() {
    if (!cal_ok) return;
    char cmd[48];
    sprintf_P(cmd, PSTR("M2006 A\nM2006 P%u Z1.50"), cal_order(cal_n)[0]);
    if (!run(cmd)) return;
    cal_idx = 0; cal_prev = NAN; cal_round++;
    cal_cur = 1.5f; cal_unsent = false;
    ui.set_status(TR("套用，再量一輪…", "Applying, homing, next round…"));
    ui.goto_screen(cal_point_screen);
  }
  static void cal_save() {
    if (!cal_ok) return;
    if (cal_worst() > 0.03f && !cal_settled()) {
      if (cal_fail < 5) return;
      // After 5 failed rounds: allowed, but only with a second tap within 3 s
      if (!cal_confirm_ms || ELAPSED(millis(), cal_confirm_ms + 3000)) { cal_confirm_ms = millis(); ui.set_status(TR("3 秒內再按一次強制存檔", "Tap again within 3 s to force save")); redraw(); return; }
    }
    char h[32], cmd[80];
    // M: mesh from the leftover. v3.2.38: with a mesh built, M420 S1 once more before M500 (2026-12-06 a fresh mesh
    // was found saved with leveling off; the step that left it off was not found).
    sprintf_P(cmd, cal_res.resid_max > 0.05f ? PSTR("M2006 A\nM2006 M\nM2006 S0\nM420 S1\nM500\n%s")
                                             : PSTR("M2006 A\nM2006 M\nM2006 S0\nM500\n%s"), cal_heat_back(h));
    if (!run(cmd)) return;
    wz_event(S_CAL, true);
    ui.set_status(cal_res.resid_max > 0.05f ? TR("已存檔，同時做好網格", "Saved, mesh built") : TR("校準值已套用並存檔", "Calibration applied and saved"));
    ui.return_to_status();
  }

  static void cal_result_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 1000)) return;

    touch.clear();
    header(TR("校準結果", "Result"), cal_point_back);   // two taps to give up
    canvas(0, HEADER_H, TFT_WIDTH, 146, C_BG);
    char v[64], a[16], b[16];

    const float worst = cal_worst();
    const bool pass = worst <= 0.03f;

    // Map of this round's points (top = back of the bed), coloured by how far off they were
    {
      constexpr int16_t cx = 58, cy = 72;
      constexpr float sc = 0.4f;                // px per mm: r120 -> 48 px
      frame(cx - 50, cy - 50, 101, 101, C_TILE);
      static const char * const tn[3] = { "X", "Y", "Z" };
      static const float tx[3] = { -0.866f, 0.866f, 0 }, ty[3] = { -0.5f, -0.5f, 1 };
      LOOP_ABC(t) text(cx + int16_t(tx[t] * 62) - 3, cy - int16_t(ty[t] * 62) - 8, F_S, C_DIM, C_BG, tn[t]);
      const uint8_t *ord = cal_order(cal_n);
      // green within 0.03; red-orange = the bed is high there (+), blue = low (-); bigger square above 0.06
      for (uint8_t k = 0; k < cal_n; k++) {
        const uint8_t i = ord[k];
        const float z = cal_z[i], e = ABS(z);
        const uint16_t c = e <= 0.03f ? C_OK : (z > 0 ? C_HOT : C_COLD);
        const int16_t d = e > 0.06f ? 9 : 7;
        fill(cx + int16_t(cal_pts[i][0] * sc) - d / 2, cy - int16_t(cal_pts[i][1] * sc) - d / 2, d, d, c);
      }
      fill(14, 128, 7, 7, C_HOT);  text(24, 123, F_S, C_MUTED, C_BG, TR("高", "High"));
      fill(54, 128, 7, 7, C_COLD); text(64, 123, F_S, C_MUTED, C_BG, TR("低", "Low"));
    }

    int16_t y = 2;
    constexpr int16_t X0 = 120;
    sprintf_P(v, TR("最大誤差 %s", "Max error %s"), f2(a, worst));
    text(X0, y, F_M, pass ? C_OK : C_WARN, C_BG, v);
    y += 24;

    if (!cal_ok) {
      text(X0, y, F_S, C_STOP, C_BG, TR("算不出合理的值：", "No sensible result:"));
      text(X0, y + 17, F_S, C_STOP, C_BG, TR("量測可能有誤，請放棄重來。", "Bad readings? Quit and redo."));
    }
    else {
      sprintf_P(v, PSTR("H %s → %s"), f2(a, delta_height), f2(b, cal_res.H));
      text(X0, y, F_S, C_TEXT, C_BG, v); y += 17;
      sprintf_P(v, PSTR("R %s → %s"), f2(a, delta_radius), f2(b, cal_res.R));
      text(X0, y, F_S, C_TEXT, C_BG, v); y += 17;
      char d[16];
      sprintf_P(v, TR("偏移 X%s Y%s Z%s", "Offset X%s Y%s Z%s"), f2(a, cal_res.adj[0]), f2(b, cal_res.adj[1]), f2(d, cal_res.adj[2]));
      text(X0, y, F_S, C_TEXT, C_BG, v); y += 17;
      sprintf_P(v, TR("角度 X%s Y%s Z%s", "Angle X%s Y%s Z%s"), s2(a, cal_res.ang[0]), s2(b, cal_res.ang[1]), s2(d, cal_res.ang[2]));
      text(X0, y, F_S, C_TEXT, C_BG, v); y += 17;
      sprintf_P(v, TR("剩餘誤差 %s", "Leftover %s"), f3(a, cal_res.resid_max));
      text(X0, y, F_S, cal_res.resid_max > 0.05f ? C_WARN : C_MUTED, C_BG, v);
      y += 17;
      if (!pass && cal_settled()) {
        // v3.2.45: the leftover is not always the bed (2026-12: a worn Y belt); say what happens, not why
        if (cal_res.resid_max > 0.1f) {          // two lines left on this page
          text(X0, y, F_S, C_OK, C_BG, TR("參數已穩定，誤差存成網格", "Settled; leftover -> mesh"));
          text(X0, y + 17, F_S, C_WARN, C_BG, TR("誤差偏大，請排查傳動機構", "Large: check drive parts"));
        }
        else if (cal_res.resid_max > 0.05f) {
          text(X0, y, F_S, C_OK, C_BG, TR("參數已穩定，剩下的誤差", "Settled; the leftover is"));
          text(X0, y + 17, F_S, C_OK, C_BG, TR("存檔時做成網格", "saved as a mesh"));
        }
        else text(X0, y, F_S, C_OK, C_BG, TR("參數已穩定，可以存檔", "Settled, ready to save"));
      }
      else if (cal_fail >= 5) text(X0, y, F_S, C_WARN, C_BG, TR("5 輪過不了：請排查傳動與定位機構", "5 rounds failed: check drive parts"));
    }

    const bool rdy = queue_idle();   // the nozzle is still going up from the last point: not yet
    Btn ab; ab.icon = &qqs_i18_x; ab.label = TR("放棄", "Quit"); ab.enabled = rdy; button(4, 180, 84, 56, ab, cal_abandon);
    Btn ag; ag.label = TR("套用", "Apply"); ag.sub = TR("再量一輪", "Next round"); ag.enabled = cal_ok && rdy; button(92, 180, 108, 56, ag, cal_again);
    Btn sv; sv.icon = &qqs_i18_device_floppy; sv.label = (!pass && !cal_settled() && cal_fail >= 5) ? TR("強制存檔", "Force save") : TR("套用並存檔", "Apply & Save");
    sv.enabled = cal_ok && rdy && (pass || cal_settled() || cal_fail >= 5);
    if (sv.enabled) { sv.fg = (pass || cal_settled()) ? C_OK : C_STOP; sv.border = sv.fg; }
    button(204, 180, 112, 56, sv, cal_save);
  }


  // =========================================================================
  // Shared: save button in the header, on/off pill
  // =========================================================================

  // Settings sub-pages have no status line, so a save is confirmed on the button itself:
  // green "已存" (or red "失敗") for 2 s plus a beep.
  static millis_t save_fb_ms = 0;
  static bool save_fb_ok = true;
  void save_feedback(const bool ok) {
    save_fb_ms = millis(); save_fb_ok = ok;
    #if HAS_SOUND
      if (ok) BUZZ(500, 2400); else { BUZZ(500, 2400); BUZZ(200, 0); BUZZ(500, 2400); }   // v3.3.2: 500 ms (George); failed = twice
    #endif
    redraw();
  }
  // v3.2.31: Save goes through the queue (after anything just injected: M92, M412, ...) and the button waits for
  // M500's own result (settings.save()), instead of reporting "queued" as "saved".
  static bool save_waiting = false; static uint8_t save_seq0; static millis_t save_wait_ms;
  void save_queued() {
    if (!run("M500")) { save_feedback(false); return; }
    save_waiting = true; save_seq0 = qqs_save_seq; save_wait_ms = millis(); redraw();
  }
  void save_feedback_poll() {
    if (save_waiting && qqs_save_seq != save_seq0) { save_waiting = false; save_feedback(qqs_save_ok); }
    else if (save_waiting && ELAPSED(millis(), save_wait_ms + 10000)) { save_waiting = false; save_feedback(false); }
    if (save_fb_ms && ELAPSED(millis(), save_fb_ms + 2000)) { save_fb_ms = 0; redraw(); }
  }
  void save_button(const int16_t x, const int16_t y, const int16_t w, const int16_t h, screenFunc_t cb, const bool enabled,
                   const qqs_bitmap_t *icon) {
    Btn b; b.bg = icon ? C_TILE : C_BAR; b.enabled = enabled; b.icon = icon;   // with an icon: a page button, not the header one
    if (save_waiting) { b.label = "…"; b.fg = b.border = C_DIM; b.enabled = false; }
    else if (save_fb_ms) { b.label = save_fb_ok ? TR("已存", "Saved") : TR("失敗", "Failed"); b.fg = b.border = save_fb_ok ? C_OK : C_STOP; }
    else            { b.label = TR("存檔", "Save"); b.fg = b.border = C_ACCENT; }
    button(x, y, w, h, b, cb);
  }

  static void hdr_save() { save_queued(); }
  static void header_save(const char *title, screenFunc_t back, const bool can_save = true) {
    header(title, back);
    save_button(258, 3, 58, HEADER_H - 7, hdr_save, can_save);
  }
  static void pill(const int16_t x, const int16_t y, const bool on, screenFunc_t cb) {
    Btn b; b.label = on ? TR("開", "On") : TR("關", "Off");
    if (on) { b.fg = C_OK; b.border = C_OK; }
    button(x, y, 64, 32, b, cb);
  }

  // =========================================================================
  // PID
  // =========================================================================

  static uint8_t pid_state = 0;     // 0 idle, 1 hotend running, 2 bed running, 3 done
  static millis_t pid_ms = 0;
  static bool pid_bed_last = false; // which one was tuned last (for the "done" highlight)
  static bool pid_stopped = false;  // stopped by hand
  static bool pid_new = false;      // v3.4.7: the last run got to its end (new values applied)
  static bool pid_ask = false;      // the centred "save?" box is up

  // Temperature curve: one sample a second while tuning
  #define PID_HIST 148
  static int16_t pid_hist[PID_HIST];   // 0.1 °C
  static uint8_t pid_hn = 0;           // samples so far (ring buffer once full)
  static uint16_t pid_hpos = 0;

  static Anim2 pidan;                  // the stirring girl
  static uint8_t pid_tick = 0;
  constexpr int16_t PA_Y = HEADER_H + 4, PL_Y = PA_Y + 122;

  static bool pid_busy() { return pid_state == 1 || pid_state == 2; }
  static bool pid_is_bed() { return pid_busy() ? pid_state == 2 : pid_bed_last; }
  static int16_t pid_target() { return pid_is_bed() ? 60 : 220; }
  static float pid_temp() { return pid_is_bed() ? thermalManager.degBed() : thermalManager.degHotend(0); }
  // Heater output 0..100 % (soft PWM 0..127 during M303)
  static uint8_t pid_power() {
    #if HAS_HEATED_BED
      if (pid_is_bed()) return uint8_t(_MIN(int16_t(thermalManager.getHeaterPower(H_BED)) * 100 / 127, 100));
    #endif
    return uint8_t(_MIN(int16_t(thermalManager.getHeaterPower(H_E0)) * 100 / 127, 100));
  }
  // M303 puts "... <k>/<ncycles>" on the status line each time a cool-down ends: k = 0 after the first
  // heat-up (not counted), then 1, 2, ... ; "8/8" ends it. So the cycle running now is k + 1.
  static uint8_t pid_cycle() {
    const char *m = ui.status_message, *sl = strchr(m, '/');
    if (!sl) return 1;
    const char *d = sl;
    while (d > m && NUMERIC(d[-1])) d--;
    if (d == sl) return 1;
    return _MIN(atoi(d) + 1, 8);
  }

  static void pid_get(const bool bed, float o[3]) {
    o[0] = o[1] = o[2] = 0;
    #if ENABLED(PIDTEMPBED)
      if (bed) { const auto &p = thermalManager.temp_bed.pid; o[0] = p.p(); o[1] = p.i(); o[2] = p.d(); return; }
    #endif
    #if ENABLED(PIDTEMP)
      if (!bed) { const auto &p = thermalManager.temp_hotend[0].pid; o[0] = p.p(); o[1] = p.i(); o[2] = p.d(); }
    #endif
  }

  static void pid_start(const bool bed) {
    if (job_active() || pid_busy()) return;
    pid_stopped = false; pid_ask = false;
    if (!run(bed ? "M303 E-1 S60 C8 U1" : "M303 E0 S220 C8 U1")) return;
    pid_state = bed ? 2 : 1; pid_bed_last = bed;
    pid_ms = millis();
    pid_hn = 0; pid_hpos = 0;
    ui.set_status(bed ? TR("熱床 PID 調校中（約 5–10 分鐘）", "Bed PID tuning (5–10 min)") : TR("噴頭 PID 調校中（約 3–5 分鐘）", "Hotend PID tuning (3–5 min)"));
    redraw();
  }
  static void pid_hot() { pid_start(false); }
  static void pid_bed() { pid_start(true); }
  static void pid_stop() { wait_for_heatup = false; pid_stopped = true; ui.set_status(TR("已停止調校", "Tuning stopped")); redraw(); }
  static void pid_ask_save() { pid_ask = false; save_queued(); wz_event(pid_bed_last ? S_PIDB : S_PIDH, true); }
  static void pid_ask_no()   { pid_ask = false; ui.set_status(TR("沒存檔：重開機後回到舊值", "Not saved: old values after reboot")); redraw(); }

  // Right of the picture. Tuning: temperature, heater output, cycle, curve. Otherwise: the PID values.
  static void pid_panel() {
    constexpr int16_t PX = 160, PW = 160, PH = 120;
    canvas(PX, PA_Y, PW, PH, C_BG);
    char v[40], a[16], b[16], c[16];
    if (pid_busy()) {
      sprintf_P(v, TR("%s　目標 %d°", "%s  target %d°"), pid_is_bed() ? TR("熱床", "Bed") : TR("噴頭", "Hotend"), pid_target());   // drawn with F_S
      text(6, 0, F_S, C_MUTED, C_BG, v);
      sprintf_P(v, PSTR("%d°"), int(lroundf(pid_temp())));
      text(4, 16, F_XL, C_TEXT, C_BG, v);
      const uint8_t pw = pid_power();
      sprintf_P(v, PSTR("%u%%"), pw);   // drawn with F_M
      text_r(PW - 6, 20, F_M, pw ? C_HOT : C_MUTED, C_BG, v);
      sprintf_P(v, TR("第 %u/8 輪", "Cycle %u/8"), pid_cycle());   // drawn with F_S
      text_r(PW - 6, 44, F_S, C_MUTED, C_BG, v);
      // curve: last PID_HIST seconds, the target as a dotted line
      constexpr int16_t GX = 6, GY = 68, GW = PID_HIST, GH = 48;
      fill(GX, GY + GH, GW, 1, C_BORDER);
      if (!pid_hn) return;
      const int16_t tgt = pid_target() * 10;
      int16_t lo = tgt, hi = tgt;
      const uint8_t n = pid_hn;
      const uint16_t first = (pid_hpos + PID_HIST - n) % PID_HIST;
      for (uint8_t k = 0; k < n; k++) { const int16_t t = pid_hist[(first + k) % PID_HIST]; NOMORE(lo, t); NOLESS(hi, t); }
      if (hi - lo < 100) { const int16_t m = (hi + lo) / 2; lo = m - 50; hi = m + 50; }
      auto ypix = [&](const int16_t t) -> int16_t { return GY + GH - 1 - int32_t(t - lo) * (GH - 1) / (hi - lo); };
      const int16_t ty = ypix(tgt);
      for (int16_t x = 0; x < GW; x += 4) fill(GX + x, ty, 2, 1, C_DIM);
      int16_t py = ypix(pid_hist[first]);
      for (uint8_t k = 0; k < n; k++) {
        const int16_t y = ypix(pid_hist[(first + k) % PID_HIST]), y0 = _MIN(y, py), y1 = _MAX(y, py);
        fill(GX + (GW - n) + k, y0, 1, y1 - y0 + 1, C_ACCENT);   // newest at the right edge
        py = y;
      }
      return;
    }
    #if ENABLED(PIDTEMP)
      const auto &hp = thermalManager.temp_hotend[0].pid;
      text(6, 0, F_M, pid_state == 3 && pid_new && !pid_bed_last ? C_OK : C_TEXT, C_BG, TR("噴頭", "Hotend"));
      sprintf_P(v, PSTR("P %s  I %s"), f2(a, hp.p()), f2(b, hp.i())); text(6, 22, F_S, C_MUTED, C_BG, v);
      sprintf_P(v, PSTR("D %s"), f2(c, hp.d()));                      text(6, 38, F_S, C_MUTED, C_BG, v);
    #endif
    #if ENABLED(PIDTEMPBED)
      const auto &bp = thermalManager.temp_bed.pid;
      text(6, 60, F_M, pid_state == 3 && pid_new && pid_bed_last ? C_OK : C_TEXT, C_BG, TR("熱床", "Bed"));
      sprintf_P(v, PSTR("P %s  I %s"), f2(a, bp.p()), f2(b, bp.i())); text(6, 82, F_S, C_MUTED, C_BG, v);
      sprintf_P(v, PSTR("D %s"), f2(c, bp.d()));                      text(6, 98, F_S, C_MUTED, C_BG, v);
    #endif
  }

  static void pid_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    save_feedback_poll();
    if (pid_busy() && ELAPSED(millis(), pid_ms + 2000) && queue_idle()) {
      pid_state = 3;
      pid_new = qqs_m303_done;
      pid_ask = pid_new;
      #if HAS_SOUND
        BUZZ(500, 2400);
      #endif
      redraw();
    }
    if (!live(next_ms, 30000)) return;   // the panel and the picture refresh themselves (pid_anim_idle)

    touch.clear();
    const bool busy = pid_busy();
    header_save(TR("PID 調整", "PID Tune"), go_settings, !busy);
    canvas(0, HEADER_H, TFT_WIDTH, 176 - HEADER_H, C_BG);
    if (pidan.a != &qqs_anim2_pid) pidan.begin(qqs_anim2_pid, 0, PA_Y);
    pidan.full();
    pid_panel();
    canvas(0, PL_Y, TFT_WIDTH, 176 - PL_Y, C_BG);
    if (busy)                text_c(0, 0, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("加熱冷卻 8 次，完成自動套用。", "8 heat/cool cycles, then applied."));
    else if (pid_state == 3 && pid_new) text_c(0, 0, TFT_WIDTH, F_S, C_OK, C_BG, TR("完成並套用，按「存檔」保留。", "Done, applied. Tap Save to keep."));
    // v3.4.7 (GPT R4 F19): stopped, or M303 gave up (too hot, timeout): it said "done" too
    else if (pid_state == 3) text_c(0, 0, TFT_WIDTH, F_S, C_WARN, C_BG, pid_stopped ? TR("已停止，數值沒有改。", "Stopped, values not changed.") : TR("調校沒有完成，數值沒有改。", "Tuning not completed, values not changed."));
    else                     text_c(0, 0, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("調校時別碰噴頭和熱床。", "Hands off the hotend and bed."));

    if (busy) {
      Btn s; s.icon = &qqs_i28_player_stop; s.label = TR("停止調校", "Stop"); s.fg = C_STOP; s.border = C_STOP;
      button(4, 176, 312, 60, s, pid_stop);
    }
    else {
      Btn h; h.icon = &qqs_i28_temperature; h.label = TR("噴頭 220°", "Hotend 220°"); h.enabled = !job_active(); button(4, 176, 154, 60, h, pid_hot);
      Btn d; d.icon = &qqs_i28_bed; d.label = TR("熱床 60°", "Bed 60°"); d.enabled = !job_active(); button(162, 176, 154, 60, d, pid_bed);
    }

    if (pid_ask) {   // tuning finished with new values: ask in the middle of the screen
      float n[3]; pid_get(pid_bed_last, n);
      char v[48], a[16], b[16], c[16];
      sprintf_P(v, TR("P %s　I %s　D %s", "P %s  I %s  D %s"), f2(a, n[0]), f2(b, n[1]), f2(c, n[2]));   // drawn with F_S
      Btn no; no.label = TR("先不存", "Not now");
      Btn yes; yes.icon = &qqs_i28_device_floppy; yes.label = TR("存檔", "Save"); yes.fg = C_ACCENT; yes.border = C_ACCENT;
      ask_box(pid_bed_last ? TR("熱床 PID 調校完成", "Bed PID done") : TR("噴頭 PID 調校完成", "Hotend PID done"), v, TR("新值已套用，要存檔嗎？", "New values applied. Save?"), no, pid_ask_no, yes, pid_ask_save);
    }
  }

  // From tft_idle: picture every 125 ms; while tuning, a temperature sample + the panel once a second
  void pid_anim_idle() {
    static millis_t next_ms = 0, sec_ms = 0;
    if (ui.currentScreen != pid_screen || !pidan.a || pid_ask || !tft.queue.is_empty()) return;
    const millis_t now = millis();
    const bool busy = pid_busy();
    if (busy && ELAPSED(now, sec_ms)) {
      sec_ms = now + 1000;
      pid_hist[pid_hpos] = int16_t(lroundf(pid_temp() * 10.0f));
      pid_hpos = (pid_hpos + 1) % PID_HIST;
      if (pid_hn < PID_HIST) pid_hn++;
      pid_panel();
      return;                                // one batch per call
    }
    if (PENDING(now, next_ms) || qqs_settings.anim_off) return;
    next_ms = now + 125;
    pid_tick++;
    static const uint8_t stir[] = { 2, 3, 4, 3, 2, 1, 0, 1 }, sway[] = { 1, 2, 1, 0 };
    if (busy) {
      pidan.set(QQS_A2_PID_HAND, stir[pid_tick & 7]);
      // flame = what the heater is doing now; flickers and flips while it burns
      const uint8_t pw = pid_power(), fl = pid_tick & 1;
      pidan.set(QQS_A2_PID_FLAME, pw < 3 ? 0 : pw < 35 ? 1 : pw < 70 ? (fl ? 4 : 2) : ((pid_tick % 5) == 0 ? 2 : fl ? 5 : 3));
      // steam once it is (nearly) at temperature
      const bool hot = pid_temp() >= pid_target() - (pid_is_bed() ? 2 : 5);
      pidan.set(QQS_A2_PID_STEAM, hot ? 1 + ((pid_tick / 2) & 3) : 0);
    }
    else {
      pidan.set(QQS_A2_PID_HAND, 2); pidan.set(QQS_A2_PID_FLAME, 0); pidan.set(QQS_A2_PID_STEAM, 0);
    }
    pidan.set(QQS_A2_PID_STAR1, sway[(pid_tick / 4) & 3]);
    pidan.set(QQS_A2_PID_STAR2, sway[((pid_tick / 4) + 2) & 3]);
    pidan.set(QQS_A2_PID_AHOGE, sway[(pid_tick / 3) & 3]);
    pidan.step();
  }

  void go_pid() { if (pid_state == 3) pid_state = 0; ui.goto_screen(pid_screen); }   // the curve stays until the next run
  void go_pid_run(const bool bed) { go_pid(); pid_start(bed); }   // v3.3.3: the tuning wizard starts it at once

  // =========================================================================
  // Machine parameters
  // =========================================================================

  // -------------------------------------------------------------------------
  // Extruder (v3.2.30): steps/mm with the usual values, direction, and a dry test: the filament comes out of
  // the extruder itself (unloaded, PTFE tube off), so the hotend stays cold and M302 allows the cold move.
  // -------------------------------------------------------------------------

  static void params_screen();
  static bool ex_busy();
  static void ex_steps(const float v) {
    if (ex_busy()) return;
    char cmd[32], a[16];
    sprintf_P(cmd, PSTR("M92 E%s"), f2(a, constrain(v, 50.0f, 2000.0f)));
    run(cmd);
    redraw();
  }
  static void ex_add(const float d) { ex_steps(planner.settings.axis_steps_per_mm[E_AXIS] + d); }
  static void ex_m10()  { ex_add(-10); }
  static void ex_m1()   { ex_add(-1); }
  static void ex_m01()  { ex_add(-0.1f); }
  static void ex_p01()  { ex_add(+0.1f); }
  static void ex_p1()   { ex_add(+1); }
  static void ex_p10()  { ex_add(+10); }
  static void ex_stock() { ex_steps(367); }   // FLSUN stock extruder (Marlin's QQS-Pro example)
  static void ex_bmg()   { ex_steps(415); }   // BMG / BMG Plus clone, 3:1
  // v3.2.31 (GPT review E01/E02): the test is one E move buffered here, not G-code: 100 % flow (no M221 or
  // volumetric factor), cold extrusion allowed only while it is buffered, E mode / feedrate / logical E untouched
  // (the planner's E is put back when it ends or is stopped). Every control waits for it.
  static bool ex_running = false;
  static bool ex_busy() {
    return ex_running || planner.busy() || queue.has_commands_queued() || printingIsActive() || printingIsPaused();
  }
  static void ex_dir(const uint8_t flip) {
    if (ex_busy()) return;
    qqs_settings.e_flip = flip;
    stepper.set_directions();          // rewrite the DIR pins now (they are only written when a direction changes)
    redraw();
  }
  static void ex_norm() { ex_dir(0); }
  static void ex_flip() { ex_dir(1); }
  static void ex_end() {               // planner idle: logical E was never moved, give the planner its old E back
    planner.set_e_position_mm(current_position.e);
    ex_running = false;
    redraw();
  }
  static void ex_test(const uint16_t mm) {
    if (ex_busy()) return;
    ex_running = qqs_e_dry_move(mm, 5);   // 5 mm/s
    redraw();
  }
  static void ex_stop() {
    if (!ex_running) return;
    planner.quick_stop();              // ex_end() follows from ex_poll() once the stepper is idle
    redraw();
  }
  // v3.2.32: the clean-up runs from tft_idle (sys_poll), not from the page, so it happens even if another screen
  // took over; Back on the page stops the test and leaves.
  void ex_poll() { if (ex_running && !planner.busy()) ex_end(); }
  static void ex_t10()  { ex_test(10); }
  static void ex_t100() { ex_test(100); }

  static void extruder_screen() {
    static millis_t next_ms = 0;
    static bool was_busy = false;
    ui.defer_status_screen();
    save_feedback_poll();
    const bool busy = ex_busy();
    if (busy != was_busy) { was_busy = busy; redraw(); }
    if (!live(next_ms, 1000)) return;

    touch.clear();
    header(TR("擠出機", "Extruder"), []{ ex_stop(); if (wz_back()) return; ui.goto_screen(params_screen); });
    save_button(258, 3, 58, HEADER_H - 7, []{ save_queued(); wz_event(S_ESTEP, true); }, !busy);
    char a[16];
    canvas(0, HEADER_H, 140, 48, C_BG);
    text(10, 2, F_S, C_MUTED, C_BG, TR("每 mm 步數", "Steps per mm"));
    text(10, 18, F_L, C_TEXT, C_BG, f2(a, planner.settings.axis_steps_per_mm[E_AXIS]));
    { Btn b; b.label = TR("原廠 367", "Stock 367"); b.font = &F_S; b.enabled = !busy; button(144, HEADER_H + 4, 84, 40, b, ex_stock); }
    { Btn b; b.label = "BMG 415"; b.font = &F_S; b.enabled = !busy; button(232, HEADER_H + 4, 84, 40, b, ex_bmg); }

    { static const char * const l[6] = { "−10", "−1", "−0.1", "+0.1", "+1", "+10" };
      static const screenFunc_t cb[6] = { ex_m10, ex_m1, ex_m01, ex_p01, ex_p1, ex_p10 };
      for (uint8_t i = 0; i < 6; i++) { Btn b; b.label = l[i]; b.enabled = !busy; button(4 + i * 52, HEADER_H + 50, 48, 34, b, cb[i]); } }

    canvas(0, HEADER_H + 88, 120, 34, C_BG);
    text(10, 7, F_M, C_TEXT, C_BG, TR("方向", "Direction"));
    { Btn b; b.label = TR("正常", "Normal"); b.enabled = !busy;
      if (!qqs_settings.e_flip) { b.fg = C_ACCENT; b.border = C_ACCENT; } button(124, HEADER_H + 88, 94, 34, b, ex_norm); }
    { Btn b; b.label = TR("相反", "Reversed"); b.enabled = !busy;
      if (qqs_settings.e_flip) { b.fg = C_ACCENT; b.border = C_ACCENT; } button(222, HEADER_H + 88, 94, 34, b, ex_flip); }

    canvas(0, HEADER_H + 126, TFT_WIDTH, 18, C_BG);
    text(10, 1, F_S, C_WARN, C_BG, TR("先退料到料管全空，並取下 PTFE 管", "Unload fully, take the PTFE tube off first"));

    if (ex_running) { Btn b; b.label = TR("停止", "Stop"); b.fg = b.border = C_STOP; button(4, 180, 312, 56, b, ex_stop); }
    else {
      { Btn b; b.icon = &qqs_i18_chevrons_down; b.label = TR("擠出 10 mm", "Extrude 10 mm"); b.enabled = !busy; button(4, 180, 154, 56, b, ex_t10); }
      { Btn b; b.icon = &qqs_i18_chevrons_down; b.label = TR("擠出 100 mm", "Extrude 100 mm"); b.enabled = !busy; button(162, 180, 154, 56, b, ex_t100); }
    }
  }
  static void go_extruder() { ui.goto_screen(extruder_screen); }
  void wz_go_extruder() { go_extruder(); }

  static void pr_n5()   { qqs_settings.test_count = 5;  redraw(); }
  static void pr_n10()  { qqs_settings.test_count = 10; redraw(); }
  static void pr_oneway() { qqs_settings.one_way_approach ^= 1; redraw(); }
  static void pr_soakm() { if (qqs_settings.soak_minutes) qqs_settings.soak_minutes--; redraw(); }
  static void pr_soakp() { if (qqs_settings.soak_minutes < 5) qqs_settings.soak_minutes++; redraw(); }
  static void pr_diff()  { qqs_settings.show_remeasure_diff ^= 1; redraw(); }

  static void params_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    save_feedback_poll();
    if (!live(next_ms, 1000)) return;

    touch.clear();
    header_save(TR("機器參數", "Machine"), go_settings);
    char v[24], a[16];
    constexpr int16_t y0 = HEADER_H + 4, pitch = 41;
    auto label = [&](const uint8_t r, const char *t, const char *sub, const int16_t w = 120) {   // w: up to the row's first control
      canvas(0, y0 + r * pitch, w, 36, C_BG);
      text(8, sub ? 0 : 7, F_M, C_TEXT, C_BG, t);
      if (sub) text(8, 20, F_S, C_DIM, C_BG, sub);
    };

    label(0, TR("擠出機", "Extruder"), f2(a, planner.settings.axis_steps_per_mm[E_AXIS]));
    { Btn b; b.label = TR("步數、方向、測試", "Steps, direction, test"); b.font = &F_S; button(124, y0, 192, 34, b, go_extruder); }

    label(1, TR("一致性測試", "Consistency"), TR("每塔次數", "Tests per tower"));
    { Btn b; b.label = TR("5 次", "5x");  if (qqs_settings.test_count != 10) { b.fg = C_ACCENT; b.border = C_ACCENT; } button(124, y0 + pitch, 94, 34, b, pr_n5); }
    { Btn b; b.label = TR("10 次", "10x"); if (qqs_settings.test_count == 10) { b.fg = C_ACCENT; b.border = C_ACCENT; } button(222, y0 + pitch, 94, 34, b, pr_n10); }

    label(2, TR("從上往下逼近", "Approach from above"), TR("往上先多抬 0.2", "Lift 0.2 extra first"), 248);
    pill(252, y0 + 2 * pitch + 1, qqs_settings.one_way_approach, pr_oneway);

    label(3, TR("到溫穩定等待", "Settle at temp"), TR("校準開始前", "Before calibration"), 156);
    { Btn b; b.label = "−"; button(160, y0 + 3 * pitch, 44, 34, b, pr_soakm); }
    canvas(204, y0 + 3 * pitch, 64, 34, C_BG);
    sprintf_P(v, TR("%u 分", "%u min"), qqs_settings.soak_minutes);
    text_c(0, 7, 64, F_M, C_TEXT, C_BG, v);
    { Btn b; b.label = "+"; button(272, y0 + 3 * pitch, 44, 34, b, pr_soakp); }

    label(4, TR("顯示兩次相差", "Show the difference"), TR("重新歸零再量後", "After re-homing"), 248);
    pill(252, y0 + 4 * pitch + 1, qqs_settings.show_remeasure_diff, pr_diff);
  }

  void go_params() { ui.goto_screen(params_screen); }

  // =========================================================================
  // Feature switches
  // =========================================================================

  static void tg_runout() {
    #if HAS_FILAMENT_SENSOR
      run(runout.enabled ? "M412 S0" : "M412 S1");
    #endif
    redraw();
  }
  static void tg_probe() { qqs_settings.probe_installed ^= 1; redraw(); }
  static void tg_anim()  { qqs_settings.anim_off ^= 1; redraw(); }
  static void tg_lang()  { qqs_settings.lang ^= 1; redraw(); }

  static void toggles_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    save_feedback_poll();
    if (!live(next_ms, 1000)) return;

    touch.clear();
    header_save(TR("功能開關", "Features"), go_settings);
    constexpr int16_t y0 = HEADER_H + 4, pitch = 46;
    auto row = [&](const uint8_t r, const char *t, const char *sub, const bool on, screenFunc_t cb) {
      canvas(0, y0 + r * pitch, 244, 44, C_BG);
      text(10, 2, F_M, C_TEXT, C_BG, t);
      text(10, 24, F_S, C_DIM, C_BG, sub);
      pill(252, y0 + r * pitch + 6, on, cb);
    };
    row(0, TR("斷料感測器", "Runout sensor"), TR("這台原廠沒裝；裝了再打開", "Not fitted stock; enable if added"), TERN0(HAS_FILAMENT_SENSOR, runout.enabled), tg_runout);
    row(1, TR("已安裝探頭", "Probe installed"), TR("感測器頁顯示探頭；自動校準要用", "Shown on Sensors; needed for Auto Cal"), qqs_settings.probe_installed, tg_probe);
    row(2, TR("列印中動畫", "Print animation"), QQS_DEV ? TR("關掉就顯示靜態圖，完全不佔 CPU", "Off = still image, no CPU used") : "", !qqs_settings.anim_off, tg_anim);
    row(3, "English", "中文 / English", qqs_settings.lang, tg_lang);
    canvas(0, y0 + 4 * pitch, TFT_WIDTH, 20, C_BG);
    text(10, 1, F_S, C_MUTED, C_BG, TR("改完按右上角「存檔」，重開機才會保留。", "Tap Save at top right to keep after reboot."));
  }

  void go_toggles() { ui.goto_screen(toggles_screen); }

  // =========================================================================
  // G-code terminal
  // =========================================================================

  #define TERM_LINES 24
  #define TERM_COLS  48
  #define TERM_SHOW  6
  #define TERM_IN    40
  #define TERM_HIST  5

  static char term_log[TERM_LINES][TERM_COLS + 1];
  static uint8_t term_head = 0, term_col = 0, term_scroll = 0;
  static bool term_open = false, term_from_home = false;
  static volatile bool term_dirty = false;
  static bool term_in_dirty = false;
  static char term_in[TERM_IN + 1];
  static uint8_t term_len = 0;
  static char term_hist[TERM_HIST][TERM_IN + 1];
  static uint8_t term_hist_n = 0, term_hist_pos = 0;

  // v3.2.46: "Status" toggle in the header (off on every entry): off hides the routine replies, like BTT's ACK switch
  static bool term_show_status = false;
  static bool term_line_wifi = false;     // some of the line being written went to the Wi-Fi module alone
  static uint8_t term_prev_len = 0;       // the previous finished line without its " ×n" (0: nothing to merge with)
  static uint16_t term_rep = 1;

  static void term_newline() {
    term_head = (term_head + 1) % TERM_LINES;
    term_log[term_head][0] = '\0';
    term_col = 0;
  }
  static bool term_starts(const char *l, PGM_P p) { return !strncmp_P(l, p, strlen_P(p)); }
  // Replies nobody asked for at the screen: the module's polling (M27, M105, M991 …), busy, temperature
  // and SD auto reports.
  static bool term_routine(const char *l) {
    if (term_line_wifi) return true;
    while (*l == ' ') l++;
    return term_starts(l, PSTR("busy:")) || term_starts(l, PSTR("echo:busy:")) || term_starts(l, PSTR("T:"))
        || term_starts(l, PSTR("ok T:")) || term_starts(l, PSTR("SD printing byte")) || term_starts(l, PSTR("Not SD printing"));
  }
  static void term_drop_line() { term_log[term_head][0] = '\0'; term_col = 0; }
  static void term_put(const uint8_t c) {
    if (c == '\r') return;
    if (c == '\n') {
      char * const l = term_log[term_head];
      const bool routine = !term_show_status && term_routine(l);
      term_line_wifi = false;
      if (!strcmp_P(l, PSTR("ok")) || routine) { term_drop_line(); return; }   // bare "ok" always
      // The same line again: the previous one becomes "line ×n"
      char * const p = term_log[(term_head + TERM_LINES - 1) % TERM_LINES];
      const uint8_t n = strlen(l);
      if (term_prev_len && n == term_prev_len && !strncmp(p, l, n)) {
        char sfx[12]; sprintf_P(sfx, PSTR(" ×%u"), ++term_rep);   // drawn with F_S
        p[_MIN(n, uint8_t(TERM_COLS - strlen(sfx)))] = '\0';
        strcat(p, sfx);
        term_drop_line();
        term_dirty = true;
        return;
      }
      term_prev_len = n; term_rep = 1;
      term_newline();
      term_dirty = true;
      return;
    }
    if (term_col >= TERM_COLS) { term_newline(); term_prev_len = 0; }
    term_log[term_head][term_col++] = (c < 0x20 || c > 0x7E) ? '?' : char(c);
    term_log[term_head][term_col] = '\0';
    term_dirty = true;
  }
  static void term_puts(const char *s) { while (*s) term_put(*s++); term_put('\n'); }

  static void term_draw_log() {
    term_dirty = false;
    canvas(0, HEADER_H, TFT_WIDTH, TERM_SHOW * 15 + 4, C_BAR);
    // The newest line is term_head (may be empty while a line is being written)
    const uint8_t newest = term_log[term_head][0] ? term_head : (term_head + TERM_LINES - 1) % TERM_LINES;
    for (uint8_t r = 0; r < TERM_SHOW; r++) {
      const uint8_t back = TERM_SHOW - 1 - r + term_scroll;
      if (back >= TERM_LINES - 1) continue;
      const char *l = term_log[(newest + TERM_LINES - back) % TERM_LINES];
      if (*l) text(4, 2 + r * 15, F_S, *l == '>' ? C_ACCENT : C_TEXT, C_BAR, l);
    }
    if (term_scroll) text_r(TFT_WIDTH - 4, 2, F_S, C_WARN, C_BAR, TR("▲ 往前", "▲ Fwd"));
  }
  static void term_draw_in() {
    term_in_dirty = false;
    canvas(0, HEADER_H + TERM_SHOW * 15 + 6, TFT_WIDTH, 24, C_TILE);
    frame(0, 0, TFT_WIDTH, 24, C_ACCENT);
    char t[TERM_IN + 4];
    sprintf_P(t, PSTR("> %s_"), term_in);
    text(6, 3, F_M, C_TEXT, C_TILE, t);
  }

  static void term_add(const char c) { if (term_len < TERM_IN) { term_in[term_len++] = c; term_in[term_len] = '\0'; } term_in_dirty = true; }
  template<char C> static void tk() {
    // A space after a letter is natural; letters after digits start a new word automatically
    if (C >= 'A' && C <= 'Z' && term_len && term_in[term_len - 1] != ' ') term_add(' ');
    term_add(C);
  }
  static void tk_bs()  { if (term_len) term_in[--term_len] = '\0'; term_in_dirty = true; }
  static void tk_sp()  { if (term_len && term_in[term_len - 1] != ' ') term_add(' '); }
  static void tk_hist() {
    if (!term_hist_n) return;
    term_hist_pos = (term_hist_pos + 1) % term_hist_n;
    strcpy(term_in, term_hist[term_hist_pos]); term_len = strlen(term_in);
    term_in_dirty = true;
  }
  static void term_send_str(const char *cmd) {
    if (!*cmd) return;
    if (!run(cmd)) return;
    char e[TERM_IN + 3]; sprintf_P(e, PSTR("> %s"), cmd);
    term_puts(e);
    // history: newest first, no duplicates of the newest
    if (!term_hist_n || strcmp(term_hist[0], cmd)) {
      for (int8_t i = _MIN(term_hist_n, TERM_HIST - 1); i > 0; i--) strcpy(term_hist[i], term_hist[i - 1]);
      strcpy(term_hist[0], cmd);
      if (term_hist_n < TERM_HIST) term_hist_n++;
    }
    term_hist_pos = term_hist_n - 1;   // next ↑ wraps to the newest
    term_scroll = 0;
  }
  static void tk_send() {
    while (term_len && term_in[term_len - 1] == ' ') term_in[--term_len] = '\0';
    char cmd[TERM_IN + 1]; strcpy(cmd, term_in);
    term_send_str(cmd);
    term_in[0] = '\0'; term_len = 0; term_in_dirty = true;
  }
  static void tk_m503() { term_send_str("M503"); }
  static bool term_alt = false;   // v3.2.38: second set of letters on the first row (M420 V, M665 R/H, M2003 D, G2 I/J …)
  static void tk_alt() { term_alt = !term_alt; redraw(); }
  static void tk_m114() { term_send_str("M114"); }
  static void tk_m500() { term_send_str("M500"); }
  static void term_status_toggle() { term_show_status = !term_show_status; redraw(); }
  static void term_up()   { if (term_scroll < TERM_LINES - TERM_SHOW - 1) term_scroll += 3; term_dirty = true; }
  static void term_down() { term_scroll = term_scroll > 3 ? term_scroll - 3 : 0; term_dirty = true; }
  static void term_back() {
    term_open = false;
    if (term_from_home) ui.return_to_status(); else go_settings();
  }

  static void term_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 60000)) {           // between full redraws: only what changed
      if (term_dirty) term_draw_log();
      if (term_in_dirty) term_draw_in();
      return;
    }

    touch.clear();
    header("G-code", term_back);
    { Btn b; b.label = term_show_status ? TR("狀態 開", "Status ON") : TR("狀態 關", "Status OFF"); b.font = &F_S;
      if (term_show_status) { b.fg = C_ACCENT; b.border = C_ACCENT; } else b.fg = C_MUTED;
      button(240, 3, 76, HEADER_H - 7, b, term_status_toggle); }
    term_draw_log();
    touch.add_control(BUTTON, 0, HEADER_H, TFT_WIDTH, (TERM_SHOW * 15 + 4) / 2, (intptr_t)term_up);
    touch.add_control(BUTTON, 0, HEADER_H + (TERM_SHOW * 15 + 4) / 2, TFT_WIDTH, (TERM_SHOW * 15 + 4) / 2, (intptr_t)term_down);
    term_draw_in();

    constexpr int16_t ky = HEADER_H + TERM_SHOW * 15 + 32, kh = 27, kp = 29;
    static const char row1a[] = "GMTSEFXYZP", row1b[] = "VRHDLIJKCA";
    static const screenFunc_t row1a_cb[10] = { tk<'G'>, tk<'M'>, tk<'T'>, tk<'S'>, tk<'E'>, tk<'F'>, tk<'X'>, tk<'Y'>, tk<'Z'>, tk<'P'> },
                              row1b_cb[10] = { tk<'V'>, tk<'R'>, tk<'H'>, tk<'D'>, tk<'L'>, tk<'I'>, tk<'J'>, tk<'K'>, tk<'C'>, tk<'A'> };
    const char * const row1 = term_alt ? row1b : row1a;
    const screenFunc_t * const row1_cb = term_alt ? row1b_cb : row1a_cb;
    static const char row2[] = "1234567890.";
    static const screenFunc_t row2_cb[11] = { tk<'1'>, tk<'2'>, tk<'3'>, tk<'4'>, tk<'5'>, tk<'6'>, tk<'7'>, tk<'8'>, tk<'9'>, tk<'0'>, tk<'.'> };
    char k[2] = { 0, 0 };
    for (uint8_t i = 0; i < 10; i++) { k[0] = row1[i]; Btn b; b.label = k; button(1 + i * kp, ky, kp - 2, kh, b, row1_cb[i]); }
    { Btn b; b.label = "←"; b.fg = C_WARN; button(1 + 10 * kp, ky, kp - 2, kh, b, tk_bs); }
    for (uint8_t i = 0; i < 11; i++) { k[0] = row2[i]; Btn b; b.label = k; button(1 + i * kp, ky + kp, kp - 2, kh, b, row2_cb[i]); }

    const int16_t y3 = ky + 2 * kp;
    { Btn b; b.label = "-";    button(1,   y3, 27, kh, b, tk<'-'>); }
    { Btn b; b.label = TR("空白", "Spc"); b.font = &F_S; button(30,  y3, 36, kh, b, tk_sp); }
    { Btn b; b.label = "M503"; b.font = &F_S; b.fg = C_COLD; button(68,  y3, 42, kh, b, tk_m503); }
    { Btn b; b.label = term_alt ? "GMT" : "ABC"; b.font = &F_S; b.fg = C_ACCENT; if (term_alt) b.border = C_ACCENT; button(112, y3, 42, kh, b, tk_alt); }
    { Btn b; b.label = "M114"; b.font = &F_S; b.fg = C_COLD; button(156, y3, 42, kh, b, tk_m114); }
    { Btn b; b.label = "M500"; b.font = &F_S; b.fg = C_COLD; button(200, y3, 42, kh, b, tk_m500); }
    { Btn b; b.label = "↑";    button(244, y3, 27, kh, b, tk_hist); }
    { Btn b; b.label = TR("送出", "Send"); b.font = &F_S; b.fg = C_ACCENT; b.border = C_ACCENT; button(273, y3, 46, kh, b, tk_send); }
  }

  void go_term() {
    term_from_home = ui.on_status_screen();
    term_show_status = false;
    term_open = true;
    term_scroll = 0;
    ui.goto_screen(term_screen);
  }

  void term_close() { term_open = false; }

  void term_capture(const uint8_t c, const bool wifi_only) {
    if (!term_open) return;
    if (wifi_only && c != '\n' && c != '\r') term_line_wifi = true;
    term_put(c);
  }

} // namespace qqs

// v3.4.7 (GPT R6 F28): X and Y let go after 6 minutes without a move (DEFAULT_STEPPER_DEACTIVE_TIME). On a delta those are two
// towers: the nozzle sinks, all_axes_homed() stays true and the next point is measured from a wrong position. No time limit
// while someone works at the nozzle: paper steps (calibration, mesh, probe height, rough Z0), a probe job (it also waits
// for the probe to be fitted / taken off) and the first-layer page. M84 still lets go.
bool qqs_hold_motors() { return qqs::cal_active || qqs::pj.running || qqs::zoff_open(); }

void qqs_term_putc(const uint8_t c, const bool wifi_only) { qqs::term_capture(c, wifi_only); }

#endif // QQS_UI
