/**
 * QQS-Pro: Z adjust through the planner. See qqs_zadj.h.
 */
#include "../inc/MarlinConfig.h"

#if ENABLED(QQS_ZADJ)

#include "qqs_zadj.h"
#include "planner.h"
#include "motion.h"

namespace qqs_zadj {

  float target = 0, planned = 0, next = 0;
  volatile float exec = 0;
  bool nudge_req = false;

  float request(const float d) {
    if (!all_axes_homed()) return 0;
    const float t = constrain(target + d, -LIMIT, LIMIT), acc = t - target;
    target = t;
    return acc;
  }

  void clear() { target = planned = next = exec = 0; nudge_req = false; }

  // One joint-space move: Delta IK is h_i = z + sqrt(...), so at a fixed XY every tower moves by the same dz.
  // Whole steps only; a remainder under half a step is left for the next printing move to take along.
  void nudge() {
    nudge_req = false;
    if (!all_axes_homed() || planner.has_blocks_queued() || planner.cleaning_buffer_counter) return;
    const float spm = planner.settings.axis_steps_per_mm[A_AXIS];   // the towers share steps/mm
    const float d = roundf((target - planned) * spm) / spm;
    if (ABS(d) * spm < 0.5f) return;
    abce_pos_t t;
    LOOP_ABC(i) t[i] = planner.position[i] / spm + d;              // from the planner's own steps (not the
    TERN_(HAS_EXTRUDERS, t.e = planner.position.e * planner.mm_per_step[E_AXIS_N(active_extruder)]);   // stepper's: E may still settle)
    #if HAS_DIST_MM_ARG
      const xyze_float_t cart_dist_mm{0};
    #endif
    next = planned + d;
    if (planner.buffer_segment(t OPTARG(HAS_DIST_MM_ARG, cart_dist_mm), RATE_IDLE, active_extruder))
      planned = next;
    next = planned;
  }

}

#endif // QQS_ZADJ
