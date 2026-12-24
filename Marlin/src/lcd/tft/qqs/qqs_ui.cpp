/**
 * QQS-Pro v3 UI — screens (v3.0: boot, idle home, printing, value editors, stop confirm).
 *
 * Every Chinese string used here is collected by qqs_tools/gen_assets.py, which bakes
 * just those glyphs into qqs_assets.cpp. Re-run it after adding or changing text.
 * Lines that draw with F_L / F_XL must keep that token on the same line as the literal.
 */
#include "../../../inc/MarlinConfig.h"

#if ENABLED(QQS_UI)

#include "qqs_ui.h"
#include "qqs_draw.h"
#include "qqs_ui_priv.h"
#include "qqs_tools.h"
#include "qqs_settings.h"
#include "qqs_wifi_diag.h"
#ifdef MKS_WIFI
  #include "../../../module/mks_wifi/qqs_wifi_web.h"
#endif
#include "../tft.h"
#include "../touch.h"
#include "../../marlinui.h"
#include "../../menu/menu.h"
#include "../../../MarlinCore.h"
#include "../../../module/temperature.h"
#include "../../../module/planner.h"
#include "../../../module/motion.h"
#include "../../../module/printcounter.h"
#include "../../../gcode/queue.h"
#include "../../../sd/cardreader.h"
#include "../../../libs/duration_t.h"

#include "../../../module/settings.h"
#include "../../../module/delta.h"
#include "qqs_motion.h"
#include "qqs_anim_data.h"

#if ENABLED(BABYSTEPPING)
  #include "../../../feature/babystep.h"
#endif
#if ENABLED(ADVANCED_PAUSE_FEATURE)
  #include "../../../feature/pause.h"
#endif
#ifdef MKS_WIFI
  extern uint8_t mks_wifi_ip[4];
  extern uint8_t mks_wifi_net_state;
#endif


// ---------------------------------------------------------------------------
// Settings stored in EEPROM
// ---------------------------------------------------------------------------
qqs_settings_t qqs_settings;
uint32_t qqs_sel_size = 0;   // set by CardReader::selectByIndex

void qqs_settings_reset() {
  const uint8_t drv = qqs_settings.drv;       // v3.2.39: a reset keeps the confirmed driver (RAM is 0 at power-up)
  memset(&qqs_settings, 0, sizeof(qqs_settings));
  qqs_settings.drv = drv;
  qqs_settings.layer_offset        = 0.10f;   // v2.2: H 355.72 calibrated, printed at 355.62
  qqs_settings.test_count          = 5;
  qqs_settings.soak_minutes        = 0;
  qqs_settings.one_way_approach    = 1;
  qqs_settings.show_remeasure_diff = 1;
}

extern uint8_t qqs_reset_cause;
uint32_t qqs_stack_free();

namespace qqs {

  #define PREHEAT_NOZZLE 140
  #define PREHEAT_BED     70

  static float bs_total = 0;          // Z babystep sum for the running job
  static bool  job_was_running = false;
  static bool  stopping = false;      // stop confirmed, waiting for the job to end


  // For screens with live values / background logic. Marlin only calls a screen handler while
  // lcdDrawUpdate != NONE, and clears REDRAW_NOW after the handler returns, so a handler must
  // keep itself alive (CALL_NO_REDRAW) and ask for its periodic redraw with CALL_REDRAW_NEXT.
  // Returns whether this call should draw.
  bool live(millis_t &next_ms, const uint16_t period) {
    const bool draw = ui.should_draw();
    const millis_t now = millis();
    const bool tick = ELAPSED(now, next_ms);
    if (tick) next_ms = now + period;
    ui.refresh(tick ? LCDVIEW_CALL_REDRAW_NEXT : LCDVIEW_CALL_NO_REDRAW);
    return draw;
  }
  static void go_home_screen() { ui.return_to_status(); }

  // Inject G-code from the UI. Only one injected batch at a time (it shares Marlin's 64-byte buffer).
  bool busy_refuse() {
    if (!(queue.injected_commands_P || queue.injected_commands[0]
          || queue.has_commands_queued() || planner.has_blocks_queued())) return false;
    ui.set_status(TR("忙碌中，請稍候", "Busy, please wait"));
    redraw();
    return true;
  }

  bool run(const char *g) {
    if (queue.injected_commands_P || queue.injected_commands[0]) {
      ui.set_status(TR("忙碌中，請稍候", "Busy, please wait"));
      redraw();
      return false;
    }
    queue.inject(g);
    return true;
  }

  // "12.34" / "-0.50" without printf float support
  char *f2(char *o, const float v) {   // o: at least 16 bytes
    long h = lroundf(v * 100.0f);
    const bool neg = h < 0;
    if (neg) h = -h;
    sprintf_P(o, neg ? PSTR("-%ld.%02ld") : PSTR("%ld.%02ld"), h / 100, h % 100);
    return o;
  }

  // =========================================================================
  // Boot screen
  // =========================================================================

  void boot_screen() {
    tft.queue.reset();
    tft.fill(0, 0, TFT_WIDTH, TFT_HEIGHT, C_BG);

    const int16_t gx = TFT_WIDTH - qqs_boot_girl.w - 8, gy = 8;
    const int16_t fx = 10, fy = gy + (qqs_boot_girl.h - qqs_boot_flsun.h) / 2;

    canvas(0, 0, TFT_WIDTH, gy + qqs_boot_girl.h + 2, C_BG);
    bitmap(fx, fy, qqs_boot_flsun, QRGB(0xEB, 0xEB, 0xEB), C_BG);
    bitmap(gx, gy, qqs_boot_girl, C_ACCENT, C_BG);
    const int16_t cx = (fx + qqs_boot_flsun.w + gx) / 2, cy = fy + qqs_boot_flsun.h / 2;
    for (int8_t i = -4; i <= 4; i++) {          // small "x"
      fill(cx + i, cy + i, 2, 2, C_MUTED);
      fill(cx + i, cy - i, 2, 2, C_MUTED);
    }

    canvas(0, gy + qqs_boot_girl.h + 2, TFT_WIDTH, 24, C_BG);
    text_c(0, 2, TFT_WIDTH, F_M, C_TEXT, C_BG, "QQS-Pro  ·  Marlin " QQS_FW_VERSION);

    boot_progress(0, TR("啟動中…", "Starting…"));
    tft.queue.sync();
  }

  void boot_progress(uint8_t percent, const char *msg) {
    const int16_t y = TFT_HEIGHT - 52;
    canvas(60, y, 200, 6, C_BG);
    fill(0, 0, 200, 6, QRGB(0x33, 0x33, 0x33));
    if (percent) fill(0, 0, 2 * _MIN(percent, 100), 6, C_ACCENT);
    canvas(0, y + 14, TFT_WIDTH, F_S.height + 2, C_BG);
    text_c(0, 0, TFT_WIDTH, F_S, C_MUTED, C_BG, msg);
  }

  void boot_finish(uint32_t ms_left) {
    for (uint8_t p = 10; p <= 100; p += 10) {
      boot_progress(p, p < 100 ? TR("啟動中…", "Starting…") : TR("完成", "Done"));
      tft.queue.sync();
      safe_delay(ms_left / 10);
    }
  }

  // =========================================================================
  // Generic value editor (temperature, fan, speed, flow)
  // =========================================================================

  struct Editor {
    const char *title, *title_en;   // v3.2.29 i18n: both, picked when drawn (these are static)
    const char *unit;            // "°" or "%"
    int16_t vmin, vmax;
    int16_t quick[5];
    bool show_current;           // temperatures: show the measured value
    int16_t (*get)();
    void (*set)(int16_t);
    int16_t (*current)();
  };

  static const Editor *ed = nullptr;

  static void ed_apply(int16_t v) {
    LIMIT(v, ed->vmin, ed->vmax);
    ed->set(v);
    redraw();
  }
  static void ed_m10() { ed_apply(ed->get() - 10); }
  static void ed_m1()  { ed_apply(ed->get() - 1); }
  static void ed_p1()  { ed_apply(ed->get() + 1); }
  static void ed_p10() { ed_apply(ed->get() + 10); }
  static void ed_q0()  { ed_apply(ed->quick[0]); }
  static void ed_q1()  { ed_apply(ed->quick[1]); }
  static void ed_q2()  { ed_apply(ed->quick[2]); }
  static void ed_q3()  { ed_apply(ed->quick[3]); }
  static void ed_q4()  { ed_apply(ed->quick[4]); }
  static void ed_back() { ui.return_to_status(); }

  static void editor_screen() {
    static millis_t next_ms = 0;
    if (!live(next_ms, ed->show_current ? 1000 : 60000)) return;

    touch.clear();
    header(TR(ed->title, ed->title_en), ed_back);

    // Value
    const int16_t v = ed->get();
    canvas(0, HEADER_H, TFT_WIDTH, 74, C_BG);
    char buf[16];
    if (v == 0 && ed->show_current) strcpy(buf, TR("關", "Off"));
    else sprintf_P(buf, PSTR("%d%s"), v, ed->unit);
    const bool big_off = (v == 0 && ed->show_current);
    if (big_off) text_c(0, 10, TFT_WIDTH, F_L, C_MUTED, C_BG, buf);
    else         text_c(0, 4, TFT_WIDTH, F_XL, C_TEXT, C_BG, buf);
    if (ed->show_current) {
      char cur[24];
      sprintf_P(cur, TR("目前 %d°", "Now %d°"), ed->current());
      text_c(0, 54, TFT_WIDTH, F_S, C_MUTED, C_BG, cur);
    }

    // Adjust row
    static const char * const adj[4] = { "−10", "−1", "+1", "+10" };
    static const screenFunc_t adj_cb[4] = { ed_m10, ed_m1, ed_p1, ed_p10 };
    for (uint8_t i = 0; i < 4; i++) {
      Btn b; b.label = adj[i]; b.font = &F_L;
      button(4 + i * 79, 110, 75, 52, b, adj_cb[i]);
    }

    // Quick picks
    static const screenFunc_t q_cb[5] = { ed_q0, ed_q1, ed_q2, ed_q3, ed_q4 };
    for (uint8_t i = 0; i < 5; i++) {
      const int16_t q = ed->quick[i];
      char qb[12];
      if (q == 0 && ed->show_current) strcpy(qb, TR("關", "Off"));
      else sprintf_P(qb, PSTR("%d%s"), q, ed->unit);
      Btn b; b.label = qb;
      if (q == v) { b.border = C_ACCENT; b.fg = C_ACCENT; }
      button(4 + i * 63, 168, 60, 66, b, q_cb[i]);
    }
  }

  static int16_t get_noz() { return thermalManager.degTargetHotend(0); }
  static void    set_noz(int16_t v) { thermalManager.setTargetHotend(v, 0); if (v) thermalManager.start_watching_hotend(0); }
  static int16_t cur_noz() { return thermalManager.wholeDegHotend(0); }
  static int16_t get_bed() { return thermalManager.degTargetBed(); }
  static void    set_bed(int16_t v) { thermalManager.setTargetBed(v); if (v) thermalManager.start_watching_bed(); }
  static int16_t cur_bed() { return thermalManager.wholeDegBed(); }
  static int16_t get_fan() { return (thermalManager.fan_speed[0] * 100 + 127) / 255; }
  static void    set_fan(int16_t v) { thermalManager.set_fan_speed(0, (v * 255 + 50) / 100); }
  static int16_t get_spd() { return feedrate_percentage; }
  static void    set_spd(int16_t v) { feedrate_percentage = v; }
  static int16_t get_flw() { return planner.flow_percentage[0]; }
  static void    set_flw(int16_t v) { planner.set_flow(0, v); }

  static const Editor ed_nozzle = { "噴頭溫度", "Hotend temp", "°", 0, HEATER_0_MAXTEMP - (HOTEND_OVERSHOOT), { 0, 140, 200, 220, 240 }, true,  get_noz, set_noz, cur_noz };
  static const Editor ed_bedt   = { "熱床溫度", "Bed temp", "°", 0, BED_MAX_TARGET,                          { 0, 50, 60, 70, 80 },     true,  get_bed, set_bed, cur_bed };
  static const Editor ed_fan    = { "風扇", "Fan",     "%", 0, 100,                                     { 0, 30, 50, 75, 100 },    false, get_fan, set_fan, nullptr };
  static const Editor ed_speed  = { "列印速度", "Print speed", "%", 10, 300,                                    { 50, 75, 100, 125, 150 }, false, get_spd, set_spd, nullptr };
  static const Editor ed_flow   = { "擠出流量", "Flow", "%", 50, 200,                                    { 90, 95, 100, 105, 110 }, false, get_flw, set_flw, nullptr };

  static void open_editor(const Editor &e) { ed = &e; ui.goto_screen(editor_screen); }
  static void go_nozzle() { open_editor(ed_nozzle); }
  static void go_bed()    { open_editor(ed_bedt); }
  static void go_fan()    { open_editor(ed_fan); }
  static void go_speed()  { open_editor(ed_speed); }
  static void go_flow()   { open_editor(ed_flow); }

  // =========================================================================
  // Stop confirmation
  // =========================================================================

  static void stop_cancel() { ui.return_to_status(); }
  static void stop_confirm() {
    stopping = true;
    TERN_(ADVANCED_PAUSE_FEATURE, qqs_pause_forget());
    ui.abort_print();             // EVENT_GCODE_SD_ABORT: lift, centre, G28
    ui.set_status(TR("停止中…抬起後歸零", "Stopping… lift, center, home"));
    ui.return_to_status();
  }

  static void stop_screen() {
    if (!ui.should_draw()) return;
    touch.clear();
    header(TR("停止列印", "Stop Print"), stop_cancel);
    canvas(0, HEADER_H, TFT_WIDTH, 110, C_BG);
    text_c(0, 14, TFT_WIDTH, F_L, C_TEXT, C_BG, TR("停止列印？", "Stop this print?"));
    text_c(0, 52, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("抬起、置中後歸零。", "Lifts, centers, then homes."));
    text_c(0, 72, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("這次列印無法再繼續。", "This print cannot be resumed."));

    Btn c; c.icon = &qqs_i28_x; c.label = TR("取消", "Cancel");
    button(4, 150, 154, 84, c, stop_cancel);
    Btn s; s.icon = &qqs_i28_player_stop; s.label = TR("確定停止", "Stop"); s.fg = C_STOP; s.border = C_STOP; s.bg = C_STOPBG;
    button(162, 150, 154, 84, s, stop_confirm);
  }

  static void go_stop() { if (!stopping) ui.goto_screen(stop_screen); }


  // =========================================================================
  // File browser (replaces Marlin's media menu)
  // =========================================================================

  #define FB_ROWS   5
  #define FB_ROW_H  40
  #define FB_PITCH  41
  #define FB_LIST_W 260
  #define FB_NAME_MAX 64

  static uint16_t fb_page = 0;
  static uint8_t fb_depth = 0;                 // folders below the root (CardReader keeps its own private)
  static uint16_t fb_count = 0;
  static char fb_dirname[4][24];               // titles of the folders we walked into (by depth)
  static char fb_dos[13];  // 8.3 name of the file waiting for confirmation
  static char fb_name[FB_NAME_MAX];            // its display name
  static uint32_t fb_size = 0;
  static bool fc_ask = false;                  // confirmation page: the "delete?" box is up
  static const char *fc_note = nullptr;        //                    why it was not deleted

  // v3.4.5: newest first by the files' modified time (folders on top). The FAT keeps directory order,
  // which is copy order or reused slots, not time. The newest 150 of the whole folder come first (the
  // same 150 the web page shows), then any others in folder order. fb_ord maps a list row to Marlin's
  // file index; fb_in marks the indexes already listed in fb_ord.
  #define FB_SORT_MAX 150
  static uint8_t fb_ord[FB_SORT_MAX], fb_in[32];
  static uint16_t fb_sorted = 0, fb_sorted_of = 0xFFFF;   // entries in fb_ord / file count they were sorted for
  static bool fb_dirty = true;                             // folder changed or card re-read
  // v3.4.7 (GPT R4 F15): every mount (an upload ends with one) puts CardReader back in the root folder. fb_dos is a
  // name inside the folder it was picked in: after a mount it could be another file of the same name in the root.
  static uint8_t fb_mounts = 0;                            // card.qqs_mounts the list and fb_dos belong to
  static bool fb_stale() { return fb_mounts != card.qqs_mounts || !card.isMounted(); }
  static void fb_sort(const uint16_t count) {
    uint32_t k[FB_SORT_MAX];
    fb_sorted = count ? card.qqs_newest(k, fb_ord, FB_SORT_MAX) : 0;
    memset(fb_in, 0, sizeof(fb_in));
    for (uint16_t i = 0; i < fb_sorted; i++) SBI(fb_in[fb_ord[i] >> 3], fb_ord[i] & 7);
    fb_sorted_of = count;
    fb_dirty = false;
  }
  static uint16_t fb_idx(const uint16_t i) {
    if (i < fb_sorted) return fb_ord[i];
    uint16_t skip = i - fb_sorted;             // the skip-th index not in fb_ord, in folder order
    for (uint16_t n = 0; n < 256; n++)
      if (!TEST(fb_in[n >> 3], n & 7) && !skip--) return n;
    return i;
  }

  // Long name if it is plain ASCII (the font has no glyphs for arbitrary CJK), else the 8.3 name.
  static void fb_display_name(char *out, const bool strip_ext) {
    const char *src = card.longFilename;
    bool ok = src[0] != '\0';
    for (const char *c = src; ok && *c; c++) if (uint8_t(*c) < 0x20 || uint8_t(*c) > 0x7E) ok = false;
    if (!ok) src = card.filename;
    strncpy(out, src, FB_NAME_MAX - 1); out[FB_NAME_MAX - 1] = '\0';
    if (strip_ext) {
      char * const d = strrchr(out, '.');
      if (d && d != out && (!strcasecmp_P(d, PSTR(".gcode")) || !strcasecmp_P(d, PSTR(".gco")) || !strcasecmp_P(d, PSTR(".g"))))
        *d = '\0';
    }
  }

  // Shorten s in the middle ("QQS_Ben…1h32m") until it fits w pixels. s must hold FB_NAME_MAX bytes.
  static void fb_fit(char *s, const qqs_font_t &f, const int16_t w) {
    if (width(f, s) <= w) return;
    const uint8_t n = strlen(s);
    char t[FB_NAME_MAX + 4];
    for (uint8_t k = n - 1; k > 1; k--) {
      const uint8_t tail = k / 3, head = k - tail;
      memcpy(t, s, head);
      strcpy(t + head, "…");
      strcat(t, s + n - tail);
      if (width(f, t) <= w) { strcpy(s, t); return; }
    }
    strcpy(s, "…");
  }

  static const char *fb_fmt_size(const uint32_t b) {
    static char buf[16];
    if (b < 1024UL * 1024UL) sprintf_P(buf, PSTR("%lu KB"), (unsigned long)((b + 1023) / 1024));
    else {
      const uint32_t t = (b * 10UL + 524288UL) / 1048576UL;   // tenths of a MB
      sprintf_P(buf, PSTR("%lu.%lu MB"), (unsigned long)(t / 10), (unsigned long)(t % 10));
    }
    return buf;
  }

  static void files_screen();
  static void file_confirm_screen();

  static void fb_back() {
    if (card.flag.workDirIsRoot) { ui.return_to_status(); return; }
    card.cdup();
    fb_dirty = true;
    if (fb_depth) fb_depth--;
    fb_page = 0;
    redraw();
  }
  static void fb_refresh() { if (busy_refuse()) return; card.mount(); fb_dirty = true; fb_page = 0; fb_depth = 0; if (card.isMounted()) ui.reset_status(); else ui.set_status(TR("讀不到 SD 卡", "No SD card")); redraw(); }
  static void fb_prev() { if (fb_page) fb_page--; redraw(); }
  static void fb_next() { if ((fb_page + 1) * FB_ROWS < fb_count) fb_page++; redraw(); }

  static void fb_tap(const uint8_t row) {
    const uint16_t i = fb_page * FB_ROWS + row;
    if (i >= fb_count) return;
    if (fb_stale()) { redraw(); return; }
    card.getfilename_sorted(fb_idx(i));
    if (card.flag.filenameIsDir) {
      const uint8_t d = fb_depth;   // depth before the cd
      char n[FB_NAME_MAX];
      fb_display_name(n, false);
      fb_fit(n, F_M, 180);
      if (d < COUNT(fb_dirname)) { strncpy(fb_dirname[d], n, sizeof(fb_dirname[0]) - 1); fb_dirname[d][sizeof(fb_dirname[0]) - 1] = '\0'; }
      card.cd(card.filename);
      if (card.qqs_depth() != d + 1) { ERR_BUZZ(); redraw(); return; }   // not entered (GPT R5 F22)
      fb_dirty = true;
      fb_depth = d + 1;
      fb_page = 0;
      redraw();
    }
    else {
      strncpy(fb_dos, card.filename, sizeof(fb_dos) - 1); fb_dos[sizeof(fb_dos) - 1] = '\0';
      fb_display_name(fb_name, true);
      fb_size = qqs_sel_size;
      fc_ask = false; fc_note = nullptr;
      ui.goto_screen(file_confirm_screen);
    }
  }
  static void fb_r0() { fb_tap(0); }
  static void fb_r1() { fb_tap(1); }
  static void fb_r2() { fb_tap(2); }
  static void fb_r3() { fb_tap(3); }
  static void fb_r4() { fb_tap(4); }

  static void files_screen() {
    if (!ui.should_draw()) return;
    touch.clear();

    if (fb_mounts != card.qqs_mounts) { fb_mounts = card.qqs_mounts; fb_dirty = true; fb_page = fb_depth = 0; }
    const uint8_t depth = fb_depth;
    const char *title = card.flag.workDirIsRoot ? TR("選擇檔案", "Select File")
                      : (depth >= 1 && depth <= COUNT(fb_dirname)) ? fb_dirname[depth - 1] : TR("資料夾", "Folder");
    header(title, fb_back);
    {   // refresh, top right
      canvas(TFT_WIDTH - 40, 0, 40, HEADER_H - 1, C_BAR);
      bitmap((40 - qqs_i18_refresh.w) / 2, (HEADER_H - 1 - qqs_i18_refresh.h) / 2, qqs_i18_refresh, C_MUTED, C_BAR);
      touch.add_control(BUTTON, TFT_WIDTH - 52, 0, 52, HEADER_H + 6, (intptr_t)fb_refresh);
    }

    fb_count = card.isMounted() ? _MIN(card.get_num_Files(), uint16_t(256)) : 0;   // selectByIndex takes a uint8_t (GPT R2-3)
    if (fb_dirty || fb_count != fb_sorted_of) fb_sort(fb_count);
    const uint16_t pages = _MAX(1, (fb_count + FB_ROWS - 1) / FB_ROWS);
    if (fb_page >= pages) fb_page = pages - 1;

    constexpr int16_t y0 = HEADER_H + 2;
    if (!fb_count) {
      canvas(4, y0, FB_LIST_W, FB_ROWS * FB_PITCH - 1, C_BG);
      text_c(0, 70, FB_LIST_W, F_M, C_MUTED, C_BG, card.isMounted() ? TR("這裡沒有檔案", "No files here") : TR("讀不到 SD 卡", "No SD card"));
      text_c(0, 96, FB_LIST_W, F_S, C_DIM, C_BG, TR("按右上角重新讀取", "Tap reload at top right"));
    }

    static const screenFunc_t row_cb[FB_ROWS] = { fb_r0, fb_r1, fb_r2, fb_r3, fb_r4 };
    for (uint8_t r = 0; r < FB_ROWS && fb_count; r++) {
      const int16_t y = y0 + r * FB_PITCH;
      const uint16_t i = fb_page * FB_ROWS + r;
      if (i >= fb_count) { canvas(4, y, FB_LIST_W, FB_ROW_H, C_BG); continue; }

      card.getfilename_sorted(fb_idx(i));
      const bool dir = card.flag.filenameIsDir;
      char n[FB_NAME_MAX];
      fb_display_name(n, !dir);
      fb_fit(n, F_M, FB_LIST_W - 40);

      canvas(4, y, FB_LIST_W, FB_ROW_H, C_TILE);
      frame(0, 0, FB_LIST_W, FB_ROW_H, C_BORDER);
      const qqs_bitmap_t &ic = dir ? qqs_i18_folder : qqs_i18_file_3d;
      bitmap(9, (FB_ROW_H - ic.h) / 2, ic, dir ? C_ACCENT : C_MUTED, C_TILE);
      text(34, 1, F_M, C_TEXT, C_TILE, n);
      text(34, 21, F_S, C_MUTED, C_TILE, dir ? TR("資料夾", "Folder") : fb_fmt_size(qqs_sel_size));
      touch.add_control(BUTTON, 4, y, FB_LIST_W, FB_ROW_H, (intptr_t)row_cb[r]);
    }

    // Page column on the right
    constexpr int16_t px = 4 + FB_LIST_W + 4, pw = TFT_WIDTH - px - 4;
    const int16_t ph = (FB_ROWS * FB_PITCH - 1 - 30) / 2;
    Btn up; up.icon = &qqs_i28_chevron_up;   up.enabled = fb_page > 0;
    button(px, y0, pw, ph, up, fb_prev);
    canvas(px, y0 + ph, pw, 30, C_BG);
    char pg[12]; sprintf_P(pg, PSTR("%u/%u"), fb_page + 1, pages);
    text_c(0, 7, pw, F_S, C_MUTED, C_BG, pg);
    Btn dn; dn.icon = &qqs_i28_chevron_down; dn.enabled = fb_page + 1 < pages;
    button(px, y0 + ph + 30, pw, ph, dn, fb_next);
  }

  // ---- Confirm ----

  // v3.4.7 (George): delete the file, asked once more in a box
  static void fc_back()  { ui.goto_screen(files_screen); }
  static void fc_del()    { if (!busy_refuse()) fc_ask = true; else fc_note = TR("忙碌中，請稍候", "Busy, please wait"); redraw(); }
  static void fc_del_no() { fc_ask = false; redraw(); }
  static void fc_del_yes() {
    fc_ask = false;
    if (fb_stale()) { ui.goto_screen(files_screen); return; }
    if (job_active()) { ui.return_to_status(); return; }
    if (busy_refuse()) { fc_note = TR("忙碌中，請稍候", "Busy, please wait"); return; }
    #ifdef MKS_WIFI
      char path[MAXPATHNAMELENGTH + 1];
      const bool ok = card.qqs_cwd(path, sizeof(path) - 14);
      const uint8_t n = strlen(path);
      uint8_t r = 5;
      if (ok) { path[n] = '/'; strcpy(path + n + 1, fb_dos); r = qqs_file_delete(path, nullptr); path[n] = '\0'; }
      // It re-mounted the card: back into the folder. Only when that worked do fb_dos and the list still mean the same
      // files (GPT R5 F20: they were used in the root after a failed way back). Else fb_mounts stays old = stale.
      const bool back = ok && card.qqs_cd(path);
      if (back) fb_mounts = card.qqs_mounts;
      else { fb_mounts = card.qqs_mounts - 1; if (card.isMounted()) card.cdroot(); }
      fb_dirty = true;
      DONE_BUZZ(!r);
      if (r) ui.set_status(TR("刪除失敗", "Delete failed"));
      if (back && r && r != 3) { fc_note = r == 8 ? TR("這個名稱請在電腦上刪除", "This name: delete it on a PC") : TR("刪除失敗", "Delete failed"); redraw(); return; }
    #endif
    ui.goto_screen(files_screen);
  }
  static void fc_start() {
    if (fb_stale()) { ui.goto_screen(files_screen); return; }   // v3.4.7 (GPT R4 F15): pick it again
    if (job_active()) { ui.return_to_status(); return; }
    if (busy_refuse()) { fc_note = TR("忙碌中，請稍候", "Busy, please wait"); return; }   // it would replace commands still waiting
    card.openAndPrintFile(fb_dos);
    ui.return_to_status();
    ui.reset_status();
  }

  static void file_confirm_screen() {
    if (!ui.should_draw()) return;
    if (fb_stale()) { ui.goto_screen(files_screen); return; }   // a mount asks for a redraw
    touch.clear();
    header(TR("開始列印", "Print"), fc_back);

    canvas(0, HEADER_H, TFT_WIDTH, 114, C_BG);
    bitmap((TFT_WIDTH - qqs_i28_file_3d.w) / 2, 10, qqs_i28_file_3d, C_ACCENT, C_BG);

    // Name on up to two lines
    char l1[FB_NAME_MAX], l2[FB_NAME_MAX];
    constexpr int16_t tw = TFT_WIDTH - 24;
    strcpy(l1, fb_name); l2[0] = '\0';
    if (width(F_M, l1) > tw) {
      uint8_t k = strlen(fb_name);
      while (k > 1) { l1[k] = '\0'; if (width(F_M, l1) <= tw) break; k--; }
      strcpy(l2, fb_name + k);
      fb_fit(l2, F_M, tw);
    }
    const int16_t ty = l2[0] ? 44 : 54;
    text_c(0, ty, TFT_WIDTH, F_M, C_TEXT, C_BG, l1);
    if (l2[0]) text_c(0, ty + 21, TFT_WIDTH, F_M, C_TEXT, C_BG, l2);
    text_c(0, 92, TFT_WIDTH, F_S, fc_note ? C_WARN : C_MUTED, C_BG, fc_note ?: fb_fmt_size(fb_size));
    fc_note = nullptr;

    // Delete is the far one from Print
    const char * const dot = strrchr(fb_dos, '.');
    Btn d; d.icon = &qqs_i28_trash; d.label = TR("刪除", "Delete"); d.fg = C_STOP; d.enabled = dot && (dot[1] | 0x20) == 'g' && !job_active();   // not a .BIN
    button(4, 150, 84, 84, d, fc_del);
    Btn c; c.icon = &qqs_i28_x; c.label = TR("取消", "Cancel");
    button(92, 150, 84, 84, c, fc_back);
    Btn s; s.icon = &qqs_i28_player_play; s.label = TR("開始列印", "Print"); s.fg = C_ACCENT; s.border = C_ACCENT;
    button(180, 150, 136, 84, s, fc_start);

    if (fc_ask) {
      strcpy(l1, fb_name); fb_fit(l1, F_S, 260);
      Btn no; no.icon = &qqs_i28_x; no.label = TR("取消", "Cancel");
      Btn yes; yes.icon = &qqs_i28_trash; yes.label = TR("刪除", "Delete"); yes.fg = C_STOP; yes.border = C_STOP;
      ask_box(TR("刪除這個檔案？", "Delete this file?"), l1, TR("刪掉就救不回來。", "This cannot be undone."), no, fc_del_no, yes, fc_del_yes);
    }
  }

  // Web page (M2014): start only from the home screen, the file list or (v3.4.8) a page with nothing under way: Move, Filament,
  // Settings. Never in the middle of a tool.
  static void move_screen();
  static void filament_screen();
  static void settings_screen();
  bool wifi_can_start() {
    const screenFunc_t s = ui.currentScreen;
    return ui.on_status_screen() || s == files_screen || s == file_confirm_screen
        || s == move_screen || s == filament_screen || s == settings_screen;
  }
  void upload_no_room(const bool early) {
    ui.set_status(early ? TR("SD 卡空間不足，沒有接收", "SD card: not enough room") : TR("SD 卡滿了，上傳失敗", "SD card full, upload failed"), true);
    if (early) ERR_BUZZ();
  }
  void wifi_started() {
    if (!ui.on_status_screen()) ui.return_to_status();
    ui.reset_status();
  }

  // =========================================================================
  // Actions on the home screen
  // =========================================================================

  static void act_print() {
    // v3.4.4: not while homing/moving (G28 from the Home tile, the web page or a terminal):
    // re-mounting the SD card in the middle of it reset the board.
    if (!job_active() && busy_refuse()) return;
    // QQS-Pro has no card-detect pin: (re)mount on every tap, like the stock firmware.
    if (!job_active()) { card.mount(); fb_dirty = true; }
    if (card.isMounted()) { fb_page = 0; fb_depth = 0; ui.goto_screen(files_screen); }
    else { ui.set_status(TR("讀不到 SD 卡", "No SD card")); redraw(); }
  }
  static void act_preheat() {
    set_noz(PREHEAT_NOZZLE); set_bed(PREHEAT_BED);
    ui.set_status(TR("預熱中 140°／70°", "Preheat 140°/70°"));
    redraw();
  }
  static void act_cool() {
    thermalManager.disable_all_heaters();
    thermalManager.set_fan_speed(0, 0);
    ui.set_status(TR("已關閉加熱", "Heaters off"));
    redraw();
  }
  static void act_home() {
    if (job_active()) return;
    if (run("G28\nM117")) ui.set_status(TR("歸零中…", "Homing…"));   // M117 with no text puts the normal status back
    redraw();
  }
  static void act_move()     { ui.goto_screen(move_screen); }
  static void act_filament() {
    TERN_(ADVANCED_PAUSE_FEATURE, if (printingIsPaused()) qqs_pause_own());   // v3.4.5 (GPT R2-2)
    ui.goto_screen(filament_screen);
  }
  static void act_settings() { ui.goto_screen(settings_screen); }


  // =========================================================================
  // Move screen
  // =========================================================================

  static float move_step = 10;

  static void mv_to(xyz_pos_t t, const bool xy) {
    if (axes_should_home()) { ui.set_status(TR("請先歸零", "Home first")); redraw(); return; }
    if (xy) {
      // Too far? Back off along the move until it fits.
      const xyz_pos_t a = current_position;
      if (!reachable(t) || !segment_ok(a, t)) {
        float lo = 0, hi = 1;
        for (uint8_t n = 0; n < 16; n++) {
          const float m = (lo + hi) * 0.5f;
          const xyz_pos_t p = { a.x + (t.x - a.x) * m, a.y + (t.y - a.y) * m, t.z };
          if (reachable(p) && segment_ok(a, p)) lo = m; else hi = m;
        }
        t.set(a.x + (t.x - a.x) * lo, a.y + (t.y - a.y) * lo, t.z);
        if (HYPOT(t.x - a.x, t.y - a.y) < 0.1f) { ui.set_status(TR("已到邊界", "At the edge")); redraw(); return; }
      }
    }
    else {
      const float zmax = z_max_at(t.x, t.y);
      if (zmax < 0) { ui.set_status(TR("目前位置超出範圍，先按「歸零」", "Out of range, tap Home first")); redraw(); return; }
      if (t.z > zmax) t.z = zmax;
      if (t.z < 0) t.z = 0;
      if (ABS(t.z - current_position.z) < 0.01f) { ui.set_status(t.z > 0 ? TR("已到頂", "At the top") : TR("已到 Z0", "At Z0")); redraw(); return; }
    }
    char cmd[64], bx[16], by[16], bz[16];
    snprintf_P(cmd, sizeof(cmd), PSTR("G90\nG0 X%s Y%s Z%s F%d"), f2(bx, t.x), f2(by, t.y), f2(bz, t.z), xy ? 3000 : 1200);
    run(cmd);
    redraw();
  }
  static void mv_d(const float dx, const float dy, const float dz) {
    xyz_pos_t t = current_position; t.x += dx; t.y += dy; t.z += dz;
    mv_to(t, dz == 0);
  }
  static void mv_yp() { mv_d(0, move_step, 0); }
  static void mv_ym() { mv_d(0, -move_step, 0); }
  static void mv_xm() { mv_d(-move_step, 0, 0); }
  static void mv_xp() { mv_d(move_step, 0, 0); }
  static void mv_zp() { mv_d(0, 0, move_step); }
  static void mv_zm() { mv_d(0, 0, -move_step); }
  static void mv_center() { xyz_pos_t t = current_position; t.x = t.y = 0; mv_to(t, true); }
  static void mv_home() { if (run("G28\nM117")) ui.set_status(TR("歸零中…", "Homing…")); redraw(); }
  static void mv_off()  { run("M84"); redraw(); }
  static void st_01() { move_step = 0.1f; redraw(); }
  static void st_1()  { move_step = 1;    redraw(); }
  static void st_10() { move_step = 10;   redraw(); }
  static void st_50() { move_step = 50;   redraw(); }

  static void move_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 500)) return;

    touch.clear();
    header(TR("移動", "Move"), go_home_screen);

    // Position
    canvas(0, HEADER_H, TFT_WIDTH, 20, C_BG);
    if (axes_should_home())
      text_c(0, 2, TFT_WIDTH, F_S, C_WARN, C_BG, TR("尚未歸零，先按「歸零」", "Not homed, tap Home first"));
    else {
      char buf[64], bx[16], by[16], bz[16];
      sprintf_P(buf, PSTR("X %s    Y %s    Z %s"), f2(bx, current_position.x), f2(by, current_position.y), f2(bz, current_position.z));
      text_c(0, 2, TFT_WIDTH, F_S, C_TEXT, C_BG, buf);
    }

    const bool homed = !axes_should_home();
    // XY pad
    constexpr int16_t ox = 4, oy = 54, cs = 50, g = 2;
    { Btn b; b.icon = &qqs_i28_arrow_up;    b.enabled = homed; button(ox + (cs + g), oy,               cs, cs, b, mv_yp); }
    { Btn b; b.icon = &qqs_i28_arrow_left;  b.enabled = homed; button(ox,            oy + (cs + g),    cs, cs, b, mv_xm); }
    { Btn b; b.label = TR("中心", "Center"); b.font = &F_S; b.icon = &qqs_i18_focus_centered; b.enabled = homed; button(ox + (cs + g), oy + (cs + g), cs, cs, b, mv_center); }
    { Btn b; b.icon = &qqs_i28_arrow_right; b.enabled = homed; button(ox + 2 * (cs + g), oy + (cs + g), cs, cs, b, mv_xp); }
    { Btn b; b.icon = &qqs_i28_arrow_down;  b.enabled = homed; button(ox + (cs + g), oy + 2 * (cs + g), cs, cs, b, mv_ym); }

    // Z
    { Btn b; b.icon = &qqs_i28_arrow_bar_up;   b.label = "Z+"; b.enabled = homed; button(162, 54, 56, 75, b, mv_zp); }
    { Btn b; b.icon = &qqs_i28_arrow_bar_down; b.label = "Z−"; b.enabled = homed; button(162, 133, 56, 75, b, mv_zm); }

    // Home / motors off
    { Btn b; b.icon = &qqs_i28_home;      b.label = TR("歸零", "Home");     button(222, 54, 94, 75, b, mv_home); }
    { Btn b; b.icon = &qqs_i28_lock_open; b.label = TR("放鬆馬達", "Motors off"); button(222, 133, 94, 75, b, mv_off); }

    // Step
    static const char * const st_lbl[4] = { "0.1 mm", "1 mm", "10 mm", "50 mm" };
    static const float st_val[4] = { 0.1f, 1, 10, 50 };
    static const screenFunc_t st_cb[4] = { st_01, st_1, st_10, st_50 };
    for (uint8_t i = 0; i < 4; i++) {
      Btn b; b.label = st_lbl[i];
      if (ABS(move_step - st_val[i]) < 0.01f) { b.fg = C_ACCENT; b.border = C_ACCENT; }
      button(4 + i * 79, 212, 75, 26, b, st_cb[i]);
    }
  }

  // =========================================================================
  // Filament screen + Bowden length calibration
  // =========================================================================

  #if ENABLED(ADVANCED_PAUSE_FEATURE)
    static float bowden() { return fc_settings[0].load_length; }
  #else
    static float bowden() { return FILAMENT_CHANGE_FAST_LOAD_LENGTH; }
  #endif

  // Fast-loading the default 730 mm into a shorter tube would ram the filament into the nozzle.
  static bool bowden_calibrated() { return ABS(bowden() - float(FILAMENT_CHANGE_FAST_LOAD_LENGTH)) > 0.01f; }

  static bool noz_ready() {
    const int16_t t = thermalManager.degTargetHotend(0);
    return t >= 180 && thermalManager.wholeDegHotend(0) >= t - 5;
  }

  // v3.4.5: the Filament page also opens while a print is paused (the print screen's Filament button).
  // Lengths ignore the print's flow % and M200 volumetric mode; Load / Extrude leave the nozzle
  // primed, so resuming skips the pause's un-retract (qqs_pause_primed, pause.cpp).
  static int fil_mm(const int mm) {   // undo e_factor (flow % and, if the print set M200, volumetric mode)
    // v3.4.6 (GPT R2 F12): no limit here: the planner's EXTRUDE_MAXLENGTH looks at the real mm (after e_factor), and a
    // limit on this number cut a 710 mm load to 661 mm with M200 on
    return int(lroundf(mm / _MAX(planner.e_factor[0], 0.05f)));
  }
  static void fil_primed(const bool p) { TERN_(ADVANCED_PAUSE_FEATURE, if (printingIsPaused()) qqs_pause_primed = p); UNUSED(p); }
  static void fil_pla()  { set_noz(200); redraw(); }
  static void fil_petg() { set_noz(240); redraw(); }
  // Whole command strings go through queue.inject(), which keeps 63 characters and silently drops the rest
  // (GPT R1 F4: at a very low flow % the unload line could lose its tail). Refuse instead of cutting.
  #define FIL_CMD_MAX int(sizeof(queue.injected_commands))
  static void fil_long() { ui.set_status(TR("流量太低，無法進退料", "Flow too low for this")); redraw(); }
  static bool fil_run(char *cmd) {   // M117 (normal status back afterwards) only when it still fits
    if (int(strlen(cmd)) + 5 < FIL_CMD_MAX) strcat_P(cmd, PSTR("\nM117"));
    return run(cmd);
  }
  static void fil_load() {
    if (!noz_ready() || !bowden_calibrated()) return;
    char cmd[FIL_CMD_MAX + 16];
    const int fast = _MAX(0, int(bowden()) - 40);
    if (snprintf_P(cmd, sizeof(cmd), PSTR("M83\nG1 E%d F3000\nG1 E%d F300\nM82"), fil_mm(fast), fil_mm(70)) >= FIL_CMD_MAX) return fil_long();
    if (fil_run(cmd)) { ui.set_status(TR("進料中…看到出料就好", "Loading… fast, then slow")); fil_primed(true); }
    redraw();
  }
  static void fil_unload() {
    if (!noz_ready()) return;
    char cmd[FIL_CMD_MAX + 16];
    if (snprintf_P(cmd, sizeof(cmd), PSTR("M83\nG1 E%d F300\nG1 E-%d F3000\nG4 P2000\nG1 E-%d F3000\nM82"), fil_mm(5), fil_mm(15), fil_mm(int(bowden()) + 40)) >= FIL_CMD_MAX) return fil_long();
    if (fil_run(cmd)) { ui.set_status(TR("退料中…", "Unloading…")); fil_primed(false); }
    redraw();
  }
  static void fil_e(const int mm, const int f) {
    if (!noz_ready()) return;
    char cmd[FIL_CMD_MAX + 16];
    if (snprintf_P(cmd, sizeof(cmd), PSTR("M83\nG1 E%d F%d\nM82"), fil_mm(mm), f) >= FIL_CMD_MAX) return fil_long();
    if (fil_run(cmd)) { ui.set_status(mm > 0 ? TR("擠出 10 mm", "Extrude 10 mm") : TR("回抽 10 mm", "Retract 10 mm")); fil_primed(mm > 0); }
    redraw();
  }
  static void fil_extrude() { fil_e(10, 300); }
  static void fil_retract() { fil_e(-10, 1200); }

  // --- Bowden calibration ---
  static uint8_t bc_state = 0;   // 0 intro, 1 feeding, 2 result, 3 stopping (waiting for M410)
  static bool bc_done = false, bc_slow = false;
  static float bc_e0 = 0, bc_len = 0;
  static millis_t bc_stop_ms = 0;

  static float bc_fed() { return planner.get_axis_position_mm(E_AXIS) - bc_e0; }

  // Feeding is one long move per speed, cut short with M410, so it runs smoothly and doesn't
  // depend on the screen handler topping up a queue of small moves.
  static millis_t bc_cmd_ms = 0;
  #define BC_MAX_MM 1500   // QQS-Pro towers are ~800 mm tall; the stock tube may well be over 900 mm
  static void bc_feed(const bool slow) {
    char cmd[48];
    const int left = _MAX(10, BC_MAX_MM - int(bc_fed()));
    sprintf_P(cmd, slow ? PSTR("M410\nM83\nG1 E%d F300") : PSTR("M410\nM83\nG1 E%d F1800"), slow ? _MIN(left, 150) : left);
    queue.inject(cmd);
    bc_slow = slow;
    bc_cmd_ms = millis();
  }

  static void bc_start() {
    if (!noz_ready() || queue.has_commands_queued() || planner.has_blocks_queued()) return;
    bc_e0 = planner.get_axis_position_mm(E_AXIS);
    bc_feed(false);
    bc_state = 1;
    ui.set_status(TR("送料中…看到噴嘴出料就按「出來了」", "Feeding… tap Out! when it flows"));
    redraw();
  }
  // Stop feeding: drop the pending chunk and let M410 (quick stop) run in G-code context.
  // The measured length is read once the planner is empty (see bowden_screen).
  static void bc_stop(const bool done) {
    queue.injected_commands[0] = '\0';
    queue.inject("M410\nM82");
    bc_done = done;
    bc_state = 3;
    bc_stop_ms = millis();
    redraw();
  }
  static void bc_out()    { bc_stop(true); }
  static void bc_speed()  { bc_feed(!bc_slow); redraw(); }
  static void bc_cancel() {
    if (bc_state == 1) { bc_stop(false); ui.set_status(TR("已停止送料", "Feed stopped")); }
    else if (bc_state == 3) {
      // Normally finishes by itself; only allow leaving if the stop has hung for a while.
      if (ELAPSED(millis(), bc_stop_ms + 6000)) { queue.inject("M410\nM82"); bc_state = 0; ui.goto_screen(filament_screen); }
    }
    else { bc_state = 0; ui.goto_screen(filament_screen); }
  }
  static void bc_retry()  { bc_state = 0; redraw(); }
  static void bc_save() {
    #if ENABLED(ADVANCED_PAUSE_FEATURE)
      fc_settings[0].load_length = bc_len;
      fc_settings[0].unload_length = bc_len + 40;
    #endif
    ui.set_status(settings.save() ? TR("管長已存檔", "Tube length saved") : TR("存檔失敗", "Save failed"));
    bc_state = 0;
    ui.goto_screen(filament_screen);
  }

  static void bowden_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (bc_state == 1) {
      // The length is read from the stepper position, so the cut-short part of a move doesn't count.
      const bool idle = !queue.has_commands_queued() && !planner.has_blocks_queued() && ELAPSED(millis(), bc_cmd_ms + 1000);
      if (bc_fed() > BC_MAX_MM - 5) { bc_stop(false); ui.set_status(TR("1500 mm 沒出料，已停止", "1500 mm, no flow: stopped")); }
      else if (idle) bc_feed(bc_slow);   // a slow 150 mm leg ran out: keep going
    }
    else if (bc_state == 3 && ((!queue.has_commands_queued() && !planner.has_blocks_queued()) || ELAPSED(millis(), bc_stop_ms + 5000))) {
      bc_len = bc_fed();
      bc_state = bc_done ? 2 : 0;
      if (bc_done) ui.set_status(TR("量好了，確認後存檔", "Measured, check and save"));
      redraw();
    }
    if (!live(next_ms, bc_state == 1 ? 250 : 1000)) return;

    touch.clear();
    header(TR("管長校正", "Tube Length"), bc_cancel);
    canvas(0, HEADER_H, TFT_WIDTH, 132, C_BG);
    char buf[72];

    if (bc_state == 0) {
      // v3.2.46: English rewritten (zh 3 lines, en 5); an empty line is skipped
      const char * const st[5] = {
        TR("1. 退料、剪平料頭，插到齒輪咬住。", "1. Unload, cut the tip flat, push it into"),
        TR("2. 按「開始送料」，看管裡的料頭。", "    the extruder gears."),
        TR("3. 快到噴頭按「放慢」，出料按「出來了」。", "2. Tap Start and watch the tip move up the tube."),
        TR("", "3. Near the hotend, tap Slow. When plastic"),
        TR("", "    comes out of the nozzle, tap Out!"),
      };
      int16_t y = 4;
      for (uint8_t i = 0; i < 5; i++) if (*st[i]) { text(10, y, F_S, C_TEXT, C_BG, st[i]); y += qqs_settings.lang ? 16 : 20; }
      sprintf_P(buf, TR("目前管長 %d mm", "Tube length: %d mm"), int(bowden()));
      text(10, y + 4, F_M, C_MUTED, C_BG, buf);
      if (!noz_ready()) {
        sprintf_P(buf, TR("加熱中 %d° / %d°", "Heating %d° / %d°"), thermalManager.wholeDegHotend(0), thermalManager.degTargetHotend(0));
        text(10, y + 26, F_M, C_WARN, C_BG, buf);
      }
      Btn c; c.label = TR("取消", "Cancel"); button(4, 170, 100, 66, c, bc_cancel);
      Btn b; b.icon = &qqs_i28_chevrons_down; b.label = TR("開始送料", "Start"); b.enabled = noz_ready();
      b.fg = C_ACCENT; b.border = C_ACCENT;
      button(108, 170, 208, 66, b, bc_start);
    }
    else if (bc_state == 1 || bc_state == 3) {
      text_c(0, 6, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("已送出", "Fed"));
      sprintf_P(buf, PSTR("%d mm"), int(bc_fed()));
      text_c(0, 26, TFT_WIDTH, F_XL, C_TEXT, C_BG, buf);
      text_c(0, 86, TFT_WIDTH, F_S, bc_slow ? C_WARN : C_MUTED, C_BG,
             bc_slow ? TR("慢速 5 mm/s：一出料就按「出來了」", "Slow 5 mm/s: tap Out! when it flows") : TR("快速 30 mm/s：料頭快到噴頭時按「放慢」", "Fast 30 mm/s: tap Slow near the head"));
      const bool run_ = bc_state == 1;
      Btn c; c.label = run_ ? TR("停止", "Stop") : TR("停止中…", "Stop…"); c.enabled = run_; button(4, 170, 84, 66, c, bc_cancel);
      Btn sp; sp.icon = bc_slow ? &qqs_i28_chevrons_down : &qqs_i28_player_pause; sp.label = bc_slow ? TR("加快", "Faster") : TR("放慢", "Slow");
      sp.enabled = run_;
      if (!bc_slow) { sp.fg = C_WARN; sp.border = C_WARN; }
      button(100, 170, 104, 66, sp, bc_speed);
      Btn b; b.icon = &qqs_i28_check; b.label = TR("出來了！", "Out!"); b.fg = C_OK; b.border = C_OK; b.enabled = run_;
      button(212, 170, 104, 66, b, bc_out);
    }
    else {
      text_c(0, 6, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("量到的管長", "Measured length"));
      sprintf_P(buf, PSTR("%d mm"), int(bc_len + 0.5f));
      text_c(0, 26, TFT_WIDTH, F_XL, C_TEXT, C_BG, buf);
      sprintf_P(buf, TR("之後進料：快送 %d mm，再慢送到出料", "Load: fast %d mm, then slow"), _MAX(0, int(bc_len) - 40));
      text_c(0, 86, TFT_WIDTH, F_S, C_MUTED, C_BG, buf);
      Btn r; r.label = TR("重來", "Redo"); button(4, 170, 100, 66, r, bc_retry);
      Btn b; b.icon = &qqs_i28_device_floppy; b.label = TR("存檔", "Save"); b.fg = C_OK; b.border = C_OK;
      button(108, 170, 208, 66, b, bc_save);
    }
  }

  static void fil_bowden() {
    bc_state = 0;
    if (thermalManager.degTargetHotend(0) < 180) set_noz(200);
    ui.goto_screen(bowden_screen);
  }

  static void filament_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 1000)) return;

    touch.clear();
    header(TR("進退料", "Filament"), go_home_screen);

    const int16_t tgt = thermalManager.degTargetHotend(0), cur = thermalManager.wholeDegHotend(0);
    const bool ready = noz_ready();
    canvas(4, 36, 114, 44, C_TILE);
    frame(0, 0, 114, 44, ready ? C_OK : (tgt ? C_WARN : C_BORDER));
    text(6, 3, F_S, C_MUTED, C_TILE, ready ? TR("噴頭 可以進退料", "Hotend ready") : (tgt ? TR("噴頭 加熱中", "Hotend heating") : TR("噴頭 未加熱", "Hotend cold")));
    char buf[24];
    sprintf_P(buf, tgt ? PSTR("%d° / %d°") : PSTR("%d°"), cur, tgt);
    text(6, 20, F_M, ready ? C_OK : (tgt ? C_WARN : C_TEXT), C_TILE, buf);

    { Btn b; b.label = "PLA";  b.sub = "200°"; if (tgt == 200) { b.fg = C_ACCENT; b.border = C_ACCENT; } button(122, 36, 96, 44, b, fil_pla); }
    { Btn b; b.label = "PETG"; b.sub = "240°"; if (tgt == 240) { b.fg = C_ACCENT; b.border = C_ACCENT; } button(222, 36, 94, 44, b, fil_petg); }

    { Btn b; b.icon = &qqs_i28_arrow_big_down_lines; b.label = TR("進料", "Load");
      const bool cal = bowden_calibrated();
      b.sub = !cal ? TR("先做管長校正", "Measure tube first") : (ready ? nullptr : TR("加熱後可用", "Heat first")); b.enabled = ready && cal; button(4, 86, 154, 70, b, fil_load); }
    { Btn b; b.icon = &qqs_i28_arrow_big_up_lines;   b.label = TR("退料", "Unload"); b.sub = ready ? nullptr : TR("加熱後可用", "Heat first"); b.enabled = ready; button(162, 86, 154, 70, b, fil_unload); }

    { Btn b; b.icon = &qqs_i18_chevrons_down; b.label = TR("擠出", "Extrude"); b.sub = "10 mm"; b.enabled = ready; button(4, 162, 102, 74, b, fil_extrude); }
    { Btn b; b.icon = &qqs_i18_chevrons_up;   b.label = TR("回抽", "Retract"); b.sub = "10 mm"; b.enabled = ready; button(110, 162, 102, 74, b, fil_retract); }
    if (printingIsPaused()) {   // v3.4.5: paused print: no tube measuring; a reminder in its place
      canvas(216, 162, 100, 74, C_BG);
      text(4, 6, F_S, C_WARN, C_BG, TR("繼續前先把", "Clean the"));
      text(4, 24, F_S, C_WARN, C_BG, TR("噴頭上的殘料", "nozzle before"));
      text(4, 42, F_S, C_WARN, C_BG, TR("擦乾淨", "Resume"));
    }
    else {
      sprintf_P(buf, PSTR("%d mm"), int(bowden()));
      Btn b; b.icon = &qqs_i18_ruler_2; b.label = TR("管長校正", "Tube length"); b.sub = buf; button(216, 162, 100, 74, b, fil_bowden);
    }
  }

  // =========================================================================
  // Settings page, machine info, restore defaults
  // =========================================================================

  static void set_save() { save_feedback(settings.save()); }
  void go_settings() { if (wz_back()) return; ui.goto_screen(settings_screen); }

  // v3.2.46: "Firmware" page (was the first tab of Info): versions, the values that matter, motor test, module firmware
  static void info_screen() {
    if (!ui.should_draw()) return;
    touch.clear();
    header(TR("韌體", "System"), go_settings);
    canvas(0, HEADER_H, TFT_WIDTH, 150, C_BG);
    char v[64], a[16], b[16], c[16];
    int16_t y = 4;
    auto row = [&](const char *label, const char *val) {
      text(10, y, F_S, C_MUTED, C_BG, label);
      text(118, y, F_S, C_TEXT, C_BG, val);
      y += 16;   // v3.4.5: 9 rows (was 18 for 8)
    };
    row(TR("主板韌體", "Board firmware"), "Marlin " QQS_FW_VERSION " (QQS-Pro)");
    #ifdef MKS_WIFI
      if (mks_wifi_net_state == 1) sprintf_P(v, PSTR("%u.%u.%u.%u"), mks_wifi_ip[0], mks_wifi_ip[1], mks_wifi_ip[2], mks_wifi_ip[3]);
      else strcpy(v, TR("未連線", "Offline"));
      row("Wi-Fi", v);
    #endif
    #ifdef QQS_DRIVER_A4988
      row(TR("馬達驅動", "Motor drivers"), "A4988");
    #else
      row(TR("馬達驅動", "Motor drivers"), "TMC2208/2209");
    #endif
    sprintf_P(v, PSTR("%s mm"), f2(a, delta_height));                                   row(TR("高度 H", "Height H"), v);
    sprintf_P(v, PSTR("X%s  Y%s  Z%s"), f2(a, delta_endstop_adj.a), f2(b, delta_endstop_adj.b), f2(c, delta_endstop_adj.c)); row(TR("塔柱偏移", "Tower offsets"), v);
    sprintf_P(v, PSTR("R %s   L %s"), f2(a, delta_radius), f2(b, delta_diagonal_rod)); row(TR("半徑／連桿", "Radius / rod"), v);
    sprintf_P(v, PSTR("%s mm"), fmt_signed2(qqs_settings.layer_offset));                row(TR("第一層偏移", "First-layer offset"), v);
    sprintf_P(v, PSTR("%s"), f2(a, planner.settings.axis_steps_per_mm[E_AXIS]));       row(TR("E 步數", "E steps"), v);
    {   // v3.4.5: stack never reached since boot + why the board last restarted
      const char *why = qqs_reset_cause == 'W' ? TR("卡住重開", "Watchdog") : qqs_reset_cause == 'S' ? TR("軟體重開", "Software")
                      : qqs_reset_cause == 'P' ? TR("開機", "Power on") : qqs_reset_cause == 'R' ? TR("重置鍵", "Reset key") : "?";
      sprintf_P(v, TR("剩 %lu B   上次 %s", "%lu B free   Last: %s"), (unsigned long)qqs_stack_free(), why);   // drawn with F_S
      row("RAM", v);
    }

    Btn d; d.icon = &qqs_i18_refresh; d.label = TR("馬達驅動重測", "Motor Test"); d.enabled = !job_active();
    button(4, 184, 154, 52, d, go_drv_test);
    Btn f; f.icon = &qqs_i18_device_floppy; f.label = TR("模組韌體", "Module FW");
    #ifdef MKS_WIFI
      f.enabled = !job_active(); button(162, 184, 154, 52, f, go_fwm_info);
    #else
      f.enabled = false; button(162, 184, 154, 52, f, nullptr);
    #endif
  }

  // v3.2.46: settings groups. Calibration: the four ways to get the first layer right
  static void calib_screen() {
    if (!ui.should_draw()) return;
    touch.clear();
    header(TR("校準", "Calibrate"), go_settings);
    canvas(0, HEADER_H, TFT_WIDTH, TFT_HEIGHT - HEADER_H, C_BG);
    struct Tile { const qqs_bitmap_t *icon; const char *label; const char *sub; screenFunc_t cb; };
    const Tile t[4] = {
      { &qqs_i18_ruler_measure,   TR("手動校準", "Manual Cal"), TR("紙片", "Paper"),      go_cal },
      { &qqs_i18_target,          TR("自動校準", "Auto Cal"),   TR("需探頭", "Need probe"), go_probe },
      { &qqs_i18_grid_dots,       TR("網格", "Mesh"),           TR("自動／手動", nullptr), go_mesh },   // v3.2.47: no English sub (Auto/Manual did not fit 75 px)
      { &qqs_i18_arrows_vertical, TR("Z 偏移", "Z Offset"),     nullptr,  go_zoff },
    };
    for (uint8_t i = 0; i < 4; i++) {
      Btn b; b.icon = t[i].icon; b.label = t[i].label; b.sub = t[i].sub;
      button(4 + (i & 1) * 158, HEADER_H + 6 + (i >> 1) * 102, 154, 96, b, t[i].cb);
    }
  }
  void go_calib() { if (wz_back()) return; ui.goto_screen(calib_screen); }

  // Checks: sensors live, endstop and probe repeatability, (later) drive diagnosis
  static void checks_screen() {
    if (!ui.should_draw()) return;
    touch.clear();
    header(TR("檢測", "Checks"), go_settings);
    canvas(0, HEADER_H, TFT_WIDTH, TFT_HEIGHT - HEADER_H, C_BG);
    const bool idle = !job_active();
    struct Tile { const qqs_bitmap_t *icon; const char *label; const char *sub; screenFunc_t cb; bool en; };
    const Tile t[4] = {
      { &qqs_i18_focus_centered, TR("感測器", "Sensors"),          TR("即時狀態", "Live"),        go_sensors,      idle },
      { &qqs_i18_chart_line,     TR("限位一致性", "Endstop Consist."), nullptr,                   go_endstop_rep,  idle },
      { &qqs_i18_target,         TR("探頭一致性", "Probe Consist."),   qqs_settings.probe_installed ? nullptr : TR("需探頭", "Need probe"), go_probe_rep, idle && qqs_settings.probe_installed },
      { &qqs_i18_adjustments,    TR("傳動診斷", "Drive Check"),      qqs_settings.probe_installed ? nullptr : TR("需探頭", "Need probe"), go_dg, idle && qqs_settings.probe_installed },
    };
    for (uint8_t i = 0; i < 4; i++) {
      Btn b; b.icon = t[i].icon; b.label = t[i].label; b.sub = t[i].sub; b.enabled = t[i].en && t[i].cb;
      button(4 + (i & 1) * 158, HEADER_H + 6 + (i >> 1) * 102, 154, 96, b, t[i].cb);
    }
  }
  void go_checks() { if (wz_back()) return; ui.goto_screen(checks_screen); }

  static void reset_confirm() {
    settings.reset();
    ui.set_status(settings.save() ? TR("已恢復預設並存檔", "Defaults restored, saved") : TR("已恢復預設（存檔失敗）", "Defaults restored (save failed)"));
    ui.return_to_status();
  }
  static void reset_screen() {
    if (!ui.should_draw()) return;
    touch.clear();
    header(TR("恢復預設", "Defaults"), go_settings);
    canvas(0, HEADER_H, TFT_WIDTH, 110, C_BG);
    text_c(0, 14, TFT_WIDTH, F_L, C_TEXT, C_BG, TR("恢復成韌體預設值？", "Restore firmware defaults?"));
    if (QQS_DEV) text_c(0, 52, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("校準值、PID、E 步數、管長都會改回預設並存檔。", "Calibration, PID, E steps, tube length reset and saved."));
    if (QQS_DEV) text_c(0, 72, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("預設的高度與塔柱偏移就是目前校準好的值。", "Default H and offsets are the current calibration."));
    Btn c; c.icon = &qqs_i28_x; c.label = TR("取消", "Cancel"); button(4, 150, 154, 84, c, go_settings);
    Btn s; s.icon = &qqs_i28_restore; s.label = TR("恢復預設", "Defaults"); s.fg = C_STOP; s.border = C_STOP; s.bg = C_STOPBG;
    button(162, 150, 154, 84, s, reset_confirm);
  }

  static void go_touch_cal() { ui.goto_screen(touch_screen_calibration); }
  void go_info()             { ui.goto_screen(info_screen); }
  static void go_reset()     { ui.goto_screen(reset_screen); }

  static void settings_screen() {
    static millis_t next_ms = 0;
    save_feedback_poll();
    if (!live(next_ms, 60000)) return;     // kept alive so the save feedback can time out
    touch.clear();
    header(TR("設定", "Settings"), go_home_screen);
    save_button(258, 3, 58, HEADER_H - 7, set_save);

    struct Tile { const qqs_bitmap_t *icon; const char *label; const char *sub; screenFunc_t cb; };
    const Tile tiles[12] = {
      // v3.2.46: grouped (George found Wi-Fi and the repeatability test hidden under Info); the tuning wizard
      // after G-code so it is not hit by accident; touch calibration a tile of its own
      { &qqs_i18_target,          TR("校準", "Calibrate"), nullptr,  go_calib },
      { &qqs_i18_focus_centered,  TR("檢測", "Checks"), nullptr,  go_checks },
      { &qqs_i18_info_circle,     TR("韌體", "System"), nullptr,  go_info },
      { &qqs_i18_wifi,            "Wi-Fi",    nullptr,  go_wifi },
      { &qqs_i18_chart_line,      TR("PID 調整", "PID Tune"), nullptr,  go_pid },
      { &qqs_i18_adjustments,     TR("機器參數", "Machine"), nullptr,  go_params },
      { &qqs_i18_toggle_right,    TR("功能開關", "Features"), nullptr,  go_toggles },
      { &qqs_i18_terminal_2,      "G-code",   nullptr,  go_term },
      { &qqs_i18_wand,            TR("調校精靈", "Wizard"), nullptr,  go_wz },   // v3.3.0 tuning wizard; v3.2.47 wand icon (George: not the settings gear)
      { &qqs_i18_hand_finger,     TR("觸控校準", "Touch"), nullptr,  go_touch_cal },
      { &qqs_i18_restore,         TR("恢復預設", "Defaults"), nullptr,  go_reset },
      { nullptr,                  nullptr,    nullptr,  nullptr },
    };
    for (uint8_t i = 0; i < 12; i++) {
      if (!tiles[i].label) continue;
      Btn b; b.icon = tiles[i].icon; b.label = tiles[i].label; b.sub = tiles[i].sub;
      b.enabled = tiles[i].cb != nullptr;
      button(4 + (i % 4) * 79, 36 + (i / 4) * 68, 75, 64, b, tiles[i].cb);
    }
  }

  // =========================================================================
  // Status cards (nozzle / bed / fan)
  // =========================================================================

  static void temp_card(int16_t x, int16_t y, int16_t w, int16_t h, bool compact,
                        const qqs_bitmap_t &icon, const char *label, int16_t cur, int16_t target, screenFunc_t cb) {
    const bool heating = target > 0;
    const uint16_t vc = cur >= 50 ? C_HOT : (heating ? C_WARN : C_TEXT);
    canvas(x, y, w, h, C_TILE);
    frame(0, 0, w, h, heating ? C_ACCENT : C_BORDER);
    bitmap(6, 5, icon, heating ? C_ACCENT : C_MUTED, C_TILE);
    char v[12]; sprintf_P(v, PSTR("%d°"), cur);
    char t[12];
    if (heating) sprintf_P(t, PSTR("→%d°"), target); else strcpy(t, TR("關", "Off"));
    // v3.4.5: in the compact card (print screen) label and target share the top row; English
    // "Hotend" ran into "→215°". Drop the label when they'd touch (the icon already says which).
    if (!compact || 28 + width(F_S, label) + 4 <= w - 6 - width(F_S, t))
      text(28, 4, F_S, C_MUTED, C_TILE, label);
    if (compact) {
      text_r(w - 6, 4, F_S, heating ? C_ACCENT : C_DIM, C_TILE, t);
      text(8, 22, F_M, vc, C_TILE, v);
    }
    else {
      text(8, 24, F_L, vc, C_TILE, v);
      text_r(w - 6, h - F_S.height - 4, F_S, heating ? C_ACCENT : C_DIM, C_TILE, t);
    }
    touch.add_control(BUTTON, x, y, w, h, (intptr_t)cb);
  }

  static void fan_card(int16_t x, int16_t y, int16_t w, int16_t h, bool compact) {
    const int16_t p = get_fan();
    canvas(x, y, w, h, C_TILE);
    frame(0, 0, w, h, p ? C_COLD : C_BORDER);
    bitmap(6, 5, qqs_i18_propeller, p ? C_COLD : C_MUTED, C_TILE);
    text(28, 4, F_S, C_MUTED, C_TILE, TR("風扇", "Fan"));
    if (compact) text(8, 22, F_M, p ? C_TEXT : C_MUTED, C_TILE, p ? fmt_int(p, "%") : TR("關", "Off"));
    else         text(8, 24, F_L, p ? C_TEXT : C_MUTED, C_TILE, p ? fmt_int(p, "%") : TR("關", "Off"));
    touch.add_control(BUTTON, x, y, w, h, (intptr_t)go_fan);
  }

  static void cards(int16_t y, int16_t h, bool compact) {
    temp_card(4,   y, 101, h, compact, qqs_i18_temperature, TR("噴頭", "Hotend"), thermalManager.wholeDegHotend(0), thermalManager.degTargetHotend(0), go_nozzle);
    temp_card(110, y, 101, h, compact, qqs_i18_bed,         TR("熱床", "Bed"), thermalManager.wholeDegBed(),     thermalManager.degTargetBed(),      go_bed);
    fan_card (216, y, 100, h, compact);
  }

  // =========================================================================
  // Home (idle) screen
  // =========================================================================

  static void home_screen() {
    cards(TOP_H + 4, 58, false);

    struct Tile { const qqs_bitmap_t *icon; const char *label; const char *sub; screenFunc_t cb; };
    static char preheat_sub[12];
    sprintf_P(preheat_sub, TR("%d／%d", "%d/%d"), PREHEAT_NOZZLE, PREHEAT_BED);
    const Tile tiles[8] = {
      { &qqs_i28_printer,        TR("列印", "Print"),   nullptr,     act_print    },
      { &qqs_i28_flame,          TR("預熱", "Preheat"),   preheat_sub, act_preheat  },
      { &qqs_i28_snowflake,      TR("降溫", "Cool"),   nullptr,     act_cool     },
      { &qqs_i28_home,           TR("歸零", "Home"),   nullptr,     act_home     },
      { &qqs_i28_arrows_move,    TR("移動", "Move"),   nullptr,     act_move     },
      { &qqs_i28_arrows_down_up, TR("進退料", "Filament"), nullptr,     act_filament },
      { &qqs_i28_terminal_2,     "G-code", nullptr,     go_term      },
      { &qqs_i28_settings,       TR("設定", "Settings"),   nullptr,     act_settings },
    };
    for (uint8_t i = 0; i < 8; i++) {
      const int16_t col = i % 4, row = i / 4;
      Btn b; b.icon = tiles[i].icon; b.label = tiles[i].label; b.sub = tiles[i].sub;
      b.enabled = tiles[i].cb != nullptr;
      button(4 + col * 79, 90 + row * 75, 75, 71, b, tiles[i].cb);
    }
  }

  // M2012, asked by the Wi-Fi module (QQS1.1+) for its web page: what the printing screen shows, in two short
  // lines (the module reads reply lines into 100-byte buffers):
  //   QQS s=<0 idle 1 printing 2 heating 3 paused 4 stopping> p=<%> e=<s> r=<s, -1 unknown> t=<0.1°>/<°> b=<0.1°>/<°>
  //       f=<fan %> v=<speed %> w=<flow %> z=<Z babystep, 0.01 mm> a=<1 animation off>
  //   QQSN <file name>   (only while a job runs; UTF-8 long name, see card.qqs_job_lfn)
  void wifi_status(void (*out)(const char *)) {
    char b[128];
    const bool active = printingIsActive(), paused = printingIsPaused();
    const uint8_t st = stopping && (active || paused) ? 4 : paused ? 3 : active ? (wait_for_heatup ? 2 : 1) : 0;
    long rem = -1;
    #if ENABLED(SHOW_REMAINING_TIME)
      if (st) { const uint32_t r = ui.get_remaining_time(); if (r) rem = long(r); }
    #endif
    snprintf_P(b, sizeof(b), PSTR("QQS s=%u p=%u e=%lu r=%ld t=%d/%d b=%d/%d f=%d v=%d w=%d z=%d a=%u h=%u u=%u%c\n"),
      st, st ? ui.get_progress_percent() : 0, st ? (unsigned long)print_job_timer.duration() : 0UL, rem,
      int(thermalManager.degHotend(0) * 10), int(thermalManager.degTargetHotend(0)),
      #if HAS_HEATED_BED
        int(thermalManager.degBed() * 10), int(thermalManager.degTargetBed()),
      #else
        0, 0,
      #endif
      get_fan(), feedrate_percentage, planner.flow_percentage[0], int(lroundf(bs_total * 100)), qqs_settings.anim_off ? 1 : 0,
      qqs_wdiag.hs_req && !qqs_wdiag.hs_bad,   // v3.4.5: h=1 = uploads run at 4 Mbps (the board says so per upload)
      qqs_wdiag.up_count, qqs_wdiag.up_reason ? qqs_wdiag.up_reason : '-');   // v3.4.7: uploads so far + how the last one ended (qqs_wifi_diag.h)
    out(b);
    // The name is taken once, on the first poll of a job: card.longFilename / filename are CardReader's scratch
    // buffers and any later directory listing (M20 from a slicer, ...) overwrites them. The module polls every
    // 2-5 s whether or not a page is open, so the first poll comes right after the job starts.
    // card.qqs_job_lfn is the long name in UTF-8 read when the file was opened (Marlin's own long name turns CJK
    // into '_'). The module (QQS1.2+) takes lines up to 1 KB; the name is cut on a character boundary anyway.
    static char jn[QQS_JOB_LFN] = "";
    static uint8_t prev = 0;
    if (st && !prev) {
      const char *n = card.qqs_job_lfn[0] ? card.qqs_job_lfn : card.longFilename[0] ? card.longFilename : card.filename;
      size_t len = strlen(n);
      if (len > sizeof(jn) - 1) { len = sizeof(jn) - 1; while (len && (uint8_t(n[len]) & 0xC0) == 0x80) len--; }   // not inside a UTF-8 character
      for (size_t i = 0; i < len; i++) { const char c = n[i]; jn[i] = (c == '\r' || c == '\n') ? ' ' : c; }
      jn[len] = '\0';
    }
    prev = st;
    if (st) { char nb[QQS_JOB_LFN + 8]; snprintf_P(nb, sizeof(nb), PSTR("QQSN %s\n"), jn); out(nb); }
  }

  // =========================================================================
  // Printing screen
  // =========================================================================

  #if ENABLED(BABYSTEPPING)
    #if ENABLED(QQS_ZADJ)
      // QQS-Pro: through the planner (qqs_zadj.h); only the accepted amount counts. Not while stopping (the
      // stop sequence homes, which clears it). With nothing queued, sys_poll() sends M2018 to move now.
      static void bs_step(const float mm) {
        if (stopping) return;
        bs_total += qqs_zadj::request(mm);
        qqs_zadj::nudge_req = true;
        redraw();
      }
    #else
      static void bs_step(const float mm) { babystep.add_mm(Z_AXIS, mm); bs_total += mm; redraw(); }
    #endif
    static void bs_down() { bs_step(-0.02f); }
    static void bs_up()   { bs_step(+0.02f); }
  #endif

  static void act_pause() {
    if (stopping || !card.isFileOpen()) return;
    if (printingIsPaused()) {
      if (thermalManager.degTargetHotend(0) < EXTRUDE_MINTEMP) { ui.set_status(TR("噴頭沒在加熱，先把溫度設回去", "Hotend is off, set the temp first")); redraw(); return; }
      if (planner.has_blocks_queued()) { ui.set_status(TR("忙碌中，請稍候", "Busy, please wait")); redraw(); return; }   // v3.4.5: still loading
      if (run("M2001")) ui.set_status(TR("回到原位…", "Returning…"));
    }
    else                    { if (run("M2000")) ui.set_status(TR("停靠中…", "Parking…")); }
    redraw();
  }

  // Pause / resume / stop from the Wi-Fi module's web page (M2015, qqs_wifi_web.cpp): the same actions as
  // the buttons above, refused the same way. 1 pause, 2 resume, 3 stop. Returns the QQSC code.
  uint8_t wifi_ctl(const uint8_t a) {
    if (a < 1 || a > 3) return 5;
    if (stopping) return 2;
    if (a == 3) {
      if (!(printingIsActive() || printingIsPaused() || card.isFileOpen())) return 1;
      stop_confirm();
      return 0;
    }
    if (!card.isFileOpen()) return 1;
    if ((a == 1) == printingIsPaused()) return 3;
    if (a == 2 && thermalManager.degTargetHotend(0) < EXTRUDE_MINTEMP) return 4;
    if (a == 2 && planner.has_blocks_queued()) return 6;   // v3.4.5: a load / unload from the Filament page still running
    if (!run(a == 1 ? "M2000" : "M2001")) return 6;
    ui.set_status(a == 1 ? TR("停靠中…", "Parking…") : TR("回到原位…", "Returning…"));
    redraw();
    return 0;
  }

  // =========================================================================
  // Printing animation: she paints a flower along a toolpath as the print progresses
  // (assets from qqs_tools/gen_anim.py; drawn on the status screen and ticked from tft_idle)
  // =========================================================================

  #define ANIM_X 0
  #define ANIM_Y TOP_H
  #define ANIM_TICK_MS 250

  static uint8_t anim_tick = 0;
  static uint8_t flower_buf[(QQS_ANIM_FLOWER_W + 1) / 2 * QQS_ANIM_FLOWER_H];
  static const qqs_bitmap_t flower_bm = { QQS_ANIM_FLOWER_W, QQS_ANIM_FLOWER_H, 4, flower_buf };

  // The flower is a loop, not a progress bar: draw it in LOOP_DRAW ticks, hold it LOOP_HOLD ticks, start over.
  #define LOOP_DRAW 32    // 8 s at 250 ms
  #define LOOP_HOLD 8     // 2 s
  static uint8_t loop_pos = 0;
  static bool print_layout = false;   // the printing screen (not home) is what's on the display

  // Layers take (ox, oy): the top-left of the canvas they are drawn into, in animation coordinates.
  // fill() takes unsigned coordinates, so nozzle / steam must only be drawn into a canvas that contains them.

  static void anim_flower(const int16_t ox, const int16_t oy, const uint8_t p8) {
    uint8_t *o = flower_buf;
    const uint8_t *lv = qqs_anim_flower_lvl, *od = qqs_anim_flower_ord;
    for (uint8_t y = 0; y < QQS_ANIM_FLOWER_H; y++) {
      for (uint8_t x = 0; x < QQS_ANIM_FLOWER_W; x += 2) {
        const uint8_t a = (*od++ <= p8) ? *lv : 0; lv++;
        uint8_t b = 0;
        if (x + 1 < QQS_ANIM_FLOWER_W) { b = (*od++ <= p8) ? *lv : 0; lv++; }
        *o++ = uint8_t((a << 4) | b);
      }
    }
    // dark line on the orange canvas
    bitmap(QQS_ANIM_FLOWER_X - ox, QQS_ANIM_FLOWER_Y - oy, flower_bm, C_BG, C_ACCENT);
  }

  static void anim_nozzle(const int16_t ox, const int16_t oy, const uint8_t p8, const bool blink) {
    if (!(p8 > 0 && p8 < 254) || (blink && (anim_tick & 1))) return;
    int8_t i = -1;
    for (uint8_t k = 0; k < QQS_ANIM_NOZZLE_N; k++) if (qqs_anim_nozzle[k].ord <= p8) i = k;
    if (i < 0) return;
    const int16_t nx = qqs_anim_nozzle[i].x - ox, ny = qqs_anim_nozzle[i].y - oy;
    fill(nx - 2, ny - 1, 5, 3, C_BG);
    fill(nx - 1, ny - 2, 3, 5, C_BG);
    fill(nx, ny, 1, 1, C_ACCENT);
  }

  static void anim_steam(const int16_t ox, const int16_t oy) {
    for (uint8_t j = 0; j < 2; j++) {
      const float x0 = j ? QQS_ANIM_STEAM_X1 : QQS_ANIM_STEAM_X0;
      for (int16_t y = QQS_ANIM_STEAM_Y0; y < QQS_ANIM_STEAM_Y1; y++) {
        const float x = x0 + QQS_ANIM_STEAM_AMP * sinf(y / QQS_ANIM_STEAM_PERIOD + anim_tick * 1.3f + j * 0.8f);
        fill(int16_t(x) - 1 - ox, y - oy, 2, 1, C_ACCENT);
      }
    }
  }

  static void anim_arm(const int16_t ox, const int16_t oy, const uint8_t f) {
    static const qqs_bitmap_t * const arm_mask[3] = { &qqs_anim_arm0_mask, &qqs_anim_arm1_mask, &qqs_anim_arm2_mask };
    static const qqs_bitmap_t * const arm_art[3]  = { &qqs_anim_arm0, &qqs_anim_arm1, &qqs_anim_arm2 };
    bitmap(QQS_ANIM_ARM_X - ox, QQS_ANIM_ARM_Y - oy, *arm_mask[f], C_BG, C_BG);
    bitmap(QQS_ANIM_ARM_X - ox, QQS_ANIM_ARM_Y - oy, *arm_art[f], C_ACCENT, C_BG);
  }

  // full: the whole 214x87 box (printing screen redraw). Otherwise only the parts that move:
  // flower + nozzle + arm, steam, and the "!" when its blink state flips (~25% of the pixels).
  void anim_draw(const bool full) {
    // Waiting for M109/M190: she holds still (steam and "!" keep going). Painting starts with the moves.
    const bool still = qqs_settings.anim_off,                  // feature switch: a still picture
               waiting = !still && printingIsActive() && wait_for_heatup,
               running = !still && printingIsActive() && !stopping && !waiting;
    const uint8_t p8 = (still || loop_pos >= LOOP_DRAW) ? 254 : uint8_t(uint16_t(loop_pos) * 254 / LOOP_DRAW);
    const bool bang_off = (running || waiting) && (anim_tick % 12) >= 10;
    static const uint8_t swing[4] = { 0, 1, 2, 1 };
    const uint8_t f = running ? swing[anim_tick & 3] : 0;
    static bool last_bang_off = false;

    if (full) {
      canvas(ANIM_X, ANIM_Y, QQS_ANIM_W, QQS_ANIM_H, C_BG);
      bitmap(0, 0, qqs_anim_bg, C_ACCENT, C_BG);
      if (bang_off) bitmap(QQS_ANIM_BANG_X, QQS_ANIM_BANG_Y, qqs_anim_bang_mask, C_BG, C_BG);
      anim_flower(0, 0, p8);
      anim_nozzle(0, 0, p8, running);
      anim_steam(0, 0);
      anim_arm(0, 0, f);
      last_bang_off = bang_off;
      return;
    }

    canvas(ANIM_X + QQS_ANIM_RMAIN_X, ANIM_Y + QQS_ANIM_RMAIN_Y, QQS_ANIM_RMAIN_W, QQS_ANIM_RMAIN_H, C_BG);
    bitmap(0, 0, qqs_anim_bg_main, C_ACCENT, C_BG);
    anim_flower(QQS_ANIM_RMAIN_X, QQS_ANIM_RMAIN_Y, p8);
    anim_nozzle(QQS_ANIM_RMAIN_X, QQS_ANIM_RMAIN_Y, p8, running);
    anim_arm(QQS_ANIM_RMAIN_X, QQS_ANIM_RMAIN_Y, f);

    canvas(ANIM_X + QQS_ANIM_RSTEAM_X, ANIM_Y + QQS_ANIM_RSTEAM_Y, QQS_ANIM_RSTEAM_W, QQS_ANIM_RSTEAM_H, C_BG);
    bitmap(0, 0, qqs_anim_bg_steam, C_ACCENT, C_BG);
    anim_steam(QQS_ANIM_RSTEAM_X, QQS_ANIM_RSTEAM_Y);

    if (bang_off != last_bang_off) {
      canvas(ANIM_X + QQS_ANIM_RBANG_X, ANIM_Y + QQS_ANIM_RBANG_Y, QQS_ANIM_RBANG_W, QQS_ANIM_RBANG_H, C_BG);
      bitmap(0, 0, qqs_anim_bg_bang, C_ACCENT, C_BG);
      if (bang_off) bitmap(QQS_ANIM_BANG_X - QQS_ANIM_RBANG_X, QQS_ANIM_BANG_Y - QQS_ANIM_RBANG_Y, qqs_anim_bang_mask, C_BG, C_BG);
      last_bang_off = bang_off;
    }
  }

  // Called from MarlinUI::tft_idle(): redraw just the animation box, a few times a second.
  void anim_idle() {
    static millis_t next_ms = 0;
    const millis_t now = millis();
    if (PENDING(now, next_ms)) return;
    if (!ui.on_status_screen() || !print_layout || qqs_settings.anim_off) return;
    if (!tft.queue.is_empty()) return;                            // previous frame still being sent
    const bool waiting = wait_for_heatup;                         // M109/M190: nothing moves, drawing is free
    if (printingIsActive() && !waiting && planner.movesplanned() < 3) return; // planner starving (or homing): skip a frame
    next_ms = now + ANIM_TICK_MS;
    anim_tick++;
    if (printingIsActive() && !stopping && !waiting && ++loop_pos >= LOOP_DRAW + LOOP_HOLD) loop_pos = 0;  // frozen while paused / heating
    anim_draw(false);
  }

  // =========================================================================
  // Printing screen
  // =========================================================================

  static void printing_screen() {
    // Animation (left) + progress (right)
    anim_draw(true);
    const uint8_t pct = ui.get_progress_percent();
    {
      constexpr int16_t px = QQS_ANIM_W, pw = TFT_WIDTH - QQS_ANIM_W;
      canvas(px, TOP_H, pw, QQS_ANIM_H, C_BG);
      text_r(pw - 6, 4, F_XL, C_TEXT, C_BG, fmt_int(pct, "%"));
      char buf[24];
      duration_t elapsed = print_job_timer.duration();
      sprintf_P(buf, TR("已印 %s", "Elapsed %s"), fmt_hm(elapsed.value));
      text_r(pw - 6, 52, F_S, C_TEXT, C_BG, buf);
      #if ENABLED(SHOW_REMAINING_TIME)
        const uint32_t rem = ui.get_remaining_time();
        if (rem) sprintf_P(buf, TR("剩餘 %s", "Left %s"), fmt_hm(rem)); else strcpy(buf, TR("剩餘 --:--", "Left --:--"));
        text_r(pw - 6, 68, F_S, C_MUTED, C_BG, buf);
      #endif
    }
    canvas(0, TOP_H + QQS_ANIM_H + 1, TFT_WIDTH, 6, C_BG);
    fill(6, 0, TFT_WIDTH - 12, 5, QRGB(0x33, 0x33, 0x33));
    if (pct) fill(6, 0, (TFT_WIDTH - 12) * _MIN(pct, 100) / 100, 5, C_ACCENT);

    cards(119, 44, true);

    // Speed / flow / Z babystep
    constexpr int16_t ry = 167, rh = 34;
    {
      char sb[16]; sprintf_P(sb, TR("速度 %d%%", "Speed %d%%"), feedrate_percentage);
      Btn b; b.label = sb; b.font = &F_S;
      if (feedrate_percentage != 100) b.border = C_WARN;
      button(4, ry, 76, rh, b, go_speed);
    }
    {
      char fb[16]; sprintf_P(fb, TR("流量 %d%%", "Flow %d%%"), planner.flow_percentage[0]);
      Btn b; b.label = fb; b.font = &F_S;
      if (planner.flow_percentage[0] != 100) b.border = C_WARN;
      button(84, ry, 76, rh, b, go_flow);
    }
    #if ENABLED(BABYSTEPPING)
      {
        Btn m; m.icon = &qqs_i18_minus;  button(164, ry, 44, rh, m, bs_down);
        canvas(208, ry, 64, rh, C_BG);
        text_c(0, 0, 64, F_S, C_MUTED, C_BG, TR("Z 微調", "Z adjust"));
        text_c(0, 16, 64, F_S, bs_total == 0 ? C_TEXT : C_WARN, C_BG, fmt_signed2(bs_total));
        Btn p; p.icon = &qqs_i18_plus;   button(272, ry, 44, rh, p, bs_up);
      }
    #endif

    // Pause / stop. v3.4.5: "Pause / Filament"; once paused: Resume | Filament | Stop
    constexpr int16_t by = 205, bh = TFT_HEIGHT - by - 2;
    const bool paused = printingIsPaused();
    if (paused) {
      { Btn b; b.label = TR("繼續", "Resume"); b.enabled = !stopping && card.isFileOpen(); b.fg = C_OK; b.border = C_OK; button(4, by, 101, bh, b, act_pause); }
      { Btn b; b.label = TR("換料", "Filament"); b.enabled = !stopping; button(109, by, 102, bh, b, act_filament); }
      { Btn b; b.label = stopping ? TR("停止中…", "Stop…") : TR("停止", "Stop"); b.fg = C_STOP; b.border = C_STOP; b.enabled = !stopping; button(215, by, 101, bh, b, go_stop); }
    }
    else {
      { Btn b; b.label = TR("暫停／換料", "Pause / Filament"); b.enabled = !stopping && card.isFileOpen(); button(4, by, 154, bh, b, act_pause); }
      { Btn b; b.label = stopping ? TR("停止中…", "Stop…") : TR("停止", "Stop"); b.fg = C_STOP; b.border = C_STOP; b.enabled = !stopping; button(162, by, 154, bh, b, go_stop); }
    }
  }

  // =========================================================================
  // Entry point
  // =========================================================================

  void status_screen() {
    touch.clear();

    const bool job = job_active();
    if (job && !job_was_running) { bs_total = 0; loop_pos = 0; }   // new job
    if (!job && job_was_running && ABS(bs_total) > 0.001f) {     // job over with Z babystepping: offer to keep it
      const float t = bs_total;
      bs_total = 0;
      job_was_running = false;
      stopping = false;
      open_bs_prompt(t);
      return;
    }
    job_was_running = job;
    if (!job) stopping = false;

    // Home and printing share the status screen, so Marlin doesn't clear between them:
    // wipe everything under the top bar when the layout flips, or the old one shows through the gaps.
    const bool want_print = job || stopping;
    static int8_t last_layout = -1;
    if (last_layout != int8_t(want_print)) {
      tft.fill(0, TOP_H, TFT_WIDTH, TFT_HEIGHT - TOP_H, C_BG);
      last_layout = want_print;
    }
    print_layout = want_print;

    top_bar();
    if (want_print) printing_screen(); else home_screen();
  }

} // namespace qqs

#endif // QQS_UI
