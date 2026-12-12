/* fx.h - the post effects of the cube: Bloom, SSAO and DepthOfField2 - single-header C99 library (stb style)

   The original draws these in the render nodes RNBloom (tron.cpp), RNSSAO and RNDof2 (wz4_ipp.cpp) after their children, in the main pass, on the
   screen as it is at that moment: ReadScreen/WriteScreen of the render target manager (util/ipp.cpp) hand out the picture and a second target to write, and
   the written one becomes the picture. Every step is one full-screen quad of one of the IPP materials (wz4_ipp_shader.asc, tron_shader.asc); IppHelper2 has
   the blur they share. The Z/normal target the SSAO and the depth of field read is made by Wz4RenderContext::RenderControl.

   TWO PARTS, as in draw.h.
     * The plan (no OpenGL, gl == NULL): the effects run to the last detail - which targets are acquired and released, which material draws into which target
       from which textures with which constants - and every quad is handed to a recorder (fx_draw). tests/data/oracle_ipp.txt is the same record made by the
       ORIGINAL nodes (tools/oracle, -ipp: the original code runs on a renderer that draws nothing and writes down what it is asked to draw).
     * The GL part (gl != NULL): the same calls draw: a program for each material and permutation (GLSL ES 3.00 written by hand from the original's HLSL, which
       is kept in the comments), a pool of render targets (RGBA8, RGBA16F, RGBA32F where the driver can), the Z/normal target.

   DIRECT3D 9 -> OPENGL. The shaders keep the original's conventions and convert in one place: a texture is read as texture(s, vec2(u, 1 - v)) (Direct3D's v runs
   down, the rows of a GL texture run up, and the full-screen triangle's v runs up), so every offset, kernel and reconstruction of the original is used as it is.
   The pixel position of VPOS is (x, height - 1 - y). The border colour of the SSAO's depth sample (white) is an `if` on the coordinates.

   FORMATS. ARGB8888, ARGB16F (the Z/normal target) and ARGB32F (the blurred depth of the depth of field) are the original's. A driver that cannot render to or
   filter RGBA32F gets RGBA16F for the last: it only holds the depth blurred (z / far, 0..1).

   WHAT THE PRODUCTION DOES NOT NEED, and is therefore not here: the other IPP effects (colour correction, blur node, FXAA, ...), multisampling, a camera with
   a window that is not the whole target (then the effect is skipped).

   USAGE
     In exactly one translation unit:   #define FX_IMPLEMENTATION   (and the implementations of what it includes)
                                        #include <cube/render/fx.h>

     fx *x;  fx_new(&x, gl_or_NULL, err, sizeof err);   fx_set_screen(x, 1280, 720, texs, fbos);
     per control:  fx_control_begin;  Z pass: fx_ztarget_begin / fx_ztarget_end;  main pass: fx_effect(x, node, &view) for every effect;  fx_control_end.

   CONFIGURATION: FX_STATIC, FX_MALLOC/FX_FREE (FX_MALLOC returns NULL on failure).

   LICENSE: BSD (the original code).
*/
#ifndef FX_H_INCLUDED
#define FX_H_INCLUDED

#include <cube/core/frame.h>
#include <cube/core/geom.h>
#include <cube/render/glr.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef FX_API
#ifdef FX_STATIC
#define FX_API static
#else
#define FX_API extern
#endif
#endif

typedef enum fx_result { FX_OK = 0, FX_ERR_ARGUMENT, FX_ERR_OUT_OF_MEMORY, FX_ERR_GL } fx_result;

/* the texture formats of the original's render target manager (sTEX_*) */
enum { FX_ARGB8888 = 1, FX_ARGB32F = 7, FX_ARGB16F = 10 };

/* the materials, in the order the recorder names them */
enum { FX_M_COPY, FX_M_LINE9, FX_M_RECT16, FX_M_COC, FX_M_DOF2, FX_M_SSAO, FX_M_SSAOFIN, FX_M_BLOOMMASK, FX_M_BLOOMCOMP, FX_M_COUNT };

#define FX_PS_MAX 128 /* floats of the pixel shader's constants (the SSAO's 30 registers) */

/* a texture as the recorder sees it; id names the object (the pool's index, -1 and -2 the two screens, -3 the random texture) so that a quad that reads what it
   writes can be found; the oracle does not have it */
typedef struct fx_texinfo {
  int32_t w, h, fmt, id;
} fx_texinfo;

/* one full-screen quad: what the oracle's renderer records of every draw */
typedef struct fx_draw {
  fx_texinfo target;
  int32_t mtrl, variant; /* FX_M_*, and the permutation of the material (see fx__variant_text) */
  int32_t n_tex;
  fx_texinfo tex[5];
  int32_t n_ps; /* floats */
  float ps[FX_PS_MAX];
} fx_draw;

typedef void (*fx_recorder)(void *user, const fx_draw *draw);

/* the parameters of the three effects (the fields of the operators) */
typedef struct fx_bloom_para {
  int32_t calc_mask_from_screen;
  uint32_t highlight_col, mask_col;
  float mask_amp, mask_bias;
  int32_t use_alpha;
  float alpha_amp, alpha_bias;
  int32_t use_zbuf;
  float zbuf_amp, zbuf_bias;
  int32_t multiply_screen_col;
  float blend_factor[4];
  uint32_t gray_mask_col;
  float gray_mask_amp, gray_mask_bias, blur_radius, blur_amp;
  uint32_t comp_bloom_col;
  float comp_bloom_amp;
  uint32_t comp_screen_col;
  float comp_screen_amp;
  int32_t comp_formula, debug_show, pre_blur_mode;
  float pre_blur_size;
} fx_bloom_para;

typedef struct fx_ssao_para {
  float min_occlude, max_occlude, sample_radius, normal_threshold;
  int32_t output;
  uint32_t color;
  int32_t quality;
  float intensity;
  int32_t fog;
  float fog_near, fog_far, fog_center[3], fog_density;
} fx_ssao_para;

typedef struct fx_dof2_para {
  float focal_depth, focus_range, unfocus_range, medium_blur, large_blur;
  int32_t debug;
} fx_dof2_para;

/* what an effect needs of the camera that renders it (Wz4RenderContext::View) */
typedef struct fx_view {
  float proj_kz, proj_lz, clip_far, zoom_x, zoom_y;
  g_m34 view; /* the camera's view matrix (the SSAO's fog centre) */
} fx_view;

typedef struct fx fx;

FX_API fx_result fx_new(fx **out, glr *gl, char *error, size_t error_size);
FX_API void fx_free(fx *x);
FX_API const char *fx_error(const fx *x);
/* every quad drawn is also handed to `rec` (NULL: none) */
FX_API void fx_set_recorder(fx *x, fx_recorder rec, void *user);
/* Doc->EditOptions.ExpensiveIPPQuality: 0 low, 1 medium, 2 high (what a fresh wDocument has, and what the player runs with). Size of the Z target. */
FX_API void fx_set_quality(fx *x, int quality);

/* The screen: two RGBA8 targets of the picture's size; `tex` and `fbo` are the GL objects (zeroes without GL). The first is the picture at first. The depth
   renderbuffer (shared by both framebuffers) stays the caller's. */
FX_API fx_result fx_set_screen(fx *x, int width, int height, const unsigned tex[2], const unsigned fbo[2]);
FX_API unsigned fx_screen_fbo(const fx *x); /* the framebuffer of the picture as it is now */
FX_API unsigned fx_screen_tex(const fx *x);

/* Wz4RenderContext::RenderControl */
FX_API void fx_control_begin(fx *x);
FX_API void fx_control_end(fx *x);
/* the Z/normal pass: acquires the target and binds it (cleared to white); returns 0 when the pass cannot be drawn. end: copies it to the low-res target. */
FX_API int fx_ztarget_begin(fx *x);
FX_API void fx_ztarget_end(fx *x, int lowres);
/* the Z target and its low-res copy of the control in progress (0 when there is none) */
FX_API int fx_ztargets(const fx *x, fx_texinfo *z, fx_texinfo *low);

/* RNBloom / RNSSAO / RNDof2 ::Render in the main pass; returns 1 when the picture changed */
FX_API int fx_effect(fx *x, const frame_node *n, const g_viewport *view);
FX_API int fx_bloom(fx *x, const fx_bloom_para *p);
FX_API int fx_ssao(fx *x, const fx_ssao_para *p, const fx_view *v);
FX_API int fx_dof2(fx *x, const fx_dof2_para *p, const fx_view *v);

/* the parameters of a node; 0 when the class lacks a field */
FX_API int fx_bloom_from_node(const frame_node *n, fx_bloom_para *p);
FX_API int fx_ssao_from_node(const frame_node *n, fx_ssao_para *p);
FX_API int fx_dof2_from_node(const frame_node *n, fx_dof2_para *p);
FX_API void fx_view_from_viewport(const g_viewport *vp, fx_view *v);

/* the numbers the shaders receive, from the original's code (IppHelper2::BlurFirst, RNSSAO::Render, ...) */
FX_API void fx_color(uint32_t argb, float out[4]); /* sVector4::InitColor */
/* the 16-tap filter of BlurFirst (bias -2.5) and of the SSAO's finish (bias -2.0): Color[4], Offa[4], Offb[4] as 12 registers (48 floats) */
FX_API void fx_kernel16(float radius, float bias, int tx, int ty, float amp, float out[48]);
/* IppHelper2::BlurLine: Wz4IppPSPara, 4 registers (16 floats) */
FX_API void fx_line_consts(int tx, int ty, float radiusx, float radiusy, float amp, float out[16]);
/* RNSSAO::Init: the 4x4 random directions as half floats (RGBA, 64 values) and the 24 sample directions (xyz0) */
FX_API void fx_ssao_randoms(uint16_t tex[64], float samples[24][4]);
FX_API uint16_t fx_float_to_half(float f); /* sHalfFloat::Set: truncates, no special cases */

/* compiles every permutation of every material now (70 programs); returns how many failed, -1 without GL. *linked gets those that linked. */
FX_API int fx_compile_all(fx *x, unsigned *linked);

/* the GLSL of a material's permutation (a fragment shader, version 300 es), and the vertex shader all of them share */
FX_API const char *fx_vertex_source(void);
FX_API int fx_fragment_source(int mtrl, int variant, char *out, size_t out_size); /* length, or -1 when it does not fit or the material is unknown */
FX_API int fx_mtrl_textures(int mtrl);                                            /* how many textures the material samples */

#ifdef __cplusplus
}
#endif
#endif /* FX_H_INCLUDED */

#ifdef FX_IMPLEMENTATION
#ifndef FX_IMPLEMENTATION_DONE
#define FX_IMPLEMENTATION_DONE

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cube/core/gfxmath.h>

#ifndef FX_MALLOC
#define FX_MALLOC(n) malloc(n)
#define FX_FREE(p)   free(p)
#endif

#define FX__POOL  48
#define FX__PROGS 96

typedef struct fx__tex {
  int32_t w, h, fmt;
  int refs;
  int ext; /* the screen: not the pool's */
  unsigned id, fbo;
} fx__tex;

typedef struct fx__prog {
  int mtrl, variant;
  unsigned id;
  int state; /* 1 linked, 2 failed */
  int loc_ps, loc_xt;
} fx__prog;

struct fx {
  glr *gl;
  glr_funcs f;
  char error[320];
  fx_recorder rec;
  void *rec_user;
  int quality;
  int oom;
  int gl_err;

  int sw, sh;
  fx__tex scr[2];
  int cur;
  fx__tex pool[FX__POOL];
  int n_pool;
  fx__tex *ztarget, *zlow;
  unsigned zdepth, zdepth_w, zdepth_h;
  fx__tex dummy;
  fx__tex rnd; /* RNSSAO's 4x4 texture of random directions */

  fx__prog progs[FX__PROGS];
  int n_progs;
  unsigned vao, samplers[4];
  int use_f32; /* RGBA32F targets and linear filtering of them */

  /* RNSSAO::Init, the same in every node */
  uint16_t rnd_half[64];
  float samples[24][4];
};

/* ---- the numbers ---- */

FX_API void fx_color(uint32_t col, float o[4])
{
  o[0] = (float)((col & 0x00ff0000u) >> 16) / 255.0f;
  o[1] = (float)((col & 0x0000ff00u) >> 8) / 255.0f;
  o[2] = (float)((col & 0x000000ffu)) / 255.0f;
  o[3] = (float)((col & 0xff000000u) >> 24) / 255.0f;
}

FX_API uint16_t fx_float_to_half(float f)
{
  union {
    uint32_t u;
    float f;
  } c;
  c.f = f;
  const uint32_t i = c.u;
  return (uint16_t)(((i & 0x80000000u) >> 16) | (((i & 0x7f800000u) >> 13) - (127u << 10) + (15u << 10)) | ((i & 0x007fe000u) >> 13));
}

/* IppHelper2::BlurFirst's kernel; RNSSAO::Render has the same with radius 4 and 2.0 for 2.5 */
FX_API void fx_kernel16(float radius, float bias, int tx, int ty, float amp, float out[48])
{
  float ampg[8][8];
  memset(ampg, 0, sizeof ampg);
  float sumg = 0;
  for (int y = 0; y < 7; y++) {
    for (int x = 0; x < 7; x++) {
      const float dx = (float)(3 - x);
      const float dy = (float)(3 - y);
      const float v = radius - sqrtf(dx * dx + dy * dy);
      ampg[y][x] = v > 0.0f ? v : 0.0f;
      sumg += ampg[y][x];
    }
  }
  for (int y = 0; y < 7; y++)
    for (int x = 0; x < 7; x++) ampg[y][x] *= 1 / sumg;

  float offx[4][4], offy[4][4], ampp[4][4];
  const float sump = 1;
  for (int y = 0; y < 4; y++) {
    for (int x = 0; x < 4; x++) {
      float dx = (float)(x * 2) + bias;
      float dy = (float)(y * 2) + bias;
      const float i00 = ampg[y * 2 + 0][x * 2 + 0];
      const float i01 = ampg[y * 2 + 0][x * 2 + 1];
      const float i10 = ampg[y * 2 + 1][x * 2 + 0];
      const float i11 = ampg[y * 2 + 1][x * 2 + 1];
      const float ito = i00 + i01 + i10 + i11;
      ampp[y][x] = ito;
      dx += (i01 + i11) / ito;
      dy += (i10 + i11) / ito;
      offx[y][x] = dx / (float)tx;
      offy[y][x] = dy / (float)ty;
    }
  }
  const float f = amp / sump;
  for (int i = 0; i < 4; i++) {
    float *c = out + i * 4, *a = out + 16 + i * 4, *b = out + 32 + i * 4;
    c[0] = ampp[i][0] * f;
    c[1] = ampp[i][1] * f;
    c[2] = ampp[i][2] * f;
    c[3] = ampp[i][3] * f;
    a[0] = offx[i][0];
    a[1] = offy[i][0];
    a[2] = offx[i][1];
    a[3] = offy[i][1];
    b[0] = offx[i][2];
    b[1] = offy[i][2];
    b[2] = offx[i][3];
    b[3] = offy[i][3];
  }
}

FX_API void fx_line_consts(int tx, int ty, float radiusx, float radiusy, float amp, float out[16])
{
  const float f = amp / 25;
  const float fx_ = radiusx / (float)(tx * 4);
  const float fy = radiusy / (float)(ty * 4);
  out[0] = f;
  out[1] = f * 2;
  out[2] = f * 3;
  out[3] = f * 4;
  out[4] = f * 5;
  out[5] = f * 4;
  out[6] = f * 3;
  out[7] = f * 2;
  out[8] = f;
  out[9] = 0;
  out[10] = fx_;
  out[11] = fy;
  out[12] = out[13] = out[14] = out[15] = 0;
}

/* sVector30::InitRandom: points of the unit ball by rejection */
static g_v3 fx__random_ball(gm_random_mt *mt)
{
  g_v3 v;
  do {
    v.x = gm_random_mt_float(mt, 2) - 1;
    v.y = gm_random_mt_float(mt, 2) - 1;
    v.z = gm_random_mt_float(mt, 2) - 1;
  } while (v.x * v.x + v.y * v.y + v.z * v.z > 1);
  return v;
}

FX_API void fx_ssao_randoms(uint16_t tex[64], float samples[24][4])
{
  gm_random_mt mt;
  gm_random_mt_seed(&mt, 1234);
  for (int i = 0; i < 16; i++) {
    const g_v3 dir = g_v3_unit(fx__random_ball(&mt));
    tex[i * 4 + 0] = fx_float_to_half(dir.x);
    tex[i * 4 + 1] = fx_float_to_half(dir.y);
    tex[i * 4 + 2] = fx_float_to_half(dir.z);
    tex[i * 4 + 3] = fx_float_to_half(0.0f);
  }
  for (int i = 0; i < 24; i++) {
    const g_v3 dir = g_v3_unit(fx__random_ball(&mt));
    const float s = gm_random_mt_float(&mt, 0.5f) + 0.5f;
    samples[i][0] = dir.x * s;
    samples[i][1] = dir.y * s;
    samples[i][2] = dir.z * s;
    samples[i][3] = 0.0f;
  }
}

/* ---- the node's parameters ---- */

static int fx__word(const frame_node *n, const char *name)
{
  const int w = wz4_field_word(n->cls, name);
  return (w < 0 || (uint32_t)w >= n->n_words) ? -1 : w;
}

#define FX__GET(var, name, conv)      \
  do {                                \
    const int w_ = fx__word(n, name); \
    if (w_ < 0) return 0;             \
    (var) = conv(n->para[w_]);        \
  } while (0)
static float fx__wf(uint32_t w) { return wz4_word_float(w); }
static int32_t fx__wi(uint32_t w) { return (int32_t)w; }
static uint32_t fx__wu(uint32_t w) { return w; }

FX_API int fx_bloom_from_node(const frame_node *n, fx_bloom_para *p)
{
  memset(p, 0, sizeof *p);
  FX__GET(p->calc_mask_from_screen, "CalcMaskFromScreen", fx__wi);
  FX__GET(p->highlight_col, "HighlightCol", fx__wu);
  FX__GET(p->mask_col, "MaskCol", fx__wu);
  FX__GET(p->mask_amp, "MaskAmp", fx__wf);
  FX__GET(p->mask_bias, "MaskBias", fx__wf);
  FX__GET(p->use_alpha, "UseAlpha", fx__wi);
  FX__GET(p->alpha_amp, "AlphaAmp", fx__wf);
  FX__GET(p->alpha_bias, "AlphaBias", fx__wf);
  FX__GET(p->use_zbuf, "UseZBuf", fx__wi);
  FX__GET(p->zbuf_amp, "ZBufAmp", fx__wf);
  FX__GET(p->zbuf_bias, "ZBufBias", fx__wf);
  FX__GET(p->multiply_screen_col, "MultiplyScreenCol", fx__wi);
  {
    const int w = fx__word(n, "BlendFactor");
    if (w < 0 || (uint32_t)w + 3 >= n->n_words) return 0;
    for (int i = 0; i < 4; i++) p->blend_factor[i] = wz4_word_float(n->para[w + i]);
  }
  FX__GET(p->gray_mask_col, "GrayMaskCol", fx__wu);
  FX__GET(p->gray_mask_amp, "GrayMaskAmp", fx__wf);
  FX__GET(p->gray_mask_bias, "GrayMaskBias", fx__wf);
  FX__GET(p->blur_radius, "BlurRadius", fx__wf);
  FX__GET(p->blur_amp, "BlurAmp", fx__wf);
  FX__GET(p->comp_bloom_col, "CompBloomCol", fx__wu);
  FX__GET(p->comp_bloom_amp, "CompBloomAmp", fx__wf);
  FX__GET(p->comp_screen_col, "CompScreenCol", fx__wu);
  FX__GET(p->comp_screen_amp, "CompScreenAmp", fx__wf);
  FX__GET(p->comp_formula, "CompFormula", fx__wi);
  FX__GET(p->debug_show, "DebugShow", fx__wi);
  FX__GET(p->pre_blur_mode, "PreBlurMode", fx__wi);
  FX__GET(p->pre_blur_size, "PreBlurSize", fx__wf);
  return 1;
}

FX_API int fx_ssao_from_node(const frame_node *n, fx_ssao_para *p)
{
  memset(p, 0, sizeof *p);
  FX__GET(p->min_occlude, "MinOcclude", fx__wf);
  FX__GET(p->max_occlude, "MaxOcclude", fx__wf);
  FX__GET(p->sample_radius, "SampleRadius", fx__wf);
  FX__GET(p->normal_threshold, "NormalThreshold", fx__wf);
  FX__GET(p->output, "Output", fx__wi);
  FX__GET(p->color, "Color", fx__wu);
  FX__GET(p->quality, "Quality", fx__wi);
  FX__GET(p->intensity, "Intensity", fx__wf);
  FX__GET(p->fog, "Fog", fx__wi);
  FX__GET(p->fog_near, "FogNear", fx__wf);
  FX__GET(p->fog_far, "FogFar", fx__wf);
  {
    const int w = fx__word(n, "FogCenter");
    if (w < 0 || (uint32_t)w + 2 >= n->n_words) return 0;
    for (int i = 0; i < 3; i++) p->fog_center[i] = wz4_word_float(n->para[w + i]);
  }
  FX__GET(p->fog_density, "FogDensity", fx__wf);
  return 1;
}

FX_API int fx_dof2_from_node(const frame_node *n, fx_dof2_para *p)
{
  memset(p, 0, sizeof *p);
  FX__GET(p->focal_depth, "FocalDepth", fx__wf);
  FX__GET(p->focus_range, "FocusRange", fx__wf);
  FX__GET(p->unfocus_range, "UnfocusRange", fx__wf);
  FX__GET(p->medium_blur, "MediumBlur", fx__wf);
  FX__GET(p->large_blur, "LargeBlur", fx__wf);
  FX__GET(p->debug, "Debug", fx__wi);
  return 1;
}
#undef FX__GET

FX_API void fx_view_from_viewport(const g_viewport *vp, fx_view *v)
{
  v->proj_kz = vp->proj.k.z;
  v->proj_lz = vp->proj.l.z;
  v->clip_far = vp->clip_far;
  v->zoom_x = vp->zoom_x;
  v->zoom_y = vp->zoom_y;
  v->view = vp->view;
}

/* ---- the shaders ---- */

/* The original's HLSL is in tron_shader.asc and wz4_ipp_shader.asc; what is written here is the same program in GLSL ES 3.00. Everything is computed in
   Direct3D's texture coordinates (`uv`, v down); T() is the one place that turns them into the GL's. */
static const char fx__vs_src[] = "#version 300 es\n"
                                 "out vec2 uvg;\n"
                                 "void main() {\n"
                                 "  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
                                 "  uvg = p;\n"
                                 "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
                                 "}\n";

static const char fx__fs_head[] = "#version 300 es\n"
                                  "precision highp float;\n"
                                  "precision highp int;\n"
                                  "precision highp sampler2D;\n"
                                  "in vec2 uvg;\n"
                                  "out vec4 result;\n"
                                  "vec2 flipv(vec2 t) { return vec2(t.x, 1.0 - t.y); }\n"
                                  "#define T(s, t) texture(s, flipv(t))\n"
                                  "#define TL(s, t) textureLod(s, flipv(t), 0.0)\n"
                                  "uniform vec4 ps[%d];\n"
                                  "uniform vec4 xt;\n"
                                  "vec2 uv0() { return flipv(uvg); }\n";

/* Wz4IppCopy */
static const char fx__fs_copy[] = "uniform sampler2D s0;\n"
                                  "void main() { result = ps[0] * T(s0, uv0()) + ps[1]; }\n";

/* Wz4IppSampleLine9: Color0 = ps[0], Color1 = ps[1], Color2 = ps[2] */
static const char fx__fs_line9[] = "uniform sampler2D s0;\n"
                                   "void main() {\n"
                                   "  vec2 uv = uv0();\n"
                                   "  vec2 radius = ps[2].zw;\n"
                                   "  result = T(s0, uv - 4.0 * radius) * ps[0].x + T(s0, uv - 3.0 * radius) * ps[0].y + T(s0, uv - 2.0 * radius) * ps[0].z\n"
                                   "         + T(s0, uv - 1.0 * radius) * ps[0].w + T(s0, uv + 0.0 * radius) * ps[1].x + T(s0, uv + 1.0 * radius) * ps[1].y\n"
                                   "         + T(s0, uv + 2.0 * radius) * ps[1].z + T(s0, uv + 3.0 * radius) * ps[1].w + T(s0, uv + 4.0 * radius) * ps[2].x;\n"
                                   "}\n";

/* Wz4IppSampleRect16: Color[4] = ps[0..3], Offa[4] = ps[4..7], Offb[4] = ps[8..11]; AlphaWeighted by the permutation */
static const char fx__fs_rect16[] = "uniform sampler2D s0;\n"
                                    "void main() {\n"
                                    "  vec2 uv = uv0();\n"
                                    "  vec4 r = vec4(0.0);\n"
                                    "#if AW == 0\n"
                                    "  for (int k = 0; k < 4; k++) {\n"
                                    "    r += T(s0, uv + ps[4 + k].xy) * ps[k].x + T(s0, uv + ps[4 + k].zw) * ps[k].y\n"
                                    "       + T(s0, uv + ps[8 + k].xy) * ps[k].z + T(s0, uv + ps[8 + k].zw) * ps[k].w;\n"
                                    "  }\n"
                                    "#else\n"
                                    "  float mids = 0.0;\n"
                                    "  for (int k = 0; k < 4; k++) {\n"
                                    "    for (int j = 0; j < 4; j++) {\n"
                                    "      vec2 off = j == 0 ? ps[4 + k].xy : j == 1 ? ps[4 + k].zw : j == 2 ? ps[8 + k].xy : ps[8 + k].zw;\n"
                                    "      float wgt = ps[k][j];\n"
                                    "      vec4 smp = T(s0, uv + off);\n"
                                    "      if (k == 1 && j == 1) { r += wgt * smp; mids = wgt * (1.0 - smp.w); }\n"
                                    "      else { smp.w *= wgt; r.rgb += smp.rgb * smp.w; r.w += smp.w; }\n"
                                    "    }\n"
                                    "  }\n"
                                    "  r.rgb *= 1.0 / (r.w + mids);\n"
                                    "#endif\n"
                                    "  result = r;\n"
                                    "}\n";

/* Wz4IppCoCDof2 */
static const char fx__fs_coc[] = "uniform sampler2D s0;\n"
                                 "uniform sampler2D s1;\n"
                                 "float circleOfConfusion(float z) {\n"
                                 "  float focalDist = abs(z - ps[0].z);\n"
                                 "  return clamp((focalDist - ps[0].w) * ps[1].x, 0.0, 1.0);\n"
                                 "}\n"
                                 "void main() {\n"
                                 "  vec2 uv = uv0();\n"
                                 "  result = vec4(T(s0, uv).rgb, circleOfConfusion(T(s1, uv).x));\n"
                                 "}\n";

/* Wz4IppSampleDof2: fullscreen s0, medblur s1, down4 s2, zbuffer s3, zbuffer4 s4 */
static const char fx__fs_dof2[] =
  "uniform sampler2D s0;\n"
  "uniform sampler2D s1;\n"
  "uniform sampler2D s2;\n"
  "uniform sampler2D s3;\n"
  "uniform sampler2D s4;\n"
  "float circleOfConfusion(float z) {\n"
  "  float focalDist = abs(z - ps[0].z);\n"
  "  return clamp((focalDist - ps[0].w) * ps[1].x, 0.0, 1.0);\n"
  "}\n"
  "void main() {\n"
  "  vec2 uvfull = uv0();\n"
  "  vec2 uvdown = uvfull;\n"
  "  float zFull = T(s3, uvfull).x;\n"
  "  float zDown = T(s4, uvdown).x;\n"
  "  vec4 largeBlur = T(s2, uvdown);\n"
  "  float origCoC = circleOfConfusion(zFull);\n"
  "  float CoC = largeBlur.a;\n"
  "  if (zDown > zFull) CoC = origCoC;\n"
  "  float d0 = 0.50, d1 = 0.25, d2 = 0.25;\n"
  "  vec4 weights = clamp(CoC * vec4(-1.0 / d0, -1.0 / d1, -1.0 / d2, 1.0 / d2) + vec4(1.0, (1.0 - d2) / d1, 1.0 / d2, (d2 - 1.0) / d2), 0.0, 1.0);\n"
  "  weights.yz = min(weights.yz, 1.0 - weights.xy);\n"
  "  vec4 cOrig = T(s0, uvfull);\n"
  "  vec4 sum = T(s0, uvfull + ps[2].xy);\n"
  "  sum += T(s0, uvfull + ps[2].zw);\n"
  "  sum += T(s0, uvfull + ps[3].xy);\n"
  "  sum += T(s0, uvfull + ps[3].zw);\n"
  "  vec4 cSmall = sum * (4.0 / 17.0);\n"
  "  vec3 cMed = T(s1, uvfull).rgb;\n"
  "  vec3 cLarge = T(s2, uvdown).rgb;\n"
  "  vec4 r;\n"
  "  r.rgb = weights.y * cSmall.rgb + weights.z * cMed + weights.w * cLarge;\n"
  "  r.a = cOrig.a;\n"
  "  r.rgb += cOrig.rgb * (1.0 - clamp(dot(weights.yzw, vec3(16.0 / 17.0, 1.0, 1.0)), 0.0, 1.0));\n"
  "#if DEBUG == 1\n"
  "  r = vec4(CoC);\n"
  "#elif DEBUG == 2\n"
  "  r = cSmall;\n"
  "#elif DEBUG == 3\n"
  "  r.rgb = cMed;\n"
  "#elif DEBUG == 4\n"
  "  r.rgb = cLarge;\n"
  "#endif\n"
  "  result = r;\n"
  "}\n";

/* Wz4IppSSAOMain: zbuffer (low res) s0, zbuffull s1, randoms s2.
   ps: 0 projScale, 1 invProjScale, 2 occludeAndRadius, 3 uvStep, 4 FogMinMaxDens, 5 FogCenter, 6.. sampleVec[24]; xt = the target's size. */
static const char fx__fs_ssao[] = "uniform sampler2D s0;\n"
                                  "uniform sampler2D s1;\n"
                                  "uniform sampler2D s2;\n"
                                  "vec3 reconstruct(vec2 pos, float z) { return ps[1].xyz * vec3(pos.xy - 0.5, 1.0) * z; }\n"
                                  "vec2 project(vec3 pos, vec2 offs) { return ps[0].xy * (pos.xy / pos.z) + offs; }\n"
                                  "float occlusionFunction(float x) {\n"
                                  "  if (x <= ps[2].x) x = 0.0;\n"
                                  "  else x = clamp(1.0 / (x * x) - 1.0 / (ps[2].y * ps[2].y), 0.0, 1.0);\n"
                                  "  return x;\n"
                                  "}\n"
                                  "void main() {\n"
                                  "  vec2 uv = uv0();\n"
                                  "  vec2 sampleOffs = 0.5 + 0.5 * ps[3].xy;\n"
                                  "#if SAMPLES == 0\n"
                                  "  const int nSamples = 4;\n"
                                  "#elif SAMPLES == 1\n"
                                  "  const int nSamples = 8;\n"
                                  "#else\n"
                                  "  const int nSamples = 16;\n"
                                  "#endif\n"
                                  "  float z = T(s1, uv).r;\n"
                                  "  if (z < 1.0) {\n"
                                  "    vec3 pos = reconstruct(uv, z);\n"
                                  "    float intensity = 1.0;\n"
                                  "#if FOG\n"
                                  "    float dist = length(pos - ps[5].xyz);\n"
                                  "    intensity = clamp((dist - ps[4].x) * ps[4].y, 0.0, 1.0);\n"
                                  "    intensity = 1.0 - (1.0 - intensity) * ps[4].w;\n"
                                  "#endif\n"
                                  "    if (intensity > 0.0) {\n"
                                  "      vec3 normal = T(s1, uv).yzw;\n"
                                  "      ivec2 vpos = ivec2(int(gl_FragCoord.x), int(xt.y) - 1 - int(gl_FragCoord.y));\n"
                                  "      vec3 random = texelFetch(s2, ivec2(vpos.x & 3, vpos.y & 3), 0).xyz;\n"
                                  "      float radius = max(pos.z, 8.0) * ps[2].z / 8.0;\n"
                                  "      float totalOcclude = 0.0;\n"
                                  "      for (int i = 0; i < nSamples; i++) {\n"
                                  "        vec3 sampleDir = ps[6 + i].xyz;\n"
                                  "        sampleDir = reflect(random, sampleDir);\n"
                                  "        if (dot(sampleDir, normal) < 0.0) sampleDir = -sampleDir;\n"
                                  "        vec3 samplePoint = pos + radius * sampleDir;\n"
                                  "        vec2 puv = project(samplePoint, sampleOffs);\n"
                                  "        float sampleZ = (puv.x < 0.0 || puv.x > 1.0 || puv.y < 0.0 || puv.y > 1.0) ? 1.0 : TL(s0, puv).r;\n"
                                  "        sampleZ *= ps[1].z;\n"
                                  "        totalOcclude += occlusionFunction(samplePoint.z - sampleZ);\n"
                                  "      }\n"
                                  "      result.rgb = normalize(normal) * 0.5 + 0.5;\n"
                                  "      result.a = 1.0 - (totalOcclude / float(nSamples)) * (intensity * ps[4].z);\n"
                                  "    } else result = vec4(0.5, 0.5, 0.0, 1.0);\n"
                                  "  } else result = vec4(0.5, 0.5, 0.0, 1.0);\n"
                                  "}\n";

/* Wz4IppSSAOFinish: screen s0, ssao s1. ps: Color[4] 0..3, Offa[4] 4..7, Offb[4] 8..11, Tweak 12, ScrColor 13 */
static const char fx__fs_ssaofin[] = "uniform sampler2D s0;\n"
                                     "uniform sampler2D s1;\n"
                                     "vec2 doSample(vec2 uv, vec4 middot, float weight) {\n"
                                     "  vec4 smp = T(s1, uv);\n"
                                     "  return clamp(dot(middot, vec4(smp.xyz, 1.0)), 0.0, 1.0) * weight * vec2(smp.w, 1.0);\n"
                                     "}\n"
                                     "void main() {\n"
                                     "  vec2 uv0_ = uv0();\n"
                                     "  float ssaos = 0.0;\n"
                                     "  vec4 mid = T(s1, uv0_);\n"
                                     "  mid.xyz = mid.xyz * 2.0 - 1.0;\n"
                                     "  vec4 middot;\n"
                                     "  middot.xyz = mid.xyz * ps[12].y * 2.0;\n"
                                     "  middot.w = ps[12].z - ps[12].y * dot(mid.xyz, vec3(1.0, 1.0, 1.0));\n"
                                     "#if OUTPUT == 1\n"
                                     "  result = mid;\n"
                                     "#else\n"
                                     "  vec2 accu = vec2(0.0);\n"
                                     "  for (int i = 0; i < 4; i++) {\n"
                                     "    vec4 uva = uv0_.xyxy + ps[4 + i];\n"
                                     "    vec4 uvb = uv0_.xyxy + ps[8 + i];\n"
                                     "    accu += doSample(uva.xy, middot, ps[i].x);\n"
                                     "    accu += doSample(uva.zw, middot, ps[i].y);\n"
                                     "    accu += doSample(uvb.xy, middot, ps[i].z);\n"
                                     "    accu += doSample(uvb.zw, middot, ps[i].w);\n"
                                     "  }\n"
                                     "  ssaos = accu.x;\n"
                                     "  float weight = accu.y;\n"
                                     "  if (weight > 1.0 / 64.0) ssaos /= weight; else ssaos = mid.w;\n"
                                     "  vec4 scr = T(s0, uv0_);\n"
                                     "#if OUTPUT == 0\n"
                                     "  result.w = scr.w;\n"
                                     "  result.xyz = mix(ps[13].xyz, scr.xyz, ssaos);\n"
                                     "#else\n"
                                     "  result = vec4(ssaos);\n"
                                     "#endif\n"
                                     "#endif\n"
                                     "}\n";

/* tBloomMaskMat: src s0, depth s1. ps: HighlightCol 0, MaskCol 1, MaskScaleBias 2, ZBufScaleBias 3, AlphaScaleBias 4, GrayCol 5, BlendFactor 6, Misc 7 */
static const char fx__fs_bloommask[] = "uniform sampler2D s0;\n"
                                       "#if ZBUF\n"
                                       "uniform sampler2D s1;\n"
                                       "#endif\n"
                                       "float scaleandclamp(float v, float scale, float bias) { return clamp(v + bias, 0.0, 1.0) * scale; }\n"
                                       "void main() {\n"
                                       "  vec2 in_uv = uv0();\n"
                                       "  vec4 c = T(s0, in_uv);\n"
                                       "  vec4 d = vec4(0.0);\n"
                                       "#if TAP == 1\n"
                                       "  c += T(s0, in_uv + vec2(ps[7].x * 1.0, ps[7].y * 0.0));\n"
                                       "  c += T(s0, in_uv + vec2(ps[7].x * -1.0, ps[7].y * 0.0));\n"
                                       "  c += T(s0, in_uv + vec2(ps[7].x * 0.0, ps[7].y * 1.0));\n"
                                       "  c += T(s0, in_uv + vec2(ps[7].x * 0.0, ps[7].y * -1.0));\n"
                                       "  c *= 1.0 / 5.0;\n"
                                       "#elif TAP == 2\n"
                                       "  c += T(s0, in_uv + vec2(ps[7].x * 0.0, ps[7].y * -1.0));\n"
                                       "  c += T(s0, in_uv + vec2(ps[7].x * 1.0, ps[7].y * -1.0));\n"
                                       "  c += T(s0, in_uv + vec2(ps[7].x * -1.0, ps[7].y * 0.0));\n"
                                       "  c += T(s0, in_uv + vec2(ps[7].x * 0.0, ps[7].y * 0.0));\n"
                                       "  c += T(s0, in_uv + vec2(ps[7].x * 1.0, ps[7].y * 0.0));\n"
                                       "  c += T(s0, in_uv + vec2(ps[7].x * -1.0, ps[7].y * 1.0));\n"
                                       "  c += T(s0, in_uv + vec2(ps[7].x * 0.0, ps[7].y * 1.0));\n"
                                       "  c += T(s0, in_uv + vec2(ps[7].x * 1.0, ps[7].y * 1.0));\n"
                                       "  c *= 1.0 / 9.0;\n"
                                       "#endif\n"
                                       "  float gray = 0.0;\n"
                                       "#if GRAY\n"
                                       "  vec4 t;\n"
                                       "  t.x = (c.x - ps[0].x) * ps[1].x;\n"
                                       "  t.y = (c.y - ps[0].y) * ps[1].y;\n"
                                       "  t.z = (c.z - ps[0].z) * ps[1].z;\n"
                                       "  gray = scaleandclamp(t.x + t.y + t.z, ps[2].x, ps[2].y);\n"
                                       "#endif\n"
                                       "#if ZBUF\n"
                                       "  float depth = T(s1, in_uv).x;\n"
                                       "  gray = gray - (depth * ps[3].x) + ps[3].y;\n"
                                       "#endif\n"
                                       "#if ABUF\n"
                                       "  float f = scaleandclamp(c.w, ps[4].x, ps[4].y);\n"
                                       "  gray = gray + f;\n"
                                       "#endif\n"
                                       "#if MSC\n"
                                       "  d.r = scaleandclamp(gray, ps[5].x, ps[5].w);\n"
                                       "  d.g = scaleandclamp(gray, ps[5].y, ps[5].w);\n"
                                       "  d.b = scaleandclamp(gray, ps[5].z, ps[5].w);\n"
                                       "  d.r = mix(d.r, c.r * d.r, ps[6].r);\n"
                                       "  d.g = mix(d.g, c.g * d.g, ps[6].g);\n"
                                       "  d.b = mix(d.b, c.b * d.b, ps[6].b);\n"
                                       "#else\n"
                                       "  d.r = gray * ps[5].x + ps[5].w;\n"
                                       "  d.g = gray * ps[5].y + ps[5].w;\n"
                                       "  d.b = gray * ps[5].z + ps[5].w;\n"
                                       "#endif\n"
                                       "  result = vec4(d.r, d.g, d.b, c.w);\n"
                                       "}\n";

/* tBloomCompMat: screen s0, bloom s1. ps: ScreenCol 0, BloomCol 1 */
static const char fx__fs_bloomcomp[] = "uniform sampler2D s0;\n"
                                       "uniform sampler2D s1;\n"
                                       "void main() {\n"
                                       "  vec2 in_uv = uv0();\n"
                                       "  vec4 a = T(s0, in_uv);\n"
                                       "  vec4 b = T(s1, in_uv);\n"
                                       "  float ar = a.x * ps[0].x, ag = a.y * ps[0].y, ab = a.z * ps[0].z;\n"
                                       "  float br = b.x * ps[1].x, bg = b.y * ps[1].y, bb = b.z * ps[1].z;\n"
                                       "  vec4 r = vec4(0.0);\n"
                                       "#if BLEND == 1\n"
                                       "  r.r = ar + br - ar * br;\n"
                                       "  r.g = ag + bg - ag * bg;\n"
                                       "  r.b = ab + bb - ab * bb;\n"
                                       "#elif BLEND == 0\n"
                                       "  r.r = a.x * ps[0].x + b.x * ps[1].x;\n"
                                       "  r.g = a.y * ps[0].y + b.y * ps[1].y;\n"
                                       "  r.b = a.z * ps[0].z + b.z * ps[1].z;\n"
                                       "#else\n"
                                       "  r.r = a.x * ps[0].x * b.x;\n"
                                       "  r.g = a.y * ps[0].y * b.y;\n"
                                       "  r.b = a.z * ps[0].z * b.z;\n"
                                       "#endif\n"
                                       "  r.w = a.w;\n"
                                       "  result = r;\n"
                                       "}\n";

/* registers of each material's constants */
static int fx__mtrl_regs(int mtrl)
{
  static const int regs[FX_M_COUNT] = { 4, 4, 12, 4, 4, 30, 14, 8, 2 }; /* Wz4IppPSPara has four for the first five */
  return mtrl >= 0 && mtrl < FX_M_COUNT ? regs[mtrl] : 0;
}

FX_API int fx_mtrl_textures(int mtrl)
{
  static const int n[FX_M_COUNT] = { 1, 1, 1, 2, 5, 3, 2, 2, 2 };
  return mtrl >= 0 && mtrl < FX_M_COUNT ? n[mtrl] : 0;
}

FX_API const char *fx_vertex_source(void) { return fx__vs_src; }

FX_API int fx_fragment_source(int mtrl, int variant, char *out, size_t out_size)
{
  const char *body;
  char defs[256];
  defs[0] = 0;
  switch (mtrl) {
  case FX_M_COPY: body = fx__fs_copy; break;
  case FX_M_LINE9: body = fx__fs_line9; break;
  case FX_M_RECT16:
    body = fx__fs_rect16;
    snprintf(defs, sizeof defs, "#define AW %d\n", variant & 1);
    break;
  case FX_M_COC: body = fx__fs_coc; break;
  case FX_M_DOF2:
    body = fx__fs_dof2;
    snprintf(defs, sizeof defs, "#define DEBUG %d\n", variant);
    break;
  case FX_M_SSAO:
    body = fx__fs_ssao;
    snprintf(defs, sizeof defs, "#define SAMPLES %d\n#define FOG %d\n", variant & 3, (variant >> 2) & 1);
    break;
  case FX_M_SSAOFIN:
    body = fx__fs_ssaofin;
    snprintf(defs, sizeof defs, "#define OUTPUT %d\n", variant);
    break;
  case FX_M_BLOOMMASK:
    body = fx__fs_bloommask;
    snprintf(defs, sizeof defs, "#define GRAY %d\n#define MSC %d\n#define ZBUF %d\n#define ABUF %d\n#define TAP %d\n", variant & 1, (variant >> 1) & 1,
             (variant >> 2) & 1, (variant >> 3) & 1, (variant >> 4) & 3);
    break;
  case FX_M_BLOOMCOMP:
    body = fx__fs_bloomcomp;
    snprintf(defs, sizeof defs, "#define BLEND %d\n", variant);
    break;
  default: return -1;
  }
  /* the version line must stay first: the head ends with the declarations that use the permutation's defines, so they come before it */
  char head[1024];
  const int hn = snprintf(head, sizeof head, fx__fs_head, fx__mtrl_regs(mtrl));
  const char *nl = strchr(head, '\n'); /* after "#version 300 es" */
  if (hn <= 0 || (size_t)hn >= sizeof head || !nl) return -1;
  const size_t first = (size_t)(nl - head) + 1;
  const size_t need = (size_t)hn + strlen(defs) + strlen(body) + 1;
  if (need > out_size) return -1;
  memcpy(out, head, first);
  size_t pos = first;
  memcpy(out + pos, defs, strlen(defs));
  pos += strlen(defs);
  memcpy(out + pos, head + first, (size_t)hn - first);
  pos += (size_t)hn - first;
  memcpy(out + pos, body, strlen(body) + 1);
  return (int)(pos + strlen(body));
}

/* ---- lifetime and targets ---- */

FX_API const char *fx_error(const fx *x) { return x ? x->error : ""; }
FX_API void fx_set_recorder(fx *x, fx_recorder rec, void *user)
{
  if (!x) return;
  x->rec = rec;
  x->rec_user = user;
}
FX_API void fx_set_quality(fx *x, int quality)
{
  if (x) x->quality = quality < 0 ? 0 : quality > 2 ? 2 : quality;
}

static void fx__seterr(fx *x, const char *msg)
{
  size_t n = strlen(msg);
  if (n >= sizeof x->error) n = sizeof x->error - 1;
  memcpy(x->error, msg, n);
  x->error[n] = 0;
}

FX_API fx_result fx_new(fx **out, glr *gl, char *error, size_t error_size)
{
  if (error && error_size) error[0] = 0;
  if (!out) return FX_ERR_ARGUMENT;
  *out = NULL;
  fx *x = (fx *)FX_MALLOC(sizeof *x);
  if (!x) {
    if (error && error_size) snprintf(error, error_size, "out of memory");
    return FX_ERR_OUT_OF_MEMORY;
  }
  memset(x, 0, sizeof *x);
  x->gl = gl;
  x->quality = 2;
  x->dummy.w = x->dummy.h = 1;
  x->dummy.fmt = FX_ARGB8888;
  x->rnd.w = x->rnd.h = 4;
  x->rnd.fmt = FX_ARGB16F;
  x->rnd.ext = 1;
  x->rnd.refs = 1;
  if (gl) {
    glr_get_funcs(gl, &x->f);
    const glr_caps *c = glr_get_caps(gl);
    x->use_f32 = c && c->rt_rgba32f && c->float_linear;
  } else {
    x->use_f32 = 1;
  }
  fx_ssao_randoms(x->rnd_half, x->samples);
  *out = x;
  return FX_OK;
}

FX_API void fx_free(fx *x)
{
  if (!x) return;
  if (x->gl) {
    const glr_funcs *f = &x->f;
    for (int i = 0; i < x->n_pool; i++) {
      if (x->pool[i].fbo) f->glDeleteFramebuffers(1, &x->pool[i].fbo);
      if (x->pool[i].id) f->glDeleteTextures(1, &x->pool[i].id);
    }
    for (int i = 0; i < x->n_progs; i++)
      if (x->progs[i].id) f->glDeleteProgram(x->progs[i].id);
    for (int i = 0; i < 4; i++)
      if (x->samplers[i]) f->glDeleteSamplers(1, &x->samplers[i]);
    if (x->vao) f->glDeleteVertexArrays(1, &x->vao);
    if (x->rnd.id) f->glDeleteTextures(1, &x->rnd.id);
    if (x->zdepth) f->glDeleteRenderbuffers(1, &x->zdepth);
  }
  FX_FREE(x);
}

FX_API fx_result fx_set_screen(fx *x, int width, int height, const unsigned tex[2], const unsigned fbo[2])
{
  if (!x || width < 1 || height < 1) return FX_ERR_ARGUMENT;
  x->sw = width;
  x->sh = height;
  for (int i = 0; i < 2; i++) {
    x->scr[i].w = width;
    x->scr[i].h = height;
    x->scr[i].fmt = FX_ARGB8888;
    x->scr[i].ext = 1;
    x->scr[i].refs = 1;
    x->scr[i].id = tex ? tex[i] : 0;
    x->scr[i].fbo = fbo ? fbo[i] : 0;
  }
  x->cur = 0;
  /* the pool's targets have the old size (a window that changed); they are all let go, the next effect makes the ones it needs */
  if (x->gl) {
    for (int i = 0; i < x->n_pool; i++) {
      if (x->pool[i].fbo) x->f.glDeleteFramebuffers(1, &x->pool[i].fbo);
      if (x->pool[i].id) x->f.glDeleteTextures(1, &x->pool[i].id);
    }
    if (x->zdepth) x->f.glDeleteRenderbuffers(1, &x->zdepth);
  }
  x->zdepth = x->zdepth_w = x->zdepth_h = 0;
  x->n_pool = 0;
  x->ztarget = x->zlow = NULL;
  x->oom = 0;
  return FX_OK;
}

FX_API unsigned fx_screen_fbo(const fx *x) { return x ? x->scr[x->cur].fbo : 0; }
FX_API unsigned fx_screen_tex(const fx *x) { return x ? x->scr[x->cur].id : 0; }

/* sRenderTargetManager_::Acquire: a free target of that size and format, or a new one */
static fx__tex *fx__acquire(fx *x, int w, int h, int fmt)
{
  fmt &= 0xff;
  for (int i = 0; i < x->n_pool; i++) {
    fx__tex *t = &x->pool[i];
    if (t->refs == 0 && t->w == w && t->h == h && t->fmt == fmt) {
      t->refs = 1;
      return t;
    }
  }
  if (x->n_pool >= FX__POOL || w < 1 || h < 1) {
    x->oom = 1;
    fx__seterr(x, "no render target left");
    return &x->dummy;
  }
  fx__tex *t = &x->pool[x->n_pool++];
  memset(t, 0, sizeof *t);
  t->w = w;
  t->h = h;
  t->fmt = fmt;
  t->refs = 1;
  return t;
}

static void fx__release(fx *x, fx__tex *t)
{
  (void)x;
  if (t && !t->ext && t != &x->dummy && t->refs > 0) t->refs--;
}

static void fx__addref(fx *x, fx__tex *t)
{
  if (t && !t->ext && t != &x->dummy) t->refs++;
}

static fx_texinfo fx__info(const fx *x, const fx__tex *t)
{
  fx_texinfo i;
  i.w = t ? t->w : 0;
  i.h = t ? t->h : 0;
  i.fmt = t ? t->fmt : 0;
  i.id = 0;
  if (t) {
    if (t == &x->scr[0])
      i.id = -1;
    else if (t == &x->scr[1])
      i.id = -2;
    else if (t == &x->rnd)
      i.id = -3;
    else if (t == &x->dummy)
      i.id = -4;
    else
      i.id = (int32_t)(t - x->pool);
  }
  return i;
}

/* ---- GL ---- */

static GLRenum fx__gl_internal(const fx *x, int fmt)
{
  switch (fmt) {
  case FX_ARGB8888: return GLR_RGBA8;
  case FX_ARGB32F: return x->use_f32 ? GLR_RGBA32F : GLR_RGBA16F;
  default: return GLR_RGBA16F;
  }
}

static GLRenum fx__gl_type(const fx *x, int fmt)
{
  switch (fmt) {
  case FX_ARGB8888: return GLR_UNSIGNED_BYTE;
  case FX_ARGB32F: return x->use_f32 ? GLR_FLOAT : GLR_HALF_FLOAT;
  default: return GLR_HALF_FLOAT;
  }
}

static int fx__gl_tex(fx *x, fx__tex *t)
{
  if (t->id) return 1;
  const glr_funcs *f = &x->f;
  f->glGenTextures(1, &t->id);
  f->glBindTexture(GLR_TEXTURE_2D, t->id);
  f->glTexParameteri(GLR_TEXTURE_2D, GLR_TEXTURE_MIN_FILTER, (GLRint)GLR_LINEAR);
  f->glTexParameteri(GLR_TEXTURE_2D, GLR_TEXTURE_MAG_FILTER, (GLRint)GLR_LINEAR);
  f->glTexParameteri(GLR_TEXTURE_2D, GLR_TEXTURE_MAX_LEVEL, 0);
  f->glTexImage2D(GLR_TEXTURE_2D, 0, (GLRint)fx__gl_internal(x, t->fmt), t->w, t->h, 0, GLR_RGBA, fx__gl_type(x, t->fmt), NULL);
  return 1;
}

static void fx__gl_rnd(fx *x)
{
  if (x->rnd.id) return;
  const glr_funcs *f = &x->f;
  f->glGenTextures(1, &x->rnd.id);
  f->glBindTexture(GLR_TEXTURE_2D, x->rnd.id);
  f->glTexParameteri(GLR_TEXTURE_2D, GLR_TEXTURE_MIN_FILTER, (GLRint)GLR_NEAREST);
  f->glTexParameteri(GLR_TEXTURE_2D, GLR_TEXTURE_MAG_FILTER, (GLRint)GLR_NEAREST);
  f->glTexParameteri(GLR_TEXTURE_2D, GLR_TEXTURE_MAX_LEVEL, 0);
  f->glPixelStorei(GLR_UNPACK_ALIGNMENT, 1);
  f->glTexImage2D(GLR_TEXTURE_2D, 0, (GLRint)GLR_RGBA16F, 4, 4, 0, GLR_RGBA, GLR_HALF_FLOAT, x->rnd_half);
}

static int fx__gl_fbo(fx *x, fx__tex *t, unsigned depth)
{
  if (t->fbo) return 1;
  const glr_funcs *f = &x->f;
  fx__gl_tex(x, t);
  f->glGenFramebuffers(1, &t->fbo);
  f->glBindFramebuffer(GLR_FRAMEBUFFER, t->fbo);
  f->glFramebufferTexture2D(GLR_FRAMEBUFFER, GLR_COLOR_ATTACHMENT0, GLR_TEXTURE_2D, t->id, 0);
  if (depth) f->glFramebufferRenderbuffer(GLR_FRAMEBUFFER, GLR_DEPTH_ATTACHMENT, GLR_RENDERBUFFER, depth);
  if (f->glCheckFramebufferStatus(GLR_FRAMEBUFFER) != GLR_FRAMEBUFFER_COMPLETE) {
    fx__seterr(x, "a render target of the effects is not complete");
    x->gl_err = 1;
    f->glBindFramebuffer(GLR_FRAMEBUFFER, 0);
    f->glDeleteFramebuffers(1, &t->fbo);
    t->fbo = 0;
    return 0;
  }
  return 1;
}

static int fx__gl_init(fx *x)
{
  if (x->vao) return 1;
  const glr_funcs *f = &x->f;
  f->glGenVertexArrays(1, &x->vao);
  f->glGenSamplers(4, x->samplers);
  for (int i = 0; i < 4; i++) {
    const GLRint filt = (i & 1) ? (GLRint)GLR_NEAREST : (GLRint)GLR_LINEAR; /* 0 linear clamp, 1 point clamp, 2 linear tile, 3 point tile */
    const GLRint wrap = (i >= 2) ? (GLRint)GLR_REPEAT : (GLRint)GLR_CLAMP_TO_EDGE;
    f->glSamplerParameteri(x->samplers[i], GLR_TEXTURE_MIN_FILTER, filt);
    f->glSamplerParameteri(x->samplers[i], GLR_TEXTURE_MAG_FILTER, filt);
    f->glSamplerParameteri(x->samplers[i], GLR_TEXTURE_WRAP_S, wrap);
    f->glSamplerParameteri(x->samplers[i], GLR_TEXTURE_WRAP_T, wrap);
  }
  return 1;
}

static fx__prog *fx__prog_get(fx *x, int mtrl, int variant)
{
  for (int i = 0; i < x->n_progs; i++)
    if (x->progs[i].mtrl == mtrl && x->progs[i].variant == variant) return x->progs[i].state == 1 ? &x->progs[i] : NULL;
  if (x->n_progs >= FX__PROGS) return NULL;
  fx__prog *p = &x->progs[x->n_progs++];
  memset(p, 0, sizeof *p);
  p->mtrl = mtrl;
  p->variant = variant;
  p->state = 2;
  char src[16384], log[512];
  if (fx_fragment_source(mtrl, variant, src, sizeof src) < 0) return NULL;
  p->id = glr_program_create(x->gl, fx__vs_src, src, log, sizeof log);
  if (!p->id) {
    fx__seterr(x, log);
    x->gl_err = 1;
    return NULL;
  }
  x->f.glUseProgram(p->id);
  p->loc_ps = x->f.glGetUniformLocation(p->id, "ps");
  p->loc_xt = x->f.glGetUniformLocation(p->id, "xt");
  for (int i = 0; i < 5; i++) {
    char nm[4] = { 's', (char)('0' + i), 0, 0 };
    const GLRint loc = x->f.glGetUniformLocation(p->id, nm);
    if (loc >= 0) x->f.glUniform1i(loc, i);
  }
  p->state = 1;
  return p;
}

/* which sampler each material's texture slots use: 0 linear clamp, 1 point clamp, 2 linear tile, 3 point tile (the sMTF_* flags of the original) */
static int fx__sampler_for(int mtrl, int variant, int unit)
{
  (void)variant;
  switch (mtrl) {
  case FX_M_COC: return 1;
  case FX_M_SSAO: return unit == 2 ? 3 : 0;
  case FX_M_SSAOFIN: return unit == 0 ? 1 : 0;
  case FX_M_BLOOMMASK: return unit == 1 ? 2 : 0;
  default: return 0;
  }
}

FX_API int fx_compile_all(fx *x, unsigned *linked)
{
  static const int counts[FX_M_COUNT] = { 1, 1, 2, 1, 5, 6, 3, 48, 3 };
  if (linked) *linked = 0;
  if (!x || !x->gl) return -1;
  fx__gl_init(x);
  int failed = 0;
  for (int m = 0; m < FX_M_COUNT; m++)
    for (int v = 0; v < counts[m]; v++) {
      const int variant = m == FX_M_SSAO ? ((v % 3) | ((v / 3) << 2)) : v; /* the permutations as the materials number them */
      if (fx__prog_get(x, m, variant)) {
        if (linked) (*linked)++;
      } else {
        failed++;
      }
    }
  return failed;
}

/* IppHelper2::DrawQuad: one full-screen quad of the material into `target` from the textures */
static void fx__draw(fx *x, fx__tex *target, int mtrl, int variant, fx__tex *const *tex, int n_tex, const float *ps, int n_ps)
{
  if (x->oom || !target) return;
  if (x->rec) {
    fx_draw d;
    memset(&d, 0, sizeof d);
    d.target = fx__info(x, target);
    d.mtrl = mtrl;
    d.variant = variant;
    d.n_tex = n_tex;
    for (int i = 0; i < n_tex && i < 5; i++) d.tex[i] = fx__info(x, tex[i]);
    d.n_ps = n_ps > FX_PS_MAX ? FX_PS_MAX : n_ps;
    memcpy(d.ps, ps, (size_t)d.n_ps * sizeof(float));
    x->rec(x->rec_user, &d);
  }
  if (!x->gl || x->gl_err) return;
  const glr_funcs *f = &x->f;
  fx__gl_init(x);
  fx__prog *p = fx__prog_get(x, mtrl, variant);
  if (!p) return;
  if (!fx__gl_fbo(x, target, 0)) return;
  for (int i = 0; i < n_tex; i++) {
    if (!tex[i]) continue;
    if (tex[i] == &x->rnd)
      fx__gl_rnd(x);
    else
      fx__gl_tex(x, tex[i]);
  }
  f->glBindFramebuffer(GLR_FRAMEBUFFER, target->fbo);
  f->glViewport(0, 0, target->w, target->h);
  f->glDisable(GLR_SCISSOR_TEST);
  f->glDisable(GLR_DEPTH_TEST);
  f->glDisable(GLR_BLEND);
  f->glDisable(GLR_CULL_FACE);
  f->glColorMask(1, 1, 1, 1);
  f->glDepthMask(0);
  f->glUseProgram(p->id);
  for (int i = 0; i < n_tex; i++) {
    if (!tex[i]) continue;
    f->glActiveTexture(GLR_TEXTURE0 + (GLRuint)i);
    f->glBindTexture(GLR_TEXTURE_2D, tex[i]->id);
    f->glBindSampler((GLRuint)i, x->samplers[fx__sampler_for(mtrl, variant, i)]);
  }
  if (p->loc_ps >= 0) f->glUniform4fv(p->loc_ps, fx__mtrl_regs(mtrl), ps);
  if (p->loc_xt >= 0) {
    const float xt[4] = { (float)target->w, (float)target->h, 0, 0 };
    f->glUniform4fv(p->loc_xt, 1, xt);
  }
  f->glBindVertexArray(x->vao);
  f->glDrawArrays(GLR_TRIANGLES, 0, 3);
  f->glDepthMask(1);
  if (glr_poll_error(x->gl)) x->gl_err = 1;
}

/* ---- IppHelper2 ---- */

static void fx__copy(fx *x, fx__tex *dest, fx__tex *src)
{
  const float ps[16] = { 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
  fx__tex *t[1] = { src };
  fx__draw(x, dest, FX_M_COPY, 0, t, 1, ps, 16);
}

/* BlurFirst releases src */
static void fx__blur_first(fx *x, fx__tex *dest, fx__tex *src, float radius, float amp, int alpha_weighted)
{
  float ps[48];
  fx_kernel16(radius, -2.5f, src->w, src->h, amp, ps);
  fx__tex *t[1] = { src };
  fx__draw(x, dest, FX_M_RECT16, alpha_weighted ? 1 : 0, t, 1, ps, 48);
  fx__release(x, src);
}

/* BlurLine releases src */
static void fx__blur_line(fx *x, fx__tex *dest, fx__tex *src, float rx, float ry, float amp)
{
  float ps[16];
  fx_line_consts(src->w, src->h, rx, ry, amp, ps);
  fx__tex *t[1] = { src };
  fx__draw(x, dest, FX_M_LINE9, 0, t, 1, ps, 16);
  fx__release(x, src);
}

static void fx__blur_next(fx *x, fx__tex *dest, fx__tex *src, float radius, float amp)
{
  fx__tex *mid = fx__acquire(x, src->w, src->h, src->fmt);
  const float a = sqrtf(amp);
  fx__blur_line(x, mid, src, radius, 0, a);
  fx__blur_line(x, dest, mid, 0, radius, a);
}

/* IppHelper2::Blur: releases src */
static void fx__blur(fx *x, fx__tex *dest, fx__tex *src, float radius, float amp)
{
  if (radius < 4.0f) {
    fx__blur_first(x, dest, src, radius, amp, 0);
    return;
  }
  fx__tex *mid1 = fx__acquire(x, src->w, src->h, src->fmt);
  const int w = src->w, h = src->h, fmt = src->fmt;
  fx__blur_first(x, mid1, src, 4, amp, 0);
  if (radius < 12.0f) {
    fx__blur_next(x, dest, mid1, radius - 4, 1);
    return;
  }
  fx__tex *mid2 = fx__acquire(x, w, h, fmt);
  fx__blur_next(x, mid2, mid1, 12 - 4, 1);
  if (radius < 60.0f) {
    fx__blur_next(x, dest, mid2, radius - 12, 1);
    return;
  }
  fx__tex *mid3 = fx__acquire(x, w, h, fmt);
  fx__blur_next(x, mid3, mid2, 60 - 12, 1);
  fx__blur_next(x, dest, mid3, radius - 60, 1);
}

/* ---- the screen, the control and the Z target ---- */

static fx__tex *fx__read_screen(fx *x) { return &x->scr[x->cur]; }
static fx__tex *fx__write_screen(fx *x) { return &x->scr[x->cur ^ 1]; }
static void fx__commit_screen(fx *x) { x->cur ^= 1; }

FX_API void fx_control_begin(fx *x)
{
  if (x) x->oom = 0; /* a frame that ran out of targets does not spoil the next */
}

FX_API void fx_control_end(fx *x)
{
  if (!x) return;
  if (x->ztarget) fx__release(x, x->ztarget);
  if (x->zlow) fx__release(x, x->zlow);
  x->ztarget = x->zlow = NULL;
}

FX_API int fx_ztarget_begin(fx *x)
{
  if (!x || x->sw < 1) return 0;
  int zw = x->sw, zh = x->sh;
  if (x->quality == 0) {
    zw = x->sw / 4;
    zh = x->sh / 4;
  } else if (x->quality == 1) {
    zw = x->sw / 2;
    zh = x->sh / 2;
  }
  if (x->ztarget) fx__release(x, x->ztarget);
  x->ztarget = fx__acquire(x, zw, zh, FX_ARGB16F);
  if (x->zlow) fx__release(x, x->zlow);
  x->zlow = NULL;
  if (x->oom) return 0;
  if (!x->gl) return 1;
  if (x->gl_err) return 0;
  const glr_funcs *f = &x->f;
  if (!x->zdepth || x->zdepth_w != (unsigned)zw || x->zdepth_h != (unsigned)zh) {
    /* the depth buffer of the Z target (sEnlargeZBufferRT): a new one for a new size; the target's framebuffer is made again with it */
    if (x->zdepth) f->glDeleteRenderbuffers(1, &x->zdepth);
    f->glGenRenderbuffers(1, &x->zdepth);
    f->glBindRenderbuffer(GLR_RENDERBUFFER, x->zdepth);
    f->glRenderbufferStorage(GLR_RENDERBUFFER, GLR_DEPTH_COMPONENT24, zw, zh);
    x->zdepth_w = (unsigned)zw;
    x->zdepth_h = (unsigned)zh;
    for (int i = 0; i < x->n_pool; i++)
      if (x->pool[i].fbo && x->pool[i].fmt == FX_ARGB16F && x->pool[i].w == zw && x->pool[i].h == zh) {
        f->glDeleteFramebuffers(1, &x->pool[i].fbo);
        x->pool[i].fbo = 0;
      }
  }
  if (!fx__gl_fbo(x, x->ztarget, x->zdepth)) return 0;
  f->glBindFramebuffer(GLR_FRAMEBUFFER, x->ztarget->fbo);
  f->glViewport(0, 0, zw, zh);
  f->glDisable(GLR_SCISSOR_TEST);
  f->glColorMask(1, 1, 1, 1);
  f->glDepthMask(1);
  f->glClearColor(1, 1, 1, 1);
  f->glClear(GLR_COLOR_BUFFER_BIT | GLR_DEPTH_BUFFER_BIT);
  return 1;
}

FX_API int fx_ztargets(const fx *x, fx_texinfo *z, fx_texinfo *low)
{
  if (!x) return 0;
  z->w = z->h = z->fmt = z->id = 0;
  low->w = low->h = low->fmt = low->id = 0;
  if (x->ztarget) *z = fx__info(x, x->ztarget);
  if (x->zlow) *low = fx__info(x, x->zlow);
  return x->ztarget != NULL;
}

FX_API void fx_ztarget_end(fx *x, int lowres)
{
  if (!x || !x->ztarget || !lowres) return;
  if (x->quality > 0) {
    x->zlow = fx__acquire(x, x->sw / 4, x->sh / 4, FX_ARGB16F);
    fx__copy(x, x->zlow, x->ztarget);
  } else {
    fx__addref(x, x->ztarget); /* just use the render target directly */
    x->zlow = x->ztarget;
  }
}

/* ---- the effects ---- */

/* RNBloom::Render */
FX_API int fx_bloom(fx *x, const fx_bloom_para *p)
{
  if (!x || !p || x->sw < 1) return 0;
  int divider = 2;
  if ((p->calc_mask_from_screen & 0xc) == 0x04) divider = 1;
  if ((p->calc_mask_from_screen & 0xc) == 0x08) divider = 4;
  if (p->use_zbuf && !x->ztarget) return 0; /* the original would read a null target */

  /* the permutation of the mask material (RNBloom::Init) */
  int mask_var = 0;
  if (p->calc_mask_from_screen & 1) mask_var |= 1;
  if (p->multiply_screen_col & 1) mask_var |= 2;
  if (p->use_zbuf & 1) mask_var |= 4;
  if (p->use_alpha & 1) mask_var |= 8;
  if ((p->pre_blur_mode & 3) == 1) mask_var |= 1 << 4;
  if ((p->pre_blur_mode & 3) == 2) mask_var |= 2 << 4;
  int comp_var = 0;
  switch (p->comp_formula) {
  default: comp_var = 0; break;
  case 1: comp_var = 1; break;
  case 2: comp_var = 2; break;
  }

  fx__tex *src = fx__read_screen(x);
  fx__tex *dest = fx__write_screen(x);
  fx__tex *mask = fx__acquire(x, src->w / divider, src->h / divider, FX_ARGB8888);
  fx__tex *blur = fx__acquire(x, src->w / divider, src->h / divider, FX_ARGB8888);

  float ps[32];
  memset(ps, 0, sizeof ps);
  float c4[4];
  fx_color(p->highlight_col, c4);
  memcpy(ps + 0, c4, sizeof c4);
  fx_color(p->mask_col, c4);
  if (p->calc_mask_from_screen & 2) {
    c4[0] = c4[0] * 2 - 1;
    c4[1] = c4[1] * 2 - 1;
    c4[2] = c4[2] * 2 - 1;
    c4[3] = c4[3] * 2 - 1;
  }
  memcpy(ps + 4, c4, sizeof c4);
  ps[8] = p->mask_amp / 3.0f;
  ps[9] = p->mask_bias;
  ps[12] = p->zbuf_amp;
  ps[13] = p->zbuf_bias;
  ps[16] = p->alpha_amp;
  ps[17] = p->alpha_bias;
  fx_color(p->gray_mask_col, c4);
  ps[20] = c4[0] * p->gray_mask_amp;
  ps[21] = c4[1] * p->gray_mask_amp;
  ps[22] = c4[2] * p->gray_mask_amp;
  ps[23] = c4[3] * p->gray_mask_amp;
  ps[23] = p->gray_mask_bias;
  ps[24] = p->blend_factor[0];
  ps[25] = p->blend_factor[1];
  ps[26] = p->blend_factor[2];
  ps[28] = p->pre_blur_size / (float)src->w;
  ps[29] = p->pre_blur_size / (float)src->h;

  fx__tex *tm[2] = { src, p->use_zbuf ? x->ztarget : NULL };
  fx__draw(x, mask, FX_M_BLOOMMASK, mask_var, tm, p->use_zbuf ? 2 : 1, ps, 32);

  fx__tex *d = mask;
  if (p->debug_show == 1) fx__copy(x, dest, mask);
  if (p->debug_show == 0 || p->debug_show == 2) {
    d = p->debug_show == 2 ? dest : blur;
    fx__addref(x, mask);
    fx__blur(x, d, mask, p->blur_radius * ((float)src->h / 1080.0f) * 2 / (float)divider, p->blur_amp);
    if (p->debug_show == 0) {
      float cs[8];
      fx_color(p->comp_bloom_col, c4);
      cs[4] = c4[0] * p->comp_bloom_amp;
      cs[5] = c4[1] * p->comp_bloom_amp;
      cs[6] = c4[2] * p->comp_bloom_amp;
      cs[7] = c4[3] * p->comp_bloom_amp;
      fx_color(p->comp_screen_col, c4);
      cs[0] = c4[0] * p->comp_screen_amp;
      cs[1] = c4[1] * p->comp_screen_amp;
      cs[2] = c4[2] * p->comp_screen_amp;
      cs[3] = c4[3] * p->comp_screen_amp;
      fx__tex *tc[2] = { src, blur };
      fx__draw(x, dest, FX_M_BLOOMCOMP, comp_var, tc, 2, cs, 8);
    }
  }
  fx__release(x, blur);
  fx__release(x, mask);
  fx__commit_screen(x);
  return 1;
}

/* RNSSAO::Render */
FX_API int fx_ssao(fx *x, const fx_ssao_para *p, const fx_view *v)
{
  if (!x || !p || !v || x->sw < 1 || !x->ztarget || !x->zlow) return 0;
  fx__tex *screen = fx__read_screen(x);
  const int sx = screen->w, sy = screen->h;
  fx__tex *ssao = fx__acquire(x, sx, sy, FX_ARGB8888);

  /* RNSSAO::Init: SampleLevel = min(Quality, ExpensiveIPPQuality) */
  int level = p->quality < x->quality ? p->quality : x->quality;
  if (level < 0) level = 0;
  if (level > 2) level = 2;
  const int main_var = level | (p->fog ? 4 : 0);

  float ps[FX_PS_MAX];
  memset(ps, 0, sizeof ps);
  ps[0] = v->zoom_x / 2.0f;
  ps[1] = -v->zoom_y / 2.0f;
  ps[2] = 1.0f;
  ps[4] = 2.0f / v->zoom_x;
  ps[5] = -2.0f / v->zoom_y;
  ps[6] = 1.0f;
  ps[4] *= v->clip_far;
  ps[5] *= v->clip_far;
  ps[6] *= v->clip_far;
  ps[8] = p->min_occlude;
  ps[9] = p->max_occlude;
  ps[10] = p->sample_radius;
  ps[11] = 0;
  ps[12] = 1.0f / (float)x->ztarget->w;
  ps[13] = 1.0f / (float)x->ztarget->h;
  ps[14] = 0;
  ps[15] = 0;
  ps[16] = p->fog_far;
  ps[17] = -1.0f / (p->fog_far - p->fog_near);
  ps[18] = p->intensity;
  ps[19] = p->fog_density;
  if (p->fog == 1) {
    ps[20] = ps[21] = ps[22] = ps[23] = 0;
  } else if (p->fog == 2) {
    const g_m34 *m = &v->view;
    const float cx = p->fog_center[0], cy = p->fog_center[1], cz = p->fog_center[2];
    ps[20] = cx * m->i.x + cy * m->j.x + cz * m->k.x + m->l.x;
    ps[21] = cx * m->i.y + cy * m->j.y + cz * m->k.y + m->l.y;
    ps[22] = cx * m->i.z + cy * m->j.z + cz * m->k.z + m->l.z;
    ps[23] = 1.0f;
  }
  for (int i = 0; i < 24; i++) memcpy(ps + 24 + i * 4, x->samples[i], 4 * sizeof(float));

  fx__tex *tm[3] = { x->zlow, x->ztarget, &x->rnd };
  fx__draw(x, ssao, FX_M_SSAO, main_var, tm, 3, ps, 120);

  fx__tex *dest = fx__write_screen(x);
  float fs[56];
  fx_kernel16(4.0f, -2.0f, sx, sy, 1.0f, fs);
  fs[48] = p->normal_threshold;
  fs[49] = 1.0f / (1.0f - p->normal_threshold);
  fs[50] = 1.0f - 1.0f / (1.0f - p->normal_threshold);
  fs[51] = 0.0f;
  fx_color(p->color, fs + 52);
  fx__tex *tf[2] = { screen, ssao };
  fx__draw(x, dest, FX_M_SSAOFIN, p->output, tf, 2, fs, 56);

  fx__release(x, ssao);
  fx__commit_screen(x);
  return 1;
}

/* RNDof2::Render */
FX_API int fx_dof2(fx *x, const fx_dof2_para *p, const fx_view *v)
{
  if (!x || !p || !v || x->sw < 1 || !x->ztarget || !x->zlow) return 0;
  fx__tex *screen = fx__read_screen(x);
  const int sx = screen->w, sy = screen->h;
  fx__tex *down4 = fx__acquire(x, sx / 4, sy / 4, FX_ARGB8888);
  fx__tex *down4blur = fx__acquire(x, sx / 4, sy / 4, FX_ARGB8888);
  fx__tex *depth4blur = fx__acquire(x, sx / 4, sy / 4, FX_ARGB32F);
  fx__tex *dest = fx__write_screen(x);

  float ps[16];
  memset(ps, 0, sizeof ps);
  ps[0] = v->proj_kz;
  ps[1] = v->proj_lz;
  ps[2] = p->focal_depth / v->clip_far;
  ps[3] = p->focus_range / v->clip_far;
  ps[4] = v->clip_far / p->unfocus_range;
  ps[8] = 0.5f / (float)sx;
  ps[9] = -1.5f / (float)sy;
  ps[10] = -1.5f / (float)sx;
  ps[11] = -0.5f / (float)sy;
  ps[12] = -0.5f / (float)sx;
  ps[13] = 1.5f / (float)sy;
  ps[14] = 1.5f / (float)sx;
  ps[15] = 0.5f / (float)sy;

  /* medium blur: circle of confusion pass */
  fx__tex *medblurin = fx__acquire(x, sx / 2, sy / 2, FX_ARGB8888);
  fx__tex *tc[2] = { screen, x->ztarget };
  fx__draw(x, medblurin, FX_M_COC, 0, tc, 2, ps, 16);

  /* medium blur: actual blur pass */
  fx__tex *medblur = fx__acquire(x, sx / 2, sy / 2, FX_ARGB8888);
  fx__blur_first(x, medblur, medblurin, p->medium_blur / 2.0f, 1.0f, 1);

  /* downsample, blur the downsampled image, blur the depth */
  fx__copy(x, down4, medblur);
  fx__blur_first(x, down4blur, down4, p->large_blur / 4.0f, 1.0f, 1);
  fx__addref(x, x->zlow);
  fx__blur_first(x, depth4blur, x->zlow, p->large_blur / 4.0f, 1.0f, 0);

  /* the depth of field */
  fx__tex *td[5] = { screen, medblur, down4blur, x->ztarget, depth4blur };
  fx__draw(x, dest, FX_M_DOF2, p->debug, td, 5, ps, 16);

  fx__release(x, down4blur);
  fx__release(x, medblur);
  fx__release(x, depth4blur);
  fx__commit_screen(x);
  return 1;
}

FX_API int fx_effect(fx *x, const frame_node *n, const g_viewport *view)
{
  if (!x || !n || !view) return 0;
  /* the effects work on the whole screen; a window of it is not made */
  if (view->target[0] != 0 || view->target[1] != 0 || view->target[2] != x->sw || view->target[3] != x->sh) return 0;
  fx_view v;
  fx_view_from_viewport(view, &v);
  switch (n->kind) {
  case FRAME_BLOOM: {
    fx_bloom_para p;
    return fx_bloom_from_node(n, &p) ? fx_bloom(x, &p) : 0;
  }
  case FRAME_SSAO: {
    fx_ssao_para p;
    return fx_ssao_from_node(n, &p) ? fx_ssao(x, &p, &v) : 0;
  }
  case FRAME_DOF2: {
    fx_dof2_para p;
    return fx_dof2_from_node(n, &p) ? fx_dof2(x, &p, &v) : 0;
  }
  default: return 0;
  }
}

#endif /* FX_IMPLEMENTATION_DONE */
#endif /* FX_IMPLEMENTATION */
