/* gfxmath.h - the numeric foundation of the port - single-header C99 library (stb style)

   What the original's base library (base/types.cpp, base/math.cpp) computes for the document's scripts, splines and procedural content, with the
   same operations in the same order, and without depending on the platform's libm:

     * transcendental functions as fdlibm 5.3 ports (sin cos tan atan atan2 exp log log2 acos pow, double precision). The original on Windows
       calls the CRT in double and rounds to float: sSin(f) = (float)sin((double)f). gm_sinf() & co. do exactly that, with fdlibm in place of the
       CRT, so a result can differ from the original's only where the CRT and fdlibm differ in a double (rare, then one float ulp at most).
       Only IEEE-exact functions are imported from libm: sqrt, fabs, floor, ldexp, fmod.
     * float helpers with the original's semantics for edge cases: sClamp (a >= max ? max : a <= min ? min : a), sMin/sMax, sMod = fmod, sAbsMod
       (never negative), sSmoothStep, the spline basis functions (Hermite, uniform Hermite, uniform B-spline).
     * the random generators: sRandom (the 31-bit LCG), sRandomMT (Mersenne twister, including its seeding as the original writes it), sRandomKISS,
       and sChecksumMurMur; plus the Perlin noise the script builtin `perlinnoise` uses (tables built from sRandom exactly like sInitPerlin).

   Everything is plain binary32/binary64 arithmetic: compile with -ffp-contract=off (the project does; the header refuses -ffast-math and
   excess-precision targets) so that a*b+c is two roundings, as in the original.

   USAGE
     In exactly one translation unit:

         #define GFXMATH_IMPLEMENTATION
         #include <cube/core/gfxmath.h>

   CONFIGURATION (before including the implementation)
     GFXMATH_STATIC   make every API function static

   LICENSE: BSD (the original code); fdlibm.inc and fdlibm_extra.inc carry the Sun fdlibm notice.
*/
#ifndef GFXMATH_H_INCLUDED
#define GFXMATH_H_INCLUDED

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef GFXMATH_API
#ifdef GFXMATH_STATIC
#define GFXMATH_API static
#else
#define GFXMATH_API extern
#endif
#endif

/* ---- double precision (fdlibm) ---- */
GFXMATH_API double gm_sin(double x);
GFXMATH_API double gm_cos(double x);
GFXMATH_API double gm_tan(double x);
GFXMATH_API double gm_atan(double x);
GFXMATH_API double gm_atan2(double y, double x);
GFXMATH_API double gm_exp(double x);
GFXMATH_API double gm_log(double x);
GFXMATH_API double gm_log2(double x);
GFXMATH_API double gm_acos(double x);
GFXMATH_API double gm_pow(double x, double y);

/* ---- the original's float functions (types.hpp, the Windows block): the double function of the float, rounded to float ---- */
GFXMATH_API float gm_sinf(float x);
GFXMATH_API float gm_cosf(float x);
GFXMATH_API float gm_tanf(float x);
GFXMATH_API float gm_atanf(float x);
GFXMATH_API float gm_atan2f(float y, float x);
GFXMATH_API float gm_expf(float x);
GFXMATH_API float gm_logf(float x);
GFXMATH_API float gm_powf(float x, float y);
GFXMATH_API float gm_sqrtf(float x);  /* sqrtf: IEEE exact */
GFXMATH_API float gm_rsqrtf(float x); /* 1.0f/(float)sqrt(x) */

#define GM_PIF  3.1415926535897932384626433832795f
#define GM_PI2F 6.28318530717958647692528676655901f

/* ---- helpers with the original's edge-case behaviour ---- */
GFXMATH_API float gm_clampf(float a, float min, float max);         /* a>=max ? max : a<=min ? min : a */
GFXMATH_API float gm_minf(float a, float b);                        /* a<b ? a : b */
GFXMATH_API float gm_maxf(float a, float b);                        /* a>b ? a : b */
GFXMATH_API float gm_signf(float a);
GFXMATH_API int32_t gm_clampi(int32_t a, int32_t min, int32_t max); /* sClamp<sInt> */
GFXMATH_API float gm_modf(float over, float under);                 /* sMod: fmod */
GFXMATH_API float gm_absmodf(float over, float under);              /* sAbsMod: negative values wrap into [0,under) */
GFXMATH_API float gm_smoothstepf(float x);                          /* clamp to 0..1, then x*x*3 - x*x*x*2 */
GFXMATH_API uint32_t gm_makemask(uint32_t max);                     /* sMakeMask: all bits up to the highest set one */
GFXMATH_API uint32_t gm_murmur(const uint32_t *data, int words);    /* sChecksumMurMur */

/* ---- spline weights: p(t) = c0*k0 + c1*k1 + c2*k2 + c3*k3 over the segment k1..k2 (math.cpp) ---- */
GFXMATH_API void gm_hermite(float x, float *c0, float *c1, float *c2, float *c3);
GFXMATH_API void gm_hermite_uniform(float x, float t0, float t1, float t2, float *c0, float *c1, float *c2, float *c3);
GFXMATH_API void gm_bspline_uniform(float x, float *c0, float *c1, float *c2, float *c3);

/* ---- random generators ---- */
typedef struct gm_random {
  uint32_t kern;
} gm_random; /* sRandom */
GFXMATH_API void gm_random_seed(gm_random *r, uint32_t seed);
GFXMATH_API uint32_t gm_random_int32(gm_random *r);
GFXMATH_API int32_t gm_random_int16(gm_random *r);            /* Step() & 0xffff */
GFXMATH_API int32_t gm_random_int(gm_random *r, int32_t max); /* 0..max-1, max >= 1 */
GFXMATH_API float gm_random_float(gm_random *r, float max);

typedef struct gm_random_mt {
  uint32_t state[624];
  int32_t index;
} gm_random_mt; /* sRandomMT */
GFXMATH_API void gm_random_mt_seed(gm_random_mt *r, uint32_t seed);
GFXMATH_API uint32_t gm_random_mt_int32(gm_random_mt *r);
GFXMATH_API int32_t gm_random_mt_int(gm_random_mt *r, int32_t max);
GFXMATH_API float gm_random_mt_float(gm_random_mt *r, float max);

typedef struct gm_random_kiss {
  uint32_t x, y, z, c;
} gm_random_kiss; /* sRandomKISS */
GFXMATH_API void gm_random_kiss_seed(gm_random_kiss *r, uint32_t seed);
GFXMATH_API uint32_t gm_random_kiss_int32(gm_random_kiss *r);
GFXMATH_API float gm_random_kiss_float(gm_random_kiss *r, float max);

/* ---- Perlin noise (math.cpp sInitPerlin / sPerlin2D): the tables are built from gm_random seeded 0 ---- */
typedef struct gm_perlin {
  float random2d[256][2];
  int32_t permute[512];
} gm_perlin;
GFXMATH_API void gm_perlin_init(gm_perlin *p);
GFXMATH_API float gm_perlin2d(const gm_perlin *p, int32_t x, int32_t y, int32_t mask, int32_t seed); /* x, y in 16.16 */

#ifdef __cplusplus
}
#endif
#endif /* GFXMATH_H_INCLUDED */

#ifdef GFXMATH_IMPLEMENTATION
#ifndef GFXMATH_IMPLEMENTATION_DONE
#define GFXMATH_IMPLEMENTATION_DONE

#include <float.h>
#include <math.h>
#include <string.h>

#if defined(FLT_EVAL_METHOD) && FLT_EVAL_METHOD != 0
#error "gfxmath.h needs FLT_EVAL_METHOD == 0 (plain binary32 arithmetic, no x87 excess precision)"
#endif
#ifdef __FAST_MATH__
#error "gfxmath.h must not be compiled with -ffast-math"
#endif
/* Contracting a*b+c into an FMA changes rounding the original depends on. */
#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#elif defined(__GNUC__)
#pragma GCC push_options
#pragma GCC optimize("fp-contract=off")
#endif

#include <cube/core/gfxmath/fdlibm.inc>
#include <cube/core/gfxmath/fdlibm_extra.inc>

GFXMATH_API float gm_sinf(float x) { return (float)gm_sin((double)x); }
GFXMATH_API float gm_cosf(float x) { return (float)gm_cos((double)x); }
GFXMATH_API float gm_tanf(float x) { return (float)gm_tan((double)x); }
GFXMATH_API float gm_atanf(float x) { return (float)gm_atan((double)x); }
GFXMATH_API float gm_atan2f(float y, float x) { return (float)gm_atan2((double)y, (double)x); }
GFXMATH_API float gm_expf(float x) { return (float)gm_exp((double)x); }
GFXMATH_API float gm_logf(float x) { return (float)gm_log((double)x); }
GFXMATH_API float gm_powf(float x, float y) { return (float)gm_pow((double)x, (double)y); }
GFXMATH_API float gm_sqrtf(float x) { return sqrtf(x); }
GFXMATH_API float gm_rsqrtf(float x) { return 1.0f / (float)sqrt((double)x); }

GFXMATH_API float gm_clampf(float a, float min, float max) { return (a >= max) ? max : (a <= min) ? min : a; }
GFXMATH_API float gm_minf(float a, float b) { return (a < b) ? a : b; }
GFXMATH_API float gm_maxf(float a, float b) { return (a > b) ? a : b; }
GFXMATH_API float gm_signf(float a) { return (a == 0) ? 0.0f : (a > 0) ? 1.0f : -1.0f; }
GFXMATH_API int32_t gm_clampi(int32_t a, int32_t min, int32_t max) { return (a >= max) ? max : (a <= min) ? min : a; }
GFXMATH_API float gm_modf(float over, float under) { return (float)fmod((double)over, (double)under); }
GFXMATH_API float gm_absmodf(float over, float under) { return (over >= 0.0f) ? gm_modf(over, under) : (under - gm_modf(-over, under)); }

GFXMATH_API float gm_smoothstepf(float x)
{
  x = gm_clampf(x, 0.0f, 1.0f);
  return (x * x) * 3 - (x * x) * x * 2;
}

GFXMATH_API uint32_t gm_makemask(uint32_t max)
{
  uint32_t mask = max;
  mask |= mask >> 1;
  mask |= mask >> 2;
  mask |= mask >> 4;
  mask |= mask >> 8;
  mask |= mask >> 16;
  return mask;
}

GFXMATH_API uint32_t gm_murmur(const uint32_t *data, int words)
{
  const uint32_t m = 0x5bd1e995u;
  uint32_t h = m, k;
  for (int i = 0; i < words; i++) {
    k = data[i];
    k *= m;
    k ^= k >> 24;
    k *= m;
    h *= m;
    h ^= k;
  }
  return h;
}

GFXMATH_API void gm_hermite(float x1, float *c0, float *c1, float *c2, float *c3)
{
  const float x2 = x1 * x1, x3 = x2 * x1;
  *c0 = -0.5f * x3 + x2 - 0.5f * x1;
  *c1 = 1.5f * x3 - 2.5f * x2 + 1.0f;
  *c2 = -1.5f * x3 + 2.0f * x2 + 0.5f * x1;
  *c3 = 0.5f * x3 - 0.5f * x2;
}

GFXMATH_API void gm_hermite_uniform(float x1, float t0, float t1, float t2, float *c0, float *c1, float *c2, float *c3)
{
  const float x2 = x1 * x1, x3 = x2 * x1;
  const float d0 = -0.5f * x3 + x2 - 0.5f * x1;
  const float d1 = 1.5f * x3 - 2.5f * x2 + 1.0f;
  const float d2 = -1.5f * x3 + 2.0f * x2 + 0.5f * x1;
  const float d3 = 0.5f * x3 - 0.5f * x2;
  const float f3 = t1 / t2;
  const float f0 = t1 / t0;
  *c0 = d0 * f0;
  *c1 = d1 + d0 - d0 * f0;
  *c2 = d2 + d3 - d3 * f3;
  *c3 = d3 * f3;
}

GFXMATH_API void gm_bspline_uniform(float x1, float *c0, float *c1, float *c2, float *c3)
{
  const float x2 = x1 * x1, x3 = x2 * x1;
  const float i6 = 1.0f / 6.0f;
  *c0 = -i6 * x3 + 0.5f * x2 - 0.5f * x1 + i6;
  *c1 = 0.5f * x3 - x2 + 4 * i6;
  *c2 = -0.5f * x3 + 0.5f * x2 + 0.5f * x1 + i6;
  *c3 = i6 * x3;
}

/* ---- sRandom ---- */

static uint32_t gm__random_step(gm_random *r)
{
  r->kern = 1103515245u * r->kern + 12345u;
  return r->kern & 0x7fffffffu;
}

GFXMATH_API uint32_t gm_random_int32(gm_random *r)
{
  const uint32_t r0 = gm__random_step(r);
  const uint32_t r1 = gm__random_step(r);
  return r0 ^ ((r1 << 16) | (r1 >> 16));
}

GFXMATH_API void gm_random_seed(gm_random *r, uint32_t seed)
{
  r->kern = seed + seed * 17u + seed * 121u + (seed * 121u / 17u);
  (void)gm_random_int32(r);
  for (int i = 0; i < 3; i++) {
    r->kern ^= seed + seed * 17u + seed * 121u + (seed * 121u / 17u);
    (void)gm_random_int32(r);
  }
}

GFXMATH_API int32_t gm_random_int16(gm_random *r) { return (int32_t)(gm__random_step(r) & 0xffffu); }

GFXMATH_API int32_t gm_random_int(gm_random *r, int32_t max_)
{
  const uint32_t max = (uint32_t)(max_ - 1), mask = gm_makemask(max);
  uint32_t v;
  do {
    v = gm_random_int32(r) & mask;
  } while (v > max);
  return (int32_t)v;
}

GFXMATH_API float gm_random_float(gm_random *r, float max) { return (float)(0x7fffffffu & gm_random_int32(r)) * max / (0x8000 * 65536.0f); }

/* ---- sRandomMT ---- */

static uint32_t gm__mtwist(uint32_t m, uint32_t s0, uint32_t s1) { return m ^ ((s0 & 0x80000000u) | (s1 & 0x7fffffffu)) ^ ((0u - (s1 & 1u)) & 0x9908b0dfu); }

static void gm__mt_reload(gm_random_mt *r)
{
  enum { Count = 624, Period = 397 };
  uint32_t *p = r->state;
  for (int i = 0; i < Count - Period; i++) p[i] = gm__mtwist(p[i + Period], p[i + 0], p[i + 1]);
  for (int i = Count - Period; i < Count - 1; i++) p[i] = gm__mtwist(p[i + Period - Count], p[i + 0], p[i + 1]);
  p[Count - 1] = gm__mtwist(p[Period - 1], p[Count - 1], r->state[0]);
}

GFXMATH_API void gm_random_mt_seed(gm_random_mt *r, uint32_t seed)
{
  for (int i = 0; i < 624; i++) {
    r->state[i] = seed;
    seed = 1812433253u * (seed ^ ((seed >> 30) + (uint32_t)i)); /* the original's precedence: seed ^ ((seed>>30) + i) */
  }
  r->index = 624;
}

GFXMATH_API uint32_t gm_random_mt_int32(gm_random_mt *r)
{
  if (r->index == 624) {
    gm__mt_reload(r);
    r->index = 0;
  }
  uint32_t v = r->state[r->index++];
  v ^= (v >> 11);
  v ^= (v << 7) & 0x9d2c5680u;
  v ^= (v << 15) & 0xefc60000u;
  v ^= (v >> 18);
  return v;
}

GFXMATH_API int32_t gm_random_mt_int(gm_random_mt *r, int32_t max_)
{
  const uint32_t max = (uint32_t)(max_ - 1), mask = gm_makemask(max);
  uint32_t v;
  do {
    v = gm_random_mt_int32(r) & mask;
  } while (v > max);
  return (int32_t)v;
}

GFXMATH_API float gm_random_mt_float(gm_random_mt *r, float max) { return (float)gm_random_mt_int32(r) * max / (65536.0f * 65536.0f); }

/* ---- sRandomKISS ---- */

GFXMATH_API uint32_t gm_random_kiss_int32(gm_random_kiss *r)
{
  const uint64_t a = 698769069ull;
  r->x = 69069u * r->x + 12345u;
  r->y ^= r->y << 13;
  r->y ^= r->y >> 17;
  r->y ^= r->y << 5;
  const uint64_t t = a * r->z + r->c;
  r->c = (uint32_t)(t >> 32);
  r->z = (uint32_t)t;
  return r->x + r->y + r->z;
}

GFXMATH_API void gm_random_kiss_seed(gm_random_kiss *r, uint32_t seed)
{
  r->x = seed + 123456789u;
  r->y = seed + 362436000u;
  if (r->y == 0) r->y = 362436000u;
  r->z = seed + 521288629u;
  r->c = 7654321u;
}

GFXMATH_API float gm_random_kiss_float(gm_random_kiss *r, float max) { return (float)gm_random_kiss_int32(r) * max / (65536.0f * 65536.0f); }

/* ---- Perlin noise ---- */

GFXMATH_API void gm_perlin_init(gm_perlin *p)
{
  gm_random rnd;
  int32_t order[256];
  gm_random_seed(&rnd, 0);
  for (int i = 0; i < 256; i++) {
    order[i] = gm_random_int16(&rnd);
    p->permute[i] = i;
  }
  for (int i = 0; i < 255; i++) /* the original's exchange sort, which keeps equal keys in their original order */
    for (int j = i + 1; j < 256; j++)
      if (order[i] > order[j]) {
        int32_t t = order[i];
        order[i] = order[j];
        order[j] = t;
        t = p->permute[i];
        p->permute[i] = p->permute[j];
        p->permute[j] = t;
      }
  for (int k = 0; k < 256; k++) p->permute[k + 256] = p->permute[k];
  for (int i = 0; i < 256;) {
    const float x = gm_random_float(&rnd, 2.0f) - 1.0f;
    const float y = gm_random_float(&rnd, 2.0f) - 1.0f;
    if (x * x + y * y < 1.0f) {
      p->random2d[i][0] = x;
      p->random2d[i][1] = y;
      i++;
    }
  }
}

GFXMATH_API float gm_perlin2d(const gm_perlin *p, int32_t x, int32_t y, int32_t mask, int32_t seed)
{
  mask &= 255;
  const int32_t vx0 = (x >> 16) & mask, vx1 = (vx0 + 1) & mask, vy0 = (y >> 16) & mask, vy1 = (vy0 + 1) & mask;
  float tx = (float)(x & 0xffff) / 65536.0f, ty = (float)(y & 0xffff) / 65536.0f;
  const int32_t v00 = p->permute[vx0 + p->permute[vy0 ^ seed]];
  const int32_t v01 = p->permute[vx1 + p->permute[vy0 ^ seed]];
  const int32_t v10 = p->permute[vx0 + p->permute[vy1 ^ seed]];
  const int32_t v11 = p->permute[vx1 + p->permute[vy1 ^ seed]];
  const float f00 = p->random2d[v00][0] * (tx - 0) + p->random2d[v00][1] * (ty - 0);
  const float f01 = p->random2d[v01][0] * (tx - 1) + p->random2d[v01][1] * (ty - 0);
  const float f10 = p->random2d[v10][0] * (tx - 0) + p->random2d[v10][1] * (ty - 1);
  const float f11 = p->random2d[v11][0] * (tx - 1) + p->random2d[v11][1] * (ty - 1);
  tx = tx * tx * tx * (10 + tx * (6 * tx - 15));
  ty = ty * ty * ty * (10 + ty * (6 * ty - 15));
  const float f0 = f00 + (f01 - f00) * tx;
  const float f1 = f10 + (f11 - f10) * tx;
  return f0 + (f1 - f0) * ty;
}

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif

#endif /* GFXMATH_IMPLEMENTATION_DONE */
#endif /* GFXMATH_IMPLEMENTATION */
