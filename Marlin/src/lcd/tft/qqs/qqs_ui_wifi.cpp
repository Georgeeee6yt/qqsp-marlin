/**
 * QQS-Pro v3.2.5 UI — Wi-Fi tab of machine info: status, network scan + password keyboard + connect,
 * switch to the module's own hotspot (AP mode), and the detailed diagnostics page.
 *
 * The MKS ESP keeps its network settings in its own flash. A type 0 packet with different settings
 * makes it save them and restart (about 1 s); joining a network then takes a few seconds more. If it
 * cannot join within ~25 s it falls back to an open hotspot "MKSWIFI" + 4 hex digits of its MAC.
 *
 * Every Chinese string here is collected by qqs_tools/gen_assets.py (re-run it after text changes).
 * Lines that draw with F_L must keep that token on the same line as the literal.
 */
#include "../../../inc/MarlinConfig.h"

#if ENABLED(QQS_UI)

#include "qqs_ui_priv.h"
#include "../tft.h"
#include "../touch.h"
#include "qqs_wifi_diag.h"
#ifdef MKS_WIFI
  extern uint8_t mks_wifi_ip[4];
  extern uint8_t mks_wifi_net_state;
  #include "../../../module/mks_wifi/qqs_espflash.h"
  void espf_scan_sd(uint32_t sizes[5]);
#endif
#if HAS_SOUND
  #include "../../../libs/buzzer.h"
#endif

namespace qqs {

  #define QQS_AP_NAME "QQS-Pro"
  #define WIFI_TIMEOUT_MS 20000

  static void diag_screen();
  #ifdef MKS_WIFI
    static void go_scan();
    static void go_ap();
    static void go_fwm();
    static bool fwm_from_info = false;        // v3.2.46: opened from the Firmware page: back goes there
    static void go_fwm_wifi() { fwm_from_info = false; go_fwm(); }
  #endif

  // Network name for display: ASCII as is, one '?' per non-ASCII character, "…" when too wide.
  static void fit(char *o, const char *s, const qqs_font_t &f, const uint16_t maxw) {   // o: 48 bytes
    uint8_t n = 0;
    for (uint8_t i = 0; s[i] && n < 40; i++) {
      const uint8_t c = s[i];
      if (c >= 0x80 && c < 0xC0) continue;          // UTF-8 continuation byte
      o[n++] = (c < 0x20 || c > 0x7E) ? '?' : char(c);
    }
    o[n] = 0;
    if (width(f, o) <= maxw) return;
    const uint16_t ew = width(f, "…");
    while (n && width(f, o) + ew > maxw) o[--n] = 0;
    strcat(o, "…");
  }

  static bool wifi_ok() {
    #ifdef MKS_WIFI
      return !job_active();
    #else
      return false;
    #endif
  }

  // =========================================================================
  // Wi-Fi tab
  // =========================================================================

  static void wifi_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 1000)) return;

    touch.clear();
    header("Wi-Fi", go_settings);                // v3.2.46: its own settings tile (no Info tabs any more)
    canvas(0, HEADER_H, TFT_WIDTH, 124, C_BG);
    const qqs_wifi_diag_t &d = qqs_wdiag;
    char v[80], nm[48];
    int16_t y = 12;
    auto row = [&](const char *label, const char *val, const uint16_t col = C_TEXT) {
      text(6, y, F_S, C_MUTED, C_BG, label);
      text(70, y, F_S, col, C_BG, val);
      y += 18;
    };

    #ifdef MKS_WIFI
      const qqs_wifi_net_t &n = qqs_wnet;
      if (!n.reports) row(TR("狀態", "Status"), TR("還沒收到模組回報", "No report from module yet"), C_WARN);
      else if (n.mode == 1) {
        sprintf_P(v, TR("熱點模式　網址 %u.%u.%u.%u", "Hotspot  URL %u.%u.%u.%u"), mks_wifi_ip[0], mks_wifi_ip[1], mks_wifi_ip[2], mks_wifi_ip[3]);
        row(TR("狀態", "Status"), v, C_OK);
      }
      else if (mks_wifi_net_state == 1) {
        sprintf_P(v, TR("已連線　%u.%u.%u.%u", "Connected  %u.%u.%u.%u"), mks_wifi_ip[0], mks_wifi_ip[1], mks_wifi_ip[2], mks_wifi_ip[3]);
        row(TR("狀態", "Status"), v, C_OK);
      }
      else row(TR("狀態", "Status"), n.state == 0x0E ? TR("異常", "Error") : TR("還沒連上網路", "Not on a network yet"), n.state == 0x0E ? C_STOP : C_WARN);

      if (n.reports) {
        fit(nm, n.ssid, F_S, n.mode == 1 ? 150 : 240);
        if (n.mode == 1) { sprintf_P(v, TR("%s（%s）", "%s (%s)"), nm, n.key[0] ? TR("有密碼", "Secured") : TR("開放", "Open")); row(TR("熱點名稱", "Hotspot"), v); }
        else row(TR("網路", "Network"), *nm ? nm : TR("（沒有設定）", "(not set)"));
      }
      else row(TR("網路", "Network"), "—", C_DIM);
    #endif

    sprintf_P(v, TR("網路 %lu  G-code %lu  檔案 %lu  壞 %lu", "Net %lu  G-code %lu  File %lu  Bad %lu"), (unsigned long)d.rx_pkt[0], (unsigned long)d.rx_pkt[1],
              (unsigned long)d.rx_pkt[2], (unsigned long)(d.rx_bad + d.rx_other));
    row(TR("收到", "Received"), v);
    sprintf_P(v, TR("%lu 行　逾時 %lu", "%lu lines  timeouts %lu"), (unsigned long)d.tx_lines, (unsigned long)d.tx_timeouts);
    row(TR("送出", "Send"), v, d.tx_timeouts ? C_WARN : C_TEXT);
    if (!d.up_count) row(TR("上次上傳", "Upload"), TR("還沒有上傳過", "No uploads yet"), C_DIM);
    else {
      fit(nm, d.up_name, F_S, 200);
      sprintf_P(v, TR("%s　%s", "%s  %s"), d.up_reason == 'O' ? TR("成功", "OK") : TR("失敗", "Failed"), nm);
      row(TR("上次上傳", "Upload"), v, d.up_reason == 'O' ? C_OK : C_STOP);
    }

    canvas(0, HEADER_H + 124, TFT_WIDTH, 22, C_BG);
    text_c(0, 3, TFT_WIDTH, F_S, C_DIM, C_BG, job_active() ? TR("列印中不能改 Wi-Fi 設定", "Not while printing") : TR("掃描 → 點選 → 輸入密碼", "Scan → pick → password"));

    Btn a; a.icon = &qqs_i18_wifi; a.label = TR("掃描網路", "Scan"); a.fg = C_ACCENT; a.border = C_ACCENT; a.enabled = wifi_ok();
    #ifdef MKS_WIFI
      constexpr screenFunc_t scan_cb = go_scan, ap_cb = go_ap, fwm_cb = go_fwm_wifi;
    #else
      constexpr screenFunc_t scan_cb = nullptr, ap_cb = nullptr, fwm_cb = nullptr;
    #endif
    button(4, 180, 75, 56, a, scan_cb);
    Btn b; b.icon = &qqs_i18_printer; b.label = TR("熱點模式", "Hotspot"); b.enabled = wifi_ok();
    button(83, 180, 75, 56, b, ap_cb);
    Btn f; f.icon = &qqs_i18_device_floppy; f.label = TR("模組韌體", "Module"); f.enabled = wifi_ok();
    button(162, 180, 75, 56, f, fwm_cb);
    Btn c; c.icon = &qqs_i18_list; c.label = TR("詳細診斷", "Diag");
    button(241, 180, 75, 56, c, []{ ui.goto_screen(diag_screen); });
  }

  void go_wifi() { ui.goto_screen(wifi_screen); }
  #ifdef MKS_WIFI
    void go_fwm_info() { if (busy_refuse()) return; fwm_from_info = true; go_fwm(); }
  #endif

  // =========================================================================
  // Detailed diagnostics (what the v3.2.3 tab showed)
  // =========================================================================

  static void diag_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 1000)) return;

    touch.clear();
    header(TR("Wi-Fi 診斷", "Wi-Fi Diagnostics"), go_wifi);
    canvas(0, HEADER_H, TFT_WIDTH, TFT_HEIGHT - HEADER_H, C_BG);
    const qqs_wifi_diag_t &d = qqs_wdiag;
    char v[64];
    int16_t y = 4;
    auto row = [&](const char *label, const char *val, const uint16_t col = C_TEXT) {
      text(6, y, F_S, C_MUTED, C_BG, label);
      text(70, y, F_S, col, C_BG, val);
      y += 17;
    };

    sprintf_P(v, TR("網路 %lu  G-code %lu  檔案 %lu  壞 %lu  雜 %lu", "Net %lu  G-code %lu  File %lu  Bad %lu  Junk %lu"), (unsigned long)d.rx_pkt[0], (unsigned long)d.rx_pkt[1],
              (unsigned long)d.rx_pkt[2], (unsigned long)(d.rx_bad + d.rx_other), (unsigned long)d.rx_stray);
    row(TR("收到", "Received"), v);
    row(TR("最近收到", "Last rx"), *d.last_in[d.last_in_i] ? d.last_in[d.last_in_i] : "—", C_COLD);
    sprintf_P(v, TR("%lu 行　逾時 %lu", "%lu lines  timeouts %lu"), (unsigned long)d.tx_lines, (unsigned long)d.tx_timeouts);
    row(TR("送出", "Send"), v, d.tx_timeouts ? C_WARN : C_TEXT);
    row(TR("最近送出", "Last sent"), *d.last_out ? d.last_out : "—", C_COLD);

    if (!d.up_count) { row(TR("上傳", "Upload"), TR("還沒有上傳過", "No uploads yet"), C_DIM); return; }
    sprintf_P(v, PSTR("%s  %lu B"), d.up_name, (unsigned long)d.up_size);
    row(TR("上次上傳", "Upload"), v);
    const char *why;
    switch (d.up_reason) {
      case 'O': why = TR("成功", "OK"); break;
      case 'A': case 'T': why = d.up_pk ? TR("中途沒資料了（逾時）", "Data stopped (timeout)") : TR("完全沒收到資料（逾時）", "No data at all (timeout)"); break;
      case 'H': why = TR("封包開頭錯（速率／雜訊）", "Bad packet start (baud/noise)"); break;
      case 'S': why = TR("封包跳號（漏收）", "Packet skipped (lost)"); break;
      case 'C': case 'W': why = TR("寫 SD 失敗", "SD write failed"); break;
      case 'E': why = TR("DMA 錯誤", "DMA error"); break;
      case 'Z': why = TR("收完但大小不符", "Size mismatch"); break;
      case 'M': why = TR("SD 掛載失敗", "SD mount failed"); break;
      case 'F': why = TR("開檔失敗", "File open failed"); break;
      default:  why = TR("進行中／未知", "In progress / unknown"); break;
    }
    sprintf_P(v, PSTR("%c %s"), d.up_reason, why);
    row(TR("結果", "Result"), v, d.up_reason == 'O' ? C_OK : C_STOP);
    sprintf_P(v, TR("封包 %lu　收 %lu　寫 %lu", "Pkts %lu  rx %lu  wr %lu"), (unsigned long)d.up_pk, (unsigned long)d.up_recv, (unsigned long)d.up_written);
    row(TR("數量", "Count"), v);
    sprintf_P(v, TR("剩 %u／1024　SR %04X　IO4 %c", "Free %u/1024  SR %04X  IO4 %c"), d.up_cndtr, d.up_sr, d.up_io4 ? 'H' : 'L');
    row("DMA", v);
    sprintf_P(v, PSTR("%02X %02X %02X %02X %02X %02X %02X %02X"), d.up_first[0], d.up_first[1], d.up_first[2], d.up_first[3],
              d.up_first[4], d.up_first[5], d.up_first[6], d.up_first[7]);
    row(TR("開頭", "Head"), v);
  }

#ifdef MKS_WIFI

  // =========================================================================
  // Shared state of the setup flow
  // =========================================================================

  static void scan_screen();
  static void kb_screen();
  static void ap_screen();
  static void pg_screen();

  static char ws_ssid[33];          // network being joined
  static char ws_key[64];           // password typed for it (63 max)
  static char ap_key[64];           // hotspot password ("" = open)
  static uint8_t kb_for = 0;        // keyboard is for: 0 the network password, 1 the hotspot password
  static bool kb_bad = false;       // hotspot password of 1..7 characters was refused
  static bool scan_from_ap = false; // the scan started in AP mode: the module dropped its hotspot to scan
  static millis_t ap_arm_ms = 0;    // first press of "switch to hotspot"
  static uint8_t ap_sig = 0xFF;     // what the hotspot page shows (0xFF = redraw)

  // =========================================================================
  // Network scan
  // =========================================================================

  static millis_t scan_ms = 0;
  static uint16_t scan_seq0 = 0;
  static uint8_t scan_page = 0;
  static uint32_t scan_sig = 0xFFFFFFFF;
  #define SCAN_ROWS 5

  static void scan_start() {
    qqs_wifi_scan();
    scan_ms = millis();
    scan_seq0 = qqs_wscan.seq;
    scan_page = 0;
    scan_sig = 0xFFFFFFFF;
    redraw();
  }
  static void scan_back() {
    if (scan_from_ap) { scan_from_ap = false; qqs_wifi_reset(); }   // bring its hotspot back
    go_wifi();
  }
  static uint8_t scan_pages() { return (qqs_wscan.n + SCAN_ROWS - 1) / SCAN_ROWS; }
  static void scan_prev() { if (scan_page) scan_page--; scan_sig = 0xFFFFFFFF; redraw(); }
  static void scan_next() { if (scan_page + 1 < scan_pages()) scan_page++; scan_sig = 0xFFFFFFFF; redraw(); }

  static void kb_open(const uint8_t purpose, const char *prefill);
  template<uint8_t R> static void scan_pick() {
    const uint8_t i = scan_page * SCAN_ROWS + R;
    if (i >= qqs_wscan.n) return;
    strcpy(ws_ssid, qqs_wscan.name[i]);
    const qqs_wifi_net_t &n = qqs_wnet;   // the same network as now: start from the password it already has
    kb_open(0, (n.mode == 2 && !strcmp(n.ssid, ws_ssid)) ? n.key : "");
  }

  static void bars(const int16_t x, const int16_t yb, const int8_t rssi) {
    const uint8_t lit = rssi >= -55 ? 4 : rssi >= -63 ? 3 : rssi >= -70 ? 2 : 1;
    for (uint8_t i = 0; i < 4; i++) {
      const int16_t h = 4 + i * 4;
      fill(x + i * 5, yb - h, 3, h, i < lit ? C_OK : C_DIM);
    }
  }

  static void scan_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    const bool draw = live(next_ms, 500);
    const bool got = qqs_wscan.seq != scan_seq0;
    const uint32_t secs = (millis() - scan_ms) / 1000;
    const uint32_t sig = got ? (0x10000UL | (uint32_t(qqs_wscan.seq) << 4) | scan_page) : _MIN(secs, 99UL);
    if (!draw || sig == scan_sig) return;
    scan_sig = sig;

    touch.clear();
    header(TR("選擇網路", "Select Network"), scan_back);
    canvas(0, HEADER_H, TFT_WIDTH, 154, C_BG);
    char v[64], nm[48];

    if (!got) {
      if (secs < 12) {
        text_c(0, 50, TFT_WIDTH, F_L, C_TEXT, C_BG, TR("掃描中…", "Scanning…"));
        sprintf_P(v, TR("%lu 秒", "%lu s"), (unsigned long)secs);
        text_c(0, 84, TFT_WIDTH, F_S, C_MUTED, C_BG, v);
      }
      else {
        text_c(0, 40, TFT_WIDTH, F_M, C_WARN, C_BG, TR("沒收到網路列表", "No network list received"));
        text_c(0, 70, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("附近沒有網路，或訊號都太弱", "No networks nearby, or all too weak"));
        text_c(0, 88, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("（模組不列出 −78 dBm 以下的網路）", "(module hides networks below −78 dBm)"));
      }
    }
    else if (!qqs_wscan.n) text_c(0, 50, TFT_WIDTH, F_M, C_WARN, C_BG, TR("沒有找到網路", "No networks found"));
    else {
      static const screenFunc_t pick[SCAN_ROWS] = { scan_pick<0>, scan_pick<1>, scan_pick<2>, scan_pick<3>, scan_pick<4> };
      const qqs_wifi_net_t &n = qqs_wnet;
      for (uint8_t r = 0; r < SCAN_ROWS; r++) {
        const uint8_t i = scan_page * SCAN_ROWS + r;
        if (i >= qqs_wscan.n) break;
        const int16_t y = HEADER_H + 3 + r * 30;
        canvas(4, y, 312, 28, C_TILE);
        frame(0, 0, 312, 28, C_BORDER);
        bars(8, 21, qqs_wscan.rssi[i]);
        sprintf_P(v, PSTR("%d dBm"), int(qqs_wscan.rssi[i]));
        const int16_t dw = width(F_S, v);
        text_r(304, 6, F_S, C_MUTED, C_TILE, v);
        const bool cur = n.mode == 2 && n.state == 0x0A && !strcmp(n.ssid, qqs_wscan.name[i]);
        int16_t room = 304 - dw - 8 - 32;
        if (cur) { text_r(304 - dw - 8, 6, F_S, C_OK, C_TILE, TR("已連線", "Connected")); room -= width(F_S, TR("已連線", "Connected")) + 8; }
        fit(nm, qqs_wscan.name[i], F_M, room);
        text(32, 3, F_M, cur ? C_OK : C_TEXT, C_TILE, nm);
        touch.add_control(BUTTON, 4, y, 312, 28, (intptr_t)pick[r]);
      }
    }

    const int16_t by = HEADER_H + 158;
    const uint8_t pages = scan_pages();
    Btn p; p.label = TR("上一頁", "Prev"); p.enabled = got && scan_page > 0;
    button(4, by, 98, 46, p, scan_prev);
    Btn s; s.label = TR("重新掃描", "Rescan"); s.fg = C_ACCENT; s.border = C_ACCENT;
    if (got && pages > 1) { sprintf_P(v, TR("第 %u／%u 頁", "Page %u/%u"), scan_page + 1, pages); s.sub = v; }
    button(106, by, 108, 46, s, scan_start);
    Btn q; q.label = TR("下一頁", "Next"); q.enabled = got && scan_page + 1 < pages;
    button(218, by, 98, 46, q, scan_next);
  }

  // =========================================================================
  // Password keyboard (plain text; letters, capitals, digits + symbols, more symbols)
  // =========================================================================

  static char kb_buf[64];
  static uint8_t kb_len = 0, kb_mode = 0;
  static bool kb_field_dirty = false;

  // 3 rows x 10 per layout; ' ' = no key there. All printable ASCII is reachable (space has its own key).
  static const char kb_keys[4][31] = {
    "qwertyuiopasdfghjkl zxcvbnm   ",
    "QWERTYUIOPASDFGHJKL ZXCVBNM   ",
    "1234567890!@#$%^&*()-_=+.,:;/?",
    "\"'`~|\\[]{}<>                  "
  };

  static void kb_open(const uint8_t purpose, const char *prefill) {
    kb_for = purpose;
    kb_bad = false;
    strncpy(kb_buf, prefill, 63); kb_buf[63] = 0;
    kb_len = strlen(kb_buf);
    kb_mode = 0;
    ui.goto_screen(kb_screen);
  }

  static void kb_draw_field() {
    kb_field_dirty = false;
    canvas(0, HEADER_H + 2, TFT_WIDTH, 46, C_BG);
    char v[72], nm[48];
    if (kb_for == 0) {
      fit(nm, ws_ssid, F_S, 200);
      sprintf_P(v, TR("網路：%s", "Network: %s"), nm);
      text(6, 0, F_S, C_MUTED, C_BG, v);
    }
    else text(6, 0, F_S, kb_bad ? C_STOP : C_MUTED, C_BG, kb_bad ? TR("熱點密碼要 8 個字以上，或留空", "Hotspot password: 8+ chars or empty") : TR("熱點密碼：留空＝開放網路，或 8 個字以上", "Hotspot password: empty = open, or 8+ chars"));
    if (kb_len) { sprintf_P(v, TR("%u 字", "%u chars"), kb_len); text_r(TFT_WIDTH - 6, 0, F_S, kb_len < 8 ? C_WARN : C_MUTED, C_BG, v); }

    fill(0, 18, TFT_WIDTH, 28, C_TILE);
    frame(0, 18, TFT_WIDTH, 28, C_ACCENT);
    const char *p = kb_buf;                       // show the end when it is longer than the field
    while (*p && width(F_M, p) > TFT_WIDTH - 46) p++;   // room for "…" and "_"
    sprintf_P(v, PSTR("%s%s_"), p != kb_buf ? "…" : "", p);
    text(6, 21, F_M, C_TEXT, C_TILE, v);
  }

  template<uint8_t I> static void kb_key() {
    const char c = kb_keys[kb_mode][I];
    if (c == ' ' || kb_len >= 63) return;
    kb_buf[kb_len++] = c; kb_buf[kb_len] = 0;
    kb_bad = false;
    kb_field_dirty = true;
  }
  static void kb_space() { if (kb_len < 63) { kb_buf[kb_len++] = ' '; kb_buf[kb_len] = 0; kb_field_dirty = true; } }
  static void kb_bs()    { if (kb_len) kb_buf[--kb_len] = 0; kb_field_dirty = true; }
  template<uint8_t M> static void kb_set_mode() { kb_mode = M; redraw(); }

  static void pg_start(const uint8_t kind);
  static void kb_ok() {
    if (kb_for == 1) {
      if (kb_len && kb_len < 8) { kb_bad = true; kb_field_dirty = true; return; }
      strcpy(ap_key, kb_buf);
      ap_arm_ms = 0; ap_sig = 0xFF;
      ui.goto_screen(ap_screen);
      return;
    }
    strcpy(ws_key, kb_buf);
    scan_from_ap = false;                     // the module restarts with the new settings anyway
    qqs_wifi_config(2, ws_ssid, ws_key);
    pg_start(0);
  }
  static void kb_back() {
    if (kb_for == 1) { ap_sig = 0xFF; ui.goto_screen(ap_screen); }
    else { scan_sig = 0xFFFFFFFF; ui.goto_screen(scan_screen); }
  }

  static void kb_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    if (!live(next_ms, 60000)) {             // between full redraws only the field changes
      if (kb_field_dirty) kb_draw_field();
      return;
    }

    touch.clear();
    header(kb_for ? TR("熱點密碼", "Hotspot Password") : TR("輸入密碼", "Enter Password"), kb_back);
    kb_draw_field();

    static const screenFunc_t key_cb[30] = {
      kb_key<0>,  kb_key<1>,  kb_key<2>,  kb_key<3>,  kb_key<4>,  kb_key<5>,  kb_key<6>,  kb_key<7>,  kb_key<8>,  kb_key<9>,
      kb_key<10>, kb_key<11>, kb_key<12>, kb_key<13>, kb_key<14>, kb_key<15>, kb_key<16>, kb_key<17>, kb_key<18>, kb_key<19>,
      kb_key<20>, kb_key<21>, kb_key<22>, kb_key<23>, kb_key<24>, kb_key<25>, kb_key<26>, kb_key<27>, kb_key<28>, kb_key<29>
    };
    constexpr int16_t ky = HEADER_H + 52, kp = 32, kh = 32, rp = 35;
    char k[2] = { 0, 0 };
    for (uint8_t r = 0; r < 3; r++) {
      uint8_t cnt = 0;
      for (uint8_t c = 0; c < 10; c++) if (kb_keys[kb_mode][r * 10 + c] != ' ') cnt++;
      const int16_t x0 = (TFT_WIDTH - cnt * kp) / 2 + 1;
      uint8_t slot = 0;
      for (uint8_t c = 0; c < 10; c++) {
        const uint8_t i = r * 10 + c;
        k[0] = kb_keys[kb_mode][i];
        if (k[0] == ' ') continue;
        Btn b; b.label = k;
        button(x0 + slot * kp, ky + r * rp, kp - 2, kh, b, key_cb[i]);
        slot++;
      }
    }

    const int16_t y4 = ky + 3 * rp + 1, h4 = TFT_HEIGHT - y4 - 2;
    static const char * const mode_lab[4] = { "abc", "ABC", "123", "#+=" };
    static const screenFunc_t mode_cb[4] = { kb_set_mode<0>, kb_set_mode<1>, kb_set_mode<2>, kb_set_mode<3> };
    for (uint8_t m = 0; m < 4; m++) {
      Btn b; b.label = mode_lab[m]; b.font = &F_S;
      if (m == kb_mode) { b.fg = C_ACCENT; b.border = C_ACCENT; }
      button(1 + m * 40, y4, 38, h4, b, mode_cb[m]);
    }
    { Btn b; b.label = TR("空白", "Spc"); b.font = &F_S; button(161, y4, 48, h4, b, kb_space); }
    { Btn b; b.label = "←"; b.fg = C_WARN; button(211, y4, 40, h4, b, kb_bs); }
    { Btn b; b.label = kb_for ? TR("確定", "OK") : TR("連線", "Join"); b.fg = C_ACCENT; b.border = C_ACCENT; button(253, y4, 66, h4, b, kb_ok); }
  }

  // =========================================================================
  // Hotspot (AP mode)
  // =========================================================================

  static void go_ap() {
    const qqs_wifi_net_t &n = qqs_wnet;      // already the hotspot: show the password it has
    if (n.mode == 1 && !strcmp(n.ssid, QQS_AP_NAME)) strcpy(ap_key, n.key);
    ap_arm_ms = 0;
    ap_sig = 0xFF;
    ui.goto_screen(ap_screen);
  }
  static void ap_set_key() { kb_open(1, ap_key); }
  static void ap_go() {
    if (!ap_arm_ms || ELAPSED(millis(), ap_arm_ms + 3000)) { ap_arm_ms = millis(); ap_sig = 0xFF; redraw(); return; }
    ap_arm_ms = 0;
    scan_from_ap = false;
    qqs_wifi_config(1, QQS_AP_NAME, ap_key);
    pg_start(1);
  }

  static void ap_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    const bool draw = live(next_ms, 500);
    const bool armed = ap_arm_ms && PENDING(millis(), ap_arm_ms + 3000);
    if (!armed) ap_arm_ms = 0;
    const qqs_wifi_net_t &n = qqs_wnet;
    const bool already = n.mode == 1 && !strcmp(n.ssid, QQS_AP_NAME) && !strcmp(n.key, ap_key);
    const uint8_t sig = uint8_t(armed) | (uint8_t(already) << 1);
    if (!draw || sig == ap_sig) return;
    ap_sig = sig;

    touch.clear();
    header(TR("熱點模式", "Hotspot"), go_wifi);
    canvas(0, HEADER_H, TFT_WIDTH, 144, C_BG);
    text(8, 4, F_S, C_MUTED, C_BG, TR("印表機自己開一個 Wi-Fi，手機或電腦直接連它，", "The printer makes its own Wi-Fi; connect directly,"));
    char nm[48];
    auto row = [&](const int16_t y, const char *label, const char *val, const uint16_t col) {
      text(8, y, F_M, C_MUTED, C_BG, label);
      text(70, y, F_M, col, C_BG, val);
    };
    row(40, TR("名稱", "Name"), QQS_AP_NAME, C_TEXT);
    if (ap_key[0]) fit(nm, ap_key, F_M, 240);
    row(62, TR("密碼", "Password"), ap_key[0] ? nm : TR("無（開放網路）", "None (open)"), ap_key[0] ? C_TEXT : C_WARN);
    row(84, TR("網址", "URL"), "192.168.4.1", C_TEXT);
    if (already) text(8, 112, F_S, C_OK, C_BG, TR("目前已經是這個熱點。", "Already on this hotspot."));
    else {
      text(8, 110, F_S, C_WARN, C_BG, TR("切換後會離開目前的網路。", "Switching leaves the current network."));
    }

    Btn k; k.icon = &qqs_i18_lock_open; k.label = TR("設定密碼", "Set Password");
    button(4, 180, 154, 56, k, ap_set_key);
    Btn g; g.icon = &qqs_i18_printer; g.label = armed ? TR("再按一次確認", "Tap again") : TR("切換到熱點", "Switch to Hotspot");
    if (armed) { g.fg = C_STOP; g.border = C_STOP; g.bg = C_STOPBG; }
    else { g.fg = C_ACCENT; g.border = C_ACCENT; }
    button(162, 180, 154, 56, g, ap_go);
  }

  // =========================================================================
  // Progress: joining a network (kind 0) / switching to the hotspot (kind 1)
  // =========================================================================

  static uint8_t pg_kind = 0;
  static millis_t pg_ms = 0;
  static uint16_t pg_rep0 = 0;
  static uint8_t pg_result = 0;     // 0 waiting, 1 done, 2 not yet after 20 s, 3 fell back to its own hotspot
  static uint32_t pg_sig = 0xFFFFFFFF;

  static void pg_start(const uint8_t kind) {
    pg_kind = kind;
    pg_ms = millis();
    pg_rep0 = qqs_wnet.reports;
    pg_result = 0;
    pg_sig = 0xFFFFFFFF;
    ui.goto_screen(pg_screen);
  }
  static void pg_retype() { kb_open(0, ws_key); }

  static void pg_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    const bool draw = live(next_ms, 500);

    // Judge every call: success may come after the 20 s note is already shown
    const qqs_wifi_net_t &n = qqs_wnet;
    const millis_t el = millis() - pg_ms;
    const bool fresh = n.reports != pg_rep0;
    if (pg_result != 1 && fresh) {
      const bool ok = pg_kind == 0
        ? (n.mode == 2 && n.state == 0x0A && !strcmp(n.ssid, ws_ssid) && !strcmp(n.key, ws_key))
        : (n.mode == 1 && !strcmp(n.ssid, QQS_AP_NAME) && !strcmp(n.key, ap_key));
      if (ok) {
        pg_result = 1;
        #if HAS_SOUND
          BUZZ(500, 2400);
        #endif
      }
      else if (pg_kind == 0 && el > 8000 && n.mode == 1 && !strncmp(n.ssid, "MKSWIFI", 7)) pg_result = 3;
    }
    if (pg_result == 0 && el > WIFI_TIMEOUT_MS) pg_result = 2;

    const uint32_t sig = (uint32_t(pg_result) << 24) | (pg_result ? 0 : _MIN(el / 1000, 999UL));
    if (!draw || sig == pg_sig) return;
    pg_sig = sig;

    touch.clear();
    header(pg_kind ? TR("熱點模式", "Hotspot") : TR("連線", "Join"), go_wifi);
    canvas(0, HEADER_H, TFT_WIDTH, 144, C_BG);
    char v[96], nm[48], ip[20];
    sprintf_P(ip, PSTR("%u.%u.%u.%u"), mks_wifi_ip[0], mks_wifi_ip[1], mks_wifi_ip[2], mks_wifi_ip[3]);
    fit(nm, pg_kind ? QQS_AP_NAME : ws_ssid, F_M, 300);

    switch (pg_result) {
      case 0:
        text_c(0, 14, TFT_WIDTH, F_L, C_TEXT, C_BG, pg_kind ? TR("切換中…", "Switching…") : TR("連線中…", "Connecting…"));
        text_c(0, 50, TFT_WIDTH, F_M, C_TEXT, C_BG, nm);
        sprintf_P(v, TR("%lu 秒", "%lu s"), (unsigned long)(el / 1000));
        text_c(0, 78, TFT_WIDTH, F_S, C_MUTED, C_BG, v);
        text_c(0, 100, TFT_WIDTH, F_S, C_DIM, C_BG, !fresh ? TR("模組重開中…", "Module restarting…") : (pg_kind ? TR("熱點開啟中…", "Starting hotspot…") : TR("模組正在連這個網路…", "Module joining the network…")));
        break;
      case 1:
        text_c(0, 14, TFT_WIDTH, F_L, C_OK, C_BG, pg_kind ? TR("熱點已開啟", "Hotspot is on") : TR("已連線", "Connected"));
        text_c(0, 50, TFT_WIDTH, F_M, C_TEXT, C_BG, nm);
        if (pg_kind) {
          sprintf_P(v, TR("網址 %s　密碼 %s", "URL %s  pass %s"), ip, ap_key[0] ? TR("（剛剛設的）", "(just set)") : TR("無", "none"));
          text_c(0, 80, TFT_WIDTH, F_S, C_TEXT, C_BG, v);
          text_c(0, 100, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("切片軟體的印表機位址要改成這個網址", "Use this address in your slicer"));
        }
        else {
          sprintf_P(v, PSTR("IP %s"), ip);
          text_c(0, 80, TFT_WIDTH, F_M, C_TEXT, C_BG, v);
          text_c(0, 108, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("IP 跟以前不同的話，切片軟體裡也要改", "If the IP changed, update your slicer"));
        }
        break;
      case 2:
        text_c(0, 14, TFT_WIDTH, F_L, C_STOP, C_BG, pg_kind ? TR("還沒確認到切換", "Switch not confirmed yet") : TR("20 秒還沒連上", "Not connected after 20 s"));
        text_c(0, 50, TFT_WIDTH, F_M, C_TEXT, C_BG, nm);
        if (pg_kind) text_c(0, 82, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("模組可能還在重開，稍後到 Wi-Fi 分頁看狀態", "Module may be restarting; see the Wi-Fi tab"));
        else {
          text_c(0, 82, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("請確認密碼（大小寫有分）", "Check the password (case-sensitive)"));
          text_c(0, 100, TFT_WIDTH, F_S, C_DIM, C_BG, TR("模組還會再試一下，連上的話這頁會自動更新", "Module keeps trying; this page updates"));
        }
        break;
      default:
        text_c(0, 14, TFT_WIDTH, F_L, C_STOP, C_BG, TR("連不上這個網路", "Can't join this network"));
        text_c(0, 50, TFT_WIDTH, F_M, C_TEXT, C_BG, nm);
        fit(nm, n.ssid, F_S, 120);
        sprintf_P(v, TR("模組已改開自己的熱點 %s（開放）", "Module opened hotspot %s (open)"), nm);
        text_c(0, 82, TFT_WIDTH, F_S, C_MUTED, C_BG, v);
        text_c(0, 100, TFT_WIDTH, F_S, C_MUTED, C_BG, TR("多半是密碼不對，可以重打再試", "Most likely a wrong password; retype it"));
        break;
    }

    if (pg_result == 1 || pg_kind == 1) {
      Btn b; b.icon = pg_result == 1 ? &qqs_i18_check : &qqs_i18_chevron_left; b.label = pg_result == 1 ? TR("完成", "Done") : TR("返回", "Back"); b.fg = C_ACCENT; b.border = C_ACCENT;
      button(83, 180, 154, 56, b, go_wifi);
    }
    else {
      Btn r; r.icon = &qqs_i18_lock_open; r.label = TR("重打密碼", "Retype"); r.enabled = pg_result != 0;
      button(4, 180, 154, 56, r, pg_retype);
      Btn b; b.icon = &qqs_i18_chevron_left; b.label = TR("返回", "Back");
      button(162, 180, 154, 56, b, go_wifi);
    }
  }

  static void go_scan() {
    scan_from_ap = qqs_wnet.mode == 1;
    scan_start();
    ui.goto_screen(scan_screen);
  }

  // =========================================================================
  // Module firmware: backup / restore / update the ESP8266 from the SD card (module/mks_wifi/qqs_espflash)
  // =========================================================================

  static uint32_t fw_sz[5];           // ESPSTUB.BIN, ESPBAK.BIN, MksWifi.bin, MksWifi_WebView.bin, MKS_WIFI_CUR
  static int8_t fw_arm = -1;          // button waiting for its second press
  static millis_t fw_arm_ms = 0;
  static uint8_t fw_sig = 0xFF;
  static void fwm_screen();
  static void fwp_screen();

  static char *fmt_bytes(char *o, uint32_t v) {     // "4,194,304 B"
    char t[16]; uint8_t n = 0;
    do { t[n++] = '0' + v % 10; v /= 10; } while (v);
    uint8_t k = 0;
    while (n) { o[k++] = t[--n]; if (n && n % 3 == 0) o[k++] = ','; }
    strcpy(o + k, " B");
    return o;
  }

  static void fwm_back() { if (fwm_from_info) go_info(); else go_wifi(); }
  static void go_fwm() {
    espf_scan_sd(fw_sz);
    fw_arm = -1; fw_sig = 0xFF;
    ui.goto_screen(fwm_screen);
  }

  static uint32_t fwp_sig = 0xFFFFFFFF;
  template<uint8_t OP> static void fw_go() {
    if (job_active() || espf_busy()) return;
    if (fw_arm != OP || ELAPSED(millis(), fw_arm_ms + 3000)) { fw_arm = OP; fw_arm_ms = millis(); fw_sig = 0xFF; redraw(); return; }
    fw_arm = -1;
    qqs_tftq_wraps = qqs_tft_unstuck = 0;
    espf_start(EspfOp(OP));
    fwp_sig = 0xFFFFFFFF;
    ui.goto_screen(fwp_screen);
  }

  static void fwm_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    const bool draw = live(next_ms, 500);
    if (fw_arm >= 0 && ELAPSED(millis(), fw_arm_ms + 3000)) fw_arm = -1;
    const uint8_t sig = uint8_t(fw_arm + 1);
    if (!draw || sig == fw_sig) return;
    fw_sig = sig;

    touch.clear();
    header(TR("模組韌體", "Module"), fwm_back);
    canvas(0, HEADER_H, TFT_WIDTH, 94, C_BG);
    char v[40];
    const bool nocard = fw_sz[0] == 0xFFFFFFFF, stub = !nocard && fw_sz[0];
    int16_t y = 3;
    auto row = [&](const char *label, const char *val, const uint16_t col) {
      text(6, y, F_S, C_MUTED, C_BG, label); text(66, y, F_S, col, C_BG, val); y += 18;
    };
    if (nocard) row(TR("SD 卡", "SD card"), TR("讀不到，請確認卡有插好", "Not readable, check the card"), C_STOP);
    else row("ESPSTUB", stub ? TR("用 SD 卡上的", "Using the SD card's") : TR("用內建的", "Using built-in"), C_OK);     // v3.2.25: built into the firmware
    row(TR("備份", "Backup"), fw_sz[1] ? fmt_bytes(v, fw_sz[1]) : TR("還沒有 ESPBAK.BIN", "No ESPBAK.BIN yet"), fw_sz[1] ? C_TEXT : C_DIM);
    if (fw_sz[2]) { char b[20]; sprintf_P(v, PSTR("MksWifi.bin  %s"), fmt_bytes(b, fw_sz[2])); row(TR("韌體", "Firmware"), v, C_TEXT); }
    else row(TR("韌體", "Firmware"), fw_sz[4] ? TR("沒有 MksWifi.bin（上次的已改名）", "No MksWifi.bin (last one renamed)") : TR("沒有 MksWifi.bin", "No MksWifi.bin"), C_DIM);
    if (fw_sz[3]) { char b[20]; sprintf_P(v, PSTR("WebView  %s"), fmt_bytes(b, fw_sz[3])); row(TR("網頁", "Web UI"), v, C_TEXT); }
    else row(TR("網頁", "Web UI"), TR("沒有 MksWifi_WebView.bin", "No MksWifi_WebView.bin"), C_DIM);
    text(6, y + 1, F_S, C_WARN, C_BG, TR("每個按鈕都要 3 秒內按兩次。建議先備份。", "Tap each twice within 3 s. Back up first."));

    // v3.2.47 (George): one word for the module on all four buttons; Back Up / Restore are the whole module flash
    const char * const lab[4] = { TR("備份模組", "Back Up Module"), TR("寫回模組", "Restore Module"), TR("更新模組", "Update Module"), TR("更新網頁", "Update Web UI") };
    static const qqs_bitmap_t * const ic[4] = { &qqs_i18_device_floppy, &qqs_i18_restore, &qqs_i18_refresh, &qqs_i18_refresh };
    static const screenFunc_t cb[4] = { fw_go<0>, fw_go<1>, fw_go<2>, fw_go<3> };
    const bool can = !nocard && !job_active();
    const bool en[4] = { can, can && fw_sz[1], can && fw_sz[2], can && fw_sz[3] };
    for (uint8_t i = 0; i < 4; i++) {
      Btn b; b.icon = ic[i]; b.enabled = en[i];
      if (fw_arm == i) { b.label = TR("再按一次確認", "Tap again"); b.fg = C_STOP; b.border = C_STOP; b.bg = C_STOPBG; }
      else b.label = lab[i];
      button(4 + (i & 1) * 158, 128 + (i >> 1) * 56, 154, 52, b, cb[i]);
    }
  }

  // ---- progress ----
  static void fw_retry() { if (!job_active()) { qqs_tftq_wraps = qqs_tft_unstuck = 0; espf_start(EspfOp(espf.op)); fwp_sig = 0xFFFFFFFF; redraw(); } }

  static const char *fw_err_text(char *o) {
    switch (espf.err) {
      case EE_SD:      return TR("SD 卡讀不到", "SD card not readable");
      case EE_NOSTUB:  return TR("沒有 ESPSTUB.BIN，或檔案不對", "No ESPSTUB.BIN, or a bad one");
      case EE_NOFILE:  return TR("SD 卡上找不到要寫的檔案", "File to write not found on SD");
      case EE_SIZE:    return TR("檔案大小不對（太大或是空的）", "Bad file size (too big or empty)");
      case EE_NOTIMG:  return TR("MksWifi.bin 不是 ESP8266 韌體", "MksWifi.bin is not ESP8266 firmware");
      case EE_FULL:    return TR("備份檔已有 10 個，請刪舊的", "10 backups exist, delete old ones");
      case EE_SYNC:    return TR("模組沒有回應", "No answer from module");
      case EE_OHAI:    return TR("stub 沒有啟動", "Stub did not start");
      case EE_BAUD:    return TR("三種速度都連不上", "No link at any baud rate");
      case EE_FLASHID: return TR("讀不到快閃型號", "Can't read flash ID");
      case EE_CMD:     sprintf_P(o, TR("模組回報錯誤（碼 %04X）", "Module error (code %04X)"), espf.err_code); return o;
      case EE_TIMEOUT: return TR("等太久沒有回應", "Timed out");
      case EE_DATA:    return TR("收到的資料不完整", "Incomplete data");
      case EE_MD5:     return TR("MD5 驗證不符", "MD5 mismatch");
      case EE_SDWRITE: return TR("SD 卡讀寫失敗", "SD read/write failed");
      case EE_RENAME:  return TR("已寫入並驗證，但檔案改名失敗", "Written and verified, rename failed");
      default:         return "";
    }
  }

  static void fwp_screen() {
    static millis_t next_ms = 0;
    ui.defer_status_screen();
    const bool draw = live(next_ms, 250);
    const uint32_t secs = (millis() - espf.stage_ms) / 1000;
    const uint8_t pct = espf.total ? uint8_t(uint64_t(espf.done) * 100 / espf.total) : 0;
    const uint32_t sig = (uint32_t(espf.running) << 31) | (uint32_t(espf.err) << 24) | (uint32_t(espf.stage) << 20)
                       | (uint32_t(pct) << 12) | _MIN(secs, 4095UL);
    if (!draw || sig == fwp_sig) return;
    // v3.2.25: draw only on an empty TFT queue. While writing, each espf_poll() holds the loop ~45 ms (4 KB on the
    // UART), so whole-page redraws once a second piled up faster than they were drawn (the 59-61 % "freeze").
    if (!tft.queue.is_empty()) return;
    fwp_sig = sig;

    const char * const title[4] = { TR("備份模組", "Back Up Module"), TR("寫回模組", "Restore Module"), TR("更新模組", "Update Module"), TR("更新網頁", "Update Web UI") };
    touch.clear();
    header(title[espf.op], espf.running ? nullptr : go_fwm);   // no way out while the module is in its bootloader

    // stage list (left)
    canvas(0, HEADER_H, 128, 144, C_BG);
    const char * const st_name[EST_COUNT] = { TR("進燒錄模式", "Boot mode"), TR("載入 stub", "Load stub"), TR("抹除", "Erase"), TR("寫入", "Write"), TR("驗證", "Verify"), TR("重開", "Restart") };
    int16_t y = 6;
    for (uint8_t i = 0; i < EST_COUNT; i++) {
      if (i == EST_ERASE && espf.op == ESPF_BACKUP) continue;
      const bool failed = espf.err && i == espf.stage, cur = !espf.err && espf.running && i == espf.stage,
                 done = i < espf.stage || (!espf.running && !espf.err);
      const uint16_t col = failed ? C_STOP : cur ? C_ACCENT : done ? C_OK : C_DIM;
      fill(10, y + 4, 8, 8, col);
      text(26, y, F_S, failed || cur ? col : done ? C_TEXT : C_DIM, C_BG,
           (i == EST_XFER && espf.op == ESPF_BACKUP) ? TR("讀取", "Read") : st_name[i]);
      y += 22;
    }

    // details (right)
    canvas(128, HEADER_H, TFT_WIDTH - 128, 144, C_BG);
    constexpr int16_t W = TFT_WIDTH - 128 - 6;
    char v[64];
    if (espf.err) {
      text(0, 6, F_L, C_STOP, C_BG, TR("失敗", "Failed"));
      sprintf_P(v, TR("停在「%s」", "Stopped at \"%s\""), (espf.stage == EST_XFER && espf.op == ESPF_BACKUP) ? TR("讀取", "Read") : st_name[espf.stage]);
      text(0, 42, F_S, C_TEXT, C_BG, v);
      text(0, 62, F_S, C_WARN, C_BG, fw_err_text(v));
      text(0, 90, F_S, C_MUTED, C_BG, espf.err == EE_RENAME ? (QQS_DEV ? TR("模組已更新好，只差改檔名。", "Module updated; only the rename failed.") : "")
           : (espf.stage <= EST_STUB || espf.op == ESPF_BACKUP) ? TR("模組沒有被改動。", "Module was not changed.") : TR("模組韌體可能不完整，請重試。", "Module FW may be incomplete, retry."));
    }
    else if (!espf.running) {
      text(0, 6, F_L, C_OK, C_BG, TR("完成", "Done"));
      if (espf.op == ESPF_BACKUP) { sprintf_P(v, TR("已存成 %s", "Saved as %s"), espf.file); text(0, 42, F_S, C_TEXT, C_BG, v); }
      else text(0, 42, F_S, C_TEXT, C_BG, TR("已寫入，MD5 驗證相符", "Written, MD5 matches"));
      if (espf.reported) {
        if (mks_wifi_net_state == 1) sprintf_P(v, TR("模組已開機 %u.%u.%u.%u", "Module up %u.%u.%u.%u"), mks_wifi_ip[0], mks_wifi_ip[1], mks_wifi_ip[2], mks_wifi_ip[3]);
        else strcpy_P(v, TR("模組已開機（還沒連上網路）", "Module up (no network yet)"));
        text(0, 62, F_S, C_OK, C_BG, v);
      }
      else text(0, 62, F_S, C_WARN, C_BG, TR("40 秒內沒收到模組回報", "No module report in 40 s"));
      if (espf.op != ESPF_BACKUP) {         // where the write spent its time (the 59% stall hunt)
        sprintf_P(v, TR("讀卡 最長 %ums 在 %uK", "SD read max %ums at %uK"), espf.sd_max, espf.sd_at);       // drawn with F_S
        text(0, 82, F_S, C_MUTED, C_BG, v);
        sprintf_P(v, TR("等模組 最長 %ums 在 %uK", "Module wait max %ums at %uK"), espf.esp_max, espf.esp_at);  // drawn with F_S
        text(0, 97, F_S, C_MUTED, C_BG, v);
      }
    }
    else if (espf.stage == EST_XFER && espf.total) {
      sprintf_P(v, PSTR("%u%%"), pct);
      text(0, 2, F_L, C_TEXT, C_BG, v);
      fill(0, 36, W, 8, C_TILE);
      fill(0, 36, int16_t(uint32_t(W) * pct / 100), 8, C_ACCENT);
      sprintf_P(v, TR("%lu／%lu KB", "%lu/%lu KB"), (unsigned long)(espf.done >> 10), (unsigned long)(espf.total >> 10));
      text(0, 52, F_S, C_TEXT, C_BG, v);
      if (espf.bps) { sprintf_P(v, PSTR("%lu KB/s"), (unsigned long)(espf.bps >> 10)); text(0, 70, F_S, C_MUTED, C_BG, v); }
    }
    else {
      const char * const doing[EST_COUNT] = { TR("重開模組進燒錄模式…", "Restarting module to boot mode…"), TR("載入 stub、讀快閃型號…", "Loading stub, reading flash ID…"), TR("抹除中…", "Erasing…"), "", TR("請模組算 MD5…", "Module computing MD5…"), TR("等模組開機回報…", "Waiting for module boot…") };
      text(0, 10, F_S, C_TEXT, C_BG, espf.op == ESPF_BACKUP && espf.stage == EST_VERIFY ? TR("讀回 SD 檔案比對…", "Reading back SD file…") : doing[espf.stage]);
      sprintf_P(v, TR("%lu 秒", "%lu s"), (unsigned long)secs);
      text(0, 30, F_S, C_MUTED, C_BG, v);
    }

    // link (bottom of the right panel)
    if (espf.flash_size && !espf.running && !espf.err && espf.op != ESPF_BACKUP) {
      sprintf_P(v, TR("停住 最長 %ums 在 %uK", "Stall max %ums at %uK"), espf.gap_max, espf.gap_at);       // drawn with F_S
      text(0, 112, F_S, C_MUTED, C_BG, v);
      if (espf.retries) sprintf_P(v, TR("重送 %u 次 在 %u %u %uK", "Resent %u at %u %u %uK"), espf.retries, espf.rs_at[0], espf.rs_at[1], espf.rs_at[2]);  // drawn with F_S
      else if (qqs_tft_unstuck || qqs_tftq_wraps) sprintf_P(v, TR("畫面卡住 %u　待畫超量 %u", "Screen stuck %u  queue over %u"), qqs_tft_unstuck, qqs_tftq_wraps);  // drawn with F_S
      else sprintf_P(v, TR("%lu bps　沒有重送", "%lu bps  no resends"), (unsigned long)espf.baud);       // drawn with F_S
      text(0, 128, F_S, espf.retries ? C_WARN : C_DIM, C_BG, v);
    }
    else if (espf.flash_size) {
      if (espf.retries) sprintf_P(v, espf.op == ESPF_BACKUP ? TR("%lu bps　重讀 %u 次", "%lu bps  reread %u") : TR("%lu bps　重送 %u 次", "%lu bps  resent %u"),   // drawn with F_S
                                  (unsigned long)espf.baud, espf.retries);
      else sprintf_P(v, PSTR("%lu bps"), (unsigned long)espf.baud);
      text(0, 112, F_S, espf.retries ? C_WARN : C_DIM, C_BG, v);
      sprintf_P(v, TR("快閃 %lu MB（%06lX）", "Flash %lu MB (%06lX)"), (unsigned long)(espf.flash_size >> 20), (unsigned long)espf.flash_id);
      text(0, 128, F_S, C_DIM, C_BG, v);
    }
    else if (espf.running) text(0, 128, F_S, C_DIM, C_BG, TR("過程中請不要關機", "Don't power off"));

    if (!espf.running) {
      if (espf.err) {
        Btn r; r.icon = &qqs_i18_refresh; r.label = TR("重試", "Retry"); r.fg = C_ACCENT; r.border = C_ACCENT; r.enabled = !job_active();
        button(4, 184, 154, 52, r, fw_retry);
        Btn k; k.icon = &qqs_i18_chevron_left; k.label = TR("返回", "Back");
        button(162, 184, 154, 52, k, go_fwm);
      }
      else {
        Btn k; k.icon = &qqs_i18_check; k.label = TR("完成", "Done"); k.fg = C_ACCENT; k.border = C_ACCENT;
        button(83, 184, 154, 52, k, go_fwm);
      }
    }
    else canvas(0, 184, TFT_WIDTH, 52, C_BG);
  }

#endif // MKS_WIFI

} // namespace qqs

#endif // QQS_UI
