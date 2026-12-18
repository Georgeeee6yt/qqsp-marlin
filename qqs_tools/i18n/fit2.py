# Width check on the TR() source: literals drawn directly and through variables in the same function.
import re,os,sys
SRC=os.path.expanduser('~/qqsp/fw/Marlin/src/lcd/tft/qqs')
# exact pen advances from the generated font tables (qqs_assets.cpp), as qqs_text_width() adds them
import collections
_A=open(os.path.join(SRC,'qqs_assets.cpp'),encoding='utf-8').read()
ADV={}
for k,name in [('S','s'),('M','m'),('L','l'),('XL','xl')]:
    blk=_A[_A.index('font_%s_glyphs[] = {'%name):]; blk=blk[:blk.index('};')]
    d={}
    for m in re.finditer(r'\{\s*(0x[0-9A-Fa-f]+|\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,\s*(-?\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*,',blk):
        d[int(m.group(1),0)]=int(m.group(6))
    ADV[k]=d
FNT=ADV
spec=re.compile(r'%[-0-9.]*l?[dusxXc%]')
def W(s,f):
    s=spec.sub('00',s).replace('\\"','"'); d=ADV[f]
    return sum(d.get(ord(c),d.get(ord('?'),0)) for c in s)
VARS={'TFT_WIDTH':320,'W':280,'X0':120,'X':20,'HEADER_H':32}
def ev(e):
    try: return int(eval(e,{},VARS))
    except Exception: return None
TRre=re.compile(r'TR\("((?:[^"\\]|\\.)*)", "((?:[^"\\]|\\.)*)"\)')
fnre=re.compile(r'^\s*(?:static\s+|inline\s+)*(?:const\s+)?[\w:<>\*&]+\s+\**([A-Za-z_]\w*)\s*\([^;]*\)\s*(?:const\s*)?\{')
def args(s,i):
    depth=0;cur='';out=[];q=False
    for k,ch in enumerate(s[i:]):
        if ch=='"' and (k==0 or s[i+k-1]!='\\'): q=not q
        if not q:
            if ch=='(':
                depth+=1
                if depth==1: continue
            if ch==')':
                depth-=1
                if depth==0: out.append(cur.strip()); return out
            if ch==',' and depth==1: out.append(cur.strip()); cur=''; continue
        cur+=ch
    return out
def avail_of(call,a,k,fname):
    if call=='header': return ('M',176)
    if call=='header_save': return ('M',150)
    if call=='set_status': return ('S',200)
    if call=='ask_box': return ('M' if k==0 else 'S',276)
    if call=='text' and len(a)>=4:
        x=ev(a[0]); f=re.sub(r'.*F_','',a[2]).strip('&*')
        if x is not None and f in FNT: return (f,316-x)
    if call=='text_c' and len(a)>=5:
        w=ev(a[2]); f=re.sub(r'.*F_','',a[3]).strip('&*')
        if w is not None and f in FNT: return (f,w-4)
    if call=='label' and len(a)>=3:
        w=ev(a[3]) if len(a)>=4 else 120
        if w: return ('M',w-8) if k==1 else ('S',w-8)
    if call=='row':
        if 'wifi' in fname: return ('S',64) if k==0 else ('S',246)
        if 'tools' in fname: return ('M',234) if k==1 else ('S',234)
        return ('S',106) if k==0 else ('S',196)
    return None
res={}   # en -> list of (font, avail, zh, where)
unres={}
FUNCS={}   # function -> pairs it writes into its buffer argument or returns
ALLB={}
for fname in ['qqs_ui.cpp','qqs_ui_tools.cpp','qqs_ui_probe.cpp','qqs_ui_wifi.cpp','qqs_ui_sys.cpp','qqs_ui_drv.cpp','qqs_ui_wz.cpp','qqs_ui_dg.cpp','qqs_draw.cpp','qqs_motion.cpp']:
    lines=open(os.path.join(SRC,fname),encoding='utf-8').read().split('\n')
    blocks=[];cur=[];name='(file)'
    for i,L in enumerate(lines,1):
        m=fnre.match(L)
        if m and m.group(1) not in('if','for','while','switch'):
            blocks.append((name,cur)); cur=[]; name=m.group(1)
        cur.append((i,L))
    blocks.append((name,cur)); ALLB[fname]=(lines,blocks)
    for name,bl in blocks:
        if name=='(file)' or not bl: continue
        hdr=bl[0][1]
        prm=re.findall(r'char\s*\*\s*(\w+)',hdr)
        body='\n'.join(L for _,L in bl)
        ps=set()
        for m in re.finditer(r'(?:sprintf_P|strcpy_P|strcpy)\(\s*(\w+)\s*,([^;]*)',body):
            if m.group(1) in prm: ps|=set(TRre.findall(m.group(2)))
        for m in re.finditer(r'return\s([^;]*)',body): ps|=set(TRre.findall(m.group(1)))
        if ps: FUNCS[name]=ps
for fname in ['qqs_ui.cpp','qqs_ui_tools.cpp','qqs_ui_probe.cpp','qqs_ui_wifi.cpp','qqs_ui_sys.cpp','qqs_ui_drv.cpp','qqs_ui_wz.cpp','qqs_ui_dg.cpp','qqs_draw.cpp','qqs_motion.cpp']:
    lines=open(os.path.join(SRC,fname),encoding='utf-8').read().split('\n')
    # split into functions
    blocks=[];cur=[];name='(file)'
    for i,L in enumerate(lines,1):
        m=fnre.match(L)
        if m and m.group(1) not in('if','for','while','switch'):
            blocks.append((name,cur)); cur=[]; name=m.group(1)
        cur.append((i,L))
    blocks.append((name,cur))
    for name,bl in blocks:
        var={}   # var -> set of (zh,en)
        text_all='\n'.join(L for _,L in bl)
        for st in re.split(r';',text_all):
            m=re.search(r'([A-Za-z_]\w*)(?:\[[^\]]*\])?\s*(?:\.\s*(label|sub))?\s*=\s*[^=]',st)
            prs=TRre.findall(st)
            if m and prs:
                key=m.group(1)+('.'+m.group(2) if m.group(2) else '')
                var.setdefault(key,set()).update(prs)
        pend={}
        for i,L in bl:
            for m in re.finditer(r'(?:sprintf_P|strcpy_P|strcpy)\(\s*(\w+)\s*,([^;]*)',L):
                pr=TRre.findall(m.group(2))
                if pr: pend[m.group(1)]=set(pr)
            for m in re.finditer(r'\b(\w+)\(\s*(\w+)\s*[,)]',L):
                if m.group(1) in FUNCS and m.group(1)!=name: pend.setdefault(m.group(2),set()); pend[m.group(2)]=set(FUNCS[m.group(1)])
            for m in re.finditer(r'\b(header_save|header|set_status|text_c|text_r|text|ask_box|row|label)\s*\(',L):
                a=args(L,m.end()-1)
                for k,x in enumerate(a):
                    pairs=TRre.findall(x)
                    ident=re.fullmatch(r'([A-Za-z_]\w*)(?:\[[^\]]*\])?',x)
                    if not pairs and ident and ident.group(1) in pend: pairs=list(pend[ident.group(1)])
                    elif not pairs and ident and ident.group(1) in var: pairs=list(var[ident.group(1)])
                    fc=re.match(r'(\w+)\(',x)
                    if not pairs and fc and fc.group(1) in FUNCS: pairs=list(FUNCS[fc.group(1)])
                    if not pairs: continue
                    av=avail_of(m.group(1),a,k,fname)
                    for zh,en in pairs:
                        if av: res.setdefault((zh,en),[]).append(av+(f'{fname}:{i}',))
                        else: unres.setdefault((zh,en),f'{fname}:{i} {m.group(1)}')
            # Btn labels: x.label = ... then button(...w...)
            for m in re.finditer(r'(\w+)\.(label|sub)\s*=\s*',L):
                st=L[m.end():].split(';')[0]; pairs=TRre.findall(st)
                vn=re.fullmatch(r'\s*([A-Za-z_]\w*)(?:\[[^\]]*\])?\s*',st)
                if not pairs and vn and vn.group(1) in var: pairs=list(var[vn.group(1)])
                if not pairs: continue
                w=None
                for j in range(i-1,min(i+6,len(lines))):
                    bm=re.search(r'\bbutton\s*\(',lines[j])
                    if bm:
                        a=args(lines[j],bm.end()-1); w=ev(a[2]) if len(a)>2 else None; break
                f='S' if (m.group(2)=='sub' or 'font = &F_S' in L) else 'M'
                for zh,en in pairs:
                    if w: res.setdefault((zh,en),[]).append((f,w-6,f'{fname}:{i}'))
                    else: unres.setdefault((zh,en),f'{fname}:{i} button?')
# tiles (labels M 69, sub S 69)
for fname in ['qqs_ui.cpp']:
    for i,L in enumerate(open(os.path.join(SRC,fname),encoding='utf-8'),1):
        if re.match(r'\s*\{ &qqs_i\d+_\w+,',L):
            prs=TRre.findall(L)
            for k,p in enumerate(prs): res.setdefault(p,[]).append(('M' if k==0 else 'S',69,f'{fname}:{i}'))
allp=set()
for fname in ['qqs_ui.cpp','qqs_ui_tools.cpp','qqs_ui_probe.cpp','qqs_ui_wifi.cpp','qqs_ui_sys.cpp','qqs_ui_drv.cpp','qqs_ui_wz.cpp','qqs_ui_dg.cpp','qqs_draw.cpp','qqs_motion.cpp']:
    allp|=set(TRre.findall(open(os.path.join(SRC,fname),encoding='utf-8').read()))
over=[]
for p,sites in res.items():
    for f,a,wh in sites:
        we=W(p[1],f); wz=W(p[0],f)
        if we>a: over.append((we-a,p,f,a,wh,wz>a))
print('pairs',len(allp),'checked',len(res),'unresolved',len(allp-set(res)))
for o in sorted(over,key=lambda o:-o[0]): print(f'+{o[0]:3d} {o[2]} avail {o[3]:3d} {o[4]:24s} zh_over={o[5]}  {o[1][0]} | {o[1][1]}')
if '-u' in sys.argv:
    for p in sorted(allp-set(res)): print('UNRES',unres.get(p,'?'),p[0],'|',p[1])
