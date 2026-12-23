/**
 * QQS-Pro v3.4.0 — drive check (傳動診斷, George 2026-12-16/17; method in the project docs
 * "QQ-S Pro 第一層問題調查（2026-12-11）" and "QQ-S Pro v3.3.0 與下一版決定（2026-12-16）").
 *
 * The same bed measured two ways at the same grid points: the probe (it triggers ~19 mm higher, so every carriage
 * stands ~19 mm higher on its tower) and the paper at Z0. Subtracted, the bed's shape and the delta geometry cancel;
 * what is left are errors that change with the carriage's height on a tower: belt, pulley, carriage, rail.
 *   1. a plane is taken out (probe XY offset / effector tilt are smooth, not a drive fault);
 *   2. RMS of what is left vs QQS_DG_LIMIT: healthy 0.03-0.04, the frayed Y belt (12/12) 0.14;
 *   3. only above it: per tower, how much a function of that carriage's height alone explains (piecewise linear,
 *      5 knots over the heights seen); one tower >= 50 % and 20 points ahead of the next = that tower, and where its
 *      fitted error peaks gives the suspect stretch (paper height and probe height, from the top switch).
 * Offline check (George's data, 25 checkerboard points): frayed Y belt -> Y 85-88 %, X/Z <= 16 %; half that fault
 * still passes the limit 97 % of the time with Y first; pure noise (0.03) never passes. Data are RAM only.
 */
#include "../../../inc/MarlinConfig.h"

#if ENABLED(QQS_UI)

#include "qqs_ui_priv.h"
#include "qqs_tools.h"
#include "qqs_settings.h"
#include "../tft.h"
#include "../touch.h"
#include "../../../module/delta.h"
#include "../../../module/probe.h"

#define QQS_DG_LIMIT 0.06f

namespace qqs {

  static constexpr float DG_LIM = DELTA_PRINTABLE_RADIUS - (PROBING_MARGIN);
  static constexpr uint8_t DG_NX = GRID_MAX_POINTS_X, DG_NY = GRID_MAX_POINTS_Y;

  static struct {
    uint8_t n = 0, verdict = 0;   // 0 too few points, 1 healthy, 2 one tower, 3 not one tower
    int8_t best = -1;
    float rms = 0, pct[3] = { 0 }, band_lo = 0, band_hi = 0;
  } dr;

  // Small dense solver (n <= 5): A x = b, partial pivoting. false = singular.
  static bool solve(const uint8_t n, float A[5][5], float b[5]) {
    for (uint8_t c = 0; c < n; c++) {
      uint8_t p = c;
      for (uint8_t r = c + 1; r < n; r++) if (ABS(A[r][c]) > ABS(A[p][c])) p = r;
      if (ABS(A[p][c]) < 1e-9f) return false;
      if (p != c) { for (uint8_t k = 0; k < n; k++) { const float t = A[c][k]; A[c][k] = A[p][k]; A[p][k] = t; } const float t = b[c]; b[c] = b[p]; b[p] = t; }
      for (uint8_t r = c + 1; r < n; r++) {
        const float f = A[r][c] / A[c][c];
        for (uint8_t k = c; k < n; k++) A[r][k] -= f * A[c][k];
        b[r] -= f * b[c];
      }
    }
    for (int8_t c = n - 1; c >= 0; c--) {
      float s = b[c];
      for (uint8_t k = c + 1; k < n; k++) s -= A[c][k] * b[k];
      b[c] = s / A[c][c];
    }
    return true;
  }

  // Hat basis k = 1..4 of 5 knots over [lo, hi] (knot 0 is left out: the constant column takes its place)
  static float hat(const float s, const uint8_t k, const float lo, const float h) {
    const float v = 1.0f - ABS(s - (lo + k * h)) / h;
    return v > 0 ? v : 0;
  }

  static char *f3(char *o, const float v) {      // 0.039 (always >= 0 here)
    const long m = lroundf(v * 1000);
    sprintf_P(o, PSTR("%ld.%03ld"), m / 1000, m % 1000);
    return o;
  }

  static bool dg_sig_ok(const float s) { return ABS(s - geo_sig()) < 0.002f; }
  static bool dg_ready() { return dg_pz_ok && dg_mm_ok && dg_sig_ok(dg_pz_sig) && dg_sig_ok(dg_mm_sig); }

  static void dg_analyse() {
    static float px[GRID_MAX_POINTS], py[GRID_MAX_POINTS], d[GRID_MAX_POINTS];
    uint8_t n = 0;
    for (uint8_t i = 0; i < DG_NX; i++) for (uint8_t j = 0; j < DG_NY; j++) {
      const float x = -DG_LIM + i * (2 * DG_LIM / (DG_NX - 1)), y = -DG_LIM + j * (2 * DG_LIM / (DG_NY - 1));
      if (HYPOT(x, y) > DG_LIM + 0.5f || isnan(dg_pz[i][j]) || isnan(mm_z[i][j])) continue;
      px[n] = x; py[n] = y; d[n] = dg_pz[i][j] - mm_z[i][j]; n++;
    }
    dr.n = n; dr.verdict = 0; dr.best = -1;
    if (n < 20) return;

    // 1. take the plane out
    {
      float A[5][5] = { { 0 } }, b[5] = { 0 };
      for (uint8_t k = 0; k < n; k++) {
        const float r[3] = { 1, px[k], py[k] };
        for (uint8_t a = 0; a < 3; a++) { b[a] += r[a] * d[k]; for (uint8_t c = 0; c < 3; c++) A[a][c] += r[a] * r[c]; }
      }
      if (!solve(3, A, b)) return;
      for (uint8_t k = 0; k < n; k++) d[k] -= b[0] + b[1] * px[k] + b[2] * py[k];
    }
    float ss = 0;
    for (uint8_t k = 0; k < n; k++) ss += sq(d[k]);
    dr.rms = SQRT(ss / n);
    if (dr.rms <= QQS_DG_LIMIT) { dr.verdict = 1; return; }

    // 2. per tower: a function of that carriage's height alone
    float bestb[5] = { 0 }, blo = 0, bh = 1;
    static float s[GRID_MAX_POINTS];
    LOOP_ABC(t) {
      float lo = 1e9f, hi = -1e9f;
      for (uint8_t k = 0; k < n; k++) {
        s[k] = SQRT(delta_diagonal_rod_2_tower[t] - sq(delta_tower[t].x - px[k]) - sq(delta_tower[t].y - py[k]));
        NOMORE(lo, s[k]); NOLESS(hi, s[k]);
      }
      const float h = (hi - lo) / 4;
      float A[5][5] = { { 0 } }, b[5] = { 0 };
      for (uint8_t k = 0; k < n; k++) {
        const float r[5] = { 1, hat(s[k], 1, lo, h), hat(s[k], 2, lo, h), hat(s[k], 3, lo, h), hat(s[k], 4, lo, h) };
        for (uint8_t a = 0; a < 5; a++) { b[a] += r[a] * d[k]; for (uint8_t c = 0; c < 5; c++) A[a][c] += r[a] * r[c]; }
      }
      dr.pct[t] = 0;
      if (h <= 0 || !solve(5, A, b)) continue;
      float res = 0;
      for (uint8_t k = 0; k < n; k++) {
        const float f = b[0] + b[1] * hat(s[k], 1, lo, h) + b[2] * hat(s[k], 2, lo, h) + b[3] * hat(s[k], 3, lo, h) + b[4] * hat(s[k], 4, lo, h);
        res += sq(d[k] - f);
      }
      dr.pct[t] = constrain(100.0f * (1.0f - res / ss), 0.0f, 100.0f);
      if (dr.best < 0 || dr.pct[t] > dr.pct[dr.best]) { dr.best = t; for (uint8_t q = 0; q < 5; q++) bestb[q] = b[q]; blo = lo; bh = h; }
    }
    float second = 0;
    LOOP_ABC(t) if (t != dr.best) NOLESS(second, dr.pct[t]);
    if (dr.best < 0 || dr.pct[dr.best] < 50 || dr.pct[dr.best] - second < 20) { dr.verdict = 3; return; }
    dr.verdict = 2;

    // 3. where the best tower's error peaks -> carriage distance below its top switch (paper / probe height)
    const uint8_t t = dr.best;
    float peak_s = blo, peak_v = -1, mean = 0;
    for (uint8_t k = 0; k <= 32; k++) {
      const float sv = blo + k * (4 * bh) / 32;
      mean += bestb[1] * hat(sv, 1, blo, bh) + bestb[2] * hat(sv, 2, blo, bh) + bestb[3] * hat(sv, 3, blo, bh) + bestb[4] * hat(sv, 4, blo, bh);
    }
    mean /= 33;
    for (uint8_t k = 0; k <= 32; k++) {
      const float sv = blo + k * (4 * bh) / 32;
      const float f = bestb[1] * hat(sv, 1, blo, bh) + bestb[2] * hat(sv, 2, blo, bh) + bestb[3] * hat(sv, 3, blo, bh) + bestb[4] * hat(sv, 4, blo, bh) - mean;
      if (ABS(f) > peak_v) { peak_v = ABS(f); peak_s = sv; }
    }
    const float top = delta_height + SQRT(delta_diagonal_rod_2_tower[t] - sq(delta_tower[t].x) - sq(delta_tower[t].y));
    const float below = top - peak_s;                 // paper height (nozzle at Z0)
    dr.band_hi = 5 * lroundf(below / 5);
    dr.band_lo = 5 * lroundf((below - ABS(probe.offset.z)) / 5);   // probe height: the carriage ~|M851 Z| higher
  }

  // ---- Result ----
  static void dg_result_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 60000)) return;
    touch.clear();
    header(TR("傳動診斷", "Drive Check"), go_dg);
    canvas(0, HEADER_H, TFT_WIDTH, 140, C_BG);
    char v[48], a[16];
    static const char tn[3] = { 'X', 'Y', 'Z' };

    // Tower map, as seen from the front: X left front, Y right front, Z at the back
    const int16_t tx[3] = { 18, 110, 64 }, ty[3] = { 96, 96, 8 };
    for (uint8_t e = 0; e < 3; e++) {
      const uint8_t f = (e + 1) % 3;
      for (uint8_t k = 2; k < 30; k++) fill(tx[e] + 10 + (tx[f] - tx[e]) * k / 32, ty[e] + 10 + (ty[f] - ty[e]) * k / 32, 2, 2, C_DIM);
    }
    for (uint8_t t = 0; t < 3; t++) {
      const bool bad = dr.verdict == 2 && dr.best == t;
      fill(tx[t], ty[t], 22, 22, bad ? C_STOP : C_TILE);
      const char lab[2] = { tn[t], 0 };
      text_c(tx[t], ty[t] + 1, 22, F_M, bad ? C_BG : C_TEXT, bad ? C_STOP : C_TILE, lab);
    }
    text_c(4, 122, 124, F_S, C_MUTED, C_BG, TR("（機器前方）", "(front)"));

    // Verdict and numbers
    const int16_t rx = 140;
    if (!dr.verdict) {
      text(rx, 6, F_M, C_WARN, C_BG, TR("資料不足", "Not enough data"));
      sprintf_P(v, TR("重疊 %u 點，要 20 點以上", "%u shared points, need 20"), dr.n);   // drawn with F_S
      text(rx, 36, F_S, C_TEXT, C_BG, v);
    }
    else {
      if (dr.verdict == 1)      text(rx, 6, F_M, C_OK, C_BG, TR("傳動正常", "Drive OK"));
      else if (dr.verdict == 2) { sprintf_P(v, TR("%c 塔可疑", "%c tower suspect"), tn[dr.best]); text(rx, 6, F_M, C_STOP, C_BG, v); }   // drawn with F_M
      else                      text(rx, 6, F_M, C_WARN, C_BG, TR("誤差不集中", "Not one tower"));
      sprintf_P(v, TR("差異 %s（門檻 0.06）", "Diff %s (limit 0.06)"), f3(a, dr.rms));   // drawn with F_S
      text(rx, 36, F_S, C_TEXT, C_BG, v);
      sprintf_P(v, TR("%u 點", "%u points"), dr.n);   // drawn with F_S
      text(rx, 54, F_S, C_MUTED, C_BG, v);
      if (dr.verdict >= 2) {
        sprintf_P(v, PSTR("X %u%%  Y %u%%  Z %u%%"), unsigned(lroundf(dr.pct[0])), unsigned(lroundf(dr.pct[1])), unsigned(lroundf(dr.pct[2])));   // drawn with F_S
        text(rx, 76, F_S, C_TEXT, C_BG, v);
      }
      if (dr.verdict == 2) {
        text(rx, 98, F_S, C_TEXT, C_BG, TR("滑車離塔頂約", "Carriage below top"));
        sprintf_P(v, TR("%d - %d mm", "about %d - %d mm"), int(dr.band_lo), int(dr.band_hi));   // drawn with F_S
        text(rx, 116, F_S, C_STOP, C_BG, v);
      }
    }

    canvas(0, HEADER_H + 140, TFT_WIDTH, TFT_HEIGHT - HEADER_H - 140, C_BG);
    const char *l1 = nullptr, *l2 = nullptr;
    switch (dr.verdict) {
      case 0: l1 = TR("兩組資料要量在同一批點上。", "Both sets must cover the same points."); break;
      case 1: l1 = TR("差異在量測雜訊範圍內。", "The difference is within measuring noise.");
              l2 = TR("數字可以記下，日後比較磨耗。", "Note the number to compare later."); break;
      case 2: l1 = TR("請檢查這塔的皮帶（起毛、鬆緊）、", "Check this tower's belt (fraying, tension),");
              l2 = TR("皮帶輪、滑車和限位開關。", "pulley, carriage and endstop."); break;
      default: l1 = TR("誤差沒有集中在某一塔：先重做", "The error is not on one tower: redo");
               l2 = TR("探頭高度和校準，再量一次。", "probe height and calibration, then again."); break;
    }
    text(10, 10, F_S, C_TEXT, C_BG, l1);
    if (l2) text(10, 30, F_S, C_TEXT, C_BG, l2);
  }
  // v3.4.6 (GPT R2 F11): the paper step comes straight here; without a valid probe set it compared with zeros ("healthy")
  void go_dg_result() { if (!dg_ready()) { go_dg(); return; } dg_analyse(); ui.goto_screen(dg_result_screen); }

  // ---- Main page ----
  static void dg_analyse_btn() { if (dg_ready()) go_dg_result(); }
  static const char *dg_state(const bool ok, const float sig) {
    if (!ok) return TR("未量", "not yet");
    return dg_sig_ok(sig) ? TR("已量", "done") : TR("校準改過，要重量", "calibration changed, again");
  }
  static void dg_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 1000)) return;
    touch.clear();
    header(TR("傳動診斷", "Drive Check"), go_checks);
    canvas(0, HEADER_H, TFT_WIDTH, 144, C_BG);
    char v[64];
    text(10, 4,  F_S, C_TEXT, C_BG, TR("比較探頭和紙片在同一批點量到的高度，", "Compares probe and paper heights at the"));
    text(10, 22, F_S, C_TEXT, C_BG, TR("找出皮帶、滑車這類傳動的毛病。", "same points to find belt or carriage trouble."));
    sprintf_P(v, TR("1. 探頭網格：%s", "1. Probe mesh: %s"), dg_state(dg_pz_ok, dg_pz_sig));   // drawn with F_S
    text(10, 52, F_S, C_TEXT, C_BG, v);
    uint8_t pn = 0;
    if (dg_mm_ok) GRID_LOOP(i, j) if (!isnan(mm_z[i][j])) pn++;
    if (dg_mm_ok && dg_sig_ok(dg_mm_sig)) sprintf_P(v, TR("2. 紙片：已量 %u 點", "2. Paper: %u points"), pn);   // drawn with F_S
    else sprintf_P(v, TR("2. 紙片：%s", "2. Paper: %s"), dg_state(dg_mm_ok, dg_mm_sig));   // drawn with F_S
    text(10, 72, F_S, C_TEXT, C_BG, v);
    const char *hint;
    if (dg_ready()) hint = TR("兩組都好了，按「分析」。", "Both done: tap Analyze.");
    else if (!dg_pz_ok || !dg_sig_ok(dg_pz_sig))
      hint = dg_can_probe() ? TR("先做 1：噴嘴要冷，約 10 分鐘。", "Do 1 first (cold nozzle, ~10 min).")
                            : TR("噴嘴降到 50° 以下才能用探頭。", "Probe needs the nozzle below 50°.");
    else hint = TR("再做 2：紙片 25 點，約 10 分鐘。", "Then 2: paper, 25 points, ~10 min.");
    text(10, 100, F_S, C_ACCENT, C_BG, hint);
    text(10, 122, F_S, C_DIM, C_BG, TR("兩組之間不要做校準或改探頭高度。", "No calibration between the two."));

    const bool idle = !job_active();
    Btn p; p.icon = &qqs_i28_grid_dots; p.label = TR("1 探頭", "1 Probe"); p.enabled = idle && dg_can_probe();
    button(4, 180, 102, 56, p, dg_start_probe);
    Btn m; m.icon = &qqs_i28_ruler_measure; m.label = TR("2 紙片", "2 Paper"); m.enabled = idle;
    button(110, 180, 102, 56, m, go_mm_dg);
    Btn a; a.icon = &qqs_i28_chart_line; a.label = TR("分析", "Analyze"); a.fg = C_ACCENT; a.border = C_ACCENT; a.enabled = dg_ready();
    button(216, 180, 102, 56, a, dg_analyse_btn);
  }
  void go_dg() { ui.goto_screen(dg_screen); }

} // qqs

#endif // QQS_UI
