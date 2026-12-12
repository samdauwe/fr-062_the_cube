/* fx_selftest.h - the post effects on the real driver against a software evaluation of the original's HLSL (cube --smoke --fx-selftest)

   Included by main.c after the implementation of fx.h (the checks use its internals: the pool, fx__draw, the blur helpers). Every material runs on random input
   and the picture it makes is compared with what the HLSL of wz4_ipp_shader.asc / tron_shader.asc computes per pixel, evaluated here in C with the same
   Direct3D conventions (texture coordinates with v downwards, texel centres at (i + 0.5) / size, bilinear fetches, clamped to the edge). That is a check of the
   GLSL port, of the render states, of the formats and of the orientation of the picture, none of which the oracle (which only sees the draw calls) can see.
   The tolerances are those of an 8-bit target (and 8-bit bilinear weights in the sampler). */
#ifndef FX_SELFTEST_H_INCLUDED
#define FX_SELFTEST_H_INCLUDED

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct st_img {
  int w, h;
  float *p;
} st_img; /* RGBA floats, row 0 on top (Direct3D's orientation) */

typedef struct st_ctx {
  fx *x;
  const glr_funcs *f;
  int checks, failed, verbose;
  uint32_t seed;
} st_ctx;

static float st_rand(st_ctx *c)
{
  c->seed = c->seed * 1664525u + 1013904223u;
  return (float)(c->seed >> 8) / 16777216.0f;
}

static st_img st_new(int w, int h)
{
  st_img i;
  i.w = w;
  i.h = h;
  i.p = (float *)calloc((size_t)w * (size_t)h * 4, sizeof(float));
  return i;
}

static void st_fill_random(st_ctx *c, st_img *im, int quantize8)
{
  for (size_t k = 0; k < (size_t)im->w * (size_t)im->h * 4; k++) {
    float v = st_rand(c);
    if (quantize8) v = floorf(v * 255.0f + 0.5f) / 255.0f;
    im->p[k] = v;
  }
}

/* Direct3D bilinear fetch, clamped: u, v in the texture's [0,1] with v downwards. quant: the sampler's weights have 8 fractional bits (what the hardware does) */
static int st_quant_weights;
static void st_bilinear(const st_img *t, float u, float v, float out[4])
{
  const float sx = u * (float)t->w - 0.5f, sy = v * (float)t->h - 0.5f;
  const int x0 = (int)floorf(sx), y0 = (int)floorf(sy);
  float fx_ = sx - (float)x0, fy = sy - (float)y0;
  if (st_quant_weights) {
    fx_ = floorf(fx_ * 256.0f + 0.5f) / 256.0f;
    fy = floorf(fy * 256.0f + 0.5f) / 256.0f;
  }
  for (int ch = 0; ch < 4; ch++) {
    float s[2][2];
    for (int j = 0; j < 2; j++)
      for (int i = 0; i < 2; i++) {
        int xx = x0 + i, yy = y0 + j;
        xx = xx < 0 ? 0 : xx >= t->w ? t->w - 1 : xx;
        yy = yy < 0 ? 0 : yy >= t->h ? t->h - 1 : yy;
        s[j][i] = t->p[((size_t)yy * (size_t)t->w + (size_t)xx) * 4 + (size_t)ch];
      }
    out[ch] = (s[0][0] * (1 - fx_) + s[0][1] * fx_) * (1 - fy) + (s[1][0] * (1 - fx_) + s[1][1] * fx_) * fy;
  }
}

static void st_point(const st_img *t, float u, float v, float out[4])
{
  int xx = (int)floorf(u * (float)t->w), yy = (int)floorf(v * (float)t->h);
  xx = xx < 0 ? 0 : xx >= t->w ? t->w - 1 : xx;
  yy = yy < 0 ? 0 : yy >= t->h ? t->h - 1 : yy;
  memcpy(out, &t->p[((size_t)yy * (size_t)t->w + (size_t)xx) * 4], 4 * sizeof(float));
}

static float st_sat(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* ---- the GL side ---- */

/* the pool target gets the image (rows flipped to GL's bottom-up order) */
static void st_upload(st_ctx *c, fx__tex *t, const st_img *im, int is8)
{
  fx__gl_tex(c->x, t);
  const glr_funcs *f = c->f;
  const size_t n = (size_t)im->w * (size_t)im->h;
  if (is8) {
    uint8_t *b = (uint8_t *)malloc(n * 4);
    for (int y = 0; y < im->h; y++)
      for (int xx = 0; xx < im->w; xx++)
        for (int ch = 0; ch < 4; ch++)
          b[((size_t)(im->h - 1 - y) * (size_t)im->w + (size_t)xx) * 4 + (size_t)ch] =
            (uint8_t)floorf(im->p[((size_t)y * (size_t)im->w + (size_t)xx) * 4 + (size_t)ch] * 255.0f + 0.5f);
    f->glBindTexture(GLR_TEXTURE_2D, t->id);
    f->glPixelStorei(GLR_UNPACK_ALIGNMENT, 1);
    f->glTexImage2D(GLR_TEXTURE_2D, 0, (GLRint)GLR_RGBA8, im->w, im->h, 0, GLR_RGBA, GLR_UNSIGNED_BYTE, b);
    free(b);
  } else {
    float *b = (float *)malloc(n * 4 * sizeof(float));
    for (int y = 0; y < im->h; y++)
      memcpy(b + (size_t)(im->h - 1 - y) * (size_t)im->w * 4, im->p + (size_t)y * (size_t)im->w * 4, (size_t)im->w * 4 * sizeof(float));
    f->glBindTexture(GLR_TEXTURE_2D, t->id);
    f->glTexImage2D(GLR_TEXTURE_2D, 0, (GLRint)fx__gl_internal(c->x, t->fmt), im->w, im->h, 0, GLR_RGBA, GLR_FLOAT, b);
    free(b);
  }
}

/* what a target holds, as floats, row 0 on top */
static st_img st_read(st_ctx *c, fx__tex *t)
{
  st_img im = st_new(t->w, t->h);
  const glr_funcs *f = c->f;
  uint8_t *b = (uint8_t *)malloc((size_t)t->w * (size_t)t->h * 4);
  f->glBindFramebuffer(GLR_FRAMEBUFFER, t->fbo);
  f->glPixelStorei(GLR_UNPACK_ALIGNMENT, 1);
  f->glReadPixels(0, 0, t->w, t->h, GLR_RGBA, GLR_UNSIGNED_BYTE, b);
  for (int y = 0; y < t->h; y++)
    for (int xx = 0; xx < t->w; xx++)
      for (int ch = 0; ch < 4; ch++)
        im.p[((size_t)y * (size_t)t->w + (size_t)xx) * 4 + (size_t)ch] =
          (float)b[((size_t)(t->h - 1 - y) * (size_t)t->w + (size_t)xx) * 4 + (size_t)ch] / 255.0f;
  free(b);
  return im;
}

/* `want` is evaluated per pixel by `ref` with the pixel's D3D uv; the 8-bit result must be within `tol` levels */
typedef void (*st_ref)(void *user, float u, float v, float out[4]);
static void st_compare_ex(st_ctx *c, const char *name, fx__tex *got, st_ref ref, void *user, int tol, int mask_alpha, int allow_permille);

static void st_compare(st_ctx *c, const char *name, fx__tex *got, st_ref ref, void *user, int tol, int mask_alpha)
{ st_compare_ex(c, name, got, ref, user, tol, mask_alpha, 0); }

static void st_compare_ex(st_ctx *c, const char *name, fx__tex *got, st_ref ref, void *user, int tol, int mask_alpha, int allow_permille)
{
  st_img im = st_read(c, got);
  int worst = 0, bad = 0, hist[5] = { 0, 0, 0, 0, 0 };
  for (int y = 0; y < im.h; y++)
    for (int xx = 0; xx < im.w; xx++) {
      float want[4];
      ref(user, ((float)xx + 0.5f) / (float)im.w, ((float)y + 0.5f) / (float)im.h, want);
      for (int ch = 0; ch < (mask_alpha ? 3 : 4); ch++) {
        const int w8 = (int)floorf(st_sat(want[ch]) * 255.0f + 0.5f);
        const int g8 = (int)floorf(im.p[((size_t)y * (size_t)im.w + (size_t)xx) * 4 + (size_t)ch] * 255.0f + 0.5f);
        const int d = abs(w8 - g8);
        if (d > worst) worst = d;
        if (d > tol) {
          bad++;
          if (c->verbose > 1 && bad < 6) printf("  %s: pixel %d,%d channel %d: want %d got %d\n", name, xx, y, ch, w8, g8);
        }
        hist[d <= 2 ? 0 : d <= 4 ? 1 : d <= 8 ? 2 : d <= 32 ? 3 : 4]++;
      }
    }
  const int allowed = (im.w * im.h * 4) * allow_permille / 1000;
  c->checks++;
  if (bad > allowed) c->failed++;
  if (bad > allowed || c->verbose)
    printf("fx-selftest: %-28s worst %d levels, %d values over %d (%d allowed; errors <=2: %d, <=4: %d, <=8: %d, <=32: %d, more: %d): %s\n", name, worst, bad,
           tol, allowed, hist[0], hist[1], hist[2], hist[3], hist[4], bad > allowed ? "FAIL" : "ok");
  free(im.p);
}

/* ---- the references: the HLSL, per pixel ---- */

typedef struct st_blur16 {
  const st_img *src;
  float ps[48];
  int aw;
} st_blur16;
static void ref_rect16(void *u, float uu, float vv, float out[4])
{
  const st_blur16 *b = (const st_blur16 *)u;
  float r[4] = { 0, 0, 0, 0 }, mids = 0;
  for (int k = 0; k < 4; k++)
    for (int j = 0; j < 4; j++) {
      const float *off = j < 2 ? &b->ps[16 + k * 4] : &b->ps[32 + k * 4];
      const float ox = off[(j & 1) * 2], oy = off[(j & 1) * 2 + 1];
      float s[4];
      const float w = b->ps[k * 4 + j];
      if (w == 0.0f) continue; /* a block of zero weight has no centroid (0 / 0): the original multiplies the fetch by zero */
      st_bilinear(b->src, uu + ox, vv + oy, s);
      if (!b->aw) {
        for (int ch = 0; ch < 4; ch++) r[ch] += s[ch] * w;
      } else if (k == 1 && j == 1) {
        for (int ch = 0; ch < 4; ch++) r[ch] += w * s[ch];
        mids = w * (1 - s[3]);
      } else {
        s[3] *= w;
        for (int ch = 0; ch < 3; ch++) r[ch] += s[ch] * s[3];
        r[3] += s[3];
      }
    }
  if (b->aw) {
    const float inv = 1.0f / (r[3] + mids);
    for (int ch = 0; ch < 3; ch++) r[ch] *= inv;
  }
  memcpy(out, r, sizeof r);
}

typedef struct st_line9 {
  const st_img *src;
  float ps[16];
} st_line9;
static void ref_line9(void *u, float uu, float vv, float out[4])
{
  const st_line9 *b = (const st_line9 *)u;
  const float rx = b->ps[10], ry = b->ps[11];
  static const int idx[9] = { 0, 1, 2, 3, 4, 5, 6, 7, 8 };
  float r[4] = { 0, 0, 0, 0 };
  for (int i = 0; i < 9; i++) {
    float s[4];
    st_bilinear(b->src, uu + (float)(i - 4) * rx, vv + (float)(i - 4) * ry, s);
    const float w = b->ps[idx[i]]; /* Color0.xyzw, Color1.xyzw, Color2.x */
    for (int ch = 0; ch < 4; ch++) r[ch] += s[ch] * w;
  }
  memcpy(out, r, sizeof r);
}

typedef struct st_coc {
  const st_img *scr, *z;
  float ps[16];
} st_coc;
static float st_coc_f(const float *ps, float z) { return st_sat((fabsf(z - ps[2]) - ps[3]) * ps[4]); }
static void ref_coc(void *u, float uu, float vv, float out[4])
{
  const st_coc *b = (const st_coc *)u;
  float s[4], z[4];
  st_point(b->scr, uu, vv, s);
  st_point(b->z, uu, vv, z);
  out[0] = s[0];
  out[1] = s[1];
  out[2] = s[2];
  out[3] = st_coc_f(b->ps, z[0]);
}

typedef struct st_dof {
  const st_img *full, *med, *down, *z, *z4;
  float ps[16];
  int debug;
} st_dof;
static void ref_dof(void *u, float uu, float vv, float out[4])
{
  const st_dof *b = (const st_dof *)u;
  float zf[4], zd[4], large[4], orig[4], s[4], sum[4] = { 0, 0, 0, 0 }, med[4];
  st_bilinear(b->z, uu, vv, zf);
  st_bilinear(b->z4, uu, vv, zd);
  st_bilinear(b->down, uu, vv, large);
  const float origCoC = st_coc_f(b->ps, zf[0]);
  float CoC = large[3];
  if (zd[0] > zf[0]) CoC = origCoC;
  const float d0 = 0.5f, d1 = 0.25f, d2 = 0.25f;
  float w[4] = { st_sat(CoC * (-1 / d0) + 1), st_sat(CoC * (-1 / d1) + (1 - d2) / d1), st_sat(CoC * (-1 / d2) + 1 / d2),
                 st_sat(CoC * (1 / d2) + (d2 - 1) / d2) };
  const float wy = fminf(w[1], 1 - w[0]), wz = fminf(w[2], 1 - w[1]); /* weights.yz = min(weights.yz, 1 - weights.xy): both from the old values */
  w[1] = wy;
  w[2] = wz;
  st_bilinear(b->full, uu, vv, orig);
  const float *o2 = &b->ps[8], *o3 = &b->ps[12];
  const float offs[4][2] = { { o2[0], o2[1] }, { o2[2], o2[3] }, { o3[0], o3[1] }, { o3[2], o3[3] } };
  for (int i = 0; i < 4; i++) {
    st_bilinear(b->full, uu + offs[i][0], vv + offs[i][1], s);
    for (int ch = 0; ch < 4; ch++) sum[ch] += s[ch];
  }
  st_bilinear(b->med, uu, vv, med);
  const float k = 1.0f - st_sat(w[1] * (16.0f / 17.0f) + w[2] + w[3]);
  for (int ch = 0; ch < 3; ch++) out[ch] = w[1] * (sum[ch] * (4.0f / 17.0f)) + w[2] * med[ch] + w[3] * large[ch] + orig[ch] * k;
  out[3] = orig[3];
  if (b->debug == 1) out[0] = out[1] = out[2] = out[3] = CoC;
}

typedef struct st_mask {
  const st_img *src, *z;
  float ps[32];
  int var;
} st_mask;
static float st_sc(float v, float scale, float bias) { return st_sat(v + bias) * scale; }
static void ref_mask(void *u, float uu, float vv, float out[4])
{
  const st_mask *b = (const st_mask *)u;
  const float *ps = b->ps;
  float c[4], s[4];
  st_bilinear(b->src, uu, vv, c);
  const int tap = (b->var >> 4) & 3;
  if (tap) {
    static const int t5[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
    static const int t9[8][2] = { { 0, -1 }, { 1, -1 }, { -1, 0 }, { 0, 0 }, { 1, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 } };
    const int n = tap == 1 ? 4 : 8;
    for (int i = 0; i < n; i++) {
      const int *o = tap == 1 ? t5[i] : t9[i];
      st_bilinear(b->src, uu + ps[28] * (float)o[0], vv + ps[29] * (float)o[1], s);
      for (int ch = 0; ch < 4; ch++) c[ch] += s[ch];
    }
    for (int ch = 0; ch < 4; ch++) c[ch] *= tap == 1 ? 1.0f / 5 : 1.0f / 9;
  }
  float gray = 0;
  if (b->var & 1) gray = st_sc((c[0] - ps[0]) * ps[4] + (c[1] - ps[1]) * ps[5] + (c[2] - ps[2]) * ps[6], ps[8], ps[9]);
  if (b->var & 4) {
    float z[4];
    st_bilinear(b->z, uu, vv, z);
    gray = gray - z[0] * ps[12] + ps[13];
  }
  if (b->var & 8) gray = gray + st_sc(c[3], ps[16], ps[17]);
  float d[3];
  if (b->var & 2) {
    for (int ch = 0; ch < 3; ch++) {
      d[ch] = st_sc(gray, ps[20 + ch], ps[23]);
      d[ch] = d[ch] + (c[ch] * d[ch] - d[ch]) * ps[24 + ch];
    }
  } else {
    for (int ch = 0; ch < 3; ch++) d[ch] = gray * ps[20 + ch] + ps[23];
  }
  out[0] = d[0];
  out[1] = d[1];
  out[2] = d[2];
  out[3] = c[3];
}

typedef struct st_comp {
  const st_img *a, *b;
  float ps[8];
  int blend;
} st_comp;
static void ref_comp(void *u, float uu, float vv, float out[4])
{
  const st_comp *k = (const st_comp *)u;
  float a[4], b[4];
  st_bilinear(k->a, uu, vv, a);
  st_bilinear(k->b, uu, vv, b);
  for (int ch = 0; ch < 3; ch++) {
    const float ar = a[ch] * k->ps[ch], br = b[ch] * k->ps[4 + ch];
    out[ch] = k->blend == 1 ? ar + br - ar * br : k->blend == 0 ? ar + br : ar * b[ch]; /* Mul: the bloom colour is not used */
  }
  out[3] = a[3];
}

typedef struct st_ssaofin {
  const st_img *scr, *ssao;
  float ps[56];
  int output;
} st_ssaofin;
static void ref_ssaofin(void *u, float uu, float vv, float out[4])
{
  const st_ssaofin *k = (const st_ssaofin *)u;
  float mid[4], mp[4];
  st_bilinear(k->ssao, uu, vv, mid);
  for (int i = 0; i < 3; i++) mid[i] = mid[i] * 2 - 1;
  const float *tw = &k->ps[48];
  mp[0] = mid[0] * tw[1] * 2;
  mp[1] = mid[1] * tw[1] * 2;
  mp[2] = mid[2] * tw[1] * 2;
  mp[3] = tw[2] - tw[1] * (mid[0] + mid[1] + mid[2]);
  if (k->output == 1) {
    memcpy(out, mid, sizeof mid);
    return;
  }
  float accu[2] = { 0, 0 };
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++) {
      const float wgt = k->ps[i * 4 + j];
      if (wgt == 0.0f) continue; /* the offsets of a block without weight are NaN (0/0): the filter multiplies them by 0 */
      const float *off = j < 2 ? &k->ps[16 + i * 4] : &k->ps[32 + i * 4];
      float s[4];
      st_bilinear(k->ssao, uu + off[(j & 1) * 2], vv + off[(j & 1) * 2 + 1], s);
      const float dot = mp[0] * s[0] + mp[1] * s[1] + mp[2] * s[2] + mp[3];
      accu[0] += st_sat(dot) * wgt * s[3];
      accu[1] += st_sat(dot) * wgt;
    }
  float ssaos = accu[1] > 1.0f / 64.0f ? accu[0] / accu[1] : mid[3];
  float scr[4];
  st_point(k->scr, uu, vv, scr);
  if (k->output == 0) {
    for (int ch = 0; ch < 3; ch++) out[ch] = k->ps[52 + ch] + (scr[ch] - k->ps[52 + ch]) * ssaos;
    out[3] = scr[3];
  } else {
    out[0] = out[1] = out[2] = out[3] = ssaos;
  }
}

/* RNSSAO's main pass; z (the full target) and z4 (the low-res copy) hold (z / far, normal) */
typedef struct st_ssao {
  const st_img *z4, *z;
  float ps[120];
  int var;
  const float *rnd;
  int w, h;
} st_ssao;
static void ref_ssao(void *u, float uu, float vv, float out[4])
{
  const st_ssao *k = (const st_ssao *)u;
  static float cur_x, cur_y;
  (void)cur_x;
  (void)cur_y;
  const float *ps = k->ps;
  const int ns = (k->var & 3) == 0 ? 4 : (k->var & 3) == 1 ? 8 : 16;
  const float so_x = 0.5f + 0.5f * ps[12], so_y = 0.5f + 0.5f * ps[13];
  float zf[4];
  st_bilinear(k->z, uu, vv, zf);
  const float z = zf[0];
  if (!(z < 1.0f)) {
    out[0] = 0.5f;
    out[1] = 0.5f;
    out[2] = 0.0f;
    out[3] = 1.0f;
    return;
  }
  const float pos[3] = { ps[4] * (uu - 0.5f) * z, ps[5] * (vv - 0.5f) * z, ps[6] * z };
  float intensity = 1.0f;
  if (k->var & 4) {
    const float d[3] = { pos[0] - ps[20], pos[1] - ps[21], pos[2] - ps[22] };
    const float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    intensity = st_sat((dist - ps[16]) * ps[17]);
    intensity = 1 - (1 - intensity) * ps[19];
  }
  if (!(intensity > 0)) {
    out[0] = 0.5f;
    out[1] = 0.5f;
    out[2] = 0.0f;
    out[3] = 1.0f;
    return;
  }
  const float normal[3] = { zf[1], zf[2], zf[3] };
  const int px = (int)floorf(uu * (float)k->w), py = (int)floorf(vv * (float)k->h);
  const float *rn = &k->rnd[((py & 3) * 4 + (px & 3)) * 4];
  const float radius = fmaxf(pos[2], 8.0f) * ps[10] / 8.0f;
  float total = 0;
  for (int i = 0; i < ns; i++) {
    float sd[3] = { ps[24 + i * 4], ps[25 + i * 4], ps[26 + i * 4] };
    const float dr = rn[0] * sd[0] + rn[1] * sd[1] + rn[2] * sd[2]; /* reflect(random, sampleDir) = I - 2 dot(N, I) N */
    const float dn = sd[0] * rn[0] + sd[1] * rn[1] + sd[2] * rn[2];
    (void)dr;
    float rf[3] = { rn[0] - 2 * dn * sd[0], rn[1] - 2 * dn * sd[1], rn[2] - 2 * dn * sd[2] };
    if (rf[0] * normal[0] + rf[1] * normal[1] + rf[2] * normal[2] < 0) {
      rf[0] = -rf[0];
      rf[1] = -rf[1];
      rf[2] = -rf[2];
    }
    const float sp[3] = { pos[0] + radius * rf[0], pos[1] + radius * rf[1], pos[2] + radius * rf[2] };
    const float pu = ps[0] * (sp[0] / sp[2]) + so_x, pv = ps[1] * (sp[1] / sp[2]) + so_y;
    float sz = 1.0f;
    if (!(pu < 0 || pu > 1 || pv < 0 || pv > 1)) {
      float t[4];
      st_bilinear(k->z4, pu, pv, t);
      sz = t[0];
    }
    sz *= ps[6];
    float x = sp[2] - sz;
    x = x <= ps[8] ? 0.0f : st_sat(1.0f / (x * x) - 1.0f / (ps[9] * ps[9]));
    total += x;
  }
  const float nl = sqrtf(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
  out[0] = normal[0] / nl * 0.5f + 0.5f;
  out[1] = normal[1] / nl * 0.5f + 0.5f;
  out[2] = normal[2] / nl * 0.5f + 0.5f;
  out[3] = 1 - (total / (float)ns) * (intensity * ps[18]);
}

/* ---- the checks ---- */

static float st_half(uint16_t h)
{
  const uint32_t s = (uint32_t)(h & 0x8000u) << 16, e = (h & 0x7c00u) + 0x1C000u, m = (uint32_t)(h & 0x03FFu) << 13;
  const uint32_t u = s | (e << 13) | m;
  float f;
  memcpy(&f, &u, 4);
  return f;
}

static int fx_selftest(glr *gl, int verbose)
{
  st_ctx c;
  memset(&c, 0, sizeof c);
  c.seed = 62;
  c.verbose = verbose;
  char err[256];
  fx *x = NULL;
  if (fx_new(&x, gl, err, sizeof err) != FX_OK) {
    printf("fx-selftest: no effects (%s)\n", err);
    return 1;
  }
  c.x = x;
  c.f = &x->f;
  const glr_funcs *f = c.f;
  const int W = 128, H = 96;
  const float fW = (float)W, fH = (float)H;
  GLRuint tex[2], fbo[2];
  f->glGenTextures(2, tex);
  f->glGenFramebuffers(2, fbo);
  for (int i = 0; i < 2; i++) {
    f->glBindTexture(GLR_TEXTURE_2D, tex[i]);
    f->glTexImage2D(GLR_TEXTURE_2D, 0, (GLRint)GLR_RGBA8, W, H, 0, GLR_RGBA, GLR_UNSIGNED_BYTE, NULL);
    f->glBindFramebuffer(GLR_FRAMEBUFFER, fbo[i]);
    f->glFramebufferTexture2D(GLR_FRAMEBUFFER, GLR_COLOR_ATTACHMENT0, GLR_TEXTURE_2D, tex[i], 0);
  }
  fx_set_screen(x, W, H, tex, fbo);

  st_img a = st_new(W, H), b = st_new(W, H);
  st_fill_random(&c, &a, 1);
  st_fill_random(&c, &b, 1);

  /* IppHelper2::BlurFirst: the 16-tap filter, plain and alpha weighted, for the radii of the production and the ones around the branch of Blur() */
  static const float radii[3] = { 2.0f, 3.5f, 4.0f };
  for (int aw = 0; aw < 2; aw++)
    for (int r = 0; r < 3; r++) {
      fx__tex *src = fx__acquire(x, W, H, FX_ARGB8888), *dst = fx__acquire(x, W, H, FX_ARGB8888);
      st_upload(&c, src, &a, 1);
      st_blur16 k;
      k.src = &a;
      k.aw = aw;
      fx_kernel16(radii[r], -2.5f, W, H, 1.0f, k.ps);
      fx__blur_first(x, dst, src, radii[r], 1.0f, aw);
      char nm[48];
      snprintf(nm, sizeof nm, "rect16 radius %.1f%s", (double)radii[r], aw ? " alpha weighted" : "");
      st_compare(&c, nm, dst, ref_rect16, &k, 3, 0);
      fx__release(x, dst);
    }
  /* IppHelper2::BlurLine, horizontal and vertical */
  for (int dir = 0; dir < 2; dir++) {
    fx__tex *src = fx__acquire(x, W, H, FX_ARGB8888), *dst = fx__acquire(x, W, H, FX_ARGB8888);
    st_upload(&c, src, &a, 1);
    st_line9 k;
    k.src = &a;
    fx_line_consts(W, H, dir ? 0.0f : 20.0f, dir ? 14.0f : 0.0f, 1.3f, k.ps);
    fx__blur_line(x, dst, src, dir ? 0.0f : 20.0f, dir ? 14.0f : 0.0f, 1.3f);
    st_compare(&c, dir ? "line9 vertical" : "line9 horizontal", dst, ref_line9, &k, 3, 0);
    fx__release(x, dst);
  }
  /* Wz4IppCopy: with the Color0/Color1 of IppHelper2::Copy it copies (a half-size target reads the bilinear average) */
  {
    fx__tex *src = fx__acquire(x, W, H, FX_ARGB8888), *dst = fx__acquire(x, W / 2, H / 2, FX_ARGB8888);
    st_upload(&c, src, &a, 1);
    fx__copy(x, dst, src);
    st_blur16 k; /* a copy is a bilinear fetch: the reference taps one point with weight 1 */
    memset(&k, 0, sizeof k);
    k.src = &a;
    k.ps[0] = 1.0f;
    st_compare(&c, "copy to half size", dst, ref_rect16, &k, 3, 0);
    fx__release(x, src);
    fx__release(x, dst);
  }
  /* the circle of confusion pass and the depth of field */
  {
    st_img z = st_new(W, H), z4 = st_new(W / 4, H / 4), med = st_new(W / 2, H / 2), down = st_new(W / 4, H / 4);
    for (int y = 0; y < H; y++)
      for (int xx = 0; xx < W; xx++) {
        float *p = &z.p[((size_t)y * W + (size_t)xx) * 4];
        p[0] = 0.05f + 0.9f * ((float)xx / fW) * (1.0f - 0.5f * (float)y / fH);
        p[1] = p[2] = p[3] = 0.0f;
      }
    for (int y = 0; y < H / 4; y++)
      for (int xx = 0; xx < W / 4; xx++) {
        float *p = &z4.p[((size_t)y * (W / 4) + (size_t)xx) * 4];
        p[0] = 0.05f + 0.9f * ((float)xx / (fW / 4)) * (1.0f - 0.5f * (float)y / (fH / 4)) + (st_rand(&c) - 0.5f) * 0.05f;
        p[1] = p[2] = p[3] = 0.0f;
      }
    st_fill_random(&c, &med, 1);
    st_fill_random(&c, &down, 1);
    float ps[16];
    memset(ps, 0, sizeof ps);
    ps[0] = 1.0f;
    ps[1] = -0.5f;
    ps[2] = 0.4f;
    ps[3] = 0.1f;
    ps[4] = 3.0f;
    ps[8] = 0.5f / fW;
    ps[9] = -1.5f / fH;
    ps[10] = -1.5f / fW;
    ps[11] = -0.5f / fH;
    ps[12] = -0.5f / fW;
    ps[13] = 1.5f / fH;
    ps[14] = 1.5f / fW;
    ps[15] = 0.5f / fH;
    fx__tex *ts = fx__acquire(x, W, H, FX_ARGB8888), *tz = fx__acquire(x, W, H, FX_ARGB16F), *dst = fx__acquire(x, W, H, FX_ARGB8888);
    st_upload(&c, ts, &a, 1);
    st_upload(&c, tz, &z, 0);
    fx__tex *tc[2] = { ts, tz };
    fx__draw(x, dst, FX_M_COC, 0, tc, 2, ps, 16);
    st_coc kc;
    kc.scr = &a;
    kc.z = &z;
    memcpy(kc.ps, ps, sizeof ps);
    st_compare(&c, "circle of confusion", dst, ref_coc, &kc, 4, 0);
    fx__tex *tm = fx__acquire(x, W / 2, H / 2, FX_ARGB8888), *td = fx__acquire(x, W / 4, H / 4, FX_ARGB8888), *tz4 = fx__acquire(x, W / 4, H / 4, FX_ARGB32F);
    st_upload(&c, tm, &med, 1);
    st_upload(&c, td, &down, 1);
    st_upload(&c, tz4, &z4, 0);
    for (int dbg = 0; dbg < 2; dbg++) {
      fx__tex *tt[5] = { ts, tm, td, tz, tz4 };
      fx__draw(x, dst, FX_M_DOF2, dbg, tt, 5, ps, 16);
      st_dof kd;
      kd.full = &a;
      kd.med = &med;
      kd.down = &down;
      kd.z = &z;
      kd.z4 = &z4;
      kd.debug = dbg;
      memcpy(kd.ps, ps, sizeof ps);
      st_compare_ex(&c, dbg ? "depth of field (debug: CoC)" : "depth of field", dst, ref_dof, &kd, 6, 0, 12); /* zDown > zFull is a step */
    }
    free(z.p);
    free(z4.p);
    free(med.p);
    free(down.p);
    fx__release(x, ts);
    fx__release(x, tz);
    fx__release(x, dst);
    fx__release(x, tm);
    fx__release(x, td);
    fx__release(x, tz4);
  }
  /* the bloom's mask in the permutations of the production (gray) and the others (taps, alpha, multiply, depth), then its three composites */
  {
    st_img z = st_new(W, H);
    for (size_t i = 0; i < (size_t)W * H; i++) z.p[i * 4] = st_rand(&c);
    fx__tex *ts = fx__acquire(x, W, H, FX_ARGB8888), *tz = fx__acquire(x, W, H, FX_ARGB16F), *dst = fx__acquire(x, W, H, FX_ARGB8888);
    st_upload(&c, ts, &a, 1);
    st_upload(&c, tz, &z, 0);
    static const int vars[6] = { 1, 1 | 0x10, 1 | 0x20, 1 | 2, 1 | 4 | 8, 4 | 8 | 2 };
    for (int v = 0; v < 6; v++) {
      st_mask k;
      memset(&k, 0, sizeof k);
      k.src = &a;
      k.z = &z;
      k.var = vars[v];
      float t4[4];
      /* a black threshold in every other permutation: the weighted sum then goes above 1, where the clamp comes before the scale */
      fx_color((v & 1) ? 0x00000000u : 0x00a8a8a8u, t4);
      memcpy(k.ps + 0, t4, sizeof t4);
      k.ps[4] = 1;
      k.ps[5] = 0.5f;
      k.ps[6] = 0.25f;
      k.ps[7] = 0;
      k.ps[8] = 1.0f / 3;
      k.ps[9] = 0.05f;
      k.ps[12] = 0.7f;
      k.ps[13] = 0.2f;
      k.ps[16] = 0.8f;
      k.ps[17] = 0.3f;
      k.ps[20] = 1;
      k.ps[21] = 0.8f;
      k.ps[22] = 0.6f;
      k.ps[23] = 0.02f;
      k.ps[24] = 0.5f;
      k.ps[25] = 0.25f;
      k.ps[26] = 0.75f;
      k.ps[28] = 1.5f / fW;
      k.ps[29] = 1.5f / fH;
      fx__tex *tt[2] = { ts, (vars[v] & 4) ? tz : NULL };
      fx__draw(x, dst, FX_M_BLOOMMASK, vars[v], tt, (vars[v] & 4) ? 2 : 1, k.ps, 32);
      char nm[48];
      snprintf(nm, sizeof nm, "bloom mask permutation %02x", vars[v]);
      st_compare(&c, nm, dst, ref_mask, &k, 4, 1);
    }
    fx__tex *tb = fx__acquire(x, W / 2, H / 2, FX_ARGB8888);
    st_img bl = st_new(W / 2, H / 2);
    st_fill_random(&c, &bl, 1);
    st_upload(&c, tb, &bl, 1);
    for (int blend = 0; blend < 3; blend++) {
      st_comp k;
      k.a = &a;
      k.b = &bl;
      k.blend = blend;
      const float ps[8] = { 1, 0.9f, 0.8f, 0, 1.5f, 0.75f, 0.28f, 0 };
      memcpy(k.ps, ps, sizeof ps);
      fx__tex *tt[2] = { ts, tb };
      fx__draw(x, dst, FX_M_BLOOMCOMP, blend, tt, 2, ps, 8);
      char nm[40];
      snprintf(nm, sizeof nm, "bloom composite %s", blend == 0 ? "add" : blend == 1 ? "screen" : "mul");
      st_compare(&c, nm, dst, ref_comp, &k, 3, 1);
    }
    free(z.p);
    free(bl.p);
    fx__release(x, ts);
    fx__release(x, tz);
    fx__release(x, dst);
    fx__release(x, tb);
  }
  /* the SSAO: a tilted plane with a step in it, normals from the plane; main pass and the finish in its three outputs */
  {
    st_img z = st_new(W, H), z4 = st_new(W / 4, H / 4);
    const float far_ = 100.0f;
    for (int y = 0; y < H; y++)
      for (int xx = 0; xx < W; xx++) {
        float *p = &z.p[((size_t)y * W + (size_t)xx) * 4];
        const float depth = (6.0f + 0.05f * (float)xx + ((xx > W / 2 && y > H / 3) ? -1.5f : 0.0f)) / far_;
        p[0] = depth;
        p[1] = -0.2f;
        p[2] = 0.1f;
        p[3] = -0.97f;
      }
    for (int y = 0; y < H / 4; y++)
      for (int xx = 0; xx < W / 4; xx++)
        memcpy(&z4.p[((size_t)y * (W / 4) + (size_t)xx) * 4], &z.p[(((size_t)y * 4 + 1) * W + (size_t)xx * 4 + 1) * 4], 4 * sizeof(float));
    /* what a half float keeps of them: the reference reads the same numbers */
    for (size_t i = 0; i < (size_t)W * H * 4; i++) z.p[i] = st_half(fx_float_to_half(z.p[i]));
    for (size_t i = 0; i < (size_t)(W / 4) * (H / 4) * 4; i++) z4.p[i] = st_half(fx_float_to_half(z4.p[i]));
    fx__tex *tz = fx__acquire(x, W, H, FX_ARGB16F), *tz4 = fx__acquire(x, W / 4, H / 4, FX_ARGB16F), *dst = fx__acquire(x, W, H, FX_ARGB8888);
    st_upload(&c, tz, &z, 0);
    st_upload(&c, tz4, &z4, 0);
    float rnd[64];
    for (int i = 0; i < 64; i++) rnd[i] = st_half(x->rnd_half[i]);
    for (int var = 0; var < 3; var += 1) {
      st_ssao k;
      memset(&k, 0, sizeof k);
      k.z = &z;
      k.z4 = &z4;
      k.rnd = rnd;
      k.var = var;
      k.w = W;
      k.h = H;
      float *ps = k.ps;
      ps[0] = 0.8f / 2;
      ps[1] = -0.6f / 2;
      ps[2] = 1;
      ps[4] = 2.0f / 0.8f * far_;
      ps[5] = -2.0f / 0.6f * far_;
      ps[6] = far_;
      ps[8] = 0.004f;
      ps[9] = 0.802f;
      ps[10] = 0.5f;
      ps[12] = 1.0f / fW;
      ps[13] = 1.0f / fH;
      ps[16] = 16;
      ps[17] = -1.0f / (4096 - 16);
      ps[18] = 1.0f;
      ps[19] = 1.0f;
      memcpy(ps + 24, x->samples, sizeof x->samples);
      k.var = var;
      fx__tex *tt[3] = { tz4, tz, &x->rnd };
      fx__draw(x, dst, FX_M_SSAO, var, tt, 3, ps, 120);
      char nm[48];
      snprintf(nm, sizeof nm, "ssao main, %d samples", var == 0 ? 4 : var == 1 ? 8 : 16);
      st_compare_ex(&c, nm, dst, ref_ssao, &k, 6, 0, 8); /* the occlusion function has a step: a hair's breadth of difference moves a few pixels */
    }
    fx__tex *ts = fx__acquire(x, W, H, FX_ARGB8888), *tn = fx__acquire(x, W, H, FX_ARGB8888);
    st_img ao = st_new(W, H);
    /* a texture like the real one: normals and occlusion that change slowly (8-bit bilinear weights would turn noise into the filter's gain of 14) */
    for (int y = 0; y < H; y++)
      for (int xx = 0; xx < W; xx++) {
        float *p = &ao.p[((size_t)y * W + (size_t)xx) * 4];
        /* unit normals (the filter's weight is a dot product against the middle one) */
        float nx = 0.2f * sinf((float)xx * 0.11f), ny = 0.2f * cosf((float)y * 0.13f), nz = 1.0f + 0.1f * sinf((float)(xx + y) * 0.07f);
        const float nl = sqrtf(nx * nx + ny * ny + nz * nz);
        p[0] = 0.5f + 0.5f * nx / nl;
        p[1] = 0.5f + 0.5f * ny / nl;
        p[2] = 0.5f + 0.5f * nz / nl;
        p[3] = 0.6f + 0.4f * cosf((float)(xx - y) * 0.05f);
        if (((xx >> 1) + (y >> 1)) & 1) p[3] = 0.1f; /* the occlusion alternates: where the weight is small, the middle value and the average differ */
        /* the right part faces the other way: near the border most of the samples are rejected, and the weight falls below the filter's floor */
        if (xx >= W / 2 || ((xx % 32) >= 8 && (xx % 32) < 11 && (y % 32) >= 8 && (y % 32) < 11)) {
          p[0] = 1.0f - p[0];
          p[1] = 1.0f - p[1];
          p[2] = 1.0f - p[2];
          p[3] = 0.15f + 0.2f * p[3];
        }
        for (int ch = 0; ch < 4; ch++) p[ch] = floorf(p[ch] * 255.0f + 0.5f) / 255.0f;
      }
    st_upload(&c, ts, &a, 1);
    st_upload(&c, tn, &ao, 1);
    st_quant_weights = 1;
    for (int outp = 0; outp < 3; outp++) {
      st_ssaofin k;
      k.scr = &a;
      k.ssao = &ao;
      k.output = outp;
      fx_kernel16(4.0f, -2.0f, W, H, 1.0f, k.ps);
      const float nt = 0.853f;
      k.ps[48] = nt;
      k.ps[49] = 1.0f / (1.0f - nt);
      k.ps[50] = 1.0f - 1.0f / (1.0f - nt);
      k.ps[51] = 0;
      k.ps[52] = 0.02f;
      k.ps[53] = 0.03f;
      k.ps[54] = 0.05f;
      k.ps[55] = 0;
      fx__tex *tt[2] = { ts, tn };
      fx__draw(x, dst, FX_M_SSAOFIN, outp, tt, 2, k.ps, 56);
      char nm[40];
      snprintf(nm, sizeof nm, "ssao finish, output %d", outp);
      st_compare(&c, nm, dst, ref_ssaofin, &k, 4, outp == 2 ? 0 : 0);
    }
    st_quant_weights = 0;
    free(z.p);
    free(z4.p);
    free(ao.p);
    fx__release(x, tz);
    fx__release(x, tz4);
    fx__release(x, dst);
    fx__release(x, ts);
    fx__release(x, tn);
  }
  c.checks++;
  if (glr_poll_error(gl) || x->gl_err) {
    c.failed++;
    printf("fx-selftest: a GL error or a failed program: %s\n", x->error);
  }
  f->glBindFramebuffer(GLR_FRAMEBUFFER, 0);
  f->glDeleteFramebuffers(2, fbo);
  f->glDeleteTextures(2, tex);
  free(a.p);
  free(b.p);
  fx_free(x);
  printf("fx-selftest: %d checks, %d failed\n", c.checks, c.failed);
  return c.failed;
}

#endif /* FX_SELFTEST_H_INCLUDED */
