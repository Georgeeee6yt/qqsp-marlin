/**
 * QQS-Pro v3.2 — Z offset, endstop repeatability and manual delta calibration (G-code side).
 * See qqs_tools.h for the commands.
 */
#include "../../../inc/MarlinConfig.h"

#if ENABLED(QQS_UI)

#include "qqs_tools.h"
#include "qqs_settings.h"
#include "../../../module/motion.h"
#include "../../../module/delta.h"
#include "../../../module/planner.h"
#include "../../../module/stepper.h"
#include "../../../module/endstops.h"
#include "../../../module/settings.h"
#include "../../../gcode/gcode.h"
#include "../../../gcode/parser.h"
#include "../../../module/probe.h"
#include "../../../module/temperature.h"
#include "../../../MarlinCore.h"
#if HAS_SOUND
  #include "../../../libs/buzzer.h"
#endif
#include "../../../feature/bedlevel/bedlevel.h"
#include "../../marlinui.h"
#if HAS_BED_PROBE
  #include "../../../module/probe.h"
#endif

// motion.cpp (not in motion.h)
void do_homing_move(const AxisEnum axis, const float distance, const feedRate_t fr_mm_s, const bool final_approach);

namespace qqs {

  RepTest rep;
  CalResult cal_res;
  bool cal_active = false;

  // v3.2.27: centre, 12 points on r120 (every 30 deg from the X tower), 6 on r60. Outer points carry most of the
  // information on tower angles (calibration simulator, qqs_tools/calsim). The 13-point set: 0, odd edge points, inner.
  const float cal_pts[CAL_MAX_PTS][2] = {
    {    0.000f,    0.000f },   //  0 centre
    { -103.923f,  -60.000f },   //  1 edge 1 (210 deg, X tower)
    {  -60.000f, -103.923f },   //  2 edge 2 (240)
    {    0.000f, -120.000f },   //  3 edge 3 (270, between X and Y)
    {   60.000f, -103.923f },   //  4 edge 4 (300)
    {  103.923f,  -60.000f },   //  5 edge 5 (330, Y tower)
    {  120.000f,    0.000f },   //  6 edge 6 (0)
    {  103.923f,   60.000f },   //  7 edge 7 (30, between Y and Z)
    {   60.000f,  103.923f },   //  8 edge 8 (60)
    {    0.000f,  120.000f },   //  9 edge 9 (90, Z tower)
    {  -60.000f,  103.923f },   // 10 edge 10 (120)
    { -103.923f,   60.000f },   // 11 edge 11 (150, between Z and X)
    { -120.000f,    0.000f },   // 12 edge 12 (180)
    {   51.962f,   30.000f },   // 13 inner 1 (30)
    {    0.000f,   60.000f },   // 14 inner 2 (90)
    {  -51.962f,   30.000f },   // 15 inner 3 (150)
    {  -51.962f,  -30.000f },   // 16 inner 4 (210)
    {    0.000f,  -60.000f },   // 17 inner 5 (270)
    {   51.962f,  -30.000f },   // 18 inner 6 (330)
  };

  // =========================================================================
  // Endstop repeatability
  // =========================================================================

  float rep_range(const uint8_t t) {
    float lo = rep.pos[t][0], hi = lo;
    for (uint8_t k = 1; k < rep.n; k++) { NOLESS(hi, rep.pos[t][k]); NOMORE(lo, rep.pos[t][k]); }
    return hi - lo;
  }

  float rep_drift(const uint8_t t) {     // least-squares slope * (n - 1)
    const uint8_t n = rep.n;
    if (n < 2) return 0;
    float sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (uint8_t k = 0; k < n; k++) { sx += k; sy += rep.pos[t][k]; sxx += k * k; sxy += k * rep.pos[t][k]; }
    const float den = n * sxx - sx * sx;
    return den ? (n * sxy - sx * sy) / den * (n - 1) : 0;
  }

  // =========================================================================
  // Delta kinematics in double, for the calibration solve
  // =========================================================================

  struct DParams { double H, adj[3], R, ang[3]; };   // ang: M665 X/Y/Z tower angle trim (deg)

  // v3.4.7: the only double sin() / cos() in the firmware (4.9 KB of library). The towers stand at 210, 330 and 90 deg
  // plus a small trim: constants for the three, a short series for the trim, put together with the angle sums.
  // The constants are sin / cos of RADIANS(base) as before, with its float pi (idea: GPT), so that the answers stay the
  // same to the last digit shown. Error against sin() / cos(): 1e-13 mm up to 10 deg. Test: qqs_tools/calsim/towers_test.sh
  static void towers(const DParams &p, double tx[3], double ty[3]) {
    static const double c0[3] = { -0.8660253527878125, 0.8660254839219759, -4.371139000186241e-08 },
                        s0[3] = { -0.5000000883287371, -0.49999986119768824, 0.999999999999999 };
    LOOP_ABC(i) {
      const double x = RADIANS(p.ang[i]), q = x * x;
      const double s = x * (1 - q / 6 * (1 - q / 20 * (1 - q / 42 * (1 - q / 72 * (1 - q / 110))))),
                   c = 1 - q / 2 * (1 - q / 12 * (1 - q / 30 * (1 - q / 56 * (1 - q / 90 * (1 - q / 132)))));
      tx[i] = p.R * (c0[i] * c - s0[i] * s); ty[i] = p.R * (s0[i] * c + c0[i] * s);
    }
  }

  static double rod2(const uint8_t i) { const double l = delta_diagonal_rod + delta_diagonal_rod_trim[i]; return l * l; }

  // Carriage heights (in the frame set up by homing) for a nozzle position.
  static void ik(const double x, const double y, const double z, const DParams &p, double c[3]) {
    double tx[3], ty[3]; towers(p, tx, ty);
    LOOP_ABC(i) c[i] = z + sqrt(rod2(i) - sq(x - tx[i]) - sq(y - ty[i]));
  }

  // Nozzle Z for carriage heights c (trilateration, lower intersection).
  static double fk_z(const double c[3], const DParams &p) {
    double tx[3], ty[3]; towers(p, tx, ty);
    const double p1[3] = { tx[0], ty[0], c[0] };
    double ex[3] = { tx[1] - p1[0], ty[1] - p1[1], c[1] - p1[2] };
    const double d = sqrt(sq(ex[0]) + sq(ex[1]) + sq(ex[2]));
    LOOP_L_N(k, 3) ex[k] /= d;
    const double p13[3] = { tx[2] - p1[0], ty[2] - p1[1], c[2] - p1[2] };
    const double i = ex[0] * p13[0] + ex[1] * p13[1] + ex[2] * p13[2];
    double ey[3] = { p13[0] - i * ex[0], p13[1] - i * ex[1], p13[2] - i * ex[2] };
    const double j = sqrt(sq(ey[0]) + sq(ey[1]) + sq(ey[2]));
    LOOP_L_N(k, 3) ey[k] /= j;
    const double ez[3] = { ex[1] * ey[2] - ex[2] * ey[1], ex[2] * ey[0] - ex[0] * ey[2], ex[0] * ey[1] - ex[1] * ey[0] };
    const double r1 = rod2(0), r2 = rod2(1), r3 = rod2(2);
    const double X = (r1 - r2 + d * d) / (2 * d),
                 Y = (r1 - r3 + i * i + j * j) / (2 * j) - (i / j) * X,
                 Z = -sqrt(_MAX(0.0, r1 - X * X - Y * Y));
    return p1[2] + X * ex[2] + Y * ey[2] + Z * ez[2];
  }

  // Homed carriage height (frame) = IK(0, 0, H); physical carriage = endstop + adj.
  // A touch measured at (x, y, z) with params p0 is re-evaluated with params p.
  static double z_with(const double x, const double y, const double z, const DParams &p0, const DParams &p) {
    double c0[3], cnew[3], top0[3], top[3];
    ik(x, y, z, p0, c0);
    ik(0, 0, p0.H, p0, top0);
    ik(0, 0, p.H, p, top);
    LOOP_ABC(i) cnew[i] = c0[i] - top0[i] + p0.adj[i] - p.adj[i] + top[i];
    return fk_z(cnew, p);
  }

  // Thin-plate spline through n scattered values (v3.2.28, bed-shape mesh). Coordinates in units of 100 mm keep
  // the float system well scaled. w: n + 3 weights (n kernels, then 1, x, y). Simulator: best of IDW p2 / p4 / TPS.
  static float tps_u(const float r2) { return r2 > 1e-8f ? 0.5f * r2 * logf(r2) : 0; }
  bool tps_fit(const float *px, const float *py, const float *v, const uint8_t n, float *w) {
    const uint8_t N = n + 3;
    float A[CAL_MAX_PTS + 3][CAL_MAX_PTS + 4];
    LOOP_L_N(i, N) LOOP_L_N(j, N + 1) A[i][j] = 0;
    LOOP_L_N(i, n) {
      LOOP_L_N(j, n) A[i][j] = tps_u(sq((px[i] - px[j]) * 0.01f) + sq((py[i] - py[j]) * 0.01f));
      A[i][n] = 1; A[i][n + 1] = px[i] * 0.01f; A[i][n + 2] = py[i] * 0.01f;
      A[n][i] = 1; A[n + 1][i] = px[i] * 0.01f; A[n + 2][i] = py[i] * 0.01f;
      A[i][N] = v[i];
    }
    LOOP_L_N(c, N) {
      uint8_t piv = c;
      for (uint8_t q = c + 1; q < N; q++) if (ABS(A[q][c]) > ABS(A[piv][c])) piv = q;
      if (ABS(A[piv][c]) < 1e-9f) return false;
      if (piv != c) LOOP_L_N(k, N + 1) { const float t = A[c][k]; A[c][k] = A[piv][k]; A[piv][k] = t; }
      LOOP_L_N(q, N) if (q != c) {
        const float f = A[q][c] / A[c][c];
        LOOP_L_N(k, N + 1) A[q][k] -= f * A[c][k];
      }
    }
    LOOP_L_N(i, N) { w[i] = A[i][N] / A[i][i]; if (!isfinite(w[i])) return false; }   // v3.3.1: NaN passes the pivot test
    return true;
  }
  float tps_at(const float *px, const float *py, const float *w, const uint8_t n, const float x, const float y) {
    float s = w[n] + w[n + 1] * x * 0.01f + w[n + 2] * y * 0.01f;
    LOOP_L_N(k, n) s += w[k] * tps_u(sq((x - px[k]) * 0.01f) + sq((y - py[k]) * 0.01f));
    return s;
  }

  static float probe_z() { return TERN0(HAS_BED_PROBE, probe.offset.z); }

  bool cal_solve(const float z[], const uint8_t idx[], const uint8_t n) {
    DParams p0;
    p0.H = delta_height - probe_z();
    LOOP_ABC(i) { p0.adj[i] = delta_endstop_adj[i]; p0.ang[i] = delta_tower_angle_trim[i]; }
    p0.R = delta_radius;

    // Unknowns: H, adj X, adj Y, R, angle X, angle Y. Held: adj Z (the common part of the three adj is H) and
    // angle Z (turning all three towers together only turns the machine).
    constexpr uint8_t U = 6;
    DParams p = p0;
    double r[CAL_MAX_PTS], J[U][CAL_MAX_PTS];
    auto eval = [&](const DParams &q, double *out) {
      LOOP_L_N(k, n) out[k] = z_with(cal_pts[idx[k]][0], cal_pts[idx[k]][1], z[k], p0, q);
    };
    auto param = [](DParams &q, const uint8_t u) -> double & {
      switch (u) { case 0: return q.H; case 1: return q.adj[0]; case 2: return q.adj[1]; case 3: return q.R; case 4: return q.ang[0]; default: return q.ang[1]; }
    };
    LOOP_L_N(iter, 8) {
      eval(p, r);
      LOOP_L_N(u, U) {
        DParams q = p;
        const double h = 1e-4;
        param(q, u) += h;
        double rr[CAL_MAX_PTS];
        eval(q, rr);
        LOOP_L_N(k, n) J[u][k] = (rr[k] - r[k]) / h;
      }
      // Normal equations (J^T J) dq = -J^T r, Gauss-Jordan with partial pivoting
      double M[U][U + 1];
      LOOP_L_N(a, U) {
        LOOP_L_N(b, U) { double s = 0; LOOP_L_N(k, n) s += J[a][k] * J[b][k]; M[a][b] = s; }
        double g = 0; LOOP_L_N(k, n) g -= J[a][k] * r[k]; M[a][U] = g;
      }
      LOOP_L_N(c, U) {
        uint8_t piv = c;
        for (uint8_t q = c + 1; q < U; q++) if (ABS(M[q][c]) > ABS(M[piv][c])) piv = q;
        if (ABS(M[piv][c]) < 1e-12) return false;
        if (piv != c) LOOP_L_N(k, U + 1) { const double t = M[c][k]; M[c][k] = M[piv][k]; M[piv][k] = t; }
        LOOP_L_N(q, U) if (q != c) {
          const double f = M[q][c] / M[c][c];
          LOOP_L_N(k, U + 1) M[q][k] -= f * M[c][k];
        }
      }
      LOOP_L_N(u, U) param(p, u) += M[u][U] / M[u][u];
    }

    eval(p, r);
    cal_res.resid_max = 0;
    LOOP_L_N(k, n) { cal_res.resid[k] = r[k]; cal_res.idx[k] = idx[k]; NOLESS(cal_res.resid_max, float(ABS(r[k]))); }
    cal_res.n = n;

    // Normalise: highest adjustment = 0 (moving all three by k is the same as moving H by k)
    const double k = _MAX(p.adj[0], _MAX(p.adj[1], p.adj[2]));
    LOOP_ABC(i) { cal_res.adj[i] = p.adj[i] - k; cal_res.ang[i] = p.ang[i]; }
    cal_res.H = p.H - k + probe_z();
    cal_res.R = p.R;
    // Sanity: refuse wild answers (bad measurements). v3.3.1: NaN / Inf first (every comparison with NaN is false)
    if (!isfinite(cal_res.H) || !isfinite(cal_res.R) || !isfinite(cal_res.resid_max)) return false;
    LOOP_ABC(i) if (!isfinite(cal_res.adj[i]) || !isfinite(cal_res.ang[i])) return false;
    if (ABS(cal_res.H - delta_height) > 5 || ABS(cal_res.R - delta_radius) > 5) return false;
    LOOP_ABC(i) if (cal_res.adj[i] < -5 || ABS(cal_res.ang[i]) > 3) return false;
    return true;
  }

} // namespace qqs

using namespace qqs;

// ===========================================================================
// M2003: first-layer offset
// ===========================================================================

void qqs_M2003() {
  const float d = parser.floatval('D');
  const bool save = parser.seen_test('S'), nomove = parser.seen_test('N');
  planner.synchronize();
  qqs_settings.layer_offset += d;
  delta_height -= d;
  // recalc_delta_settings() ends in set_all_unhomed(), which skipped the shift below and left the machine
  // silently unhomed after every Z offset tap. Changing H only moves the Z frame (the carriage maths don't
  // use H), and the shift below keeps current_position true, so the homed state stays valid.
  const main_axes_bits_t homed = axes_homed, trusted = axes_trusted;
  recalc_delta_settings();
  axes_homed = homed; axes_trusted = trusted;
  // Homing sets up the carriage frame from H, so redo that shift by hand: the same commanded Z
  // is now D higher. Re-declare where we are (no motion), then go back to the commanded Z.
  if (d && !nomove && all_axes_homed()) {
    const float z = current_position.z;
    current_position.z -= d;
    sync_plan_position();
    do_blocking_move_to_z(z, 5);
  }
  if (save) { qqs_save_ok = settings.save(); qqs_save_seq++; }   // v3.4.6 (GPT R2 F10): with the result flags the wizard waits for
}

// ===========================================================================
// M2005: endstop repeatability
// ===========================================================================

void qqs_M2005() {
  rep.n = qqs_settings.test_count == 10 ? 10 : 5;
  rep.abort = false; rep.done = false; rep.running = true;
  LOOP_ABC(t) LOOP_L_N(k, REP_MAX) rep.pos[t][k] = 0;

  planner.synchronize();
  gcode.process_subcommands_now(F("G28"));

  // The approach speed is G28's final one (homing feedrate / bump divisor): that is the repeatability G28 gets.
  const feedRate_t fr_down = 20, fr_up = get_homing_bump_feedrate(Z_AXIS);
  endstops.enable(true);
  LOOP_ABC(t) {
    if (rep.abort) break;
    rep.tower = t;
    const AxisEnum ax = AxisEnum(t);
    float at = 0;
    // k = 0 is the seed bump (from the homed position, which is the M666 offset below the switch): not recorded.
    for (uint8_t k = 0; k <= rep.n && !rep.abort; k++) {
      rep.sample = k;
      do_homing_move(ax, -5, fr_down, false);
      do_homing_move(ax, 10, fr_up, true);          // starts from 0, stops at the switch
      const float travel = stepper.triggered_position(ax) * planner.mm_per_step[ax];
      if (k) { at += travel - 5; rep.pos[t][k - 1] = at; }
    }
  }
  endstops.not_homing();
  gcode.process_subcommands_now(F("G28"));
  rep.running = false;
  rep.done = !rep.abort;
}

// ===========================================================================
// M2006: manual calibration moves
// ===========================================================================

// v3.2.28: the paper test runs with bed leveling off (a mesh would shift every point); on the way out leveling goes
// back to how it was, or on, if M2006 M has just made a mesh.
static bool cal_lev_was = false;
TERN_(HAS_SOFTWARE_ENDSTOPS, static bool cal_se_was = true);

static void cal_frame(const bool enter) {
  if (enter == cal_active) return;
  #if HAS_LEVELING
    if (enter) { cal_lev_was = planner.leveling_active; set_bed_leveling_enabled(false); }
  #endif
  delta_height += enter ? qqs_settings.layer_offset : -qqs_settings.layer_offset;
  recalc_delta_settings();
  cal_active = enter;
  TERN_(HAS_SOFTWARE_ENDSTOPS, soft_endstop._loose = enter);   // the paper test may go below Z0 (down to -2)
  // v3.3.2 fix (George: below Z0 every paper step went up to Z0 first, then down): on a delta
  // do_blocking_move_to() makes a (zero length) XY move that goes through apply_motion_limits(), which looks at
  // soft_endstop._enabled only, not _loose, and clamps Z to 0. Off in the calibration frame: M2006 keeps its own
  // floor (-2, -40 for the probe height step) and do_blocking_move_to() still checks the reach.
  #if HAS_SOFTWARE_ENDSTOPS
    if (enter) { cal_se_was = soft_endstop._enabled; soft_endstop._enabled = false; }
    else soft_endstop._enabled = cal_se_was;
  #endif
  #if HAS_LEVELING
    if (!enter) set_bed_leveling_enabled(cal_lev_was);   // G28 after this keeps it (RESTORE_LEVELING_AFTER_G28)
  #endif
}

#if ENABLED(AUTO_BED_LEVELING_BILINEAR)
// M2006 M (v3.2.28): what the geometry cannot explain is the bed's own shape. Turn the last solve's leftover at each
// measured point (bed height there, with the new values) into the bilinear mesh, inverse-distance weighted, and use
// it. Leftover <= 0.03 mm: no shape worth correcting, and an older mesh no longer matches the new geometry: clear it.
static void cal_make_mesh() {
  // Leftover within the paper test's own noise (simulator: +-0.03 per touch gives ~0.03): a mesh would only add
  // that noise, and an older mesh no longer matches the new geometry: clear it.
  if (cal_res.n < 4 || cal_res.resid_max <= 0.05f) { bedlevel.reset(); cal_lev_was = false; return; }
  float px[CAL_MAX_PTS], py[CAL_MAX_PTS], v[CAL_MAX_PTS], w[CAL_MAX_PTS + 3];
  LOOP_L_N(k, cal_res.n) { px[k] = cal_pts[cal_res.idx[k]][0]; py[k] = cal_pts[cal_res.idx[k]][1]; v[k] = cal_res.resid[k]; }
  if (!tps_fit(px, py, v, cal_res.n, w)) { bedlevel.reset(); cal_lev_was = false; return; }
  constexpr float lim = DELTA_PRINTABLE_RADIUS - (PROBING_MARGIN);   // same span as G29 on this delta
  const xy_pos_t spacing = { 2 * lim / (GRID_MAX_POINTS_X - 1), 2 * lim / (GRID_MAX_POINTS_Y - 1) }, start = { -lim, -lim };
  bedlevel.set_grid(spacing, start);
  LOOP_L_N(gx, GRID_MAX_POINTS_X) LOOP_L_N(gy, GRID_MAX_POINTS_Y)
    bedlevel.z_values[gx][gy] = tps_at(px, py, w, cal_res.n, start.x + gx * spacing.x, start.y + gy * spacing.y);
  bedlevel.refresh_bed_level();
  cal_lev_was = true;                            // cal_frame(false) turns it on
}
#endif

// Travel at Z5 (coming down from the top after G28 at the centre first: the towers' points
// aren't reachable up there), then down to z.
static void go_xy(const float x, const float y, const float z, const float approach_fr) {
  constexpr float travel = 5;
  if (current_position.z > travel + 0.01f) do_blocking_move_to_z(travel, 50);
  else if (current_position.z < travel)    do_blocking_move_to_z(travel, 10);
  do_blocking_move_to_xy(x, y, 80);
  do_blocking_move_to_z(z, approach_fr);
}
static void go_point(const uint8_t i, const float z, const float approach_fr) { go_xy(cal_pts[i][0], cal_pts[i][1], z, approach_fr); }

#if ENABLED(AUTO_BED_LEVELING_BILINEAR)
namespace qqs {
  float mm_z[GRID_MAX_POINTS_X][GRID_MAX_POINTS_Y];
  float dg_pz[GRID_MAX_POINTS_X][GRID_MAX_POINTS_Y];
  float dg_pz_sig = 0, dg_mm_sig = 0;
  bool dg_pz_ok = false, dg_mm_ok = false;
  // v3.4.0: one number for the geometry both drive-check data sets were measured with (H without the layer offset,
  // radius, rods, endstop offsets, angle trims); any calibration in between changes it.
  float geo_sig() {
    const float h = delta_height - (cal_active ? qqs_settings.layer_offset : 0);
    // v3.4.6 (GPT R2 F11): not whole numbers: H +0.30 with R -0.10 gave the same sum (1 : 3)
    return h + delta_radius * 3.137f + delta_diagonal_rod * 7.219f
         + delta_endstop_adj.a * 11.093f + delta_endstop_adj.b * 13.171f + delta_endstop_adj.c * 17.057f
         + delta_tower_angle_trim.a * 19.211f + delta_tower_angle_trim.b * 23.119f + delta_tower_angle_trim.c * 29.173f;
  }
}
// M2006 W (v3.2.44): the manual mesh. Same grid as G29 on this delta; the cells the UI left NAN are extrapolated
// from the measured ones, like G29 does with the points out of the probe's reach.
static void mm_make_mesh() {
  constexpr float lim = DELTA_PRINTABLE_RADIUS - (PROBING_MARGIN);
  const xy_pos_t spacing = { 2 * lim / (GRID_MAX_POINTS_X - 1), 2 * lim / (GRID_MAX_POINTS_Y - 1) }, start = { -lim, -lim };
  bedlevel.set_grid(spacing, start);
  GRID_LOOP(x, y) bedlevel.z_values[x][y] = qqs::mm_z[x][y];
  bedlevel.extrapolate_unprobed_bed_level();
  bedlevel.refresh_bed_level();
  cal_lev_was = true;                            // cal_frame(false) turns it on
}
#endif

static void bed_back();   // v3.2.40, M2007 section

void qqs_M2006() {
  planner.synchronize();

  if (parser.seen('S')) {                       // enter / leave
    cal_frame(parser.value_bool());
    gcode.process_subcommands_now(F("G28"));
    // v3.3.1 T: then straight down to Z<T> at travel speed, absolute whatever G90 / G91 is (wizard rough Z0)
    if (parser.seenval('T')) do_blocking_move_to_z(parser.value_linear_units(), 50);
    return;
  }

  if (parser.seen_test('M')) {                  // bed-shape mesh from the last solve (before M2006 S0)
    TERN_(AUTO_BED_LEVELING_BILINEAR, cal_make_mesh());
    return;
  }

  if (parser.seen_test('A')) {                  // apply the solved values (calibration frame)
    delta_height = cal_res.H;
    LOOP_ABC(i) delta_endstop_adj[i] = cal_res.adj[i];
    delta_radius = cal_res.R;
    LOOP_ABC(i) delta_tower_angle_trim[i] = cal_res.ang[i];   // v3.2.27
    recalc_delta_settings();
    gcode.process_subcommands_now(F("G28"));
    return;
  }

  if (parser.seen_test('B')) { bed_back(); return; }   // v3.2.40: probe height done (the bed the job raised)

  if (parser.seen_test('W')) {                  // v3.2.44: manual mesh from qqs::mm_z (before M2006 S0)
    TERN_(AUTO_BED_LEVELING_BILINEAR, mm_make_mesh());
    return;
  }

  // v3.3.0 Q: tuning wizard path B, rough Z0 before the manual calibration (it travels at Z5 and drops to Z1.5:
  // an H that is 1.5 mm off is already in the bed). In the calibration frame: the paper found the bed at this Z,
  // so make it Z0 by moving H; leaving the frame (S0) homes.
  if (parser.seen_test('Q')) {
    if (qqs::cal_active && all_axes_homed()) { delta_height -= current_position.z; recalc_delta_settings(); }
    return;
  }

  if (!all_axes_homed()) gcode.process_subcommands_now(F("G28"));
  // v3.2.40 F: probe height paper step, which starts a probe length up and may need well below Z0 (wrong H)
  const float z = parser.seenval('Z') ? _MAX(parser.seen_test('F') ? -40.0f : -2.0f, parser.value_float()) : 1.5f;

  // v3.2.44: X and Y given = a free point (manual mesh) instead of calibration point P / R <i>
  const bool xy = parser.seenval('X') && parser.seenval('Y');
  const float px = xy ? parser.floatval('X') : 0, py = xy ? parser.floatval('Y') : 0;

  if (parser.seenval('R')) {                    // re-home and come back to the same height
    const uint8_t i = _MIN(parser.value_byte(), CAL_MAX_PTS - 1);
    do_blocking_move_to_z(_MAX(current_position.z, 5.0f), 10);
    gcode.process_subcommands_now(F("G28"));
    if (xy) go_xy(px, py, z + 1, 10); else go_point(i, z + 1, 10);
    do_blocking_move_to_z(z, 1);
    return;
  }

  if (xy) { go_xy(px, py, z, 10); return; }     // go to a free point

  if (parser.seenval('P')) {                    // go to a point
    go_point(_MIN(parser.value_byte(), CAL_MAX_PTS - 1), z, 10);
    return;
  }

  // Plain Z adjust
  if (z > current_position.z && qqs_settings.one_way_approach) do_blocking_move_to_z(z + 0.2f, 5);
  do_blocking_move_to_z(z, 5);
}

// ===========================================================================
// M2007: v3.3 probe tools
// ===========================================================================

namespace qqs { ProbeJob pj; }
float qqs_g33_sd = NAN;   // set by G33 when it reports "Calibration OK"
bool qqs_g29_new = false; // v3.3.1: set by G29 when it copies a new mesh in
bool qqs_probe_hold = false;   // M2007 A: probe stays "deployed" (probe.cpp skips deploy / stow)
bool qqs_wz_notap = false;     // v3.3.0: tuning wizard path A after Probe Height: the next gate skips the tap
volatile uint16_t qqs_probe_n = 0;

namespace qqs { MeshProgress mp; }
bool qqs::MeshProgress::reachable(const uint8_t i, const uint8_t j) const {
  return probe.can_reach(lfx + spx * i, lfy + spy * j);
}
void qqs_g29_begin(const float lfx, const float lfy, const float spx, const float spy, const uint8_t nx, const uint8_t ny) {
  if (uint16_t(nx) * ny > 8 * sizeof(mp.done)) { mp.nx = 0; return; }
  mp.lfx = lfx; mp.lfy = lfy; mp.spx = spx; mp.spy = spy; mp.nx = nx; mp.ny = ny;
  mp.ix = mp.iy = -1; mp.n_done = 0; mp.t_first = mp.t_last = 0;
  ZERO(mp.done);
  uint8_t t = 0;
  for (uint8_t j = 0; j < ny; j++) for (uint8_t i = 0; i < nx; i++) if (mp.reachable(i, j)) t++;
  mp.total = t;
}
void qqs_g29_at(const uint8_t ix, const uint8_t iy) { if (mp.nx) { mp.ix = ix; mp.iy = iy; } }
void qqs_g29_done(const uint8_t ix, const uint8_t iy) {
  if (!mp.nx || ix >= mp.nx || iy >= mp.ny) return;
  const uint8_t k = iy * mp.nx + ix;
  if (!TEST(mp.done[k >> 3], k & 7)) { SBI(mp.done[k >> 3], k & 7); mp.n_done++; }
  mp.t_last = millis(); if (!mp.t_first) mp.t_first = mp.t_last;
  mp.ix = mp.iy = -1;
}

static void pj_begin(const char kind) {
  pj.kind = kind; pj.ok = false; pj.done = false; pj.running = true;
  pj.start_ms = millis(); pj.end_ms = 0;
  pj.gate = ProbeJob::GATE_OK; pj.bed0 = -1; pj.soak_s = 0;
}
// v3.2.40: the bed back to its target from before the job ('P' that worked: after the paper step, M2006 B)
static void bed_back() {
  if (pj.bed0 >= 0) { thermalManager.setTargetBed(pj.bed0); pj.bed0 = -1; }
}
// v3.2.45: Cancel during G33 / G29 cannot stop them midway; once they end, a cancelled job reads the saved values
// back (what it changed was only in RAM), so "nothing changed" on the result is true. Then home as before.
static void work_home() {
  if (pj.abort) settings.load();
  gcode.process_subcommands_now(F("G28"));
}

static void pj_end(const bool ok) {
  qqs_wz_notap = false;                         // v3.3.0: one job only
  if (pj.kind != 'P' || !ok) bed_back();
  pj.ok = ok; pj.running = false; pj.done = true; pj.end_ms = millis();
}

// G33 in the calibration frame, old / new values into pj. Returns whether G33 got a result.
static bool do_g33(const uint8_t pts) {
  pj.oldH = delta_height; pj.oldR = delta_radius;
  LOOP_ABC(i) { pj.old_adj[i] = delta_endstop_adj[i]; pj.old_ang[i] = delta_tower_angle_trim[i]; }
  pj.sd[0] = 0;
  pj.had_mesh = bedlevel.has_mesh();
  cal_frame(true);
  char cmd[16];
  sprintf_P(cmd, PSTR("G33 P%u"), constrain(pts, 2, 10));
  qqs_g33_sd = NAN;
  gcode.process_subcommands_now(cmd);
  const bool ok = !isnan(qqs_g33_sd);          // G33 got to "Calibration OK" (probe failures return before)
  if (ok) { const uint32_t u = uint32_t(constrain(lroundf(qqs_g33_sd * 1000.0f), 0L, 99999L)); sprintf_P(pj.sd, PSTR("%u.%03u"), unsigned(u / 1000) % 100, unsigned(u % 1000)); }
  cal_frame(false);                             // put the layer offset back into the new H
  pj.newH = delta_height; pj.newR = delta_radius;
  LOOP_ABC(i) { pj.new_adj[i] = delta_endstop_adj[i]; pj.new_ang[i] = delta_tower_angle_trim[i]; }
  return ok;
}

// G28 + G29 in the calibration frame. Returns whether THIS G29 made a mesh and it is on.
// v3.3.1: a G29 that fails (probe miss) keeps an older mesh with the same grid, so has_mesh() alone was a false
// "done"; the older mesh still stays in use, as upstream does.
static bool do_g29() {
  cal_frame(true);
  qqs_g29_new = false;
  gcode.process_subcommands_now(F("G28\nG29"));
  // v3.2.40: cal_frame(false) puts back the leveling state from before; after a G33 (it clears the mesh) or with
  // no mesh that was "off", which switched the mesh G29 had just made off again. A new mesh is meant to be used.
  // v3.3.2 (issue #2 follow-up): only a mesh THIS G29 made is switched on; a failed G29 leaves leveling as it was
  if (qqs_g29_new) cal_lev_was = true;
  cal_frame(false);
  #if ENABLED(AUTO_BED_LEVELING_BILINEAR)
    if (qqs_g29_new) {                          // v3.4.0: keep this probe mesh for the drive check
      GRID_LOOP(i, j) qqs::dg_pz[i][j] = bedlevel.z_values[i][j];
      qqs::dg_pz_sig = qqs::geo_sig(); qqs::dg_pz_ok = true;
    }
  #endif
  return qqs_g29_new && bedlevel.has_mesh() && planner.leveling_active;
}

// Wait (UI running) for the probe to go untriggered -> triggered (20 ms stable). false = cancelled.
static bool wait_probe_tap() {
  KEEPALIVE_STATE(PAUSED_FOR_USER);
  bool was_free = false;
  millis_t on_ms = 0;
  while (!pj.abort) {
    idle();
    if (!PROBE_TRIGGERED()) { was_free = true; on_ms = 0; continue; }
    if (!was_free) continue;
    if (!on_ms) on_ms = millis();
    else if (ELAPSED(millis(), on_ms + 20)) return true;
  }
  return false;
}

// Short quick move up after the tap: Z+5 at 3000 mm/s^2 (limits restored afterwards)
static void tap_lift() {
  // v3.2.41: no more 3000 mm/s2 / 50 mm/s jolt (it shook the magnetic probe seat right after the tap): the
  // normal travel acceleration and 20 mm/s still clear the hand in well under a second
  do_blocking_move_to_z(current_position.z + 5, 20);
}

// The probe gate (George, v3.2.18): the probe is put on by hand, so first make sure it sits right.
// Home, centre, down 20 mm; wait for a tap on the probe; up 5 mm; 5 s countdown; then (check) probe the
// centre 5 times: range <= 0.02 go on, <= 0.04 ask, more (or a probe failure) stop.
// GATE_OK leaves the probe "held" (no deploy / stow prompts) for the work that follows.
#define GATE_PROBES 5
#define GATE_GOOD   0.02f
#define GATE_MAX    0.04f
static uint8_t probe_gate(const bool check) {
  pj.abort = false; pj.chk = NAN; pj.answer = 0;
  // v3.2.40: the bed as for printing before anything is measured (a cold bed has another shape), then the
  // calibration soak (機器參數). The nozzle stays off (probe tools: hotend cooling, Temperature asks qqs).
  pj.stage = ProbeJob::AS_HEAT;
  if (thermalManager.degTargetBed() < QQS_PROBE_BED) {
    pj.bed0 = thermalManager.degTargetBed();
    thermalManager.setTargetBed(QQS_PROBE_BED);
  }
  {
    KEEPALIVE_STATE(NOT_BUSY);
    while (thermalManager.degBed() < thermalManager.degTargetBed() - 1 && !pj.abort) idle();
    const millis_t end = millis() + uint32_t(qqs_settings.soak_minutes) * 60000UL;
    while (PENDING(millis(), end) && !pj.abort) { pj.soak_s = (end - millis()) / 1000 + 1; idle(); }
    pj.soak_s = 0;
  }
  if (pj.abort) return ProbeJob::GATE_CANCEL;
  pj.stage = ProbeJob::AS_HOME;
  gcode.process_subcommands_now(F("G28"));
  do_blocking_move_to_xy(0, 0, 80);
  if (qqs_wz_notap) {
    // v3.3.0 tuning wizard, path A (George 2026-12-16): the tap on the probe stays only in the first step (Probe
    // Height). Here the usual "fit the probe" prompt (deploy) is the hand-off; the 5-probe check below still runs.
    qqs_probe_hold = false;
    // v3.4.2 (George: the prompt and its beep were gone): Probe::set_deployed() returns at once when
    // endstops.z_probe_enabled already equals the request, so the probe signal must be OFF here or the
    // "fit the probe" prompt never shows and nothing waits for the person.
    endstops.enable_z_probe(false);
    // (the deploy prompt beeps by itself: Marlin's OKAY_BUZZ in probe.cpp; it waits for Continue)
    probe.deploy();
    if (pj.abort) return ProbeJob::GATE_CANCEL;
  }
  else {
    do_blocking_move_to_z(current_position.z - 20, 20);
    pj.stage = ProbeJob::AS_WAIT;
    TERN_(HAS_SOUND, BUZZ(500, 2400));                // v3.3.2: heated and homed, waiting for the tap (people walk away)
    if (!wait_probe_tap()) return ProbeJob::GATE_CANCEL;
    tap_lift();
    TERN_(HAS_SOUND, BUZZ(500, 2400));
    pj.stage = ProbeJob::AS_COUNT;
    for (uint8_t c = 5; c && !pj.abort; c--) {
      pj.count = c;
      const millis_t end = millis() + 1000;
      while (PENDING(millis(), end) && !pj.abort) idle();
    }
    if (pj.abort) return ProbeJob::GATE_CANCEL;
  }
  qqs_probe_hold = true;                      // the probe is on: no deploy / stow prompts until the end
  endstops.enable_z_probe(true);
  if (!check) return ProbeJob::GATE_OK;

  pj.stage = ProbeJob::AS_CHECK;
  pj.n = GATE_PROBES; pj.i = 0;
  float lo = 999, hi = -999;
  for (uint8_t k = 0; k < GATE_PROBES; k++) {
    const float z = probe.probe_at_point(0, 0, PROBE_PT_RAISE, 0, true, false);
    if (isnan(z)) return ProbeJob::GATE_FAIL;
    pj.z[k] = z; pj.i = k + 1;
    NOMORE(lo, z); NOLESS(hi, z);
    if (pj.abort) return ProbeJob::GATE_CANCEL;
  }
  pj.chk = hi - lo;
  if (pj.chk > GATE_MAX) return ProbeJob::GATE_FAIL;
  if (pj.chk > GATE_GOOD) {                   // ask: go on or stop
    pj.answer = 0;
    pj.stage = ProbeJob::AS_ASK;
    KEEPALIVE_STATE(PAUSED_FOR_USER);
    while (!pj.answer && !pj.abort) idle();
    if (pj.answer != 1) return ProbeJob::GATE_STOP;
  }
  return ProbeJob::GATE_OK;
}

// After a gate that did not pass: let go of the probe, home, end the job (no "take it off" prompt: on a
// failed check it is to be put on again anyway).
static void gate_end(const uint8_t g) {
  qqs_probe_hold = false;
  endstops.enable_z_probe(false);
  pj.gate = g;
  pj.stage = ProbeJob::AS_DONE;
  gcode.process_subcommands_now(F("G28"));
  pj_end(false);
}

// The work is done: the probe comes off (prompt), home.
static void probe_off() {
  qqs_probe_hold = false;
  endstops.enable_z_probe(true);              // so stow() really asks to take it off
  pj.stage = ProbeJob::AS_STOW;
  probe.stow();
}

void qqs_M2007() {
  planner.synchronize();
  pj.gate = ProbeJob::GATE_OK;

  if (parser.seen('R')) {                       // repeatability at the centre
    const uint8_t n = constrain(parser.value_byte() ?: 10, 2, PRB_MAX);
    pj_begin('R');
    const uint8_t g = probe_gate(false);        // this IS the check: no 5-probe gate before it
    if (g != ProbeJob::GATE_OK) { gate_end(g); return; }
    pj.stage = ProbeJob::AS_WORK;
    pj.n = n; pj.i = 0;
    bool ok = true;
    for (uint8_t k = 0; k < pj.n && !pj.abort; k++) {
      const float z = probe.probe_at_point(0, 0, PROBE_PT_RAISE, 0, true, false);
      if (isnan(z)) { ok = false; break; }
      pj.z[k] = z; pj.i = k + 1;
    }
    probe_off();
    gcode.process_subcommands_now(F("G28"));
    pj.stage = ProbeJob::AS_DONE;
    pj_end(ok && pj.i == pj.n && !pj.abort);
    return;
  }

  if (parser.seen_test('H')) {                  // probe height, step 1 (H: 'P' is the G33 points of C / A)
    pj_begin('P');
    const uint8_t g = probe_gate(true);
    if (g != ProbeJob::GATE_OK) { gate_end(g); return; }
    pj.stage = ProbeJob::AS_WORK;
    cal_frame(true);
    gcode.process_subcommands_now(F("G28"));
    pj.measured = probe.probe_at_point(0, 0, PROBE_PT_RAISE, 0, true, false);
    // v3.2.40: where the nozzle was when the probe touched: the bed is one real probe length below it, whatever
    // M851 and H say now, so the paper step starts there and goes down (it used to go to Z1: 5 mm of wrong
    // M851 or H put that into the bed, or out of the -2..+5 range)
    pj.trig_z = pj.measured - probe.offset.z;
    probe_off();
    pj.stage = ProbeJob::AS_WORK;
    // v3.4.7 (GPT R4 F18): Cancel counts to the last move (they run the UI); it used to go on to the paper step
    bool ok = !isnan(pj.measured) && !pj.abort;
    if (ok) {
      do_blocking_move_to_z(_MAX(current_position.z, pj.trig_z), 10);
      if (!pj.abort) do_blocking_move_to_xy(0, 0, 80);
      if (!pj.abort) do_blocking_move_to_z(pj.trig_z, 5);
      ok = !pj.abort;
    }
    if (!ok) {
      cal_frame(false);   // v3.4.6 (GPT R2 F09): only the paper step needs the frame (soft endstops are off in it)
      if (pj.abort) { pj.stage = ProbeJob::AS_DONE; gcode.process_subcommands_now(F("G28")); }   // the probe is off by now
    }
    pj_end(ok);
    return;
  }

  if (parser.seen_test('C')) {                  // delta auto calibration
    const uint8_t pts = parser.byteval('P', 3);
    pj_begin('C');
    const uint8_t g = probe_gate(true);
    if (g != ProbeJob::GATE_OK) { gate_end(g); return; }
    pj.stage = ProbeJob::AS_WORK;
    const bool ok = do_g33(pts);
    probe_off();
    work_home();
    pj.stage = ProbeJob::AS_DONE;
    pj_end(ok);
    return;
  }

  if (parser.seen_test('U')) {                  // undo the last calibration: G33 also cleared the mesh, so reload everything
    settings.load();
    gcode.process_subcommands_now(F("G28"));
    return;
  }

  if (parser.seen_test('M')) {                  // bilinear mesh
    pj_begin('M');
    const uint8_t g = probe_gate(true);
    if (g != ProbeJob::GATE_OK) { gate_end(g); return; }
    pj.stage = ProbeJob::AS_WORK;
    const bool ok = do_g29();
    probe_off();
    work_home();                                 // leveling stays on (RESTORE_LEVELING_AFTER_G28)
    pj.stage = ProbeJob::AS_DONE;
    pj_end(ok);
    return;
  }

  if (parser.seen_test('A')) {                  // one go: tap the probe, G33, G29
    pj_begin('A');
    pj.g33_ok = pj.mesh_ok = false;
    const uint8_t pts = parser.byteval('P', 3);
    const uint8_t g = probe_gate(true);
    if (g != ProbeJob::GATE_OK) { gate_end(g); return; }
    const bool go = true;
    {
      pj.stage = ProbeJob::AS_G33;
      gcode.process_subcommands_now(F("G28"));
      pj.g33_ok = do_g33(pts);
      if (pj.g33_ok && !pj.abort) {             // G33 ends homed (at the top): G29 starts from there
        pj.stage = ProbeJob::AS_G29;
        pj.mesh_ok = do_g29();
      }
      probe_off();
    }
    work_home();
    pj.stage = ProbeJob::AS_DONE;
    pj_end(go && pj.g33_ok && pj.mesh_ok);
    return;
  }
}

#endif // QQS_UI
