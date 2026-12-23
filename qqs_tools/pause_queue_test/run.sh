#!/usr/bin/env bash
# v3.4.7: pause (M2000) at random moments, on the PC, with the real queue code of queue.cpp / queue.h: nothing of the file
# may run while paused, and after Resume every line of it must have run exactly once, in order.
# NOFIX=1: without qqs_unread_sd(), as before v3.4.7.
set -euo pipefail
cd "$(dirname "$0")"; SRC=${SRC:-../../Marlin/src}; O=$(mktemp -d)
python3 - "$SRC" "$O" <<'P'
import sys
rd=lambda f:open(sys.argv[1]+f,encoding='utf-8').read()
q=rd('/gcode/queue.cpp'); h=rd('/gcode/queue.h'); out=lambda n,s:open(sys.argv[2]+'/'+n,'w').write(s)
def cut(s,a,b): i=s.index(a); return s[i:s.index(b,i)+len(b)]
out('ring.inc', cut(h,'  struct CommandLine {','\n  };')+'\n'+cut(h,'  struct RingBuffer {','\n  };'))
out('sd.inc', cut(q,'  inline void GCodeQueue::get_sdcard_commands() {','\n  }\n'))
out('fn.inc', cut(q,'void GCodeQueue::RingBuffer::commit_command(','\n}\n')+cut(q,'bool GCodeQueue::RingBuffer::enqueue(','\n}\n')
  +cut(q,'inline void process_stream_char(','\n}\n')+cut(q,'inline bool process_line_done(','\n}\n')
  +cut(q,'void GCodeQueue::advance() {','\n}\n')+cut(q,'  void GCodeQueue::qqs_unread_sd() {','\n  }\n'))
P
cat > "$O/t.cpp" <<'C'
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#define ENABLED(x) x
#define DISABLED(x) !(x)
#define BOTH(a,b) (a&&b)
#define EITHER(a,b) (a||b)
#define QQS_UI 1
#define POWER_LOSS_RECOVERY 1
#define HAS_MULTI_SERIAL 1
#define SDSUPPORT 0
#define PARK_HEAD_ON_PAUSE 1
#define BUFFER_MONITORING 0
#define PAREN_COMMENTS 0
#define GCODE_QUOTED_STRINGS 0
#define DELTA 1
#define TERN_(a,b) TT_##a(b)
#define TT_QQS_UI(b) b
#define TT_POWER_LOSS_RECOVERY(b) b
#define TT_HAS_MULTI_SERIAL(b) b
#define TT_GCODE_REPEAT_MARKERS(b)
#define TT_PAREN_COMMENTS(b)
#define TT_GCODE_QUOTED_STRINGS(b)
#define TERN0(a,b) (b)
#define OPTARG(a,...) , __VA_ARGS__
#define SERIAL_ERROR_MSG(x)
#define ISEOL(c) ((c)=='\n'||(c)=='\r')
#define NUMERIC(c) ((c)>='0'&&(c)<='9')
#define BUFSIZE 16
#define MAX_CMD_SIZE 96
#define PS_NORMAL 0
#define PS_EOL 1
#define PS_QUOTED 2
#define PS_PAREN 3
#define PS_ESC 4
typedef const char* PGM_P;
struct serial_index_t{ int8_t index=-1; serial_index_t(int8_t i=-1):index(i){} };
static std::string F; static uint32_t P_; 
struct Card{ struct{bool sdprinting=false,sdprintdone=false;}flag; static uint32_t getIndex(){return P_;} static void setIndex(uint32_t i){P_=i;}
  static bool eof(){return P_>=F.size();} static int16_t get(){return P_<F.size()?(uint8_t)F[P_++]:-1;} void pauseSDPrint(){flag.sdprinting=false;} void fileHasFinished(){flag.sdprinting=false;flag.sdprintdone=true;} } card;
#define IS_SD_FETCHING() (!card.flag.sdprintdone && card.flag.sdprinting)
struct Rec{ uint32_t cmd_sdpos=0, sdpos[BUFSIZE]; uint8_t queue_index_r; void commit_sdpos(uint8_t i){sdpos[i]=cmd_sdpos;} } recovery;
struct { void task(){} } thermalManager;
struct { void early_parse_M808(char*){} } repeat;
struct GCodeQueue{
#include "ring.inc"
  static RingBuffer ring_buffer; static void advance(); static void get_sdcard_commands(); static void qqs_unread_sd(); static bool qqs_ring_cmd;
  static bool process_injected_command_P(){return false;} static bool process_injected_command(); };
GCodeQueue::RingBuffer GCodeQueue::ring_buffer; bool GCodeQueue::qqs_ring_cmd=false;
static bool paused, inj; static std::vector<std::string> ran, sent, serial; static long leak;
static void M2000(){ if(paused||!card.flag.sdprinting) return; if(!getenv("NOFIX")) GCodeQueue::qqs_unread_sd(); card.pauseSDPrint(); paused=true; }
bool GCodeQueue::process_injected_command(){ if(!inj) return false; inj=false; M2000(); return true; }
struct { void process_next_command(){ std::string s=GCodeQueue::ring_buffer.peek_next_command_string(); if(s[0]=='S'){ serial.push_back(s); return; } if(s=="M2000"){ M2000(); return; } if(paused) leak++; ran.push_back(s);} } gcode;
#include "fn.inc"
#include "sd.inc"
int main(){ long bad=0, pauses=0; for(int seed=1;seed<=3000;seed++){ srand(seed); F.clear(); std::vector<std::string> want; int n=20+rand()%300; bool m=seed%3==0;
  for(int i=0;i<n;i++){ int k=rand()%10; const char *e=seed%2?"\n":"\r\n"; if(k==0) F+=e; else if(k==1) F+=std::string(";c ")+std::to_string(i)+e; else if(m&&k==2&&rand()%6==0) F+=std::string("M2000")+e; else { std::string s="G1 X"+std::to_string(i); want.push_back(s); F+=s+(k==3?" ; note":"")+(i==n-1&&seed%5==0?"":e); if(k==3) want.back()=s+" "; } }
  P_=0; recovery=Rec(); card=Card(); GCodeQueue::ring_buffer.clear(); ran.clear(); sent.clear(); serial.clear(); paused=inj=false; card.flag.sdprinting=true; int idle=0, id=0;
  for(long t=0;t<200000&&idle<200;t++){ GCodeQueue::get_sdcard_commands(); if(rand()%7==0){ std::string s="S"+std::to_string(id++); if(GCodeQueue::ring_buffer.enqueue(s.c_str(),false,1)) sent.push_back(s); else id--; if(card.flag.sdprintdone&&id>2000) break; }
    if(!paused&&rand()%40==0) inj=true; bool was=paused; if(!GCodeQueue::ring_buffer.empty()||inj) GCodeQueue::advance(); if(paused&&!was) pauses++;
    if(paused&&rand()%30==0){ paused=false; card.flag.sdprinting=true; } if(card.flag.sdprintdone) idle++; }
  while(!GCodeQueue::ring_buffer.empty()) GCodeQueue::advance();
  for(auto&s:ran) while(!s.empty()&&s.back()==' ') s.pop_back(); for(auto&s:want) while(!s.empty()&&s.back()==' ') s.pop_back();
  if(ran!=want||serial!=sent) bad++; }
 printf("3000 prints, %ld pauses: %ld moves of the print ran while paused, %ld prints with a line lost / twice / out of order\n%s\n",pauses,leak,bad,bad||leak?"BAD":"all OK"); return bad||leak; }
C
g++ -O1 -fpermissive -w -I"$O" -o "$O/t" "$O/t.cpp" && "$O/t"
