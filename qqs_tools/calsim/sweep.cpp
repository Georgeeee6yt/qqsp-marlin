#include "sim3.cpp"
// Tower-angle sweep: can the 6-unknown solve recover 0 .. 1.5 deg of tower skew?
// Pattern: centre + 6 at r120 + 6 at r60 (13 points). XY error is measured after removing a common rotation
// (all three towers turned together = the whole machine turned: harmless, and the solve holds Z's angle anyway).
static void pattern13() {
  pts.clear(); pts.push_back({ 0, 0 });
  for (int k = 0; k < 6; k++) { double a = RADIANS(210 + 60 * k); pts.push_back({ 120 * cos(a), 120 * sin(a) }); }
  for (int k = 0; k < 6; k++) { double a = RADIANS(30 + 60 * k); pts.push_back({ 60 * cos(a), 60 * sin(a) }); }
}
static double xy_err_derot(const Machine &m) {
  std::vector<double> xs, ys, Xs, Ys;
  for (double x = -120; x <= 120; x += 15) for (double y = -120; y <= 120; y += 15) {
    if (x * x + y * y > 120 * 120) continue;
    double c[3], X = x, Y = y; physical(m, x, y, 0.2, c); true_fk_z(m, c, X, Y);
    xs.push_back(x); ys.push_back(y); Xs.push_back(X); Ys.push_back(Y);
  }
  // best rotation + shift (2D Procrustes, no scale)
  double mx = 0, my = 0, mX = 0, mY = 0; int n = xs.size();
  for (int i = 0; i < n; i++) { mx += xs[i]; my += ys[i]; mX += Xs[i]; mY += Ys[i]; } mx /= n; my /= n; mX /= n; mY /= n;
  double sc = 0, ss = 0;
  for (int i = 0; i < n; i++) { double ax = xs[i] - mx, ay = ys[i] - my, bx = Xs[i] - mX, by = Ys[i] - mY; sc += ax * bx + ay * by; ss += ax * by - ay * bx; }
  double th = atan2(ss, sc), worst = 0;
  for (int i = 0; i < n; i++) { double ax = xs[i] - mx, ay = ys[i] - my;
    double px = mX + ax * cos(th) - ay * sin(th), py = mY + ax * sin(th) + ay * cos(th);
    worst = std::max(worst, hypot(Xs[i] - px, Ys[i] - py)); }
  return worst;
}
struct Res { double flat; double xy; int rounds_to_flat; bool ok; };
static Res run6(const Machine &m, int rounds, double noise, std::mt19937 &rng) {
  std::uniform_real_distribution<double> Ud(-noise, noise);
  const double adj0[3] = { -0.26, 0, -0.40 }; set_fw(355.62, adj0, 140.8);
  for (int i = 0; i < 3; i++) delta_tower_angle_trim[i] = 0;
  Res r = { 0, 0, -1, true };
  for (int k = 0; k < rounds; k++) {
    std::vector<double> z;
    for (auto &q : pts) z.push_back(paper(m, q.first, q.second, 0, Ud(rng)));
    P6 o; if (!solve6(z, o) || !std::isfinite(o.H)) { r.ok = false; break; }
    set_fw(o.H, o.adj, o.R); delta_tower_angle_trim[0] = o.ang[0]; delta_tower_angle_trim[1] = o.ang[1];
    r.flat = flatness(m, 0);
    if (r.rounds_to_flat < 0 && r.flat < 0.01) r.rounds_to_flat = k + 1;
  }
  if (r.ok) r.xy = xy_err_derot(m);
  for (int i = 0; i < 3; i++) delta_tower_angle_trim[i] = 0;
  return r;
}
static Res run4(const Machine &m) {   // today's firmware solve (7 points), for comparison
  std::mt19937 g(0); session(m, 7, 3, 0, 0, g, false);
  Res r = { flatness(m, 0), xy_err_derot(m), -1, true }; return r;
}
int mainsweep() {
  std::mt19937 rng(5);
  const Machine base = { 355.9, { -0.10, -0.45, 0.0 }, 141.6, { 280, 280, 280 }, { 0, 0, 0 }, -17.2 };
  pattern13();
  puts("One tower skewed, no paper noise. 6-unknown solve, 13 points, 3 rounds  |  today (4 unknowns, 7 points)");
  puts("tower  angle   rounds  flat     XY(derot)   |  flat     XY(derot)");
  const char tw[3] = { 'X', 'Y', 'Z' };
  for (int t = 0; t < 3; t++) for (double a = 0; a <= 1.501; a += 0.25) {
    Machine m = base; m.ang[t] = a;
    Res r = run6(m, 3, 0, rng); Res o = run4(m);
    if (!r.ok) { printf("  %c   %5.2f   SOLVE FAILED\n", tw[t], a); continue; }
    printf("  %c   %5.2f     %d     %.4f   %.4f      |  %.4f   %.4f\n", tw[t], a, r.rounds_to_flat, r.flat, r.xy, o.flat, o.xy);
  }
  puts("\nAll three towers random in [-1.5, 1.5] deg, plus random H +-1, M666 0..-1, R +-2; 300 machines, no noise:");
  std::uniform_real_distribution<double> A(-1.5, 1.5), Hh(-1, 1), Ad(-1, 0), Rr(-2, 2);
  int fails = 0, notflat = 0; double worst_flat = 0, worst_xy = 0; int hist[4] = {0};
  for (int t = 0; t < 300; t++) {
    Machine m = base; for (int i = 0; i < 3; i++) { m.ang[i] = A(rng); m.adj[i] = Ad(rng); } m.H += Hh(rng); m.R += Rr(rng);
    Res r = run6(m, 3, 0, rng);
    if (!r.ok) { fails++; continue; }
    if (r.flat > 0.01) notflat++;
    worst_flat = std::max(worst_flat, r.flat); worst_xy = std::max(worst_xy, r.xy);
    if (r.rounds_to_flat >= 1 && r.rounds_to_flat <= 3) hist[r.rounds_to_flat]++;
  }
  printf("  solve failed %d, not flat (>0.01) after 3 rounds %d, worst flat %.4f, worst XY %.4f\n", fails, notflat, worst_flat, worst_xy);
  printf("  flat after round 1: %d, round 2: %d, round 3: %d\n", hist[1], hist[2], hist[3]);
  puts("\nWith paper noise +-0.03 (100 sessions each, 2 rounds), Y tower skew:");
  for (double a = 0; a <= 1.501; a += 0.5) {
    Machine m = base; m.ang[1] = a; std::vector<double> f, x;
    for (int t = 0; t < 100; t++) { Res r = run6(m, 2, 0.03, rng); if (r.ok) { f.push_back(r.flat); x.push_back(r.xy); } }
    std::sort(f.begin(), f.end()); std::sort(x.begin(), x.end());
    printf("  %.2f deg: flat median %.3f p90 %.3f   XY median %.3f p90 %.3f   (%zu/100 solved)\n", a, f[f.size()/2], f[f.size()*9/10], x[x.size()/2], x[x.size()*9/10], f.size());
  }
  return 0;
}
int main() { return mainsweep(); }
