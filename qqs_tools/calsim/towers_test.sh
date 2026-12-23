#!/usr/bin/env bash
# v3.4.7: the manual calibration solver (cal_solve, cut out of qqs_tools.cpp) with the old and the new towers():
# same measurements in, answers compared.  towers_test.sh [old rev]   (default v3.4.6 = 41b8b3e, or a file)
set -euo pipefail
cd "$(dirname "$0")"; NEW=../../Marlin/src/lcd/tft/qqs/qqs_tools.cpp; O=$(mktemp -d); OLD=${1:-41b8b3e}
if [ -f "$OLD" ]; then cp "$OLD" "$O/old.cpp"; else git show "$OLD:Marlin/src/lcd/tft/qqs/qqs_tools.cpp" > "$O/old.cpp"; fi
python3 - "$O/old.cpp" "$NEW" "$O" <<'P'
import sys
for f,n in ((sys.argv[1],'old'),(sys.argv[2],'new')):
    s=open(f,encoding='utf-8').read(); a=s.index('  const float cal_pts['); b=s.index('  // ====',a)
    c=s.index('  struct DParams'); d=s.index('  // Thin-plate spline'); e=s.index('  bool cal_solve('); g=s.index('} // namespace qqs',e)
    open(sys.argv[3]+'/'+n+'.inc','w').write(s[a:b]+s[c:d]+s[e:g])
P
cat > "$O/t.cpp" <<'C'
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <random>
#include <algorithm>
#define sq(v) ((v)*(v))
#define ABS(v) ((v)<0?-(v):(v))
#define _MAX(a,b) std::max(a,b)
#define NOLESS(v,n) do{ if((n)>(v)) (v)=(n); }while(0)
#define LOOP_ABC(i) for(uint8_t i=0;i<3;i++)
#define LOOP_L_N(i,n) for(uint8_t i=0;i<(n);i++)
#define RADIANS(d) ((d)*float(M_PI)/180.0f)
#define CAL_MAX_PTS 19
using std::isfinite;
static float delta_height,delta_radius,delta_endstop_adj[3],delta_tower_angle_trim[3],delta_diagonal_rod=280,delta_diagonal_rod_trim[3];
struct Res{ float H,R,adj[3],ang[3],resid[CAL_MAX_PTS],resid_max; uint8_t idx[CAL_MAX_PTS],n; };
static float probe_z(){return -19.28f;}
namespace o { Res cal_res;
#include "old.inc"
}
namespace n { Res cal_res;
#include "new.inc"
}
int main(){ std::mt19937 g(1); auto U=[&](double a,double b){return std::uniform_real_distribution<double>(a,b)(g);}; std::normal_distribution<double> N(0,1);
 const uint8_t s7[7]={0,1,3,5,7,9,11}, s13[13]={0,1,3,5,7,9,11,13,14,15,16,17,18}; uint8_t s19[19]; for(int i=0;i<19;i++) s19[i]=i;
 struct{const char*n; double H,R,adj,ang,noise; bool edge; int cnt;} C[]={{"normal machine",0.5,0.3,0.3,0.25,0.02,false,20000},{"badly off",3,3,2,2,0.05,false,20000},{"near the 3 deg limit",0.5,0.5,0.5,0,0.02,true,20000},{"near the 5 mm limit",5.05,4.9,1,0.5,0.0,false,20000}};
 int bad=0; for(auto&c:C) for(int np:{7,13,19}){ const uint8_t*ix=np==7?s7:np==13?s13:s19; int verdict=0,ok=0,same=0,pass=0; double md=0; for(int k=0;k<c.cnt;k++){
  delta_height=352.46+U(-1,1); delta_radius=140.8+U(-1,1); LOOP_ABC(i){ delta_endstop_adj[i]=-U(0,.6); delta_tower_angle_trim[i]=i==2?0:U(-.2,.2);} 
  o::DParams p0; p0.H=delta_height-probe_z(); p0.R=delta_radius; LOOP_ABC(i){p0.adj[i]=delta_endstop_adj[i];p0.ang[i]=delta_tower_angle_trim[i];} o::DParams q=p0; q.H+=U(-c.H,c.H); q.R+=U(-c.R,c.R); q.adj[0]+=U(-c.adj,c.adj); q.adj[1]+=U(-c.adj,c.adj); if(c.edge){ q.ang[g()&1]=(g()&1?3:-3)+N(g)*0.002; } else { q.ang[0]+=U(-c.ang,c.ang); q.ang[1]+=U(-c.ang,c.ang);} 
  float z[19]; for(int i=0;i<np;i++){ double v=0; for(int t=0;t<6;t++) v-=o::z_with(o::cal_pts[ix[i]][0],o::cal_pts[ix[i]][1],v,p0,q); z[i]=float(std::round((v+N(g)*c.noise)*50)/50); if(c.edge&&(k&1)) z[i]=float(v); }
  memset(&o::cal_res,0,sizeof(Res)); memset(&n::cal_res,0,sizeof(Res)); bool a=o::cal_solve(z,ix,np), b=n::cal_solve(z,ix,np); if(a!=b) verdict++; if(a) ok++; if((o::cal_res.resid_max<=0.03f)!=(n::cal_res.resid_max<=0.03f)) pass++; if(!memcmp(&o::cal_res,&n::cal_res,sizeof(Res))) same++;
  if(a&&b){ auto&x=o::cal_res;auto&y=n::cal_res; md=std::max({md,(double)fabs(x.H-y.H),(double)fabs(x.R-y.R),(double)fabs(x.resid_max-y.resid_max)}); LOOP_ABC(i) md=std::max({md,(double)fabs(x.adj[i]-y.adj[i]),(double)fabs(x.ang[i]-y.ang[i])}); } }
  printf("%-22s %2d points  %d sets: accepted %5d, verdict differs %d, 0.03 mm pass differs %d, bit-identical %5d, largest difference %.1e\n",c.n,np,c.cnt,ok,verdict,pass,same,md); bad+=verdict+pass; }
 printf(bad?"DIFFERENT\n":"all verdicts the same\n"); return bad!=0; }
C
g++ -O2 -w -ffp-contract=off -I"$O" -o "$O/t" "$O/t.cpp" && "$O/t"
