/* fdlibm 5.3 ports of exp, tan (with its kernel) and atan2, written against the helpers of fdlibm.inc (gm__dm_hi, gm__dm_lo, gm__dm_set_hi,
   gm__dm_set_lo, gm__dm_rem_pio2, gm_atan). Transcribed from the fdlibm-derived e_exp.c, k_tan.c, s_tan.c and e_atan2.c of SDL3's src/libm
   (the same Sun code the original's CRT descends from). Included by gfxmath.h inside GFXMATH_IMPLEMENTATION.
   ====================================================
   Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.

   Developed at SunPro, a Sun Microsystems, Inc. business.
   Permission to use, copy, modify, and distribute this
   software is freely granted, provided that this notice
   is preserved.
   ==================================================== */

GFXMATH_API double gm_exp(double x)
{
  static const double halF[2] = { 0.5, -0.5 }, huge = 1.0e+300, twom1000 = 9.33263618503218878990e-302, o_threshold = 7.09782712893383973096e+02,
                      u_threshold = -7.45133219101941108420e+02, ln2HI[2] = { 6.93147180369123816490e-01, -6.93147180369123816490e-01 },
                      ln2LO[2] = { 1.90821492927058770002e-10, -1.90821492927058770002e-10 }, invln2 = 1.44269504088896338700e+00,
                      P1 = 1.66666666666666019037e-01, P2 = -2.77777777770155933842e-03, P3 = 6.61375632143793436117e-05, P4 = -1.65339022054652515390e-06,
                      P5 = 4.13813679705723846039e-08;
  double y, hi = 0.0, lo = 0.0, c, t;
  int32_t k = 0, xsb;
  uint32_t hx;

  hx = gm__dm_hi(x);
  xsb = (int32_t)((hx >> 31) & 1);
  hx &= 0x7fffffffu;
  if (hx >= 0x40862E42u) {
    if (hx >= 0x7ff00000u) {
      const uint32_t lx = gm__dm_lo(x);
      if (((hx & 0xfffffu) | lx) != 0) return x + x;
      return xsb == 0 ? x : 0.0;
    }
    if (x > o_threshold) return gm__dm_words(0x7ff00000u, 0); /* overflow: +inf */
    if (x < u_threshold) return twom1000 * twom1000;
  }
  if (hx > 0x3fd62e42u) {
    if (hx < 0x3FF0A2B2u) {
      hi = x - ln2HI[xsb];
      lo = ln2LO[xsb];
      k = 1 - xsb - xsb;
    } else {
      k = (int32_t)(invln2 * x + halF[xsb]);
      t = k;
      hi = x - t * ln2HI[0];
      lo = t * ln2LO[0];
    }
    x = hi - lo;
  } else if (hx < 0x3e300000u) {
    if (huge + x > 1.0) return 1.0 + x;
  } else {
    k = 0;
  }
  t = x * x;
  c = x - t * (P1 + t * (P2 + t * (P3 + t * (P4 + t * P5))));
  if (k == 0) return 1.0 - ((x * c) / (c - 2.0) - x);
  y = 1.0 - ((lo - (x * c) / (2.0 - c)) - hi);
  if (k >= -1021) {
    return gm__dm_set_hi(y, gm__dm_hi(y) + ((uint32_t)k << 20));
  } else {
    y = gm__dm_set_hi(y, gm__dm_hi(y) + ((uint32_t)(k + 1000) << 20));
    return y * twom1000;
  }
}

static double gm__dm_kernel_tan(double x, double y, int iy)
{
  static const double pio4 = 7.85398163397448278999e-01, pio4lo = 3.06161699786838301793e-17,
                      T[] = { 3.33333333333334091986e-01, 1.33333333333201242699e-01, 5.39682539762260521377e-02, 2.18694882948595424599e-02,
                              8.86323982359930005737e-03, 3.59207910759131235356e-03, 1.45620945432529025516e-03, 5.88041240820264096874e-04,
                              2.46463134818469906812e-04, 7.81794442939557092300e-05, 7.14072491382608190305e-05, -1.85586374855275456654e-05,
                              2.59073051863633712884e-05 };
  double z, r, v, w, s;
  int32_t ix, hx;

  hx = (int32_t)gm__dm_hi(x);
  ix = hx & 0x7fffffff;
  if (ix < 0x3e300000) {
    if ((int)x == 0) {
      const uint32_t low = gm__dm_lo(x);
      if ((((uint32_t)ix | low) | (uint32_t)(iy + 1)) == 0) return 1.0 / fabs(x);
      return iy == 1 ? x : -1.0 / x;
    }
  }
  if (ix >= 0x3FE59428) {
    if (hx < 0) {
      x = -x;
      y = -y;
    }
    z = pio4 - x;
    w = pio4lo - y;
    x = z + w;
    y = 0.0;
  }
  z = x * x;
  w = z * z;
  r = T[1] + w * (T[3] + w * (T[5] + w * (T[7] + w * (T[9] + w * T[11]))));
  v = z * (T[2] + w * (T[4] + w * (T[6] + w * (T[8] + w * (T[10] + w * T[12])))));
  s = z * x;
  r = y + z * (s * (r + v) + y);
  r += T[0] * s;
  w = x + r;
  if (ix >= 0x3FE59428) {
    v = (double)iy;
    return (double)(1 - ((hx >> 30) & 2)) * (v - 2.0 * (x - (w * w / (w + v) - r)));
  }
  if (iy == 1) return w;
  {
    double a, t;
    z = gm__dm_set_lo(w, 0);
    v = r - (z - x);
    t = a = -1.0 / w;
    t = gm__dm_set_lo(t, 0);
    s = 1.0 + t * z;
    return t + a * (s + t * v);
  }
}

GFXMATH_API double gm_tan(double x)
{
  double y[2];
  const int32_t ix = (int32_t)(gm__dm_hi(x) & 0x7fffffffu);
  if (ix <= 0x3fe921fb) return gm__dm_kernel_tan(x, 0.0, 1);
  if (ix >= 0x7ff00000) return x - x;
  {
    const int32_t n = gm__dm_rem_pio2(x, y);
    return gm__dm_kernel_tan(y[0], y[1], 1 - ((n & 1) << 1));
  }
}

GFXMATH_API double gm_atan2(double y, double x)
{
  static const double tiny = 1.0e-300, pi_o_4 = 7.8539816339744827900E-01, pi_o_2 = 1.5707963267948965580E+00, pi = 3.1415926535897931160E+00,
                      pi_lo = 1.2246467991473531772E-16;
  double z;
  int32_t k, m, hx, hy, ix, iy;
  uint32_t lx, ly;

  hx = (int32_t)gm__dm_hi(x);
  lx = gm__dm_lo(x);
  ix = hx & 0x7fffffff;
  hy = (int32_t)gm__dm_hi(y);
  ly = gm__dm_lo(y);
  iy = hy & 0x7fffffff;
  if ((((uint32_t)ix | ((lx | (0u - lx)) >> 31)) > 0x7ff00000u) || (((uint32_t)iy | ((ly | (0u - ly)) >> 31)) > 0x7ff00000u)) return x + y;
  if ((((uint32_t)hx - 0x3ff00000u) | lx) == 0) return gm_atan(y);
  m = ((hy >> 31) & 1) | ((hx >> 30) & 2);
  if (((uint32_t)iy | ly) == 0) {
    switch (m) {
    case 0:
    case 1: return y;
    case 2: return pi + tiny;
    default: return -pi - tiny;
    }
  }
  if (((uint32_t)ix | lx) == 0) return hy < 0 ? -pi_o_2 - tiny : pi_o_2 + tiny;
  if (ix == 0x7ff00000) {
    if (iy == 0x7ff00000) {
      switch (m) {
      case 0: return pi_o_4 + tiny;
      case 1: return -pi_o_4 - tiny;
      case 2: return 3.0 * pi_o_4 + tiny;
      default: return -3.0 * pi_o_4 - tiny;
      }
    } else {
      switch (m) {
      case 0: return 0.0;
      case 1: return -0.0;
      case 2: return pi + tiny;
      default: return -pi - tiny;
      }
    }
  }
  if (iy == 0x7ff00000) return hy < 0 ? -pi_o_2 - tiny : pi_o_2 + tiny;
  k = (iy - ix) >> 20;
  if (k > 60)
    z = pi_o_2 + 0.5 * pi_lo;
  else if (hx < 0 && k < -60)
    z = 0.0;
  else
    z = gm_atan(fabs(y / x));
  switch (m) {
  case 0: return z;
  case 1: return gm__dm_set_hi(z, gm__dm_hi(z) ^ 0x80000000u);
  case 2: return pi - (z - pi_lo);
  default: return (z - pi_lo) - pi;
  }
}
