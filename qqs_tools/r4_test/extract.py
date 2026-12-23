import sys,subprocess
R,O=sys.argv[1:]
B='Marlin/src/'
get=lambda p:(open('../../'+B+p,encoding='utf-8').read() if R=='WORK' else subprocess.check_output(['git','show',R+':'+B+p],cwd='../..').decode()).replace('\r','')
def func(s,sig):
    i=-1
    while True:
        i=s.index(sig,i+1); j=s.index('{',i)
        if ';' not in s[i:j]: break
    d=0
    for k in range(j,len(s)):
        d+=(s[k]=='{')-(s[k]=='}')
        if d==0: return s[i:k+1]+'\n'
ui=get('lcd/tft/qqs/qqs_ui.cpp'); tl=get('lcd/tft/qqs/qqs_ui_tools.cpp'); pr=get('lcd/tft/qqs/qqs_ui_probe.cpp'); wz=get('lcd/tft/qqs/qqs_ui_wz.cpp'); t=get('lcd/tft/qqs/qqs_tools.cpp'); cr=get('sd/cardreader.cpp')
o=''
o+=func(cr,'void CardReader::openAndPrintFile(const char *name)')
if 'fc_del_yes' in ui:
    open(O+'/has_del','w'); o+='static bool fb_stale() { return fb_mounts != card.qqs_mounts || !card.isMounted(); }\n'
    for f in ('static void fc_del() ','static void fc_del_no()','static void fc_del_yes()'): o+=func(ui,f)
o+=func(ui,'static void fc_start()')
try:   # GPT R5 F22: the real folder tracking of CardReader
    c=func(cr,'bool CardReader::qqs_cwd(')+func(cr,'bool CardReader::qqs_cd(')+func(cr,'void CardReader::cd(')+func(cr,'int8_t CardReader::cdup()')+func(cr,'void CardReader::cdroot()'); open(O+'/cwd.inc','w').write(c)
except ValueError: pass
for f in ('static bool cal_settled()','static void cal_leave()','static void cal_again()'): o+=func(tl,f)
o+=func(wz,'static void wz_mark(const bool ok)')+func(wz,'void wz_event(const uint8_t step, const bool ok)')+func(wz,'void wz_poll()')
i=pr.index('  static void au_save()'); o+=func(pr[i:],'static void au_save()')
o+=func(pr,'static void au_cancel()')
open(O+'/ui.inc','w').write(o)
i=t.index("if (parser.seen_test('H'))"); open(O+'/h.inc','w').write('static void m2007h() {\n'+func(t[i:],"if (parser.seen_test('H'))")+'}\n')
i=pr.index('if (pj.done && !pj.running) {'); open(O+'/job.inc','w').write('static void job_end() {\n'+func(pr[i:],'if (pj.done && !pj.running)')+'}\n')
