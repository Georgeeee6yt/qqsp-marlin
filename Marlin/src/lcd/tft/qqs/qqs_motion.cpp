/**
 * QQS-Pro v3 — delta reachability helpers and the QQS pause/resume G-codes.
 */
#include "../../../inc/MarlinConfig.h"

#if ENABLED(QQS_UI)

#include "qqs_motion.h"
#include "qqs_settings.h"
#include "../../../module/motion.h"
#include "../../../module/delta.h"
#include "../../../module/planner.h"
#include "../../../gcode/gcode.h"
#include "../../../gcode/queue.h"
#include "../../../sd/cardreader.h"
#include "../../../feature/powerloss.h"
#include "../../marlinui.h"
#include "../tft.h"
#include "qqs_ui.h"

#if ENABLED(ADVANCED_PAUSE_FEATURE)
  #include "../../../feature/pause.h"
#endif

namespace qqs {

  // Carriage height of tower i for nozzle position p (same formula as Marlin's DELTA_Z).
  static bool carriage_z(const xyz_pos_t &p, const uint8_t i, float &cz) {
    const float d2 = sq(delta_tower[i].x - p.x) + sq(delta_tower[i].y - p.y),
                l2 = delta_diagonal_rod_2_tower[i];
    if (d2 >= l2) return false;
    cz = p.z + SQRT(l2 - d2);
    return true;
  }

  bool reachable(const xyz_pos_t &p, const float margin) {
    if (p.z < 0 || HYPOT2(p.x, p.y) > sq(float(DELTA_PRINTABLE_RADIUS))) return false;
    const xyz_pos_t home = { 0, 0, delta_height };
    LOOP_ABC(i) {
      float c, top;
      if (!carriage_z(p, i, c) || !carriage_z(home, i, top)) return false;
      // QQS-Pro Z adjust lifts the carriages by up to that much more than p.z says (it stays applied while parked)
      const float zadj = TERN0(QQS_ZADJ, _MAX(0.0f, _MAX(qqs_zadj::target, qqs_zadj::planned)));
      if (c + zadj > top - margin) return false;
    }
    return true;
  }

  float z_max_at(const float x, const float y) {
    xyz_pos_t p = { x, y, 0 };
    if (!reachable(p)) return -1;
    float lo = 0, hi = delta_height;
    for (uint8_t n = 0; n < 20; n++) {       // bisection, ~0.0003 mm
      p.z = (lo + hi) * 0.5f;
      if (reachable(p)) lo = p.z; else hi = p.z;
    }
    return lo;
  }

  // v3.4.6 (GPT R3 F14-A): both ends within reach is not enough: on the way the move can pass closer to a tower, whose
  // carriage then has to go up to 7 mm higher than at either end. Each tower is worst at the point nearest to it.
  // (No radius check: it would turn down a print right at the edge for a rounding error.)
  float seg_z_max(const xyz_pos_t &a, const xyz_pos_t &b) {
    const xyz_pos_t home = { 0, 0, delta_height };
    const float dx = b.x - a.x, dy = b.y - a.y, l2 = HYPOT2(dx, dy);
    float top = delta_height;
    LOOP_ABC(i) {
      const float t = l2 > 0 ? constrain(((delta_tower[i].x - a.x) * dx + (delta_tower[i].y - a.y) * dy) / l2, 0.0f, 1.0f) : 0;
      const xyz_pos_t p = { a.x + t * dx, a.y + t * dy, 0 };
      float c, h;
      if (!carriage_z(p, i, c) || !carriage_z(home, i, h)) return -1;
      NOMORE(top, h - c - 2 - TERN0(QQS_ZADJ, _MAX(0.0f, _MAX(qqs_zadj::target, qqs_zadj::planned))));   // 2 = reachable()'s margin
    }
    return top;
  }

  // Furthest reachable radius along `ang` at height z (2 mm steps, 3 mm back-off).
  static float r_max(const float z, const float c, const float s) {
    float best = -1;
    for (float r = 0; r <= DELTA_PRINTABLE_RADIUS; r += 2) {
      const xyz_pos_t p = { r * c, r * s, z };
      if (!reachable(p)) break;
      best = r;
    }
    return best < 0 ? -1 : _MAX(0.0f, best - 3);
  }

  bool segment_ok(const xyz_pos_t &a, const xyz_pos_t &b) {
    for (uint8_t k = 0; k <= 12; k++) {
      const float t = k / 12.0f;
      const xyz_pos_t p = { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z };
      if (!reachable(p)) return false;
    }
    return true;
  }

  xyz_pos_t park_point(const xyz_pos_t &from) {
    constexpr float c = 0.8660254f, s = 0.5f;   // 30°: between the Y (330°) and Z (90°) towers
    const float top = z_max_at(from.x, from.y);
    for (float z = _MIN(from.z + 50, top); z > from.z; z -= 5) {
      const float r = r_max(z, c, s);
      if (r < 0) continue;
      const xyz_pos_t start = { from.x, from.y, z }, park = { r * c, r * s, z };
      if (segment_ok(start, park)) return park;
    }
    // Nothing better: stay where we are
    return from;
  }

} // namespace qqs

#if ENABLED(ADVANCED_PAUSE_FEATURE)
  // v3.4.5: the print's relative/absolute modes and feedrate as they were when it paused. The Filament page
  // (reachable while paused) sends M83 … M82 and G1 … F300; without this a relative-E print would come back
  // absolute, and a print whose next move has no F would crawl at 5 mm/s.
  extern bool qqs_park_exact;     // nozzle.cpp
  static axis_bits_t pz_rel;
  static feedRate_t pz_feed;
  static bool pz_valid = false;   // GPT R1 F2: only an M2000 pause has them; M125 in a file pauses too
  void qqs_pause_forget() { pz_valid = false; qqs_pause_primed = false; }   // Stop
  // GPT R2-2: a pause that did not come from M2000 (M125 in the file) gets its modes saved when the Filament
  // page opens, before that page changes them; and whatever ended the pause (M2001, M24, Stop, an abort),
  // nothing saved outlives it (sys_poll calls qqs_pause_poll).
  void qqs_pause_own() {
    if (pz_valid || !did_pause_print) return;
    pz_rel = gcode.axis_relative;
    pz_feed = feedrate_mm_s;
    pz_valid = true;
  }
  void qqs_pause_poll() { if (!did_pause_print && (pz_valid || qqs_pause_primed)) qqs_pause_forget(); }
#endif

void qqs_M2000() {
  #if ENABLED(ADVANCED_PAUSE_FEATURE)
    if (did_pause_print) return;
    if (!IS_SD_PRINTING()) { ui.set_status(TR("沒有在列印", "Not printing")); return; }   // or the file was just read to its end
    TERN_(POWER_LOSS_RECOVERY, queue.qqs_unread_sd());   // v3.4.7: or up to 16 moves of the print ran at the park point
    pz_rel = gcode.axis_relative;
    pz_feed = feedrate_mm_s;
    pz_valid = true;
    qqs_pause_primed = false;
    const xyz_pos_t park = qqs::park_point(current_position);
    ui.set_status(TR("停靠中…", "Parking…"));
    qqs_park_exact = true;
    pause_print(-(PAUSE_PARK_RETRACT_LENGTH), park, false, 0);
    qqs_park_exact = false;
    ui.set_status(TR("已暫停，按「繼續」接著印", "Paused, tap Resume to continue"));
  #endif
}

void qqs_M2002() {
  if (axes_should_home()) return;
  planner.synchronize();
  const float top = qqs::z_max_at(current_position.x, current_position.y);
  if (top > current_position.z) do_blocking_move_to_z(_MIN(current_position.z + 5, top), 10);
  const xyz_pos_t centre = { 0, 0, current_position.z };
  if (qqs::reachable(centre) && qqs::segment_ok(current_position, centre)) {
    destination = current_position;
    destination.x = destination.y = 0;
    prepare_internal_move_to_destination(50);
    planner.synchronize();
  }
}

/**
 * M2010: time the printing animation. Draws 20 frames and reports the average time per frame
 * (building the frame + rendering it to the screen), which is the CPU the main loop spends on
 * every animation tick.
 */
void qqs_M2010() {
  uint32_t us[2];
  for (uint8_t full = 0; full < 2; full++) {
    const uint32_t t0 = micros();
    for (uint8_t i = 0; i < 20; i++) {
      qqs::anim_draw(full);
      tft.queue.sync();
    }
    us[full] = (micros() - t0) / 20;
  }
  SERIAL_ECHOLNPGM("QQS anim tick: ", us[0], " us  full: ", us[1], " us");
  ui.refresh(LCDVIEW_CLEAR_CALL_REDRAW);
}

void qqs_M2001() {
  #if ENABLED(ADVANCED_PAUSE_FEATURE)
    if (!did_pause_print) return;
    ui.set_status(TR("回到原位…", "Returning…"));
    if (!qqs_resume_unpark()) return;   // v3.4.6 (GPT R2 F14): still paused, the reason is on the status line
    if (pz_valid) {                 // after the moves above (they use their own feedrates)
      gcode.axis_relative = pz_rel;
      feedrate_mm_s = pz_feed;
    }
    pz_valid = false;
    ui.set_status(TR("繼續列印", "Resume Print"));
  #endif
}

#endif // QQS_UI
