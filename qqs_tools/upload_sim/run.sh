#!/usr/bin/env bash
# Wi-Fi upload, both ends on the PC: the real mks_wifi_start_file_upload() (board) against the real do_transfer() /
# handleUpload() (module), cut out of the sources; only UART, flow-control pin, SD card and time are simulated.
# Not covered: DMA / interrupt timing, real FatFs, real Wi-Fi, electrical noise.
#   FW=<qqsp-marlin> ESP=<qqsp-mks-wifi> qqs_tools/upload_sim/run.sh [board rev] [module rev]    default WORK = files as they are
#   OLDMOD=1 for a module older than QQS1.12;  H1=1 for QQS1.12 up to 261223d ("M2012 H");  TRACE=1 prints the time line
set -euo pipefail
cd "$(dirname "$0")"
export FW=${FW:-$(cd ../.. && pwd)} ESP=${ESP:?path of qqsp-mks-wifi}
O=$(mktemp -d)
python3 extract.py "${1:-WORK}" "${2:-WORK}" "$O"
g++ -std=gnu++17 -O1 -w -fpermissive -I"$O" -o "$O/sim" sim.cpp
"$O/sim" ${TRACE:+t}
