#!/usr/bin/env bash
# v3.4.7: qqs_file_delete() (qqs_wifi_web.cpp) and qqs_next() (cardreader.cpp), cut out of the sources, on a FAT32 image with
# the firmware's own FatFs: names in Chinese, 8.3 names as a Chinese Windows writes them (Big5), folders, long names, read-only.
# SdFat's folder access is replaced by a raw read of the image. Not covered: the card itself, re-mounting.
set -euo pipefail
cd "$(dirname "$0")"
M=../../Marlin/src; O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
cp $M/libs/fatfs/{ff.cpp,ff.h,ffconf.h,integer.h,ffunicode.cpp,ffsystem.cpp} "$O"; cp ../powercut_test/diskio_pc.h "$O/diskio.h"
python3 - "$O" <<'P'
import sys
o=sys.argv[1]
def func(s,sig):
    i=s.index(sig); j=s.index('{',i); d=0
    for k in range(j,len(s)):
        if s[k]=='{': d+=1
        elif s[k]=='}':
            d-=1
            if d==0: return s[i:k+1]
s=open('../../Marlin/src/sd/cardreader.cpp',encoding='utf-8').read().replace('\r','')
a=s.index('static uint8_t qqs_sfn_sum'); open(o+'/next.inc','w').write(s[a:s.index('// Long name of dos',a)])
w=open('../../Marlin/src/module/mks_wifi/qqs_wifi_web.cpp',encoding='utf-8').read().replace('\r','')
open(o+'/del.inc','w').write(func(w,'uint8_t qqs_file_delete(const char *path, const uint32_t * const id)'))
P
g++ -std=gnu++17 -O1 -g -w -fpermissive -DMKS_WIFI -I"$O" -c "$O/ff.cpp" -o "$O/ff.o"
g++ -std=gnu++17 -O1 -g -w -fpermissive -DMKS_WIFI -fsanitize=address,undefined -fno-sanitize=alignment -I"$O" -o "$O/t" test.cpp "$O/ff.o" "$O/ffunicode.cpp" "$O/ffsystem.cpp"
cd "$O" && ./t
