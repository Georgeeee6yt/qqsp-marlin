#include "diskio.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <vector>
static int fd; static const long long SZ=4LL<<30; static long left=-1;   // card writes until the power goes (-1 = stays on)
DSTATUS disk_initialize(BYTE){return 0;} DSTATUS disk_status(BYTE){return 0;}
DRESULT disk_read(BYTE,BYTE*b,LBA_t s,UINT n){return pread(fd,b,n*512,(off_t)s*512)==(ssize_t)n*512?RES_OK:RES_ERROR;}
DRESULT disk_write(BYTE,const BYTE*b,LBA_t s,UINT n){
  for(UINT i=0;i<n;i++){ if(!left) return RES_OK; if(left>0) left--; if(pwrite(fd,b+i*512,512,(off_t)(s+i)*512)!=512) return RES_ERROR; } return RES_OK; }
DRESULT disk_ioctl(BYTE,BYTE c,void*p){ if(c==1)*(LBA_t*)p=SZ/512; if(c==2)*(WORD*)p=512; if(c==3)*(DWORD*)p=1; return RES_OK;}
DWORD get_fattime(){return (46u<<25)|(12u<<21)|(23u<<16);}
static FATFS fs; static int bad=0;
static void die(const char*w,FRESULT r){ if(r){printf("%s failed %d\n",w,r);exit(1);} }
static void boot(){ left=-1; memset(&fs,0,sizeof fs); die("mount",f_mount(&fs,"0:",1)); }
static std::vector<uint32_t> F;
static void rd(){ F.resize(fs.n_fatent); if(pread(fd,F.data(),fs.n_fatent*4,(off_t)fs.fatbase*512)<0)exit(1); }
static long used(){ rd(); long n=0; for(DWORD i=2;i<fs.n_fatent;i++) if(F[i]&0x0FFFFFFF)n++; return n; }
static long chain(const char*n){ FIL f; if(f_open(&f,n,FA_READ))return -1; DWORD c=f.obj.sclust; f_close(&f); long k=0; while(c>=2&&c<fs.n_fatent&&k<200000){ k++; c=F[c]&0x0FFFFFFF; } return k; }
static BYTE buf[6144];
// block sizes as in mks_wifi_start_file_upload(); cut: card writes until the power goes
static void upload(long total,long cut,bool sync){
  FIL f; UINT bw; left=cut; if(f_open(&f,"0:/UPLOAD.TMP",FA_CREATE_ALWAYS|FA_WRITE)){ if(cut<0) {bad++;} return; } long n=0,k=0;
  while(n<total&&left){ UINT c=(k++&1)?5120:5632; if(n+c>total)c=total-n; for(UINT i=0;i<c;i+=4)*(uint32_t*)(buf+i)=n+i; if(f_write(&f,buf,c,&bw)||bw!=c){ if(cut<0)bad++; return; } if(!n&&sync&&f_sync(&f))return; n+=c; }
  if(cut<0){ if(f_close(&f))bad++; f_unlink("0:/big.gcode"); if(f_rename("0:/UPLOAD.TMP","0:/big.gcode"))bad++; }
}
static bool good(long total){ FIL f; UINT br; if(f_open(&f,"0:/big.gcode",FA_READ))return false; bool ok=(long)f_size(&f)==total; for(long n=0;ok&&n<total;n+=br){ if(f_read(&f,buf,6144,&br)||!br)return false; for(UINT i=0;i<br;i++) if(buf[i]!=BYTE(uint32_t((n+i)&~3L)>>(8*((n+i)&3)))) ok=false; } f_close(&f); return ok; }
// FAT copies the same, FSInfo = what is really free
static int notes=0;
static void copies(){ std::vector<uint32_t> G(fs.n_fatent); rd(); pread(fd,G.data(),fs.n_fatent*4,(off_t)(fs.fatbase+fs.fsize)*512); if(fs.n_fats==2&&F!=G) bad++; }
int main(){
  fd=open("card.img",O_RDWR|O_CREAT|O_TRUNC,0644); if(ftruncate(fd,SZ))return 1; int rc=0;
  struct { int fats; long clus,T; int N; } cfg[]={{1,32768,12*1048576L+777,150},{2,32768,12*1048576L+777,60},{2,4096,128*1024L+777,200},{2,4096,3*1048576L+1,100}};
  for(auto&c:cfg) for(int sync=0;sync<2;sync++){
    static BYTE w[65536]; MKFS_PARM m={FM_FAT32,(BYTE)c.fats,0,0,(DWORD)c.clus}; left=-1; die("mkfs",f_mkfs("0:",&m,w,sizeof w)); boot(); const long base=used(); srand(7);   // the same cuts for both
    int nb=0,cuts=0; long prev=0,most=0; bad=0;
    for(int i=0;i<c.N;i++){ boot(); long cut = i<60 ? i+1 : 1+rand()%(c.T/512*c.fats); upload(c.T,cut,sync); boot(); upload(c.T,-1,sync); boot(); if(!good(c.T))nb++; copies(); rd(); long lost=used()-base-chain("0:/big.gcode"); if(lost>prev)cuts++; if(lost-prev>most)most=lost-prev; prev=lost; }
    printf("%d FAT, %2ld KB clusters, %5ld KB file, %s %3d cuts: %d bad files, %d errors, nobody owns %7ld KB (after %d of the cuts, at most %ld clusters each)\n",c.fats,c.clus/1024,c.T/1024,sync?"v3.4.7:":"v3.4.6:",c.N,nb,bad,prev*c.clus/1024,cuts,most);
    // Not zero: power gone after the first block's clusters are marked and before the folder entry is written
    if(nb||bad||(sync&&most*c.clus>8192&&most>1)) rc=1;
  }
  puts(rc?"FAIL":"OK"); return rc;
}
