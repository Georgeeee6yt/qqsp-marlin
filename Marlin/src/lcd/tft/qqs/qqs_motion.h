/**
 * QQS-Pro v3 — delta reachability helpers and the QQS pause/resume G-codes.
 *
 *   M2000  Pause: retract, raise Z up to +50 (less near the top), park towards 30°
 *          (between the Y and Z towers) at the furthest point reachable at that height.
 *   M2001  Resume: back to XY, then Z, unretract, continue the SD print. No purge, no prompt.
 *   M2002  Before homing after a stop: lift up to 5 mm (clamped to what the carriages allow),
 *          then move to the centre if the straight path is reachable. Used by EVENT_GCODE_SD_ABORT.
 */
#pragma once

#include "../../../inc/MarlinConfig.h"

#if ENABLED(QQS_UI)

namespace qqs {
  // Every carriage stays at least `margin` below its homed (top) position, nozzle inside the printable radius.
  bool reachable(const xyz_pos_t &p, const float margin = 2.0f);
  // Highest Z reachable at this XY (>= 0), or -1 if none.
  float z_max_at(const float x, const float y);
  // Highest Z at which the whole straight XY move a -> b is reachable, -1 if it is not at any height.
  float seg_z_max(const xyz_pos_t &a, const xyz_pos_t &b);
  // Park point for a pause starting from `from`.
  xyz_pos_t park_point(const xyz_pos_t &from);
  // Straight XY move a -> b at a.z stays reachable (13 samples).
  bool segment_ok(const xyz_pos_t &a, const xyz_pos_t &b);
}

void qqs_M2000();
void qqs_M2001();
void qqs_M2002();
void qqs_M2010();   // time the printing animation (average µs per frame)   // Stop: lift up to 5 mm (never past the reachable top), centre if the path is clear

#if ENABLED(ADVANCED_PAUSE_FEATURE)
  // In pause.cpp (needs its private resume_position)
  bool qqs_resume_unpark();   // false = not resumed (not hot enough, position unknown)
  // v3.4.5: filament changed while paused (Load / Extrude was the last thing done): the nozzle is primed,
  // so resuming skips the un-retract of the pause's retract (it would leave a blob where the print restarts)
  extern bool qqs_pause_primed;
  void qqs_pause_forget();   // Stop: drop the M2000 pause's saved modes
  void qqs_pause_own();      // Filament page opened while paused: save the modes if the pause has none yet
  void qqs_pause_poll();     // sys_poll: forget them once nothing is paused
#endif

#endif
