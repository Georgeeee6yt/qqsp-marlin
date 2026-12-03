#include "meshtest.cpp"
// interpolation candidates for the 9x9 grid from n scattered leftovers
static int method = 0;   // 0 IDW p2, 1 IDW p4, 2 thin-plate spline, 3 TPS + smoothing, 4 firmware TPS (float)
static void make_mesh2() {
  const float lim = 115; gs = 2 * lim / 8; g0 = -lim;
  const int n = cal_res.n;
  if (method == 4) { float fx[CAL_MAX_PTS], fy[CAL_MAX_PTS], fv[CAL_MAX_PTS], fw[CAL_MAX_PTS + 3];
    for (int k = 0; k < n; k++) { fx[k] = cal_pts[cal_res.idx[k]][0]; fy[k] = cal_pts[cal_res.idx[k]][1]; fv[k] = cal_res.resid[k]; }
    tps_fit(fx, fy, fv, n, fw);
    for (int gx = 0; gx < 9; gx++) for (int gy = 0; gy < 9; gy++) zv[gx][gy] = tps_at(fx, fy, fw, n, g0 + gx * gs, g0 + gy * gs);
    return; }
  double px[CAL_MAX_PTS], py[CAL_MAX_PTS], v[CAL_MAX_PTS];
  for (int k = 0; k < n; k++) { px[k] = cal_pts[cal_res.idx[k]][0]; py[k] = cal_pts[cal_res.idx[k]][1]; v[k] = cal_res.resid[k]; }
  double w[CAL_MAX_PTS + 3] = { 0 };
  auto U = [](double r2) { return r2 > 1e-9 ? r2 * log(r2) * 0.5 : 0.0; };   // r^2 log r
  if (method >= 2) {
    const int N = n + 3; static double A[CAL_MAX_PTS + 3][CAL_MAX_PTS + 4];
    const double lam = method == 3 ? 2000.0 : 0;   // smoothing (mm^2 units of the kernel)
    for (int i = 0; i < N; i++) for (int j = 0; j <= N; j++) A[i][j] = 0;
    for (int i = 0; i < n; i++) { for (int j = 0; j < n; j++) A[i][j] = U(sq(px[i] - px[j]) + sq(py[i] - py[j])); A[i][i] += lam;
      A[i][n] = 1; A[i][n + 1] = px[i]; A[i][n + 2] = py[i]; A[n][i] = 1; A[n + 1][i] = px[i]; A[n + 2][i] = py[i]; A[i][N] = v[i]; }
    for (int c = 0; c < N; c++) { int pv = c; for (int q = c + 1; q < N; q++) if (fabs(A[q][c]) > fabs(A[pv][c])) pv = q;
      for (int k = 0; k <= N; k++) std::swap(A[c][k], A[pv][k]);
      for (int q = 0; q < N; q++) if (q != c) { double f = A[q][c] / A[c][c]; for (int k = 0; k <= N; k++) A[q][k] -= f * A[c][k]; } }
    for (int i = 0; i < N; i++) w[i] = A[i][N] / A[i][i];
  }
  for (int gx = 0; gx < 9; gx++) for (int gy = 0; gy < 9; gy++) {
    double x = g0 + gx * gs, y = g0 + gy * gs;
    if (method >= 2) { double s = w[n] + w[n + 1] * x + w[n + 2] * y; for (int k = 0; k < n; k++) s += w[k] * U(sq(x - px[k]) + sq(y - py[k])); zv[gx][gy] = s; continue; }
    double sw = 0, sv = 0; bool ex = false;
    for (int k = 0; k < n; k++) { double d2 = sq(x - px[k]) + sq(y - py[k]); if (d2 < 0.25) { zv[gx][gy] = v[k]; ex = true; break; }
      double ww = method == 1 ? 1 / (d2 * d2) : 1 / d2; sw += ww; sv += ww * v[k]; }
    if (!ex) zv[gx][gy] = sv / sw;
  }
}
static void run2(const char *name, const Machine &m, const uint8_t *ord, int n, double noise, std::mt19937 &rng, int trials) {
  std::uniform_real_distribution<double> Ud(-noise, noise); std::vector<double> a, b[5];
  for (int t = 0; t < trials; t++) {
    const double adj0[3] = { -0.26, 0, -0.40 }; set_fw(355.62, adj0, 140.8); for (int i = 0; i < 3; i++) delta_tower_angle_trim[i] = 0;
    for (int k = 0; k < 3; k++) { float z[CAL_MAX_PTS]; for (int j = 0; j < n; j++) z[j] = paperb(m, cal_pts[ord[j]][0], cal_pts[ord[j]][1], Ud(rng));
      if (!cal_solve(z, ord, n)) break; double adj[3] = { cal_res.adj[0], cal_res.adj[1], cal_res.adj[2] };
      set_fw(cal_res.H, adj, cal_res.R); for (int i = 0; i < 3; i++) delta_tower_angle_trim[i] = cal_res.ang[i]; }
    a.push_back(flat(m, false));
    for (method = 0; method < 5; method++) { make_mesh2(); b[method].push_back(flat(m, true)); }
  }
  auto med = [](std::vector<double> &v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; };
  printf("  %-26s %2d pts: none %.3f | IDW2 %.3f  IDW4 %.3f  TPS %.3f  TPS-smooth %.3f  FW-TPS %.3f\n", name, n, med(a), med(b[0]), med(b[1]), med(b[2]), med(b[3]), med(b[4]));
}
int main2() {
  std::mt19937 rng(11);
  Machine m = { 355.9, { -0.10, -0.45, 0.0 }, 141.6, { 280, 280, 280 }, { 0, 0.2, 0 }, -17.2 };
  struct { int s; double a; const char *n; } cases[] = { {0,0,"flat bed"}, {3,0.2,"edge lifted 0.2, front more"}, {3,0.4,"edge lifted 0.4, front more"}, {4,0.2,"rim curl 0.2 (outer 35 mm)"} };
  for (double nz : { 0.0, 0.03 }) { printf("paper noise %.2f:\n", nz);
    for (auto &c : cases) { shape = c.s; amp = c.a; run2(c.n, m, order13, 13, nz, rng, nz ? 60 : 1); run2(c.n, m, order19, 19, nz, rng, nz ? 60 : 1); } }
  return 0;
}
int main() { return main2(); }
