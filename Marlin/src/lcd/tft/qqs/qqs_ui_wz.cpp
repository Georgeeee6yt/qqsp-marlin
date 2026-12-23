/**
 * QQS-Pro v3.3.0 — tuning wizard (調校精靈, George 2026-12-16; plan in the project doc
 * "QQ-S Pro 設定頁重整與後續版本計畫").
 *
 * A checklist that sends the user through the existing pages in order and comes back after each one:
 *   endstop consistency (a red tower stops it) -> hotend PID -> bed PID (skippable, not on a new machine) ->
 *   A probe:  Probe Height (the only step with the tap on the probe) -> Delta cal + mesh (one-tap job, the gate
 *             without the tap: qqs_wz_notap)
 *   B paper:  rough Z0 (moves H, so the manual calibration's Z5 travel / Z1.5 drop are not in the bed) ->
 *             manual calibration -> manual mesh (skippable)
 *   -> first-layer check (skippable) -> E-steps (new machines only).
 * A step is done when its page saves (each page calls wz_event); the wizard page comes back 1.5 s later
 * (wz_poll). Leaving a page by its back button lands here too (go_settings / go_calib / go_checks ask wz_back).
 * No resume after leaving the wizard: every finished step was saved by its own page.
 * New machine (wz_is_new): no mesh and both PIDs still the compile-time defaults (George): offered once at
 * power-up (qqs_settings.wz_asked), bed PID required, E-steps added.
 */
#include "../../../inc/MarlinConfig.h"

#if ENABLED(QQS_UI)

#include "qqs_ui_priv.h"
#include "qqs_tools.h"
#include "qqs_settings.h"
#include "../tft.h"
#include "../touch.h"
#include "../../../module/temperature.h"
#include "../../../module/settings.h"
#include "../../../gcode/queue.h"
#include "../../../module/planner.h"
#include "../../../feature/bedlevel/bedlevel.h"

namespace qqs {

  void wz_go_heights();                       // qqs_ui_probe.cpp
  void wz_go_auto();
  void wz_go_extruder();                      // qqs_ui_tools.cpp

  enum : uint8_t { ST_TODO, ST_DONE, ST_SKIP, ST_FAIL };

  static struct {
    bool active = false, newu = false, path_a = true;
    uint8_t seq[S_COUNT], st[S_COUNT], n = 0, cur = 0;
    millis_t ret_ms = 0, exit_ms = 0;
    bool pend = false; uint8_t save0 = 0;      // a save is on its way; qqs_save_seq before it
  } wz;

  static const char *step_name(const uint8_t s) {
    switch (s) {
      case S_REP:   return TR("限位一致性", "Endstop consistency");
      case S_PIDH:  return TR("噴頭 PID", "Hotend PID");
      case S_PIDB:  return TR("熱床 PID", "Bed PID");
      case S_PH:    return TR("探頭高度", "Probe height");
      case S_AUTO:  return TR("Delta 校準＋網格", "Delta cal + mesh");
      case S_Z0:    return TR("粗抓 Z0", "Rough Z0");
      case S_CAL:   return TR("手動校準", "Manual cal");
      case S_MM:    return TR("手動網格", "Manual mesh");
      case S_FIRST: return TR("第一層確認", "First layer");
      default:      return TR("E 步數", "E-steps");
    }
  }
  static const char *step_hint(const uint8_t s) {
    switch (s) {
      case S_REP:   return TR("按「開始」測三塔，做完會回到這裡", "Tap Start; comes back when done.");
      case S_PIDH:
      case S_PIDB:  return TR("會自動開始調校，完成後按「存檔」", "Starts by itself; tap Save when done.");
      case S_PH:    return TR("照畫面量探頭高度，最後按「存檔」", "Follow the steps, then Save.");
      case S_AUTO:  return TR("依提示裝上探頭（不用按），最後按「存檔」", "Fit the probe when asked, then Save.");
      case S_Z0:    return TR("用紙片在中心找到床面", "Find the bed at the center with paper.");
      case S_CAL:   return TR("量完所有點，按「套用並存檔」", "Measure every point, then save.");
      case S_MM:    return TR("量完 49 點，回網格頁按「存檔」", "Measure 49 points, then Save.");
      case S_FIRST: return TR("中心用紙片確認，需要時調整後存檔", "Check at center; save if you change it.");
      default:      return TR("做 100 mm 擠出測試，改好後存檔", "Run the 100 mm test, then Save.");
    }
  }
  static bool skippable(const uint8_t s) {
    return s == S_MM || s == S_FIRST || (s == S_PIDB && !wz.newu);
  }

  // New machine: no mesh and both PIDs still at the build defaults (a fresh flash or Restore defaults)
  static bool near(const float a, const float b) { return ABS(a - b) < 0.01f; }
  bool wz_is_new() {
    if (TERN0(HAS_LEVELING, bedlevel.has_mesh())) return false;
    #if ENABLED(PIDTEMP)
      const auto &h = thermalManager.temp_hotend[0].pid;
      if (!near(h.p(), DEFAULT_Kp) || !near(h.i(), DEFAULT_Ki) || !near(h.d(), DEFAULT_Kd)) return false;
    #endif
    #if ENABLED(PIDTEMPBED)
      const auto &b = thermalManager.temp_bed.pid;
      if (!near(b.p(), DEFAULT_bedKp) || !near(b.i(), DEFAULT_bedKi) || !near(b.d(), DEFAULT_bedKd)) return false;
    #endif
    return true;
  }

  static void wz_screen();
  static void wz_end_screen();
  static void wz_z0_screen();

  static void first_todo() {
    wz.cur = wz.n;
    for (uint8_t i = 0; i < wz.n; i++) if (wz.st[i] == ST_TODO || wz.st[i] == ST_FAIL) { wz.cur = i; break; }
  }

  static void wz_exit() {
    wz.active = wz.pend = false; wz.ret_ms = 0;
    qqs_wz_notap = false;
    go_settings();
  }

  // ---- Called by the pages ----
  // A page finished its job and saved (or the endstop test ended): if it is the current step, mark it and come back.
  // v3.4.6 (GPT R2 F10): "saved" was only queued at this point: the step is done once M500 says so (wz_poll)
  static void wz_mark(const bool ok) {
    wz.st[wz.cur] = ok ? ST_DONE : ST_FAIL;
    if (ok) first_todo();
  }
  void wz_event(const uint8_t step, const bool ok) {
    if (!wz.active || wz.cur >= wz.n || wz.seq[wz.cur] != step) return;
    wz.pend = ok && step != S_REP;             // the endstop test saves nothing
    wz.save0 = qqs_save_seq;
    if (!wz.pend) wz_mark(ok);
    wz.ret_ms = millis() + 1500;               // let the page show its "saved" first
  }
  // Back from a page (to Settings / Calibrate / Checks) while the wizard runs: back to the list instead
  bool wz_back() {
    if (!wz.active) return false;
    if (!wz.pend) wz.ret_ms = 0;
    ui.goto_screen(wz_screen);
    return true;
  }
  bool wz_running() { return wz.active; }
  void wz_poll() {
    if (!wz.active || !wz.ret_ms || PENDING(millis(), wz.ret_ms)) return;
    if (pj.running || wait_for_user || queue.has_commands_queued() || planner.has_blocks_queued()) return;
    wz.ret_ms = 0;
    if (wz.pend) { wz.pend = false; wz_mark(qqs_save_seq != wz.save0 && qqs_save_ok); }
    ui.goto_screen(wz.cur >= wz.n ? wz_end_screen : wz_screen);
  }

  // ---- Start a step ----
  static float z0_z = 10;
  static void start_step() {
    if (wz.cur >= wz.n || wz.pend) return;
    wz.exit_ms = 0;
    switch (wz.seq[wz.cur]) {
      case S_REP:   go_endstop_rep(); break;
      case S_PIDH:  go_pid_run(false); break;   // v3.3.3 (George): no second pick on the PID page
      case S_PIDB:  go_pid_run(true); break;
      case S_PH:    wz_go_heights(); break;
      case S_AUTO:  qqs_wz_notap = true; wz_go_auto(); break;
      case S_Z0:
        // Calibration frame and home, straight down the middle to Z30 at travel speed, then Z10 slowly
        if (!run("M2006 S1 T30\nM2006 F Z10")) return;   // v3.3.1: was G0 Z30 F3000 (relative under G91)
        z0_z = 10;
        ui.goto_screen(wz_z0_screen);
        break;
      case S_CAL:   go_cal(); break;
      case S_MM:    go_mm(); break;
      case S_FIRST: go_zoff(); break;
      default:      wz_go_extruder(); break;
    }
  }
  static void skip_step() {
    if (wz.cur >= wz.n || wz.pend || !skippable(wz.seq[wz.cur])) return;
    wz.st[wz.cur] = ST_SKIP;
    first_todo();
    if (wz.cur >= wz.n) ui.goto_screen(wz_end_screen); else redraw();
  }
  static void wz_back_btn() {
    // two taps within 3 s: leaving drops the list (finished steps are saved already)
    if (wz.exit_ms && PENDING(millis(), wz.exit_ms + 3000)) { wz_exit(); return; }
    wz.exit_ms = millis(); redraw();
  }

  // ---- The list ----
  static void wz_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 1000)) return;
    touch.clear();
    header(TR("調校精靈", "Tuning Wizard"), wz_back_btn);
    canvas(0, HEADER_H, TFT_WIDTH, 144, C_BG);

    if (wz.cur < wz.n && wz.st[wz.cur] == ST_FAIL && wz.seq[wz.cur] == S_REP) {
      text_c(0, 14, TFT_WIDTH, F_M, C_STOP, C_BG, TR("限位一致性沒有通過", "Endstop consistency failed"));
      text_c(0, 46, TFT_WIDTH, F_S, C_TEXT, C_BG, TR("某軸開關狀態不穩，", "A tower's switch is not steady:"));
      text_c(0, 64, TFT_WIDTH, F_S, C_TEXT, C_BG, TR("建議排查開關或傳動系統。", "check its switch and drive."));
      Btn a; a.icon = &qqs_i28_restore; a.label = TR("再測一次", "Test again"); button(4, 180, 154, 56, a, start_step);
      Btn q; q.label = TR("離開精靈", "Leave"); q.fg = C_STOP; q.border = C_STOP; button(162, 180, 154, 56, q, wz_exit);
      return;
    }

    for (uint8_t i = 0; i < wz.n; i++) {
      const int16_t y = 2 + i * 17;
      const bool now = i == wz.cur;
      const uint8_t st = wz.st[i];
      const uint16_t c = st == ST_DONE ? C_OK : st == ST_SKIP ? C_DIM : now ? C_ACCENT : C_MUTED;
      char v[40];
      sprintf_P(v, PSTR("%u. %s"), i + 1, step_name(wz.seq[i]));   // drawn with F_S
      text(10, y, F_S, c, C_BG, v);
      const char *m = st == ST_DONE ? TR("完成", "Done") : st == ST_SKIP ? TR("略過", "Skipped")
                    : st == ST_FAIL ? TR("失敗", "Failed")
                    : now ? TR("這一步", "This step") : (skippable(wz.seq[i]) ? TR("可略過", "Optional") : nullptr);
      if (m) text_r(310, y, F_S, c, C_BG, m);
    }
    if (wz.exit_ms && PENDING(millis(), wz.exit_ms + 3000))
      text_c(0, 2 + wz.n * 17 + 2, TFT_WIDTH, F_S, C_WARN, C_BG, TR("再按一次「返回」離開精靈", "Tap Back again to leave"));
    else if (wz.cur < wz.n)
      text_c(0, 2 + wz.n * 17 + 2, TFT_WIDTH, F_S, C_TEXT, C_BG, step_hint(wz.seq[wz.cur]));

    const bool can_skip = !wz.pend && wz.cur < wz.n && skippable(wz.seq[wz.cur]);
    Btn s; s.icon = &qqs_i28_player_play; s.label = TR("開始這一步", "Start"); s.fg = C_ACCENT; s.border = C_ACCENT;
    s.enabled = !job_active() && !wz.pend;       // GPT R3 F10: a save still on its way belongs to this step
    if (can_skip) {
      Btn k; k.label = TR("略過", "Skip"); button(4, 180, 100, 56, k, skip_step);
      button(108, 180, 208, 56, s, start_step);
    }
    else button(4, 180, 312, 56, s, start_step);
  }

  // ---- Intro: path and what it takes ----
  static void build(const bool a) {
    wz.path_a = a; wz.n = 0;
    wz.seq[wz.n++] = S_REP; wz.seq[wz.n++] = S_PIDH; wz.seq[wz.n++] = S_PIDB;
    if (a) { wz.seq[wz.n++] = S_PH; wz.seq[wz.n++] = S_AUTO; }
    else   { wz.seq[wz.n++] = S_Z0; wz.seq[wz.n++] = S_CAL; wz.seq[wz.n++] = S_MM; }
    wz.seq[wz.n++] = S_FIRST;
    if (wz.newu) wz.seq[wz.n++] = S_ESTEP;
    for (uint8_t i = 0; i < wz.n; i++) wz.st[i] = ST_TODO;
    wz.cur = 0; wz.ret_ms = wz.exit_ms = 0; wz.active = true;
    ui.goto_screen(wz_screen);
  }
  static void go_path_a() { build(true); }
  static void go_path_b() { build(false); }

  static void wz_intro_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 60000)) return;
    touch.clear();
    header(TR("調校精靈", "Tuning Wizard"), go_settings);
    canvas(0, HEADER_H, TFT_WIDTH, 144, C_BG);
    text(10, 4,  F_S, C_TEXT, C_BG, TR("依序做完檢測和校準，約 1 小時，", "Checks and calibrates step by step,"));
    text(10, 22, F_S, C_TEXT, C_BG, TR("過程中要在旁邊操作。", "about an hour; stay by the printer."));
    text(10, 40, F_S, C_TEXT, C_BG, TR("每一步完成就存檔；中途離開不會記住進度。", "Each step saves when done; no resume."));
    text(10, 58, F_S, C_MUTED, C_BG, TR("準備：紙片；自動路線另要探頭。", "Have paper (and the probe for Auto)."));
    if (wz.newu) text(10, 80, F_S, C_WARN, C_BG, TR("新機器：熱床 PID 和 E 步數也要做。", "New machine: bed PID and E-steps too."));
    text(10, 106, F_M, C_TEXT, C_BG, TR("選一條路線開始", "Pick a way to start"));
    Btn a; a.icon = &qqs_i28_player_play; a.label = TR("自動（探頭）", "Auto (probe)"); a.fg = C_ACCENT; a.border = C_ACCENT;
    a.enabled = qqs_settings.probe_installed && !job_active();
    if (!qqs_settings.probe_installed) { a.icon = nullptr; a.sub = TR("沒有探頭", "No probe"); }
    button(4, 180, 154, 56, a, go_path_a);
    Btn b; b.icon = &qqs_i28_player_play; b.label = TR("手動（紙片）", "Manual (paper)"); b.enabled = !job_active();
    button(162, 180, 154, 56, b, go_path_b);
  }

  void go_wz() {
    if (job_active()) { ui.set_status(TR("列印中不能調校", "Not while printing")); redraw(); return; }
    wz.newu = wz_is_new();
    if (wz.active) { ui.goto_screen(wz_screen); return; }
    ui.goto_screen(wz_intro_screen);
  }

  // ---- The end ----
  static void wz_finish() { wz.active = false; wz.ret_ms = 0; qqs_wz_notap = false; ui.return_to_status(); }
  static void wz_end_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 60000)) return;
    touch.clear();
    header(TR("調校精靈", "Tuning Wizard"), wz_finish);
    canvas(0, HEADER_H, TFT_WIDTH, 144, C_BG);
    text_c(0, 20, TFT_WIDTH, F_M, C_OK, C_BG, TR("調校完成", "Tuning done"));
    uint8_t d = 0, k = 0;
    for (uint8_t i = 0; i < wz.n; i++) { if (wz.st[i] == ST_DONE) d++; else if (wz.st[i] == ST_SKIP) k++; }
    char v[40];
    sprintf_P(v, TR("完成 %u 步，略過 %u 步", "%u done, %u skipped"), d, k);   // drawn with F_S
    text_c(0, 56, TFT_WIDTH, F_S, C_TEXT, C_BG, v);
    text_c(0, 80, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("每一步都已存檔，可以開始列印了。", "Every step is saved. Ready to print."));
    Btn b; b.icon = &qqs_i28_check; b.label = TR("完成", "Done"); b.fg = C_OK; b.border = C_OK;
    button(4, 180, 312, 56, b, wz_finish);
  }

  // ---- Path B, step 0: rough Z0 (moves H) ----
  static void z0_move(const float d) {
    char cmd[32], a[16];
    const float z = constrain(z0_z + d, -40.0f, 30.0f);
    sprintf_P(cmd, PSTR("M2006 F Z%s"), f2(a, z));
    if (run(cmd)) z0_z = z;
    redraw();
  }
  static void z0_m1()   { z0_move(-1); }
  static void z0_m01()  { z0_move(-0.1f); }
  static void z0_m002() { z0_move(-0.02f); }
  static void z0_p002() { z0_move(0.02f); }
  static void z0_p01()  { z0_move(0.1f); }
  static void z0_p1()   { z0_move(1); }
  static void z0_done() {
    if (!run("M2006 Q\nM2006 S0\nM500")) return;
    wz_event(S_Z0, true);
    redraw();
  }
  static void z0_back() { if (run("M2006 S0")) ui.goto_screen(wz_screen); }

  static void wz_z0_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 1000)) return;
    touch.clear();
    header(TR("粗抓 Z0", "Rough Z0"), z0_back);
    canvas(0, HEADER_H, TFT_WIDTH, 92, C_BG);
    text(10, 4,  F_S, C_TEXT, C_BG, TR("噴嘴在中心，紙片放在噴嘴下。", "Nozzle at the center, paper under it."));
    text(10, 22, F_S, C_TEXT, C_BG, TR("往下調到紙片剛好有一點阻力。", "Go down until the paper just drags."));
    char v[32], a[16];
    sprintf_P(v, PSTR("Z %s"), f2(a, z0_z));   // drawn with F_L
    text_c(0, 46, TFT_WIDTH, F_L, C_ACCENT, C_BG, v);
    const bool busy = queue.has_commands_queued() || planner.has_blocks_queued();
    struct { const char *l; screenFunc_t cb; } k[6] = { { "-1", z0_m1 }, { "-0.1", z0_m01 }, { "-0.02", z0_m002 },
                                                        { "+0.02", z0_p002 }, { "+0.1", z0_p01 }, { "+1", z0_p1 } };
    for (uint8_t i = 0; i < 6; i++) { Btn b; b.label = k[i].l; b.enabled = !busy; button(4 + i * 52, 128, 48, 46, b, k[i].cb); }
    Btn d; d.icon = &qqs_i28_check; d.label = TR("這裡有阻力", "Paper drags here"); d.fg = C_OK; d.border = C_OK; d.enabled = !busy;
    button(4, 180, 312, 56, d, z0_done);
  }

  // ---- Power-up offer on a new machine (once: qqs_settings.wz_asked) ----
  static void ask_later() { qqs_settings.wz_asked = 1; settings.save(); ui.return_to_status(); }
  static void ask_start() { qqs_settings.wz_asked = 1; settings.save(); go_wz(); }
  static void wz_ask_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 60000)) return;
    touch.clear();
    header(TR("調校精靈", "Tuning Wizard"), nullptr);
    canvas(0, HEADER_H, TFT_WIDTH, 144, C_BG);
    text_c(0, 20, TFT_WIDTH, F_M, C_TEXT, C_BG, TR("這台看起來是新刷好的機器", "This looks like a fresh install"));
    text_c(0, 56, TFT_WIDTH, F_S, C_TEXT, C_BG, TR("建議先跑一次調校精靈（約 1 小時），", "Run the tuning wizard first (about an hour)"));
    text_c(0, 74, TFT_WIDTH, F_S, C_TEXT, C_BG, TR("PID、校準、網格、E 步數都還是預設值。", "PID, calibration, mesh, E-steps are defaults."));
    text_c(0, 100, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("之後也可以從「設定」開啟。", "Also in Settings, any time."));
    Btn l; l.label = TR("之後", "Later"); button(4, 180, 154, 56, l, ask_later);
    Btn s; s.icon = &qqs_i28_wand; s.label = TR("開始", "Start"); s.fg = C_ACCENT; s.border = C_ACCENT; button(162, 180, 154, 56, s, ask_start);
  }
  bool wz_boot() {
    if (qqs_settings.wz_asked || !wz_is_new()) return false;
    ui.goto_screen(wz_ask_screen);
    return true;
  }

} // qqs

#endif // QQS_UI
