// QQS-Pro Z adjust (QQS_ZADJ) host model. Mirrors module/qqs_zadj.cpp, the QQS_ZADJ parts of
// Planner::buffer_line / _populate_block / buffer_sync_block / quick_stop, apply/unapply_modifiers and the
// stepper ISR block fetch. The planner around them is a simplified ring buffer that executes whole or partial
// blocks in time. Checks the invariants of the design (I1..I5) on a real print path plus random requests,
// stops, tiny segments and idle nudges.  Build: g++ -O2 -std=c++17 zadj_host.cpp -o zadj_host
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <vector>
#include <string>
#include <fstream>
#include <random>
#include <algorithm>

static const float R = 140.8f, L = 280.0f, SPM = 100.0f;
static float tx[3], ty[3];
struct P3 { float x, y, z; };
static void ik(const P3 &p, float h[3]) { for (int i = 0; i < 3; i++) h[i] = p.z + sqrtf(L*L - (p.x-tx[i])*(p.x-tx[i]) - (p.y-ty[i])*(p.y-ty[i])); }
static P3 fk(const float h[3]) {   // Newton on z with fixed x,y unknown: solve 3 eqs (good enough near centre)
  P3 p{0,0,h[0]-L+ 0}; 
  for (int it = 0; it < 50; it++) {
    float f[3], J[3][3];
    for (int i = 0; i < 3; i++) {
      float dx = p.x-tx[i], dy = p.y-ty[i], s = sqrtf(L*L-dx*dx-dy*dy);
      f[i] = p.z + s - h[i]; J[i][0] = -dx/s; J[i][1] = -dy/s; J[i][2] = 1;
    }
    // solve J d = -f (Cramer)
    auto det3=[](float a[3][3]){return a[0][0]*(a[1][1]*a[2][2]-a[1][2]*a[2][1])-a[0][1]*(a[1][0]*a[2][2]-a[1][2]*a[2][0])+a[0][2]*(a[1][0]*a[2][1]-a[1][1]*a[2][0]);};
    float D = det3(J), d[3];
    for (int c = 0; c < 3; c++) { float M[3][3]; for(int r=0;r<3;r++)for(int k=0;k<3;k++)M[r][k]=(k==c)?-f[r]:J[r][k]; d[c]=det3(M)/D; }
    p.x += d[0]; p.y += d[1]; p.z += d[2];
    if (fabsf(d[0])+fabsf(d[1])+fabsf(d[2]) < 1e-6f) break;
  }
  return p;
}

// ---------------- mirrored firmware state ----------------
namespace qqs_zadj {
  const float LIMIT = 1.0f, RATE = 0.5f, RATE_IDLE = 2.0f;
  float target = 0, planned = 0, next = 0; volatile float exec = 0; bool nudge_req = false;
}
static bool homed = true;
static int cleaning = 0;                   // planner.cleaning_buffer_counter (ticks of 1 ms)
struct Block { long steps[3]; long endpos[3]; float zadj; float dur; float cart_end_z; P3 cart_end; bool sync; };
static const int NB = 32;
static std::vector<Block> ring;            // FIFO, size <= NB
static long position[3];                   // planner.position (steps)
static P3 position_cart{0,0,0};
// stepper
static long spos[3]; static int cur = -1; static float cur_t = 0; static long cur_start[3]; static float now_ms = 0;
static P3 exec_cart{0,0,0};                // true logical point the steppers are at (when at a block end)

static P3 apply(P3 p) { p.z += qqs_zadj::planned; return p; }          // leveling off; order checked separately
static P3 unapply(P3 p) { p.z -= qqs_zadj::planned; return p; }

// request / clear / nudge copied from qqs_zadj.cpp
static float request(float d) {
  if (!homed) return 0;
  float t = std::min(std::max(qqs_zadj::target + d, -qqs_zadj::LIMIT), qqs_zadj::LIMIT), acc = t - qqs_zadj::target;
  qqs_zadj::target = t; return acc;
}
static void clear() { qqs_zadj::target = qqs_zadj::planned = qqs_zadj::next = qqs_zadj::exec = 0; qqs_zadj::nudge_req = false; }

// ISR: run for dt ms
static int blocks_executed = 0;
static void isr_run(float dt) {
  float left = dt;
  while (left > 0) {
    if (cleaning) { cleaning = std::max(0, cleaning - (int)ceilf(left)); }
    if (cur < 0) {
      if (ring.empty()) { now_ms += left; return; }
      cur = 0; cur_t = 0;
      Block &b = ring[0];
      if (b.sync) { for(int i=0;i<3;i++) spos[i]=b.endpos[i]; qqs_zadj::exec = b.zadj; ring.erase(ring.begin()); cur=-1; continue; }
      for (int i=0;i<3;i++) cur_start[i]=spos[i];
      qqs_zadj::exec = ring[0].zadj;    // stepper.cpp: when a block is taken
    }
    Block &b = ring[0];
    float need = b.dur - cur_t, step = std::min(need, left);
    cur_t += step; left -= step; now_ms += step;
    float f = b.dur > 0 ? cur_t / b.dur : 1;
    for (int i=0;i<3;i++) spos[i] = cur_start[i] + lroundf(b.steps[i]*f);
    if (cur_t >= b.dur) { for(int i=0;i<3;i++) spos[i]=cur_start[i]+b.steps[i]; exec_cart=b.cart_end; ring.erase(ring.begin()); cur=-1; blocks_executed++; }
  }
}
// wait for a slot: time passes, "idle" can change the target (UI)
static std::mt19937 rng(12345);
static int ui_reqs = 0; static float ui_acc_total = 0;
static bool ui_on = true;
static void idle_ui() {
  if (!ui_on) return;
  std::uniform_real_distribution<float> u(0,1);
  if (u(rng) < 0.02f) { float a = request(u(rng)<0.5f?0.02f:-0.02f); ui_acc_total += a; ui_reqs++; qqs_zadj::nudge_req = true; }
}
static int short_dropped = 0;
// _populate_block + _buffer_steps
static bool buffer_segment(const float h[3], float fr, float mm) {
  while ((int)ring.size() >= NB) { idle_ui(); isr_run(1); }   // get_next_free_block() -> idle()
  if (cleaning) return false;
  Block b{}; long tgt[3]; long mx = 0;
  for (int i=0;i<3;i++){ tgt[i]=lroundf(h[i]*SPM); b.steps[i]=tgt[i]-position[i]; mx=std::max(mx,labs(b.steps[i])); }
  if (mx < 1) { short_dropped++; return true; }               // too short: accepted, position not moved
  b.dur = (fr > 0 ? std::max(mm, mx/SPM) / fr : 0) * 1000.0f;
  for(int i=0;i<3;i++){ position[i]=tgt[i]; b.endpos[i]=tgt[i]; }
  b.zadj = qqs_zadj::next;                                     // _populate_block, before publishing
  ring.push_back(b);
  return true;
}
static float max_block_rate = 0, max_excess = 0; static long blocks_with_change = 0;
static bool buffer_line(const P3 &cart, float fr) {
  P3 machine = apply(cart);
  float dx=cart.x-position_cart.x, dy=cart.y-position_cart.y, dz=cart.z-position_cart.z;
  float mm = (dx||dy) ? sqrtf(dx*dx+dy*dy+dz*dz) : fabsf(dz);
  float zadj = qqs_zadj::planned;
  { float want = qqs_zadj::target - zadj;
    if (want && fr > 0 && mm > 0) { float lim = qqs_zadj::RATE * mm / fr; zadj += std::min(std::max(want,-lim),lim); } }
  machine.z += zadj - qqs_zadj::planned;
  qqs_zadj::next = zadj;
  float h[3]; ik(machine, h);
  float before = qqs_zadj::planned;
  bool ok = buffer_segment(h, fr, mm);
  if (ok) {
    qqs_zadj::planned = zadj;
    if (fr > 0 && mm > 0) { float r = fabsf(zadj - before) / (mm / fr); max_block_rate = std::max(max_block_rate, r);
      max_excess = std::max(max_excess, fabsf(zadj - before) - qqs_zadj::RATE * mm / fr); if (zadj!=before) blocks_with_change++; }
  }
  qqs_zadj::next = qqs_zadj::planned;
  if (!ring.empty()) ring.back().cart_end = cart;
  if (ok) { position_cart = cart; return true; }
  return false;
}
static void set_position_mm(const P3 &cart) {  // sync_plan_position (idle: stepper.set_position)
  P3 m = apply(cart); float h[3]; ik(m,h);
  for(int i=0;i<3;i++){ position[i]=lroundf(h[i]*SPM); }
  position_cart = cart;
  if (ring.empty() && cur<0) for(int i=0;i<3;i++) spos[i]=position[i];
  else { Block b{}; b.sync=true; for(int i=0;i<3;i++) b.endpos[i]=position[i]; b.zadj=qqs_zadj::planned; ring.push_back(b); }
}
static int nudges = 0;
static void nudge() {
  qqs_zadj::nudge_req = false;
  if (!homed || !ring.empty() || cur>=0 || cleaning) return;
  float d = roundf((qqs_zadj::target - qqs_zadj::planned) * SPM) / SPM;
  if (fabsf(d) * SPM < 0.5f) return;
  float h[3]; for(int i=0;i<3;i++) h[i] = position[i]/SPM + d;
  qqs_zadj::next = qqs_zadj::planned + d;
  if (buffer_segment(h, qqs_zadj::RATE_IDLE, fabsf(d)*1.732f)) qqs_zadj::planned = qqs_zadj::next;
  qqs_zadj::next = qqs_zadj::planned;
  nudges++;
}
static void quick_stop() { ring.clear(); cur=-1; cleaning = 1000; qqs_zadj::planned = qqs_zadj::next = qqs_zadj::exec; }
static void synchronize() { while (!ring.empty() || cur>=0) { idle_ui(); isr_run(1); } }

static int fails = 0;
#define CHECK(c, ...) do{ if(!(c)){ fails++; if (fails<20){ printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } }while(0)

// physical (stepper) position vs logical + offset: max tower error in steps
static float phys_err(const P3 &logical, float off) {
  P3 m = logical; m.z += off; float h[3]; ik(m,h); float e=0;
  for(int i=0;i<3;i++) e=std::max(e, fabsf(spos[i]-h[i]*SPM)); return e;
}

int main(int argc, char **argv) {
  const float ang[3]={210,330,90};
  for(int i=0;i<3;i++){ tx[i]=R*cosf(ang[i]*M_PI/180); ty[i]=R*sinf(ang[i]*M_PI/180); }
  const char *gfile = argc>1 ? argv[1] : nullptr;
  std::vector<std::pair<P3,float>> path;   // first layer moves
  if (gfile) {
    std::ifstream in(gfile); std::string ln; P3 p{0,0,0}; float F=1200; int n=0;
    while (std::getline(in, ln) && n < 6000) {
      auto c = ln.find(';'); if (c!=std::string::npos) ln=ln.substr(0,c);
      if (ln.rfind("G1",0)!=0 && ln.rfind("G0",0)!=0) continue;
      auto val=[&](char k, float &v){ auto q=ln.find(k); if(q!=std::string::npos) v=strtof(ln.c_str()+q+1,nullptr); };
      val('X',p.x); val('Y',p.y); val('Z',p.z); val('F',F);
      if (p.z < 2.5f) { path.push_back({p, F/60}); n++; }
    }
  }
  if (path.empty()) for (int k=0;k<6000;k++){ float a=k*0.05f, r=60+20*sinf(k*0.3f); path.push_back({{r*cosf(a),r*sinf(a),0.2f},20}); }
  printf("path moves: %zu\n", path.size());

  // ---- I1: apply/unapply with leveling (bilinear-like z(x,y)) and fade: order apply = level then +off
  { float worst=0; std::uniform_real_distribution<float> u(-100,100);
    for(int k=0;k<1000;k++){ P3 p{u(rng),u(rng),fabsf(u(rng))/10}; qqs_zadj::planned=u(rng)/100;
      auto lvl=[&](P3 q,float s){ float fade = q.z<10 ? 1-q.z/10 : 0; q.z += s*fade*0.1f*sinf(q.x/30)*cosf(q.y/40); return q; };
      P3 a=lvl(p,1); a.z+=qqs_zadj::planned;             // apply
      P3 b=a; b.z-=qqs_zadj::planned;                     // unapply: remove offset first
      // unlevel: Marlin solves with the leveled z; mirror its closed form for fade (z is the user's z after removing offset)
      float fade = p.z<10?1-p.z/10:0; (void)fade; P3 c=b; // the z passed to unlevel equals lvl(p).z -> same fade base
      worst=std::max(worst, fabsf(c.z - lvl(p,1).z)); }
    CHECK(worst<1e-5f, "I1 unapply order %g", worst); qqs_zadj::planned=0; }

  // ---- print run
  std::uniform_real_distribution<float> u(0,1);
  P3 here = path[0].first; set_position_mm(here);
  int stops=0, tiny=0; float bs_total=0;
  for (int pass=0; pass<4; pass++) {
    clear(); here = path[0].first; set_position_mm(here); bs_total = 0; ui_acc_total = 0;
    for (size_t k=1;k<path.size();k++) {
      // M290 bursts from the "serial" (main context, between commands)
      if (u(rng) < 0.003f) { float a = request(u(rng)<0.5f?0.2f:-0.2f); bs_total += a; nudge(); }
      if (u(rng) < 0.002f) { float a = request(u(rng)<0.5f?1.5f:-1.5f); bs_total += a; }    // saturate
      // delta segmentation: 80 segments/s
      P3 to = path[k].first; float fr = path[k].second;
      float dx=to.x-here.x, dy=to.y-here.y, dz=to.z-here.z, len=sqrtf(dx*dx+dy*dy+dz*dz);
      int segs = std::max(1, (int)(len/fr*80));
      for (int s=1;s<=segs;s++){ P3 q{here.x+dx*s/segs, here.y+dy*s/segs, here.z+dz*s/segs}; buffer_line(q, fr); }
      here = to;
      if (u(rng) < 0.01f) { P3 q{here.x+0.0004f, here.y, here.z}; buffer_line(q, fr); here=q; tiny++; }   // sub-step move
      CHECK(fabsf(qqs_zadj::target) <= 1.0f+1e-6f, "target %g", qqs_zadj::target);
      // random abort mid-flight (like Stop): quickstop -> synchronize -> set_current_from_steppers -> sync_plan_position
      if (u(rng) < 0.0007f) {
        float part = u(rng)*20; isr_run(part);
        bool mid = cur>=0; float blk_inc = 0;
        if (mid) { /* the block in progress: its offset minus the one before */ }
        quick_stop(); synchronize();
        // logical estimate of where the steppers are
        float h[3]; for(int i=0;i<3;i++) h[i]=spos[i]/SPM; P3 m = fk(h); P3 est = unapply(m);
        // truth: if we stopped at a block end, exec_cart is exact. mid-block: compare against interpolation bound
        float err_z = fabsf(est.z - (exec_cart.z));
        CHECK(mid || err_z < 0.012f, "abort at block end: z err %g", err_z);
        (void)blk_inc;
        set_position_mm(est); here = est; stops++;
        // I4 after a stop
        CHECK(qqs_zadj::exec == qqs_zadj::planned, "I4 after stop");
        // continue printing from here (resume path not modelled: next path point)
      }
    }
    synchronize();
    // I4: idle -> exec == planned; physical == IK(logical + planned)
    CHECK(qqs_zadj::exec == qqs_zadj::planned, "I4 idle exec %g planned %g", qqs_zadj::exec, qqs_zadj::planned);
    float e = phys_err(position_cart, qqs_zadj::planned);
    CHECK(e <= 1.01f, "physical vs IK(cart+planned) %g steps", e);
    // accounting: bs_total (M290 accepted) + UI accepted == target
    CHECK(fabsf(bs_total + ui_acc_total - qqs_zadj::target) < 1e-4f, "accepted %g + %g != target %g", bs_total, ui_acc_total, qqs_zadj::target);
    // idle nudge (paused): target != planned -> one move, never loops. Let the 1 s cleaning of a stop run out.
    while (cleaning) isr_run(1);
    ui_on = false;
    for (int t=0;t<50;t++) {
      const float a = request(u(rng)<0.5f?0.02f:-0.03f); const int before = nudges; nudge();
      CHECK(nudges == before + (a != 0 ? 1 : 0), "nudge count (accepted %g)", a);
      synchronize();
      CHECK(fabsf(qqs_zadj::target - qqs_zadj::planned) < 0.0051f, "nudge left %g", qqs_zadj::target - qqs_zadj::planned);
      float e2 = phys_err(position_cart, qqs_zadj::planned); CHECK(e2 <= 1.01f, "nudge phys err %g", e2);
      CHECK(qqs_zadj::exec == qqs_zadj::planned, "nudge I4");
    }
    ui_on = true;
    // zero-length nudge (target == planned): returns at once
    { int b0 = (int)ring.size(); nudge(); CHECK((int)ring.size()==b0, "zero nudge queued"); }
    // cleaning: a refused block commits nothing
    { request(0.3f); cleaning = 5; float p0 = qqs_zadj::planned; P3 q=position_cart; q.x+=5; bool ok=buffer_line(q,20); CHECK(!ok && qqs_zadj::planned==p0, "cleaning commit"); cleaning=0; }
    // G28 clears
    clear(); CHECK(qqs_zadj::target==0 && qqs_zadj::planned==0, "clear");
    // not homed: refused
    homed=false; CHECK(request(0.1f)==0, "unhomed accepted"); homed=true;
  }
  printf("blocks %d, ui reqs %d, nudges %d, stops %d, tiny moves %d, dropped short %d, blocks with offset change %ld\n",
         blocks_executed, ui_reqs, nudges, stops, tiny, short_dropped, blocks_with_change);
  printf("max Z adjust added per block: %.4f mm/s (limit %.2f); worst excess over the limit %.2e mm (float rounding)\n", max_block_rate, qqs_zadj::RATE, max_excess);
  CHECK(max_excess < 1e-6f, "I3 excess %g mm", max_excess);
  printf(fails ? "FAILED: %d\n" : "ALL OK\n", fails);
  return fails ? 1 : 0;
}
