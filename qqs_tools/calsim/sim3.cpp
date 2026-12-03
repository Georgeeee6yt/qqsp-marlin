#include "sim2.cpp"
// XY error over the disk (r<=120) at z=0.2: how far the nozzle really is from where the firmware puts it
static double xy_err(const Machine &m) {
  double worst = 0;
  for (double x = -120; x <= 120; x += 10) for (double y = -120; y <= 120; y += 10) {
    if (x * x + y * y > 120 * 120) continue;
    double c[3], X = x, Y = y; physical(m, x, y, 0.2, c); true_fk_z(m, c, X, Y);
    worst = std::max(worst, hypot(X - x, Y - y));
  }
  return worst;
}
int main3() {
  std::mt19937 rng(3);
  Machine b = { 355.9, { -0.10, -0.45, 0.0 }, 141.6, { 280, 280, 280 }, { 0, 0.3, 0 }, -17.2 };
  // XY error: 4-parameter fit vs 6-parameter fit
  session(b, 7, 3, 0, 0, rng, false); printf("XY error after 4-unknown calibration: %.3f mm\n", xy_err(b));
  pts.clear(); for (int k = 0; k < 7; k++) pts.push_back({ cal_pts[k][0], cal_pts[k][1] });
  { std::uniform_real_distribution<double> d(0,0); const double adj0[3] = { -0.26, 0, -0.40 }; set_fw(355.62, adj0, 140.8);
    for (int r = 0; r < 2; r++) { std::vector<double> z; for (auto &q : pts) z.push_back(paper(b, q.first, q.second, 0, 0)); P6 o; solve6(z, o);
      set_fw(o.H, o.adj, o.R); delta_tower_angle_trim[0] = o.ang[0]; delta_tower_angle_trim[1] = o.ang[1]; }
    printf("XY error after 6-unknown calibration: %.3f mm\n", xy_err(b));
    for (int i = 0; i < 3; i++) delta_tower_angle_trim[i] = 0; }
  // point patterns
  auto ring = [&](double r, double a0, int n) { for (int k = 0; k < n; k++) { double a = RADIANS(a0 + 360.0 * k / n); pts.push_back({ r * cos(a), r * sin(a) }); } };
  struct Pat { const char *name; std::function<void()> f; };
  std::vector<Pat> pats = {
    { "7  (now: centre + 6 at r100)",              [&]{ pts.push_back({0,0}); ring(100, 210, 3); ring(100, 270, 3); } },
    { "10 (centre + 9 at r100)",                   [&]{ pts.push_back({0,0}); ring(100, 210, 9); } },
    { "13 (centre + 6 at r100 + 6 at r60)",        [&]{ pts.push_back({0,0}); ring(100, 210, 3); ring(100, 270, 3); ring(60, 30, 6); } },
    { "13 (centre + 6 at r120 + 6 at r60)",        [&]{ pts.push_back({0,0}); ring(120, 210, 3); ring(120, 270, 3); ring(60, 30, 6); } },
    { "19 (centre + 12 at r115 + 6 at r60)",       [&]{ pts.push_back({0,0}); ring(115, 0, 12); ring(60, 30, 6); } },
  };
  puts("6 unknowns, Y angle 0.3, paper noise +-0.03, 400 sessions x 3 rounds -> flatness (median / p90):");
  for (auto &p : pats) { pts.clear(); p.f();
    std::vector<double> v; for (int t = 0; t < 400; t++) v.push_back(session6(b, 3, 0.03, rng, false));
    std::sort(v.begin(), v.end()); printf("  %-40s %.3f / %.3f\n", p.name, v[v.size()/2], v[v.size()*9/10]); }
  puts("same, but only 2 rounds:");
  for (auto &p : pats) { pts.clear(); p.f();
    std::vector<double> v; for (int t = 0; t < 400; t++) v.push_back(session6(b, 2, 0.03, rng, false));
    std::sort(v.begin(), v.end()); printf("  %-40s %.3f / %.3f\n", p.name, v[v.size()/2], v[v.size()*9/10]); }
  return 0;
}

