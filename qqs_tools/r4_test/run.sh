#!/usr/bin/env bash
# v3.4.7: the state logic behind GPT R4 F15 - F18 and the delete box, cut out of the sources and run with small stand-ins for
# the card, the G-code queue and the screens.  run.sh [rev]   (default: the files as they are; e429bc9 = v3.4.6 shows the bugs)
set -euo pipefail
cd "$(dirname "$0")"; R=${1:-WORK}; O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
python3 extract.py "$R" "$O"
g++ -std=gnu++17 -O1 -w -fpermissive -I"$O" -o "$O/t" test.cpp $([ -f "$O/has_del" ] && echo -DHAS_DEL) && "$O/t"
