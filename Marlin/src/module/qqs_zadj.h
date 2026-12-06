/**
 * QQS-Pro: Z adjust through the planner (replaces Delta Z babystepping)
 *
 * The stock Delta babystep flips the DIR of all three towers in the temperature ISR, sends one step and flips
 * back. On a TMC2208 (standalone, stealthChop) a tower moving the other way can be shut down by that, and stays
 * off until the motor power is cycled (seen four times on the QQ-S Pro, 2026-12).
 *
 * Here a Z adjustment is an offset added to Z in Planner::apply_modifiers(), after leveling and before the Delta
 * IK, so every step comes from normal planner blocks:
 *   target   what the user asked for (UI / M290), clamped to +-LIMIT
 *   planned  what the planner targets use; buffer_line() moves it toward target by at most RATE mm/s of the
 *            block's nominal time and commits it only when the block was accepted
 *   next     the offset of the block being queued (written into block_t::qqs_zadj before it is published)
 *   exec     the offset of the block the stepper ISR took last; Planner::quick_stop() falls back to it
 * With nothing queued (idle, paused) nudge() (M2018) queues one joint-space move of the same amount on all towers.
 * current_position stays in user coordinates. G28 clears everything (home_delta).
 */
#pragma once

#include "../inc/MarlinConfig.h"

#if ENABLED(QQS_ZADJ)

  #if DISABLED(DELTA) || DISABLED(BABYSTEPPING)
    #error "QQS_ZADJ is written for DELTA with BABYSTEPPING."
  #endif
  #if !HAS_POSITION_MODIFIERS
    #error "QQS_ZADJ needs HAS_POSITION_MODIFIERS (Planner::apply_modifiers)."
  #endif

  namespace qqs_zadj {
    constexpr float LIMIT     = 1.0f;   // mm, total either way
    constexpr float RATE      = 0.5f;   // mm/s, most Z added to a printing block, over its nominal time
    constexpr float RATE_IDLE = 2.0f;   // mm/s, feedrate of the M2018 move (the towers start from rest)

    extern float target, planned, next;
    extern volatile float exec;
    extern bool nudge_req;              // UI asked for M2018 (sent from the UI poll when the planner is empty)

    float request(const float d);       // returns the amount accepted (0 when not homed / at the limit)
    void clear();                       // G28
    void nudge();                       // M2018, main context only
    inline bool pending() { return ABS(target - planned) >= 0.005f; }   // half a step at 100 steps/mm
  }

#endif
