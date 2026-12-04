import re,glob,os,csv,json,sys
SRC=os.path.expanduser('~/qqsp/fw/Marlin/src/lcd/tft/qqs')
cjk=re.compile(r'[　-鿿＀-￯]')
lit=re.compile(r'"((?:[^"\\]|\\.)*)"')
fn=re.compile(r'^\s*(?:static\s+|inline\s+|FORCE_INLINE\s+)*(?:const\s+)?[\w:<>\*&]+\s+\**([A-Za-z_]\w*)\s*\([^;]*\)\s*(?:const\s*)?\{')
files=['qqs_ui.cpp','qqs_ui_tools.cpp','qqs_ui_probe.cpp','qqs_ui_wifi.cpp','qqs_ui_sys.cpp','qqs_draw.cpp','qqs_motion.cpp']
rows={}
for f in files:
    cur='(file)'
    for ln,line in enumerate(open(os.path.join(SRC,f),encoding='utf-8'),1):
        m=fn.match(line)
        if m and m.group(1) not in ('if','for','while','switch'): cur=m.group(1)
        for mm in lit.finditer(line):
            s=mm.group(1)
            if not cjk.search(s): continue
            pre=line[:mm.start()]
            call=re.findall(r'(\w+)\s*\(',pre); call=call[-1] if call else ''
            font=re.findall(r'\bF_(S|M|L|XL)\b',line); font=font[-1] if font else ''
            kind=('format' if '%' in s else 'title' if call=='header' else 'status' if call in('set_status','status') else
                  'button' if 'btn' in call.lower() or 'button' in call.lower() else 'text' if call.startswith('text') else call or 'other')
            r=rows.setdefault(s,{'zh':s,'n':0,'where':[],'kind':kind,'font':font,'file':f,'line':ln})
            r['n']+=1
            w=f"{f.replace('qqs_','').replace('.cpp','')}:{cur}"
            if w not in r['where']: r['where'].append(w)
out=sorted(rows.values(),key=lambda r:(files.index(r['file']),r['line']))
for i,r in enumerate(out,1): r['id']=i
json.dump(out,open('strings.json','w',encoding='utf-8'),ensure_ascii=False,indent=0)
print(len(out)); from collections import Counter; print(Counter(r['kind'] for r in out).most_common()); print(Counter(r['file'] for r in out))
