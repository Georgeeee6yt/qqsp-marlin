#!/usr/bin/env bash
# v3.4.7: power cut in the middle of a Wi-Fi upload, with the firmware's own FatFs (Marlin/src/libs/fatfs) on a 4 GB FAT32
# image (sparse file). Card writes stop dead at any sector; then "power up", upload again, and count the space that no
# file owns. Without / with the f_sync() after the first block. The leak is
# small now, not zero (GPT R5 F25): a cut between the first block and its folder entry loses that block's cluster(s). What a
# cut-off upload holds comes back at the next upload (it opens UPLOAD.TMP again). Not covered: a card that damages data
# while losing power, the final delete / rename.
set -euo pipefail
cd "$(dirname "$0")"
S=../../Marlin/src/libs/fatfs; O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
cp $S/ff.cpp $S/ff.h $S/ffconf.h $S/integer.h $S/ffunicode.cpp $S/ffsystem.cpp "$O"; cp diskio_pc.h "$O/diskio.h"
g++ -O2 -w -fpermissive -DMKS_WIFI -I"$O" -o "$O/t" test.cpp "$O"/ff.cpp "$O"/ffunicode.cpp "$O"/ffsystem.cpp
cd "$O" && ./t
