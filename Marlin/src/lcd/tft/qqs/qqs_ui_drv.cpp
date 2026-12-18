/**
 * QQS-Pro v3.2.39 — motor direction test and the TMC / A4988 bin swap (George 2026-12-07).
 *
 * One source, two bins (release.sh: the A4988 one with -DQQS_DRIVER_A4988): pulse timing and the XYZ / E direction
 * stay compile-time, like FLSUN's two stock packages. The release puts Robin_mini.bin (TMC) in the card root and
 * QQSP_FW/ = LIST.TXT (version, size and CRC-32 of each bin), TMC.BIN, A4988.BIN.
 *
 * Power-up (qqs_settings.drv, after the language pick):
 *   confirmed for this bin        -> normal; the QQSP_FW folder is deleted if it is there
 *   confirmed for the other bin   -> copy the other bin to Robin_mini.bin, ask for a restart (no test: an update
 *                                    that flashed the default TMC bin on an A4988 machine)
 *   swapped, this is the new bin  -> test once more; up = confirmed, folder deleted
 *   not set / EEPROM unreadable   -> test
 * Test: towers move 10 mm in 3 s from mid-height, stopped at once by any tower switch. Up = this bin is right.
 * Down = copy the other bin and restart. Ten taps on the empty part of the page within 8 s = TMC, no test.
 * Until confirmed: no G28 and no tower move in the planner (qqs_drv_lock).
 */
#include "../../../inc/MarlinConfig.h"

#if ENABLED(QQS_UI)

#include "qqs_ui_priv.h"
#include "../tft.h"
#include "../touch.h"
#include "../../../module/planner.h"
#include "../../../module/stepper.h"
#include "../../../module/motion.h"
#include "../../../module/settings.h"
#include "../../../module/delta.h"
#if HAS_SOUND
  #include "../../../libs/buzzer.h"
#endif
#ifdef MKS_WIFI
  #include "../../../module/mks_wifi/mks_wifi_sd.h"
  #include "../../../libs/fatfs/ff.h"
  extern FIL upload_file;                        // mks_wifi_sd.cpp (free here: no upload while this runs)
#endif

bool qqs_drv_lock = true, qqs_drv_moving = false;

// The three carriages together by mm (unhomed: tower coordinates, no kinematics), length given for the feedrate
bool qqs_tower_test_move(const float mm, const feedRate_t fr) {
  abce_pos_t t = planner.get_axis_positions_mm();
  t.a += mm; t.b += mm; t.c += mm;
  PlannerHints h; h.millimeters = mm;
  return planner.buffer_segment(t OPTARG(HAS_DIST_MM_ARG, xyze_float_t({ 0, 0, mm, 0 })), fr, active_extruder, h);
}

#ifdef QQS_DRIVER_A4988
  #define QQS_DRV_NAME "A4988"
#else
  #define QQS_DRV_NAME "TMC2208/2209"
#endif

namespace qqs {

  uint8_t ee_error();   // qqs_ui_sys.cpp: EEPROM mismatch at boot (then nothing is saved without the user's say)

  static bool drv_save() { return !ee_error() && settings.save(); }   // v3.3.1: result, so the spare bins stay if not saved

  // =========================================================================
  // SD card: the QQSP_FW folder
  // =========================================================================

  #define PACK_DIR  "0:/QQSP_FW"
  #define PACK_LIST PACK_DIR "/LIST.TXT"
  static const char *pack_name(const uint8_t d) { return d == QQS_DRV_A4988 ? "A4988.BIN" : "TMC.BIN"; }
  static const char *drv_name(const uint8_t d)  { return d == QQS_DRV_A4988 ? "A4988" : "TMC2208/2209"; }

  enum : uint8_t { SW_OK = 0, SW_NOCARD, SW_NOPACK, SW_VERSION, SW_FILE, SW_CRC, SW_WRITE, SW_VERIFY };

  #ifdef MKS_WIFI

    static uint32_t crc32(uint32_t c, const uint8_t *p, uint32_t n) {
      c = ~c;
      while (n--) { c ^= *p++; for (uint8_t k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320UL & (0UL - (c & 1))); }
      return ~c;
    }

    static bool sd_open() {
      if (!card.isMounted()) { card.mount(); if (!card.isMounted()) return false; }   // no card: fail fast
      if (mks_wifi_sd_init() == FR_OK) return true;
      mks_wifi_sd_deinit();
      return false;
    }

    static bool fexists(const char *p) { FILINFO fi; return f_stat(p, &fi) == FR_OK; }

    // QQSP_FW/LIST.TXT: "QQSP v3.2.39" then "<NAME> <size> <crc32 hex>" lines
    static uint8_t pack_entry(const char *name, uint32_t &size, uint32_t &crc) {
      FIL f;
      if (f_open(&f, PACK_LIST, FA_READ) != FR_OK) return SW_NOPACK;
      char t[160]; UINT br = 0;
      f_read(&f, t, sizeof(t) - 1, &br); f_close(&f);
      t[br] = 0;
      char *line = strtok(t, "\r\n");
      if (!line || strcmp(line, "QQSP " QQS_FW_VERSION)) return SW_VERSION;
      const uint8_t nl = strlen(name);
      while ((line = strtok(nullptr, "\r\n"))) {                 // no sscanf: it would pull in ~10 KB of library
        if (strncmp(line, name, nl) || line[nl] != ' ') continue;
        char *e;
        size = strtoul(line + nl + 1, &e, 10);
        crc = strtoul(e, nullptr, 16);
        return SW_OK;
      }
      return SW_FILE;
    }

    // Copy QQSP_FW/<bin of d> to Robin_mini.bin for the bootloader: CRC of the source against LIST.TXT while copying
    // to a temporary name, read back, then rename. ROBIN_MINI.CUR (the copy the bootloader leaves) is deleted first.
    static uint8_t swap_to(const uint8_t d) {
      if (!sd_open()) return SW_NOCARD;
      uint8_t r = SW_OK;
      uint32_t size = 0, crc = 0;
      char src[32]; strcpy(src, PACK_DIR "/"); strcat(src, pack_name(d));
      #define TMPBIN "0:/QQSPNEW.BIN"
      uint8_t * const buf = (uint8_t *)shared_mem;
      constexpr uint16_t CH = 4096;
      static_assert(SHARED_MEM_SIZE >= CH, "shared_mem");
      FILINFO fi;
      do {
        if (!fexists(PACK_LIST)) { r = SW_NOPACK; break; }
        if ((r = pack_entry(pack_name(d), size, crc))) break;
        if (f_stat(src, &fi) != FR_OK || fi.fsize != size) { r = SW_FILE; break; }
        f_unlink("0:/ROBIN_MINI.CUR");
        f_unlink(TMPBIN);
        FIL in;
        if (f_open(&in, src, FA_READ) != FR_OK) { r = SW_FILE; break; }
        if (f_open(&upload_file, TMPBIN, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) { f_close(&in); r = SW_WRITE; break; }
        uint32_t c = 0, left = size;
        while (left && !r) {
          UINT br = 0, bw = 0;
          const UINT n = left < CH ? left : CH;
          if (f_read(&in, buf, n, &br) != FR_OK || br != n) r = SW_FILE;
          else { c = crc32(c, buf, n); if (f_write(&upload_file, buf, n, &bw) != FR_OK || bw != n) r = SW_WRITE; }
          left -= n;
          hal.watchdog_refresh();
        }
        f_close(&in);
        if (f_close(&upload_file) != FR_OK && !r) r = SW_WRITE;
        if (!r && c != crc) r = SW_CRC;
        if (!r) {                                    // read back what was written
          if (f_open(&in, TMPBIN, FA_READ) != FR_OK) r = SW_VERIFY;
          else {
            uint32_t c2 = 0; left = size;
            while (left) {
              UINT br = 0; const UINT n = left < CH ? left : CH;
              if (f_read(&in, buf, n, &br) != FR_OK || br != n) break;
              c2 = crc32(c2, buf, n); left -= n;
              hal.watchdog_refresh();
            }
            f_close(&in);
            if (left || c2 != crc) r = SW_VERIFY;
          }
        }
        if (r) { f_unlink(TMPBIN); break; }
        f_unlink("0:/Robin_mini.bin");
        if (f_rename(TMPBIN, "0:/Robin_mini.bin") != FR_OK) { f_unlink(TMPBIN); r = SW_WRITE; }
      } while (0);
      mks_wifi_sd_deinit();
      return r;
    }

    // Only our own files, then the folder (left alone if the user put something else in it)
    static void pack_delete() {
      if (!sd_open()) return;
      if (fexists(PACK_DIR)) {
        f_unlink(PACK_LIST); f_unlink(PACK_DIR "/TMC.BIN"); f_unlink(PACK_DIR "/A4988.BIN");
        f_unlink(PACK_DIR);
      }
      mks_wifi_sd_deinit();
    }

    static bool root_bin_waiting() {               // a swapped bin the bootloader has not taken yet
      if (!sd_open()) return false;
      const bool b = fexists("0:/Robin_mini.bin");
      mks_wifi_sd_deinit();
      return b;
    }

  #else
    static uint8_t swap_to(const uint8_t) { return SW_NOCARD; }
    static void pack_delete() {}
    static bool root_bin_waiting() { return false; }
  #endif

  // =========================================================================
  // Result of a swap: restart, or what is wrong with the card
  // =========================================================================

  static uint8_t sw_target, sw_err;
  static bool sw_waiting;                          // the bin was prepared before, but this power-up did not flash it

  static void sw_reboot() { hal.reboot(); }       // full reset: the MKS bootloader looks at the card (like M997)
  static void sw_retry();

  static uint8_t swap_req;                         // 0 none, else the driver to copy (drv_poll)
  static void draw_busy();

  static void swap_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 60000)) return;
    touch.clear();
    canvas(0, 0, TFT_WIDTH, HEADER_H, C_BAR);
    text_c(0, (HEADER_H - F_M.height) / 2, TFT_WIDTH, F_M, C_TEXT, C_BAR, TR("馬達方向", "Motor Direction"));
    if (swap_req) { draw_busy(); return; }
    canvas(0, HEADER_H, TFT_WIDTH, 146, C_BG);
    if (sw_err == SW_OK) {
      text_c(0, 16, TFT_WIDTH, F_L, C_OK, C_BG, sw_target == QQS_DRV_A4988 ? TR("已準備好 A4988 版", "A4988 firmware ready")
                                                                            : TR("已準備好 TMC 版", "TMC firmware ready"));   // drawn with F_L
      text_c(0, 58, TFT_WIDTH, F_M, C_TEXT, C_BG, sw_waiting ? TR("新韌體還沒寫入：請關機再開機", "Not flashed yet: power off, then on")
                                                             : TR("請重新開機，開機時會寫入新韌體", "Restart: it is flashed at power-up"));
      text_c(0, 88, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("開機後會再測一次方向", "The direction is tested once more"));
      Btn b; b.icon = &qqs_i18_restore; b.label = TR("重新開機", "Restart"); b.fg = C_ACCENT; b.border = C_ACCENT;
      button(4, 180, 312, 56, b, sw_reboot);
      return;
    }
    static const char * const why_zh[] = { "", "讀不到 SD 卡", "SD 卡上沒有韌體資料夾 QQSP_FW", "韌體資料夾的版本不同",
                                           "韌體資料夾裡的檔案不完整", "韌體檔案損壞（檢查碼不對）", "寫入 SD 卡失敗", "寫入後比對不符" };
    static const char * const why_en[] = { "", "No SD card", "No QQSP_FW folder on the card", "QQSP_FW is another version",
                                           "A file is missing in QQSP_FW", "Firmware file damaged (CRC)", "Writing the card failed", "Read-back mismatch" };
    text_c(0, 10, TFT_WIDTH, F_M, C_WARN, C_BG, sw_target == QQS_DRV_A4988 ? TR("要換成 A4988 版韌體", "Needs the A4988 firmware")
                                                                           : TR("要換成 TMC 版韌體", "Needs the TMC firmware"));
    text_c(0, 40, TFT_WIDTH, F_M, C_TEXT, C_BG, TR(why_zh[sw_err], why_en[sw_err]));
    text_c(0, 74, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("把整個韌體資料夾放到 SD 卡上，", "Copy the whole release folder to the card,"));
    text_c(0, 92, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("再按「再試一次」", "then tap Retry"));
    Btn b; b.icon = &qqs_i18_refresh; b.label = TR("再試一次", "Retry"); b.fg = C_ACCENT; b.border = C_ACCENT;
    button(4, 180, 312, 56, b, sw_retry);
  }

  static void draw_busy() {
    canvas(0, HEADER_H, TFT_WIDTH, TFT_HEIGHT - HEADER_H, C_BG);
    text_c(0, 60, TFT_WIDTH, F_L, C_TEXT, C_BG, TR("準備韌體中…", "Preparing firmware..."));
  }

  // The copy blocks for a few seconds: draw the busy text first, do the copy on a later idle (drv_poll)
  static millis_t swap_at;
  static void start_swap(const uint8_t d) {
    sw_target = d; sw_waiting = false;
    swap_req = d; swap_at = millis() + 300;      // the busy text gets drawn first
    ui.goto_screen(swap_screen);
    ui.defer_status_screen();
  }
  static void sw_retry() { start_swap(sw_target); }

  // =========================================================================
  // The test page
  // =========================================================================

  enum : uint8_t { P_READY, P_MOVING, P_ASK, P_HIT, P_OTHER, P_STILL };
  static uint8_t ph, hit_tower, hit_cnt;
  static bool verify, can_back, dirty, stopping;   // stopping: quickstop_stepper() runs idle() -> drv_poll()
  static millis_t move_t0;
  static uint8_t taps; static millis_t tap_t0;

  static uint8_t switches() { uint8_t m = 0; LOOP_L_N(i, 3) if (qqs_tower_at_switch(i)) SBI(m, i); return m; }   // ~24 ms
  static uint8_t switches_now() { uint8_t m = 0; LOOP_L_N(i, 3) if (qqs_tower_pin(i)) SBI(m, i); return m; }

  static void set_ph(const uint8_t p) { ph = p; dirty = true; redraw(); }

  static void confirm_this() {
    qqs_settings.drv = QQS_DRV_THIS;
    if (drv_save()) pack_delete();               // v3.3.1: not saved -> asked again at boot, keep both bins
    qqs_drv_lock = false;
    ui.set_status(TR("馬達方向已確認", "Motor direction confirmed"));
    if (can_back) go_info(); else ui.return_to_status();
  }

  static void use_other() {                        // went down: the other bin is the right one
    const uint8_t o = QQS_DRV_THIS == QQS_DRV_TMC ? QQS_DRV_A4988 : QQS_DRV_TMC;
    qqs_settings.drv = o | QQS_DRV_VERIFY;
    qqs_drv_lock = true;
    drv_save();
    start_swap(o);
  }

  static void a_up()    { confirm_this(); }
  static void a_down()  { if (verify) set_ph(P_STILL); else use_other(); }
  static void a_other() { set_ph(P_OTHER); }
  static void again()   { set_ph(P_READY); }

  static void end_move(const uint8_t p) {
    qqs_drv_moving = false;
    stepper.disable_all_steppers();                // free again to be pushed by hand
    set_all_unhomed();
    sync_plan_position();
    set_ph(p);
  }

  static void test_go() {
    if (planner.busy() || switches()) { dirty = true; redraw(); return; }
    constexpr float MM = 10, SEC = 3;
    qqs_drv_moving = true;
    if (!qqs_tower_test_move(MM, MM / SEC)) { qqs_drv_moving = false; return; }
    hit_cnt = 0; move_t0 = millis();
    set_ph(P_MOVING);
  }
  static void stop_now(const uint8_t p) {
    if (stopping) return;
    stopping = true;
    quickstop_stepper();
    end_move(p);
    stopping = false;
  }
  static void test_stop() { stop_now(P_ASK); }

  // Hidden: ten taps on the empty part of the page = TMC without the test (George's own way in)
  static void tap() {
    const millis_t now = millis();
    if (!taps || now - tap_t0 > 8000) { taps = 0; tap_t0 = now; }
    if (++taps < 10) return;
    taps = 0;
    TERN_(HAS_SOUND, BUZZ(500, 2400));
    if (QQS_DRV_THIS == QQS_DRV_TMC) { confirm_this(); return; }
    qqs_settings.drv = QQS_DRV_TMC; qqs_drv_lock = true; drv_save();
    start_swap(QQS_DRV_TMC);
  }

  static void drv_back() { go_info(); }

  static void drv_screen() {
    static millis_t next_ms = 0;
    static uint8_t drawn = 0xFF;
    ui.defer_status_screen();
    if (!live(next_ms, 250)) return;
    const uint8_t sw = ph == P_READY ? switches_now() : 0;
    const uint8_t sig = uint8_t(ph << 3) | sw;
    if (sig == drawn && !dirty) return;
    drawn = sig; dirty = false;
    touch.clear();
    if (can_back && ph != P_MOVING) header(TR("馬達方向測試", "Motor Direction Test"), drv_back);
    else {
      canvas(0, 0, TFT_WIDTH, HEADER_H, C_BAR);
      text_c(0, (HEADER_H - F_M.height) / 2, TFT_WIDTH, F_M, C_TEXT, C_BAR, TR("馬達方向測試", "Motor Direction Test"));
    }
    canvas(0, HEADER_H, TFT_WIDTH, 146, C_BG);
    text_c(0, 6, TFT_WIDTH, F_S, C_MUTED, C_BG, verify ? TR("這個韌體：" QQS_DRV_NAME "（換過，再確認一次）", "This firmware: " QQS_DRV_NAME " (swapped, check again)")
                                                     : TR("這個韌體：" QQS_DRV_NAME, "This firmware: " QQS_DRV_NAME));
    bool area = true;
    switch (ph) {
      case P_READY: {
        text(12, 32, F_M, C_TEXT, C_BG, TR("1. 用手把噴頭推到一半高度", "1. Push the nozzle to mid-height"));
        text(12, 58, F_M, C_TEXT, C_BG, TR("2. 按「測試」：三塔一起移動 10 mm", "2. Tap Test: towers move 10 mm"));
        text(28, 82, F_S, C_MUTED, C_BG, TR("3 秒完成；碰到限位開關會馬上停", "takes 3 s; stops at once on a switch"));
        if (sw) {
          char v[64];
          sprintf_P(v, TR("%c 塔開關是按下的，先往下推一點", "%c switch is pressed: push it down a bit"), 'X' + (TEST(sw, 0) ? 0 : TEST(sw, 1) ? 1 : 2)); // drawn with F_M
          text_c(0, 112, TFT_WIDTH, F_M, C_WARN, C_BG, v);
        }
        Btn b; b.icon = &qqs_i18_player_play; b.label = TR("測試", "Test"); b.fg = C_ACCENT; b.border = C_ACCENT; b.enabled = !sw;
        button(4, 180, 312, 56, b, test_go);
      } break;
      case P_MOVING: {
        area = false;
        text_c(0, 40, TFT_WIDTH, F_L, C_TEXT, C_BG, TR("移動中…", "Moving..."));
        text_c(0, 84, TFT_WIDTH, F_M, C_MUTED, C_BG, TR("看噴頭往上還是往下", "Watch: up or down?"));
        Btn b; b.icon = &qqs_i18_x; b.label = TR("停止", "Stop"); b.fg = C_STOP; b.border = C_STOP; b.bg = C_STOPBG;
        button(4, 180, 312, 56, b, test_stop);
      } break;
      case P_ASK: {
        text_c(0, 44, TFT_WIDTH, F_L, C_TEXT, C_BG, TR("噴頭往上了嗎？", "Did the nozzle go up?"));
        Btn u; u.icon = &qqs_i18_arrow_up;   u.label = TR("往上", "Up");   u.fg = C_OK; u.border = C_OK; button(4, 150, 100, 86, u, a_up);
        Btn d; d.icon = &qqs_i18_arrow_down; d.label = TR("往下", "Down"); button(110, 150, 100, 86, d, a_down);
        Btn o; o.label = TR("都不是", "Other"); o.sub = TR("沒動／不同", "none / mixed"); button(216, 150, 100, 86, o, a_other);
      } break;
      case P_HIT: {
        char v[64];
        sprintf_P(v, TR("%c 塔碰到限位開關，已停止", "%c tower hit its switch: stopped"), 'X' + hit_tower); // drawn with F_M
        text_c(0, 40, TFT_WIDTH, F_M, C_WARN, C_BG, v);
        text_c(0, 72, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("把噴頭推回一半高度再測一次", "Push it back to mid-height and test again"));
      } break;
      case P_OTHER:
        text_c(0, 34, TFT_WIDTH, F_M, C_WARN, C_BG, TR("沒動：檢查馬達接線", "None: check the motor wiring"));
        text_c(0, 62, TFT_WIDTH, F_M, C_WARN, C_BG, TR("三塔不同：有一塔接法不同", "Mixed: one tower is wired differently"));
        text_c(0, 94, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("三塔的馬達模組要相同，插好再測", "All driver modules must match"));
        break;
      case P_STILL:
        text_c(0, 34, TFT_WIDTH, F_M, C_WARN, C_BG, TR("換過韌體還是往下", "Still down after the swap"));
        text_c(0, 66, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("多半是馬達線反接，檢查接線再測", "Likely reversed motor plugs: check wiring"));
        break;
    }
    if (ph == P_HIT || ph == P_OTHER || ph == P_STILL) {
      Btn b; b.icon = &qqs_i18_refresh; b.label = TR("再測一次", "Test Again"); b.fg = C_ACCENT; b.border = C_ACCENT;
      button(4, 180, 312, 56, b, again);
    }
    if (area) touch.add_control(BUTTON, 0, HEADER_H + 2, TFT_WIDTH, 112, (intptr_t)tap);   // after the buttons: they win
  }

  static void open_test(const bool back) {
    verify = qqs_settings.drv & QQS_DRV_VERIFY;
    can_back = back; ph = P_READY; taps = 0; dirty = true;
    ui.goto_screen(drv_screen);
    redraw();
  }

  void go_drv_test() { if (!qqs::job_active() && !busy_refuse()) open_test(true); }   // info page row

  // Once, from sys_poll, after the language. true: a screen was opened.
  bool drv_boot() {
    const uint8_t d = qqs_settings.drv & 3;
    const bool v = qqs_settings.drv & QQS_DRV_VERIFY;
    if (d == QQS_DRV_THIS && !v) { qqs_drv_lock = false; pack_delete(); return false; }
    if (d == QQS_DRV_THIS) { open_test(false); return true; }           // swapped: check once more
    if (d != QQS_DRV_NONE) {                                             // the other bin is the right one
      if (v && root_bin_waiting()) { sw_target = d; sw_err = SW_OK; sw_waiting = true; ui.goto_screen(swap_screen); return true; }
      start_swap(d);
      return true;
    }
    open_test(false);
    return true;
  }

  // Every idle (sys_poll): the switches during the test move, and the deferred copy
  void drv_poll() {
    static bool first = true;                      // confirmed: unlock at once, not only once the status screen shows
    if (first) { first = false; if (qqs_settings.drv == QQS_DRV_THIS) qqs_drv_lock = false; }   // (power-loss resume homes)
    if (swap_req && ELAPSED(millis(), swap_at)) {
      const uint8_t d = swap_req; swap_req = 0;
      sw_err = swap_to(d);
      if (sw_err == SW_OK) TERN_(HAS_SOUND, BUZZ(500, 2400));
      redraw();
    }
    if (stopping || ph != P_MOVING || ui.currentScreen != drv_screen) return;
    uint8_t m = 0;
    LOOP_L_N(i, 3) if (qqs_tower_pin(i)) SBI(m, i);
    if (m) {
      if (++hit_cnt >= 2) {                        // two reads in a row: not a glitch
        hit_tower = TEST(m, 0) ? 0 : TEST(m, 1) ? 1 : 2;
        stop_now(P_HIT);
      }
      return;
    }
    hit_cnt = 0;
    if (!planner.busy() && millis() - move_t0 > 200) end_move(P_ASK);
    else if (millis() - move_t0 > 6000) test_stop();
  }

} // namespace qqs

#endif // QQS_UI
