#!/usr/bin/env bash
# v3.2.39: build both bins and lay out the SD card files (used by release.sh, also by hand for test builds).
#
#   qqs_tools/make_fw_pack.sh <out dir>
#
# <out dir>/SD/Robin_mini.bin            TMC2208/2209 bin (the default the bootloader flashes)
# <out dir>/SD/QQSP_FW/TMC.BIN           same TMC bin
# <out dir>/SD/QQSP_FW/A4988.BIN         built with -DQQS_DRIVER_A4988
# <out dir>/SD/QQSP_FW/LIST.TXT          "QQSP <version>" + "<name> <size> <crc32 hex>" (checked by qqs_ui_drv.cpp)
# The firmware's motor direction test copies the right bin to Robin_mini.bin and deletes QQSP_FW when confirmed.
set -euo pipefail
OUTD=${1:?out dir}
FW=${QQS_FW:-$HOME/qqsp/fw}
cd "$FW"
VER=$(sed -n 's/^#define QQS_FW_VERSION "\(.*\)"/\1/p' Marlin/Configuration.h)
[ -n "$VER" ] || { echo "no QQS_FW_VERSION" >&2; exit 1; }
SD="$OUTD/SD"; rm -rf "$SD"; mkdir -p "$SD/QQSP_FW"
BIN=.pio/build/flsun_hispeedv1/Robin_mini.bin
build() {   # $1 = extra build flags, $2 = output name
  PLATFORMIO_BUILD_FLAGS="$1" pio run -e flsun_hispeedv1 >/tmp/pack_build.log 2>&1 || { tail -30 /tmp/pack_build.log; exit 1; }
  grep -aq "$VER" "$BIN" || { echo "$VER not in the bin" >&2; exit 1; }
  cp "$BIN" "$SD/QQSP_FW/$2"
}
build "-DQQS_DRIVER_A4988" A4988.BIN
build "" TMC.BIN                       # last: the build dir is left as the default bin
cp "$SD/QQSP_FW/TMC.BIN" "$SD/Robin_mini.bin"
python3 - "$SD/QQSP_FW" "$VER" <<'EOF'
import sys, os, zlib
d, ver = sys.argv[1:]
lines = ['QQSP ' + ver]
for n in ('TMC.BIN', 'A4988.BIN'):
    b = open(os.path.join(d, n), 'rb').read()
    lines.append('%s %d %08X' % (n, len(b), zlib.crc32(b) & 0xFFFFFFFF))
open(os.path.join(d, 'LIST.TXT'), 'w', newline='\r\n').write('\n'.join(lines) + '\n')
print('\n'.join(lines))
EOF
