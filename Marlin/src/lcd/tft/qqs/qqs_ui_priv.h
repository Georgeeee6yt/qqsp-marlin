/**
 * QQS-Pro v3 UI — helpers shared by the screen files (qqs_ui.cpp, qqs_ui_tools.cpp).
 */
#pragma once

#include "../../../inc/MarlinConfig.h"
#include "../../marlinui.h"
#include "../../../MarlinCore.h"
#include "../../../sd/cardreader.h"
#include "qqs_draw.h"
#include "qqs_anim2_data.h"

extern uint16_t qqs_tftq_wraps, qqs_tft_unstuck;   // TFT queue wrap-arounds / aborted stuck screen DMA (v3.2.25)

namespace qqs {
  void ex_poll();                        // qqs_ui_tools.cpp: extruder-page test clean-up (called from sys_poll)
  void term_close();                     // qqs_ui_tools.cpp: the G-code page was left without its Back button
  inline void redraw() { ui.refresh(LCDVIEW_REDRAW_NOW); }
  inline bool job_active() { return printJobOngoing() || card.isFileOpen(); }
  // v3.4.4: G-code running or moves queued (homing from any source, jogging...). SD mounts and
  // tools that drive the motors wait for this to clear. true + "Busy" status when busy.
  bool busy_refuse();

  // For screens with live values / background logic: keeps the handler being called and
  // asks for a redraw every `period` ms. Returns whether this call should draw.
  bool live(millis_t &next_ms, const uint16_t period);
  // Inject G-code from the UI (one batch at a time, 64 bytes max). false + status message if busy.
  bool run(const char *g);
  // "12.34" / "-0.50" without printf float support. o: at least 16 bytes.
  char *f2(char *o, const float v);

  void go_settings();
  void go_info();                           // v3.2.46: the Firmware page
  void go_calib();                          // v3.2.46: settings groups
  void go_checks();

  // qqs_ui_tools.cpp
  void go_zoff();
  void go_cal();
  void go_mm();                             // v3.2.44: manual (paper) mesh, the calibration wizard on the G29 grid
  void go_sensors();
  void open_bs_prompt(const float total);   // end of a print with Z babystepping: offer to keep it
  void go_endstop_rep();                    // v3.2.46: endstop repeatability straight from Checks
  void go_wifi();
  void go_fwm_info();                       // v3.2.46: module firmware page opened from the Firmware page (back goes there)
  // Save button with its own feedback (pages without a status line)
  void save_feedback(const bool ok);
  void save_feedback_poll();
  void save_button(const int16_t x, const int16_t y, const int16_t w, const int16_t h, screenFunc_t cb, const bool enabled = true,
                   const qqs_bitmap_t *icon = nullptr);
  void save_queued();                          // v3.2.45: M500 through the queue; save_button shows … then 已存 / 失敗
  void mesh_note(const char *m);               // v3.2.45: a line on the mesh page for 8 s (it has no status line)
  void sensor_poll();                       // from tft_idle: count endstop edges while the sensor page is open
  void go_term();
  void go_pid();
  void go_pid_run(const bool bed);          // v3.3.3: open the PID page and start hotend / bed tuning
  void go_params();
  void go_toggles();
  // qqs_ui_probe.cpp (v3.3)
  void go_probe();
  void go_mesh();
  void go_probe_rep();                      // v3.2.46: probe repeatability from Checks
  // qqs_ui_drv.cpp (v3.2.39): motor direction test, TMC / A4988 bin swap
  void go_drv_test();
  // qqs_ui_wz.cpp (v3.3.0): tuning wizard. The pages report a finished (saved) step with wz_event; the back
  // buttons that lead to Settings / Calibrate / Checks come back to the wizard while it runs (wz_back).
  enum : uint8_t { S_REP, S_PIDH, S_PIDB, S_PH, S_AUTO, S_Z0, S_CAL, S_MM, S_FIRST, S_ESTEP, S_COUNT };
  void go_wz();
  // qqs_ui_dg.cpp (v3.4.0): drive check (probe mesh vs paper points, per tower)
  void go_dg();
  void go_dg_result();
  void go_mm_dg();                            // qqs_ui_tools.cpp: the 25 paper points
  void dg_start_probe();                      // qqs_ui_probe.cpp: G29 from the drive check page
  bool dg_can_probe();                        // probe fitted, nozzle cool, nothing running
  void wz_event(const uint8_t step, const bool ok);
  bool wz_back();
  bool wz_running();
  void wz_poll();
  bool wz_boot();
  bool drv_boot();
  void drv_poll();

  // qqs_anim2.cpp: the probe / PID animations (base picture + slots, see qqs_tools/anim2/gen_anim2.py)
  struct Anim2 {
    const qqs_anim2_t *a = nullptr;
    int16_t x = 0, y = 0;
    uint8_t cur[8], st[8];                // drawn / wanted state per slot
    void begin(const qqs_anim2_t &an, const int16_t x_, const int16_t y_);   // every slot to its base state
    void set(const uint8_t slot, const uint8_t s);
    void full();                          // the whole 160 x 120 picture, in its own canvas
    bool step();                          // only the slots that changed (each its own canvas); false: nothing to do
  };
  void wifi_status(void (*out)(const char *));   // M2012 reply lines for the Wi-Fi module (qqs_ui.cpp)
  // From tft_idle: animation frames and the once-a-second values on the probe job / PID screens
  void probe_anim_idle();
  void pid_anim_idle();
}
