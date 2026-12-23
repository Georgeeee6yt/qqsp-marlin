/**
 * QQS-Pro v3.3 UI — probe tools: probe check, probe height (M851 Z), repeatability, delta auto
 * calibration (G33) and the bilinear mesh (G29). The work runs as M2007 (qqs_tools.cpp); these screens
 * start it, follow qqs::pj and show the results. Text only for now (room left for pictures later).
 *
 * The probe is FIX_MOUNTED with PAUSE_BEFORE_DEPLOY_STOW: G30 / G33 / G29 stop and ask to put it on /
 * take it off; the QQS wait screen (qqs_ui_sys.cpp) shows that and comes back here afterwards.
 */
#include "../../../inc/MarlinConfig.h"

#if ENABLED(QQS_UI)

#include "qqs_ui_priv.h"
#include "qqs_tools.h"
#include "../../../gcode/parser.h"
#include "qqs_settings.h"
#include "../tft.h"
#include "../touch.h"
#include "../../../module/probe.h"
#include "../../../module/planner.h"
#include "../../../module/delta.h"
#include "../../../feature/bedlevel/bedlevel.h"
#include "../../../gcode/queue.h"
#include "../../../module/temperature.h"

namespace qqs {

  void go_toggles();
  void go_mesh();
  void go_probe();
  void job_screen();

  static bool prb_seen = false;          // the probe was seen triggering since the hub opened
  static millis_t job_ms = 0;            // when the UI started the current M2007

  // "+0.123" / "-0.050" (3 decimals)
  static char *f3s(char *o, const float v) {
    long u = lroundf(v * 1000.0f);
    const char sg = u < 0 ? '-' : '+';
    u = labs(u);
    sprintf_P(o, PSTR("%c%ld.%03ld"), sg, u / 1000, u % 1000);
    return o;
  }
  // "+0.05" for the mesh cells
  static char *f2s(char *o, const float v) {
    long u = lroundf(v * 100.0f);
    const char sg = u < 0 ? '-' : '+';
    u = labs(u);
    sprintf_P(o, PSTR("%c%ld.%02ld"), sg, u / 100, u % 100);
    return o;
  }

  // The probe goes on a cold nozzle only (George's probe sits over the nozzle and against the heater block):
  // above this the probe tap is not taken, the start buttons stay locked and the hotend may not heat.
  #define PROBE_MAX_NOZZLE 50
  #define GATE_N 5                       // probes of the gate (qqs_tools.cpp GATE_PROBES)
  static bool nozzle_cool() { return thermalManager.degHotend(0) < PROBE_MAX_NOZZLE; }
  static bool cool_fan = false;          // the part fan was turned on here to cool the nozzle
  // Cooling on entry: hotend off, part fan full until cool. True when the cool / hot state changed.
  static bool cool_tick() {
    static bool last = true;
    const bool c = nozzle_cool();
    if (c && cool_fan) { cool_fan = false; thermalManager.set_fan_speed(0, 0); }
    if (c == last) return false;
    last = c;
    return true;
  }
  static void cool_start() {
    thermalManager.setTargetHotend(0, 0);
    if (!nozzle_cool()) { cool_fan = true; thermalManager.set_fan_speed(0, 255); }
    cool_tick();
  }
  static void hot_line(const int16_t y) {   // nozzle temperature warning line on the hub and the intros
    char v[56];
    sprintf_P(v, TR("噴嘴 %d°C：降到 %d°C 以下才能裝探頭", "Nozzle %d°C: cool below %d°C to fit the probe"), int(thermalManager.degHotend(0) + 0.5f), PROBE_MAX_NOZZLE);   // drawn with F_S
    text(10, y, F_S, C_WARN, C_BG, v);
  }

  static bool probe_now() { return PROBE_TRIGGERED(); }
  // Unlock on an untriggered -> triggered EDGE: a normally-closed probe that is not plugged in reads
  // "triggered" all the time and must not unlock anything. prb_last starts at the state found on entry.
  static bool prb_last = false, prb_fresh = true;
  static bool probe_poll() {
    const bool now = qqs_settings.probe_installed && probe_now();
    if (prb_fresh) { prb_fresh = false; prb_last = now; return true; }
    if (now == prb_last) return false;
    if (now && nozzle_cool()) prb_seen = true;   // a tap on a hot nozzle does not count
    prb_last = now;
    return true;
  }
  // Since v3.2.18 every job asks for the probe itself (the gate in M2007): no tap on the hub needed.
  static bool can_start() { return qqs_settings.probe_installed && nozzle_cool() && !job_active() && !pj.running; }

  static bool m48_ser = false;                 // v3.4.0: this probe consistency job came from M48
  static bool me_for_dg = false;               // v3.4.0: this G29 was started from the drive check page
  static bool job_start(const char kind, const char *cmd) {
    if (!can_start()) return false;
    pj.done = false; pj.kind = kind;
    if (!run(cmd)) return false;
    job_ms = millis();
    mp.nx = 0;                            // the map waits for this job's G29
    ui.goto_screen(job_screen);
    return true;
  }

  // =========================================================================
  // Running (shared): progress until M2007 is done, then its result page
  // =========================================================================

  static void ph_paper_screen();
  static void gate_fail_screen();
  static void rp_result_screen();
  static void dc_result_screen();
  static void ph_fail_screen();
  static void au_result_screen();
  static float ph_z = 1.0f;

  static const char *job_title() {
    switch (pj.kind) {
      case 'P': return TR("探頭高度", "Probe Z");
      case 'R': return TR("探頭一致性", "Probe Consistency");
      case 'C': return TR("Delta 自動校準", "Delta Auto Cal");
      case 'A': return TR("一鍵校準＋網格", "One-Tap Cal + Mesh");
      default:  return TR("自動網格", "Mesh");
    }
  }

  static void job_noback() { ui.set_status(TR("量測中不能離開", "Can't leave while probing")); redraw(); }

  static void au_cancel() { if (!pj.running) return; pj.abort = true; ui.set_status(TR("取消中…", "Cancelling…")); }
  static void gate_go()   { pj.answer = 1; }
  static void gate_stop() { pj.answer = 2; }

  // ---- Picture layout while measuring: animation left, map / stages / time right, text below ----
  constexpr int16_t JA_Y = HEADER_H + 4,          // animation and right panel (160 x 120 each)
                    JL_Y = JA_Y + 122,            // main line (F_L)
                    JT_Y = JL_Y + 32,             // time line (F_M)
                    JH_Y = JT_Y + 26;             // hint (F_S)

  static Anim2 pa;                                // the sextant girl
  static uint16_t pa_n = 0;                       // qqs_probe_n already answered with a "sight"
  static int8_t pa_seq = -1;                      // position in the sight sequence, -1 = idle
  static uint8_t pa_tick = 0;

  static bool job_pic() { return pj.stage != ProbeJob::AS_HEAT && pj.stage != ProbeJob::AS_WAIT && pj.stage != ProbeJob::AS_COUNT && pj.stage != ProbeJob::AS_ASK; }
  static bool job_mesh() { return mp.nx && (pj.kind == 'M' || (pj.kind == 'A' && pj.stage == ProbeJob::AS_G29)); }

  static void mmss(char *o, const uint32_t s) { sprintf_P(o, PSTR("%lu:%02lu"), (unsigned long)(s / 60) % 1000, (unsigned long)(s % 60)); }

  // Main line (F_L)
  static void job_line(char *v) {
    const char *m = ui.status_message;
    if (job_mesh()) {
      const uint8_t k = _MIN(mp.n_done + 1, mp.total);
      sprintf_P(v, TR("網格第 %u/%u 點", "Mesh point %u/%u"), k, mp.total);   // drawn with F_L
      return;
    }
    // v3.2.40: after "Stop" / "Cancel" the job homes before it ends: say so, not the next step it will not do
    if (pj.gate != ProbeJob::GATE_OK) { strcpy_P(v, TR("已停止，歸零中…", "Stopped, homing…")); return; }   // drawn with F_L
    // v3.2.45: G33 / G29 run to their end; the cancel takes effect then
    if (pj.abort) { strcpy_P(v, TR("取消中：量完這一步就停", "Cancelling after this step")); return; }   // drawn with F_L
    if (pj.stage == ProbeJob::AS_HOME) { strcpy_P(v, TR("歸零、下降 20 mm…", "Homing, down 20 mm…")); return; }   // drawn with F_L
    if (pj.stage == ProbeJob::AS_CHECK) { sprintf_P(v, TR("確認探頭 第 %u/%u 次", "Probe check %u/%u"), _MIN(pj.i + 1, GATE_N), GATE_N); return; }   // drawn with F_L
    if (pj.kind == 'A') {
      switch (pj.stage) {
        case ProbeJob::AS_G33:
          if (!strncmp_P(m, PSTR("Iteration"), 9)) sprintf_P(v, TR("校準第 %d 輪", "Cal round %d"), atoi(m + 11));   // drawn with F_L
          else strcpy_P(v, TR("Delta 校準中…", "Delta cal…"));   // drawn with F_L
          break;
        case ProbeJob::AS_G29: strcpy_P(v, TR("網格：歸零中…", "Mesh: homing…")); break;   // drawn with F_L
        default: strcpy_P(v, TR("收尾中…", "Finishing…"));   // drawn with F_L
      }
      return;
    }
    switch (pj.kind) {
      case 'R': sprintf_P(v, TR("量第 %u/%u 次", "Probe %u/%u"), pj.i + (pj.running ? 1 : 0), pj.n ? pj.n : 10); break;   // drawn with F_L
      case 'P': strcpy_P(v, pj.running ? TR("量中心高度…", "Center height…") : TR("準備中…", "Preparing…")); break;   // drawn with F_L
      case 'C':
        if (!strncmp_P(m, PSTR("Iteration"), 9)) sprintf_P(v, TR("第 %d 輪", "Round %d"), atoi(m + 11));   // drawn with F_L
        else strcpy_P(v, TR("量測中…", "Probing…"));   // drawn with F_L
        break;
      default: strcpy_P(v, TR("歸零中…", "Homing…"));   // drawn with F_L
    }
  }

  // Time line (F_M): elapsed, and for the mesh an estimate of what is left
  static void job_time(char *v) {
    char a[12], b[12];
    mmss(a, (millis() - job_ms) / 1000);
    if (job_mesh() && mp.n_done >= 3 && mp.total > mp.n_done) {
      const uint32_t per = (mp.t_last - mp.t_first) / (mp.n_done - 1);
      mmss(b, per * (mp.total - mp.n_done) / 1000);
      sprintf_P(v, TR("已經 %s　還要約 %s", "%s gone  ~%s left"), a, b);   // drawn with F_M
    }
    else sprintf_P(v, TR("已經 %s", "%s gone"), a);   // drawn with F_M
  }

  // Right panel: the probing map (G29), the steps of the one-go flow, or the elapsed time
  static void job_panel(const bool blink) {
    constexpr int16_t PX = 160, PW = 160, PH = 120;
    canvas(PX, JA_Y, PW, PH, C_BG);
    // v3.2.45 (George): after Cancel the step list went all green ("done"), which read as if the job had finished
    // and saved. Cancelled: no list / map, just what will happen.
    if (pj.abort) {
      text_c(0, 30, PW, F_M, C_WARN, C_BG, TR("已取消", "Cancelled"));
      text_c(0, 58, PW, F_S, C_MUTED, C_BG, pj.kind == 'P' || pj.kind == 'R' ? TR("什麼都沒改。", "Nothing changed.") : TR("會讀回存檔的值", "Saved values reload"));
      return;
    }
    if (job_mesh()) {
      const uint8_t nx = mp.nx, ny = mp.ny;
      const int16_t pitch = _MIN(102 / _MAX(nx - 1, 1), 102 / _MAX(ny - 1, 1), 14), d = pitch / 2,
                    x0 = (PW - (nx - 1) * pitch - d) / 2, y0 = (PH - (ny - 1) * pitch - d) / 2;
      for (uint8_t j = 0; j < ny; j++) for (uint8_t i = 0; i < nx; i++) {
        if (!mp.reachable(i, j)) continue;
        const bool here = i == mp.ix && j == mp.iy;
        const uint16_t c = here ? (blink ? C_TEXT : C_ACCENT) : mp.is_done(i, j) ? C_ACCENT : C_DIM;
        const int16_t x = x0 + i * pitch, y = y0 + (ny - 1 - j) * pitch;   // back of the bed at the top
        fill(x, y, d, d, c);
        if (here) { fill(x - 2, y - 2, d + 4, 1, C_TEXT); fill(x - 2, y + d + 1, d + 4, 1, C_TEXT); fill(x - 2, y - 2, 1, d + 4, C_TEXT); fill(x + d + 1, y - 2, 1, d + 4, C_TEXT); }
      }
      return;
    }
    if (pj.kind == 'A') {
      const char * const st[] = { TR("歸零", "Home"), TR("確認探頭", "Probe check"), TR("Delta 校準", "Delta cal"), TR("網格", "Mesh"), TR("取下探頭", "Remove probe") };   // drawn with F_M
      const uint8_t k = pj.stage <= ProbeJob::AS_COUNT ? 0 : pj.stage <= ProbeJob::AS_ASK ? 1 : pj.stage - ProbeJob::AS_ASK + 1;   // 2 G33, 3 G29, 4 stow, 5 done
      for (uint8_t i = 0; i < 5; i++) {
        const uint16_t c = i < k ? C_OK : i == k ? C_ACCENT : C_DIM;
        fill(14, 8 + i * 22 + 7, 6, 6, c);
        text(28, i * 22 + 2, F_M, c, C_BG, st[i]);
      }
      return;
    }
    char v[12];
    mmss(v, (millis() - job_ms) / 1000);
    text_c(0, 24, PW, F_S, C_MUTED, C_BG, TR("已經", "Elapsed"));
    text_c(0, 44, PW, F_XL, C_TEXT, C_BG, v);
  }

  static void job_lines() {
    char v[48];
    canvas(0, JL_Y, TFT_WIDTH, 30, C_BG);
    job_line(v); text_c(0, 0, TFT_WIDTH, F_L, C_TEXT, C_BG, v);
    canvas(0, JT_Y, TFT_WIDTH, 24, C_BG);
    if (job_mesh() || pj.kind == 'A') { job_time(v); text_c(0, 0, TFT_WIDTH, F_M, C_MUTED, C_BG, v); }
  }

  static bool probe_pages();
  // From tft_idle: the animation every 125 ms, panel and text once a second
  void probe_anim_idle() {
    static millis_t next_ms = 0, sec_ms = 0;
    // v3.2.29: the cooling fan kept running after leaving the probe pages (cool_tick only ran on them).
    // Off once the nozzle is cool, or at once when something else wants the hotend hot or a print runs.
    if (cool_fan && !probe_pages() && (nozzle_cool() || thermalManager.degTargetHotend(0) > 0 || printingIsActive())) {
      cool_fan = false; thermalManager.set_fan_speed(0, 0);
    }
    if (ui.currentScreen != job_screen || !job_pic() || !pa.a || !tft.queue.is_empty()) return;
    const millis_t now = millis();
    if (ELAPSED(now, sec_ms)) {               // map (current point blinks), main line, time
      sec_ms = now + 500;
      job_panel((now / 500) & 1);
      job_lines();
      return;                                 // one batch per call: the queue empties in between
    }
    if (PENDING(now, next_ms) || qqs_settings.anim_off) return;
    next_ms = now + 125;
    pa_tick++;
    // Each probe: lift the sextant, wink through it (the big star flashes), lower it
    static const uint8_t seq_arms[] = { 1, 2, 3, 4, 4, 4, 4, 4, 4, 4, 4, 3, 2, 1 },
                         seq_star[] = { 0, 0, 0, 0, 2, 3, 3, 2, 0, 0, 0, 0, 0, 0 };
    if (qqs_probe_n != pa_n) { pa_n = qqs_probe_n; if (pa_seq < 0) pa_seq = 0; }
    if (pa_seq >= 0) {
      pa.set(QQS_A2_G29_ARMS, seq_arms[pa_seq]); pa.set(QQS_A2_G29_STAR, seq_star[pa_seq]);
      if (++pa_seq >= int8_t(COUNT(seq_arms))) pa_seq = -1;
    }
    else {
      pa.set(QQS_A2_G29_ARMS, 0);
      pa.set(QQS_A2_G29_STAR, (pa_tick & 15) == 0 ? 1 : 0);   // a small twinkle now and then
    }
    static const uint8_t sway[] = { 1, 2, 1, 0 };
    pa.set(QQS_A2_G29_AHOGE, sway[(pa_tick / 3) & 3]);
    pa.step();
  }

  void job_screen() {
    static millis_t next_ms = 0;
    static uint16_t sig = 0xFFFF;
    static bool force = true;
    ui.defer_status_screen();
    {                                         // stage / countdown / cancel / heat-soak changes redraw at once
      const uint16_t s = (uint16_t(pj.stage) << 8) | pj.count | (pj.abort ? 0x80 : 0) | (pj.soak_s ? 0x40 : 0);
      if (s != sig) { sig = s; force = true; redraw(); }
    }
    if (pj.done && !pj.running) {             // finished: go to its result
      if (pj.gate == ProbeJob::GATE_FAIL) { ui.goto_screen(gate_fail_screen); return; }
      if (pj.gate != ProbeJob::GATE_OK && m48_ser) { m48_ser = false; SERIAL_ECHOLNPGM("M48 cancelled"); }
      if (pj.gate != ProbeJob::GATE_OK) { ui.set_status(pj.gate == ProbeJob::GATE_STOP ? TR("已停止", "Stopped") : TR("已取消", "Cancelled")); go_probe(); return; }
      // v3.2.45: cancelled during the work: the saved values were read back (M2007 C / M / A)
      if (pj.abort && (pj.kind == 'C' || pj.kind == 'M' || pj.kind == 'A')) {
        ui.set_status(TR("已取消，已讀回存檔的值", "Cancelled, saved values reloaded"));
        if (pj.kind == 'M') { mesh_note(TR("已取消，已讀回存檔的值", "Cancelled, saved values reloaded")); if (me_for_dg) { me_for_dg = false; go_dg(); } else go_mesh(); }
        else go_probe();
        return;
      }
      // v3.4.7 (GPT R4 F18): the same for the two that change nothing. !ok: a tap after the job had ended is no cancel
      if (pj.abort && !pj.ok && (pj.kind == 'P' || pj.kind == 'R')) {
        if (m48_ser) { m48_ser = false; SERIAL_ECHOLNPGM("M48 cancelled"); }
        ui.set_status(TR("已取消", "Cancelled"));
        go_probe();
        return;
      }
      switch (pj.kind) {
        case 'P': if (pj.ok) { ph_z = pj.trig_z; ui.goto_screen(ph_paper_screen); } else ui.goto_screen(ph_fail_screen); return;
        case 'R':
          if (m48_ser) {                      // v3.4.0: one line for the host that sent M48
            m48_ser = false;
            if (pj.ok && pj.i >= 2) {
              float lo = pj.z[0], hi = pj.z[0], sum = 0, s2 = 0;
              for (uint8_t i = 0; i < pj.i; i++) { NOMORE(lo, pj.z[i]); NOLESS(hi, pj.z[i]); sum += pj.z[i]; }
              const float mean = sum / pj.i;
              for (uint8_t i = 0; i < pj.i; i++) s2 += sq(pj.z[i] - mean);
              const long r = lroundf((hi - lo) * 1000), d = lroundf(SQRT(s2 / pj.i) * 1000), m = lroundf(mean * 1000);
              char ln[72];
              sprintf_P(ln, PSTR("M48 range %ld.%03ld std %ld.%03ld mean %s%ld.%03ld (n=%u)"), r / 1000, r % 1000, d / 1000, d % 1000,
                        m < 0 ? "-" : "", labs(m) / 1000, labs(m) % 1000, pj.i);
              SERIAL_ECHOLN(ln);
            }
            else SERIAL_ECHOLNPGM("M48 failed");
          }
          ui.goto_screen(rp_result_screen); return;
        case 'C': ui.goto_screen(dc_result_screen); return;
        case 'A': ui.goto_screen(au_result_screen); return;
        default:
          if (!pj.ok) ui.set_status(TR("網格沒有建立完成", "Mesh not completed"));
          if (me_for_dg) { me_for_dg = false; go_dg(); } else go_mesh();   // v3.4.0
          return;
      }
    }
    // The picture screen refreshes itself from tft_idle; the full redraw is only for changes
    if (!live(next_ms, job_pic() ? 30000 : 1000)) return;
    // v3.2.40 fix: the text screens (heat / fit / countdown) were redrawn whole every second, so Cancel blinked.
    // Whole only on a change above; the heat screen just refreshes its number line.
    if (!job_pic() && !force) {
      if (pj.stage == ProbeJob::AS_HEAT) {
        char t[32];
        if (pj.soak_s) sprintf_P(t, TR("還要 %u:%02u", "%u:%02u left"), unsigned(pj.soak_s / 60), unsigned(pj.soak_s % 60));   // drawn with F_M
        else sprintf_P(t, PSTR("%d / %d°"), int(thermalManager.degBed()), int(thermalManager.degTargetBed()));
        canvas(0, HEADER_H + 66, TFT_WIDTH, 32, C_BG);
        text_c(0, 6, TFT_WIDTH, F_M, C_TEXT, C_BG, t);
      }
      return;
    }
    force = false;
    touch.clear();
    header(job_title(), job_noback);
    canvas(0, HEADER_H, TFT_WIDTH, TFT_HEIGHT - HEADER_H, C_BG);

    char v[48];
    if (pj.stage == ProbeJob::AS_ASK) {       // the 5 probes spread 0.02 .. 0.04: go on or stop
      char a[16], l1[56];
      sprintf_P(l1, TR("量 %u 次範圍 %s mm（%s 以下最好）", "%u probes range %s mm (best ≤ %s)"), GATE_N, f3s(a, pj.chk) + 1, "0.020");   // drawn with F_S
      Btn no; no.icon = &qqs_i18_x; no.label = TR("停止", "Stop");
      Btn yes; yes.icon = &qqs_i18_player_play; yes.label = TR("繼續", "Resume"); yes.fg = C_ACCENT; yes.border = C_ACCENT;
      ask_box(TR("探頭一致性偏大", "Probe repeatability poor"), l1, TR("可能沒裝穩。要繼續嗎？", "Probe may be loose. Continue?"), no, gate_stop, yes, gate_go);
      return;
    }
    if (!job_pic()) {                         // heating / waiting for the tap / counting down
      if (pj.stage == ProbeJob::AS_HEAT) {    // v3.2.40
        text_c(0, 24, TFT_WIDTH, F_L, C_ACCENT, C_BG, pj.soak_s ? TR("熱床穩定中", "Bed soaking") : TR("熱床加熱中", "Bed heating"));
        if (pj.soak_s) sprintf_P(v, TR("還要 %u:%02u", "%u:%02u left"), unsigned(pj.soak_s / 60), unsigned(pj.soak_s % 60));   // drawn with F_M
        else sprintf_P(v, PSTR("%d / %d°"), int(thermalManager.degBed()), int(thermalManager.degTargetBed()));
        text_c(0, 72, TFT_WIDTH, F_M, C_TEXT, C_BG, v);
        text_c(0, 104, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("熱床要跟列印時一樣熱，量出來才準。", "The bed is measured hot, as when printing."));
      }
      else if (pj.stage == ProbeJob::AS_WAIT) {
        text_c(0, 24, TFT_WIDTH, F_L, C_ACCENT, C_BG, TR("請裝上探頭", "Fit the probe"));
        text_c(0, 72, TFT_WIDTH, F_M, C_TEXT, C_BG, TR("裝好後用手按一下探頭", "Then press the probe once by hand"));
        text_c(0, 104, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("按下後噴頭會往上 5 mm，再倒數 5 秒開始。", "Nozzle goes up 5 mm, then a 5 s countdown."));
      }
      else {
        sprintf_P(v, PSTR("%u"), pj.count);
        text_c(0, 10, TFT_WIDTH, F_XL, C_ACCENT, C_BG, v);
        text_c(0, 72, TFT_WIDTH, F_M, C_TEXT, C_BG, TR("手離開機器", "Hands off"));
        text_c(0, 104, TFT_WIDTH, F_S, C_MUTED, C_BG, pj.kind == 'R' ? TR("倒數完開始在中心連量。", "After the countdown: center probing.") : TR("倒數完先在中心量 5 次，確認探頭裝穩。", "First 5 center probes check the probe."));
      }
      Btn c; c.icon = &qqs_i18_x; c.label = pj.abort ? TR("取消中…", "Cancelling…") : TR("取消", "Cancel"); c.enabled = !pj.abort;
      button(4, 180, 312, 56, c, au_cancel);
      return;
    }

    if (pa.a != &qqs_anim2_g29) { pa.begin(qqs_anim2_g29, 0, JA_Y); pa_n = qqs_probe_n; pa_seq = -1; }
    pa.full();
    job_panel(false);
    job_lines();
    canvas(0, JH_Y, TFT_WIDTH, TFT_HEIGHT - JH_Y, C_BG);
    text_c(0, 0, TFT_WIDTH, F_S, C_DIM, C_BG, TR("探頭保持裝著，量完才請你取下。", "Keep the probe on until told to remove it."));
  }

  // The 5 probes at the centre spread more than 0.04 (or a probe failed): stopped, homed
  static void gate_fail_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 60000)) return;
    touch.clear();
    header(job_title(), go_probe);
    canvas(0, HEADER_H, TFT_WIDTH, 146, C_BG);
    char v[56], a[16];
    text_c(0, 14, TFT_WIDTH, F_M, C_HOT, C_BG, TR("調平異常", "Leveling error"));
    text_c(0, 50, TFT_WIDTH, F_S, C_TEXT, C_BG, TR("請檢查開關或重新安裝探頭。", "Check the switch or refit the probe."));
    if (isnan(pj.chk)) strcpy_P(v, TR("探頭在中心沒有觸發。", "Probe did not trigger at center."));
    else sprintf_P(v, TR("量 %u 次範圍 %s mm（超過 %s）", "%u probes range %s mm (over %s)"), GATE_N, f3s(a, pj.chk) + 1, "0.040");   // drawn with F_S
    text_c(0, 74, TFT_WIDTH, F_S, C_MUTED, C_BG, v);
    text_c(0, 100, TFT_WIDTH, F_S, C_DIM, C_BG, TR("已經歸零。取下探頭，裝好後再試一次。", "Homed. Remove the probe, refit, retry."));
    Btn b; b.icon = &qqs_i18_chevron_left; b.label = TR("返回", "Back"); button(4, 180, 312, 56, b, go_probe);
  }

  // =========================================================================
  // Hub: probe check + the three tools
  // =========================================================================

  static void go_heights() ;
  static void go_auto();
  static void go_rep()  { job_start('R', "M2007 R10"); }
  // v3.4.0 (George): M48 from a host opens the same probe consistency job (P = samples, 2-10; X/Y/V/E/L/S ignored,
  // always the centre); the result also goes back to the serial port as one line.
  void m48_start() {
    if (job_active()) { SERIAL_ECHOLNPGM("M48: not while printing"); return; }
    if (!qqs_settings.probe_installed) { SERIAL_ECHOLNPGM("M48: probe not installed (Settings > Features)"); return; }
    if (!nozzle_cool()) { SERIAL_ECHOLNPGM("M48: nozzle must be below 50C"); return; }
    char cmd[16];
    sprintf_P(cmd, PSTR("M2007 R%u"), unsigned(constrain(parser.intval('P', 10), 2, PRB_MAX)));
    m48_ser = job_start('R', cmd);
    SERIAL_ECHOLNPGM(m48_ser ? "M48: fit the probe and press it once (see the screen)" : "M48: busy");
  }
  static void go_dcal();

  static void probe_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (probe_poll() | cool_tick()) redraw();
    const bool now = prb_last;
    if (!live(next_ms, 2000)) return;

    touch.clear();
    header(TR("自動校準", "Auto Cal"), go_calib);
    canvas(0, HEADER_H, TFT_WIDTH, 92, C_BG);
    char v[48], a[16], b[16];

    if (!qqs_settings.probe_installed) {
      text(10, 6,  F_M, C_WARN, C_BG, TR("沒有設定探頭", "No probe set"));
      text(10, 34, F_S, C_TEXT, C_BG, TR("自動校準和網格要用探頭。", "Auto Cal and Mesh need a probe."));
      text(10, 52, F_S, C_TEXT, C_BG, TR("裝好後到「功能開關」打開「已安裝探頭」。", "Fitted? Enable Probe installed in Features."));
      Btn t; t.icon = &qqs_i18_toggle_right; t.label = TR("功能開關", "Features");
      button(4, 182, 312, 54, t, go_toggles);
      return;
    }

    text(10, 4, F_M, C_TEXT, C_BG, TR("探頭", "Probe"));
    text(60, 4, F_M, now ? C_OK : C_MUTED, C_BG, now ? TR("已觸發", "Triggered") : TR("未觸發", "Open"));
    if (!nozzle_cool()) hot_line(30);
    else text(10, 30, F_S, C_TEXT, C_BG, TR("選一項開始：會歸零後請你裝上探頭。", "Pick one: homes, then asks for the probe."));
    sprintf_P(v, TR("探頭高度（M851 Z）　%s", "Probe height (M851 Z)  %s"), f2(a, probe.offset.z));
    text(10, 50, F_S, C_MUTED, C_BG, v);
    if (pj.done && pj.ok && pj.kind == 'R') {
      float lo = pj.z[0], hi = pj.z[0];
      for (uint8_t i = 1; i < pj.i; i++) { NOMORE(lo, pj.z[i]); NOLESS(hi, pj.z[i]); }
      sprintf_P(v, TR("上次一致性：範圍 %s", "Last consistency: %s"), f3s(b, hi - lo));
      text(10, 68, F_S, C_DIM, C_BG, v);
    }
    else if (pj.done && pj.ok && pj.kind == 'C') {
      sprintf_P(v, TR("上次校準：標準差 %s", "Last cal: std dev %s"), pj.sd);
      text(10, 68, F_S, C_DIM, C_BG, v);
    }

    const bool en = can_start();
    Btn h; h.icon = &qqs_i18_arrows_vertical; h.label = TR("探頭高度", "Probe Z"); h.enabled = en;
    button(4, 126, 101, 52, h, go_heights);
    Btn r; r.icon = &qqs_i18_refresh; r.label = TR("一致性", "Consist."); r.enabled = en;
    button(110, 126, 101, 52, r, go_rep);
    Btn d; d.icon = &qqs_i18_target; d.label = TR("Delta 校準", "Delta cal"); d.enabled = en;
    button(216, 126, 100, 52, d, go_dcal);
    Btn au; au.icon = &qqs_i18_player_play; au.label = TR("一鍵校準＋網格", "One-Tap Cal + Mesh"); au.fg = C_ACCENT; au.border = C_ACCENT;
    au.enabled = nozzle_cool() && !job_active() && !pj.running;
    button(4, 184, 207, 52, au, go_auto);
    Btn m; m.icon = &qqs_i18_grid_dots; m.label = TR("檢視網格", "View Mesh");   // v3.2.40: it only opens the mesh page
    button(216, 184, 100, 52, m, go_mesh);
  }

  void go_probe() {
    if (job_active()) { ui.set_status(TR("列印中不能校準", "Not while printing")); redraw(); return; }
    prb_seen = false; prb_fresh = true;
    cool_start();
    ui.goto_screen(probe_screen);
  }

  // =========================================================================
  // Probe height (M851 Z): probe the centre, then the paper test at the same spot
  // =========================================================================

  static void ph_start() { job_start('P', "M2007 H"); }

  static void ph_intro_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (cool_tick()) redraw();
    if (!live(next_ms, nozzle_cool() ? 60000 : 2000)) return;
    touch.clear();
    header(TR("探頭高度", "Probe Z"), go_probe);
    canvas(0, HEADER_H, TFT_WIDTH, 146, C_BG);
    char v[48], a[16];
    text(10, 4,  F_S, C_MUTED, C_BG, TR("目前的探頭偏移或高度不準也能用。", "Works even if the probe offset is off."));
    // v3.2.46: George's wording (zh 3 lines, en 4); an empty line is skipped
    const char * const st[4] = {
      TR("1. 待床加熱完成，裝妥探頭後，再按一下探頭", "1. Wait for the bed to heat. Fit the probe,"),
      TR("2. 等待機台停止，彈出提示", "    then press it once."),
      TR("3. 移除探頭，再以紙完成最終歸零", "2. Wait until it stops and a prompt appears."),
      TR("", "3. Remove the probe and finish with the paper test."),
    };
    for (uint8_t i = 0, y = 26; i < 4; i++) if (*st[i]) { text(10, y, F_S, C_TEXT, C_BG, st[i]); y += 18; }
    sprintf_P(v, TR("目前 M851 Z　%s", "Now M851 Z  %s"), f2(a, probe.offset.z));
    text(10, 108, F_S, C_MUTED, C_BG, v);
    if (!nozzle_cool()) hot_line(126);
    Btn s; s.icon = &qqs_i18_player_play; s.label = TR("開始", "Start"); s.fg = C_ACCENT; s.border = C_ACCENT; s.enabled = can_start();
    button(4, 182, 312, 54, s, ph_start);
  }
  // v3.4.1 (George: the wizard's Probe Height step did nothing right after the hotend PID): a hot nozzle used to
  // make this a silent no-op; now the page opens, cools (hotend off, part fan) and shows the temperature line,
  // Start stays grey until it is below PROBE_MAX_NOZZLE.
  static void go_heights() {
    if (!qqs_settings.probe_installed || job_active() || pj.running) return;
    cool_start();
    ui.goto_screen(ph_intro_screen);
  }

  static void ph_cancel() { if (run("M2006 S0\nM2006 B")) go_probe(); }

  // v3.2.40: from the probe-touch height (one probe length up) down to 40 below Z0 (H may be off too)
  static void ph_adj(const float d) {
    const float z = constrain(ph_z + d, -40.0f, pj.trig_z + 5.0f);
    char cmd[32], a[16];
    sprintf_P(cmd, PSTR("M2006 F Z%s"), f2(a, z));
    if (run(cmd)) ph_z = z;
    redraw();
  }
  static void ph_m50() { ph_adj(-1.0f); }
  static void ph_m10() { ph_adj(-0.1f); }
  static void ph_m02() { ph_adj(-0.02f); }
  static void ph_p02() { ph_adj(+0.02f); }
  static void ph_p10() { ph_adj(+0.1f); }
  static void ph_p50() { ph_adj(+1.0f); }
  // "Down to 2 mm over the bed": where the probe put the bed + 2. Safe only when the old M851 is roughly right
  // (a probe 3+ mm shorter than M851 says would put this into the bed): the step buttons are always safe.
  static void ph_near() { ph_adj(pj.measured + 2.0f - ph_z); }

  static float ph_new = 0;
  static void ph_result_screen();
  static void ph_done() {
    // The probe said the centre is at pj.measured; the nozzle touches it at ph_z
    ph_new = probe.offset.z - (pj.measured - ph_z);
    ui.goto_screen(ph_result_screen);
  }

  static void ph_paper_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 400)) return;
    touch.clear();
    header(TR("探頭高度：紙片", "Probe Height: Paper"), ph_cancel);
    canvas(0, HEADER_H, TFT_WIDTH, 88, C_BG);
    char a[16];
    text_c(0, 0, TFT_WIDTH, F_XL, C_TEXT, C_BG, f2(a, ph_z));
    const bool busy = queue.has_commands_queued() || planner.has_blocks_queued();
    text_c(0, 48, TFT_WIDTH, F_S, busy ? C_WARN : C_MUTED, C_BG, busy ? TR("移動中…", "Moving…") : TR("噴嘴高度 Z：調到拉紙有一點阻力", "Nozzle Z: paper drags a little"));
    static const char * const lab[6] = { "−1", "−0.1", "−0.02", "+0.02", "+0.1", "+1" };
    static const screenFunc_t cb[6] = { ph_m50, ph_m10, ph_m02, ph_p02, ph_p10, ph_p50 };
    for (uint8_t i = 0; i < 6; i++) { Btn b_; b_.label = lab[i]; button(4 + i * 53, 124, 49, 50, b_, cb[i]); }
    Btn c; c.icon = &qqs_i18_x; c.label = TR("放棄", "Quit"); button(4, 180, 101, 56, c, ph_cancel);
    Btn n; n.label = TR("床上 2 mm", "Bed +2"); n.sub = TR("偏移準時用", "if offset OK"); n.enabled = !busy && ph_z > pj.measured + 2.05f;
    button(110, 180, 101, 56, n, ph_near);
    Btn d; d.icon = &qqs_i18_check; d.label = TR("好了", "Done"); d.fg = C_OK; d.border = C_OK; d.enabled = !busy;
    button(216, 180, 100, 56, d, ph_done);
  }

  static void ph_save() {
    char cmd[48], a[16];
    sprintf_P(cmd, PSTR("M851 Z%s\nM2006 S0\nM2006 B\nM500"), f2(a, ph_new));
    if (run(cmd)) { ui.set_status(TR("探頭高度已存", "Probe height saved")); wz_event(S_PH, true); go_probe(); }
  }

  static void ph_result_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 60000)) return;
    touch.clear();
    header(TR("探頭高度：結果", "Probe Height: Result"), ph_cancel);
    canvas(0, HEADER_H, TFT_WIDTH, 146, C_BG);
    char v[48], a[16], b[16];
    sprintf_P(v, TR("探頭量到中心　%s", "Probe at center  %s"), f3s(a, pj.measured)); text(10, 6, F_S, C_TEXT, C_BG, v);
    sprintf_P(v, TR("紙片量到中心　%s", "Paper at center  %s"), f3s(a, ph_z));        text(10, 24, F_S, C_TEXT, C_BG, v);
    sprintf_P(v, PSTR("M851 Z  %s → %s"), f2(a, probe.offset.z), f2(b, ph_new));   // drawn with F_L
    text_c(0, 52, TFT_WIDTH, F_L, C_ACCENT, C_BG, v);
    const bool sane = WITHIN(ph_new, Z_PROBE_OFFSET_RANGE_MIN, Z_PROBE_OFFSET_RANGE_MAX);
    text(10, 100, F_S, sane ? C_MUTED : C_STOP, C_BG, sane ? (QQS_DEV ? TR("存了之後自動校準、網格都用這個高度。", "Auto Cal and Mesh will use this height.") : "") : TR("超出合理範圍，請重量。", "Out of range, measure again."));
    Btn c; c.icon = &qqs_i18_x; c.label = TR("放棄", "Quit"); button(4, 180, 154, 56, c, ph_cancel);
    Btn s; s.icon = &qqs_i18_device_floppy; s.label = TR("存檔", "Save"); s.fg = C_ACCENT; s.border = C_ACCENT; s.enabled = sane;
    button(162, 180, 154, 56, s, ph_save);
  }

  static void ph_fail_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 60000)) return;
    touch.clear();
    header(job_title(), ph_cancel);
    canvas(0, HEADER_H, TFT_WIDTH, 146, C_BG);
    text_c(0, 30, TFT_WIDTH, F_M, C_STOP, C_BG, TR("探頭沒有量到", "Probe did not trigger"));
    text_c(0, 64, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("檢查探頭有沒有裝好、接線、觸發方向（感測器頁）。", "Check probe fit, wiring, direction (Sensors)."));
    Btn c; c.icon = &qqs_i18_chevron_left; c.label = TR("返回", "Back"); button(4, 180, 312, 56, c, ph_cancel);
  }

  // =========================================================================
  // Repeatability result
  // =========================================================================

  static void rp_result_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 60000)) return;
    touch.clear();
    header(TR("探頭一致性", "Probe Consistency"), go_probe);
    canvas(0, HEADER_H, TFT_WIDTH, 146, C_BG);
    char v[48], a[16];
    if (!pj.ok || pj.i < 2) {
      text_c(0, 30, TFT_WIDTH, F_M, C_STOP, C_BG, TR("探頭沒有量到", "Probe did not trigger"));
      text_c(0, 64, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("檢查探頭有沒有裝好、接線、觸發方向（感測器頁）。", "Check probe fit, wiring, direction (Sensors)."));
    }
    else {
      float lo = pj.z[0], hi = pj.z[0], sum = 0, sq_ = 0;
      for (uint8_t i = 0; i < pj.i; i++) { NOMORE(lo, pj.z[i]); NOLESS(hi, pj.z[i]); sum += pj.z[i]; }
      const float mean = sum / pj.i;
      for (uint8_t i = 0; i < pj.i; i++) sq_ += sq(pj.z[i] - mean);
      const float range = hi - lo, sd = SQRT(sq_ / pj.i);
      const uint16_t col = range <= 0.02f ? C_OK : range <= 0.04f ? C_WARN : C_STOP;
      sprintf_P(v, TR("範圍 %s", "Range %s"), f3s(a, range) + 1);   // drawn with F_L
      text_c(0, 2, TFT_WIDTH, F_L, col, C_BG, v);
      sprintf_P(v, TR("標準差 %s　共 %u 次", "Std dev %s  %u probes"), f3s(a, sd) + 1, pj.i);
      text_c(0, 40, TFT_WIDTH, F_S, C_MUTED, C_BG, v);
      // Each sample relative to the first, two rows of five
      for (uint8_t i = 0; i < pj.i; i++)
        text_c(4 + (i % 5) * 62, 64 + (i / 5) * 18, 62, F_S, C_TEXT, C_BG, f3s(a, pj.z[i] - pj.z[0]));
      text_c(0, 110, TFT_WIDTH, F_S, col, C_BG,
        range <= 0.02f ? TR("很穩定，可以做自動校準。", "Very stable, ready for Auto Cal.") : range <= 0.04f ? TR("偏大：檢查探頭固定、噴嘴上有沒有殘料。", "High: check probe mount, nozzle residue.") : TR("太大：先別做自動校準，檢查探頭。", "Too high: check the probe first."));
    }
    Btn r; r.icon = &qqs_i18_refresh; r.label = TR("再測一次", "Test again"); r.enabled = can_start(); button(4, 180, 154, 56, r, go_rep);
    Btn b; b.icon = &qqs_i18_chevron_left; b.label = TR("返回", "Back"); button(162, 180, 154, 56, b, go_probe);
  }

  // =========================================================================
  // Delta auto calibration (G33)
  // =========================================================================

  static uint8_t dc_points = 3;
  static void dc_p3() { dc_points = 3; redraw(); }
  static void dc_p6() { dc_points = 6; redraw(); }
  static void dc_start() {
    char cmd[16];
    sprintf_P(cmd, PSTR("M2007 C P%u"), dc_points);
    job_start('C', cmd);
  }

  static void dc_intro_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (cool_tick()) redraw();
    if (!live(next_ms, nozzle_cool() ? 60000 : 2000)) return;
    touch.clear();
    header(TR("Delta 自動校準", "Delta Auto Cal"), go_probe);
    canvas(0, HEADER_H, TFT_WIDTH, 92, C_BG);
    char v[48], a[16], b[16];
    // v3.2.47 (George: unclear in both languages; fitting / pressing the probe is told by the gate screens after Start)
    text(10, 4,  F_S, C_TEXT, C_BG, TR("用探頭量多個點，自動調整機台幾何", "Probes many points and adjusts the delta"));
    text(10, 22, F_S, C_TEXT, C_BG, TR("（高度、塔柱偏移、半徑、塔角）", "geometry (height, endstops, radius, angles)."));
    text(10, 40, F_S, C_MUTED, C_BG, TR("先做好「探頭高度」；第一層偏移不變", "Do Probe Height first. Z offset is kept."));
    sprintf_P(v, TR("目前 H %s　R %s", "Now H %s  R %s"), f2(a, delta_height), f2(b, delta_radius));
    text(10, 66, F_S, C_DIM, C_BG, v);
    Btn p3; p3.label = TR("7 點", "7 points"); p3.sub = TR("中心、三塔、對面", "Ctr+towers+opp."); if (dc_points == 3) { p3.fg = C_ACCENT; p3.border = C_ACCENT; }
    button(4, 128, 154, 48, p3, dc_p3);
    Btn p6; p6.label = TR("多點平均", "Multi-point"); p6.sub = TR("較慢", "Slower"); if (dc_points == 6) { p6.fg = C_ACCENT; p6.border = C_ACCENT; }
    button(162, 128, 154, 48, p6, dc_p6);
    Btn s; s.icon = &qqs_i18_player_play; s.label = TR("開始", "Start"); s.fg = C_ACCENT; s.border = C_ACCENT; s.enabled = can_start();
    button(4, 182, 312, 54, s, dc_start);
  }
  static void go_dcal() { if (can_start()) ui.goto_screen(dc_intro_screen); }

  static void dc_undo() { if (run("M2007 U")) { ui.set_status(TR("已還原", "Restored")); go_probe(); } }
  static void dc_save() { if (run("M500")) { ui.set_status(TR("校準結果已存", "Calibration saved")); go_probe(); } }

  static void dc_result_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 60000)) return;
    touch.clear();
    header(TR("Delta 自動校準：結果", "Delta Auto Cal: Result"), dc_undo);
    canvas(0, HEADER_H, TFT_WIDTH, 146, C_BG);
    char v[56], a[16], b[16];
    if (!pj.ok) {
      text_c(0, 24, TFT_WIDTH, F_M, C_STOP, C_BG, TR("沒有算出結果", "No result"));
      text_c(0, 58, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("探頭沒量到，或點太偏。按「還原」讀回存檔的值。", "Probe missed or bad points. Restore = reload saved."));
      Btn u; u.icon = &qqs_i18_restore; u.label = TR("還原", "Restore"); button(4, 180, 312, 56, u, dc_undo);
      return;
    }
    sprintf_P(v, TR("標準差 %s mm", "Std dev %s mm"), pj.sd);   // drawn with F_L
    const float sdv = atof(pj.sd);
    text_c(0, 0, TFT_WIDTH, F_L, sdv <= 0.02f ? C_OK : sdv <= 0.04f ? C_WARN : C_STOP, C_BG, v);
    struct Row { const char *n; float o, n2; } rows[] = {
      { "H",    pj.oldH,       pj.newH },
      { TR("X 塔", "X tower"), pj.old_adj[0], pj.new_adj[0] },
      { TR("Y 塔", "Y tower"), pj.old_adj[1], pj.new_adj[1] },
      { TR("Z 塔", "Z tower"), pj.old_adj[2], pj.new_adj[2] },
      { TR("半徑", "Radius"), pj.oldR,       pj.newR },
    };
    for (uint8_t i = 0; i < COUNT(rows); i++) {
      text(20, 40 + i * 17, F_S, C_MUTED, C_BG, rows[i].n);
      sprintf_P(v, PSTR("%s → %s"), f2(a, rows[i].o), f2(b, rows[i].n2));
      text_r(300, 40 + i * 17, F_S, C_TEXT, C_BG, v);
    }
    char c3[16];
    sprintf_P(v, TR("塔角 %s %s %s", "Angle %s %s %s"), f2(a, pj.new_ang[0]), f2(b, pj.new_ang[1]), f2(c3, pj.new_ang[2]));
    text(20, 128, F_S, C_DIM, C_BG, v);
    if (pj.had_mesh) text_r(316, 128, F_S, C_WARN, C_BG, TR("網格已清除，要重建", "Mesh cleared"));
    Btn u; u.icon = &qqs_i18_restore; u.label = TR("還原", "Restore"); button(4, 180, 154, 56, u, dc_undo);
    Btn s; s.icon = &qqs_i18_device_floppy; s.label = TR("存檔", "Save"); s.fg = C_ACCENT; s.border = C_ACCENT; button(162, 180, 154, 56, s, dc_save);
  }

  // =========================================================================
  // One go (magnetic probe): tap the probe, countdown, G33, G29
  // =========================================================================

  static void au_start() {
    char cmd[16];
    sprintf_P(cmd, PSTR("M2007 A P%u"), dc_points);
    job_start('A', cmd);
  }

  static void au_intro_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (cool_tick()) redraw();
    if (!live(next_ms, nozzle_cool() ? 60000 : 2000)) return;
    touch.clear();
    // v3.4.7 (GPT R6 F32): not started: the wizard's "no tap on the probe" is not for the next job from the hub
    header(TR("一鍵校準＋網格", "One-Tap Cal + Mesh"), []{ qqs_wz_notap = false; go_probe(); });
    canvas(0, HEADER_H, TFT_WIDTH, 92, C_BG);
    text(10, 4,  F_S, C_TEXT, C_BG, TR("1. 歸零、下降 20 mm，裝上探頭並按一下。", "1. Homes, down 20 mm; fit probe, press it."));
    text(10, 22, F_S, C_TEXT, C_BG, TR("2. 上 5 mm，倒數 5 秒手離開，量 5 次確認。", "2. Up 5 mm, 5 s hands off; 5 probes check it."));
    text(10, 40, F_S, C_TEXT, C_BG, TR("3. 歸零、Delta 校準、網格。", "3. Home, Delta cal, mesh; probe stays on."));
    text(10, 58, F_S, C_TEXT, C_BG, TR("4. 取下探頭，再決定存不存。", "4. Remove the probe, then save or not."));
    if (!nozzle_cool()) hot_line(76);
    else text(10, 76, F_S, C_DIM, C_BG, TR("探頭高度要先量好。大約 15～25 分鐘。", "Measure Probe Height first. ~15–25 min."));
    Btn p3; p3.label = TR("7 點", "7 points"); p3.sub = TR("中心、三塔、對面", "Ctr+towers+opp."); if (dc_points == 3) { p3.fg = C_ACCENT; p3.border = C_ACCENT; }
    button(4, 128, 154, 48, p3, dc_p3);
    Btn p6; p6.label = TR("多點平均", "Multi-point"); p6.sub = TR("較慢", "Slower"); if (dc_points == 6) { p6.fg = C_ACCENT; p6.border = C_ACCENT; }
    button(162, 128, 154, 48, p6, dc_p6);
    Btn s; s.icon = &qqs_i18_player_play; s.label = TR("開始", "Start"); s.fg = C_ACCENT; s.border = C_ACCENT;
    s.enabled = qqs_settings.probe_installed && nozzle_cool() && !job_active() && !pj.running;
    button(4, 182, 312, 54, s, au_start);
  }
  static void go_auto() { ui.goto_screen(au_intro_screen); }
  void wz_go_heights() { go_heights(); }
  void wz_go_auto() { cool_start(); go_auto(); }

  static void au_undo() { if (run("M2007 U")) { ui.set_status(TR("已讀回存檔的值", "Saved values reloaded")); go_probe(); } }
  // v3.2.45: the save is confirmed on the mesh page's Save button (… then 已存), plus a note: no status line there
  // v3.4.7 (GPT R4 F16): the calibration without a mesh can be saved, but the wizard's step is then not done
  static void au_save() {
    save_queued();
    wz_event(S_AUTO, pj.mesh_ok);
    mesh_note(pj.mesh_ok ? TR("校準和網格一起存檔，結果看「存檔」鍵", "Saving cal + mesh: see the Save key") : TR("只存校準，沒有網格。結果看「存檔」鍵", "Saving cal only, no mesh: see the Save key"));
    go_mesh();
  }

  static void au_result_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 60000)) return;
    touch.clear();
    header(TR("一鍵校準＋網格：結果", "One-Tap: Result"), au_undo);
    canvas(0, HEADER_H, TFT_WIDTH, 146, C_BG);
    char v[56], a[16], b[16];
    if (pj.abort) {
      text_c(0, 30, TFT_WIDTH, F_M, C_WARN, C_BG, TR("已取消", "Cancelled"));
      text_c(0, 64, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("什麼都沒改。", "Nothing changed."));
      Btn c; c.icon = &qqs_i18_chevron_left; c.label = TR("返回", "Back"); button(4, 180, 312, 56, c, go_probe);
      return;
    }
    if (!pj.g33_ok) {
      text_c(0, 24, TFT_WIDTH, F_M, C_STOP, C_BG, TR("Delta 校準沒有完成", "Delta cal not completed"));
      text_c(0, 58, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("探頭沒量到，或點太偏。按「還原」讀回存檔的值。", "Probe missed or bad points. Restore = reload saved."));
      Btn u; u.icon = &qqs_i18_restore; u.label = TR("還原", "Restore"); button(4, 180, 312, 56, u, au_undo);
      return;
    }
    sprintf_P(v, TR("標準差 %s mm", "Std dev %s mm"), pj.sd);   // drawn with F_L
    const float sdv = atof(pj.sd);
    text_c(0, 0, TFT_WIDTH, F_L, sdv <= 0.02f ? C_OK : sdv <= 0.04f ? C_WARN : C_STOP, C_BG, v);
    char r1[16], r2[16];
    sprintf_P(v, TR("H %s → %s　半徑 %s → %s", "H %s → %s  R %s → %s"), f2(a, pj.oldH), f2(b, pj.newH), f2(r1, pj.oldR), f2(r2, pj.newR));
    text_c(0, 40, TFT_WIDTH, F_S, C_TEXT, C_BG, v);
    char c3[16];
    sprintf_P(v, TR("三塔 %s %s %s", "Towers %s %s %s"), f2(a, pj.new_adj[0]), f2(b, pj.new_adj[1]), f2(c3, pj.new_adj[2]));
    text_c(0, 58, TFT_WIDTH, F_S, C_MUTED, C_BG, v);
    if (pj.mesh_ok) {
      float lo = 99, hi = -99;
      constexpr float R = DELTA_PRINTABLE_RADIUS - (PROBING_MARGIN);
      for (uint8_t j = 0; j < GRID_MAX_POINTS_Y; j++) for (uint8_t i = 0; i < GRID_MAX_POINTS_X; i++) {
        const float z = bedlevel.z_values[i][j];
        if (isnan(z) || HYPOT(bedlevel.get_mesh_x(i), bedlevel.get_mesh_y(j)) > R + 0.5f) continue;
        NOMORE(lo, z); NOLESS(hi, z);
      }
      sprintf_P(v, TR("網格範圍 %s（使用中）", "Mesh range %s (active)"), f2s(a, hi - lo) + 1);
      text_c(0, 86, TFT_WIDTH, F_M, C_OK, C_BG, v);
    }
    else text_c(0, 86, TFT_WIDTH, F_M, C_WARN, C_BG, TR("網格沒有建立完成", "Mesh not completed"));
    text_c(0, 118, TFT_WIDTH, F_S, C_DIM, C_BG, pj.mesh_ok ? TR("存檔＝校準和網格一起存。還原＝讀回之前存的。", "Save = cal + mesh. Restore = reload saved.")
                                                         : TR("存檔＝只存校準，沒有網格。還原＝讀回之前存的。", "Save = cal only, no mesh. Restore = reload saved."));   // drawn with F_S
    Btn u; u.icon = &qqs_i18_restore; u.label = TR("還原", "Restore"); button(4, 180, 101, 56, u, au_undo);
    Btn g; g.icon = &qqs_i18_grid_dots; g.label = TR("看網格", "View Mesh"); g.enabled = pj.mesh_ok; button(110, 180, 101, 56, g, go_mesh);
    Btn s; s.icon = &qqs_i18_device_floppy; s.label = TR("存檔", "Save"); s.fg = C_ACCENT; s.border = C_ACCENT; button(216, 180, 100, 56, s, au_save);
  }

  // =========================================================================
  // Mesh (G29): build / on-off / save, grid view
  // =========================================================================

  static void me_build()  { job_start('M', "M2007 M"); }
  void dg_start_probe() { me_for_dg = job_start('M', "M2007 M"); }
  bool dg_can_probe() { return can_start(); }
  static void me_toggle() { if (run(planner.leveling_active ? "M420 S0" : "M420 S1")) ui.set_status(planner.leveling_active ? TR("網格關閉", "Mesh off") : TR("網格使用中", "Mesh active")); redraw(); }
  // v3.2.45 (George: "pressing Save shows nothing"): the mesh page has no status line, so "網格已存" was never seen.
  // Save now uses the settings pages' button feedback (… while M500 runs, then green 已存 / red 失敗 + beep). It is
  // M500: everything in RAM is saved (mesh and its on/off, geometry, probe height, ...), not just the mesh.
  static void me_save()   { save_queued(); wz_event(S_MM, true); }
  static const char *mn_msg = nullptr; static millis_t mn_ms = 0;
  void mesh_note(const char *m) { mn_msg = m; mn_ms = millis(); }

  static void mesh_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if ((probe_poll() && prb_seen && !pj.running) | cool_tick()) redraw();
    save_feedback_poll();                         // v3.2.45
    if (!live(next_ms, 2000)) return;
    touch.clear();
    header(TR("網格", "Mesh"), go_calib);
    canvas(0, HEADER_H, TFT_WIDTH, 152, C_BG);
    char v[48], a[16];

    if (!bedlevel.has_mesh()) {
      text_c(0, 50, TFT_WIDTH, F_M, C_MUTED, C_BG, TR("還沒有網格", "No mesh yet"));
      text_c(0, 84, TFT_WIDTH, F_S, C_DIM, C_BG, TR("按「建立網格」用探頭量整個熱床（約 10 分鐘）。", "Auto probes the whole bed (~10 min)."));
    }
    else {
      // 9 x 9 cells, +Y up. Points outside the probing radius were extrapolated: dim.
      constexpr int16_t CW = 34, CH = 14, X0 = 7, Y0 = 2;
      constexpr float R = DELTA_PRINTABLE_RADIUS - (PROBING_MARGIN);
      float lo = 99, hi = -99;
      for (uint8_t j = 0; j < GRID_MAX_POINTS_Y; j++)
        for (uint8_t i = 0; i < GRID_MAX_POINTS_X; i++) {
          const float z = bedlevel.z_values[i][j];
          const float x = bedlevel.get_mesh_x(i), y = bedlevel.get_mesh_y(j);
          const bool in = HYPOT(x, y) <= R + 0.5f;
          if (isnan(z)) continue;
          if (in) { NOMORE(lo, z); NOLESS(hi, z); }
          const uint16_t c = !in ? C_DIM : z > 0.05f ? C_HOT : z < -0.05f ? C_COLD : C_TEXT;
          text_c(X0 + i * CW, Y0 + (GRID_MAX_POINTS_Y - 1 - j) * CH, CW, F_S, c, C_BG, f2s(a, z));
        }
      char r[16];
      // v3.2.45: right after the manual mesh the page opens while the finish (leave the frame, home, M420 S1) still
      // runs, and homing turns leveling off for a while: it read "Off" (and Save then could store it off). Say busy.
      const bool busy = queue.has_commands_queued();
      sprintf_P(v, TR("範圍 %s　%s", "Range %s  %s"), f2s(r, hi - lo) + 1, busy ? TR("忙碌中，請稍候", "Busy, please wait") : planner.leveling_active ? TR("使用中", "Active") : TR("關閉", "Off"));
      // v3.2.45: what just happened (manual mesh done, cancelled, saving) takes the range line for 8 s: the canvas
      // ends right above the buttons, there is no other line
      if (mn_msg && ELAPSED(millis(), mn_ms + 8000)) mn_msg = nullptr;
      if (mn_msg) text_c(0, 132, TFT_WIDTH, F_S, C_OK, C_BG, mn_msg);
      else text_c(0, 132, TFT_WIDTH, F_S, busy ? C_DIM : planner.leveling_active ? C_OK : C_WARN, C_BG, v);
    }

    // v3.2.44: four buttons (manual mesh added), 75 px each
    const bool en = can_start();
    Btn b; b.icon = &qqs_i18_grid_dots; b.label = TR("建立網格", "Auto"); b.enabled = en;
    if (!en && !pj.running) { b.icon = nullptr; b.sub = !qqs_settings.probe_installed ? TR("沒有探頭", "No probe") : TR("降溫中", "Cooling"); }
    button(4, 186, 75, 50, b, me_build);
    Btn m; m.icon = &qqs_i18_grid_dots; m.label = TR("手動網格", "Manual"); m.enabled = !job_active() && !pj.running;
    button(83, 186, 75, 50, m, go_mm);
    const bool qbusy = queue.has_commands_queued();
    Btn t; t.icon = &qqs_i18_toggle_right; t.label = planner.leveling_active ? TR("關閉網格", "Mesh Off") : TR("使用網格", "Mesh On"); t.enabled = bedlevel.has_mesh() && !job_active() && !qbusy;
    button(162, 186, 75, 50, t, me_toggle);
    save_button(241, 186, 75, 50, me_save, bedlevel.has_mesh() && !job_active() && !qbusy, &qqs_i18_device_floppy);
  }

  // v3.2.46: from Checks. Straight into the test when it can start; otherwise the Auto Cal page (it shows why: cooling)
  void go_probe_rep() {
    if (job_active()) { ui.set_status(TR("列印中不能校準", "Not while printing")); redraw(); return; }
    cool_start();
    if (can_start()) { prb_seen = false; prb_fresh = true; go_rep(); }
    else go_probe();
  }

  void go_mesh() {
    if (job_active()) { ui.set_status(TR("列印中不能建立網格", "Not while printing")); redraw(); return; }
    if (ui.currentScreen != job_screen) {        // coming back from building a mesh (or from the hub) keeps the check
      prb_fresh = true;
      if (ui.currentScreen != probe_screen) prb_seen = false;
    }
    cool_start();
    ui.goto_screen(mesh_screen);
  }

  // Temperature::setTargetHotend asks this: no hotend heat while the probe tools are open or a probe job
  // runs (the probe sits over the nozzle). Heat asked for meanwhile (G-code page, Wi-Fi, M104 / M109) is 0.
  static bool probe_pages() {
    const screenFunc_t s = ui.currentScreen;
    return pj.running || s == probe_screen || s == mesh_screen || s == job_screen
      || s == ph_intro_screen || s == ph_paper_screen || s == ph_result_screen || s == ph_fail_screen
      || s == rp_result_screen || s == dc_intro_screen || s == dc_result_screen
      || s == au_intro_screen || s == au_result_screen;
  }
  bool block_hotend() {
    const bool on = probe_pages();
    if (on) ui.set_status(TR("自動校準中，噴嘴不加熱", "Auto Cal: hotend heat blocked"));
    return on;
  }

} // namespace qqs

#endif // QQS_UI
