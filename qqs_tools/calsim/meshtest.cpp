// v3.2.28: bed-shape mesh from the calibration leftover (same IDW + bilinear as the firmware), warped beds
#include "model.cpp"
static const uint8_t order13[13] = { 0, 1, 3, 5, 7, 9, 11, 15, 16, 17, 18, 13, 14 };
static const uint8_t order19[19] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 15, 16, 17, 18, 13, 14 };
// bed shapes (true z of the bed surface)
static int shape = 0; static double amp = 0;
static double bed(double x, double y) {
  const double r2 = (x * x + y * y) / (120.0 * 120);
  switch (shape) {
    case 1: return amp * (y * y - x * x) / (120.0 * 120) * 0.5 + amp * 0.5 * (x * y) / (120.0 * 120);   // twisted (saddle), front/back vs sides
    case 2: return amp * r2;                                                                        // bowl (centre low)
    case 3: { const double r = sqrt(x * x + y * y); return amp * r2 * r2 * (0.65 - 0.35 * (r > 1 ? y / r : 0)); }        // smooth: edge lifted, more at the front
    case 4: { const double r = sqrt(x * x + y * y), t = std::max(0.0, (r - 85) / 35); return amp * t * t * (0.65 - 0.35 * (r > 1 ? y / r : 0)); }  // only the outer 35 mm curls up
    default: return 0;
  }
}
static double gapb(const Machine &m, double x, double y, double z) { double c[3], X = x, Y = y; physical(m, x, y, z, c); double nz = true_fk_z(m, c, X, Y); return nz - bed(X, Y); }
static double paperb(const Machine &m, double x, double y, double noise) {
  double lo = -3, hi = 3; for (int i = 0; i < 60; i++) { double mid = (lo + hi) / 2; if (gapb(m, x, y, mid) > 0) hi = mid; else lo = mid; } return (lo + hi) / 2 + noise; }
// firmware mesh (copy of cal_make_mesh) + bilinear lookup
static float zv[9][9]; static float gs, g0;
static void make_mesh() {
  const float lim = 130 - 15; gs = 2 * lim / 8; g0 = -lim;
  for (int gx = 0; gx < 9; gx++) for (int gy = 0; gy < 9; gy++) {
    float x = g0 + gx * gs, y = g0 + gy * gs, sw = 0, sv = 0; bool ex = false;
    for (int k = 0; k < cal_res.n; k++) { float d2 = sq(x - cal_pts[cal_res.idx[k]][0]) + sq(y - cal_pts[cal_res.idx[k]][1]);
      if (d2 < 0.25f) { zv[gx][gy] = cal_res.resid[k]; ex = true; break; } float w = 1 / d2; sw += w; sv += w * cal_res.resid[k]; }
    if (!ex) zv[gx][gy] = sv / sw; }
}
static double mesh_at(double x, double y) {
  double fx = (x - g0) / gs, fy = (y - g0) / gs; int ix = std::min(7, std::max(0, (int)floor(fx))), iy = std::min(7, std::max(0, (int)floor(fy)));
  double tx = fx - ix, ty = fy - iy;
  return (zv[ix][iy] * (1 - tx) + zv[ix + 1][iy] * tx) * (1 - ty) + (zv[ix][iy + 1] * (1 - tx) + zv[ix + 1][iy + 1] * tx) * ty;
}
static double flat(const Machine &m, bool use_mesh) {
  double mn = 1e9, mx = -1e9;
  for (double x = -120; x <= 120; x += 8) for (double y = -120; y <= 120; y += 8) { if (x * x + y * y > 120 * 120) continue;
    double g = gapb(m, x, y, use_mesh ? mesh_at(x, y) : 0); mn = std::min(mn, g); mx = std::max(mx, g); }
  return mx - mn;
}
static void run(const char *name, const Machine &m, const uint8_t *ord, int n, double noise, std::mt19937 &rng, int trials) {
  std::uniform_real_distribution<double> U(-noise, noise); std::vector<double> a, b, rr;
  for (int t = 0; t < trials; t++) {
    const double adj0[3] = { -0.26, 0, -0.40 }; set_fw(355.62, adj0, 140.8); for (int i = 0; i < 3; i++) delta_tower_angle_trim[i] = 0;
    for (int k = 0; k < 3; k++) { float z[CAL_MAX_PTS]; for (int j = 0; j < n; j++) z[j] = paperb(m, cal_pts[ord[j]][0], cal_pts[ord[j]][1], U(rng));
      if (!cal_solve(z, ord, n)) break; double adj[3] = { cal_res.adj[0], cal_res.adj[1], cal_res.adj[2] };
      set_fw(cal_res.H, adj, cal_res.R); for (int i = 0; i < 3; i++) delta_tower_angle_trim[i] = cal_res.ang[i]; }
    make_mesh(); a.push_back(flat(m, false)); b.push_back(flat(m, true)); rr.push_back(cal_res.resid_max);
  }
  std::sort(a.begin(), a.end()); std::sort(b.begin(), b.end()); std::sort(rr.begin(), rr.end());
  printf("  %-34s %2d pts: leftover %.3f  flat without mesh %.3f  with mesh %.3f\n", name, n, rr[rr.size()/2], a[a.size()/2], b[b.size()/2]);
}
int main_mt() {
  std::mt19937 rng(9);
  Machine m = { 355.9, { -0.10, -0.45, 0.0 }, 141.6, { 280, 280, 280 }, { 0, 0.2, 0 }, -17.2 };
  struct { int s; double a; const char *n; } cases[] = { {0,0,"flat bed"}, {1,0.15,"twisted bed 0.15"}, {2,0.15,"bowl 0.15"}, {3,0.2,"edge lifted, front more"} };
  puts("No paper noise (medians of 1):");
  for (auto &c : cases) { shape = c.s; amp = c.a; run(c.n, m, order13, 13, 0, rng, 1); run(c.n, m, order19, 19, 0, rng, 1); }
  puts("Paper noise +-0.03, 100 sessions x 3 rounds, medians:");
  for (auto &c : cases) { shape = c.s; amp = c.a; run(c.n, m, order13, 13, 0.03, rng, 100); run(c.n, m, order19, 19, 0.03, rng, 100); }
}
