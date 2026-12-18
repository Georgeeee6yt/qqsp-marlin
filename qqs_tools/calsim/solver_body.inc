  struct DParams { double H, adj[3], R, ang[3]; };   // ang: M665 X/Y/Z tower angle trim (deg)

  static void towers(const DParams &p, double tx[3], double ty[3]) {
    static const double base[3] = { 210, 330, 90 };
    LOOP_ABC(i) {
      const double a = RADIANS(base[i] + p.ang[i]);
      tx[i] = p.R * cos(a); ty[i] = p.R * sin(a);
    }
  }

  static double rod2(const uint8_t i) { const double l = delta_diagonal_rod + delta_diagonal_rod_trim[i]; return l * l; }

  // Carriage heights (in the frame set up by homing) for a nozzle position.
  static void ik(const double x, const double y, const double z, const DParams &p, double c[3]) {
    double tx[3], ty[3]; towers(p, tx, ty);
    LOOP_ABC(i) c[i] = z + sqrt(rod2(i) - sq(x - tx[i]) - sq(y - ty[i]));
  }

  // Nozzle Z for carriage heights c (trilateration, lower intersection).
  static double fk_z(const double c[3], const DParams &p) {
    double tx[3], ty[3]; towers(p, tx, ty);
    const double p1[3] = { tx[0], ty[0], c[0] };
    double ex[3] = { tx[1] - p1[0], ty[1] - p1[1], c[1] - p1[2] };
    const double d = sqrt(sq(ex[0]) + sq(ex[1]) + sq(ex[2]));
    LOOP_L_N(k, 3) ex[k] /= d;
    const double p13[3] = { tx[2] - p1[0], ty[2] - p1[1], c[2] - p1[2] };
    const double i = ex[0] * p13[0] + ex[1] * p13[1] + ex[2] * p13[2];
    double ey[3] = { p13[0] - i * ex[0], p13[1] - i * ex[1], p13[2] - i * ex[2] };
    const double j = sqrt(sq(ey[0]) + sq(ey[1]) + sq(ey[2]));
    LOOP_L_N(k, 3) ey[k] /= j;
    const double ez[3] = { ex[1] * ey[2] - ex[2] * ey[1], ex[2] * ey[0] - ex[0] * ey[2], ex[0] * ey[1] - ex[1] * ey[0] };
    const double r1 = rod2(0), r2 = rod2(1), r3 = rod2(2);
    const double X = (r1 - r2 + d * d) / (2 * d),
                 Y = (r1 - r3 + i * i + j * j) / (2 * j) - (i / j) * X,
                 Z = -sqrt(_MAX(0.0, r1 - X * X - Y * Y));
    return p1[2] + X * ex[2] + Y * ey[2] + Z * ez[2];
  }

  // Homed carriage height (frame) = IK(0, 0, H); physical carriage = endstop + adj.
  // A touch measured at (x, y, z) with params p0 is re-evaluated with params p.
  static double z_with(const double x, const double y, const double z, const DParams &p0, const DParams &p) {
    double c0[3], cnew[3], top0[3], top[3];
    ik(x, y, z, p0, c0);
    ik(0, 0, p0.H, p0, top0);
    ik(0, 0, p.H, p, top);
    LOOP_ABC(i) cnew[i] = c0[i] - top0[i] + p0.adj[i] - p.adj[i] + top[i];
    return fk_z(cnew, p);
  }

  // Thin-plate spline through n scattered values (v3.2.28, bed-shape mesh). Coordinates in units of 100 mm keep
  // the float system well scaled. w: n + 3 weights (n kernels, then 1, x, y). Simulator: best of IDW p2 / p4 / TPS.
  static float tps_u(const float r2) { return r2 > 1e-8f ? 0.5f * r2 * logf(r2) : 0; }
  bool tps_fit(const float *px, const float *py, const float *v, const uint8_t n, float *w) {
    const uint8_t N = n + 3;
    float A[CAL_MAX_PTS + 3][CAL_MAX_PTS + 4];
    LOOP_L_N(i, N) LOOP_L_N(j, N + 1) A[i][j] = 0;
    LOOP_L_N(i, n) {
      LOOP_L_N(j, n) A[i][j] = tps_u(sq((px[i] - px[j]) * 0.01f) + sq((py[i] - py[j]) * 0.01f));
      A[i][n] = 1; A[i][n + 1] = px[i] * 0.01f; A[i][n + 2] = py[i] * 0.01f;
      A[n][i] = 1; A[n + 1][i] = px[i] * 0.01f; A[n + 2][i] = py[i] * 0.01f;
      A[i][N] = v[i];
    }
    LOOP_L_N(c, N) {
      uint8_t piv = c;
      for (uint8_t q = c + 1; q < N; q++) if (ABS(A[q][c]) > ABS(A[piv][c])) piv = q;
      if (ABS(A[piv][c]) < 1e-9f) return false;
      if (piv != c) LOOP_L_N(k, N + 1) { const float t = A[c][k]; A[c][k] = A[piv][k]; A[piv][k] = t; }
      LOOP_L_N(q, N) if (q != c) {
        const float f = A[q][c] / A[c][c];
        LOOP_L_N(k, N + 1) A[q][k] -= f * A[c][k];
      }
    }
    LOOP_L_N(i, N) { w[i] = A[i][N] / A[i][i]; if (!isfinite(w[i])) return false; }   // v3.3.1: NaN passes the pivot test
    return true;
  }
  float tps_at(const float *px, const float *py, const float *w, const uint8_t n, const float x, const float y) {
    float s = w[n] + w[n + 1] * x * 0.01f + w[n + 2] * y * 0.01f;
    LOOP_L_N(k, n) s += w[k] * tps_u(sq((x - px[k]) * 0.01f) + sq((y - py[k]) * 0.01f));
    return s;
  }

  static float probe_z() { return TERN0(HAS_BED_PROBE, probe.offset.z); }

  bool cal_solve(const float z[], const uint8_t idx[], const uint8_t n) {
    DParams p0;
    p0.H = delta_height - probe_z();
    LOOP_ABC(i) { p0.adj[i] = delta_endstop_adj[i]; p0.ang[i] = delta_tower_angle_trim[i]; }
    p0.R = delta_radius;

    // Unknowns: H, adj X, adj Y, R, angle X, angle Y. Held: adj Z (the common part of the three adj is H) and
    // angle Z (turning all three towers together only turns the machine).
    constexpr uint8_t U = 6;
    DParams p = p0;
    double r[CAL_MAX_PTS], J[U][CAL_MAX_PTS];
    auto eval = [&](const DParams &q, double *out) {
      LOOP_L_N(k, n) out[k] = z_with(cal_pts[idx[k]][0], cal_pts[idx[k]][1], z[k], p0, q);
    };
    auto param = [](DParams &q, const uint8_t u) -> double & {
      switch (u) { case 0: return q.H; case 1: return q.adj[0]; case 2: return q.adj[1]; case 3: return q.R; case 4: return q.ang[0]; default: return q.ang[1]; }
    };
    LOOP_L_N(iter, 8) {
      eval(p, r);
      LOOP_L_N(u, U) {
        DParams q = p;
        const double h = 1e-4;
        param(q, u) += h;
        double rr[CAL_MAX_PTS];
        eval(q, rr);
        LOOP_L_N(k, n) J[u][k] = (rr[k] - r[k]) / h;
      }
      // Normal equations (J^T J) dq = -J^T r, Gauss-Jordan with partial pivoting
      double M[U][U + 1];
      LOOP_L_N(a, U) {
        LOOP_L_N(b, U) { double s = 0; LOOP_L_N(k, n) s += J[a][k] * J[b][k]; M[a][b] = s; }
        double g = 0; LOOP_L_N(k, n) g -= J[a][k] * r[k]; M[a][U] = g;
      }
      LOOP_L_N(c, U) {
        uint8_t piv = c;
        for (uint8_t q = c + 1; q < U; q++) if (ABS(M[q][c]) > ABS(M[piv][c])) piv = q;
        if (ABS(M[piv][c]) < 1e-12) return false;
        if (piv != c) LOOP_L_N(k, U + 1) { const double t = M[c][k]; M[c][k] = M[piv][k]; M[piv][k] = t; }
        LOOP_L_N(q, U) if (q != c) {
          const double f = M[q][c] / M[c][c];
          LOOP_L_N(k, U + 1) M[q][k] -= f * M[c][k];
        }
      }
      LOOP_L_N(u, U) param(p, u) += M[u][U] / M[u][u];
    }

    eval(p, r);
    cal_res.resid_max = 0;
    LOOP_L_N(k, n) { cal_res.resid[k] = r[k]; cal_res.idx[k] = idx[k]; NOLESS(cal_res.resid_max, float(ABS(r[k]))); }
    cal_res.n = n;

    // Normalise: highest adjustment = 0 (moving all three by k is the same as moving H by k)
    const double k = _MAX(p.adj[0], _MAX(p.adj[1], p.adj[2]));
    LOOP_ABC(i) { cal_res.adj[i] = p.adj[i] - k; cal_res.ang[i] = p.ang[i]; }
    cal_res.H = p.H - k + probe_z();
    cal_res.R = p.R;
    // Sanity: refuse wild answers (bad measurements). v3.3.1: NaN / Inf first (every comparison with NaN is false)
    if (!isfinite(cal_res.H) || !isfinite(cal_res.R) || !isfinite(cal_res.resid_max)) return false;
    LOOP_ABC(i) if (!isfinite(cal_res.adj[i]) || !isfinite(cal_res.ang[i])) return false;
    if (ABS(cal_res.H - delta_height) > 5 || ABS(cal_res.R - delta_radius) > 5) return false;
    LOOP_ABC(i) if (cal_res.adj[i] < -5 || ABS(cal_res.ang[i]) > 3) return false;
    return true;
  }
