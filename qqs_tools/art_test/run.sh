#!/usr/bin/env bash
# v3.4.7: every picture drawn by the real canvas.cpp from the packed data and, by the old code, from the plain data
# (git 41b8b3e = v3.4.6), strip by strip like the screen, at clipped positions too. Must be the same pixels.
set -euo pipefail
cd "$(dirname "$0")"; T=../../Marlin/src/lcd/tft; R=${1:-41b8b3e}; O=$(mktemp -d)
python3 - "$T" "$R" "$O" <<'P'
import sys,re,subprocess
T,R,O=sys.argv[1:]
def func(s,sig):
    i=s.index(sig); j=s.index('{',i); d=0
    for k in range(j,len(s)):
        d+=(s[k]=='{')-(s[k]=='}')
        if d==0: return s[i:k+1]
old=lambda f: subprocess.check_output(['git','show',R+':Marlin/src/lcd/tft/'+f]).decode()
new=lambda f: open(T+'/'+f,encoding='utf-8').read()
names=None
for tag,rd in (('old',old),('new',new)):
    c=rd('canvas.cpp'); o=[]
    o.append(func(c,'void CANVAS::AddImage(int16_t x, int16_t y, uint8_t image_width')); o.append(func(c,'void CANVAS::AddQBitmap'))
    d=''
    for f in ('qqs/qqs_anim_data.cpp','qqs/qqs_anim2_data.cpp','qqs/qqs_assets.cpp'):
        s=rd(f); d+='\n'.join(m[0] for m in re.finditer(r'(?:static |extern )?const (?:uint8_t \w+\[[^\]]*\](?: PROGMEM)? = \{[^}]*\};|qqs_bitmap_t \w+ = \{[^}]*\};)',s))+'\n'
    n=re.findall(r'const qqs_bitmap_t (\w+) =',d); names=names or n; assert set(n)>=set(names); n=names   # pictures added since are left out
    open(f'{O}/{tag}.inc','w').write(d.replace('extern ','')+'\n'.join(o)+'\nstatic const qqs_bitmap_t * const all[] = { '+', '.join('&'+x for x in n)+' };\n')
open(f'{O}/names.inc','w').write('static const char * const names[] = { '+', '.join('"%s"'%x for x in names)+' };\n')
P
cat > "$O/t.cpp" <<'C'
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <algorithm>
#define _BV(n) (1<<(n))
#define _MAX(a,b) std::max<int>(a,b)
#define _MIN(a,b) std::min<int>(a,b)
#define PROGMEM
enum colorMode_t { GREYSCALE1, GREYSCALE2, GREYSCALE4 };
typedef struct { uint8_t w, h, bpp; const uint8_t *data; } qqs_bitmap_t;
struct CV { static uint16_t *buffer,width,height,startLine,endLine; };
uint16_t *CV::buffer,CV::width,CV::height,CV::startLine,CV::endLine;
#define CLS struct CANVAS : CV { static void AddImage(int16_t,int16_t,uint8_t,uint8_t,colorMode_t,uint8_t*,uint16_t*); static void AddQBitmap(int16_t,int16_t,const void*,uint16_t*); };
namespace o { CLS
#include "old.inc"
}
namespace n { CLS
#include "new.inc"
}
#include "names.inc"
int main(){ long cmp=0,bad=0; int packed=0; const int N=sizeof(names)/sizeof(*names); static uint16_t A[340*14],B[340*14]; uint16_t col[15]; for(int i=0;i<15;i++) col[i]=0x1001*(i+1);
 for(int k=0;k<N;k++){ const qqs_bitmap_t&p=*o::all[k],&q=*n::all[k]; if(p.w!=q.w||p.h!=q.h||p.bpp!=(q.bpp&15)){ printf("header %s\n",names[k]); bad++; } packed+=q.bpp>>7;
  const int W[][2]={{320,240},{p.w,p.h},{p.w>12?p.w-9:p.w,p.h},{37,23}}; const int XY[][2]={{0,0},{3,5},{-7,-4},{-1,11},{(int)-p.w+3,2},{200,130}};
  for(auto&w:W) for(auto&xy:XY) for(int lines:{12,7}){ CV::width=w[0]; CV::height=w[1]; for(int st=0;st<w[1];st+=lines){ CV::startLine=st; CV::endLine=std::min(st+lines,w[1]); for(int i=0;i<340*14;i++) A[i]=B[i]=0xAAAA; CV::buffer=A+340; o::CANVAS::AddQBitmap(xy[0],xy[1],&p,col); CV::buffer=B+340; n::CANVAS::AddQBitmap(xy[0],xy[1],&q,col); cmp++; if(memcmp(A,B,sizeof A)){ if(bad++<5) printf("%s at %d,%d canvas %d line %d differs\n",names[k],xy[0],xy[1],w[0],st); } } } }
 printf("%d pictures (%d packed), %ld strips compared, %ld different\n",N,packed,cmp,bad); return bad!=0; }
C
g++ -O1 -w -fsanitize=address,undefined -fno-sanitize=alignment -I"$O" -o "$O/t" "$O/t.cpp" && "$O/t"
