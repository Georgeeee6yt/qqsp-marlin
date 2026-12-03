// Host test: the firmware's calibration solver (copied verbatim from qqs_tools.cpp) against a virtual
// machine that moves like Marlin 2.1.2.1 (DELTA_Z inverse kinematics, homing: carriages at switch + M666,
// homed nozzle Z = delta_height - probe.offset.z).
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <random>
#include <algorithm>
#include <vector>
#include <functional>
#define LOOP_ABC(i) for (uint8_t i = 0; i < 3; i++)
#define LOOP_L_N(i, n) for (uint8_t i = 0; i < (n); i++)
#define RADIANS(d) ((d) * M_PI / 180.0)
#define ABS(x) std::fabs(x)
template <class A, class B> static auto _MAX(A a, B b) { return a > b ? a : b; }
#define NOLESS(v, n) do { if ((v) < (n)) (v) = (n); } while (0)
template <class T> static T sq(T x) { return x * x; }
#define CAL_MAX_PTS 7
// firmware state (what the printer believes)
float delta_height, delta_radius, delta_diagonal_rod = 280;
float delta_endstop_adj[3], delta_tower_angle_trim[3], delta_diagonal_rod_trim[3];
struct { struct { float z; } offset; } probe = { { -17.2f } };
#define HAS_BED_PROBE 1
#define TERN0(a, b) (b)
namespace qqs {
  struct CalResult { float H, adj[3], R; float resid[CAL_MAX_PTS]; float resid_max; } cal_res;
#include "pts.inc"
#include "solver_body.inc"
}
using namespace qqs;

// ---- the real machine ----
struct Machine { double H, adj[3], R, L[3], ang[3], probe_z; };   // "true" values
static const double base_deg[3] = { 210, 330, 90 };
static void m_towers(const Machine &m, double tx[3], double ty[3]) {
  for (int i = 0; i < 3; i++) { double a = RADIANS(base_deg[i] + m.ang[i]); tx[i] = m.R * cos(a); ty[i] = m.R * sin(a); }
}
// Marlin DELTA_Z with arbitrary geometry
static void ikg(double x, double y, double z, double R, const double ang[3], const double L[3], double c[3]) {
  for (int i = 0; i < 3; i++) { double a = RADIANS(base_deg[i] + ang[i]);
    c[i] = z + sqrt(L[i] * L[i] - sq(x - R * cos(a)) - sq(y - R * sin(a))); }
}
// true nozzle Z for physical carriage heights (numeric: find z so that true IK at (x,y) gives these carriages)
// For the flatness check we need the nozzle height where the firmware commands (x,y,z): solve the true FK.
static double true_fk_z(const Machine &m, const double c[3], double &X, double &Y) {
  // Newton on (x,y,z): f_i = c_i - z - sqrt(L^2 - (x-tx)^2 - (y-ty)^2) = 0
  double tx[3], ty[3]; m_towers(m, tx, ty);
  double x = X, y = Y, z = c[0] - m.L[0];   // X, Y in: starting guess
  for (int it = 0; it < 50; it++) {
    double f[3], J[3][3];
    for (int i = 0; i < 3; i++) {
      double s = sqrt(m.L[i] * m.L[i] - sq(x - tx[i]) - sq(y - ty[i]));
      f[i] = c[i] - z - s;
      J[i][0] = (x - tx[i]) / s; J[i][1] = (y - ty[i]) / s; J[i][2] = -1;
    }
    // solve J d = -f (Cramer)
    auto det3 = [](double a[3][3]) { return a[0][0]*(a[1][1]*a[2][2]-a[1][2]*a[2][1]) - a[0][1]*(a[1][0]*a[2][2]-a[1][2]*a[2][0]) + a[0][2]*(a[1][0]*a[2][1]-a[1][1]*a[2][0]); };
    double D = det3(J), d[3];
    for (int k = 0; k < 3; k++) { double A[3][3]; for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) A[i][j] = (j == k) ? -f[i] : J[i][j]; d[k] = det3(A) / D; }
    x += d[0]; y += d[1]; z += d[2];
    if (fabs(d[0]) + fabs(d[1]) + fabs(d[2]) < 1e-12) break;
  }
  X = x; Y = y; return z;
}
// Physical carriage heights when the firmware has homed and commands nozzle (x,y,z).
// Switch heights in the true frame: with the true M666 adj_t and H_t, homing puts the nozzle at (0,0,H_t - probe_z).
static void physical(const Machine &m, double x, double y, double z, double c[3]) {
  const double Lf[3] = { delta_diagonal_rod + delta_diagonal_rod_trim[0], delta_diagonal_rod + delta_diagonal_rod_trim[1], delta_diagonal_rod + delta_diagonal_rod_trim[2] };
  const double angf[3] = { delta_tower_angle_trim[0], delta_tower_angle_trim[1], delta_tower_angle_trim[2] };
  double cf[3], topf[3], topt[3];
  ikg(x, y, z, delta_radius, angf, Lf, cf);
  ikg(0, 0, delta_height - probe.offset.z, delta_radius, angf, Lf, topf);
  ikg(0, 0, m.H - m.probe_z, m.R, m.ang, m.L, topt);
  for (int i = 0; i < 3; i++) {
    const double sw = topt[i] - m.adj[i];             // switch height (true frame)
    c[i] = sw + delta_endstop_adj[i] + (cf[i] - topf[i]);
  }
}
// bed: flat at true z = 0, plus optional bump
static double bed_z(double x, double y, double bump) { return bump * exp(-(sq(x - 40) + sq(y - 30)) / (2 * 25 * 25)); }
// Nozzle height above the bed when the firmware commands (x,y,z)
static double gap(const Machine &m, double x, double y, double z, double bump) {
  double c[3], X = x, Y = y; physical(m, x, y, z, c);
  double nz = true_fk_z(m, c, X, Y); return nz - bed_z(X, Y, bump);
}
// paper test: firmware z where the gap is 0 (+ noise)
static double paper(const Machine &m, double x, double y, double bump, double noise) {
  double lo = -3, hi = 3;
  for (int i = 0; i < 60; i++) { double mid = (lo + hi) / 2; if (gap(m, x, y, mid, bump) > 0) hi = mid; else lo = mid; }
  return (lo + hi) / 2 + noise;
}
static void set_fw(double H, const double adj[3], double R) {
  delta_height = H; delta_radius = R; for (int i = 0; i < 3; i++) delta_endstop_adj[i] = adj[i];
}
// flatness over the printable disk (r <= 120): max - min of the gap at commanded z = 0
static double flatness(const Machine &m, double bump, double *mean = nullptr) {
  double mn = 1e9, mx = -1e9, s = 0; int n = 0;
  for (double x = -120; x <= 120; x += 10) for (double y = -120; y <= 120; y += 10) {
    if (x * x + y * y > 120 * 120) continue;
    double g = gap(m, x, y, 0, bump); mn = std::min(mn, g); mx = std::max(mx, g); s += g; n++;
  }
  if (mean) *mean = s / n;
  return mx - mn;
}
static const uint8_t order4[4] = { 0, 1, 2, 3 }, order7[7] = { 0, 1, 2, 3, 4, 5, 6 };

// one calibration session: start from fw params, `rounds` rounds, returns flatness after each
static double session(const Machine &m, int npts, int rounds, double noise_amp, double bump, std::mt19937 &rng, bool verbose) {
  std::uniform_real_distribution<double> U(-noise_amp, noise_amp);
  const double adj0[3] = { -0.26, 0, -0.40 };
  set_fw(355.62, adj0, 140.8);
  double fl = flatness(m, bump);
  if (verbose) printf("  start: flat %.3f  fw H %.3f adj %.3f %.3f %.3f R %.3f\n", fl, delta_height, delta_endstop_adj[0], delta_endstop_adj[1], delta_endstop_adj[2], delta_radius);
  for (int r = 0; r < rounds; r++) {
    float z[CAL_MAX_PTS], worst = 0;
    for (int k = 0; k < npts; k++) { z[k] = paper(m, cal_pts[k][0], cal_pts[k][1], bump, U(rng)); worst = std::max(worst, (float)fabs(z[k])); }
    if (!cal_solve(z, npts)) { if (verbose) printf("  round %d: solve refused\n", r + 1); return 99; }
    double adj[3] = { cal_res.adj[0], cal_res.adj[1], cal_res.adj[2] };
    set_fw(cal_res.H, adj, cal_res.R);
    fl = flatness(m, bump);
    if (verbose) printf("  round %d: measured worst %.3f  -> resid_max %.3f  flat %.3f  H %.3f adj %.3f %.3f %.3f R %.3f\n", r + 1, worst, cal_res.resid_max, fl, delta_height, delta_endstop_adj[0], delta_endstop_adj[1], delta_endstop_adj[2], delta_radius);
  }
  return fl;
}

int main_orig() {
  std::mt19937 rng(1);
  Machine base = { 355.9, { -0.10, -0.45, 0.0 }, 141.6, { 280, 280, 280 }, { 0, 0, 0 }, -17.2 };
  // normalise truth the way the firmware reports it (highest adj = 0) is not needed: flatness is what counts.
  puts("A. model check: machine differs only in H / M666 / R, no noise (should become flat, ~0):");
  for (int np : { 4, 7 }) { printf(" %d points\n", np); session(base, np, 3, 0, 0, rng, true); }

  puts("\nB. tower angle error 0.3 deg on Y tower (not in the 4-parameter model), no noise:");
  Machine b = base; b.ang[1] = 0.3;
  for (int np : { 4, 7 }) { printf(" %d points\n", np); session(b, np, 3, 0, 0, rng, true); }

  puts("\nC. one rod 0.3 mm longer (not in the model), no noise:");
  Machine c = base; c.L[2] = 280.3;
  for (int np : { 4, 7 }) { printf(" %d points\n", np); session(c, np, 3, 0, 0, rng, true); }

  puts("\nD. paper noise +-0.03, 2000 sessions x 3 rounds: flatness after the last round (median / 90%):");
  for (int np : { 4, 7 }) {
    std::vector<double> v; for (int t = 0; t < 2000; t++) v.push_back(session(base, np, 3, 0.03, 0, rng, false));
    std::sort(v.begin(), v.end());
    printf(" %d points: median %.3f  p90 %.3f  max %.3f\n", np, v[v.size() / 2], v[v.size() * 9 / 10], v.back());
  }
  puts("\nE. bed bump +0.10 mm (sigma 25 mm at x40 y30), no noise:");
  for (int np : { 4, 7 }) { printf(" %d points\n", np); session(base, np, 3, 0, 0.10, rng, true); }
}
