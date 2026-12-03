// Extended solver test (sim only): unknowns H, adjX, adjY, R + tower angle trims of two towers (Z tower angle held,
// like Marlin G33 which keeps one reference). Points: the firmware's 7, or 7 + 6 more on r=60.
#include "sim.cpp"
struct P6 { double H, adj[3], R, ang[3]; };
static double z_with6(double x, double y, double z, const P6 &p0, const P6 &p) {
  const double L[3] = { 280, 280, 280 };
  double c0[3], top0[3], top[3], cn[3];
  ikg(x, y, z, p0.R, p0.ang, L, c0); ikg(0, 0, p0.H, p0.R, p0.ang, L, top0); ikg(0, 0, p.H, p.R, p.ang, L, top);
  for (int i = 0; i < 3; i++) cn[i] = c0[i] - top0[i] + p0.adj[i] - p.adj[i] + top[i];
  Machine mm = { 0, {0,0,0}, p.R, { 280, 280, 280 }, { p.ang[0], p.ang[1], p.ang[2] }, 0 };
  double X = x, Y = y; return true_fk_z(mm, cn, X, Y);
}
static std::vector<std::pair<double,double>> pts;
static bool solve6(const std::vector<double> &z, P6 &out) {
  P6 p0; p0.H = delta_height - probe.offset.z; p0.R = delta_radius;
  for (int i = 0; i < 3; i++) { p0.adj[i] = delta_endstop_adj[i]; p0.ang[i] = delta_tower_angle_trim[i]; }
  P6 p = p0; const int n = pts.size(), U = 6;
  for (int it = 0; it < 8; it++) {
    std::vector<double> r(n), J[6];
    for (int k = 0; k < n; k++) r[k] = z_with6(pts[k].first, pts[k].second, z[k], p0, p);
    for (int u = 0; u < U; u++) {
      P6 q = p; const double h = 1e-4;
      switch (u) { case 0: q.H += h; break; case 1: q.adj[0] += h; break; case 2: q.adj[1] += h; break; case 3: q.R += h; break; case 4: q.ang[0] += h; break; default: q.ang[1] += h; }
      J[u].resize(n); for (int k = 0; k < n; k++) J[u][k] = (z_with6(pts[k].first, pts[k].second, z[k], p0, q) - r[k]) / h;
    }
    double M[6][7];
    for (int a = 0; a < U; a++) { for (int b = 0; b < U; b++) { double s = 0; for (int k = 0; k < n; k++) s += J[a][k] * J[b][k]; M[a][b] = s; }
      double g = 0; for (int k = 0; k < n; k++) g -= J[a][k] * r[k]; M[a][U] = g; }
    for (int c = 0; c < U; c++) { int pv = c; for (int q = c + 1; q < U; q++) if (fabs(M[q][c]) > fabs(M[pv][c])) pv = q;
      if (fabs(M[pv][c]) < 1e-14) return false; if (pv != c) for (int k = 0; k <= U; k++) std::swap(M[c][k], M[pv][k]);
      for (int q = 0; q < U; q++) if (q != c) { double f = M[q][c] / M[c][c]; for (int k = 0; k <= U; k++) M[q][k] -= f * M[c][k]; } }
    p.H += M[0][U] / M[0][0]; p.adj[0] += M[1][U] / M[1][1]; p.adj[1] += M[2][U] / M[2][2]; p.R += M[3][U] / M[3][3];
    p.ang[0] += M[4][U] / M[4][4]; p.ang[1] += M[5][U] / M[5][5];
  }
  double k = std::max(p.adj[0], std::max(p.adj[1], p.adj[2]));
  for (int i = 0; i < 3; i++) p.adj[i] -= k; p.H = p.H - k + probe.offset.z;
  out = p; return true;
}
static double session6(const Machine &m, int rounds, double noise, std::mt19937 &rng, bool verbose) {
  std::uniform_real_distribution<double> Ud(-noise, noise);
  const double adj0[3] = { -0.26, 0, -0.40 }; set_fw(355.62, adj0, 140.8);
  for (int i = 0; i < 3; i++) delta_tower_angle_trim[i] = 0;
  double fl = 0;
  for (int r = 0; r < rounds; r++) {
    std::vector<double> z; double worst = 0;
    for (auto &q : pts) { z.push_back(paper(m, q.first, q.second, 0, Ud(rng))); worst = std::max(worst, fabs(z.back())); }
    P6 o; if (!solve6(z, o)) return 99;
    set_fw(o.H, o.adj, o.R); delta_tower_angle_trim[0] = o.ang[0]; delta_tower_angle_trim[1] = o.ang[1];
    fl = flatness(m, 0);
    if (verbose) printf("  round %d: measured worst %.3f  flat %.3f  ang %.3f %.3f\n", r + 1, worst, fl, o.ang[0], o.ang[1]);
  }
  for (int i = 0; i < 3; i++) delta_tower_angle_trim[i] = 0;
  return fl;
}
int main2() {
  std::mt19937 rng(2);
  Machine b = { 355.9, { -0.10, -0.45, 0.0 }, 141.6, { 280, 280, 280 }, { 0, 0.3, 0 }, -17.2 };
  for (int k = 0; k < 7; k++) pts.push_back({ cal_pts[k][0], cal_pts[k][1] });
  puts("F. 6 unknowns (+2 tower angles), 7 points, Y tower angle 0.3, no noise:"); session6(b, 3, 0, rng, true);
  auto stat = [&](const Machine &m, const char *tag) { std::vector<double> v; for (int t = 0; t < 500; t++) v.push_back(session6(m, 3, 0.03, rng, false));
    std::sort(v.begin(), v.end()); printf("  %s: median %.3f  p90 %.3f  max %.3f\n", tag, v[v.size()/2], v[v.size()*9/10], v.back()); };
  puts("G. noise +-0.03, 500 sessions x 3 rounds, flatness:");
  stat(b, "6 unknowns, 7 points, angle 0.3");
  for (int k = 0; k < 6; k++) { double a = RADIANS(30 + 60 * k); pts.push_back({ 60 * cos(a), 60 * sin(a) }); }
  stat(b, "6 unknowns, 13 points, angle 0.3");
  Machine a0 = b; a0.ang[1] = 0;
  stat(a0, "6 unknowns, 13 points, no angle error");
  return 0;
}

