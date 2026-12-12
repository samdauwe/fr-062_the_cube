/* fx.h without OpenGL: the numbers the post effects send to their shaders, the passes they make, and the shaders' text.
 *
 * What is the truth and where it comes from:
 *  - the effects on the production's 394 frames against the ORIGINAL post effects: every quad (target, material, permutation, textures, constants) of every
 *    effect is compared in suite "draw" with tests/data/oracle_ipp.txt (tools/oracle -ipp). This suite checks what that fixture cannot reach: the parts
 *    the production does not use (the other permutations, the other branches of Blur, debug outputs, quality levels), properties of the numbers that follow
 *    from the maths (a kernel's weights add up to the amplitude, a block's centroid), the pool of render targets and the screen's ping-pong, hostile input;
 *  - the GLSL is run on the real driver against the original's HLSL evaluated in software by `cube --smoke --fx-selftest` (suite player_cli_gl); here only
 *    its text is checked (and tools/check_glsl.sh gives every permutation to the Khronos compiler: CUBE_DUMP_GLSL=<dir>).
 * Run under ASan/UBSan. */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static long alloc_count, alloc_fail_at = -1, alloc_live;
static void *t_malloc(size_t n)
{
  if (alloc_fail_at >= 0 && alloc_count++ == alloc_fail_at) return NULL;
  alloc_live++;
  return malloc(n);
}
static void t_free(void *p)
{
  if (p) alloc_live--;
  free(p);
}
#define FX_MALLOC(n) t_malloc(n)
#define FX_FREE(p)   t_free(p)

#define GFXMATH_IMPLEMENTATION
#include <cube/core/gfxmath.h>
#define SCRIPT_IMPLEMENTATION
#include <cube/core/script.h>
#define GEOM_IMPLEMENTATION
#include <cube/core/geom.h>
#define GLR_IMPLEMENTATION
#include <cube/render/glr.h>
#define FX_IMPLEMENTATION
#include <cube/render/fx.h>

#include "support/suite.h"

/* ---- a recorder ---- */

typedef struct rec {
  fx_draw d[64];
  int n;
} rec;
static void on_draw(void *u, const fx_draw *dr)
{
  rec *r = (rec *)u;
  if (r->n < 64) r->d[r->n] = *dr;
  r->n++;
}

static fx *new_fx(int w, int h, rec *r, int *failures)
{
  fx *x = NULL;
  (void)failures; /* CHECK counts into it */
  char err[64];
  CHECK(fx_new(&x, NULL, err, sizeof err) == FX_OK && x != NULL);
  if (!x) return NULL;
  fx_set_recorder(x, on_draw, r);
  CHECK(fx_set_screen(x, w, h, NULL, NULL) == FX_OK);
  return x;
}

static fx_bloom_para production_bloom(void)
{
  fx_bloom_para p;
  memset(&p, 0, sizeof p);
  p.calc_mask_from_screen = 1;
  p.highlight_col = 11316396u;
  p.mask_col = 16711680u;
  p.mask_amp = 1;
  p.alpha_amp = p.zbuf_amp = 1;
  p.blend_factor[0] = p.blend_factor[1] = p.blend_factor[2] = p.blend_factor[3] = 0.5f;
  p.gray_mask_col = 0xffffffffu;
  p.gray_mask_amp = 1;
  p.blur_radius = 48;
  p.blur_amp = 48;
  p.comp_bloom_col = 0xffff8030u;
  p.comp_bloom_amp = 1.5f;
  p.comp_screen_col = 0xffffffffu;
  p.comp_screen_amp = 1;
  p.comp_formula = 1;
  p.pre_blur_size = 2;
  return p;
}

/* ---- the numbers ---- */

static int check_numbers(void)
{
  int failures = 0;

  /* sVector4::InitColor: ARGB, each byte / 255 */
  float c[4];
  fx_color(0x80ff4010u, c);
  CHECK(c[0] == 255.0f / 255.0f && c[1] == 64.0f / 255.0f && c[2] == 16.0f / 255.0f && c[3] == 128.0f / 255.0f);
  fx_color(0u, c);
  CHECK(c[0] == 0 && c[1] == 0 && c[2] == 0 && c[3] == 0);
  fx_color(0xff000001u, c); /* the order of the bytes: alpha is the high one, blue the low one */
  CHECK(c[0] == 0 && c[1] == 0 && c[2] == 1.0f / 255.0f && c[3] == 1.0f);

  /* sHalfFloat::Set truncates and does not care for special cases */
  CHECK(fx_float_to_half(0.0f) ==
        0x4000); /* "do not care about special cases": the exponent of zero underflows and zero comes out as 2.0 (RNSSAO::Init stores it as the unused w) */
  CHECK(fx_float_to_half(1.0f) == 0x3c00);
  CHECK(fx_float_to_half(-1.0f) == 0xbc00);
  CHECK(fx_float_to_half(0.5f) == 0x3800);
  CHECK(fx_float_to_half(2.0f) == 0x4000);
  CHECK(fx_float_to_half(1.0009765625f) == 0x3c01);  /* 1 + 2^-10: the least step */
  CHECK(fx_float_to_half(1.00146484375f) == 0x3c01); /* 1 + 1.5 * 2^-10 truncates down (round to nearest would go up) */
  CHECK(fx_float_to_half(65504.0f) == 0x7bff);

  /* the 16-tap kernel: for a radius with every block non-empty the weights add up to the amplitude, and a block's offset is its centroid */
  static const float radii[4] = { 3.0f, 4.0f, 5.5f, 6.0f };
  for (int r = 0; r < 4; r++) {
    float k[48];
    fx_kernel16(radii[r], -2.5f, 320, 180, 2.0f, k);
    float sum = 0;
    for (int i = 0; i < 16; i++) sum += k[i];
    CHECK(fabsf(sum - 2.0f) < 1e-5f);
    /* independent: the 7x7 tent, the 2x2 blocks, the centroid of a block is where the bilinear fetch has to be */
    float tent[8][8];
    memset(tent, 0, sizeof tent);
    float tsum = 0;
    for (int y = 0; y < 7; y++)
      for (int x = 0; x < 7; x++) {
        const float d = sqrtf((float)((3 - x) * (3 - x) + (3 - y) * (3 - y)));
        tent[y][x] = radii[r] > d ? radii[r] - d : 0;
        tsum += tent[y][x];
      }
    for (int by = 0; by < 4; by++)
      for (int bx = 0; bx < 4; bx++) {
        const float w = (tent[by * 2][bx * 2] + tent[by * 2][bx * 2 + 1] + tent[by * 2 + 1][bx * 2] + tent[by * 2 + 1][bx * 2 + 1]) / tsum * 2.0f;
        CHECK(fabsf(k[by * 4 + bx] - w) < 1e-5f);
        if (w > 0) {
          const float cx = (tent[by * 2][bx * 2 + 1] + tent[by * 2 + 1][bx * 2 + 1]) / (w * tsum / 2.0f);
          const float cy = (tent[by * 2 + 1][bx * 2] + tent[by * 2 + 1][bx * 2 + 1]) / (w * tsum / 2.0f);
          const float *off = bx < 2 ? k + 16 + by * 4 : k + 32 + by * 4;
          const int lane = (bx & 1) * 2;
          CHECK(fabsf(off[lane] - ((float)(bx * 2) - 2.5f + cx) / 320.0f) < 1e-6f);
          CHECK(fabsf(off[lane + 1] - ((float)(by * 2) - 2.5f + cy) / 180.0f) < 1e-6f);
        }
      }
  }
  /* the SSAO's finish: the same kernel with radius 4 and its own bias */
  {
    float a[48], b[48];
    fx_kernel16(4.0f, -2.5f, 100, 100, 1.0f, a);
    fx_kernel16(4.0f, -2.0f, 100, 100, 1.0f, b);
    for (int i = 0; i < 16; i++) CHECK(a[i] == b[i]); /* the weights do not depend on the bias */
    CHECK(fabsf((b[16] - a[16]) - 0.5f / 100.0f) < 1e-6f && fabsf((b[17] - a[17]) - 0.5f / 100.0f) < 1e-6f);
  }
  /* a radius that leaves a block empty: its weight is 0 and its offset is NaN (0 / 0) in the original too; the shader multiplies the fetch by 0 */
  {
    float k[48];
    fx_kernel16(2.0f, -2.5f, 64, 64, 1.0f, k);
    int zero = 0, nan = 0;
    for (int i = 0; i < 16; i++) zero += k[i] == 0.0f;
    for (int i = 16; i < 48; i++) nan += k[i] != k[i];
    CHECK(zero > 0 && nan > 0);
  }

  /* BlurLine: nine taps whose weights are 1 2 3 4 5 4 3 2 1 over 25 times the amplitude, spread over radius pixels */
  {
    float k[16];
    fx_line_consts(640, 360, 20.0f, 0.0f, 25.0f, k);
    const float want[9] = { 1, 2, 3, 4, 5, 4, 3, 2, 1 };
    float sum = 0;
    for (int i = 0; i < 9; i++) {
      const float w = i < 4 ? k[i] : i < 8 ? k[i] : k[8];
      CHECK(fabsf(w - want[i]) < 1e-5f);
      sum += w;
    }
    CHECK(fabsf(sum - 25.0f) < 1e-4f);
    CHECK(k[9] == 0.0f && fabsf(k[10] - 20.0f / (640.0f * 4.0f)) < 1e-9f && k[11] == 0.0f);
    CHECK(k[12] == 0 && k[13] == 0 && k[14] == 0 && k[15] == 0);
    fx_line_consts(640, 360, 0.0f, 12.0f, 1.0f, k);
    CHECK(k[10] == 0.0f && fabsf(k[11] - 12.0f / (360.0f * 4.0f)) < 1e-9f);
  }

  /* RNSSAO::Init: sRandomMT seeded 1234, the same in every node */
  {
    uint16_t tex[64], tex2[64];
    float s[24][4], s2[24][4];
    fx_ssao_randoms(tex, s);
    fx_ssao_randoms(tex2, s2);
    CHECK(memcmp(tex, tex2, sizeof tex) == 0 && memcmp(s, s2, sizeof s) == 0);
    for (int i = 0; i < 16; i++) { CHECK(tex[i * 4 + 3] == fx_float_to_half(0.0f)); /* w is Set(0), whatever that makes (the shader reads xyz only) */ }
    for (int i = 0; i < 24; i++) {
      const float len = sqrtf(s[i][0] * s[i][0] + s[i][1] * s[i][1] + s[i][2] * s[i][2]);
      CHECK(len >= 0.5f - 1e-5f && len <= 1.0f + 1e-5f && s[i][3] == 0.0f); /* a unit vector scaled by 0.5..1 */
    }
  }
  return failures;
}

/* ---- the passes ---- */

static void view_of(fx_view *v)
{
  memset(v, 0, sizeof *v);
  v->clip_far = 1000;
  v->zoom_x = 1.5f;
  v->zoom_y = 2.0f;
  v->proj_kz = 1.001f;
  v->proj_lz = -1.0f;
  g_m34_init(&v->view);
}

static int count_mtrl(const rec *r, int mtrl)
{
  int n = 0;
  for (int i = 0; i < r->n && i < 64; i++) n += r->d[i].mtrl == mtrl;
  return n;
}

static int check_bloom_passes(void)
{
  int failures = 0;
  const int W = 1280, H = 720;

  /* the blur chain of Blur() by the radius it is asked for: BlurFirst; below 4 that is all, below 12 one BlurNext (two line passes), below 60 two, then three.
     The radius is BlurRadius * (720 / 1080) * 2 / divider, so BlurRadius = radius * 1.5 at the half size the production uses. */
  static const struct {
    float radius;
    int quads;
  } chain[] = { { 1.0f, 3 }, { 3.9f, 3 }, { 4.1f, 5 }, { 11.9f, 5 }, { 12.1f, 7 }, { 59.0f, 7 }, { 61.0f, 9 }, { 400.0f, 9 } };
  for (size_t i = 0; i < sizeof chain / sizeof chain[0]; i++) {
    rec r;
    memset(&r, 0, sizeof r);
    fx *x = new_fx(W, H, &r, &failures);
    fx_bloom_para p = production_bloom();
    p.blur_radius = chain[i].radius * 1.5f;
    CHECK(fx_bloom(x, &p) == 1);
    CHECK(r.n == chain[i].quads);
    CHECK(count_mtrl(&r, FX_M_BLOOMMASK) == 1 && count_mtrl(&r, FX_M_BLOOMCOMP) == 1 && count_mtrl(&r, FX_M_RECT16) == 1);
    CHECK(count_mtrl(&r, FX_M_LINE9) == chain[i].quads - 3);
    CHECK(r.d[0].mtrl == FX_M_BLOOMMASK && r.d[0].target.w == W / 2 && r.d[0].target.h == H / 2 && r.d[0].target.fmt == FX_ARGB8888);
    CHECK(r.d[0].n_tex == 1 && r.d[0].tex[0].w == W && r.d[0].tex[0].h == H);
    CHECK(r.d[r.n - 1].mtrl == FX_M_BLOOMCOMP && r.d[r.n - 1].target.w == W && r.d[r.n - 1].target.h == H && r.d[r.n - 1].n_tex == 2);
    /* no quad reads the target it writes (a feedback loop on a GPU) */
    for (int k = 0; k < r.n; k++)
      for (int t = 0; t < r.d[k].n_tex; t++) CHECK(r.d[k].tex[t].id != r.d[k].target.id);
    fx_free(x);
  }

  /* the mask's size by "screen size": half, full, quarter; every pass of the chain follows it */
  static const struct {
    int mode, div;
  } sizes[] = { { 0, 2 }, { 4, 1 }, { 8, 4 }, { 12, 2 } };
  for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
    rec r;
    memset(&r, 0, sizeof r);
    fx *x = new_fx(W, H, &r, &failures);
    fx_bloom_para p = production_bloom();
    p.calc_mask_from_screen = sizes[i].mode | 1;
    CHECK(fx_bloom(x, &p) == 1);
    CHECK(r.d[0].target.w == W / sizes[i].div && r.d[0].target.h == H / sizes[i].div);
    CHECK(r.d[1].tex[0].w == W / sizes[i].div);
    fx_free(x);
  }

  /* the permutation of the mask material and of the composite */
  {
    rec r;
    memset(&r, 0, sizeof r);
    fx *x = new_fx(W, H, &r, &failures);
    fx_bloom_para p = production_bloom();
    p.multiply_screen_col = 1;
    p.use_alpha = 1;
    p.pre_blur_mode = 1;
    p.comp_formula = 2;
    CHECK(fx_bloom(x, &p) == 1);                 /* nothing asks for the depth: it runs */
    CHECK(r.d[0].variant == (1 | 2 | 8 | 0x10)); /* gray, multiply, alpha, 5 taps */
    CHECK(r.d[r.n - 1].variant == 2);
    fx_free(x);
    memset(&r, 0, sizeof r);
    x = new_fx(W, H, &r, &failures);
    p = production_bloom();
    p.pre_blur_mode = 2;
    p.comp_formula = 0;
    p.calc_mask_from_screen = 0; /* no gray mask */
    CHECK(fx_bloom(x, &p) == 1);
    CHECK(r.d[0].variant == 0x20 && r.d[r.n - 1].variant == 0);
    fx_free(x);
    memset(&r, 0, sizeof r);
    x = new_fx(W, H, &r, &failures);
    p = production_bloom();
    p.use_zbuf = 1;
    CHECK(fx_bloom(x, &p) == 0 && r.n == 0); /* the depth was asked for and there is none: the original would read a null target; nothing is drawn */
    CHECK(fx_ztarget_begin(x) == 1);
    fx_ztarget_end(x, 0);
    CHECK(fx_bloom(x, &p) == 1 && r.d[0].variant == (1 | 4) && r.d[0].n_tex == 2 && r.d[0].tex[1].w == W && r.d[0].tex[1].fmt == FX_ARGB16F);
    fx_control_end(x);
    fx_free(x);
  }

  /* the debug outputs: DebugShow 1 copies the mask to the screen, 2 blurs it there */
  {
    rec r;
    memset(&r, 0, sizeof r);
    fx *x = new_fx(W, H, &r, &failures);
    fx_bloom_para p = production_bloom();
    p.debug_show = 1;
    CHECK(fx_bloom(x, &p) == 1 && r.n == 2 && r.d[1].mtrl == FX_M_COPY && r.d[1].target.w == W);
    fx_free(x);
    memset(&r, 0, sizeof r);
    x = new_fx(W, H, &r, &failures);
    p.debug_show = 2;
    CHECK(fx_bloom(x, &p) == 1 && count_mtrl(&r, FX_M_BLOOMCOMP) == 0 && r.d[r.n - 1].target.w == W); /* the blur ends in the screen target */
    fx_free(x);
  }
  return failures;
}

/* IppHelper2::Blur on its own: the branches at their exact limits, the radius of every stage, the amplitude (BlurFirst takes all of it, a BlurNext's two
   lines the square root each) */
static int check_blur_chain(void)
{
  int failures = 0;
  static const struct {
    float radius;
    int quads;
  } limits[] = { { 0.5f, 1 }, { 3.999f, 1 }, { 4.0f, 3 }, { 11.999f, 3 }, { 12.0f, 5 }, { 59.999f, 5 }, { 60.0f, 7 }, { 1000.0f, 7 } };
  for (size_t i = 0; i < sizeof limits / sizeof limits[0]; i++) {
    rec r;
    memset(&r, 0, sizeof r);
    fx *x = new_fx(256, 128, &r, &failures);
    fx__tex *src = fx__acquire(x, 256, 128, FX_ARGB8888), *dst = fx__acquire(x, 256, 128, FX_ARGB8888);
    fx__blur(x, dst, src, limits[i].radius, 3.0f);
    CHECK(r.n == limits[i].quads);
    CHECK(r.d[0].mtrl == FX_M_RECT16 && r.d[0].variant == 0 && r.d[0].n_ps == 48);
    CHECK(r.d[r.n - 1].target.id == (int)(dst - x->pool)); /* the last pass writes the destination */
    /* BlurFirst's weights add up to the amplitude (the radius it is given is min(radius, 4)) */
    float sum = 0;
    for (int k = 0; k < 16; k++) sum += r.d[0].ps[k];
    CHECK(fabsf(sum - 3.0f) < 1e-4f);
    for (int k = 1; k < r.n; k += 2) { /* the lines come in pairs: along x, then along y; with amplitude 1 their weights add up to 1 */
      CHECK(r.d[k].mtrl == FX_M_LINE9 && r.d[k + 1].mtrl == FX_M_LINE9);
      float w = 0;
      for (int t = 0; t < 9; t++) w += r.d[k].ps[t];
      CHECK(fabsf(w - 1.0f) < 1e-5f);
      CHECK(r.d[k].ps[11] == 0.0f && r.d[k + 1].ps[10] == 0.0f);
    }
    /* the radius of every stage: 4, then radius - 4 | 8 and radius - 12 | 8, 48 and radius - 60 */
    float want[3] = { 0, 0, 0 };
    int n = 0;
    const float R = limits[i].radius;
    if (R >= 12.0f && R < 60.0f) {
      want[0] = 8;
      want[1] = R - 12;
      n = 2;
    } else if (R >= 60.0f) {
      want[0] = 8;
      want[1] = 48;
      want[2] = R - 60;
      n = 3;
    } else if (R >= 4.0f) {
      want[0] = R - 4;
      n = 1;
    }
    CHECK(r.n == 1 + 2 * n);
    for (int k = 0; k < n; k++) {
      CHECK(fabsf(r.d[1 + 2 * k].ps[10] - want[k] / (256.0f * 4.0f)) < 1e-7f);
      CHECK(fabsf(r.d[2 + 2 * k].ps[11] - want[k] / (128.0f * 4.0f)) < 1e-7f);
    }
    /* the first stage of a long blur is the radius 4 kernel, of a short one the radius itself */
    float k4[48], kr[48];
    fx_kernel16(R < 4.0f ? R : 4.0f, -2.5f, 256, 128, 3.0f, k4);
    (void)kr;
    CHECK(memcmp(k4, r.d[0].ps, sizeof k4) == 0);
    fx_free(x);
  }
  /* BlurNext: two lines, each with the square root of the amplitude, so that together they amplify by the amplitude (the chain itself always passes 1) */
  {
    rec r;
    memset(&r, 0, sizeof r);
    fx *x = new_fx(256, 128, &r, &failures);
    fx__tex *src = fx__acquire(x, 256, 128, FX_ARGB8888), *dst = fx__acquire(x, 256, 128, FX_ARGB8888);
    fx__blur_next(x, dst, src, 8.0f, 4.0f);
    CHECK(r.n == 2 && r.d[0].mtrl == FX_M_LINE9 && r.d[1].mtrl == FX_M_LINE9);
    for (int k = 0; k < 2 && k < r.n; k++) {
      float w = 0;
      for (int t = 0; t < 9; t++) w += r.d[k].ps[t];
      CHECK(fabsf(w - 2.0f) < 1e-5f);
    }
    fx_free(x);
  }
  return failures;
}

static int check_zero_screens(void)
{
  /* the Z target by ExpensiveIPPQuality, and its low-res copy */
  int failures = 0;
  for (int q = 0; q < 3; q++) {
    rec r;
    memset(&r, 0, sizeof r);
    fx *x = new_fx(1280, 720, &r, &failures);
    fx_set_quality(x, q);
    CHECK(fx_ztarget_begin(x) == 1);
    fx_texinfo z = { 0, 0, 0, 0 }, low = { 0, 0, 0, 0 };
    CHECK(fx_ztargets(x, &z, &low) == 1);
    const int div = q == 0 ? 4 : q == 1 ? 2 : 1;
    CHECK(z.w == 1280 / div && z.h == 720 / div && z.fmt == FX_ARGB16F);
    fx_ztarget_end(x, 1);
    CHECK(fx_ztargets(x, &z, &low) == 1);
    if (q == 0) {
      CHECK(r.n == 0 && low.w == z.w && low.h == z.h); /* "just use the rendertarget directly" */
    } else {
      CHECK(r.n == 1 && r.d[0].mtrl == FX_M_COPY && r.d[0].target.w == 320 && r.d[0].target.h == 180 && r.d[0].target.fmt == FX_ARGB16F);
      CHECK(r.d[0].tex[0].w == 1280 / div && low.w == 320);
    }
    fx_control_end(x);
    CHECK(fx_ztargets(x, &z, &low) == 0 && z.w == 0 && low.w == 0);
    fx_free(x);
  }
  fx_set_quality(NULL, 1); /* nothing */
  {
    rec r;
    fx *x = new_fx(1280, 720, &r, &failures);
    fx_set_quality(x, 9); /* clamped to high */
    fx_texinfo z = { 0, 0, 0, 0 }, low = { 0, 0, 0, 0 };
    CHECK(fx_ztarget_begin(x) == 1 && fx_ztargets(x, &z, &low) && z.w == 1280);
    fx_set_quality(x, -3);
    CHECK(fx_ztarget_begin(x) == 1 && fx_ztargets(x, &z, &low) && z.w == 320);
    fx_free(x);
  }
  /* a Z pass with a lowres copy asked for when no Z target was made does nothing */
  {
    rec r;
    memset(&r, 0, sizeof r);
    fx *x = new_fx(640, 360, &r, &failures);
    fx_ztarget_end(x, 1);
    CHECK(r.n == 0);
    fx_free(x);
  }
  return failures;
}

static int check_ssao_dof(void)
{
  int failures = 0;
  const int W = 1280, H = 720;
  fx_view v;
  view_of(&v);

  /* without the Z target (the camera did not ask for one) the effects do nothing */
  {
    rec r;
    memset(&r, 0, sizeof r);
    fx *x = new_fx(W, H, &r, &failures);
    fx_ssao_para sp;
    memset(&sp, 0, sizeof sp);
    fx_dof2_para dp;
    memset(&dp, 0, sizeof dp);
    CHECK(fx_ssao(x, &sp, &v) == 0 && fx_dof2(x, &dp, &v) == 0 && r.n == 0);
    fx_free(x);
  }

  /* SSAO: the main pass at screen size from the low-res and the full Z target and the random texture, then the finish; SampleLevel = min(Quality, high) */
  static const struct {
    int quality, fog, want;
  } lv[] = { { 0, 0, 0 }, { 1, 0, 1 }, { 2, 0, 2 }, { 7, 0, 2 }, { -1, 0, 0 }, { 2, 1, 6 }, { 0, 2, 4 } };
  for (size_t i = 0; i < sizeof lv / sizeof lv[0]; i++) {
    rec r;
    memset(&r, 0, sizeof r);
    fx *x = new_fx(W, H, &r, &failures);
    CHECK(fx_ztarget_begin(x) == 1);
    fx_ztarget_end(x, 1);
    r.n = 0;
    fx_ssao_para p;
    memset(&p, 0, sizeof p);
    p.min_occlude = 0.1f;
    p.max_occlude = 1;
    p.sample_radius = 0.2f;
    p.normal_threshold = 0.85f;
    p.intensity = 1;
    p.quality = lv[i].quality;
    p.fog = lv[i].fog;
    p.fog_near = 16;
    p.fog_far = 4096;
    p.fog_density = 1;
    p.output = 2;
    const unsigned before = fx_screen_fbo(x);
    CHECK(fx_ssao(x, &p, &v) == 1 && r.n == 2);
    CHECK(r.d[0].mtrl == FX_M_SSAO && r.d[0].variant == lv[i].want && r.d[0].n_tex == 3 && r.d[0].target.w == W && r.d[0].target.fmt == FX_ARGB8888);
    CHECK(r.d[0].tex[0].w == 320 && r.d[0].tex[0].h == 180 && r.d[0].tex[1].w == W && r.d[0].tex[2].w == 4 && r.d[0].tex[2].fmt == FX_ARGB16F);
    CHECK(r.d[0].n_ps == 120 && r.d[1].mtrl == FX_M_SSAOFIN && r.d[1].variant == 2 && r.d[1].n_ps == 56);
    (void)before;
    fx_control_end(x);
    fx_free(x);
  }
  /* the fog centre of mode 2 is the world point in the camera's space: p * view */
  {
    rec r;
    memset(&r, 0, sizeof r);
    fx *x = new_fx(W, H, &r, &failures);
    CHECK(fx_ztarget_begin(x) == 1);
    fx_ztarget_end(x, 1);
    r.n = 0;
    fx_view v2 = v;
    v2.view.i = g_v3_make(0, 1, 0);
    v2.view.j = g_v3_make(0, 0, 1);
    v2.view.k = g_v3_make(1, 0, 0);
    v2.view.l = g_v3_make(10, 20, 30);
    fx_ssao_para p;
    memset(&p, 0, sizeof p);
    p.fog = 2;
    p.fog_center[0] = 1;
    p.fog_center[1] = 2;
    p.fog_center[2] = 3;
    p.fog_far = 100;
    p.fog_near = 0;
    p.quality = 2;
    CHECK(fx_ssao(x, &p, &v2) == 1);
    /* x*i + y*j + z*k + l = 1*(0,1,0) + 2*(0,0,1) + 3*(1,0,0) + (10,20,30) */
    CHECK(r.d[0].ps[20] == 13.0f && r.d[0].ps[21] == 21.0f && r.d[0].ps[22] == 32.0f);
    fx_free(x);
  }

  /* the depth of field: six quads, the blurred depth in the 32-bit format */
  {
    rec r;
    memset(&r, 0, sizeof r);
    fx *x = new_fx(W, H, &r, &failures);
    CHECK(fx_ztarget_begin(x) == 1);
    fx_ztarget_end(x, 1);
    r.n = 0;
    fx_dof2_para p;
    memset(&p, 0, sizeof p);
    p.focal_depth = 2.5f;
    p.focus_range = 3;
    p.unfocus_range = 3.5f;
    p.medium_blur = 5;
    p.large_blur = 11;
    CHECK(fx_dof2(x, &p, &v) == 1 && r.n == 6);
    CHECK(r.d[0].mtrl == FX_M_COC && r.d[0].target.w == W / 2 && r.d[0].n_tex == 2);
    CHECK(r.d[1].mtrl == FX_M_RECT16 && r.d[1].variant == 1 && r.d[2].mtrl == FX_M_COPY && r.d[2].target.w == W / 4);
    CHECK(r.d[3].mtrl == FX_M_RECT16 && r.d[3].variant == 1 && r.d[4].mtrl == FX_M_RECT16 && r.d[4].variant == 0 && r.d[4].target.fmt == FX_ARGB32F &&
          r.d[4].tex[0].w == 320);
    CHECK(r.d[5].mtrl == FX_M_DOF2 && r.d[5].n_tex == 5 && r.d[5].target.w == W && r.d[5].tex[4].fmt == FX_ARGB32F);
    /* a Debug value goes to the permutation as it is */
    p.debug = 3;
    r.n = 0;
    CHECK(fx_dof2(x, &p, &v) == 1 && r.d[5].variant == 3);
    fx_control_end(x);
    fx_free(x);
  }
  /* the effects of a camera without a low-res copy (quality 0) read the one Z target */
  {
    rec r;
    memset(&r, 0, sizeof r);
    fx *x = new_fx(W, H, &r, &failures);
    fx_set_quality(x, 0);
    CHECK(fx_ztarget_begin(x) == 1);
    fx_ztarget_end(x, 1);
    fx_dof2_para p;
    memset(&p, 0, sizeof p);
    p.unfocus_range = 1;
    p.medium_blur = 5;
    p.large_blur = 11;
    CHECK(fx_dof2(x, &p, &v) == 1 && r.n == 6 && r.d[0].tex[1].w == W / 4);
    fx_control_end(x);
    fx_free(x);
  }
  return failures;
}

static int check_screen_and_pool(void)
{
  int failures = 0;
  rec r;
  memset(&r, 0, sizeof r);
  fx *x = NULL;
  CHECK(fx_new(&x, NULL, NULL, 0) == FX_OK);
  if (!x) return failures + 1;
  fx_set_recorder(x, on_draw, &r);
  const unsigned tex[2] = { 101, 102 }, fbo[2] = { 11, 22 };
  CHECK(fx_set_screen(x, 1280, 720, tex, fbo) == FX_OK);
  CHECK(fx_screen_fbo(x) == 11 && fx_screen_tex(x) == 101);
  fx_bloom_para p = production_bloom();
  /* the picture changes hands with every effect: ReadScreen / WriteScreen */
  CHECK(fx_bloom(x, &p) == 1 && fx_screen_fbo(x) == 22 && fx_screen_tex(x) == 102);
  CHECK(r.d[r.n - 1].target.w == 1280); /* the composite wrote the other screen */
  CHECK(fx_bloom(x, &p) == 1 && fx_screen_fbo(x) == 11);
  CHECK(fx_bloom(x, &p) == 1 && fx_screen_fbo(x) == 22);
  /* an effect that does nothing leaves the picture where it is */
  fx_ssao_para sp;
  memset(&sp, 0, sizeof sp);
  fx_view v;
  view_of(&v);
  CHECK(fx_ssao(x, &sp, &v) == 0 && fx_screen_fbo(x) == 22);

  /* the targets are acquired and let go: running a lot of frames does not grow the pool */
  CHECK(fx_ztarget_begin(x) == 1);
  fx_ztarget_end(x, 1);
  fx_dof2_para dp;
  memset(&dp, 0, sizeof dp);
  dp.unfocus_range = 3;
  dp.medium_blur = 5;
  dp.large_blur = 11;
  sp.min_occlude = 0.1f;
  sp.max_occlude = 1;
  sp.sample_radius = 0.2f;
  sp.normal_threshold = 0.85f;
  sp.intensity = 1;
  sp.quality = 2;
  sp.fog_far = 10;
  sp.fog_density = 1;
  CHECK(fx_ssao(x, &sp, &v) == 1 && fx_dof2(x, &dp, &v) == 1 && fx_bloom(x, &p) == 1);
  fx_control_end(x);
  const int settled = x->n_pool;
  for (int i = 0; i < 20; i++) {
    CHECK(fx_ztarget_begin(x) == 1);
    fx_ztarget_end(x, 1);
    CHECK(fx_ssao(x, &sp, &v) == 1 && fx_dof2(x, &dp, &v) == 1 && fx_bloom(x, &p) == 1);
    fx_control_end(x);
  }
  CHECK(x->n_pool == settled && settled > 0 && settled < 24);
  for (int i = 0; i < x->n_pool; i++) CHECK(x->pool[i].refs == 0); /* nothing is held after a control */

  /* a window of another size: the old targets are let go, the effects work at the new size */
  CHECK(fx_set_screen(x, 800, 450, NULL, NULL) == FX_OK && x->n_pool == 0);
  r.n = 0;
  CHECK(fx_bloom(x, &p) == 1 && r.d[0].target.w == 400 && r.d[0].target.h == 225);
  CHECK(fx_set_screen(x, 0, 10, NULL, NULL) == FX_ERR_ARGUMENT && fx_set_screen(NULL, 10, 10, NULL, NULL) == FX_ERR_ARGUMENT);

  /* a free target is reused only for the same size AND format: a float target is not an 8-bit one */
  {
    fx__tex *a = fx__acquire(x, 64, 48, FX_ARGB8888);
    fx__release(x, a);
    fx__tex *b = fx__acquire(x, 64, 48, FX_ARGB16F);
    CHECK(b != a && b->fmt == FX_ARGB16F && a->fmt == FX_ARGB8888);
    fx__release(x, b);
    fx__tex *c = fx__acquire(x, 64, 48, FX_ARGB8888);
    CHECK(c == a);
    fx__release(x, c);
  }

  /* out of targets: the pool is full of other sizes; the effect is cut short without a crash and the next control starts clean */
  for (int i = 0; i < 60; i++) (void)fx__acquire(x, 100 + i, 100, FX_ARGB8888);
  CHECK(x->oom == 1 && fx_error(x)[0] != 0);
  r.n = 0;
  (void)fx_bloom(x, &p);
  CHECK(r.n == 0 || x->oom);
  fx_control_begin(x);
  CHECK(x->oom == 0);

  /* screens too small for a quarter or a half: no render target of size 0 */
  static const int tiny[][2] = { { 1, 1 }, { 3, 3 }, { 4, 4 }, { 5, 7 }, { 2, 100 } };
  for (size_t i = 0; i < sizeof tiny / sizeof tiny[0]; i++) {
    CHECK(fx_set_screen(x, tiny[i][0], tiny[i][1], NULL, NULL) == FX_OK);
    CHECK(fx_ztarget_begin(x) >= 0);
    fx_ztarget_end(x, 1);
    sp.quality = 2;
    (void)fx_bloom(x, &p);
    (void)fx_ssao(x, &sp, &v);
    (void)fx_dof2(x, &dp, &v);
    for (int k = 0; k < r.n && k < 64; k++) CHECK(r.d[k].target.w >= 0 && r.d[k].target.h >= 0);
    fx_control_end(x);
    fx_control_begin(x);
  }
  fx_free(x);
  fx_free(NULL);
  return failures;
}

/* ---- the shaders' text ---- */

static int count_str(const char *hay, const char *needle)
{
  int n = 0;
  for (const char *p = hay; (p = strstr(p, needle)) != NULL; p += strlen(needle)) n++;
  return n;
}

static void dump_source(const char *dir, const char *name, const char *ext, const char *text)
{
  char path[1024];
  snprintf(path, sizeof path, "%s/%s.%s", dir, name, ext);
  FILE *f = fopen(path, "wb");
  if (!f) return;
  fputs(text, f);
  fclose(f);
}

static int check_sources(void)
{
  int failures = 0;
  const char *dir = getenv("CUBE_DUMP_GLSL");
  static const int variants[FX_M_COUNT] = { 1, 1, 2, 1, 5, 6, 3, 48, 3 };
  static const char *const names[FX_M_COUNT] = { "copy", "line9", "rect16", "coc", "dof2", "ssao", "ssaofin", "bloommask", "bloomcomp" };
  const char *vs = fx_vertex_source();
  CHECK(strncmp(vs, "#version 300 es\n", 16) == 0 && strstr(vs, "gl_VertexID") != NULL);
  if (dir) dump_source(dir, "fx_fullscreen", "vert", vs);
  int total = 0;
  char buf[16384];
  for (int m = 0; m < FX_M_COUNT; m++) {
    for (int v = 0; v < variants[m]; v++) {
      /* the permutations as the materials number them */
      int variant = v;
      if (m == FX_M_SSAO) variant = (v % 3) | ((v / 3) << 2);
      const int n = fx_fragment_source(m, variant, buf, sizeof buf);
      CHECK(n > 100 && (size_t)n == strlen(buf));
      CHECK(strncmp(buf, "#version 300 es\n", 16) == 0 && strchr(buf + 16, '#') != NULL);
      CHECK(count_str(buf, "#version") == 1);
      /* the constant array has as many registers as the material's cbuffer */
      static const int regs[FX_M_COUNT] = { 4, 4, 12, 4, 4, 30, 14, 8, 2 };
      char want[40];
      snprintf(want, sizeof want, "uniform vec4 ps[%d];", regs[m]);
      CHECK(strstr(buf, want) != NULL);
      CHECK(count_str(buf, "#if") == count_str(buf, "#endif")); /* the conditionals are closed */
      CHECK(strstr(buf, "%d") == NULL && strstr(buf, "%s") == NULL);
      CHECK(strstr(buf, "void main()") != NULL && strstr(buf, "result") != NULL);
      /* the number of textures the material declares is the number of samplers */
      int samplers = 0;
      for (const char *p = buf; (p = strstr(p, "uniform sampler2D s")) != NULL; p += 5) samplers++;
      CHECK(samplers >= fx_mtrl_textures(m) - (m == FX_M_BLOOMMASK ? 1 : 0)); /* the mask's depth sampler only exists with ZBUF */
      char nm[48];
      snprintf(nm, sizeof nm, "fx_%s_%d", names[m], variant);
      if (dir) dump_source(dir, nm, "frag", buf);
      total++;
    }
  }
  CHECK(total == 1 + 1 + 2 + 1 + 5 + 6 + 3 + 48 + 3);
  /* it must fit: one byte less and it does not */
  const int n = fx_fragment_source(FX_M_DOF2, 0, buf, sizeof buf);
  CHECK(n > 0 && fx_fragment_source(FX_M_DOF2, 0, buf, (size_t)n + 1) == n && fx_fragment_source(FX_M_DOF2, 0, buf, (size_t)n) == -1);
  CHECK(fx_fragment_source(-1, 0, buf, sizeof buf) == -1 && fx_fragment_source(FX_M_COUNT, 0, buf, sizeof buf) == -1);
  CHECK(fx_fragment_source(FX_M_COPY, 0, buf, 0) == -1 && fx_fragment_source(FX_M_COPY, 0, buf, 10) == -1);
  CHECK(fx_mtrl_textures(-1) == 0 && fx_mtrl_textures(FX_M_COUNT) == 0);
  /* a hostile permutation number is a number in a #define, nothing else */
  CHECK(fx_fragment_source(FX_M_BLOOMMASK, -1, buf, sizeof buf) > 0 && fx_fragment_source(FX_M_DOF2, 0x7fffffff, buf, sizeof buf) > 0);
  return failures;
}

/* ---- hostile input ---- */

static float rand_float(uint32_t *s)
{
  *s = *s * 1664525u + 1013904223u;
  const uint32_t r = *s >> 8;
  switch (r % 10) {
  case 0: {
    union {
      uint32_t u;
      float f;
    } c;
    c.u = *s * 2654435761u;
    return c.f;
  } /* any bit pattern: NaN, Inf, denormals */
  case 1: return 0.0f;
  case 2: return -1.0f;
  case 3: return 1e30f;
  case 4: return -1e30f;
  default: return (float)(r % 100000) / 100.0f - 200.0f;
  }
}
static int32_t rand_int(uint32_t *s)
{
  *s = *s * 1664525u + 1013904223u;
  const uint32_t r = *s >> 8;
  return r % 3 == 0 ? (int32_t)(*s * 2654435761u) : (int32_t)(r % 40) - 8;
}

static int check_hostile(void)
{
  int failures = 0;
  uint32_t seed = 62;
  rec r;
  memset(&r, 0, sizeof r);
  fx *x = new_fx(640, 360, &r, &failures);
  fx_view v;
  view_of(&v);
  for (int it = 0; it < 600; it++) {
    fx_bloom_para b;
    fx_ssao_para s;
    fx_dof2_para d;
    memset(&b, 0, sizeof b);
    memset(&s, 0, sizeof s);
    memset(&d, 0, sizeof d);
    b.calc_mask_from_screen = rand_int(&seed);
    b.highlight_col = (uint32_t)rand_int(&seed);
    b.mask_col = (uint32_t)rand_int(&seed);
    b.mask_amp = rand_float(&seed);
    b.mask_bias = rand_float(&seed);
    b.use_alpha = rand_int(&seed);
    b.alpha_amp = rand_float(&seed);
    b.alpha_bias = rand_float(&seed);
    b.use_zbuf = rand_int(&seed) & 1;
    b.zbuf_amp = rand_float(&seed);
    b.zbuf_bias = rand_float(&seed);
    b.multiply_screen_col = rand_int(&seed);
    for (int k = 0; k < 4; k++) b.blend_factor[k] = rand_float(&seed);
    b.gray_mask_col = (uint32_t)rand_int(&seed);
    b.gray_mask_amp = rand_float(&seed);
    b.gray_mask_bias = rand_float(&seed);
    b.blur_radius = rand_float(&seed);
    b.blur_amp = rand_float(&seed);
    b.comp_bloom_col = (uint32_t)rand_int(&seed);
    b.comp_bloom_amp = rand_float(&seed);
    b.comp_screen_col = (uint32_t)rand_int(&seed);
    b.comp_screen_amp = rand_float(&seed);
    b.comp_formula = rand_int(&seed);
    b.debug_show = rand_int(&seed);
    b.pre_blur_mode = rand_int(&seed);
    b.pre_blur_size = rand_float(&seed);
    s.min_occlude = rand_float(&seed);
    s.max_occlude = rand_float(&seed);
    s.sample_radius = rand_float(&seed);
    s.normal_threshold = rand_float(&seed);
    s.output = rand_int(&seed);
    s.color = (uint32_t)rand_int(&seed);
    s.quality = rand_int(&seed);
    s.intensity = rand_float(&seed);
    s.fog = rand_int(&seed);
    s.fog_near = rand_float(&seed);
    s.fog_far = rand_float(&seed);
    s.fog_density = rand_float(&seed);
    for (int k = 0; k < 3; k++) s.fog_center[k] = rand_float(&seed);
    d.focal_depth = rand_float(&seed);
    d.focus_range = rand_float(&seed);
    d.unfocus_range = rand_float(&seed);
    d.medium_blur = rand_float(&seed);
    d.large_blur = rand_float(&seed);
    d.debug = rand_int(&seed);
    v.clip_far = rand_float(&seed);
    v.zoom_x = rand_float(&seed);
    v.zoom_y = rand_float(&seed);
    fx_control_begin(x);
    if (it & 1) {
      (void)fx_ztarget_begin(x);
      fx_ztarget_end(x, it & 2);
    }
    r.n = 0;
    (void)fx_bloom(x, &b);
    (void)fx_ssao(x, &s, &v);
    (void)fx_dof2(x, &d, &v);
    CHECK(r.n <= 64 + 64);
    for (int k = 0; k < r.n && k < 64; k++) CHECK(r.d[k].n_ps <= FX_PS_MAX && r.d[k].n_tex <= 5 && r.d[k].mtrl >= 0 && r.d[k].mtrl < FX_M_COUNT);
    fx_control_end(x);
  }
  for (int i = 0; i < x->n_pool; i++) CHECK(x->pool[i].refs == 0);
  fx_free(x);
  return failures;
}

static int check_allocation(void)
{
  int failures = 0;
  fx *x = NULL;
  char err[64];
  for (long at = 0; at < 3; at++) {
    alloc_count = 0;
    alloc_fail_at = at;
    x = NULL;
    const fx_result res = fx_new(&x, NULL, err, sizeof err);
    alloc_fail_at = -1;
    if (at == 0) {
      CHECK(res == FX_ERR_OUT_OF_MEMORY && x == NULL && strstr(err, "memory") != NULL);
    } else {
      CHECK(res == FX_OK && x != NULL);
      fx_free(x);
    }
  }
  CHECK(alloc_live == 0);
  CHECK(fx_new(NULL, NULL, NULL, 0) == FX_ERR_ARGUMENT);
  /* nodes of a class without the fields: no parameters, no effect */
  wz4_class_info cls;
  memset(&cls, 0, sizeof cls);
  frame_node n;
  memset(&n, 0, sizeof n);
  n.cls = &cls;
  uint32_t words[4] = { 0, 0, 0, 0 };
  n.para = words;
  n.n_words = 4;
  fx_bloom_para b;
  fx_ssao_para s;
  fx_dof2_para d;
  CHECK(!fx_bloom_from_node(&n, &b) && !fx_ssao_from_node(&n, &s) && !fx_dof2_from_node(&n, &d));
  /* the camera's window is not the screen: an effect is not made */
  rec r;
  memset(&r, 0, sizeof r);
  x = new_fx(1280, 720, &r, &failures);
  g_viewport vp;
  memset(&vp, 0, sizeof vp);
  vp.target[2] = 640;
  vp.target[3] = 360;
  n.kind = FRAME_BLOOM;
  CHECK(fx_effect(x, &n, &vp) == 0 && fx_effect(x, NULL, &vp) == 0 && fx_effect(x, &n, NULL) == 0 && fx_effect(NULL, &n, &vp) == 0);
  fx_free(x);
  return failures;
}

int suite_fx(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  int failures = 0;
  failures += check_numbers();
  failures += check_bloom_passes();
  failures += check_blur_chain();
  failures += check_zero_screens();
  failures += check_ssao_dof();
  failures += check_screen_and_pool();
  failures += check_sources();
  failures += check_hostile();
  failures += check_allocation();
  return failures ? 1 : 0;
}
