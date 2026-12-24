/**
 * QQS-Pro v3.2.8 UI — the screens Marlin opens by itself, in the QQS style (Marlin's own menus are no
 * longer built): filament change / pause messages (M600, M125, M701, M702, runout), the generic
 * "waiting for the user" screen (M0 / M1 / host prompts), the power-loss resume prompt (M1000 S),
 * the EEPROM mismatch prompt, the texts of the touch calibration and the kill screen.
 *
 * The flow logic stays Marlin's (feature/pause.cpp etc.): these screens only show the state and answer
 * the way Marlin's menus did — clear wait_for_user, or set pause_menu_response.
 *
 * Every Chinese string here is collected by qqs_tools/gen_assets.py (re-run it after text changes).
 */
#include "../../../inc/MarlinConfig.h"

#if ENABLED(QQS_UI)

#include "qqs_ui_priv.h"
#include "qqs_motion.h"
#include "qqs_settings.h"

bool qqs_hold_motors();   // qqs_ui_tools.cpp

// v3.4.5: measure instead of guess (GPT memory review). At the very start of setup() the RAM between the end
// of the static data and the stack is painted with a pattern; qqs_stack_free() counts how much of it, from
// the heap's top upward, the stack has never reached. Also the cause of the last reset, read before Marlin
// clears the flags. Both on the System page.
extern "C" char _end;
static constexpr uint32_t QQS_PAINT = 0xC5A3C5A3;
static uint32_t *qqs_paint_lo, *qqs_paint_hi;
uint8_t qqs_reset_cause;   // 'W' watchdog, 'S' software, 'P' power on, 'R' reset pin, 0 unknown
void qqs_boot_paint() {
  const uint32_t csr = RCC->CSR;   // power-on sets PINRSTF too: check POR before PIN
  qqs_reset_cause = (csr & (RCC_CSR_IWDGRSTF | RCC_CSR_WWDGRSTF)) ? 'W' : (csr & RCC_CSR_SFTRSTF) ? 'S'
                  : (csr & RCC_CSR_PORRSTF) ? 'P' : (csr & RCC_CSR_PINRSTF) ? 'R' : 0;
  uint32_t sp;
  __asm volatile ("mov %0, sp" : "=r" (sp));
  // from the heap's current top, not _end: static constructors may already have malloc'ed something there
  qqs_paint_lo = (uint32_t *)((_MAX(uint32_t(&_end), uint32_t(_sbrk(0))) + 3) & ~3UL);
  qqs_paint_hi = (uint32_t *)((sp - 512) & ~3UL);   // well clear of setup()'s own frame and any interrupt
  for (uint32_t *p = qqs_paint_lo; p < qqs_paint_hi; p++) *p = QQS_PAINT;
}
uint32_t qqs_stack_free() {   // bytes never touched since boot (0 if the paint never ran)
  uint32_t *p = (uint32_t *)((uint32_t(_sbrk(0)) + 3) & ~3UL);
  if (p < qqs_paint_lo) p = qqs_paint_lo;
  uint32_t n = 0;
  while (p < qqs_paint_hi && *p == QQS_PAINT) { p++; n++; }
  return n * 4;
}
#include "../tft.h"
#include "../touch.h"
#include "../../../module/temperature.h"
#include "../../../module/settings.h"
#include "../../../module/planner.h"
#include "../../../module/stepper.h"
#if ENABLED(DELTA)
  #include "../../../module/delta.h"
#endif
#include "../../../feature/bedlevel/bedlevel.h"
#include "../../../gcode/queue.h"
#include "../../../module/printcounter.h"
#if ENABLED(MKS_WIFI)
  #include "qqs_wifi_diag.h"
#endif
#if ENABLED(ADVANCED_PAUSE_FEATURE)
  #include "../../../feature/pause.h"
#endif
#if HAS_FILAMENT_SENSOR
  #include "../../../feature/runout.h"
#endif
#if ENABLED(POWER_LOSS_RECOVERY)
  #include "../../../feature/powerloss.h"
#endif
#if HAS_SOUND
  #include "../../../libs/buzzer.h"
#endif

extern bool wait_for_user;
#if ENABLED(TOUCH_SCREEN_CALIBRATION)
  void touch_screen_calibration();   // menu_touch_screen.cpp (settings tile, long press)
#endif

uint16_t qqs_tftq_wraps, qqs_tft_unstuck;
#if ENABLED(QQS_UI)
  extern bool qqs_leveling_at_boot;   // module/settings.cpp (v3.2.28)
#endif

namespace qqs {

  // Title bar without a back button (these screens are left by answering them)
  static void bar(const char *title) {
    canvas(0, 0, TFT_WIDTH, HEADER_H, C_BAR);
    text_c(0, (HEADER_H - F_M.height) / 2, TFT_WIDTH, F_M, C_TEXT, C_BAR, title);
    fill(0, HEADER_H - 1, TFT_WIDTH, 1, C_BORDER);
  }

  // Own canvas (absolute y), so a temperature change redraws only this line
  static void nozzle_line(const int16_t y) {
    canvas(0, y, TFT_WIDTH, 22, C_BG);
    char v[32];
    const int16_t t = thermalManager.degTargetHotend(0);
    if (t) sprintf_P(v, TR("噴頭 %d°／%d°", "Hotend %d°/%d°"), thermalManager.wholeDegHotend(0), t);
    else   sprintf_P(v, TR("噴頭 %d°（關）", "Hotend %d° (off)"), thermalManager.wholeDegHotend(0));
    text_c(0, 0, TFT_WIDTH, F_M, t && thermalManager.wholeDegHotend(0) + 5 < t ? C_WARN : C_TEXT, C_BG, v);
  }
  static uint16_t temp_sig() { return uint16_t((thermalManager.wholeDegHotend(0) & 0x1FF) | (uint16_t(thermalManager.degTargetHotend(0) > 0) << 15)); }

  static void user_go() { wait_for_user = false; redraw(); }

  // =========================================================================
  // Filament change / pause messages (MarlinUI::pause_show_message below)
  // =========================================================================

  #if ENABLED(ADVANCED_PAUSE_FEATURE)

    static PauseMessage pz_msg = PAUSE_MESSAGE_STATUS;
    static uint32_t pz_sig = 0xFFFFFFFF;

    static void pz_more()   { pause_menu_response = PAUSE_RESPONSE_EXTRUDE_MORE; redraw(); }
    static void pz_resume() { pause_menu_response = PAUSE_RESPONSE_RESUME_PRINT; redraw(); }
    #if HAS_FILAMENT_SENSOR
      static void pz_sensor_off() { runout.enabled = false; runout.reset(); pz_sig = 0xFFFFFFFF; redraw(); }
    #endif

    static void pause_screen() {
      static millis_t next_ms = 0;
      ui.defer_status_screen();
      const bool draw = live(next_ms, 500);
      #if HAS_FILAMENT_SENSOR
        const bool still_out = pz_msg == PAUSE_MESSAGE_OPTION && runout.filament_ran_out;
      #else
        constexpr bool still_out = false;
      #endif
      const uint32_t sig = (uint32_t(pz_msg) << 24) | (uint32_t(wait_for_user) << 23) | (uint32_t(still_out) << 22)
                         | (uint32_t(thermalManager.degTargetHotend(0) & 0x3FF) << 10);
      static uint16_t tsig = 0xFFFF;
      if (!draw) return;
      if (sig == pz_sig) {                       // same state: only the temperature line
        if (temp_sig() != tsig) { tsig = temp_sig(); nozzle_line(HEADER_H + 92); }
        return;
      }
      pz_sig = sig; tsig = temp_sig();

      const char *title;
      switch (pause_mode) {
        case PAUSE_MODE_LOAD_FILAMENT:   title = TR("進料", "Load"); break;
        case PAUSE_MODE_UNLOAD_FILAMENT: title = TR("退料", "Unload"); break;
        case PAUSE_MODE_PAUSE_PRINT:     title = TR("暫停", "Pause"); break;
        default:                         title = TR("換料", "Filament Change"); break;
      }
      const char *msg = "", *hint = nullptr, *btn = nullptr;
      switch (pz_msg) {
        case PAUSE_MESSAGE_PARKING:  msg = TR("移到停放位置…", "Moving to park…"); break;
        case PAUSE_MESSAGE_CHANGING: msg = TR("準備換料…", "Preparing…"); break;
        case PAUSE_MESSAGE_UNLOAD:   msg = TR("退料中…", "Unloading…"); break;
        case PAUSE_MESSAGE_WAITING:  msg = TR("已暫停", "Paused"); hint = TR("按「繼續」接著印", "Tap Resume to continue"); btn = TR("繼續", "Resume"); break;
        case PAUSE_MESSAGE_INSERT:   msg = TR("請放入新的料", "Insert new filament"); hint = TR("料頭插到擠出機，再按「繼續」", "Feed it to the extruder, tap Resume"); btn = TR("繼續", "Resume"); break;
        case PAUSE_MESSAGE_LOAD:     msg = TR("進料中…", "Loading…"); break;
        case PAUSE_MESSAGE_PURGE:    msg = TR("擠出清料中…", "Purging…"); hint = TR("出來的顏色對了可以先停", "Stop once the color is right"); btn = TR("停止擠出", "Stop Purge"); break;
        case PAUSE_MESSAGE_RESUME:   msg = TR("準備繼續列印…", "Resuming…"); break;
        case PAUSE_MESSAGE_HEAT:     msg = TR("噴頭已降溫", "Hotend cooled down"); hint = TR("按「加熱」回到原本的溫度", "Tap Heat to restore the temp"); btn = TR("加熱", "Heat"); break;
        case PAUSE_MESSAGE_HEATING:  msg = TR("噴頭加熱中，請稍候…", "Hotend heating, please wait…"); break;
        case PAUSE_MESSAGE_OPTION:   msg = still_out ? TR("感測器還是顯示沒料", "Sensor still reads empty") : TR("要再擠一點，還是繼續？", "Purge more, or resume?");
                                     hint = still_out ? TR("沒有斷料感測器就把它關掉", "No runout sensor? Turn it off") : nullptr; break;
        default: break;
      }

      touch.clear();
      bar(title);
      canvas(0, HEADER_H, TFT_WIDTH, 146, C_BG);
      text_c(0, 22, TFT_WIDTH, F_M, C_TEXT, C_BG, msg);
      if (hint) text_c(0, 52, TFT_WIDTH, F_S, C_MUTED, C_BG, hint);
      nozzle_line(HEADER_H + 92);

      if (pz_msg == PAUSE_MESSAGE_OPTION) {
        Btn m; m.icon = &qqs_i18_arrow_big_down_lines; m.label = TR("再擠一點", "Purge More");
        button(4, 180, 154, 56, m, pz_more);
        #if HAS_FILAMENT_SENSOR
          if (still_out) {
            Btn s; s.icon = &qqs_i18_toggle_right; s.label = TR("關閉感測器", "Sensor Off"); s.fg = C_WARN; s.border = C_WARN;
            button(162, 180, 154, 56, s, pz_sensor_off);
            return;
          }
        #endif
        Btn r; r.icon = &qqs_i18_player_play; r.label = TR("繼續", "Resume"); r.fg = C_ACCENT; r.border = C_ACCENT;
        button(162, 180, 154, 56, r, pz_resume);
      }
      else if (btn && wait_for_user) {
        Btn b; b.icon = pz_msg == PAUSE_MESSAGE_HEAT ? &qqs_i18_flame : pz_msg == PAUSE_MESSAGE_PURGE ? &qqs_i18_player_stop : &qqs_i18_player_play;
        b.label = btn; b.fg = C_ACCENT; b.border = C_ACCENT;
        button(4, 180, 312, 56, b, user_go);
      }
      else canvas(0, 180, TFT_WIDTH, 56, C_BG);
    }

    void pause_show(const uint8_t message) {
      pz_msg = PauseMessage(message);
      if (pz_msg == PAUSE_MESSAGE_OPTION) pause_menu_response = PAUSE_RESPONSE_WAIT_FOR;
      if (pz_msg == PAUSE_MESSAGE_STATUS) { ui.return_to_status(); return; }
      pz_sig = 0xFFFFFFFF;
      ui.defer_status_screen();
      if (ui.currentScreen != pause_screen) ui.goto_screen(pause_screen); else redraw();
    }

    static bool in_pause_screen() { return ui.currentScreen == pause_screen; }

  #else
    static bool in_pause_screen() { return false; }
  #endif // ADVANCED_PAUSE_FEATURE

  // =========================================================================
  // Waiting for the user outside the pause screens: M0 / M1, probe deploy / stow (PAUSE_BEFORE_DEPLOY_STOW),
  // end of an SD print (M1001 with PRINTER_EVENT_LEDS waits up to PE_LEDS_COMPLETED_TIME).
  // Leaves to the screen it interrupted once wait_for_user is cleared (button, M108, timeout).
  // =========================================================================

  static bool ws_drawn = false, ws_done = false;
  static screenFunc_t ws_prev = nullptr;

  void sys_print_done() { ws_done = true; }   // M1001, just before it waits

  // Whole UTF-8 characters of s that fit in maxw (with "…" when cut); o: 64 bytes
  static void fit_msg(char *o, const char *s, const qqs_font_t &f, const uint16_t maxw) {
    uint8_t n = 0;
    for (const uint8_t *p = (const uint8_t *)s; *p;) {
      const uint8_t *q = p; qqs_utf8_next(q);
      const uint8_t l = q - p;
      if (n + l > 60) break;
      memcpy(o + n, p, l); n += l; p = q;
    }
    o[n] = 0;
    if (qqs_text_width(&f, o) <= maxw) return;
    const uint16_t ew = qqs_text_width(&f, "…");
    while (n && qqs_text_width(&f, o) + ew > maxw) { do --n; while (n && (uint8_t(o[n]) & 0xC0) == 0x80); o[n] = 0; }
    strcat(o, "…");
  }

  static void ws_go() { wait_for_user = false; }

  static void wait_screen() {
    static millis_t next_ms = 0;
    static uint16_t tsig = 0xFFFF;
    ui.defer_status_screen();
    if (!wait_for_user) {
      ws_done = false;
      screenFunc_t back = ws_prev; ws_prev = nullptr;
      if (back) ui.goto_screen(back); else ui.return_to_status();
      return;
    }
    if (!live(next_ms, 1000)) return;
    if (ws_drawn) { if (!ws_done && temp_sig() != tsig) { tsig = temp_sig(); nozzle_line(HEADER_H + 100); } return; }
    ws_drawn = true; tsig = temp_sig();
    touch.clear();

    char v[64];
    if (ws_done) {
      bar(TR("列印完成", "Print Done"));
      canvas(0, HEADER_H, TFT_WIDTH, 146, C_BG);
      text_c(0, 30, TFT_WIDTH, F_M, C_OK, C_BG, TR("列印完成", "Print Done"));
      const uint32_t t = print_job_timer.duration();
      if (t >= 3600) sprintf_P(v, TR("用時 %u 小時 %u 分", "Time %u h %u min"), unsigned(t / 3600), unsigned((t / 60) % 60));
      else           sprintf_P(v, TR("用時 %u 分 %u 秒", "Time %u min %u s"), unsigned(t / 60), unsigned(t % 60));
      text_c(0, 64, TFT_WIDTH, F_S, C_MUTED, C_BG, v);
      text_c(0, 100, TFT_WIDTH, F_S, C_DIM, C_BG, TR("噴頭降溫前不要碰列印件", "Don't touch the print until cool"));
      Btn b; b.icon = &qqs_i18_check; b.label = TR("好", "OK"); b.fg = C_ACCENT; b.border = C_ACCENT;
      button(4, 180, 312, 56, b, ws_go);
      return;
    }

    // Marlin's own messages (language_en) -> Chinese; anything else (M0 text) shown as given
    const char *m = ui.status_message;
    const char *hint = TR("按「繼續」接著執行", "Tap Resume to continue");
    if (!m || !*m || !strcmp_P(m, GET_TEXT(MSG_USERWAIT))) m = TR("G-code 要求暫停", "G-code paused");
    #if ENABLED(PAUSE_BEFORE_DEPLOY_STOW)
      else if (!strcmp_P(m, GET_TEXT(MSG_MANUAL_DEPLOY))) { m = TR("請裝上探頭", "Fit the probe"); hint = TR("裝好再按「繼續」", "Fitted? Tap Resume"); }
      else if (!strcmp_P(m, GET_TEXT(MSG_MANUAL_STOW)))   { m = TR("請取下探頭", "Remove the probe"); hint = TR("取下再按「繼續」", "Removed? Tap Resume"); }
    #endif
    bar(TR("等待中", "Waiting"));
    canvas(0, HEADER_H, TFT_WIDTH, 146, C_BG);
    fit_msg(v, m, F_M, TFT_WIDTH - 16);
    text_c(0, 30, TFT_WIDTH, F_M, C_TEXT, C_BG, v);
    text_c(0, 64, TFT_WIDTH, F_S, C_MUTED, C_BG, hint);
    nozzle_line(HEADER_H + 100);
    Btn b; b.icon = &qqs_i18_player_play; b.label = TR("繼續", "Resume"); b.fg = C_ACCENT; b.border = C_ACCENT;
    button(4, 180, 312, 56, b, ws_go);
  }

  // From tft_idle: Marlin is waiting for a click and no screen of ours asks for it -> show one
  // A screen DMA transfer takes a few ms (a full 320x240 fill is under 20 ms). One that makes NO progress for
  // 200 ms will never finish: TFT_Queue::async() would wait on it forever and the screen would freeze (seen
  // during long Wi-Fi module flashes, 2026-11-29). Abort it and count it; the next redraw repaints.
  // v3.2.26: "no progress" = same memory address and same remaining count. v3.2.25 only looked at "busy", but
  // while the screen animates, transfers run back to back and the channel is busy at every look: it aborted
  // transfers that were fine (broken home screen).
  void tft_unstick() {
    #if defined(__STM32F1__) && defined(FSMC_DMA_DEV)
      static millis_t since = 0;
      static uint32_t cnt0, mar0;
      if (!tft.is_busy()) { since = 0; return; }
      const dma_channel_reg_map *r = dma_channel_regs(FSMC_DMA_DEV, FSMC_DMA_CHANNEL);
      const uint32_t cnt = r->CNDTR, mar = r->CMAR;
      const millis_t now = millis();
      if (!since || cnt != cnt0 || mar != mar0) { since = now | 1; cnt0 = cnt; mar0 = mar; return; }
      if (now - since > 200) { tft.abort(); since = 0; if (qqs_tft_unstuck < 0xFFFF) qqs_tft_unstuck++; }
    #endif
  }

  // =========================================================================
  // v3.2.29 i18n: pick the language once (first power-up, or after the settings were reset)
  // =========================================================================

  static uint8_t ee_err = 0;
  uint8_t ee_error() { return ee_err; }
  static void lang_pick(const uint8_t l) {
    qqs_settings.lang = l; qqs_settings.lang_set = 1;
    if (!ee_err) queue.inject(F("M500"));   // after an EEPROM mismatch the user decides on saving
    ui.return_to_status();
  }
  static void lang_zh() { lang_pick(0); }
  static void lang_en() { lang_pick(1); }
  static void lang_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 60000)) return;
    touch.clear();
    bar("中文 / English");
    canvas(0, HEADER_H, TFT_WIDTH, TFT_HEIGHT - HEADER_H, C_BG);
    Btn z; z.label = "中文";    z.fg = C_ACCENT; z.border = C_ACCENT; button(16, 40, 136, 120, z, lang_zh);
    Btn e; e.label = "English"; e.fg = C_ACCENT; e.border = C_ACCENT; button(168, 40, 136, 120, e, lang_en);
    canvas(0, HEADER_H + 150, TFT_WIDTH, 40, C_BG);
    text_c(0, 0, TFT_WIDTH, F_S, C_MUTED, C_BG, "設定 → 功能開關 / Settings → Features");
  }

  void sys_poll() {
    // v3.2.31 (GPT review E03): the E direction can change outside the extruder page (M501 / M502 / settings load):
    // rewrite the DIR pins once the planner is idle. The direction bits stay as they are, only the pin level follows.
    // v3.4.6: several pages say "saved" when the save is only queued; if it then fails, say so whatever screen is up
    static uint8_t save_seen = 0;
    if (save_seen != qqs_save_seq) {
      save_seen = qqs_save_seq;
      if (!qqs_save_ok) { ui.set_status(TR("存檔失敗", "Save failed")); redraw(); }
    }
    // v3.4.8 (George): a print started from outside (slicer: upload and print = M23 + M24) goes to the printing screen from
    // whatever page is up. Move, Filament, G-code ... never time out: they stayed there, with Home / Motors off / jog
    // buttons that would have gone into the running print. Not out of a question or a job at the nozzle: once that is over.
    {
      static bool sd_was = false, sd_go = false;
      const bool sd_now = IS_SD_PRINTING();
      if (sd_now != sd_was) sd_go = sd_was = sd_now;
      if (sd_go) {
        if (ui.on_status_screen()) sd_go = false;
        else if (!wait_for_user && !in_pause_screen() && !qqs_drv_lock && !qqs_hold_motors()) { sd_go = false; term_close(); ui.return_to_status(); }
      }
    }
    ex_poll();                           // v3.2.32: extruder-page test clean-up, whatever screen is up
    TERN_(ADVANCED_PAUSE_FEATURE, qqs_pause_poll());   // v3.4.5: saved pause modes don't outlive the pause
    #if ENABLED(QQS_ZADJ)
      // Z adjust from the UI: printing moves take it along by themselves; with nothing queued (paused, idle)
      // send M2018 once the UI's G-code slot is free. Dropped when there is nothing left to do.
      if (qqs_zadj::nudge_req) {
        if (!qqs_zadj::pending()) qqs_zadj::nudge_req = false;
        else if (!planner.has_blocks_queued() && !planner.cleaning_buffer_counter
              && !(queue.injected_commands_P || queue.injected_commands[0]) && run("M2018")) qqs_zadj::nudge_req = false;
      }
    #endif
    static uint8_t e_flip_pins = 0xFF;
    if (qqs_settings.e_flip != e_flip_pins && !planner.busy()) { e_flip_pins = qqs_settings.e_flip; stepper.set_directions(); }

    static bool lang_done = false;
    if (!lang_done && ui.on_status_screen() && !wait_for_user) {
      lang_done = true;
      if (!qqs_settings.lang_set) { ui.goto_screen(lang_screen); return; }
    }
    // v3.2.39: motor direction test / TMC-A4988 bin swap, after the language (its screens are in that language)
    static bool drv_done = false;
    if (!drv_done && lang_done && qqs_settings.lang_set && ui.on_status_screen() && !wait_for_user) {
      drv_done = true;
      if (drv_boot()) return;
    }
    drv_poll();
    // v3.3.0: a new machine (no mesh, default PIDs) is offered the tuning wizard once, after the direction test
    static bool wz_done = false;
    if (!wz_done && drv_done && ui.on_status_screen() && !wait_for_user && !qqs_drv_lock) {
      wz_done = true;
      if (wz_boot()) return;
    }
    wz_poll();
    #if HAS_LEVELING && DISABLED(AUTO_BED_LEVELING_UBL)
      static bool lev_done = false;       // v3.2.28: leveling back on after power-up if M500 saved it on
      if (!lev_done) {
        lev_done = true;
        if (qqs_leveling_at_boot && leveling_is_valid() && !planner.leveling_active) set_bed_leveling_enabled(true);
      }
      // v3.2.38 "mesh is off" warning: moved to qqs_after_g28() (v3.2.42)
    #endif
    if (!wait_for_user || in_pause_screen() || ui.currentScreen == wait_screen) return;
    #if ENABLED(TOUCH_SCREEN_CALIBRATION)
      if (ui.currentScreen == MarlinUI::touch_calibration_screen || ui.currentScreen == touch_screen_calibration) return;
    #endif
    ws_prev = ui.on_status_screen() ? nullptr : ui.currentScreen;
    ws_drawn = false;
    ui.goto_screen(wait_screen);
  }

  // =========================================================================
  // Power-loss recovery (M1000 S at boot)
  // =========================================================================

  #if ENABLED(POWER_LOSS_RECOVERY)

    static void rec_resume() { ui.return_to_status(); queue.inject(F("M1000")); }
    static void rec_cancel() { recovery.cancel(); ui.return_to_status(); }

    static void recovery_screen() {
      static millis_t next_ms = 0;
      ui.defer_status_screen();
      if (!live(next_ms, 60000)) return;
      touch.clear();
      bar(TR("斷電續印", "Power-Loss Recovery"));
      canvas(0, HEADER_H, TFT_WIDTH, 146, C_BG);
      text_c(0, 18, TFT_WIDTH, F_M, C_TEXT, C_BG, TR("上次列印中途斷電", "Power lost during the last print"));
      char v[40]; const char *f = recovery.info.sd_filename;
      uint8_t n = 0;
      for (; f[n] && n < 36; n++) v[n] = (f[n] < 0x20 || f[n] > 0x7E) ? '?' : f[n];
      v[n] = 0;
      text_c(0, 48, TFT_WIDTH, F_S, C_MUTED, C_BG, v);
      text_c(0, 80, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("要從中斷的地方接著印嗎？", "Resume where it stopped?"));
      text_c(0, 98, TFT_WIDTH, F_S, C_DIM, C_BG, TR("熱床上的列印件不要移動。", "Don't move the print on the bed."));
      Btn c; c.icon = &qqs_i18_x; c.label = TR("取消", "Cancel");
      button(4, 180, 154, 56, c, rec_cancel);
      Btn r; r.icon = &qqs_i18_player_play; r.label = TR("繼續列印", "Resume Print"); r.fg = C_ACCENT; r.border = C_ACCENT;
      button(162, 180, 154, 56, r, rec_resume);
    }

    void go_recovery() { ui.goto_screen(recovery_screen); }

  #endif

  // =========================================================================
  // EEPROM mismatch at boot (EEPROM_AUTO_INIT is off): settings are the firmware defaults in RAM
  // =========================================================================

  static void ee_save() {
    const bool ok = settings.init_eeprom();
    if (ok) ee_err = 0;                  // v3.2.31: defaults saved, so the language pick that follows is saved too
    ui.set_status(ok ? TR("已存成預設", "Saved as default") : TR("存檔失敗", "Save failed"));
    ui.return_to_status();
  }
  static void ee_skip() { ui.return_to_status(); }

  static void eeprom_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 60000)) return;
    touch.clear();
    bar(TR("EEPROM 資料不符", "EEPROM Mismatch"));
    canvas(0, HEADER_H, TFT_WIDTH, 146, C_BG);
    const char * const why[5] = { "", TR("版本不符", "Version mismatch"), TR("大小不符", "Size mismatch"), TR("校驗碼錯誤", "Checksum error"), TR("資料損壞", "Data corrupt") };
    char v[48];
    sprintf_P(v, TR("存的設定讀不進來（%s）", "Saved settings unreadable (%s)"), why[ee_err < 5 ? ee_err : 0]);
    text_c(0, 14, TFT_WIDTH, F_M, C_WARN, C_BG, v);
    text_c(0, 46, TFT_WIDTH, F_S, C_TEXT, C_BG, TR("韌體更新後設定格式變了，現在用的是韌體預設值。", "Settings format changed; firmware defaults in use."));
    text_c(0, 66, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("按「存成預設」寫入，之後就不會再問；", "Save as Default to stop this message;"));
    text_c(0, 84, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("校準、PID、E 步數要再做一次。", "redo calibration, PID, E steps."));
    Btn s; s.icon = &qqs_i18_x; s.label = TR("先不存", "Not now");
    button(4, 180, 154, 56, s, ee_skip);
    Btn r; r.icon = &qqs_i18_device_floppy; r.label = TR("存成預設", "Save as Default"); r.fg = C_ACCENT; r.border = C_ACCENT;
    button(162, 180, 154, 56, r, ee_save);
  }

  void eeprom_alert(const uint8_t err) { ee_err = err; ui.goto_screen(eeprom_screen); }

  // =========================================================================
  // Touch calibration text (the crosses and the logic stay Marlin's, ui_common.cpp)
  // =========================================================================

  void touch_cal_text(const uint8_t stage, const bool done, const bool ok) {
    const char * const where[4] = { TR("左上", "top left"), TR("左下", "bottom left"), TR("右上", "top right"), TR("右下", "bottom right") };
    char v[48];
    const int16_t y = (TFT_HEIGHT - 40) / 2;
    canvas(0, y, TFT_WIDTH, 40, C_BG);    // v3.2.33: full width (the crosses are in the corners); English needs it
    if (done) {
      text_c(0, 0, TFT_WIDTH, F_M, ok ? C_OK : C_STOP, C_BG, ok ? TR("觸控校準完成", "Touch calibrated") : TR("觸控校準失敗", "Touch cal failed"));
      text_c(0, 22, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("點一下回去", "Tap to go back"));
    }
    else {
      sprintf_P(v, TR("點一下%s的十字中心", "Tap the cross center (%s)"), where[stage < 4 ? stage : 0]);
      text_c(0, 0, TFT_WIDTH, F_M, C_TEXT, C_BG, v);
      text_c(0, 22, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("用指甲或觸控筆比較準", "A fingernail or stylus is more precise"));
    }
  }

  // =========================================================================
  // Kill screen (thermal runaway, MAXTEMP ...): drawn once, Marlin stops after it
  // =========================================================================

  // What the heaters were doing when a temperature error stopped the printer (taken before kill() zeroes the
  // targets), so a "Heating Failed" found hours later still says something (George 2026-11-26).
  static struct { bool taken; int16_t bed10, bed_t, e10, e_t; uint32_t ms; } ks;

  void kill_snapshot() {
    if (ks.taken) return;
    ks.taken = true;
    ks.bed10 = int16_t(thermalManager.degBed() * 10); ks.bed_t = thermalManager.degTargetBed();
    ks.e10 = int16_t(thermalManager.degHotend(0) * 10); ks.e_t = thermalManager.degTargetHotend(0);
    ks.ms = millis();
  }

  void kill_text(const char *msg) {
    canvas(0, 30, TFT_WIDTH, 200, C_STOPBG);
    text_c(0, 0, TFT_WIDTH, F_M, C_TEXT, C_STOPBG, TR("印表機已停止", "Printer Halted"));
    text_c(0, 36, TFT_WIDTH, F_M, C_WARN, C_STOPBG, (msg && *msg) ? msg : TR("錯誤", "Error"));
    text_c(0, 80, TFT_WIDTH, F_S, C_TEXT, C_STOPBG, TR("加熱已全部關閉。", "All heaters off."));
    text_c(0, 100, TFT_WIDTH, F_S, C_TEXT, C_STOPBG, TR("請關機檢查後再重新開機。", "Power off, check, then restart."));
    #if ENABLED(DELTA)
      if (qqs_home_fail.tower) {   // v3.2.34: which tower, and what the switches read when homing began
        char v[64];
        const char t = "XYZ"[qqs_home_fail.tower - 1];
        if (qqs_home_fail.why == QQSHomeFail::STUCK)
          sprintf_P(v, TR("%c 塔開關一直是按下", "Tower %c switch stays pressed"), t);   // drawn with F_S
        else
          sprintf_P(v, TR("%c 塔沒碰到開關", "Tower %c never hit its switch"), t);   // drawn with F_S
        text_c(0, 140, TFT_WIDTH, F_S, C_MUTED, C_STOPBG, v);
        char p[8] = ""; uint8_t n = 0;
        LOOP_L_N(i, 3) if (TEST(qqs_home_fail.start_pressed, i)) { p[n++] = "XYZ"[i]; p[n++] = ' '; }
        if (n) { p[n - 1] = '\0'; sprintf_P(v, TR("歸零開始時按下：%s", "Pressed at start: %s"), p); }   // drawn with F_S
        else strcpy(v, TR("歸零開始時開關都放開", "All switches free at start"));
        text_c(0, 160, TFT_WIDTH, F_S, C_MUTED, C_STOPBG, v);
        return;
      }
    #endif
    if (ks.taken) {
      char v[64];
      sprintf_P(v, TR("停止時 熱床 %d.%d/%d°C　噴頭 %d.%d/%d°C", "At halt: bed %d.%d/%d°C  hotend %d.%d/%d°C"),   // drawn with F_S
                ks.bed10 / 10, abs(ks.bed10 % 10), ks.bed_t, ks.e10 / 10, abs(ks.e10 % 10), ks.e_t);
      text_c(0, 140, TFT_WIDTH, F_S, C_MUTED, C_STOPBG, v);
      #if ENABLED(MKS_WIFI)
        if (qqs_wdiag.up_end_ms)
          sprintf_P(v, TR("開機 %lu 分　上次上傳後 %lu 秒", "Up %lu min  %lu s since upload"), (unsigned long)(ks.ms / 60000UL),   // drawn with F_S
                    (unsigned long)((ks.ms - qqs_wdiag.up_end_ms) / 1000UL));
        else
      #endif
          sprintf_P(v, TR("開機 %lu 分", "Up %lu min"), (unsigned long)(ks.ms / 60000UL));   // drawn with F_S
      text_c(0, 160, TFT_WIDTH, F_S, C_MUTED, C_STOPBG, v);
    }
  }

} // namespace qqs

#if ENABLED(ADVANCED_PAUSE_FEATURE)
  void MarlinUI::pause_show_message(const PauseMessage message, const PauseMode mode/*=PAUSE_MODE_SAME*/, const uint8_t extruder/*=active_extruder*/) {
    if (mode != PAUSE_MODE_SAME) pause_mode = mode;
    UNUSED(extruder);
    qqs::pause_show(message);
  }
#endif

// v3.2.38 / v3.2.42: a print that homes with a mesh stored but switched off (an M500 saved it off once and nobody
// saw it: days of first-layer Z offset tuning that could never fix the edges). Called at the end of every G28.
void qqs_after_g28() {
  #if HAS_LEVELING
    if (!(printJobOngoing() || card.isFileOpen())) return;
    if (leveling_is_valid() && !planner.leveling_active) {
      ui.set_status(TR("網格沒有開（G-code 送 M420 S1、M500）", "Mesh is off (send M420 S1, M500)"));
      TERN_(HAS_SOUND, BUZZ(500, 2400));
    }
  #endif
}

#endif // QQS_UI
