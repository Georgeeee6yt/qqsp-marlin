# Delta calibration simulator (2026-12-03)

Virtual QQ-S that moves like Marlin 2.1.2.1 (DELTA_Z IK; homing = carriages at switch + M666; homed Z = H - probe.offset.z),
paper test by bisection, and the firmware's own solver (`solver_body.inc`, `pts.inc` copied verbatim from qqs_tools.cpp;
re-copy them after changing the solver).

    g++ -O2 -std=c++17 -o sweep sweep.cpp && ./sweep

- sim.cpp: firmware 4-unknown solve vs machines with H/M666/R errors, tower angle, rod length, bed bump, paper noise.
- sim2.cpp: 6-unknown solve (+ X/Y tower angle, Z held) in the sim only.
- sim3.cpp: XY error and point patterns.
- sweep.cpp: tower skew 0..1.5 deg per tower, random machines, noise.

Findings: the firmware solve matches Marlin (exact in one round when only H/M666/R are off). A tower angle error is not
in the 4-unknown model: 0.3 deg leaves 0.19-0.26 mm on the bed and 0.48 mm XY while the points look flat (4 points read 0).
6 unknowns recover 0..1.5 deg on any tower exactly (296/300 random machines in one round, all within 2); with +-0.03 paper
noise flatness ~0.04 mm, XY ~0.05 mm. Outer points matter most: 13 points (centre + 6 at r120 + 6 at r60) 0.040 /
19 points 0.031 vs 7 points 0.058 (median).

v3.2.27 (the firmware now solves the tower angles): `fwtest.cpp` runs the firmware solver (re-copied into
solver_body.inc / pts.inc) on model.cpp's machine: `g++ -O2 -std=c++17 -o fwtest fwtest.cpp && ./fwtest`.
Result: 0..1.5 deg on any tower solved in one round (13 and 19 points), 300 random machines all flat (299 in round 1),
paper noise +-0.03 with 0.3 deg: 13 points flat 0.039 / XY 0.044, 19 points flat 0.029 / XY 0.034 (median).
sim.cpp / sim2.cpp / sim3.cpp / sweep.cpp are the earlier research against the v3.2.26 solver (old API; they no
longer build against the new solver_body.inc).

v3.2.28 (bed-shape mesh from the leftover): `mesh2.cpp` compares IDW p2 / p4, thin-plate spline (exact / smoothed)
and the firmware's float TPS (tps_fit / tps_at, in solver_body.inc) on warped beds. Shapes that look like H/R/tower
errors (bowl, twist) are absorbed by the 6 values; an edge that lifts more on one side is not. The mesh helps
partly: edge lifted 0.4 (front more) 0.170 -> 0.094 mm, rim curl 0.2 0.145 -> 0.110 (13 points, no noise); on a flat
bed it only adds the paper noise (0.041 -> 0.053), hence the firmware builds it only when the leftover > 0.05.
13-19 hand points cannot describe a rim fully; a probe mesh (G29, 81 points) will do better.
