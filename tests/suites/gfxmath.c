/* gfxmath.h against the original and against exact values.
 *
 *  - tests/data/math_vectors.txt: correctly rounded references (mpmath, tools/gen_math_vectors.py) for sin cos tan exp log atan atan2 pow: the
 *    double functions are within 1 ulp, and the float functions equal the float rounding of the reference (what the original's CRT-based
 *    sSin & co. return);
 *  - tests/data/oracle_math.txt: what the ORIGINAL code prints for its random generators (sRandom, sRandomMT, sRandomKISS), sChecksumMurMur,
 *    sMakeMask, sSmoothStep, sAbsMod, the Perlin tables and values and the spline weights - bit for bit;
 *  - properties and the special values (signed zero, infinities, NaN, overflow) of the functions;
 *  - the edge cases of the helpers (sClamp & co. with NaN).
 * The test program must not import libm's transcendental functions (cmake/scripts/check_no_libm.cmake), so the references are files. */

#define GFXMATH_IMPLEMENTATION
#include <cube/core/gfxmath.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "support/suite.h"

static uint64_t bits_d(double d)
{
  uint64_t u;
  memcpy(&u, &d, 8);
  return u;
}
static double from_bits_d(uint64_t u)
{
  double d;
  memcpy(&d, &u, 8);
  return d;
}
static uint32_t bits_f(float f)
{
  uint32_t u;
  memcpy(&u, &f, 4);
  return u;
}
static float from_bits_f(uint32_t u)
{
  float f;
  memcpy(&f, &u, 4);
  return f;
}

/* distance in representable doubles; 0 for equal, huge for NaN mismatch */
static uint64_t ulps_d(double a, double b)
{
  if (a != a || b != b) return (a != a && b != b) ? 0 : ~(uint64_t)0;
  int64_t x = (int64_t)bits_d(a), y = (int64_t)bits_d(b);
  if (x < 0) x = (int64_t)0x8000000000000000ull - x;
  if (y < 0) y = (int64_t)0x8000000000000000ull - y;
  return (uint64_t)(x > y ? x - y : y - x);
}

static char *read_text(const char *dir, const char *name)
{
  char path[1024];
  snprintf(path, sizeof path, "%s/%s", dir, name);
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  const long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *d = (char *)malloc((size_t)n + 1);
  if (d && fread(d, 1, (size_t)n, f) != (size_t)n) {
    free(d);
    d = NULL;
  }
  if (d) d[n] = 0;
  fclose(f);
  return d;
}

typedef double (*fn1)(double);
typedef double (*fn2)(double, double);
typedef float (*ff1)(float);
typedef float (*ff2)(float, float);

static int check_vectors(const char *dir)
{
  int failures = 0;
  char *text = read_text(dir, "math_vectors.txt");
  if (!text) {
    printf("cannot read math_vectors.txt\n");
    return 1;
  }
  static const struct {
    const char *name;
    fn1 d1;
    fn2 d2;
    ff1 f1;
    ff2 f2;
  } fns[] = {
    { "sin", gm_sin, NULL, gm_sinf, NULL },       { "cos", gm_cos, NULL, gm_cosf, NULL }, { "tan", gm_tan, NULL, gm_tanf, NULL },
    { "exp", gm_exp, NULL, gm_expf, NULL },       { "log", gm_log, NULL, gm_logf, NULL }, { "atan", gm_atan, NULL, gm_atanf, NULL },
    { "atan2", NULL, gm_atan2, NULL, gm_atan2f }, { "pow", NULL, gm_pow, NULL, gm_powf },
  };
  int n[8] = { 0 }, exact[8] = { 0 }, floats_off[8] = { 0 };
  uint64_t worst[8] = { 0 };
  for (char *line = strtok(text, "\n"); line; line = strtok(NULL, "\n")) {
    if (line[0] == '#') continue;
    char name[16];
    unsigned long long a, b, c;
    int k = -1;
    const int fields = sscanf(line, "%15s %llx %llx %llx", name, &a, &b, &c);
    for (int i = 0; i < 8; i++)
      if (!strcmp(name, fns[i].name)) k = i;
    if (k < 0 || fields < 3) {
      printf("bad vector line: %s\n", line);
      failures++;
      continue;
    }
    double got;
    float gotf;
    double ref;
    if (fns[k].d2) {
      if (fields != 4) {
        failures++;
        continue;
      }
      const double x = from_bits_d(a), y = from_bits_d(b);
      ref = from_bits_d(c);
      got = fns[k].d2(x, y);
      gotf = fns[k].f2((float)x, (float)y);
    } else {
      const double x = from_bits_d(a);
      ref = from_bits_d(b);
      got = fns[k].d1(x);
      gotf = fns[k].f1((float)x);
    }
    n[k]++;
    const uint64_t u = ulps_d(got, ref);
    if (u > worst[k]) worst[k] = u;
    if (u == 0) exact[k]++;
    if (u > 1) {
      if (failures < 10) printf("%s: %016llx -> %.17g, exact %.17g (%llu ulp)\n", name, a, got, ref, (unsigned long long)u);
      failures++;
    }
    if (bits_f(gotf) != bits_f((float)ref)) {
      floats_off[k]++;
      if (floats_off[k] <= 3) printf("%sf: %016llx -> %.9g, expected %.9g\n", name, a, (double)gotf, (double)(float)ref);
    }
  }
  free(text);
  int total = 0;
  for (int k = 0; k < 8; k++) {
    printf("%-6s %4d vectors, worst %llu ulp, %.1f%% exact, %d float results differ\n", fns[k].name, n[k], (unsigned long long)worst[k],
           n[k] ? 100.0 * exact[k] / n[k] : 0.0, floats_off[k]);
    total += n[k];
    CHECK(n[k] > 100);
    CHECK(exact[k] * 10 >= n[k] * 8); /* fdlibm is exact in the large majority of cases */
    CHECK(floats_off[k] == 0);        /* the one-ulp double cases would have to straddle a float rounding boundary */
  }
  CHECK(total == 4527);
  return failures;
}

/* ---- the original's own output ---- */

static int starts(const char *s, const char *p) { return !strncmp(s, p, strlen(p)); }

/* parses "<label>: v v v ..." (hex) or decimal; returns the number of values read */
static int values(const char *line, int hex, uint32_t *out, int max)
{
  const char *colon = strchr(line, ':');
  if (!colon) return 0;
  int n = 0;
  const char *s = colon + 1;
  while (*s && n < max) {
    char *end;
    const unsigned long v = strtoul(s, &end, hex ? 16 : 10);
    if (end == s) break;
    out[n++] = (uint32_t)v;
    s = end;
  }
  return n;
}

static int check_oracle(const char *dir)
{
  int failures = 0;
  char *text = read_text(dir, "oracle_math.txt");
  if (!text) {
    printf("cannot read oracle_math.txt\n");
    return 1;
  }
  gm_perlin perlin;
  gm_perlin_init(&perlin);
  int rng_lines = 0, perlin_vals = 0, weights = 0, helpers = 0;
  for (char *line = strtok(text, "\n"); line; line = strtok(NULL, "\n")) {
    uint32_t want[32];
    unsigned seed = 0;
    if (line[0] == '#') continue;
    if (sscanf(line, "%*s seed=%u:", &seed) == 1) {
      const int hex = !starts(line, "randomint") && !starts(line, "mtint");
      int n;
      if (starts(line, "mt2000")) {
        gm_random_mt r;
        gm_random_mt_seed(&r, seed);
        uint32_t h = 2166136261u;
        for (int i = 0; i < 2000; i++) {
          h ^= gm_random_mt_int32(&r);
          h *= 16777619u;
        }
        unsigned long expect = strtoul(strchr(line, ':') + 1, NULL, 16);
        CHECK(h == (uint32_t)expect);
        rng_lines++;
        continue;
      }
      n = values(line, hex, want, 32);
      CHECK(n == 16);
      gm_random r;
      gm_random_mt m;
      gm_random_kiss k;
      gm_random_seed(&r, seed);
      gm_random_mt_seed(&m, seed);
      gm_random_kiss_seed(&k, seed);
      for (int i = 0; i < n; i++) {
        uint32_t got = 0;
        if (starts(line, "random16"))
          got = (uint32_t)gm_random_int16(&r);
        else if (starts(line, "randomint"))
          got = (uint32_t)gm_random_int(&r, 1 + i * 37);
        else if (starts(line, "randomfloat"))
          got = bits_f(gm_random_float(&r, 3.5f));
        else if (starts(line, "random"))
          got = gm_random_int32(&r);
        else if (starts(line, "mtint"))
          got = (uint32_t)gm_random_mt_int(&m, 1 + i * 37);
        else if (starts(line, "mtfloat"))
          got = bits_f(gm_random_mt_float(&m, 3.5f));
        else if (starts(line, "mt"))
          got = gm_random_mt_int32(&m);
        else if (starts(line, "kissfloat"))
          got = bits_f(gm_random_kiss_float(&k, 3.5f));
        else if (starts(line, "kiss"))
          got = gm_random_kiss_int32(&k);
        else
          CHECK(0);
        if (got != want[i]) {
          if (failures < 10) printf("%.12s seed=%u value %d: got %08x, the original gives %08x\n", line, seed, i, got, want[i]);
          failures++;
          break;
        }
      }
      rng_lines++;
    } else if (starts(line, "makemask:")) {
      const int n = values(line, 1, want, 32);
      static const uint32_t in[] = { 0, 1, 5, 255, 256, 0x7fffffffu, 0x80000000u, 0xffffffffu };
      CHECK(n == 8);
      for (int i = 0; i < n; i++) CHECK(gm_makemask(in[i]) == want[i]);
      helpers++;
    } else if (starts(line, "murmur:")) {
      static const uint32_t w[] = { 0x3f800000u, 0x12345678u, 0, 0xffffffffu, 0xdeadbeefu };
      const int n = values(line, 1, want, 32);
      CHECK(n == 6);
      for (int i = 0; i < n; i++) CHECK(gm_murmur(w, i) == want[i]);
      helpers++;
    } else if (starts(line, "smoothstep:") || starts(line, "absmod:")) {
      static const float sm[] = { -1.0f, 0.0f, 0.1f, 0.25f, 0.5f, 0.75f, 0.999f, 1.0f, 2.0f };
      const int n = values(line, 1, want, 32);
      CHECK(n == 9);
      for (int i = 0; i < n; i++) {
        const float got = starts(line, "smooth") ? gm_smoothstepf(sm[i]) : gm_absmodf(sm[i] * 7.3f, 1.0f);
        if (bits_f(got) != want[i]) {
          printf("%.10s[%d]: %08x vs %08x\n", line, i, bits_f(got), want[i]);
          failures++;
        }
      }
      helpers++;
    } else if (starts(line, "perlin-permute")) {
      uint32_t h = 2166136261u;
      for (int i = 0; i < 512; i++) {
        h ^= (uint32_t)perlin.permute[i];
        h *= 16777619u;
      }
      CHECK(h == (uint32_t)strtoul(line + 15, NULL, 16));
      helpers++;
    } else if (starts(line, "perlin-random2d")) {
      uint32_t h = 2166136261u;
      for (int i = 0; i < 256; i++)
        for (int k = 0; k < 2; k++) {
          h ^= bits_f(perlin.random2d[i][k]);
          h *= 16777619u;
        }
      CHECK(h == (uint32_t)strtoul(line + 16, NULL, 16));
      helpers++;
    } else if (starts(line, "perlin2d ")) {
      int x, y, mask, s;
      unsigned long v;
      if (sscanf(line, "perlin2d %d %d %d %d: %lx", &x, &y, &mask, &s, &v) == 5) {
        const float got = gm_perlin2d(&perlin, x, y, mask, s);
        if (bits_f(got) != (uint32_t)v) {
          printf("perlin2d(%d,%d,%d,%d): %08x vs %08lx\n", x, y, mask, s, bits_f(got), v);
          failures++;
        }
        perlin_vals++;
      } else {
        failures++;
      }
    } else if (starts(line, "spline-weights")) {
      unsigned xb = 0;
      const int n = values(line, 1, want, 32);
      CHECK(n == 12 && sscanf(line, "spline-weights x=%x:", &xb) == 1);
      const float x = from_bits_f(xb);
      float c[4], d[4], e[4];
      gm_hermite(x, &c[0], &c[1], &c[2], &c[3]);
      gm_hermite_uniform(x, 0.7f, 1.3f, 0.9f, &d[0], &d[1], &d[2], &d[3]);
      gm_bspline_uniform(x, &e[0], &e[1], &e[2], &e[3]);
      for (int k = 0; k < 4; k++) {
        CHECK(bits_f(c[k]) == want[k]);
        CHECK(bits_f(d[k]) == want[4 + k]);
        CHECK(bits_f(e[k]) == want[8 + k]);
      }
      weights++;
    }
  }
  free(text);
  printf("the original's output: %d generator lines, %d Perlin values, %d spline weight sets, %d helper lines: compared bit for bit\n", rng_lines, perlin_vals,
         weights, helpers);
  CHECK(rng_lines == 60 && perlin_vals == 24 && weights == 9 && helpers == 6); /* makemask, murmur, smoothstep, absmod, Perlin permutation and gradients */
  return failures;
}

/* ---- properties and special values ---- */

static int check_properties(void)
{
  int failures = 0;
  const double inf = from_bits_d(0x7ff0000000000000ull), nan = from_bits_d(0x7ff8000000000000ull);
  /* signed zero and the exact points */
  CHECK(bits_d(gm_sin(0.0)) == 0 && bits_d(gm_sin(-0.0)) == bits_d(-0.0) && gm_cos(0.0) == 1.0 && gm_exp(0.0) == 1.0 && gm_log(1.0) == 0.0);
  /* pow of a negative base with an integer exponent above 2^49 decides odd/even from the low bits of the mantissa: the shift that finds them
     must not be a signed one (UBSan found it). 2^49 + 0xe0000000 is even, +1 is odd; +0.125 is not an integer */
  CHECK(gm_pow(-1.0, 562949953421312.0 + 3758096384.0) == 1.0 && gm_pow(-1.0, 562949953421312.0 + 3758096385.0) == -1.0);
  CHECK(gm_pow(-1.0, 562949953421312.0 + 3758096384.125) != gm_pow(-1.0, 562949953421312.0 + 3758096384.125)); /* NaN */
  CHECK(gm_pow(-1.0, 4503599627370496.0 + 0.0) == 1.0 && gm_pow(-1.0, 3.0) == -1.0 && gm_pow(-1.0, 2097152.0 + 1.0) == -1.0);
  CHECK(gm_atan(0.0) == 0.0 && bits_d(gm_atan(-0.0)) == bits_d(-0.0) && gm_pow(2.0, 10.0) == 1024.0 && gm_pow(7.0, 0.0) == 1.0 && gm_pow(1.0, 123.0) == 1.0);
  CHECK(gm_tan(0.0) == 0.0 && gm_atan2(0.0, 1.0) == 0.0 && gm_atan2(0.0, -1.0) > 3.14 && gm_atan2(-0.0, -1.0) < -3.14);
  /* infinities and NaN */
  CHECK(gm_sin(inf) != gm_sin(inf) && gm_cos(-inf) != gm_cos(-inf) && gm_tan(inf) != gm_tan(inf) && gm_sin(nan) != gm_sin(nan));
  CHECK(gm_exp(inf) == inf && gm_exp(-inf) == 0.0 && gm_exp(710.0) == inf && gm_exp(-746.0) == 0.0 && gm_exp(nan) != gm_exp(nan));
  CHECK(gm_log(0.0) == -inf && gm_log(-1.0) != gm_log(-1.0) && gm_log(inf) == inf);
  CHECK(gm_atan(inf) > 1.57 && gm_atan(-inf) < -1.57 && gm_atan2(inf, inf) > 0.78 && gm_atan2(1.0, nan) != gm_atan2(1.0, nan));
  /* quadrants of atan2 */
  CHECK(gm_atan2(1.0, 1.0) > 0 && gm_atan2(1.0, -1.0) > 1.5 && gm_atan2(-1.0, -1.0) < -1.5 && gm_atan2(-1.0, 1.0) < 0);
  /* identities over a sweep: sin^2 + cos^2 = 1, odd/even symmetry, exp/log inverse, atan(tan(x)) */
  for (int i = -2000; i <= 2000; i++) {
    const double x = i * 0.0731;
    const double s = gm_sin(x), c = gm_cos(x);
    if (fabs(s * s + c * c - 1.0) > 4e-16) {
      failures++;
      break;
    }
    if (gm_sin(-x) != -s || gm_cos(-x) != c) {
      failures++;
      break;
    }
  }
  for (int i = 1; i < 2000; i++) {
    const double x = i * 0.0137;
    if (fabs(gm_log(gm_exp(x)) - x) > 1e-14 * (1 + x)) {
      failures++;
      break;
    }
    if (fabs(gm_atan(gm_tan(x * 0.0001 + 0.1)) - (x * 0.0001 + 0.1)) > 1e-15) {
      failures++;
      break;
    }
  }
  /* the huge-argument path of the range reduction (the scripts never reach it, a generator might) */
  CHECK(fabs(gm_sin(1e22) - (-0.8522008497671888)) < 1e-15 && fabs(gm_cos(1e22) - 0.5232147853951389) < 1e-15);
  /* the float wrappers are the double function rounded to float, as the original's sSin is */
  CHECK(bits_f(gm_sinf(1.0f)) == bits_f((float)gm_sin(1.0)) && gm_sinf(0.5f) > 0.479f && gm_sinf(0.5f) < 0.4795f);
  CHECK(gm_sqrtf(2.0f) == 1.41421354f && gm_rsqrtf(4.0f) == 0.5f);
  return failures;
}

static int check_helpers(void)
{
  int failures = 0;
  const float nanf = from_bits_f(0x7fc00000u);
  /* sClamp: a >= max ? max : a <= min ? min : a. With NaN the last branch decides: NaN stays NaN */
  CHECK(gm_clampf(5.0f, 0.0f, 1.0f) == 1.0f && gm_clampf(-5.0f, 0.0f, 1.0f) == 0.0f && gm_clampf(0.5f, 0.0f, 1.0f) == 0.5f);
  CHECK(gm_clampf(1.0f, 0.0f, 1.0f) == 1.0f && gm_clampf(0.0f, 0.0f, 1.0f) == 0.0f && gm_clampf(5.0f, 1.0f, 0.0f) == 0.0f); /* max wins when min > max */
  {
    const float c = gm_clampf(nanf, 0.0f, 1.0f);
    CHECK(c != c);
  }
  /* sMin/sMax return the second argument when the comparison is false (NaN, equal) */
  CHECK(gm_minf(1.0f, 2.0f) == 1.0f && gm_maxf(1.0f, 2.0f) == 2.0f);
  {
    const float m = gm_minf(nanf, 1.0f);
    CHECK(m == 1.0f);
    const float n = gm_minf(1.0f, nanf);
    CHECK(n != n);
  }
  CHECK(bits_f(gm_minf(0.0f, -0.0f)) == bits_f(-0.0f) && bits_f(gm_maxf(-0.0f, 0.0f)) == bits_f(0.0f));
  CHECK(gm_signf(-3.0f) == -1.0f && gm_signf(0.0f) == 0.0f && gm_signf(2.0f) == 1.0f);
  /* sAbsMod never returns a negative number */
  CHECK(gm_absmodf(-0.25f, 1.0f) == 0.75f && gm_absmodf(1.25f, 1.0f) == 0.25f && gm_absmodf(-1.0f, 1.0f) == 1.0f && gm_modf(-1.25f, 1.0f) == -0.25f);
  /* smoothstep: clamped, symmetric, monotonic */
  CHECK(gm_smoothstepf(-1.0f) == 0.0f && gm_smoothstepf(2.0f) == 1.0f && gm_smoothstepf(0.5f) == 0.5f);
  float prev = 0.0f;
  for (int i = 0; i <= 1000; i++) {
    const float v = gm_smoothstepf((float)i / 1000.0f);
    if (v < prev) {
      failures++;
      break;
    }
    prev = v;
  }
  /* random: ranges and reproducibility */
  gm_random a, b;
  int same = 1, in_range = 1;
  gm_random_seed(&a, 5); /* two generators with one seed run in step, whatever is drawn from them */
  gm_random_seed(&b, 5);
  for (int i = 0; i < 5000; i++) {
    same &= gm_random_int32(&a) == gm_random_int32(&b);
    const int32_t n = gm_random_int(&a, 1 + i % 100);
    in_range &= n >= 0 && n < 1 + i % 100;
    (void)gm_random_int(&b, 1 + i % 100);
    const float f = gm_random_float(&a, 2.0f);
    in_range &= f >= 0.0f && f < 2.0f;
    (void)gm_random_float(&b, 2.0f);
  }
  CHECK(same && in_range);
  CHECK(gm_random_int(&a, 1) == 0); /* a single possible value */
  return failures;
}

int suite_gfxmath(int argc, char **argv)
{
  if (argc < 2) {
    printf("usage: gfxmath <data dir>\n");
    return 2;
  }
  int failures = check_vectors(argv[1]) + check_oracle(argv[1]) + check_properties() + check_helpers();
  return failures ? 1 : 0;
}
