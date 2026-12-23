import re,sys,subprocess
def func(s,sig):
    i=-1
    while True:
        i=s.index(sig,i+1); j=s.index('{',i)
        if ';' not in s[i:j]: break
    d=0
    for k in range(j,len(s)):
        if s[k]=='{': d+=1
        elif s[k]=='}':
            d-=1
            if d==0: return s[i:k+1]
import os
FW=os.environ['FW']; ESP=os.environ['ESP']
fw,esp,out=sys.argv[1:4]
get=lambda repo,rev,p: subprocess.check_output(['git','-C',repo,'show',rev+':'+p]) if rev!='WORK' else open(repo+'/'+p,'rb').read()
b=get(FW,fw,'Marlin/src/module/mks_wifi/mks_wifi_sd.cpp').decode('utf-8').replace('\r','')
i=b.index('volatile uint8_t *file_buff=shared_mem;'); b=b[i:]; b=b[:b.rindex('#endif')]
b=b.replace(func(b,'void mks_wifi_sd_ls'),'').replace(func(b,'uint8_t get_dos_filename'),'').replace(func(b,'void sd_delete_file'),'')
b=re.sub(r'namespace qqs \{ void upload_no_room.*\n','',b)
w=get(FW,fw,'Marlin/src/module/mks_wifi/mks_wifi.cpp').decode('utf-8').replace('\r','')
k=w.index('case ESP_TYPE_FILE_FIRST:\n'); k2=w.index('case ESP_TYPE_FILE_FRAGMENT:',k); gate=w[k+len('case ESP_TYPE_FILE_FIRST:\n'):k2].replace('break;','')
open(out+'/board_real.inc','w').write(b+'\nstatic void board_gate(ESP_PROTOC_FRAME *packet){\n'+gate+'\n}\n')
m=get(ESP,esp,'MksWifi/MksWifi.ino').decode('latin-1').replace('\r','')
p=[]

if 'static bool qqsBoardNew' in m:
    a=m.index('static bool qqsBoardNew'); z=m.index('#define QQS_HOSTNAME'); p.append(m[a:z])
else: p.append('static bool qqsBoardNew,qqsFast; static void qqsScan(char){}\n')
p.append(func(m,' class FILE_FIFO')+';\nFILE_FIFO gFileFifo;\n')
for s in ('int package_file_first(char *fileName, int postLength)','int package_file_fragment(uint8_t *dataField','void do_transfer()'): p.append(func(m,s))
if 'static void qqsAbortUpload()' in m: p.append(func(m,'static void qqsAbortUpload()'))
p.append(func(m,'void handleUpload()'))
open(out+'/esp_real.inc','w',encoding='latin-1').write('\n'.join(p))
