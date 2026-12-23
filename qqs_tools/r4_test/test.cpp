#include <cstdio>
#include <cstring>
#include <cmath>
#include <cctype>
#include <string>
#include <functional>
#include <cstdint>
#include <cstdlib>
using std::string; using std::isnan;
typedef uint32_t millis_t; static uint32_t now_ms=1000; static uint32_t millis(){return now_ms;}
#define PSTR(x) x
#define F(x) x
#define sprintf_P sprintf
#define strcat_P strcat
#define M23_STR "M23 %s"
#define TR(z,e) e
#define ABS(x) fabs(x)
#define LOOP_ABC(i) for(int i=0;i<3;i++)
#define PENDING(a,b) ((int32_t)((a)-(b))<0)
#define ELAPSED(a,b) (!PENDING(a,b))
#define SERIAL_ECHOLNPGM(x)
#define SERIAL_ECHOLN(x)
#define NOMORE(a,b)
#define NOLESS(a,b)
#define _MAX(a,b) ((a)>(b)?(a):(b))
#define SQRT sqrt
#define sq(x) ((x)*(x))
#define DONE_BUZZ(x)
#define MKS_WIFI
#define MAXPATHNAMELENGTH 105
static string scr="?"; static int bad=0; static void check(const char*w,bool ok){ printf("%-4s %s\n",ok?"ok":"BAD",w); bad+=!ok; }
#define SCREEN(n) static void n(){ scr=#n; }
SCREEN(files_screen) SCREEN(cal_point_screen) SCREEN(wz_screen) SCREEN(wz_end_screen) SCREEN(ph_paper_screen) SCREEN(ph_fail_screen) SCREEN(rp_result_screen) SCREEN(dc_result_screen) SCREEN(au_result_screen) SCREEN(gate_fail_screen)
SCREEN(go_mesh) SCREEN(go_dg) SCREEN(go_probe)
struct{ void goto_screen(void(*f)()){f();} void return_to_status(){scr="status";} void reset_status(){} void set_status(const char*){} } ui; static void redraw(){}
struct{ bool moving=false; bool has_blocks_queued(){return moving;} } planner;
struct{ string inj; bool busy=false; void inject(const char*s){inj=s;} bool has_commands_queued(){return busy||!inj.empty();} } queue;
static bool run(const char*g){ if(!queue.inj.empty()||queue.busy) return false; queue.inject(g); return true; }
static bool busy_refuse(){ return queue.has_commands_queued()||planner.moving; } static bool job_active(){return false;}
// card: files by full path
#include <map>
static std::map<string,string> disk; 
static bool cdFail=false,mounted=true,mountFail=false; static int delRes=-1;   // -1 = really delete
struct CardReader { static uint8_t qqs_mounts; static string cwd; static void openAndPrintFile(const char*); bool isMounted(){return mounted;} void mount(){qqs_mounts++;cwd="";mounted=!mountFail;} void cdroot(){cwd="";}
  bool qqs_cwd(char*p,int){strcpy(p,cwd.c_str());return true;} bool qqs_cd(const char*p){ if(!mounted) return false; if(cdFail){cwd="";return false;} cwd=p;return true;} } card; uint8_t CardReader::qqs_mounts=1; string CardReader::cwd;
static uint8_t fb_mounts=1,fb_depth=0; static uint16_t fb_page=0; static bool fb_dirty=false,fc_ask=false; static const char*fc_note=0; static char fb_dos[13];
static uint8_t qqs_file_delete(const char*p,const uint32_t*){ uint8_t r=delRes>=0?delRes:disk.erase(p)?0:3; card.mount(); return r; }
static uint8_t qqs_file_delete(const char*p){ return qqs_file_delete(p,nullptr); }
#define ERR_BUZZ()
static string printed(){ char f[64]; if(sscanf(queue.inj.c_str(),"M23 %63s",f)!=1) return ""; string s=f; for(auto&c:s)c=toupper(c); return card.cwd+"/"+s; }
// calibration
static struct{ float H,R,adj[3],ang[3]; float resid; } cal_res; static float cal_orig_H,cal_orig_R,cal_orig_adj[3],cal_orig_ang[3],delta_height,delta_radius,delta_endstop_adj[3],delta_tower_angle_trim[3];
static bool cal_ok,cal_unsent,cal_active,mm,mm_dg; static uint8_t cal_idx,cal_n=13,cal_round; static float cal_prev,cal_cur; static uint8_t ord[]={5,1,2,3}; static uint8_t*cal_order(uint8_t){return ord;} static uint8_t cal_pt(){return ord[cal_idx];}
static char*cal_heat_back(char*o){strcpy(o,"M104 S0\nM140 S0");return o;}
// wizard
enum:uint8_t{S_REP,S_PIDH,S_PIDB,S_PH,S_AUTO,S_CAL}; enum{ST_TODO,ST_DONE,ST_FAIL,ST_SKIP}; static struct{ bool active,pend; uint8_t cur,n,seq[4],st[4]; uint32_t save0,ret_ms; } wz; static uint32_t qqs_save_seq; static bool qqs_save_ok,wait_for_user;
static void first_todo(){ wz.cur=wz.n; for(int i=0;i<wz.n;i++) if(wz.st[i]==ST_TODO||wz.st[i]==ST_FAIL){wz.cur=i;break;} }
static void save_queued(){} static void mesh_note(const char*){}
// probe job
struct ProbeJob{ enum{AS_WORK,AS_DONE}; enum{GATE_OK,GATE_FAIL,GATE_STOP}; char kind; bool ok,done,running,abort,g33_ok,mesh_ok; uint8_t stage,gate,i; float measured,trig_z,z[10]; }; static ProbeJob pj;
static struct{bool seen_test(char){return true;}} parser; static struct{float z;} probe_off_s; struct xyz{float z;} current_position; static int step; static int cancelAt; static void tick(){ if(++step==cancelAt) pj.abort=true; }
#define PROBE_PT_RAISE 0
static float meas; static struct{ xyz offset; float probe_at_point(int,int,int,int,bool,bool){tick();return meas;} } probe; static bool homed; static struct{ void process_subcommands_now(const char*){tick();homed=true;} } gcode;
static void pj_begin(char k){pj=ProbeJob();pj.kind=k;pj.running=true;} static uint8_t probe_gate(bool){return ProbeJob::GATE_OK;} static void gate_end(uint8_t){} static void cal_frame(bool e){cal_active=e;} static void probe_off(){tick();}
static void do_blocking_move_to_z(float,int){tick();homed=false;} static void do_blocking_move_to_xy(int,int,int){tick();homed=false;} static void pj_end(bool ok){pj.ok=ok;pj.done=true;pj.running=false;}
static float ph_z; static bool m48_ser,me_for_dg;
#include "ui.inc"
#include "h.inc"
#include "job.inc"
#if __has_include("cwd.inc")
namespace cw {   // a chain of folders "1".."12" below the root, each with its cluster number
#define MAX_DIR_DEPTH 10
#define TERN0(a,b) b
#define TERN_(a,b)
#define LOOP_L_N(i,n) for(uint8_t i=0;i<(n);i++)
#define SERIAL_ECHO_MSG(a,b)
#define O_READ 1
struct MediaFile{ uint32_t c=0; bool open(MediaFile*p,const char*n,int){ if(atoi(n)!=int(p->c)+1||p->c>=12) return false; c=p->c+1; return true; } bool getDosName(char*o){ sprintf(o,"%u",c); return true; } uint32_t firstCluster()const{return c;} };
struct CardReader{ static MediaFile root,workDir,workDirParents[MAX_DIR_DEPTH]; static uint8_t workDirDepth; static struct F{bool workDirIsRoot;} flag; static MediaFile&getWorkDir(){return workDir;} static bool isMounted(){return true;} static bool qqs_cwd(char*,const uint16_t); static bool qqs_cd(const char*); static void cd(const char*); static int8_t cdup(); static void cdroot(); };
MediaFile CardReader::root,CardReader::workDir,CardReader::workDirParents[MAX_DIR_DEPTH]; uint8_t CardReader::workDirDepth; CardReader::F CardReader::flag;
#include "cwd.inc"
static bool test(){ CardReader c; c.cdroot(); string want; bool ok=true; char p[200]; for(int i=1;i<=12;i++){ char n[4]; sprintf(n,"%d",i); c.cd(n); if(i<=10) want+=string("/")+n; bool k=c.qqs_cwd(p,sizeof p); if(k&&(want!=p||c.workDir.c!=c.workDirDepth)) ok=false; if(i<=10&&!k) ok=false; }
  ok=ok&&c.workDirDepth==10&&c.workDir.c==10; string deep=p; c.cdup(); ok=ok&&c.qqs_cwd(p,sizeof p)&&c.workDir.c==9; ok=ok&&c.qqs_cd(deep.c_str())&&c.workDir.c==10; c.cd("99"); ok=ok&&c.workDirDepth==10; ok=ok&&!c.qqs_cd("/1/7"); c.cdroot(); ok=ok&&c.qqs_cwd(p,sizeof p)&&!*p;
  c.cd("1"); c.workDir.c=5; ok=ok&&!c.qqs_cwd(p,sizeof p); return ok; }
}
#define HAS_CWD
#endif
int main(){
  auto pick=[&]{ disk.clear(); disk["/TEST.GCO"]=disk["/PARTS/TEST.GCO"]="x"; card.cwd="/PARTS"; fb_depth=1; fb_mounts=card.qqs_mounts; strcpy(fb_dos,"TEST.GCO"); queue.inj=""; scr="confirm"; };
  pick(); fc_start(); check("F15 start: prints the file that was picked",printed()=="/PARTS/TEST.GCO"&&scr=="status");
  pick(); card.mount(); fc_start(); check("F15 start after an upload: nothing starts, back to the list",printed()==""&&scr=="files_screen");
#ifdef HAS_DEL
  pick(); fc_del(); check("delete: asks first",fc_ask&&disk.size()==2); fc_del_no(); check("delete: Cancel",!fc_ask&&disk.size()==2&&scr=="confirm");
  fc_del(); fc_del_yes(); check("delete: only the picked one, still in its folder, list read again",disk.count("/TEST.GCO")&&!disk.count("/PARTS/TEST.GCO")&&card.cwd=="/PARTS"&&fb_depth==1&&fb_mounts==card.qqs_mounts&&fb_dirty&&scr=="files_screen");
  pick(); fc_del(); card.mount(); fc_del_yes(); check("delete after an upload meanwhile: nothing deleted, back to the list",disk.size()==2&&scr=="files_screen");
  // GPT R5 F20: the card is back but the folder is not, or the card is not back: the picked name means nothing any more
  for(int r=0;r<9;r++) for(int k=1;k<4;k++){ pick(); mountFail=k&2; cdFail=k&1; delRes=r; fc_del(); fc_del_yes(); delRes=-1; mountFail=cdFail=false; bool gone=scr=="files_screen"&&fb_stale(); mounted=true; queue.inj=""; scr="confirm"; fc_start(); fc_ask=true; fc_del_yes(); if(!gone||printed()!=""||disk.size()!=2){ printf("     delete result %d, way back %d\n",r,k); check("F20 way back failed: the old pick is dead",false); } }
  check("F20 way back failed (27 cases): no print, no delete with the old pick",true);
  pick(); delRes=6; fc_del(); fc_del_yes(); delRes=-1; check("delete refused, folder back: stays, says so",scr=="confirm"&&fc_note&&!fb_stale()&&card.cwd=="/PARTS"&&disk.size()==2);
  pick(); queue.busy=true; fc_start(); check("start while moving: refused, nothing replaced",queue.inj==""&&scr=="confirm"); queue.busy=false;
#ifdef HAS_CWD
  check("F22 folders 10, 11, 12 deep, back up, not there, doubtful",cw::test());
#endif
  pick(); queue.busy=true; fc_del(); check("delete while moving: refused",!fc_ask&&fc_note); queue.busy=false;
#endif
  auto cal=[&]{ cal_orig_H=delta_height=355; cal_orig_R=delta_radius=140; for(int i=0;i<3;i++) cal_orig_adj[i]=delta_endstop_adj[i]=cal_orig_ang[i]=delta_tower_angle_trim[i]=0; cal_res={355.5f,140.3f,{-.1f,-.2f,0},{.1f,.2f,0},.08f}; cal_ok=cal_active=true; cal_unsent=true; cal_round=1; cal_idx=12; queue.inj=""; scr="result"; };
  cal(); queue.inj="M2006 Z5"; cal_leave(); check("F17 Quit while the nozzle goes up: result kept",cal_res.H==355.5f&&cal_res.R==140.3f&&cal_res.adj[1]==-.2f&&cal_unsent&&scr=="result"); check("F17 ... and Save does not turn green",!cal_settled());
  cal_again(); check("F17 Apply while busy: nothing changes",cal_round==1&&cal_idx==12&&scr=="result");
  cal(); cal_leave(); check("F17 Quit when idle: start values back, applied, home screen",cal_res.H==355&&cal_res.R==140&&!cal_unsent&&queue.inj.rfind("M2006 A",0)==0&&scr=="status");
  cal(); cal_again(); check("F17 Apply when idle: next round from the first point",cal_round==2&&cal_idx==0&&queue.inj.find("P5 ")!=string::npos&&scr=="cal_point_screen");
  for(int mesh=0;mesh<2;mesh++) for(int saved=0;saved<2;saved++){ wz={true,false,0,2,{S_AUTO,S_CAL},{}}; pj=ProbeJob(); pj.g33_ok=true; pj.mesh_ok=mesh; queue.inj=""; au_save(); qqs_save_seq++; qqs_save_ok=saved; now_ms+=2000; wz_poll(); char w[80]; sprintf(w,"F16 mesh %s, M500 %s: step %s",mesh?"made":"failed",saved?"ok":"failed",mesh&&saved?"done":"not done"); check(w,(wz.st[0]==ST_DONE)==(mesh&&saved)&&scr=="wz_screen"); }
  meas=1; int n=0; for(cancelAt=0;cancelAt<=8;cancelAt++){ step=0; cal_active=homed=false; m2007h(); bool cancelled=pj.abort; job_end(); bool good= cancelled ? scr=="go_probe"&&!cal_active&&homed : scr=="ph_paper_screen"&&cal_active; if(!good){ printf("     cancel at step %d: %s, calibration frame %s\n",cancelAt,scr.c_str(),cal_active?"still on":"off"); n++; } } check("F18 abort flag set at any step of the probe height (the screen itself offers Cancel only before the measuring)",!n);
  cancelAt=0; step=0; m2007h(); au_cancel(); job_end(); check("F18 Cancel tapped after the end: goes on",scr=="ph_paper_screen"); 
  meas=NAN; step=0; m2007h(); job_end(); check("F18 no probe signal: fail page, frame off",scr=="ph_fail_screen"&&!cal_active);
  puts(bad?"FAIL":"all OK"); return bad!=0; }
