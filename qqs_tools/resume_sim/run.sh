#!/usr/bin/env bash
# v3.4.6 (GPT R3 F14-A): pause -> (home) -> resume on the PC, with the real reachable() ... park_point() of qqs_motion.cpp
# and the real "way back" block of qqs_resume_unpark(). Checks every point of the way against the towers.
set -euo pipefail
cd "$(dirname "$0")"; SRC=${SRC:-../../Marlin/src}; O=$(mktemp -d)
python3 - "$SRC" "$O" <<'P'
import sys
s=open(sys.argv[1]+'/lcd/tft/qqs/qqs_motion.cpp',encoding='utf-8').read()
a=s.index('  // Carriage height of tower i'); b=s.index('} // namespace qqs'); open(sys.argv[2]+'/m.inc','w').write(s[a:b])
p=open(sys.argv[1]+'/feature/pause.cpp',encoding='utf-8').read()
a=p.index('  // Homed or moved while paused'); b=p.index('  // Unretract what pause_print() retracted (not after'); open(sys.argv[2]+'/r.inc','w').write(p[a:b])
P
cat > "$O/t.cpp" <<'C'
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <algorithm>
struct xyz_pos_t{float x,y,z;}; struct D:xyz_pos_t{float e;void set(float a,float b,float c,float d){x=a;y=b;z=c;e=d;}};
#define sq(v) ((v)*(v))
#define SQRT(v) sqrtf(v)
#define HYPOT2(a,b) (sq(a)+sq(b))
#define LOOP_ABC(i) for(uint8_t i=0;i<3;i++)
#define TERN0(a,b) 0
#define NOMORE(v,n) do{ if((n)<(v)) (v)=(n); }while(0)
#define constrain(v,l,h) ((v)<(l)?(l):(v)>(h)?(h):(v))
#define DELTA_PRINTABLE_RADIUS 130.0f
#define _MAX(a,b) std::max<float>(a,b)
#define _MIN(a,b) std::min<float>(a,b)
#define TR(a,b) b
static xyz_pos_t delta_tower[3]; static float delta_diagonal_rod_2_tower[3], delta_height=355.62f;
namespace qqs { bool reachable(const xyz_pos_t &p,const float margin=2.0f); float z_max_at(float,float);
#include "m.inc"
}
struct { void set_status(const char*){} } ui;
static D current_position,destination,resume_position; static float worst; enum{NOZZLE_PARK_XY_FEEDRATE,NOZZLE_PARK_Z_FEEDRATE};
static void walk(xyz_pos_t a,xyz_pos_t b){ for(int k=0;k<=100;k++){ float t=k/100.f; xyz_pos_t p{a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t},h{0,0,delta_height}; LOOP_ABC(i){ float c,q; qqs::carriage_z(p,i,c); qqs::carriage_z(h,i,q); worst=std::max(worst,c-q);} } }
static float low; static void go(xyz_pos_t b){ walk(current_position,b); (xyz_pos_t&)current_position=b; low=std::min(low,b.z); }
static void do_blocking_move_to_z(float z,int){ go({current_position.x,current_position.y,z}); }
static void prepare_internal_move_to_destination(int){ go(destination); }
static bool back(){
#include "r.inc"
return true; }
int main(){ int bad=0; for(int dev=0;dev<3;dev++){ float R=140.8f+dev*0.5f, A[3]={210,330,90}; delta_height=dev==1?352.46f:355.62f; LOOP_ABC(i){ delta_tower[i]={R*cosf(A[i]*M_PI/180),R*sinf(A[i]*M_PI/180),0}; delta_diagonal_rod_2_tower[i]=sq(280.0f); }
 for(int home=0;home<2;home++){ long n=0,ref=0,down=0; float w=-1e9,refz=1e9; for(int a=0;a<360;a+=3) for(int r=0;r<=130;r+=5) for(float z=0.2f;z<delta_height;z+=z<290?17.3f:1.1f){ xyz_pos_t f{r*cosf(a*M_PI/180),r*sinf(a*M_PI/180),z}; if(!qqs::reachable(f,0)) continue; n++;
  (xyz_pos_t&)resume_position=f; (xyz_pos_t&)current_position=f; worst=-1e9; low=1e9; xyz_pos_t p=qqs::park_point(f); if(p.x!=f.x||p.y!=f.y||p.z!=f.z){ do_blocking_move_to_z(p.z,0); destination.set(p.x,p.y,p.z,0); prepare_internal_move_to_destination(0);} 
  if(home) (xyz_pos_t&)current_position={0,0,delta_height}; float wp=worst; worst=-1e9; if(!back()){ ref++; refz=std::min(refz,z); worst=wp; } else if(current_position.x!=f.x||current_position.z!=f.z) bad++; if(low<f.z-0.001f) down++; float lim=qqs::reachable(f)?worst:std::min(worst,0.f); w=std::max(w,lim); if(worst>0.001f) bad++; if(!home&&ref) bad++; }
  printf("H %.2f R %.1f  %-22s %6ld pauses: highest carriage %.2f mm from the top end, %ld refused (from Z %.1f), %ld went below the print\n",delta_height,R,home?"pause, home, resume":"pause, resume",n,-w,ref,ref?refz:0.f,down); } } printf(bad?"BAD %d\n":"all OK\n",bad); return bad!=0; }
C
g++ -O2 -w -I"$O" -o "$O/t" "$O/t.cpp" && "$O/t"
