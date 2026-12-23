/**
 * QQS-Pro: what the Wi-Fi module's web page asks the board (module firmware QQS1.2+).
 *
 * These come in as G-code lines from the module and are answered right in the module's input parser
 * (qqs_wifi_direct), not through the command queue, so the page gets an answer even while a command runs:
 *   M2012          status ("QQS s=…", "QQSN <name>"), see qqs::wifi_status()
 *   M2013 H<hex>   list a folder (hex of its 8.3 path, "" = root):
 *                    "QQSF <d|f> <size> <hex 8.3 name> <name in UTF-8>" per entry, oldest first (v3.4.5),
 *                    then "QQSE <count> <code>"  0 ok, 1 cut at LIST_MAX, 3 no such folder, 4 no card, 5 bad argument,
 *                    6 the card was mounted again meanwhile: ask again (v3.4.7)
 *                  The lines go out a few at a time from idle() (the link is 115200 baud: ~10 KB/s).
 *   M2014 H<hex>   start printing a file (hex of its 8.3 path from the root):
 *                    "QQSP <code>"  (only *.G* files; others = 3)  0 started, 1 a job is open, 2 printer busy (moving / not on the home or
 *                    file screens), 3 no such file, 4 no card, 5 bad argument
 *   M2015 A<1|2|3> pause / resume / stop the SD print, as the printer's own buttons do (v3.2.22):
 *                    "QQSC <code>"  0 done, 1 no print, 2 already stopping, 3 not paused / already paused,
 *                    4 nozzle cold (resume), 5 bad argument, 6 printer busy (the UI's G-code slot is in use)
 *   M2016 T<secs>  the time from the module's NTP sync (v3.2.24), Unix seconds already in local time (UTC+8);
 *                  no answer. Files created or written on the card get this time (FatFs get_fattime) instead of
 *                  the fixed 2018-02-12 the FB4S driver used; before the first M2016 after power-up they still do.
 *   M2017 H<hex> I<id>  delete a G-code file (v3.4.7; hex of its 8.3 path from the root). id = 8 hex digits, FNV-1a of
 *                  the name as M2013 lists it + the size (4 bytes, low first): the file the person picked. An 8.3 name
 *                  alone can belong to another file by now.
 *                    "QQSD <code> <id>"  0 deleted, 1 a job is open, 2 printer busy (as M2014), 3 no such file, 4 no card,
 *                    5 bad argument, 6 the card would not delete it, 7 it is another file now, 8 a name FatFs cannot use
 *
 * While an SD print waits for its temperatures (M109 / M190) Marlin runs only idle(), so nothing reads the
 * module: qqs_wifi_task() reads it then, answers the module's status queries directly and queues the rest.
 */

#include "../../inc/MarlinConfig.h"

#if ALL(MKS_WIFI, QQS_UI)

#include "../../MarlinCore.h"
#include "../../gcode/queue.h"
#include "../../sd/cardreader.h"
#include "../planner.h"
#include "mks_wifi.h"
#include "mks_wifi_gcodes.h"
#include "mks_wifi_sd.h"
#include "../../libs/fatfs/ff.h"
#include "../../libs/fatfs/fatfs_shared.h"
#ifdef STM32F1
  #include "mks_wifi_hal_f1.h"   // wd_reset()
#else
  #include "mks_wifi_hal_f4.h"
#endif
#include "qqs_espflash.h"
#include "qqs_wifi_web.h"
#include "../../lcd/tft/qqs/qqs_wifi_diag.h"

namespace qqs { bool wifi_can_start(); void wifi_started(); uint8_t wifi_ctl(const uint8_t a); }

bool qqs_wifi_idle_ctx = false;

static void out(const char *s) { mks_wifi_out_add((uint8_t *)s, strlen(s)); }

// "H2F41" -> "/A". Empty argument -> "". False if not hex or too long.
static bool unhex(const char *a, char *o, const size_t cap) {
  while (*a == ' ') a++;
  if (*a == 'H') a++;
  size_t n = 0;
  auto nib = [](const char c) -> int { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
  while (a[0] && a[0] != ' ' && a[0] != '\r') {
    const int h = nib(a[0]), l = a[1] ? nib(a[1]) : -1;
    if (h < 0 || l < 0 || n + 1 >= cap) return false;
    const char c = char((h << 4) | l);
    if (!c) return false;
    o[n++] = c;
    a += 2;
  }
  o[n] = '\0';
  return true;
}

// ---- M2013: folder list ----

#define LIST_MAX 150
#define NAME_MAX 300

static struct { bool on; uint8_t mounts; uint16_t n, kept, total; MediaFile dir; } L;
// v3.4.5: sent oldest first by modified time (the page lists files in reverse = newest first, like the
// printer). Gathered in list_start; L_pos = the entry's place in the folder (32-byte slots).
static uint16_t L_pos[LIST_MAX];
static uint32_t L_key[LIST_MAX];

static void list_start(const char *arg) {
  char path[80];
  L.on = false;
  if (!unhex(arg, path, sizeof(path))) { out("QQSE 0 5\n"); return; }
  if (!card.isMounted() && !printingIsActive() && !printingIsPaused()) card.mount();   // no card-detect pin
  if (!card.isMounted()) { out("QQSE 0 4\n"); return; }
  if (!CardReader::qqs_open_dir(L.dir, path)) { out("QQSE 0 3\n"); return; }
  dir_t p;
  char name[NAME_MAX];
  L.kept = L.total = 0;
  for (;;) {
    const uint32_t at = L.dir.curPosition();   // qqs_next from here returns the same entry again
    if (!CardReader::qqs_next(L.dir, p, name, sizeof(name))) break;
    L.total++;
    const uint32_t key = CardReader::qqs_key(p);
    if (L.kept >= LIST_MAX) {   // full: keep the newest LIST_MAX, drop the oldest (a tie: the later entry
      if (key < L_key[0]) continue;   //  stays, as in the printer's list, CardReader::qqs_newest)
      memmove(L_key, L_key + 1, (LIST_MAX - 1) * sizeof(L_key[0]));
      memmove(L_pos, L_pos + 1, (LIST_MAX - 1) * sizeof(L_pos[0]));
      L.kept--;
    }
    uint16_t j = L.kept++;   // insertion sort, smallest key first; ties keep folder order
    while (j && L_key[j - 1] > key) { L_key[j] = L_key[j - 1]; L_pos[j] = L_pos[j - 1]; j--; }
    L_key[j] = key; L_pos[j] = at / 32;
  }
  L.n = 0;
  L.mounts = card.qqs_mounts;
  L.on = true;
}

static void list_pump() {
  for (uint8_t k = 0; L.on && k < 4; k++) {
    if (MYSERIAL2.availableForWrite() < 160) return;   // let the UART drain; never block the main loop
    if (!card.isMounted()) { L.on = false; out("QQSE 0 4\n"); return; }
    // GPT R5 F27: an upload or a delete took the card: L_pos may point at other entries now
    if (L.mounts != card.qqs_mounts) { L.on = false; out("QQSE 0 6\n"); return; }
    dir_t p;
    char name[NAME_MAX];
    const bool more = L.n < L.kept && L.dir.seekSet(uint32_t(L_pos[L.n]) * 32)
                      && CardReader::qqs_next(L.dir, p, name, sizeof(name));
    if (!more) {
      char b[24];
      sprintf_P(b, PSTR("QQSE %u %u\n"), L.n, L.total > L.n ? 1 : 0);
      out(b);
      L.on = false;
      return;
    }
    char dos[13];
    CardReader::qqs_83(dos, p);
    char b[40 + NAME_MAX];
    char *w = b + sprintf_P(b, PSTR("QQSF %c %lu "), DIR_IS_SUBDIR(&p) ? 'd' : 'f', (unsigned long)p.fileSize);
    for (const char *c = dos; *c; c++) w += sprintf_P(w, PSTR("%02X"), uint8_t(*c));
    *w++ = ' ';
    strcpy(w, name);
    strcat(w, "\n");
    out(b);
    L.n++;
  }
}

// ---- M2014: start a print ----

static bool file_exists(const char *path) {
  const char * const slash = strrchr(path, '/');
  char parent[64];
  const char *fname = path;
  parent[0] = '\0';
  if (slash) {
    const size_t n = slash - path;
    if (n >= sizeof(parent)) return false;
    memcpy(parent, path, n); parent[n] = '\0';
    fname = slash + 1;
  }
  MediaFile dir, f;
  if (!*fname || !CardReader::qqs_open_dir(dir, parent)) return false;
  if (!f.open(&dir, fname, O_READ)) return false;
  const bool ok = !f.isDir();
  f.close();
  return ok;
}

static void print_start(const char *arg) {
  char path[64];
  uint8_t r;
  const char *dot = nullptr;
  const bool ok = unhex(arg, path, sizeof(path)) && path[0] == '/' && strlen(path) <= 50;   // M23 injection limit
  if (ok) { dot = strrchr(path, '.'); if (dot && strchr(dot, '/')) dot = nullptr; }
  if (!ok) r = 5;
  else if (!dot || (dot[1] | 0x20) != 'g') r = 3;   // only G-code (*.G*), like the lists: "not found"
  else if (printingIsActive() || printingIsPaused() || card.isFileOpen()) r = 1;
  else if (qqs_wifi_idle_ctx || planner.has_blocks_queued() || !qqs::wifi_can_start()) r = 2;
  else {
    if (!card.isMounted()) card.mount();
    if (!card.isMounted()) r = 4;
    else if (!file_exists(path)) r = 3;
    else { card.openAndPrintFile(path); qqs::wifi_started(); r = 0; }
  }
  char b[12];
  sprintf_P(b, PSTR("QQSP %u\n"), r);
  out(b);
}

// ---- M2017: delete a file ----

// Through FatFs, as the uploads: it also removes the long name's entries and keeps the card's free-space count,
// Marlin's own M30 does neither. The caller makes sure that no job is open.
// The path is followed entry by entry in Marlin's own view of the card. Each part goes to FatFs as its plain 8.3 name, or,
// when that has bytes outside ASCII (a Chinese Windows writes Big5), as its long name: FatFs reads the path as UTF-8, the
// same bytes could be another folder there (GPT R5 F21). In doubt nothing is deleted.
uint8_t qqs_file_delete(const char *path, const uint32_t * const id) {
  char full[460];                              // "0:" + "/" + name ...
  uint16_t k = 2;
  if (path[0] != '/') return 5;
  if (!card.isMounted()) card.mount();
  if (!card.isMounted()) return 4;
  strcpy(full, "0:");
  dir_t p;
  {
    MediaFile dir;
    if (!CardReader::qqs_open_dir(dir, "")) return 4;
    for (bool last = false; !last;) {
      char seg[13], dos[13];
      uint8_t n = 0;
      for (path++; *path && *path != '/'; path++) { if (n >= 12) return 5; seg[n++] = *path; }
      seg[n] = '\0';
      if (!n) return 5;
      last = !*path;
      if (k + 1 + NAME_MAX > sizeof(full)) return 8;
      full[k++] = '/';
      char * const name = full + k;
      do {                                     // folders and G-code files only, like the lists. Exact: not strcasecmp,
        if (!CardReader::qqs_next(dir, p, name, NAME_MAX)) return 3;   // the second byte of Big5 can be a letter
        CardReader::qqs_83(dos, p);
      } while (last == !!DIR_IS_SUBDIR(&p) || strcmp(dos, seg));
      if (last && id) {
        uint32_t h = 0x811C9DC5UL;
        for (const char *c = name; *c; c++) h = (h ^ uint8_t(*c)) * 0x01000193UL;
        for (uint8_t i = 0; i < 4; i++) h = (h ^ uint8_t(p.fileSize >> (8 * i))) * 0x01000193UL;
        if (h != *id) return 7;
      }
      if (!last) {                             // by its place in the folder
        MediaFile sub;
        if (!sub.open(&dir, uint16_t(dir.curPosition() / 32 - 1), O_READ) || !sub.isDir()) return 3;
        dir = sub;
        dir.rewind();
      }
      bool ascii = true;
      for (const char *c = dos; *c; c++) if (uint8_t(*c) > 0x7E) ascii = false;
      if (ascii) strcpy(name, dos);
      else {                                   // '?' = it has no long name, "…" = cut, not the whole name
        const size_t l = strlen(name);
        if (strchr(name, '?') || (l >= 3 && !strcmp_P(name + l - 3, PSTR("…")))) return 8;
      }
      k += strlen(name);
    }
  }
  wd_reset();
  uint8_t r = 6;
  if (!mks_wifi_sd_init()) {
    // FatFs has to see the very same file there
    FILINFO * const f = (FILINFO *)&fno;
    if (f_stat(full, f) == FR_OK) {
      if ((f->fattrib & AM_DIR) || f->fsize != p.fileSize || f->fdate != p.lastWriteDate || f->ftime != p.lastWriteTime) r = 8;
      else if (f_unlink(full) == FR_OK) r = 0;
    }
  }
  wd_reset();
  mks_wifi_sd_deinit();                        // mounts the card again
  if (!card.isMounted()) card.mount();
  return r;
}

static void file_delete(const char *arg) {
  char path[80];
  uint8_t r;
  const char * const i = strchr(arg, 'I');
  const uint32_t id = i ? strtoul(i + 1, nullptr, 16) : 0;
  if (!i || !unhex(arg, path, sizeof(path)) || path[0] != '/') r = 5;
  else if (printJobOngoing() || printingIsPaused() || card.isFileOpen()) r = 1;
  // home screen or file screens only (they notice the re-mount), nothing running or about to (a print just asked for)
  else if (qqs_wifi_idle_ctx || L.on || planner.has_blocks_queued() || queue.has_commands_queued() || !qqs::wifi_can_start()) r = 2;
  else r = qqs_file_delete(path, &id);
  char b[24];
  sprintf_P(b, PSTR("QQSD %u %08lX\n"), r, (unsigned long)id);
  out(b);
}

// ---- M2015: pause / resume / stop ----

static void ctl(const char *arg) {
  while (*arg == ' ') arg++;
  const uint8_t a = (*arg == 'A' || *arg == 'a') ? uint8_t(atoi(arg + 1)) : 0;
  char b[12];
  sprintf_P(b, PSTR("QQSC %u\n"), qqs::wifi_ctl(a));
  out(b);
}

// ---- M2016: wall clock from the module ----

static uint32_t clk_s, clk_ms;           // local Unix seconds at millis() == clk_ms; 0 = not set

static void set_clock(const char *arg) {
  while (*arg == ' ') arg++;
  if (*arg != 'T' && *arg != 't') return;
  const uint32_t t = strtoul(arg + 1, nullptr, 10);
  if (t < 1735689600UL) return;          // before 2025: the module has not synced
  clk_s = t; clk_ms = millis();
}

// FAT timestamp of now, 0 = no clock. Refreshed by every status query, so millis() never runs far.
uint32_t qqs_wifi_fattime() {
  if (!clk_s) return 0;
  const uint32_t t = clk_s + (millis() - clk_ms) / 1000;
  const uint32_t secs = t % 86400UL;
  // days since 1970-01-01 -> y/m/d (H. Hinnant's civil_from_days)
  const int32_t z = int32_t(t / 86400UL) + 719468;
  const int32_t era = z / 146097, doe = z - era * 146097;
  const int32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const int32_t mp = (5 * doy + 2) / 153;
  const uint32_t d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
  const uint32_t y = yoe + era * 400 + (m <= 2);
  if (y < 1980 || y > 2107) return 0;
  return ((y - 1980) << 25) | (m << 21) | (d << 16) | ((secs / 3600) << 11) | ((secs / 60 % 60) << 5) | (secs % 60 / 2);
}

// ---- dispatch ----

static bool is(const char *line, PGM_P cmd) {
  const size_t n = strlen_P(cmd);
  return !strncmp_P(line, cmd, n) && (line[n] == '\0' || line[n] == ' ' || line[n] == '\r');
}

bool qqs_wifi_direct(const char *line) {
  if (is(line, PSTR("M2012"))) {
    if (line[5] == ' ' && line[6] == 'H') qqs_wdiag.hs_req = line[7] == '2' ? 2 : 1;   // v3.4.5: a QQS1.12+ module (4 Mbps uploads); v3.4.7 "H2": see qqs_wifi_diag.h
    mks_m2012();
    return true;
  }
  if (is(line, PSTR("M2013"))) { list_start(line + 5); return true; }
  if (is(line, PSTR("M2014"))) { print_start(line + 5); return true; }
  if (is(line, PSTR("M2015"))) { ctl(line + 5); return true; }
  if (is(line, PSTR("M2017"))) { file_delete(line + 5); return true; }
  if (is(line, PSTR("M2016"))) { set_clock(line + 5); return true; }
  if (qqs_wifi_idle_ctx) {   // the module's own status queries, while the queue is stuck in a heat wait
    if (is(line, PSTR("M997"))) { mks_m997(); return true; }
    if (is(line, PSTR("M991"))) { mks_m991(); return true; }
    if (is(line, PSTR("M992"))) { mks_m992(); return true; }
    if (is(line, PSTR("M994"))) { mks_m994(); return true; }
    if (is(line, PSTR("M115"))) { mks_m115(); return true; }
    if (is(line, PSTR("M27")))  { mks_m27();  return true; }
  }
  return false;
}

void qqs_wifi_task() {
  static bool busy = false;
  if (busy || espf_busy()) return;
  busy = true;
  // Reading the module from idle() only in an SD print's heat wait: the module does not start uploads while
  // the board says it is printing (and mks_wifi_input refuses them then), and nothing else is reading it.
  if (wait_for_heatup && CardReader::isPrinting() && !mks_wifi_in_input()) {
    qqs_wifi_idle_ctx = true;
    for (uint16_t n = 0; n < 256 && MYSERIAL2.available() > 0; n++) mks_wifi_input(MYSERIAL2.read());
    qqs_wifi_idle_ctx = false;
  }
  list_pump();
  busy = false;
}

#endif // MKS_WIFI && QQS_UI
