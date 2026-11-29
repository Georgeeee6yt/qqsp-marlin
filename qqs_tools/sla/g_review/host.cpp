// Mock HAL and planner, exact production SLA functions included by run_host.py.
#include <cstdint>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>
#include <cstdlib>
#include <cassert>
#define ENABLED(x) x
#define SMOOTH_LA_POSITION_TRACKING 1
#define SMOOTH_LA_RELEASE_GAIN 1
#define S_CURVE_ACCELERATION 1
#define INPUT_SHAPING_E_SYNC 0
#define SMOOTH_LIN_ADV_HZ 1000
#define SMOOTH_LIN_ADV_INTERVAL 2000u
#define SMOOTH_LIN_ADV_EXP_ORDER 5
#define SMOOTH_LA_CORRECTION_MS 20
#define SLA_MAX_E_RATE 40000
#define LA_ADV_NEVER 0xFFFFFFFFu
#define _BV(n) (1u<<(n))
#define _MIN(a,b) std::min(a,b)
#define _MAX(a,b) std::max(a,b)
#define constrain(v,a,b) std::clamp(v,a,b)
#define NOMORE(v,b) ((v)=_MIN(v,b))
#define NOLESS(v,b) ((v)=_MAX(v,b))
#define LIMIT(v,a,b) ((v)=constrain(v,a,b))
#define ABS(v) std::abs(v)
#define MULT_Q(Q,X,Y) int32_t((int64_t(X)*int64_t(Y))>>(Q))
#define LOOP_L_N(i,n) for(int i=0;i<(n);++i)
#define TERN(c,a,b) ((c)?(a):(b))
#define TERN_0(...)
#define TERN_1(...) __VA_ARGS__
#define TERN_I(c,...) TERN_##c(__VA_ARGS__)
#define TERN_(c,...) TERN_I(c,__VA_ARGS__)
// v3.2.23 (Claude): G04 (sla_settling) was not taken into the firmware; QQS_PERF counters are off here.
#ifndef G_SETTLE
#define G_SETTLE 0
#endif
#define QQS_PERF 0
#define TBI(v,b) ((v)^=1u<<(b))
#define DIR_WAIT_BEFORE() ((void)0)
#define DIR_WAIT_AFTER() ((void)0)
#define REV_E_DIR(x) ((void)0)
#define NORM_E_DIR(x) ((void)0)
#define E_AXIS 0
struct block_t {
 uint32_t acceleration_time=0,cruise_time=0,deceleration_time=0,initial_rate=0,cruise_rate=0,final_rate=0,acceleration_time_inverse=0,deceleration_time_inverse=0;
 int32_t e_step_ratio_q30=0; bool use_advance_lead=false,sync=false,recalc=false;
 struct {int x=1,y=0,z=0;} steps;
 bool is_sync()const{return sync;}
};
struct MockPlanner {std::vector<block_t> blocks; uint64_t reads=0; uint8_t movesplanned(){return blocks.size();} block_t* get_future_block(uint8_t i){++reads; return blocks[i].recalc?nullptr:&blocks[i];}} planner;
static int32_t sla_raw_target=0,sla_k_q27=0,sla_alpha_q8=0,sla_refill_q8=1,sla_max_d=1,sla_vmax=0;
static void sla_update_consts(){} // Precomputed constants fed by fixture, no M900 parsing.
struct Stepper {
 inline static uint32_t curr_timer_tick=0,curr_step_rate=0,advance_tau_ticks=0,advance_alpha_q30=0,build_tau_ticks=0,build_alpha_q30=0,release_decay_q30=0;
 inline static int32_t sla_last_target=0,sla_last_rate=0,sla_smoothed[5]={},sla_nominal_pos=0,sla_emitted_pos=0,sla_extra_q8=0,sla_prev_raw=0,sla_peak=0;
 inline static volatile bool sla_settling=false;
 inline static uint32_t la_interval=LA_ADV_NEVER,nextAdvanceISR=LA_ADV_NEVER,last_direction_bits=0;
 inline static int32_t bezier_A=0,bezier_B=0,bezier_C=0; inline static uint32_t bezier_F=0,bezier_AV=0;
 inline static block_t* current_block=nullptr;
 inline static struct {int e;} count_direction{1};
 static bool motor_direction(int){return last_direction_bits&1;}
 static uint32_t calc_timer_interval(uint32_t rate){return 2000000u/rate;}
 static void smooth_lin_adv_reset(); static void set_la_interval(int32_t);
 static void _calc_bezier_curve_coeffs(int32_t,int32_t,uint32_t);static int32_t _eval_bezier_curve(uint32_t);
 static uint32_t sla_bezier(int32_t,int32_t,uint32_t,uint32_t,uint32_t);
 #if G_BUILD
 static bool sla_rate_in_block(const block_t*,uint32_t&,int32_t&);
 static bool smooth_lin_adv_lookahead(uint32_t,int32_t&,uint32_t);
 #else
 static bool smooth_lin_adv_lookahead(uint32_t,int32_t&);
 #endif
 static uint32_t smooth_lin_adv_isr();
 static bool pair(uint32_t a,uint32_t b,int32_t &r){
 #if G_BUILD
 return smooth_lin_adv_lookahead(a,r,b);
 #else
 int32_t q=0; bool ok=smooth_lin_adv_lookahead(a,r); if(ok && smooth_lin_adv_lookahead(b,q)) {NOMORE(r,q);return true;} return false;
 #endif
 }
};
#include "extracted.inc"
static uint32_t inverse(uint32_t t){return t?UINT32_MAX/t:UINT32_MAX;}
static uint32_t alpha(double tau){return tau?uint32_t((1-std::exp(-.005/tau))*(1u<<30)):(1u<<30);}
static void fixture(double k,double j,double B,double U,int a,int v){
 Stepper::smooth_lin_adv_reset();Stepper::current_block=nullptr;Stepper::curr_timer_tick=0;Stepper::curr_step_rate=0;
 Stepper::last_direction_bits=0;Stepper::count_direction.e=1;
 sla_k_q27=int32_t(k*(1u<<27));sla_alpha_q8=j>0&&k>0?std::clamp(int((j/k-1)*256),-256,1024):0;
 sla_refill_q8=15*415*256/1000+1;sla_max_d=a*415/1000;sla_vmax=v*415;
 Stepper::advance_tau_ticks=uint32_t(U*2000000);Stepper::build_tau_ticks=uint32_t(B*2000000);
 Stepper::advance_alpha_q30=alpha(U);Stepper::build_alpha_q30=alpha(B);Stepper::release_decay_q30=uint32_t(std::exp(-1.0/150)*(1u<<30));
}
static void fuzz(const char *output){FILE *fp=output?fopen(output,"wb"):nullptr; if(output) assert(fp);std::mt19937 gen(613);uint64_t hash=1469598103934665603ULL,reads=0;int valid=0,held=0;
 for(int n=0;n<100000;n++) {planner.blocks.clear();int len=gen()%32;for(int i=0;i<len;i++){block_t b;b.acceleration_time=gen()%5000;b.cruise_time=gen()%10000;b.deceleration_time=gen()%5000;b.initial_rate=100+gen()%10000;b.cruise_rate=b.initial_rate+gen()%15000;b.final_rate=100+gen()%b.cruise_rate;b.acceleration_time_inverse=inverse(b.acceleration_time);b.deceleration_time_inverse=inverse(b.deceleration_time);b.e_step_ratio_q30=int32_t(gen()%(1u<<30));b.use_advance_lead=gen()%4!=0;b.sync=gen()%13==0;b.recalc=gen()%29==0;planner.blocks.push_back(b);}uint32_t a=gen()%220000,b=n%4==0?a:gen()%220000;int32_t r=0;planner.reads=0;bool ok=Stepper::pair(a,b,r);reads+=planner.reads;if(ok)++valid;else ++held;if(fp){uint32_t word=ok?uint32_t(r):UINT32_MAX;fwrite(&word,sizeof(word),1,fp);}hash^=uint64_t(ok?uint32_t(r):UINT32_MAX);hash*=1099511628211ULL;}
 if(fp) fclose(fp);
 printf("lookahead cases=100000 valid=%d held=%d hash=%016llx reads=%llu\n",valid,held,(unsigned long long)hash,(unsigned long long)reads);
}
static void profile(double j,int a,int v){fixture(.6,j,.01,.06,a,v);block_t b;b.cruise_time=4000000;b.initial_rate=b.cruise_rate=b.final_rate=10000;b.e_step_ratio_q30=(1u<<30)/5;b.use_advance_lead=true;planner.blocks={b};Stepper::current_block=&planner.blocks[0];int64_t rem=0,nom_rem=0;int at_end=0,settle=-1;uint64_t hash=1469598103934665603ULL;
 for(int t=0;t<4000;t++){
  if(t==1000){Stepper::current_block=nullptr;planner.blocks.clear();at_end=Stepper::sla_emitted_pos;}
  Stepper::curr_step_rate=t<1000?10000:0;
  if(t<1000){nom_rem+=2000;Stepper::sla_nominal_pos+=nom_rem/1000;nom_rem%=1000;}
  Stepper::smooth_lin_adv_isr();rem+=Stepper::sla_last_rate;int pulses=rem/1000;rem%=1000;Stepper::sla_emitted_pos+=pulses;
  hash^=uint32_t(Stepper::sla_last_rate);hash*=1099511628211ULL;
  #if G_SETTLE
  if(t>=1000 && settle<0 && !Stepper::sla_settling)settle=t-1000;
  #endif
 }
 double error=Stepper::sla_emitted_pos-Stepper::sla_nominal_pos-Stepper::sla_smoothed[4]/256.;
 printf("profile J=%.1f A=%d V=%d err=%.4f tail=%d final_rate=%d settle_ms=%d hash=%016llx\n",j,a,v,error,Stepper::sla_emitted_pos-at_end,Stepper::sla_last_rate,settle,(unsigned long long)hash);
 assert(std::abs(error)<2 && Stepper::sla_last_rate==0);
 #if G_SETTLE
 assert(settle>=0 && !Stepper::sla_settling);
 #endif
}
// Signed E-only retract/prime, travel, then resume. No physical timing or motor model.
static void retract_profile(){
 fixture(.6,1.2,.01,.06,1000,25); int64_t rem=0,nom_rem=0; uint64_t hash=1469598103934665603ULL;
 struct Phase {int ms,rate,ratio,lead,xyz;};
 const Phase phases[]={{500,10000,1,1,1},{120,3000,-5,0,0},{180,10000,0,0,1},{120,3000,5,0,0},{500,10000,1,1,1},{3000,0,0,0,0}};
 for(auto p:phases){
  block_t b;b.cruise_time=p.ms*2000u;b.initial_rate=b.cruise_rate=b.final_rate=p.rate;
  b.e_step_ratio_q30=int32_t(int64_t(p.ratio)*(1u<<30)/5);b.use_advance_lead=p.lead;b.steps.x=p.xyz;
  planner.blocks.clear(); if(p.rate) {planner.blocks.push_back(b);Stepper::current_block=&planner.blocks[0];}else Stepper::current_block=nullptr;
  Stepper::curr_timer_tick=0;Stepper::curr_step_rate=p.rate;
  for(int t=0;t<p.ms;t++){
   nom_rem+=int64_t(p.rate)*p.ratio/5;Stepper::sla_nominal_pos+=nom_rem/1000;nom_rem%=1000;
   Stepper::smooth_lin_adv_isr();rem+=Stepper::sla_last_rate;Stepper::sla_emitted_pos+=rem/1000;rem%=1000;
   hash^=uint32_t(Stepper::sla_last_rate);hash*=1099511628211ULL;
  }
 }
 double err=Stepper::sla_emitted_pos-Stepper::sla_nominal_pos-Stepper::sla_smoothed[4]/256.;
 printf("signed retract/prime nominal=%d emitted=%d pressure=%.3f err=%.4f final_rate=%d hash=%016llx\n",Stepper::sla_nominal_pos,Stepper::sla_emitted_pos,Stepper::sla_smoothed[4]/256.,err,Stepper::sla_last_rate,(unsigned long long)hash);
 assert(std::abs(err)<2 && Stepper::sla_last_rate==0);
 #if G_SETTLE
 assert(!Stepper::sla_settling);
 #endif
}
static void finite_queue(){
 block_t b;b.cruise_time=2000;b.initial_rate=b.cruise_rate=b.final_rate=10000;b.e_step_ratio_q30=(1u<<30)/5;b.use_advance_lead=true;
 planner.blocks.assign(31,b); int32_t r=0;bool ok=Stepper::pair(120000,20000,r);assert(ok&&r==0);
 printf("finite queue 31 x 1 ms B=10 U=60 ms result=%d (tail semantics preserved)\n",r);
}
int main(int argc,char**argv){if(argc>1 && !strcmp(argv[1],"overflow")){fixture(1,0,0,0,20000,0);block_t b;b.cruise_time=4000000;b.initial_rate=b.cruise_rate=b.final_rate=20000;b.e_step_ratio_q30=(1u<<30)/2;b.use_advance_lead=true;planner.blocks={b};Stepper::current_block=&planner.blocks[0];Stepper::curr_step_rate=20000;Stepper::smooth_lin_adv_isr();printf("raw=%d rate=%d\n",sla_raw_target,Stepper::sla_last_rate);return 0;}
 fuzz(argc>2?argv[2]:nullptr);for(double j:{0.,1.2})for(int a:{1000,5000})for(int v:{0,25})profile(j,a,v);
 retract_profile();finite_queue();
 fixture(.6,0,.01,.02,5000,0);Stepper::set_la_interval(100);Stepper::nextAdvanceISR=5;Stepper::set_la_interval(0);printf("zero_rate_pending=%u\n",Stepper::nextAdvanceISR);Stepper::smooth_lin_adv_reset();assert(Stepper::nextAdvanceISR==LA_ADV_NEVER && Stepper::sla_last_rate==0 && Stepper::sla_nominal_pos==0 && Stepper::sla_emitted_pos==0);return 0;}
