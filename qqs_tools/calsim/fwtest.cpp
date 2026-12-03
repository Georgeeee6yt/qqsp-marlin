// v3.2.27 firmware solver (verbatim) against the virtual Marlin machine
#include "model.cpp"
static const uint8_t order13[13] = { 0, 1, 3, 5, 7, 9, 11, 15, 16, 17, 18, 13, 14 };
static const uint8_t order19[19] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 15, 16, 17, 18, 13, 14 };
struct R { double flat, xy; int first_flat; bool ok; };
static double xy_err_derot(const Machine &m) {
  std::vector<double> xs, ys, Xs, Ys;
  for (double x = -120; x <= 120; x += 15) for (double y = -120; y <= 120; y += 15) {
    if (x * x + y * y > 120 * 120) continue;
    double c[3], X = x, Y = y; physical(m, x, y, 0.2, c); true_fk_z(m, c, X, Y);
    xs.push_back(x); ys.push_back(y); Xs.push_back(X); Ys.push_back(Y); }
  double mx=0,my=0,mX=0,mY=0; int n=xs.size(); for(int i=0;i<n;i++){mx+=xs[i];my+=ys[i];mX+=Xs[i];mY+=Ys[i];} mx/=n;my/=n;mX/=n;mY/=n;
  double sc=0,ss=0; for(int i=0;i<n;i++){double ax=xs[i]-mx,ay=ys[i]-my,bx=Xs[i]-mX,by=Ys[i]-mY; sc+=ax*bx+ay*by; ss+=ax*by-ay*bx;}
  double th=atan2(ss,sc),w=0; for(int i=0;i<n;i++){double ax=xs[i]-mx,ay=ys[i]-my; double px=mX+ax*cos(th)-ay*sin(th),py=mY+ax*sin(th)+ay*cos(th); w=std::max(w,hypot(Xs[i]-px,Ys[i]-py));}
  return w;
}
static R run(const Machine &m, const uint8_t *ord, int n, int rounds, double noise, std::mt19937 &rng, bool verbose = false) {
  std::uniform_real_distribution<double> U(-noise, noise);
  const double adj0[3] = { -0.26, 0, -0.40 }; set_fw(355.62, adj0, 140.8);
  for (int i = 0; i < 3; i++) delta_tower_angle_trim[i] = 0;
  R r = { 0, 0, -1, true };
  for (int k = 0; k < rounds; k++) {
    float z[CAL_MAX_PTS]; float worst = 0;
    for (int j = 0; j < n; j++) { z[j] = paper(m, cal_pts[ord[j]][0], cal_pts[ord[j]][1], 0, U(rng)); worst = std::max(worst, (float)fabs(z[j])); }
    if (!cal_solve(z, ord, n)) { r.ok = false; break; }
    double adj[3] = { cal_res.adj[0], cal_res.adj[1], cal_res.adj[2] };
    set_fw(cal_res.H, adj, cal_res.R); for (int i = 0; i < 3; i++) delta_tower_angle_trim[i] = cal_res.ang[i];
    r.flat = flatness(m, 0); if (r.first_flat < 0 && r.flat < 0.01) r.first_flat = k + 1;
    if (verbose) printf("    round %d: measured worst %.3f  resid %.3f  flat %.4f  ang %.3f %.3f %.3f\n", k + 1, worst, cal_res.resid_max, r.flat, cal_res.ang[0], cal_res.ang[1], cal_res.ang[2]);
  }
  if (r.ok) r.xy = xy_err_derot(m);
  return r;
}
int main() {
  std::mt19937 rng(7);
  const Machine base = { 355.9, { -0.10, -0.45, 0.0 }, 141.6, { 280, 280, 280 }, { 0, 0, 0 }, -17.2 };
  puts("Firmware v3.2.27 solver. Y tower 0.3 deg, no noise, 13 points:"); { Machine m = base; m.ang[1] = 0.3; run(m, order13, 13, 3, 0, rng, true); }
  puts("Sweep one tower 0..1.5 deg, no noise (13 points / 19 points): rounds-to-flat, flat, XY");
  const char tw[3] = { 'X', 'Y', 'Z' };
  for (int t = 0; t < 3; t++) for (double a = 0; a <= 1.501; a += 0.5) {
    Machine m = base; m.ang[t] = a; R r1 = run(m, order13, 13, 3, 0, rng), r2 = run(m, order19, 19, 3, 0, rng);
    printf("  %c %.2f  | 13: %s %d %.4f %.4f | 19: %s %d %.4f %.4f\n", tw[t], a, r1.ok ? "ok" : "FAIL", r1.first_flat, r1.flat, r1.xy, r2.ok ? "ok" : "FAIL", r2.first_flat, r2.flat, r2.xy);
  }
  std::uniform_real_distribution<double> A(-1.5, 1.5), Hh(-1, 1), Ad(-1, 0), Rr(-2, 2);
  for (int np : { 13, 19 }) {
    int fails = 0, notflat = 0, hist[4] = { 0 }; double wf = 0, wx = 0;
    for (int t = 0; t < 300; t++) {
      Machine m = base; for (int i = 0; i < 3; i++) { m.ang[i] = A(rng); m.adj[i] = Ad(rng); } m.H += Hh(rng); m.R += Rr(rng);
      R r = run(m, np == 13 ? order13 : order19, np, 3, 0, rng);
      if (!r.ok) { fails++; continue; } if (r.flat > 0.01) notflat++; wf = std::max(wf, r.flat); wx = std::max(wx, r.xy);
      if (r.first_flat >= 1 && r.first_flat <= 3) hist[r.first_flat]++;
    }
    printf("Random 300 machines (all towers +-1.5 deg, H/M666/R off), %d points: failed %d, not flat %d, worst flat %.4f XY %.4f, flat after round 1/2/3: %d/%d/%d\n", np, fails, notflat, wf, wx, hist[1], hist[2], hist[3]);
  }
  for (int np : { 13, 19 }) {
    Machine m = base; m.ang[1] = 0.3; std::vector<double> f, x;
    for (int t = 0; t < 300; t++) { R r = run(m, np == 13 ? order13 : order19, np, 2, 0.03, rng); if (r.ok) { f.push_back(r.flat); x.push_back(r.xy); } }
    std::sort(f.begin(), f.end()); std::sort(x.begin(), x.end());
    printf("Paper noise +-0.03, Y 0.3 deg, 2 rounds, %d points: flat median %.3f p90 %.3f, XY median %.3f p90 %.3f (%zu/300 solved)\n", np, f[f.size()/2], f[f.size()*9/10], x[x.size()/2], x[x.size()*9/10], f.size());
  }
}
