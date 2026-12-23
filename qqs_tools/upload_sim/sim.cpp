#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <deque>
#include <map>
#include <vector>
#include <functional>
#include <ucontext.h>
using std::string;
// ---------- world ----------
static uint64_t T=0;                       // us
static ucontext_t cB,cM,cMain; static char stB[1<<18],stM[1<<18];
static int cur=0;                          // 1 board 2 module
static bool qqs_io4_hold=false; static bool io4=true, espRst=false, trace=false; static uint32_t bBaud=115200,mBaud=115200;
static bool same(uint32_t a,uint32_t b){ double r=double(a)/b; return r>0.95&&r<1.05; }
static std::deque<uint8_t> bRx,mRx; static bool dmaOn=false;
static int resets=0; static std::vector<string> blog;
static void swB(){ cur=1; swapcontext(&cM,&cB); } static void swM(){ cur=2; swapcontext(&cB,&cM); }
static void dma_byte(uint8_t);
static uint32_t dropAt=0,sentBytes=0;       // drop one byte in the fast stream
static uint32_t corruptLenAt=0;
static void toBoard(uint8_t c){ bool ok=same(bBaud,mBaud); if(dmaOn&&mBaud>200000){ ++sentBytes; if(dropAt&&sentBytes==dropAt) return; if(corruptLenAt&&sentBytes==corruptLenAt) c=0xFF; } if(!ok) c=uint8_t(c*37+91);
  if(dmaOn) dma_byte(c); else if(bRx.size()<512) bRx.push_back(c); }
// ---------- SD ----------
typedef unsigned UINT; typedef int FRESULT; enum{FR_OK=0,FR_DISK_ERR=1,FR_NO_FILE=4,FR_EXIST=8,FR_LOCKED=9}; enum{FA_CREATE_ALWAYS=8,FA_WRITE=2};
static std::map<string,string> sd; static long sdFree=1L<<40; static bool closeErr=false,renErr=false; static int mountErr=0; static long writeErrAt=-1; static uint32_t sdWriteUs=3000;
typedef uint32_t DWORD; typedef uint32_t LBA_t; enum{FS_FAT16=2,FS_FAT32=3}; enum{RES_OK=0};
// a 4 GB card, 32 KB clusters. What the card says is free (FSInfo): right, missing, too low (0) or too high
struct FIL{string n;}; struct FATFS{ uint8_t fs_type=FS_FAT32,pdrv=0,fsi_flag=0; uint16_t csize=64; DWORD n_fatent=122074,free_clst=0,fatbase=100; }; static FATFS FATFS_Obj; static FRESULT res;
enum{I_RIGHT,I_NONE,I_LOW,I_HIGH}; static int fsinfo=I_RIGHT; static uint32_t scanUs=300; static int scans=0;
static DWORD freeClus(){ long f=sdFree/32768; return f>122072?122072:f; }
static string nm(const char*p){ string s(p); return s.rfind("0:/",0)==0?s.substr(3):s; }
static FRESULT f_mount(FATFS*,const char*,int){ FATFS_Obj.free_clst= fsinfo==I_NONE?0xFFFFFFFF: fsinfo==I_LOW?0: fsinfo==I_HIGH?122072: freeClus(); return FR_OK;}
static FRESULT f_open(FIL*f,const char*n,int){ f->n=nm(n); sd[f->n]=""; return FR_OK; }
static void bspend(uint64_t us);
static int disk_read(uint8_t,uint8_t*b,uint32_t s,uint32_t n){ scans++; bspend(scanUs*n); uint32_t*e=(uint32_t*)b; for(uint32_t i=0;i<n*128;i++){ uint32_t c=(s-FATFS_Obj.fatbase)*128+i; e[i]= c>=FATFS_Obj.n_fatent-freeClus()?0xF0000000:0x0FFFFFFF; } return RES_OK; }
static FRESULT f_write(FIL*f,const uint8_t*d,UINT n,UINT*w){ bspend(sdWriteUs); if(writeErrAt>=0&&(long)sd[f->n].size()>=writeErrAt){*w=0;return FR_DISK_ERR;} UINT k=n; if((long)k>sdFree) k=sdFree; sdFree-=k; sd[f->n].append((const char*)d,k); *w=k; return FR_OK; }
static bool syncErr=false; static int syncs=0; static FRESULT f_sync(FIL*){ syncs++; bspend(sdWriteUs*4); return syncErr?FR_DISK_ERR:FR_OK; }
static FRESULT f_close(FIL*){ return closeErr?FR_DISK_ERR:FR_OK; }
static FRESULT f_unlink(const char*n){ return sd.erase(nm(n))?FR_OK:FR_NO_FILE; }
static FRESULT f_rename(const char*a,const char*b){ if(renErr) return FR_DISK_ERR; if(sd.count(nm(b))) return FR_EXIST; auto it=sd.find(nm(a)); if(it==sd.end()) return FR_NO_FILE; string v=it->second; sd.erase(it); sd[nm(b)]=v; return FR_OK; }
// ---------- board mocks ----------
namespace board {
typedef uint32_t millis_t;
#define ESP_PROTOC_HEAD (uint8_t)0xa5
#define ESP_PROTOC_TAIL (uint8_t)0xfc
#define ESP_TYPE_FILE_FRAGMENT (uint8_t)3
#define ESP_PACKET_SIZE 1024
#define FILE_BUFFER_SIZE (1024*6)
#define DMA_TIMEOUT 400000     // about 12 s of 30 us polls
#define DEBUG(...)
#define ERROR(...)
#define ENABLED(x) 0
#define PIN_EXISTS(x) 0
#define TERN_(a,b) b
#define HOTENDS 1
#define HAS_THERMAL_PROTECTION 1
#define LOW 0
#define HIGH 1
#define _MIN(a,b) ((a)<(b)?(a):(b))
#define OUT_WRITE(a,b)
#define BAUDRATE_2 115200
enum{MKS_WIFI_IO4,MKS_WIFI_IO_RST};
struct ESP_PROTOC_FRAME{uint8_t type;uint16_t dataLen;uint8_t*data;};
static uint8_t shared_mem[8192]; 
extern volatile uint8_t *buff; extern volatile uint8_t buffer_ready,dma_stopped; extern volatile uint8_t *dma_buff[2]; extern volatile uint8_t dma_buff_index;
static void WRITE(int p,int v){ if(p==MKS_WIFI_IO4) io4=v; else if(v==0){ espRst=true; } else if(espRst){ resets++; } }
#define READ(p) io4
static void delay(int ms){ bspend(ms*1000ull);} static void safe_delay(int ms){delay(ms);} static uint32_t millis(){return T/1000;}
struct{ int b=60,e=0,off=0; int degTargetBed(){return b;} int degTargetHotend(int){return e;} void setTargetBed(int v){b=v;} void setTargetHotend(int v,int){e=v;} void disable_all_heaters(){b=e=0;off++;} void qqs_tr_reset(){} void task(){} } thermalManager;
struct{ string last; void set_status(const char*s,bool){last=s; if(trace)printf("      [%7.2fs] LCD: %s\n",T/1e6,s);} void update(){} } ui;
struct{ bool open=false,ok=true; void release(){ok=false;} void mount(){bspend(600000); if(mountErr>0) mountErr--; else ok=true;} bool isMounted(){return ok;} bool isFileOpen(){return open;} } card;
} namespace qqs{ static bool cal_active=false; static int noRoom=0; static void upload_no_room(const bool early){ noRoom=early?1:2; } } namespace board {
struct CardReader{ static bool p; static bool isPrinting(){return p;} }; bool CardReader::p=false;
static bool paused=false,moving=false,qqs_wifi_idle_ctx=false; static bool printJobOngoing(){return CardReader::p;} static bool printingIsPaused(){return paused;} struct{bool has_blocks_queued(){return moving;}} planner;
static void BUZZ(int ms,int){ bspend(ms*1000ull);} 
struct{ void write(const char*s){ for(;*s;s++){ bspend(87); mRx.push_back(same(mBaud,bBaud)?*s:0x55);} } void flush(){} void begin(int b){bBaud=b;} } MYSERIAL2;
struct{uint32_t CNDTR;} dch; struct{uint32_t SR;} us1; auto DMA1_Channel5=&dch; auto USART1=&us1;
struct{ uint8_t up_count,hs_req,hs_bad,up_hs; char up_name[24]; uint32_t up_size,up_recv,up_written,up_pk,up_last_sector,up_end_ms; char up_reason; uint16_t up_cndtr,up_sr; uint8_t up_io4,up_first[8]; } qqs_wdiag;
static uint32_t dpos=0;
static void mks_wifi_empty_uart(){} static void wd_reset(){ bspend(30);} static void mks_wifi_hw_deinit_sd(){} static void mks_wifi_sys_rst(){} static void __disable_irq(){} static void __enable_irq(){}
static void mks_wifi_hw_prepare(unsigned long,unsigned){ bBaud=qqs_wdiag.up_hs?4000000:1945946; dmaOn=true; dpos=0; }
static void mks_wifi_hw_restore(){} static void mks_wifi_disable_dma(){ dmaOn=false; }
#include "board_real.inc"
volatile uint8_t *buff; volatile uint8_t buffer_ready,dma_stopped; volatile uint8_t *dma_buff[2]; volatile uint8_t dma_buff_index;
static void irq(){ if(buffer_ready>0){ io4=true; dma_stopped=1; } buff=dma_buff[dma_buff_index]; dma_buff_index=dma_buff_index?0:1; ++buffer_ready; }
static void feed(uint8_t c){ dma_buff[dma_buff_index][dpos++]=c; if(dpos==1024){dpos=0; irq();} }
static bool pollH=true; static int hsLevel=2;
static void run(){ static uint8_t pk[1100]; unsigned n=0; WRITE(MKS_WIFI_IO4,0);
  for(;;){ bspend(100); while(!bRx.empty()){ uint8_t c=bRx.front(); bRx.pop_front(); if(n==0&&c!=0xA5) continue; pk[n++]=c; if(n==2&&c>9){n=0;continue;} if(n>=4){ unsigned l=pk[2]|pk[3]<<8; if(l>1024){n=0;continue;} if(n==l+5){ n=0; if(pk[l+4]!=0xFC) continue; if(pk[1]==2){ ESP_PROTOC_FRAME f{2,(uint16_t)l,pk+4}; board_gate(&f); if(trace) printf("      [%7.2fs] board: upload ended '%c' pk%u\n",T/1e6,qqs_wdiag.up_reason?qqs_wdiag.up_reason:'-',qqs_wdiag.up_pk);} } } } } }
}
static void dma_byte(uint8_t c){ board::feed(c); }
static void bspend(uint64_t us){ if(cur!=1) return; static uint64_t tgt; tgt=T+us; uint64_t my=tgt; do swM(); while(T<my); }
// ---------- module mocks ----------
namespace mod {
#undef LOW
#undef HIGH
#undef DEBUG
#undef ERROR
#define LOW 0
#define HIGH 1
#define FPSTR(x) x
#define F(x) x
struct RstEx{};
static void adv(uint64_t us){ uint64_t e=T+us; while(T<e){ T+=(e-T>20?20:e-T); swB(); if(espRst){ throw RstEx(); } } }
static uint32_t millis(){ adv(2); return T/1000; } static void delay(int ms){ adv(ms?ms*1000ull:50);} static void yield(){ adv(20);} static void delayMicroseconds(int u){adv(u);}
struct String:string{ using string::string; String(const string&s):string(s){} bool operator!=(const void*)const{return true;} int lastIndexOf(char c)const{ auto p=rfind(c); return p==npos?-1:(int)p;} };
typedef char boolean_; typedef bool boolean;
struct{ size_t available(){ adv(3); return mRx.size(); } int read(){ if(mRx.empty())return -1; int c=mRx.front(); mRx.pop_front(); return c;} void flush(){} size_t write(const char*d,size_t n){ for(size_t i=0;i<n;i++){ static double fr=0; fr+=10e6/mBaud; if(fr>=1){ uint64_t k=fr; fr-=k; adv(k);} toBoard(d[i]); } return n; } void readBytes(char*,size_t){} void begin(uint32_t b){mBaud=80000000u/(80000000u/b);} void end(){} uint32_t baudRate(){return mBaud==2000000?1958400:mBaud;} } Serial;
enum{McuTfrReadyPin,EspReqTransferPin}; static int digitalRead(int){return io4||qqs_io4_hold;} static void digitalWrite(int,int){}
#define ESP8266_CLOCK 80000000u
struct{ uint32_t operator=(uint32_t v){ mBaud=ESP8266_CLOCK/v; return v;} } usd; 
#define USD(x) usd
#define UART_PROTCL_HEAD_OFFSET 0
#define UART_PROTCL_TYPE_OFFSET 1
#define UART_PROTCL_DATALEN_OFFSET 2
#define UART_PROTCL_DATA_OFFSET 4
#define UART_PROTCL_HEAD (char)0xa5
#define UART_PROTCL_TAIL (char)0xfc
#define UART_PROTCL_TYPE_FIRST (char)2
#define UART_PROTCL_TYPE_FRAGMENT (char)3
#define FILE_BLOCK_SIZE (1024-5-4)
#define FILE_FIFO_SIZE 4096
#define BUF_INC_POINTER(p) ((p + 1 == FILE_FIFO_SIZE) ? 0:(p + 1))
#define TCP_FRAG_LEN 1400
static char uart_send_package[1024],uart_send_package_important[1024]; static uint32_t uart_send_size=0,uart_send_length_important=0;
enum TRANS{TRANSFER_IDLE,TRANSFER_BEGIN,TRANSFER_GET_FILE,TRANSFER_READY,TRANSFER_FRAGMENT}; static TRANS transfer_state=TRANSFER_IDLE;
static int file_fragment=0; static bool transfer_file_flag=false,rcv_end_flag=false,upload_error=false,upload_success=false; static int transfer_frags=0; static size_t readBytes=0; static uint8_t blockBuf[FILE_BLOCK_SIZE];
static uint8_t uart_rcv_package[1024]; static int uart_rcv_index=0; static void net_print(const uint8_t*,int){} static void cut_msg_head(uint8_t*,int,int){}
static const char*STR_MIME_TEXT_PLAIN="t",*STR_MIME_APPLICATION_JSON="j",*STR_JSON_ERR_0="{\"err\":0}",*STR_JSON_ERR_500_IS_BUSY="busy",*STR_JSON_ERR_500_NO_DATA_RECEIVED="nodata",*STR_JSON_ERR_500_NO_FILENAME_PROVIDED="noname";
enum{PRINTER_IDLE}; struct{int print_state=PRINTER_IDLE;} gPrinterInf;
struct Client{ bool up=true; bool connected(){return up;} int available(){return 0;} }; static Client cl;
static string body; static size_t bpos=0,stopAt=~0ull; static bool sleepy=true; static double kbs=200; static uint64_t t0net=0; static string fname; static int code=0; static string reply; static uint64_t tReply=0; static double stallTail=0; 
struct{ uint32_t getPostLength(){return body.size();} String uri(){return "/upload";} bool hasArg(const char*){return true;} String arg(const char*){return fname;} Client&client(){return cl;}
 size_t readPostdata(Client&,uint8_t*b,size_t n){ size_t got=0; uint64_t s=T; while(got<n){ size_t lim=t0net?size_t((T-t0net)/1e6*kbs*1024):0; if(!t0net) t0net=T; if(stallTail&&lim>body.size()-(size_t)stallTail&&T-t0net<uint64_t(body.size()/kbs/1024*1e6)+5000000) lim=body.size()-(size_t)stallTail; if(lim>body.size())lim=body.size(); if(lim>stopAt)lim=stopAt; if(lim>bpos){ size_t k=lim-bpos; if(k>n-got)k=n-got; memcpy(b+got,&body[bpos],k); got+=k; bpos+=k; s=T; } else { if(T-s>200000) break; adv(100);} } return got; }
 void send(int c,const char*,const char*r){ code=c; reply=r; tReply=T; if(trace)printf("      [%7.2fs] web: %d %s\n",T/1e6,c,r);} } server;
static int get_printer_reply(); static void esp_data_parser(char*,int){}
static bool hp; 
#include "esp_real.inc"
static int get_printer_reply(){ while(!mRx.empty()){ qqsScan((char)mRx.front()); mRx.pop_front(); } adv(3); return 0; }
static void idle(double s){ uint64_t e=T+uint64_t(s*1e6); while(T<e){ do_transfer(); while(!mRx.empty()){ qqsScan((char)mRx.front()); mRx.pop_front(); } adv(200);} }
static std::function<void()> script; static bool dead=false;
static bool guarded(std::function<void()> f){ try{ f(); return true; }catch(RstEx&){ if(trace)printf("      [%7.2fs] ESP restarted by the board\n",T/1e6); uint64_t lim=T+20000000; while(espRst&&resets==0&&T<lim) {T+=100; swB();} if(resets==0){ if(!code){code=-2; reply="WI-FI DEAD until power-off";} dead=true; espRst=false; return false; } espRst=false; resets=0; for(uint64_t e=T+6000000;T<e;){T+=100; swB();} // boot + Wi-Fi
   mBaud=115200; transfer_state=TRANSFER_IDLE; transfer_file_flag=rcv_end_flag=upload_error=false; uart_send_size=0; qqsFast=false; qqsBoardNew=false; mRx.clear(); if(!code){code=-1; reply="connection lost";} return false; } }
static void up(const char*n,const string&d,size_t stop=~0ull,bool conn=true){ fname=n; body=d; bpos=0; t0net=0; stopAt=stop; code=0; reply=""; cl.up=conn; guarded([]{ handleUpload(); }); if(!dead) guarded([]{ idle(4); }); dead=false; cl.up=true; }
static void entry(){ script(); setcontext(&cMain); }
}
static string gen(size_t n){ string s; uint32_t x=n; while(s.size()<n){ x=x*1103515245+12345; char b[40]; sprintf(b,"G1 X%u.%u E%u\n",(x>>16)%200,(x>>8)%1000,x%97); s+=b; } s.resize(n); return s; }
static int fails=0; static void ck(const char*w,bool ok){ if(!ok){ fails++; printf("      BAD: %s\n",w); } }
static void show(const char*what,const string&want,const char*name){ auto it=sd.find(name); string f= it==sd.end()?"no file": it->second==want?"file OK":"FILE WRONG("+std::to_string(it->second.size())+"/"+std::to_string(want.size())+")"; string extra; for(auto&p:sd) if(p.first!=name) extra+=" +"+p.first;
  bool okweb=mod::code==200, okfile=it!=sd.end()&&it->second==want; printf("%-46s web=%d %-22s %s%s bed=%d%s\n",what,mod::code,mod::reply.c_str(),f.c_str(),extra.c_str(),board::thermalManager.b, okweb&&!okfile?"   <-- FALSE SUCCESS":""); ck("false success",!okweb||okfile); ck("heaters back",board::thermalManager.b==60); }
static void run(std::function<void()> f){ T=0; bRx.clear(); mRx.clear(); sd.clear(); sdFree=1L<<40; closeErr=renErr=syncErr=false; syncs=0; mountErr=0; fsinfo=I_RIGHT; scanUs=300; scans=0; qqs::noRoom=0; qqs::cal_active=false; board::card.ok=true; writeErrAt=-1; dropAt=corruptLenAt=sentBytes=0; io4=true; espRst=false; resets=0; dmaOn=false; bBaud=mBaud=115200; memset(&board::qqs_wdiag,0,sizeof(board::qqs_wdiag)); board::qqs_wdiag.hs_req=board::pollH?board::hsLevel:0; board::dma_stopped=0; board::thermalManager.b=60; board::CardReader::p=board::paused=board::moving=board::qqs_wifi_idle_ctx=board::card.open=false;
  mod::transfer_state=mod::TRANSFER_IDLE; mod::transfer_file_flag=mod::rcv_end_flag=false; mod::qqsFast=false; mod::qqsBoardNew=true; mod::uart_send_size=0; mod::stallTail=0; mod::kbs=200; mod::cl.up=true; mod::script=f;
  getcontext(&cB); cB.uc_stack.ss_sp=stB; cB.uc_stack.ss_size=sizeof stB; cB.uc_link=0; makecontext(&cB,(void(*)())board::run,0); getcontext(&cM); cM.uc_stack.ss_sp=stM; cM.uc_stack.ss_size=sizeof stM; cM.uc_link=0; makecontext(&cM,(void(*)())mod::entry,0); cur=2; swapcontext(&cMain,&cM); }
int main(int c,char**v){ trace=c>1&&v[1][0]=='t'; if(getenv("OLDMOD")) board::pollH=false; setvbuf(stdout,0,_IONBF,0);
  using namespace mod; const string A=gen(300000); if(getenv("H1")) board::hsLevel=1; const bool h2=board::pollH&&board::hsLevel==2;
  auto bad4=[&]{ return board::qqs_wdiag.hs_bad!=0; };
  if(h2){
  run([&]{ sd["a.gcode"]="old"; sdFree=200000; up("a.gcode",A); show("T17a not enough room",A,"a.gcode"); ck("507",code==507); ck("said on the screen",qqs::noRoom==1); ck("old file untouched",sd["a.gcode"]=="old"&&sd.size()==1); ck("quick",tReply<5000000); ck("still 4 Mbps",!bad4()); sdFree=1L<<40; up("a.gcode",A); show("T17a' room made, again",A,"a.gcode"); ck("200",code==200); });
  run([&]{ fsinfo=I_LOW; up("a.gcode",A); show("T17b card's own count wrongly says full",A,"a.gcode"); ck("200",code==200); ck("counted",scans>0); });
  run([&]{ fsinfo=I_NONE; up("a.gcode",A); show("T17c no count on the card, room",A,"a.gcode"); ck("200",code==200); });
  run([&]{ fsinfo=I_NONE; sdFree=200000; up("a.gcode",A); show("T17d no count on the card, no room",A,"a.gcode"); ck("507",code==507); });
  run([&]{ fsinfo=I_NONE; scanUs=4500; up("a.gcode",A); show("T17e counting takes 4.3 s",A,"a.gcode"); ck("200",code==200); });
  run([&]{ fsinfo=I_NONE; scanUs=9000; up("a.gcode",A); show("T17f counting too slow: given up, sent anyway",A,"a.gcode"); ck("200",code==200); });
  run([&]{ up("a.gcode",A); ck("no counting when the card says yes",scans==0); ck("one folder entry write",syncs==1); });
  { int n=0,b=0; for(long f=280000;f<400000;f+=4096) run([&,f]{ sdFree=f; up("a.gcode",A); n++; bool ok=sd.count("a.gcode")&&sd["a.gcode"]==A; if(ok!=(code==200)||(!ok&&code!=507)) b++; }); printf("%-46s %d of %d bad\n","T17g room around the file's size",b,n); ck("T17g",!b); }
  }
  run([&]{ fsinfo=I_HIGH; sdFree=100000; up("a.gcode",A); show("T18a full half way (card's count too high)",A,"a.gcode"); ck("not saved",code!=200); ck("reason N, on the screen",board::qqs_wdiag.up_reason=='N'&&qqs::noRoom==2); ck("still 4 Mbps",!bad4()); sdFree=1L<<40; up("b.gcode",A); show("T18b next one",A,"b.gcode"); ck("200",code==200); });
  run([&]{ fsinfo=I_HIGH; sdFree=300000-100; up("a.gcode",A); show("T18c full in the last block",A,"a.gcode"); ck("reason N",board::qqs_wdiag.up_reason=='N'); ck(board::pollH?"507":"no 200",board::pollH?code==507:code!=200); ck("still 4 Mbps",!bad4()); });
  run([&]{ up("a.gcode",A); show("T01 normal 300 KB",A,"a.gcode"); });
  { int bad=0,n=0,fs=0; for(size_t s: {0,1,500,1014,1015,1016,1500,2029,2030,2031,3045,4095,4096,5000,6144,7105,20300}) run([&,s]{ string d=gen(s); up("s.gcode",d); n++; bool ok=sd.count("s.gcode")&&sd["s.gcode"]==d; if(!ok||code!=200) {bad++; printf("   size %zu: web %d %s\n",s,code,ok?"file OK":"no file");} if(!ok&&code==200) fs++; }); printf("%-46s %d of %d bad, %d false success\n","T02 sizes 0 B .. 20 KB around packet edges",bad,n,fs); ck("T02",!bad); }
  { int bad=0,n=0,fs=0; for(int tail=100;tail<=2500;tail+=200) run([&,tail]{ string d=gen(60000+tail*3); stallTail=tail; up("t.gcode",d); n++; bool ok=sd.count("t.gcode")&&sd["t.gcode"]==d; if(!ok||code!=200) bad++; if(!ok&&code==200) fs++; }); printf("%-46s %d of %d bad, %d false success\n","T02b Wi-Fi pauses 5 s before the last bytes",bad,n,fs); ck("T02b",!bad); }
  run([&]{ up("a.gcode",A,150000); show("T03a phone asleep half way",A,"a.gcode"); up("a.gcode",A); show("T03b second upload right after",A,"a.gcode"); });
  run([&]{ up("a.gcode",A,150000,false); show("T03c page closed half way",A,"a.gcode"); up("a.gcode",A); show("T03d second upload right after",A,"a.gcode"); });
  run([&]{ sdFree=100000; up("a.gcode",A); show("T04a card full",A,"a.gcode"); });
  run([&]{ writeErrAt=100000; up("a.gcode",A); show("T04b write error",A,"a.gcode"); ck("a card error does not lower the speed",!bad4()); });
  run([&]{ closeErr=true; up("a.gcode",A); show("T04c error when closing the file",A,"a.gcode"); });
  run([&]{ sd["a.gcode"]="old"; renErr=true; up("a.gcode",A); show("T04d error when renaming",A,"a.gcode"); if(sd["UPLOAD.TMP"]!=A) printf("      the complete UPLOAD.TMP is gone!\n"); });
  run([&]{ syncErr=true; up("a.gcode",A); show("T04g error when writing the folder entry",A,"a.gcode"); });
  run([&]{ sdWriteUs=60000; up("a.gcode",A); show("T04h slow card: one folder entry write",A,"a.gcode"); ck("one folder entry write",syncs==1); ck("200",mod::code==200); sdWriteUs=3000; });
  run([&]{ mountErr=1; up("a.gcode",A); show("T04e card mounts at the second try",A,"a.gcode"); });
  run([&]{ mountErr=9; up("a.gcode",A); show("T04f card does not mount again",A,"a.gcode"); if(mod::code==200) printf("      said saved without a usable card!\n"); });
  run([&]{ string old="old"; sd["a.gcode"]=old; up("a.gcode",A,150000); show("T05a same name, cut off (old must stay)",old,"a.gcode"); });
  run([&]{ sd["a.gcode"]="old"; up("a.gcode",A); show("T05b same name, replaced",A,"a.gcode"); });
  for(int k=0;k<5;k++) run([&,k]{ (k==4?qqs::cal_active:k==0?board::CardReader::p:k==1?board::paused:k==2?board::moving:board::qqs_wifi_idle_ctx)=true; board::thermalManager.off=0; up("a.gcode",A); const char*w[]={"T06a board printing (module thinks idle)","T06b board paused","T06c board moving","T06d board in a heat wait","T06e paper calibration on the board"}; show(w[k],A,"a.gcode"); if(board::thermalManager.off) printf("      heaters were switched off, SD taken away!\n"); });
  run([&]{ board::card.open=true; io4=true; qqs_io4_hold=true; up("a.gcode",A); qqs_io4_hold=false; board::card.open=false; int c0=board::qqs_wdiag.up_count; guarded([]{ idle(15); }); printf("%-46s web=%d, late uploads started by the board: %d\n","T16 board not ready, then ready again",code,board::qqs_wdiag.up_count-c0); });
  run([&]{ string n(96-6,'x'); n+=".gcode"; up(n.c_str(),A); show("T07a name of 96 bytes",A,n.c_str()); });
  run([&]{ dropAt=100500; up("a.gcode",A); show("T13 one byte lost on the line",A,"a.gcode"); ck("a line error lowers the speed",!board::pollH||bad4()); up("a.gcode",A); show("T13b next upload",A,"a.gcode"); });
  run([&]{ corruptLenAt=1024*40+3; up("a.gcode",A); show("T14 damaged length field",A,"a.gcode"); });
  run([&]{ sdWriteUs=60000; up("a.gcode",A); show("T15 slow card (60 ms a write)",A,"a.gcode"); sdWriteUs=3000; });
  { int bad=0,n=0,fs=0; for(size_t st=3000;st<300000;st+=9973) run([&,st]{ up("a.gcode",A,st); up("a.gcode",A); n++; bool ok=sd["a.gcode"]==A; if(!ok||code!=200)bad++; if(!ok&&code==200)fs++; }); printf("%-46s %d of %d bad, %d false success\n","T03e cut off anywhere, then again at once",bad,n,fs); ck("T03e",!bad); }
  board::pollH=false; run([&]{ qqsBoardNew=false; up("a.gcode",A); show("T09 board does not know the module's speed",A,"a.gcode"); }); board::pollH=true;
  puts(fails?"FAIL":"all OK"); return fails!=0;
}
