import json,re,os,sys
from PIL import ImageFont
SRC=os.path.expanduser('~/qqsp/fw/Marlin/src/lcd/tft/qqs')
FNT={k:ImageFont.truetype('/usr/share/fonts/opentype/noto/NotoSansCJK-Medium.ttc',s,index=3) for k,s in [('S',12),('M',16),('L',22),('XL',40)]}
spec=re.compile(r'%[-0-9.]*l?[dusxXc%]')
def W(s,f): s=spec.sub('00',s); return sum(int(round(FNT[f].getlength(c))) for c in s)
VARS={'TFT_WIDTH':320,'W':280,'X0':120,'X':20}
def ev(e):
    try: return int(eval(e,{},VARS))
    except Exception: return None
def args(s,i):
    # split call args starting at s[i]=='('
    depth=0;cur='';out=[]
    for ch in s[i:]:
        if ch=='(':
            depth+=1
            if depth==1: continue
        if ch==')':
            depth-=1
            if depth==0: out.append(cur.strip()); return out
        if ch==',' and depth==1: out.append(cur.strip()); cur=''; continue
        cur+=ch
    return out
def site(lines,ln,s):
    L=lines[ln-1]; q='"'+s+'"'
    pos=L.find(q)
    fm=re.findall(r'\bF_(S|M|L|XL)\b',L)
    # tile arrays
    if re.match(r'\s*\{ &qqs_i\d+_\w+,\s*"',L) or re.match(r'\s*\{ nullptr',L):
        parts=re.findall(r'"([^"]*)"',L)
        return ('M',69) if parts and parts[0]==s else ('S',69)
    for fn in ['header','set_status','text_c','text_r','text','ask_box','row']:
        for m in re.finditer(r'\b'+fn+r'\s*\(',L):
            a=args(L,m.end()-1)
            if not any(q in x for x in a): continue
            k=[i for i,x in enumerate(a) if q in x][0]
            if fn=='header': return ('M',180)
            if fn=='set_status': return ('S',200)
            if fn=='ask_box': return ('M' if k==0 else 'S',276)
            if fn=='text' and len(a)>=4:
                x=ev(a[0]); f=re.sub(r'.*F_','',a[2]).strip('&*')
                if x is not None and f in FNT: return (f,316-x)
            if fn=='text_c' and len(a)>=5:
                w=ev(a[2]); f=re.sub(r'.*F_','',a[3]).strip('&*')
                if w is not None and f in FNT: return (f,w-4)
            if fn=='row':
                if 'qqs_ui_wifi' in cur_file: return ('S',64) if k==0 else ('S',246)
                if 'qqs_ui_tools' in cur_file: return ('M',234) if k==1 else ('S',234)
                return ('S',106) if k==0 else ('S',196)
    m=re.search(r'\.(label|sub)\s*=',L[:pos]) if pos>=0 else None
    if m:
        for j in range(ln-1,min(ln+5,len(lines))):
            bm=re.search(r'\bbutton\s*\(',lines[j])
            if bm:
                a=args(lines[j],bm.end()-1); w=ev(a[2]) if len(a)>2 else None
                if w:
                    f='S' if (m.group(1)=='sub' or 'font = &F_S' in L) else 'M'
                    return (f,w-6)
                break
    return (fm[-1] if fm else None, None)
d=json.load(open(sys.argv[1],encoding='utf-8'))
cache={}
lit=re.compile(r'"((?:[^"\\]|\\.)*)"')
for r in d: r['sites']=[]
idx={r['zh']:r for r in d}
for f in ['qqs_ui.cpp','qqs_ui_tools.cpp','qqs_ui_probe.cpp','qqs_ui_wifi.cpp','qqs_ui_sys.cpp','qqs_draw.cpp','qqs_motion.cpp']:
    cur_file=f; lines=open(os.path.join(SRC,f),encoding='utf-8').read().split('\n')
    for ln,L in enumerate(lines,1):
        for mm in lit.finditer(L):
            if mm.group(1) in idx: idx[mm.group(1)]['sites'].append(site(lines,ln,mm.group(1)))
res=[]
for r in d:
    known=[(f,a) for f,a in r['sites'] if f and a]
    e=r['en']
    if e=='—': r['fit']='拿掉'; continue
    if known:
        worst=min(a-W(e,f) for f,a in known)
        f,a=min(known,key=lambda t:t[1]-W(e,t[0]))
        r['avail']=a; r['wen']=W(e,f); r['ffont']=f
        r['fit']='OK' if worst>=0 else f'超出 {-worst}px'
    else:
        f=r['font'] or 'M'; ratio=W(e,f)/max(1,W(r['zh'],f))
        r['fit']='未知位置' ; r['ratio']=ratio
json.dump(d,open(sys.argv[2],'w',encoding='utf-8'),ensure_ascii=False)
from collections import Counter
print(Counter(r['fit'] if not r['fit'].startswith('超出') else '超出' for r in d))
for r in d:
    if r['fit'].startswith('超出'): print(r['id'],r['ffont'],r['avail'],r['wen'],r['fit'],r['zh'],'|',r['en'])
