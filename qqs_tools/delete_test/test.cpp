#include "diskio.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <strings.h>
#include <fcntl.h>
#include <unistd.h>
#include <string>
#include <vector>
#include <set>
#include <functional>
using std::string;
static int fd; static const long long SZ=4LL<<30;
DSTATUS disk_initialize(BYTE){return 0;} DSTATUS disk_status(BYTE){return 0;}
DRESULT disk_read(BYTE,BYTE*b,LBA_t s,UINT n){return pread(fd,b,n*512,(off_t)s*512)==(ssize_t)n*512?RES_OK:RES_ERROR;}
DRESULT disk_write(BYTE,const BYTE*b,LBA_t s,UINT n){return pwrite(fd,b,n*512,(off_t)s*512)==(ssize_t)n*512?RES_OK:RES_ERROR;}
DRESULT disk_ioctl(BYTE,BYTE c,void*p){ if(c==1)*(LBA_t*)p=SZ/512; if(c==2)*(WORD*)p=512; if(c==3)*(DWORD*)p=1; return RES_OK;}
DWORD get_fattime(){return (46u<<25)|(12u<<21)|(23u<<16);}
static FATFS fs;
#define PACKED __attribute__((packed))
struct dir_t { uint8_t name[11]; uint8_t attributes; uint8_t reservedNT; uint8_t ct10; uint16_t ct, cd, ad, fch, lastWriteTime, lastWriteDate, fcl; uint32_t fileSize; } PACKED;
struct vfat_t { uint8_t sequenceNumber; uint16_t name1[5]; uint8_t attributes, reservedNT, checksum; uint16_t name2[6]; uint16_t firstClusterLow; uint16_t name3[2]; } PACKED;
const uint8_t DIR_NAME_FREE=0, DIR_NAME_DELETED=0xE5, DIR_ATT_HIDDEN=2, DIR_ATT_VOLUME_ID=8;
static inline uint8_t DIR_IS_LONG_NAME(const dir_t*d){return (d->attributes&0x3F)==0x0F;} static inline uint8_t DIR_IS_SUBDIR(const dir_t*d){return (d->attributes&0x18)==0x10;}
#define WITHIN(v,a,b) ((v)>=(a)&&(v)<=(b))
#define _MIN(a,b) ((a)<(b)?(a):(b))
#define QQS_LFN_SEQ 8
#define TERN_(a,b)
#define PSTR(x) x
#define NAME_MAX 300
#define O_READ 1
#define wd_reset()
#define strcmp_P strcmp
struct MediaFile { std::vector<uint8_t> b; std::vector<off_t> at; size_t pos=0; uint32_t curPosition(){return pos;} void rewind(){pos=0;} bool isDir(){return true;} bool open(MediaFile*d,uint16_t i,int); int16_t read(void*o,uint16_t n){ if(pos+n>b.size())return 0; memcpy(o,&b[pos],n); pos+=n; return n; } };
static void rdDir(MediaFile&d,DWORD c){ d.b.clear(); d.at.clear(); d.pos=0; while(c>=2&&c<fs.n_fatent){ off_t o=((off_t)fs.database+(off_t)(c-2)*fs.csize)*512; size_t k=d.b.size(),n=fs.csize*512; d.b.resize(k+n); pread(fd,&d.b[k],n,o); for(size_t i=0;i<n;i+=32) d.at.push_back(o+i); uint32_t x; pread(fd,&x,4,(off_t)fs.fatbase*512+c*4); c=x&0x0FFFFFFF; } }
bool MediaFile::open(MediaFile*d,uint16_t i,int){ const dir_t*p=(const dir_t*)&d->b[i*32]; if(!DIR_IS_SUBDIR(p)) return false; rdDir(*this,(DWORD)p->fch<<16|p->fcl); return true; }
static string sfn(const dir_t&p){ string r; for(int i=0;i<11;i++){ if(p.name[i]==' ')continue; if(i==8)r+='.'; r+=(char)p.name[i]; } return r; }
static void createFilename(char*b,const dir_t&p){ strcpy(b,sfn(p).c_str()); }
struct CardReader { static bool qqs_next(MediaFile&d,dir_t&p,char*name,const uint16_t cap); static void qqs_83(char*b,const dir_t&p){createFilename(b,p);}
  static bool qqs_open_dir(MediaFile&d,const char*path){ rdDir(d,fs.dirbase); while(*path){ while(*path=='/')path++; if(!*path)break; string s; while(*path&&*path!='/')s+=*path++; dir_t p; bool f=false; while(d.read(&p,32)==32&&p.name[0]) if(p.name[0]!=0xE5&&!DIR_IS_LONG_NAME(&p)&&DIR_IS_SUBDIR(&p)&&!strcasecmp(sfn(p).c_str(),s.c_str())){f=true;break;} if(!f)return false; rdDir(d,(DWORD)p.fch<<16|p.fcl);} d.pos=0; return true; } };
static int mounts=0; static FILINFO fno; struct{ bool ok=true; bool isMounted(){return ok;} void mount(){ok=true;mounts++;} } card;
static uint8_t mks_wifi_sd_init(){ card.ok=false; memset(&fs,0,sizeof fs); return f_mount(&fs,"0",1); } static void mks_wifi_sd_deinit(){ f_mount(0,"",1); card.mount(); memset(&fs,0,sizeof fs); f_mount(&fs,"0:",1); }
#include "next.inc"
#include "del.inc"
static void mk(const string&n,long sz=100000,const char*fill="x"){ FIL f; UINT w; static BYTE b[300000]; memset(b,*fill,sizeof b); FRESULT r=f_open(&f,("0:"+n).c_str(),FA_CREATE_ALWAYS|FA_WRITE); if(r||f_write(&f,b,sz,&w)||f_close(&f)){ printf("cannot make %s (%d)\n",n.c_str(),r); exit(1);} }
static long used(){ std::vector<uint32_t> F(fs.n_fatent); pread(fd,F.data(),fs.n_fatent*4,(off_t)fs.fatbase*512); long n=0; for(auto x:F) if(x&0x0FFFFFFF)n++; return n; }
static uint8_t sum(const uint8_t*n){ uint8_t s=0; for(int i=0;i<11;i++) s=((s&1)<<7)+(s>>1)+n[i]; return s; }
static void ls(const char*d,std::vector<std::pair<string,string>>&v,int*orphans=0){ MediaFile m; if(!CardReader::qqs_open_dir(m,d)){printf("no dir %s\n",d);exit(1);} dir_t p; char n[400]; MediaFile r=m; while(CardReader::qqs_next(m,p,n,sizeof n)) v.push_back({sfn(p),n}); if(orphans){ *orphans=0; int run=0; uint8_t ck=0; while(r.read(&p,32)==32&&p.name[0]){ if(p.name[0]==0xE5){ *orphans+=run; run=0; } else if(DIR_IS_LONG_NAME(&p)){ run++; ck=((vfat_t*)&p)->checksum; } else { if(run&&ck!=sum(p.name)) *orphans+=run; run=0; } } } }
// the 8.3 name of long name l becomes raw bytes s11 (as Windows with code page 950 writes it)
static void big5(const char*dir,const char*l,const char*s11){ MediaFile m; CardReader::qqs_open_dir(m,dir); dir_t p; char n[400]; while(CardReader::qqs_next(m,p,n,sizeof n)) if(!strcmp(n,l)){ size_t i=m.pos/32-1; uint8_t old=sum(p.name),nw=sum((const uint8_t*)s11); pwrite(fd,s11,11,m.at[i]); for(int j=i-1;j>=0;j--){ vfat_t v; pread(fd,&v,32,m.at[j]); if(v.attributes!=0x0F||v.checksum!=old)break; v.checksum=nw; pwrite(fd,&v,32,m.at[j]); } memset(&fs,0,sizeof fs); f_mount(&fs,"0:",1); return; } printf("big5: %s not found\n",l); exit(1); }
static int bad=0;
static uint32_t fid(const string&n,uint32_t sz){ uint32_t h=0x811C9DC5u; for(unsigned char c:n) h=(h^c)*0x01000193u; for(int i=0;i<4;i++) h=(h^((sz>>(8*i))&255))*0x01000193u; return h; }
// everything on the card: folder entries + contents + every cluster owned; both FATs the same, FSInfo right
static std::set<string> snap(){ std::set<string> s; std::vector<uint32_t> F(fs.n_fatent),G(fs.n_fatent); pread(fd,F.data(),fs.n_fatent*4,(off_t)fs.fatbase*512); pread(fd,G.data(),fs.n_fatent*4,(off_t)(fs.fatbase+fs.fsize)*512); if(fs.n_fats==2&&F!=G){bad++;puts("BAD  the two FATs differ");}
  long own=0,use=0,fr=0; for(DWORD i=2;i<fs.n_fatent;i++) (F[i]&0x0FFFFFFF?use:fr)++; auto chain=[&](DWORD c){ long n=0; while(c>=2&&c<fs.n_fatent){ n++; c=F[c]&0x0FFFFFFF; } return n; };
  std::function<void(DWORD,string)> walk=[&](DWORD c,string path){ own+=chain(c); MediaFile m; rdDir(m,c); dir_t p; while(m.read(&p,32)==32&&p.name[0]){ if(p.name[0]==0xE5||DIR_IS_LONG_NAME(&p)||p.name[0]=='.')continue; DWORD q=(DWORD)p.fch<<16|p.fcl; string n=path+"/"+string((char*)p.name,11); if(DIR_IS_SUBDIR(&p)){ s.insert(n); walk(q,n); } else { own+=chain(q); uint32_t h=1; std::vector<uint8_t> d(fs.csize*512); uint32_t left=p.fileSize; for(DWORD x=q;x>=2&&x<fs.n_fatent&&left;x=F[x]&0x0FFFFFFF){ pread(fd,d.data(),d.size(),((off_t)fs.database+(off_t)(x-2)*fs.csize)*512); uint32_t k=left<d.size()?left:d.size(); for(uint32_t i=0;i<k;i++) h=h*31+d[i]; left-=k; } char t[60]; sprintf(t," %u %08x",p.fileSize,h); s.insert(n+t); } } };
  walk(fs.dirbase,""); if(own!=use){bad++;printf("BAD  %ld clusters nobody owns\n",use-own);} uint32_t fi; pread(fd,&fi,4,(off_t)(fs.volbase+1)*512+488); if(fi!=0xFFFFFFFF&&fi!=(uint32_t)fr){bad++;printf("BAD  FSInfo %u, really %ld\n",fi,fr);} return s; }
static void del(const char*dir,const string&dos,int want,const uint32_t*id=nullptr){ auto s0=snap(); std::vector<std::pair<string,string>> a,b; string gone; int orph=0; long u0=used(),m0=mounts; ls(dir,a); int r=qqs_file_delete((string(dir)+"/"+dos).c_str(),id); auto s1=snap(); { size_t gone1=0,added=0; for(auto&x:s0) gone1+=!s1.count(x); for(auto&x:s1) added+=!s0.count(x); if(added||gone1!=(want?0:1)){ bad++; printf("BAD  on the whole card: %zu gone, %zu changed\n",gone1,added); } } ls(dir,b,&orph); for(auto&x:a){ bool f=false; for(auto&y:b) f|=x==y; if(!f) gone+=x.second+" "; } string exp; if(!want) for(auto&x:a) if(!strcasecmp(x.first.c_str(),dos.c_str())) exp=x.second+" ";
  bool ok=r==want&&gone==exp&&a.size()-b.size()==(want?0:1)&&!orph; if(!ok)bad++; string sh; for(unsigned char c:dos){ char t[5]; sprintf(t,c<127?"%c":"\\x%02X",c); sh+=t; } printf("%-4s %s/%-22s -> %d, gone: %s%s\n",ok?"ok":"BAD",dir,sh.c_str(),r,gone.empty()?"nothing":gone.substr(0,60).c_str(),orph?"  left-over long name entries!":""); }
int main(){ fd=open("c.img",O_RDWR|O_CREAT|O_TRUNC,0644); if(ftruncate(fd,SZ))return 1; static BYTE w[65536]; MKFS_PARM m={FM_FAT32,2,0,0,32768}; if(f_mkfs("0:",&m,w,sizeof w))return 1; memset(&fs,0,sizeof fs); f_mount(&fs,"0:",1);
  f_mkdir("0:/PARTS"); f_mkdir("0:/PARTS/模型"); 
  string L; for(int i=0;i<50;i++) L+="長";  string LL; for(int i=0;i<60;i++) LL+="很長";
  for(string n:{"/TEST.GCO","/PARTS/TEST.GCO","/lampshade_QQSPro_157mm.gcode","/lampshade_QQSPro_158mm.gcode","/燈罩.gcode","/花瓶.gcode","/貓咪大集合.gcode","/a b+c.gcode","/lock.gcode","/readme.txt","/FW.BIN","/PARTS/模型/貓.gcode"}) mk(n);
  mk("/"+L+".gcode"); mk("/"+LL+".gcode");
  for(int i=0;i<400;i++){ char n[60]; sprintf(n,"/PARTS/many_files_with_long_names_%03d.gcode",i); mk(n); }   // more than one cluster of folder entries
  { MediaFile m2; CardReader::qqs_open_dir(m2,""); dir_t p; char n[400]; while(CardReader::qqs_next(m2,p,n,sizeof n)) if(!strcmp(n,"lock.gcode")){ uint8_t a=p.attributes|1; pwrite(fd,&a,1,m2.at[m2.pos/32-1]+11); } memset(&fs,0,sizeof fs); f_mount(&fs,"0:",1); }   // read-only
  big5("","燈罩.gcode","\xBF\x4F\xB8\x6E~1  GCO"); big5("","花瓶.gcode","\xAA\xE1\xB2\x7E~1  GCO"); big5("",(LL.substr(0,0)+L+".gcode").c_str(),"\xAA\xF8\xAA\xF8~1  GCO");
  std::vector<std::pair<string,string>> v; ls("",v); auto dos=[&](const string&l){ for(auto&x:v) if(x.second==l) return x.first; printf("? %s\n",l.c_str()); exit(1); };
  string cut; for(auto&x:v) if(x.second.size()>3&&x.second.substr(x.second.size()-3)=="…") cut=x.first; 
  del("","TEST.GCO",0); { std::vector<std::pair<string,string>> q; ls("/PARTS",q); bool f=false; for(auto&x:q) f|=x.first=="TEST.GCO"; if(!f){bad++;puts("BAD  the one in PARTS went too");} }
  del("",dos("lampshade_QQSPro_157mm.gcode"),0); del("",dos("燈罩.gcode"),0); del("",dos("貓咪大集合.gcode"),0); del("",dos("a b+c.gcode"),0); del("",dos(L+".gcode"),0);
  del("",cut,0); del("",dos("lock.gcode"),6); del("","NOPE.GCO",3); del("","README.TXT",3); del("","FW.BIN",3); del("","PARTS",3);
  { std::vector<std::pair<string,string>> q; ls("/PARTS",q); string a,b,d; for(auto&x:q){ if(x.second=="many_files_with_long_names_007.gcode")a=x.first; if(x.second=="many_files_with_long_names_255.gcode")b=x.first; if(x.second=="模型")d=x.first; } del("/PARTS",a,0); del("/PARTS",b,0); q.clear(); string pd="/PARTS/"+d; ls(pd.c_str(),q); del(pd.c_str(),q[0].first,0); }
  for(int c=0;c<3;c++){ const char*p[]={"TEST.GCO","/","/NOTANAMEATALL.GCODE"}; int r=qqs_file_delete(p[c],nullptr); if(r!=5){bad++;printf("BAD  %s -> %d\n",p[c],r);} }
  // GPT R5 F21: a folder whose 8.3 name is Big5 bytes that read as UTF-8 are another folder's name
  { f_mkdir("0:/癒"); f_mkdir("0:/¡"); mk("/癒/TEST.GCO",100000,"a"); mk("/¡/TEST.GCO",100000,"b"); f_mkdir("0:/癒/深"); mk("/癒/深/燈罩.gcode"); big5("","癒","\xC2\xA1         "); big5("\xC2\xA1","深","\xB2\x60         ");
    del("/\xC2\xA1","TEST.GCO",0); FILINFO f; if(f_stat("0:/¡/TEST.GCO",&f)||!f_stat("0:/癒/TEST.GCO",&f)){bad++;puts("BAD  wrong folder");}
    big5("/\xC2\xA1/\xB2\x60","燈罩.gcode","\xBF\x4F\xB8\x6E~1  GCO"); del("/\xC2\xA1/\xB2\x60","\xBF\x4F\xB8\x6E~1.GCO",0); }
  // names that differ only in a Big5 second byte that looks like upper / lower case
  { mk("/甲乙一.gcode",50000,"p"); mk("/甲乙二.gcode",50000,"q"); big5("","甲乙一.gcode","\xB8\x4E~1    GCO"); big5("","甲乙二.gcode","\xB8\x6E~1    GCO"); del("","\xB8\x6E~1.GCO",0); del("","\xB8\x4E~1.GCO",0); }
  // Big5 8.3 name without a long name, or with one too long to be read whole: not touched
  { mk("/ABCD.GCO"); MediaFile m2; CardReader::qqs_open_dir(m2,""); dir_t p; char n[400]; while(CardReader::qqs_next(m2,p,n,sizeof n)) if(!strcmp(n,"ABCD.GCO")) pwrite(fd,"\xBF\x4F\xB8\x6E    GCO",11,m2.at[m2.pos/32-1]); memset(&fs,0,sizeof fs); f_mount(&fs,"0:",1); del("","\xBF\x4F\xB8\x6E.GCO",8);
    mk("/"+LL+"2.gcode"); std::vector<std::pair<string,string>> q; ls("",q); for(auto&x:q) if(x.second.size()>3&&x.second.substr(x.second.size()-3)=="…"){ MediaFile m3; CardReader::qqs_open_dir(m3,""); while(CardReader::qqs_next(m3,p,n,sizeof n)) if(x.second==n){ size_t i=m3.pos/32-1; uint8_t old=sum(p.name),nw=sum((const uint8_t*)"\xAB\xDC\xAA\xF8~1  GCO"); pwrite(fd,"\xAB\xDC\xAA\xF8~1  GCO",11,m3.at[i]); for(int j=i-1;j>=0;j--){ vfat_t v; pread(fd,&v,32,m3.at[j]); if(v.attributes!=0x0F||v.checksum!=old)break; v.checksum=nw; pwrite(fd,&v,32,m3.at[j]); } } } memset(&fs,0,sizeof fs); f_mount(&fs,"0:",1); del("","\xAB\xDC\xAA\xF8~1.GCO",8); }
  // GPT R5 F23: the 8.3 name belongs to another file by now
  { mk("/lamp_long_name_one.gcode",70000); std::vector<std::pair<string,string>> q; ls("",q); string d; for(auto&x:q) if(x.second=="lamp_long_name_one.gcode") d=x.first; uint32_t one=fid("lamp_long_name_one.gcode",70000); f_unlink("0:/lamp_long_name_one.gcode"); mk("/lamp_long_name_two.gcode",80000); q.clear(); ls("",q); string d2; for(auto&x:q) if(x.second=="lamp_long_name_two.gcode") d2=x.first; if(d!=d2){bad++;printf("BAD  test: %s / %s\n",d.c_str(),d2.c_str());}
    del("",d,7,&one); uint32_t two=fid("lamp_long_name_two.gcode",80000); del("",d,0,&two); }
  { mk("/empty.gcode",0); mk("/big1.gcode",300000); mk("/c1.gcode",32768); mk("/c2.gcode",32769); std::vector<std::pair<string,string>> q; ls("",q); for(auto&x:q) if(x.second=="empty.gcode"||x.second=="big1.gcode"||x.second=="c1.gcode"||x.second=="c2.gcode"){ uint32_t sz=x.second[0]=='e'?0:x.second[0]=='b'?300000:x.second[1]=='1'?32768:32769, i=fid(x.second,sz); del("",x.first,0,&i); } }
  std::vector<std::pair<string,string>> e; ls("",e); printf("left in the root:"); for(auto&x:e) printf(" %s",x.second.c_str()); puts(""); if(e.size()!=8) bad++;   // PARTS, 158mm, 花瓶, lock, 癒, ¡, the two unusable names
  puts(bad?"FAIL":"all OK"); return bad!=0; }
