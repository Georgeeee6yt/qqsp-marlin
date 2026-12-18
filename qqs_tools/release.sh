#!/usr/bin/env bash
# QQ-S Pro release helper (one command per release, so the session spends its tokens on the code, not on chores).
#
#   qqs_tools/release.sh fw  v3.2.25  notes.txt [--bundle]
#   qqs_tools/release.sh esp QQS1.10  notes.txt [--bundle]
#   DRY=1 qqs_tools/release.sh …   build and write the folder only, no GitHub
#
# Before running: the change is committed (attribution lines in the message) and tagged with that name, HEAD == tag.
# notes.txt: the change lines, one per item, e.g.
#   - 修正：刷寫畫面重畫邏輯，畫面不再停在 59～61%。
#   - 測試：刷模組網頁看進度一路走完。
#
# Does: build (fw: both bins via make_fw_pack.sh, laid out in <folder>/SD/; esp: firmware + SPIFFS), check the version string is in the bin,
# write $OUT/<folder>/ (bins, README.md = header with size/SHA + notes, patch), with --bundle also
# $OUT/_source/<bundle>, then put the commit on the public GitHub mirror (git am, VERSIONS.md row, README version
# line, push main). Prints what to copy to the PC. It does NOT touch the PC or the project docs.
#
# Paths (override with env): QQS_FW=~/qqsp/fw  QQS_ESP=~/qqsp/esp  QQS_FWPUB=/home/claude/fwpub
#                            QQS_ESPPUB=/home/claude/esppub  OUT=/mnt/user-data/outputs/release
set -euo pipefail

KIND=${1:?fw|esp}; TAG=${2:?tag}; NOTES=${3:?notes file}; BUNDLE=${4:-}
FW=${QQS_FW:-$HOME/qqsp/fw}; ESP=${QQS_ESP:-$HOME/qqsp/esp}
FWPUB=${QQS_FWPUB:-/home/claude/fwpub}; ESPPUB=${QQS_ESPPUB:-/home/claude/esppub}
OUT=${OUT:-/mnt/user-data/outputs/release}
FW_BASE=99d168a
die() { echo "release: $*" >&2; exit 1; }
sha16() { sha256sum "$1" | cut -c1-16; }
size() { python3 -c 'import os,sys; print(format(os.path.getsize(sys.argv[1]), ","))' "$1"; }
[ -s "$NOTES" ] || die "notes file $NOTES is empty"

case $KIND in
  fw)  REPO=$FW;  PUB=$FWPUB;  DIR="QQSP_Marlin_$TAG"; BUNDLE_NAME="qqsp_fw_$TAG.bundle"
       GH=Georgeeee6yt/qqsp-marlin ;;
  esp) REPO=$ESP; PUB=$ESPPUB; DIR="QQSP_ESP_$TAG";    BUNDLE_NAME="qqsp_esp_$TAG.bundle"
       GH=Georgeeee6yt/qqsp-mks-wifi ;;
  *) die "kind must be fw or esp" ;;
esac

cd "$REPO"
git rev-parse -q --verify "refs/tags/$TAG" >/dev/null || die "tag $TAG missing in $REPO"
[ "$(git rev-parse HEAD)" = "$(git rev-parse "$TAG^{commit}")" ] || die "HEAD is not $TAG"
[ -z "$(git status --porcelain --untracked-files=no)" ] || die "uncommitted changes in $REPO"

D="$OUT/$DIR"; rm -rf "$D"; mkdir -p "$D"
SUBJ=$(git log -1 --format=%s)

if [ "$KIND" = fw ]; then
  grep -q "QQS_FW_VERSION \"$TAG\"" Marlin/Configuration.h || die "Configuration.h QQS_FW_VERSION is not $TAG"
  # v3.2.39: two bins (TMC / A4988) + QQSP_FW/LIST.TXT, laid out for the SD card root
  qqs_tools/make_fw_pack.sh "$D" >/tmp/release_pack.log 2>&1 || { tail -30 /tmp/release_pack.log; die "build failed"; }
  git diff "$FW_BASE" "$TAG" > "$D/qqsp_$TAG.patch"
  { echo "# QQ-S Pro Marlin $TAG"
    echo
    echo "- **把 \`SD\` 資料夾裡的東西（\`Robin_mini.bin\` 和 \`QQSP_FW\` 資料夾）整個複製到 SD 卡根目錄**，再開機。開機會先做馬達方向測試，選錯驅動器時自動換成另一版並要求重新開機。"
    echo "- TMC2208/2209：$(size "$D/SD/QQSP_FW/TMC.BIN") bytes（上限 491,520），SHA-256 開頭 \`$(sha16 "$D/SD/QQSP_FW/TMC.BIN")\`（= \`Robin_mini.bin\`）。"
    echo "- A4988：$(size "$D/SD/QQSP_FW/A4988.BIN") bytes，SHA-256 開頭 \`$(sha16 "$D/SD/QQSP_FW/A4988.BIN")\`。"
    echo "- 原始碼差異：\`qqsp_$TAG.patch\`（\`git diff $FW_BASE $TAG\`）。"
    echo
    cat "$NOTES"; } > "$D/README.md"
else
  pio run >/tmp/release_build.log 2>&1 || { tail -30 /tmp/release_build.log; die "build failed"; }
  pio run -t buildfs >>/tmp/release_build.log 2>&1 || { tail -30 /tmp/release_build.log; die "buildfs failed"; }
  # (mkspiffs is not byte-for-byte repeatable: the web image SHA changes on every build; "same as" uses data/)
  grep -aq "${TAG}_" .pio/build/mks/firmware.bin || die "version string ${TAG}_ not in firmware.bin"
  cp .pio/build/mks/firmware.bin "$D/MksWifi.bin"
  cp .pio/build/mks/spiffs.bin "$D/MksWifi_WebView.bin"
  cp data/index.htm "$D/"
  ROOT=$(git rev-list --max-parents=0 HEAD | tail -1)
  git diff "$ROOT" "$TAG" > "$D/qqsp_esp_$TAG.patch"
  PREV=$(git describe --tags --abbrev=0 "$TAG^" 2>/dev/null || true)
  WEB="網頁 SHA-256 開頭 \`$(sha16 "$D/MksWifi_WebView.bin")\`"
  if [ -n "$PREV" ] && git diff --quiet "$PREV" "$TAG" -- data; then WEB="$WEB（跟 $PREV 相同，不用重刷）"; else WEB="$WEB（**有改，兩個都要刷**）"; fi
  { echo "# QQ-S Pro Wi-Fi 模組韌體 $TAG"
    echo
    echo "- \`MksWifi.bin\`：$(size "$D/MksWifi.bin") bytes，SHA-256 開頭 \`$(sha16 "$D/MksWifi.bin")\`。"
    echo "- \`MksWifi_WebView.bin\`：$WEB。"
    echo "- 原始碼差異：\`qqsp_esp_$TAG.patch\`（從第一個 commit 到 $TAG）。"
    echo
    cat "$NOTES"; } > "$D/README.md"
fi

if [ "$BUNDLE" = --bundle ]; then
  mkdir -p "$OUT/_source"; git bundle create -q "$OUT/_source/$BUNDLE_NAME" --all
fi

# ---- public mirror ----
if [ -n "${DRY:-}" ]; then echo "DRY: skipping the GitHub mirror"; PUB=; fi
if [ -n "$PUB" ]; then
P=/tmp/release_$TAG.patch
# several commits since the previous tag of this kind (v* / QQS*): squash them into one mirror commit
PT=$(git describe --tags --abbrev=0 --match "${TAG%%[0-9]*}*" "$TAG^" 2>/dev/null || true)
if [ -n "$PT" ] && [ "$(git rev-list --count "$PT..$TAG")" -gt 1 ]; then
  SQ=$(git log -1 --format=%B "$TAG" | git commit-tree "$TAG^{tree}" -p "$PT")
  git format-patch -1 "$SQ" --stdout > "$P"
else
  git format-patch -1 "$TAG" --stdout > "$P"
fi
# secrets guard: no module backups, no big binaries
if grep -qE '^diff --git a/.*(ESPBAK|\.BIN|\.bin) ' "$P"; then die "patch adds a .bin / ESPBAK file; not pushing"; fi
[ "$(stat -c %s "$P")" -lt 2000000 ] || die "patch over 2 MB; check before pushing"
cd "$PUB"
git fetch -q origin main && git merge -q --ff-only origin/main
git am -q "$P" || { git am --abort; die "git am failed on the mirror (rewritten files?); apply by hand"; }
H=$(git rev-parse HEAD)
python3 - "$TAG" "$H" "$SUBJ" "$GH" <<'EOF'
import sys, re
tag, h, subj, gh = sys.argv[1:]
t = open('VERSIONS.md', encoding='utf-8').read()
row = '| %s | [`%s`](https://github.com/%s/commit/%s) | %s |\n' % (tag, h[:7], gh, h, subj.replace('|', '\\|'))
t = t.replace('|---|---|---|\n', '|---|---|---|\n' + row, 1)
open('VERSIONS.md', 'w', encoding='utf-8').write(t)
try:
    r = open('README.md', encoding='utf-8').read()
    r2 = re.sub(r'目前版本 \*\*[^*]+\*\*', '目前版本 **%s**' % tag, r)
    if r2 != r: open('README.md', 'w', encoding='utf-8').write(r2)
except FileNotFoundError:
    pass
EOF
git add -A
git commit -q -m "VERSIONS.md: $TAG

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>
Claude-Session: ${CLAUDE_SESSION_URL:-https://claude.ai/code}"
git push -q origin main
PUBH=$(git rev-parse --short HEAD~1)
else PUBH=-; fi

cd "$REPO"
echo "== $KIND $TAG: commit $(git rev-parse --short HEAD), GitHub $PUBH =="
echo "files for the PC (Downloads\\QQ-S Marlin\\):"
(cd "$OUT" && find "$DIR" ${BUNDLE:+_source} -type f | sort | sed 's/^/  /')
echo "README:"; sed 's/^/  /' "$D/README.md"
