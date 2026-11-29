# Smooth LA review by GPT (v3.2.22.g) and what v3.2.23 took

`GPT_review_v3.2.22.g.md` is the report as received (2026-11-28); `firmware_changes.patch` its full patch.

Taken into v3.2.23:
- G01 one lookahead scan for both B and U horizons (`sla_rate_in_block`), same results, about 1/3 fewer block reads
- G02 64-bit pressure-rate / position-error / total-rate path (int32 overflowed with K >= ~2 and B = U = 0)
- G03 rate 0 also cancels a pulse already scheduled; a shorter interval applies in the same ISR pass
- `Planner::quick_stop()`: flag the abort before waking the stepper ISR

Not taken:
- G04 `sla_settling` in `Planner::busy()` (M400 waiting for the E tail): little gain, adds a way for
  `synchronize()` to wait on the stepper ISR
- G05 resetting Smooth LA on a block abort: a normal print stop aborts too, and the reset skips the pressure
  release (nozzle left pressurised -> ooze)

Host check (needs the v3.2.22 source as a zip):
    git -C <repo> archive --format=zip --prefix=qqsp-marlin-main/ <v3.2.22 commit> -o /tmp/orig.zip
    python3 qqs_tools/sla/g_review/run_host.py /tmp/orig.zip
`host.cpp` was changed for this tree: `G_SETTLE` (default 0) guards the G04 checks, `QQS_PERF` is 0.
