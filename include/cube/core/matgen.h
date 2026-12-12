/* matgen.h - the modular material system of the cube - single-header C99 library (stb style)

   The port of wz4_modmtrlsc.cpp (ShaderCreator: the fragment linker), wz4_modmtrl.cpp (ModMtrl::CreateShader, ModMtrlParaAssign,
   CachedModInfo, ModLightEnv::Calc, SkipPhase), wz4_modmtrlmod.cpp (the modules) and fr062_ops.ops (SphereSlicer), plus the code of the
   operators ModMaterial, Flat, Lambert, Phong, Tex2D, Tex2DSurround, Const, Diffuse, Alpha and Displace that turns a document into modules.

   WHAT IT DOES. A material is a list of modules (a light model, textures, a slicer, ...). For one light environment (which lights and which
   fog the environment switches on) and one render target (main picture, or the Z/normal pass) the original writes a pixel and a vertex shader
   as HLSL text from the fragments the modules emit, links the fragments in dependency order, gives every constant a slot of a float4 array
   ("para"), every varying a slot of the texcoord registers, and derives the vertex format from what the vertex shader asked for.

   TWO LANGUAGES. The original hands the HLSL to D3DCompile. Here the same generator writes, next to each HLSL fragment, the GLSL ES 3.00 text
   of that fragment (the modules emit both), and both texts are kept:
     * the HLSL is what the tests compare, character by character, with the HLSL of the original compiled as a Linux program (tools/oracle
       -shaders; tests/data/oracle_shaders.txt): all text, the parameter, input, bind and texture lists, and the vertex format;
     * the GLSL is what the renderer compiles. It is the same program: the same fragments in the same order with the same names; a prelude of
       macros (float3 -> vec3, lerp -> mix, saturate, ...) and a few helper functions (mul34, mulv44) keep most lines identical; only the lines
       that need a float literal, a constructor or a different call are written twice. Differences that the picture needs (the clip-space z
       range, the vertex attribute locations) are added by the skeleton, never by the fragments.

   SCOPE. Matrix mode "one" only (the production draws every mesh with one world matrix; instancing and skinning are not ported), no shadows and
   no spot lights (the production never switches them on: measured), and the modules the production's documents use: DirLight, PointLight,
   Flat, Lambert, Phong, Tex2D, Tex2DSurround, Const, ApplyTexture (Diffuse, Alpha), Displace, SphereSlicer, Fog, GroundFog, ClipPlanes. A
   document that wires another module class is refused with MG_ERR_UNSUPPORTED naming it; a light environment that asks for spot lights or
   shadows gives MG_ERR_UNSUPPORTED when the shader is made.

   DELIBERATE DIFFERENCES from the original (everything the original leaves undefined or fixes with a sVERIFY):
     * every count has a limit (fragments, registers, modules, textures) and a document that exceeds it is refused, never overrun;
     * allocation failure is reported (MG_ERR_OUT_OF_MEMORY) and leaves nothing behind;
     * the vertex shader's clip-space z is remapped from the D3D range (0..w) to the GL range (-w..w) by the skeleton; the varying "ss_pos"
       (which the Z/normal pass reads) keeps the D3D value.

   USAGE
     In exactly one translation unit:
         #define MATGEN_IMPLEMENTATION   (together with the implementations of what it includes: geom, bitmap, bitmap_ops, wz4, frame)
         #include <cube/core/matgen.h>

     mg_ctx *x;  mg_ctx_new(&x, doc, bopcache);
     mg_material *m;  mg_material_get(x, material_op, &m);
     mg_info info;  mg_info_make(m, &lightenv, env_index, render_target, &info);
     const mg_shader *s;  mg_shader_get(x, m, &info, &s);   // s->ps.glsl, s->vs.glsl, s->vs.paras, ...

   CONFIGURATION: MATGEN_STATIC, MG_MALLOC/MG_FREE (MG_MALLOC returns NULL on failure).

   LICENSE: BSD (the original code).
*/
#ifndef MATGEN_H_INCLUDED
#define MATGEN_H_INCLUDED

#include <cube/core/bitmap.h>
#include <cube/core/bitmap_ops.h>
#include <cube/core/frame.h>
#include <cube/core/geom.h>
#include <cube/core/wz4.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef MG_API
#ifdef MATGEN_STATIC
#define MG_API static
#else
#define MG_API extern
#endif
#endif

typedef enum mg_result {
  MG_OK = 0,
  MG_ERR_ARGUMENT,
  MG_ERR_OUT_OF_MEMORY,
  MG_ERR_FORMAT,      /* the document does not hold what the operator needs */
  MG_ERR_UNSUPPORTED, /* a module or a light setup the port does not have */
  MG_ERR_LIMIT,       /* a count the original does not check: too many fragments, registers, modules, textures */
  MG_ERR_TEXTURE      /* the texture of a Texture2D input could not be made */
} mg_result;

MG_API const char *mg_result_string(mg_result r);

/* ShaderCreator's SCT_ / SCB_ / SCS_ numbers (the tests print them as the oracle does) */
enum {
  MG_SCT_FLOAT = 1,
  MG_SCT_FLOAT2,
  MG_SCT_FLOAT3,
  MG_SCT_FLOAT4,
  MG_SCT_INT,
  MG_SCT_INT2,
  MG_SCT_INT3,
  MG_SCT_INT4,
  MG_SCT_UINT,
  MG_SCT_UINT2,
  MG_SCT_UINT3,
  MG_SCT_UINT4,
  MG_SCT_BOOL,
  MG_SCT_FLOAT3x4,
  MG_SCT_FLOAT4x3,
  MG_SCT_FLOAT4x4,
  MG_SCT_SKINNING,
  MG_SCT_FLOAT4A8,
  MG_SCT_FLOAT4A4,
  MG_SCT_MAX,
  MG_SCB_POS = 1,
  MG_SCB_POSVERT,
  MG_SCB_NORMAL,
  MG_SCB_TANGENT,
  MG_SCB_COLOR,
  MG_SCB_BLENDINDICES,
  MG_SCB_BLENDWEIGHT,
  MG_SCB_VPOS,
  MG_SCB_UV,
  MG_SCB_MAX,
  MG_SCB_TARGET,
  MG_SCB_VFACE,
  MG_SCB_SV_ISFRONTFACE,
  MG_SCS_VS = 1,
  MG_SCS_PS = 2
};

/* sRF_*: what a pass renders (frame.h's FRAME_TARGET_*) */
enum {
  MG_TARGET_MAIN = 1,
  MG_TARGET_ZONLY = 2,
  MG_TARGET_ZNORMAL = 3,
  MG_TARGET_WIRE = 4,
  MG_TARGET_DIST = 5,
  MG_TARGET_MASK = 7,
  MG_MATRIX_ONE = 8,
  MG_MATRIX_MASK = 0x38
};

enum { MG_MAX_LIGHT = 8, MG_MAX_T = 10, MG_MAX_TEX = 16, MG_PS_PARA = 32, MG_VS_PARA = 28, MG_MAX_FORMAT = 16 };

/* sMTRL_* flags of a ModMaterial (graphics.hpp) */
enum {
  MG_MTRL_ZREAD = 1,
  MG_MTRL_ZWRITE = 2,
  MG_MTRL_ZMASK = 3,
  MG_MTRL_CULLON = 0x10,
  MG_MTRL_CULLINV = 0x20,
  MG_MTRL_CULLMASK = 0x30,
  MG_MTRL_MSK_ALPHA = 0x100,
  MG_MTRL_MSK_RED = 0x200,
  MG_MTRL_MSK_GREEN = 0x400,
  MG_MTRL_MSK_BLUE = 0x800,
  MG_MTRL_NOZRENDER = 0x01000000
};

/* CachedModInfo: what of the light environment reaches the shader (a shader is made once for each different one) */
typedef struct mg_info {
  int32_t features, feature_flags;
  uint8_t light_env, matrix_mode, render_target, dir_light, point_light, spot_light, shadow, shadow_ord, shadow_rand, spot_inner, spot_falloff;
} mg_info;

/* the float4 register of a parameter that the shader reads; type is MG_SCT_*, index counts floats */
typedef struct mg_reg {
  const char *name;
  int32_t type, bind, index;
} mg_reg;
typedef struct mg_texref {
  const bmp_texture *tex;
  int32_t flags, slot;
} mg_texref;
/* ModMtrlParaAssign's copy loop: float `src` of the environment goes to float `dst` of the constant array */
typedef struct mg_copy {
  int32_t src, dst, count;
} mg_copy;

typedef struct mg_stage {
  char *hlsl, *glsl;
  int32_t n_paras, n_binds, n_inputs, n_texs, n_copy;
  int32_t para_size; /* float4 registers the shader declares ("para[%d]") */
  mg_reg *paras, *binds, *inputs;
  mg_texref *texs;
  mg_copy *copy;
} mg_stage;

typedef struct mg_shader {
  mg_info info;
  mg_stage ps, vs;
  uint32_t format[MG_MAX_FORMAT]; /* sVF_* descriptors, 0 terminated */
  int32_t n_varyings;             /* the texcoord registers between the stages */
  int32_t n_uniform_mats;         /* 1 when the vertex shader reads the world matrix (instmat) */
  void *block;
} mg_shader;

typedef struct mg_ctx mg_ctx;
typedef struct mg_material mg_material;

MG_API mg_result mg_ctx_new(mg_ctx **out, const wz4_doc *doc, bop_cache *bop);
/* the bitmap cache the context was made with (the drawer gets the textures of the render nodes from it) */
MG_API bop_cache *mg_ctx_bitmaps(const mg_ctx *x);
MG_API void mg_ctx_free(mg_ctx *x);
/* The text of the last failure (which operator, why). */
MG_API const char *mg_error(const mg_ctx *x);

/* ModMaterial and the modules below it, built once per operator. `op` is the ModMaterial operator (what mesh_cluster.mtrl points to). */
MG_API mg_result mg_material_get(mg_ctx *x, const wz4_op *op, mg_material **out);

MG_API const wz4_op *mg_material_op(const mg_material *m);
MG_API uint32_t mg_material_flags(const mg_material *m);       /* sMTRL_* */
MG_API uint32_t mg_material_blend_color(const mg_material *m); /* sMB_* source, operation and destination */
MG_API uint32_t mg_material_blend_alpha(const mg_material *m);
MG_API int mg_material_alpha_test(const mg_material *m, int *ref);
MG_API int mg_material_feature_flags(const mg_material *m);
MG_API int mg_material_module_count(const mg_material *m);
MG_API const char *mg_material_page_name(const mg_material *m);
MG_API int mg_material_page_x(const mg_material *m);
MG_API int mg_material_page_y(const mg_material *m);

/* CachedModInfo(renderflags, mtrl, lightenv) */
MG_API void mg_info_make(const mg_material *m, const frame_lightenv *env, int env_index, int render_flags, mg_info *out);
/* ModMtrl::SkipPhase */
MG_API int mg_skip_phase(const mg_material *m, int render_flags, int light_env, int shadows_for_light_env);

/* ModMtrl::FindShader: the shader for an info, made on first use (the pointer stays valid as long as the context) */
MG_API mg_result mg_shader_get(mg_ctx *x, mg_material *m, const mg_info *info, const mg_shader **out);

/* ---- the constants the shaders read (ModLightEnv, as the floats the copy loops index) ---- */

typedef struct mg_light {
  float col_front[4], col_middle[4], col_back[4], ws_pos[4], ws_dir[4];
  float range, inner, outer, falloff, sm_base_bias, sm_filter, sm_slope_bias, sm_base_bias_over_clip_far, sm_slope_bias_over_clip_far;
  float ws_pos_h[4], ws_dir_h[4]; /* the headlight's position and direction in camera space */
  int32_t mode;                   /* bit 7: a headlight */
} mg_light;

typedef struct mg_env {
  float fog_add, fog_mul, fog_density, pad0;
  float fog_color[4];
  float ground_fog_add, ground_fog_mul, ground_fog_density, pad1;
  float ground_fog_color[4];
  float ws_ground_fog_plane[4], cs_ground_fog_plane[4];
  float clip[4][4], cs_clip[4][4];
  float ambient[4];
  mg_light lights[MG_MAX_LIGHT];
  float color[8][4];
  float vector[8][4];
  float matrix[4][12]; /* float3x4: three rows of four, sMatrix34CM */
  float light_proj[MG_MAX_TEX][16];
  float light_mat_z[MG_MAX_TEX][4];
  float light_far_r[MG_MAX_TEX];
  float ws_ss[16]; /* world to screen: the rows of the sMatrix44 */
  float ws_cs[12]; /* world to camera: sMatrix34CM */
  float ws_campos[4];
  float clip_far_r;
  float random_disc[16];
  float z_slope_bias, z_base_bias_over_clip_far, z_proj_a, z_proj_b, shell_extrude;
  float cs_ws[12]; /* the camera matrix, rows i, j, k, l (the headlights use it) */
} mg_env;

/* ModLightEnv::Init + what the render nodes wrote (frame_lightenv) */
MG_API void mg_env_from_lightenv(mg_env *e, const frame_lightenv *le);
/* ModLightEnv::Calc(view): the matrices, the camera and the Z-shader constants of one viewport */
MG_API void mg_env_calc(mg_env *e, const g_viewport *view);
/* the constant array of one stage: float4 x st->para_size (zeroes what no parameter writes) */
MG_API void mg_stage_fill(const mg_stage *st, const mg_env *e, float *out);
/* the world matrix as the vertex shader's "instmat" wants it (sMatrix34CM: three rows of four) */
MG_API void mg_model_rows(const g_m34 *m, float out[12]);

/* HLSL -> the text the tests and the tools print: nothing but the Altona %f formatting of a float (the original's sFormatString) */
MG_API int mg_format_float(char *buf, size_t size, float v);

#ifdef __cplusplus
}
#endif
#endif /* MATGEN_H_INCLUDED */

#ifdef MATGEN_IMPLEMENTATION
#ifndef MATGEN_IMPLEMENTATION_DONE
#define MATGEN_IMPLEMENTATION_DONE

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef MG_MALLOC
#define MG_MALLOC(n) malloc(n)
#define MG_FREE(p)   free(p)
#endif

#include <cube/core/wz4_inputs.h>

MG_API const char *mg_result_string(mg_result r)
{
  switch (r) {
  case MG_OK: return "ok";
  case MG_ERR_ARGUMENT: return "bad argument";
  case MG_ERR_OUT_OF_MEMORY: return "out of memory";
  case MG_ERR_FORMAT: return "the document does not hold what the operator needs";
  case MG_ERR_UNSUPPORTED: return "not supported by the port";
  case MG_ERR_LIMIT: return "a limit was exceeded";
  case MG_ERR_TEXTURE: return "a texture could not be made";
  }
  return "?";
}

/* ======================================================================================================================================== */
/* Altona's %f: sFloatInfo::FloatToAscii (9 digits) and sFloatInfo::PrintF with the field 7 of sFormatStringBuffer::PrintFloat              */
/* ======================================================================================================================================== */

typedef struct mg__fi {
  char digits[20];
  int exponent, nan, negative, infinite;
} mg__fi;

static void mg__float_to_ascii(mg__fi *fi, uint32_t fu, int digits)
{
  int e2 = (int)((fu & 0x7f800000u) >> 23);
  uint32_t man = fu & 0x007fffffu;
  int e10 = 0, denormal = 0;
  const int shift = 28;
  fi->digits[0] = 0;
  fi->negative = (fu & 0x80000000u) ? 1 : 0;
  fi->nan = 0;
  fi->exponent = 0;
  fi->infinite = 0;
  if (e2 == 0) {
    if (man == 0) {
      for (int i = 0; i < digits; i++) fi->digits[i] = '0';
      fi->digits[digits] = 0;
      return;
    }
    denormal = 1;
  } else if (e2 == 255) {
    if (man == 0)
      fi->infinite = 1;
    else
      fi->nan = (int)man;
    return;
  }
  if (!denormal) man |= 0x00800000u;
  man = man << (shift - 23);
  man += 1u << (shift - 24);
  e2 = e2 - 127;
  while (e2 <= -10) {
    man = (uint32_t)(((uint64_t)man * (1000u * (1u << 6))) >> 16);
    e10 -= 3;
    e2 += 10;
    if (man < (1u << shift)) {
      man = man * 10;
      e10--;
    }
  }
  while (e2 <= -1) {
    if (man < (1u << (shift + 1))) {
      man *= 5;
      e10--;
    } else {
      man = man >> 1;
    }
    e2++;
  }
  while (e2 >= 10) {
    man = (uint32_t)((uint64_t)man * 1024u / 1000u);
    e10 += 3;
    e2 -= 10;
    if (man >= (10u << shift)) {
      man = man / 10;
      e10++;
    }
  }
  while (e2 >= 1) {
    if (man >= (5u << shift)) {
      man = man / 5;
      e10++;
    } else {
      man = man << 1;
    }
    e2--;
  }
  for (int i = 0; i < digits; i++) {
    fi->digits[i] = (char)('0' + (man >> shift));
    man = man & ((1u << shift) - 1);
    man = (man << 3) + (man << 1);
  }
  fi->digits[digits] = 0;
  fi->exponent = e10;
}

/* sFloatInfo::PrintE / PrintF into buf[size] (without the sign: the caller adds it); returns 0 when the text did not fit */
static int mg__fi_print(const mg__fi *fi, int fractions, char *buf, size_t size)
{
  if (size < 8) return 0;
  if (fi->infinite) return snprintf(buf, size, "+#inf") > 0;
  if (fi->nan) return snprintf(buf, size, "+#nan%d", fi->nan) > 0;
  if (fi->exponent > 50 || fi->exponent < -50) return snprintf(buf, size, "+%c.%se%d", fi->digits[0], fi->digits + 1, fi->exponent) > 0;
  char *s = buf, *e = buf + size - 1;
  int exp = fi->exponent + 1, dig = 0;
  char *sx = s;
  while (exp > 0 && fi->digits[dig] && s < e) {
    *s++ = fi->digits[dig++];
    exp--;
  }
  while (exp > 0 && s < e) {
    *s++ = '0';
    exp--;
  }
  if (fractions > 0 && s < e) {
    if (s == sx) *s++ = '0';
    if (s < e) {
      *s++ = '.';
      int frac = fractions;
      while (exp < 0 && s < e && frac > 0) {
        *s++ = '0';
        exp++;
        frac--;
      }
      while (frac > 0 && fi->digits[dig] && s < e) {
        *s++ = fi->digits[dig++];
        frac--;
      }
      if (frac == 0 && fi->digits[dig] >= '5') {
        int done = 0;
        for (char *d = s - 1; d >= sx; d--) {
          if (*d != '.') {
            *d = (char)(*d + 1);
            if (*d == '0' + 10)
              *d = '0';
            else {
              done = 1;
              break;
            }
          }
        }
        if (!done) {
          if (s >= e) return 0;
          for (char *d = s - 1; d >= sx; d--) d[1] = d[0];
          *sx = '1';
          s++;
        }
      }
      while (frac > 0 && s < e) {
        *s++ = '0';
        frac--;
      }
    }
  }
  if (s >= e) return 0;
  *s = 0;
  return 1;
}

MG_API int mg_format_float(char *buf, size_t size, float v)
{
  union {
    float f;
    uint32_t u;
  } c;
  c.f = v;
  mg__fi fi = { { 0 }, 0, 0, 0, 0 };
  mg__float_to_ascii(&fi, c.u, 9);
  const int sign = fi.negative;
  fi.negative = 0;
  int frac = 7 - 2 - fi.exponent - sign;
  if (frac < 0) frac = 0;
  if (frac > 5) frac = 5;
  char tmp[64];
  if (!mg__fi_print(&fi, frac, tmp, sizeof tmp)) {
    if (size) snprintf(buf, size, "###");
    return 0;
  }
  return snprintf(buf, size, "%s%s", sign ? "-" : "", tmp);
}

/* ======================================================================================================================================== */
/* A growing text and an arena for everything one shader creation owns                                                                       */
/* ======================================================================================================================================== */

typedef struct mg__buf {
  char *p;
  size_t n, cap;
} mg__buf;

typedef struct mg__block {
  struct mg__block *next;
  size_t used, size;
} mg__block;

typedef struct mg__arena {
  mg__block *head;
} mg__arena;

static void *mg__arena_alloc(mg__arena *a, size_t n)
{
  n = (n + 15u) & ~(size_t)15u;
  if (!a->head || a->head->size - a->head->used < n) {
    size_t sz = n + sizeof(mg__block) > 65536 ? n + sizeof(mg__block) : 65536;
    mg__block *b = (mg__block *)MG_MALLOC(sz);
    if (!b) return NULL;
    b->next = a->head;
    b->used = (sizeof(mg__block) + 15u) & ~(size_t)15u;
    b->size = sz;
    a->head = b;
    if (b->size - b->used < n) return NULL;
  }
  void *r = (char *)a->head + a->head->used;
  a->head->used += n;
  memset(r, 0, n);
  return r;
}

static void mg__arena_free(mg__arena *a)
{
  while (a->head) {
    mg__block *n = a->head->next;
    MG_FREE(a->head);
    a->head = n;
  }
}

/* MG_END_OF_PART_1 */
/* ======================================================================================================================================== */
/* ShaderCreator                                                                                                                             */
/* ======================================================================================================================================== */

#define MG__REGS  256
#define MG__FRAGS 1024
#define MG__DEPS  1024

typedef struct mg__reg {
  const char *name;
  int type, bind, index, temp;
} mg__reg;
typedef struct mg__rl {
  mg__reg *r;
  int n, cap;
} mg__rl;
typedef struct mg__texl {
  mg_texref *t;
  int n, cap;
} mg__texl;

typedef struct mg__assign {
  int alloc[64];
  int map_end, map_max, error;
  mg_copy loop[256];
  int n_loop;
} mg__assign;

typedef struct mg__frag mg__frag;
struct mg__frag {
  int kill;
  const char *comment, *hlsl, *glsl;
  mg__frag **dep;
  int n_dep, cap_dep;
};
typedef struct mg__value {
  const char *name;
  mg__frag *first;
  mg__frag **modify, **read;
  int n_modify, cap_modify, n_read, cap_read;
} mg__value;
typedef struct mg__fl {
  mg__frag **f;
  int n, cap;
  mg__value **v;
  int nv, capv;
} mg__fl;

typedef struct mg__module mg__module;

typedef struct mg__sc {
  mg__arena arena; /* everything of one creation that does not survive it */
  mg__arena *res;  /* what the result keeps: texts and lists */
  int oom;
  mg_result err;
  mg__rl para_reg, outputs, inputs, binds, paras, uniforms, reqs;
  mg__texl texs;
  mg__assign *assign, *assign_in;
  int next_temp;
  char temp_names[64][8];
  int shader_type, light_mask;
  const mg_material *mtrl;
  mg__buf th, tg; /* TB: the text of the fragment being written, in both languages */
  mg__fl fl[2];   /* [0] VS [1] PS */
  mg__fl *frags;
  mg__frag *frag;
} mg__sc;

static const char *const mg__types[MG_SCT_MAX] = { "???",
                                                   "float",
                                                   "float2",
                                                   "float3",
                                                   "float4",
                                                   "int",
                                                   "int2",
                                                   "int3",
                                                   "int4",
                                                   "int",
                                                   "int2",
                                                   "int3",
                                                   "int4",
                                                   "int",
                                                   "row_major float3x4",
                                                   "row_major float4x3",
                                                   "row_major float4x4",
                                                   "???",
                                                   "???",
                                                   "???" };
static const int mg__typesize[MG_SCT_MAX] = { 0, 1, 2, 3, 4, 1, 2, 3, 4, 1, 2, 3, 4, 1, 12, 12, 16, 4 * 74, 4 * 8, 4 * 4 };
static const char *const mg__binds[MG_SCB_SV_ISFRONTFACE + 1] = { "???",         "position", "position", "normal", "tangent", "color", "blendindices",
                                                                  "blendweight", "vpos",     "texcoord", "???",    "color",   "vface", "SV_IsFrontFace" };
static const char *const mg__swizzle[4][5] = {
  { "?", "x", "xy", "xyz", "xyzw" },
  { "?", "y", "yz", "yzw", "yzw?" },
  { "?", "z", "zw", "zw?", "zw??" },
  { "?", "w", "w?", "w??", "w???" },
};
static const char *const mg__typeswizzle[MG_SCT_MAX] = { NULL, "x", "xy", "xyz", "xyzw", "x", "xy", "xyz", "xyzw", "x", "xy", "xyz", "xyzw", "x" };

static void mg__fail(mg__sc *sc, mg_result r)
{
  if (r == MG_ERR_OUT_OF_MEMORY) sc->oom = 1;
  if (sc->err == MG_OK) sc->err = r;
}

static void *mg__alloc(mg__sc *sc, size_t n)
{
  void *p = mg__arena_alloc(&sc->arena, n);
  if (!p) mg__fail(sc, MG_ERR_OUT_OF_MEMORY);
  return p;
}
static void *mg__ralloc(mg__sc *sc, size_t n)
{
  void *p = mg__arena_alloc(sc->res, n);
  if (!p) mg__fail(sc, MG_ERR_OUT_OF_MEMORY);
  return p;
}

static const char *mg__strdup(mg__sc *sc, const char *s)
{
  const size_t n = strlen(s) + 1;
  char *d = (char *)mg__alloc(sc, n);
  if (d) memcpy(d, s, n);
  return d ? d : "";
}
static const char *mg__rstrdup(mg__sc *sc, const char *s)
{
  const size_t n = strlen(s) + 1;
  char *d = (char *)mg__ralloc(sc, n);
  if (d) memcpy(d, s, n);
  return d ? d : "";
}

/* grows an array of the arena; returns 0 when memory ran out or the limit is reached */
static int mg__grow(mg__sc *sc, void **arr, int n, int *cap, size_t esz, int limit)
{
  if (n < *cap) return 1;
  if (n >= limit) {
    mg__fail(sc, MG_ERR_LIMIT);
    return 0;
  }
  int nc = *cap ? *cap * 2 : 8;
  if (nc > limit) nc = limit;
  void *p = mg__alloc(sc, (size_t)nc * esz);
  if (!p) return 0;
  if (n) memcpy(p, *arr, (size_t)n * esz);
  *arr = p;
  *cap = nc;
  return 1;
}

static void mg__put(mg__sc *sc, mg__buf *b, const char *s, size_t n)
{
  if (sc->oom) return;
  if (b->n + n + 1 > b->cap) {
    size_t nc = b->cap ? b->cap * 2 : 4096;
    while (nc < b->n + n + 1) nc *= 2;
    char *p = (char *)MG_MALLOC(nc);
    if (!p) {
      mg__fail(sc, MG_ERR_OUT_OF_MEMORY);
      return;
    }
    if (b->n) memcpy(p, b->p, b->n);
    MG_FREE(b->p);
    b->p = p;
    b->cap = nc;
  }
  memcpy(b->p + b->n, s, n);
  b->n += n;
  b->p[b->n] = 0;
}
static void mg__puts(mg__sc *sc, mg__buf *b, const char *s) { mg__put(sc, b, s, strlen(s)); }

/* the verbs of the original's format strings: %s %d %c %f (the Altona float) and %%; in GLSL a %f is always a float literal */
static void mg__vfmt(mg__sc *sc, mg__buf *b, const char *fmt, va_list ap, int glsl)
{
  for (const char *f = fmt; *f; f++) {
    if (*f != '%') {
      size_t k = 0;
      while (f[k] && f[k] != '%') k++;
      mg__put(sc, b, f, k);
      f += k - 1;
      continue;
    }
    f++;
    char tmp[96];
    switch (*f) {
    case 's': mg__puts(sc, b, va_arg(ap, const char *)); break;
    case 'd':
      snprintf(tmp, sizeof tmp, "%d", va_arg(ap, int));
      mg__puts(sc, b, tmp);
      break;
    case 'c':
      tmp[0] = (char)va_arg(ap, int);
      mg__put(sc, b, tmp, 1);
      break;
    case 'f': {
      const float v = (float)va_arg(ap, double);
      mg_format_float(tmp, sizeof tmp, v);
      mg__puts(sc, b, tmp);
      if (glsl && !strchr(tmp, '.') && !strchr(tmp, 'e') && !strchr(tmp, '#')) mg__puts(sc, b, ".0");
      break;
    }
    case '%': mg__put(sc, b, "%", 1); break;
    default: mg__fail(sc, MG_ERR_ARGUMENT); return;
    }
  }
}

static void mg__H(mg__sc *sc, const char *fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  mg__vfmt(sc, &sc->th, fmt, ap, 0);
  va_end(ap);
}
static void mg__G(mg__sc *sc, const char *fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  mg__vfmt(sc, &sc->tg, fmt, ap, 1);
  va_end(ap);
}
/* the same line in both languages */
static void mg__B(mg__sc *sc, const char *fmt, ...)
{
  va_list ap, ap2;
  va_start(ap, fmt);
  va_copy(ap2, ap);
  mg__vfmt(sc, &sc->th, fmt, ap, 0);
  mg__vfmt(sc, &sc->tg, fmt, ap2, 1);
  va_end(ap2);
  va_end(ap);
}
/* sPoolF */
static const char *mg__pf(mg__sc *sc, const char *fmt, ...)
{
  mg__buf b = { NULL, 0, 0 };
  va_list ap;
  va_start(ap, fmt);
  mg__vfmt(sc, &b, fmt, ap, 0);
  va_end(ap);
  const char *r = mg__strdup(sc, b.p ? b.p : "");
  MG_FREE(b.p);
  return r;
}

static void mg__rl_init(mg__sc *sc, mg__rl *l, int cap)
{
  l->r = (mg__reg *)mg__alloc(sc, (size_t)cap * sizeof(mg__reg));
  l->n = 0;
  l->cap = l->r ? cap : 0;
}
static mg__reg *mg__rl_add(mg__sc *sc, mg__rl *l)
{
  if (l->n >= l->cap) {
    mg__fail(sc, MG_ERR_LIMIT);
    return NULL;
  }
  mg__reg *r = &l->r[l->n++];
  memset(r, 0, sizeof *r);
  return r;
}

/* ---- ModMtrlParaAssign ---- */

static void mg__assign_init(mg__assign *a, int max)
{
  memset(a, 0, sizeof *a);
  a->map_max = max;
}

static int mg__assign_add(mg__sc *sc, mg__assign *a, int count, int index)
{
  if (a->n_loop >= 256) {
    mg__fail(sc, MG_ERR_LIMIT);
    return 0;
  }
  mg_copy *p = &a->loop[a->n_loop++];
  p->src = index;
  p->count = count;
  if (count < 4) {
    for (int i = 0; i < a->map_end; i++) {
      if (a->alloc[i] + count == 4) {
        p->dst = i * 4 + a->alloc[i];
        a->alloc[i] += count;
        return p->dst;
      }
    }
    for (int i = 0; i < a->map_end; i++) {
      if (a->alloc[i] + count <= 4) {
        p->dst = i * 4 + a->alloc[i];
        a->alloc[i] += count;
        return p->dst;
      }
    }
  }
  const int rows = count > 4 ? (count + 3) / 4 : 1;
  if (a->map_end + rows > a->map_max) { /* the original flags the error and overwrites the last register; the shader is not valid either way */
    a->error = 1;
    mg__fail(sc, MG_ERR_LIMIT);
    return 0;
  }
  p->dst = a->map_end * 4;
  if (count > 4) {
    for (int i = 0; i < count; i += 4) a->alloc[a->map_end++] = 4;
  } else {
    a->alloc[a->map_end++] = count;
  }
  return p->dst;
}

/* ---- the fragment linker ---- */

static mg__value *mg__get_value(mg__sc *sc, const char *name)
{
  mg__fl *fl = sc->frags;
  for (int i = 0; i < fl->nv; i++)
    if (strcmp(fl->v[i]->name, name) == 0) return fl->v[i];
  if (!mg__grow(sc, (void **)&fl->v, fl->nv, &fl->capv, sizeof(mg__value *), MG__FRAGS)) return NULL;
  mg__value *v = (mg__value *)mg__alloc(sc, sizeof *v);
  if (!v) return NULL;
  v->name = mg__strdup(sc, name);
  fl->v[fl->nv++] = v;
  return v;
}

static void mg__frag_begin(mg__sc *sc, const char *comment)
{
  if (sc->frag) {
    mg__fail(sc, MG_ERR_FORMAT);
    return;
  }
  mg__frag *f = (mg__frag *)mg__alloc(sc, sizeof *f);
  sc->frag = f;
  if (f) f->comment = comment;
  sc->th.n = 0;
  sc->tg.n = 0;
  if (sc->th.p) sc->th.p[0] = 0;
  if (sc->tg.p) sc->tg.p[0] = 0;
}

static void mg__frag_end(mg__sc *sc)
{
  mg__frag *f = sc->frag;
  sc->frag = NULL;
  if (!f || sc->oom) return;
  f->hlsl = mg__strdup(sc, sc->th.p ? sc->th.p : "");
  f->glsl = mg__strdup(sc, sc->tg.p ? sc->tg.p : "");
  if (sc->oom) return;
  if (mg__grow(sc, (void **)&sc->frags->f, sc->frags->n, &sc->frags->cap, sizeof(mg__frag *), MG__FRAGS)) sc->frags->f[sc->frags->n++] = f;
  sc->th.n = 0;
  sc->tg.n = 0;
}

static void mg__frag_first(mg__sc *sc, const char *name)
{
  mg__value *v = mg__get_value(sc, name);
  if (!v || !sc->frag) return;
  if (v->first) {
    mg__fail(sc, MG_ERR_FORMAT); /* sVERIFY(v->First == 0) */
    return;
  }
  v->first = sc->frag;
}
static void mg__frag_modify(mg__sc *sc, const char *name)
{
  mg__value *v = mg__get_value(sc, name);
  if (!v || !sc->frag) return;
  if (mg__grow(sc, (void **)&v->modify, v->n_modify, &v->cap_modify, sizeof(mg__frag *), MG__DEPS)) v->modify[v->n_modify++] = sc->frag;
}
static void mg__frag_read(mg__sc *sc, const char *name)
{
  mg__value *v = mg__get_value(sc, name);
  if (!v || !sc->frag) return;
  if (mg__grow(sc, (void **)&v->read, v->n_read, &v->cap_read, sizeof(mg__frag *), MG__DEPS)) v->read[v->n_read++] = sc->frag;
}

static void mg__dep_add(mg__sc *sc, mg__frag *f, mg__frag *d)
{
  if (mg__grow(sc, (void **)&f->dep, f->n_dep, &f->cap_dep, sizeof(mg__frag *), MG__DEPS)) f->dep[f->n_dep++] = d;
}

static void mg__make_depend(mg__sc *sc)
{
  mg__fl *fl = sc->frags;
  for (int i = 0; i < fl->nv; i++) {
    mg__value *v = fl->v[i];
    mg__frag *fprev = v->first;
    for (int k = 0; k < v->n_modify; k++) {
      if (fprev) mg__dep_add(sc, v->modify[k], fprev);
      fprev = v->modify[k];
    }
    for (int k = 0; k < v->n_read; k++)
      if (fprev) mg__dep_add(sc, v->read[k], fprev);
  }
}

/* writes the fragments whose dependencies are all written, in list order, until none is left; 0 when the dependencies are circular */
static int mg__resolve_depend(mg__sc *sc, mg__buf *tbh, mg__buf *tbg)
{
  mg__fl *fl = sc->frags;
  for (int i = 0; i < fl->n; i++) fl->f[i]->kill = 0;
  int active = 1;
  const char *comment = NULL;
  while (active > 0 && !sc->oom) {
    int hits = 0;
    active = 0;
    for (int i = 0; i < fl->n; i++) {
      mg__frag *f = fl->f[i];
      if (f->kill) continue;
      active++;
      int w = 0;
      for (int k = 0; k < f->n_dep; k++)
        if (!f->dep[k]->kill) f->dep[w++] = f->dep[k];
      f->n_dep = w;
      if (f->n_dep == 0) {
        hits = 1;
        f->kill = 1;
        const int same = (f->comment == NULL && comment == NULL) || (f->comment && comment && strcmp(f->comment, comment) == 0);
        if (!same) {
          mg__puts(sc, tbh, "\n");
          mg__puts(sc, tbg, "\n");
          comment = f->comment;
          if (comment) {
            mg__puts(sc, tbh, "// ");
            mg__puts(sc, tbh, comment);
            mg__puts(sc, tbh, "\n\n");
            mg__puts(sc, tbg, "// ");
            mg__puts(sc, tbg, comment);
            mg__puts(sc, tbg, "\n\n");
          }
        }
        mg__puts(sc, tbh, f->hlsl);
        mg__puts(sc, tbg, f->glsl);
      }
    }
    if (hits == 0 && active > 0) return 0;
  }
  return 1;
}

/* ---- registers ---- */

static void mg__output(mg__sc *sc, const char *name, int type, int bind, int index)
{
  mg__reg *r = mg__rl_add(sc, &sc->outputs);
  if (!r) return;
  r->name = mg__strdup(sc, name);
  r->type = type;
  r->bind = bind;
  r->index = index;
}

static void mg__bind(mg__sc *sc, const char *name, int type, int bind, int index)
{
  if (sc->frag) mg__frag_read(sc, name);
  for (int i = 0; i < sc->binds.n; i++) {
    mg__reg *r = &sc->binds.r[i];
    if (strcmp(r->name, name) == 0) {
      if (type != r->type || bind != r->bind || index != r->index) mg__fail(sc, MG_ERR_FORMAT);
      return;
    }
  }
  mg__reg *r = mg__rl_add(sc, &sc->binds);
  if (!r) return;
  r->name = mg__strdup(sc, name);
  r->type = type;
  r->bind = bind;
  r->index = index;
}

static void mg__input_ps(mg__sc *sc, const char *name, int type, int modify)
{
  if (sc->frag) {
    if (modify)
      mg__frag_modify(sc, name);
    else
      mg__frag_read(sc, name);
  }
  for (int i = 0; i < sc->inputs.n; i++) {
    if (strcmp(sc->inputs.r[i].name, name) == 0) {
      if (type != sc->inputs.r[i].type) mg__fail(sc, MG_ERR_FORMAT);
      return;
    }
  }
  mg__reg *r = mg__rl_add(sc, &sc->inputs);
  if (!r) return;
  r->name = mg__strdup(sc, name);
  r->type = type;
  r->bind = MG_SCB_UV;
  r->index = mg__assign_add(sc, sc->assign_in, mg__typesize[type], 0);
}

static void mg__para(mg__sc *sc, const char *name)
{
  if (sc->frag) mg__frag_read(sc, name);
  for (int i = 0; i < sc->paras.n; i++)
    if (strcmp(sc->paras.r[i].name, name) == 0) return;
  const mg__reg *rr = NULL;
  for (int i = 0; i < sc->para_reg.n; i++)
    if (strcmp(sc->para_reg.r[i].name, name) == 0) {
      rr = &sc->para_reg.r[i];
      break;
    }
  if (!rr) {
    mg__fail(sc, MG_ERR_FORMAT); /* sVERIFY(rr) */
    return;
  }
  mg__reg *r = mg__rl_add(sc, &sc->paras);
  if (!r) return;
  r->name = rr->name;
  r->type = rr->type;
  r->index = mg__assign_add(sc, sc->assign, mg__typesize[r->type], rr->index);
}

static void mg__uniform(mg__sc *sc, const char *name, int type, int index)
{
  if (sc->frag) mg__frag_read(sc, name);
  mg__reg *r = mg__rl_add(sc, &sc->uniforms);
  if (!r) return;
  r->name = mg__strdup(sc, name);
  r->type = type;
  r->index = index;
}

static int mg__texture(mg__sc *sc, const bmp_texture *tex, int flags)
{
  for (int i = 0; i < sc->texs.n; i++)
    if (sc->texs.t[i].tex == tex && sc->texs.t[i].flags == flags) return sc->texs.t[i].slot;
  if (sc->texs.n >= sc->texs.cap) {
    mg__fail(sc, MG_ERR_LIMIT);
    return 0;
  }
  mg_texref *t = &sc->texs.t[sc->texs.n];
  t->tex = tex;
  t->flags = flags;
  t->slot = sc->texs.n++;
  return t->slot;
}

static void mg__require(mg__sc *sc, const char *name, int type)
{
  if (sc->frag) mg__frag_read(sc, name);
  for (int i = 0; i < sc->reqs.n; i++) {
    if (strcmp(sc->reqs.r[i].name, name) == 0) {
      if (type != sc->reqs.r[i].type) mg__fail(sc, MG_ERR_FORMAT);
      return;
    }
  }
  mg__reg *r = mg__rl_add(sc, &sc->reqs);
  if (!r) return;
  r->name = mg__strdup(sc, name);
  r->type = type;
  r->index = -1;
}

static int mg__requires(mg__sc *sc, const char *name, int *index)
{
  *index = -1;
  for (int i = 0; i < sc->reqs.n; i++)
    if (strcmp(sc->reqs.r[i].name, name) == 0) {
      *index = sc->reqs.r[i].index;
      return 1;
    }
  return 0;
}

static const char *mg__get_temp(mg__sc *sc)
{
  if (sc->next_temp >= 64) {
    mg__fail(sc, MG_ERR_LIMIT);
    return "temp63";
  }
  return sc->temp_names[sc->next_temp++];
}

static void mg__sort_binds(mg__sc *sc)
{
  mg__rl *b = &sc->binds;
  for (int i = 0; i < b->n; i++) b->r[i].temp = (b->r[i].bind << 16) + b->r[i].index;
  for (int i = 0; i < b->n - 1; i++)
    for (int j = i + 1; j < b->n; j++)
      if (b->r[i].temp > b->r[j].temp) {
        mg__reg t = b->r[i];
        b->r[i] = b->r[j];
        b->r[j] = t;
      }
}

/* the vertex attribute and varying locations of the GLSL skeleton */
static int mg__attrib_location(int bind, int index)
{
  switch (bind) {
  case MG_SCB_POSVERT: return 0;
  case MG_SCB_NORMAL: return 1;
  case MG_SCB_TANGENT: return 2;
  case MG_SCB_UV: return 3 + (index & 1);
  case MG_SCB_COLOR: return 5 + (index & 1);
  default: return 7;
  }
}

/* MG_END_OF_PART_2 */
/* ======================================================================================================================================== */
/* Modules (wz4_modmtrlmod.cpp, fr062_ops.ops)                                                                                               */
/* ======================================================================================================================================== */

enum { MG__MMP_PRE = 1, MG__MMP_LIGHT, MG__MMP_SHADOW, MG__MMP_SHADER, MG__MMP_POST, MG__MMP_TEXLD };
enum { MG__MMF_FOG = 1, MG__MMF_GROUNDFOG = 2, MG__MMF_CLIPPLANES = 4 };
enum {
  MG__MMFF_FOGISBLACK = 0x1,
  MG__MMFF_SHADOWCASTOFF = 0x2,
  MG__MMFF_AMBIENTOFF = 0x4,
  MG__MMFF_SWAPFOG = 0x8,
  MG__MMFF_EMISSIVESCREEN = 0x10,
  MG__MMFF_EMISSIVENORIM = 0x40,
  MG__MMFF_EMISSIVENOCENTER = 0x80,
  MG__MMFF_FOGALPHA = 0x100,
  MG__MMFF_SHADOWCASTTOALL = 0x200,
  MG__MMFF_NORMALI4 = 0x400,
  MG__MMFF_DOUBLESIDEDLIGHT = 0x800
};
enum {
  MG__K_DIRLIGHT = 1,
  MG__K_POINTLIGHT,
  MG__K_FLAT,
  MG__K_LAMBERT,
  MG__K_PHONG,
  MG__K_TEX2D,
  MG__K_SURROUND,
  MG__K_FOG,
  MG__K_GROUNDFOG,
  MG__K_CLIPPLANES,
  MG__K_CONST,
  MG__K_APPLY,
  MG__K_DISPLACE,
  MG__K_SLICER
};

struct mg__module {
  int kind, phase, shaders, temp;
  const char *name;
  /* lights, fog */
  int select, feature_flags, planes;
  /* Flat (rgb) and Const (rgba) */
  float color[4];
  /* Lambert, Phong */
  int light_flags, texture_flags, specularity_map, transparency_map;
  float specular, transpar;
  /* Tex2D, Tex2DSurround */
  int tflags, uv, transform, aux, space;
  float simple_scale;
  g_v3 scale, rot, trans, major_axis;
  const bmp_texture *texture;
  const char *var_name, *uv_name;
  int simple_case;
  /* Phong, ApplyTexture, Displace, SphereSlicer: the module whose Get() gives the texture */
  mg__module *tex;
  /* Const, Displace */
  int source;
  /* ApplyTexture, Displace */
  const char *dest, *swizzle;
  int op, input_remap;
  float bias, amount;
  /* SphereSlicer (ModShaderParaSphereSlicer) */
  float sphere[4][4], amp, sbias, texamp, clip_min, clip_max, col_min, col_max;
  int sflags;
  float scolor[3];
};

static const char *mg__get(mg__sc *sc, mg__module *m);

/* Tex2D(n, uv, swizzle, tex, sc): the texture read of the current stage, in both languages. Texture2D formats the shader reads as they are: the renderer
   expands I8 and A8 to RGBA8 on upload, so the sampler returns what Direct3D's L8 and A8 formats return. */
static void mg__tex_read(mg__sc *sc, int n, const char *uv, const char *swz, char *h, char *g, size_t size)
{
  if (sc->shader_type == MG_SCS_VS) {
    snprintf(h, size, "tex2Dlod(tex%d,float4((%s).xy,0,0)).%s", n, uv, swz);
    snprintf(g, size, "textureLod(vs_tex%d,(%s).xy,0.0).%s", n, uv, swz);
  } else {
    snprintf(h, size, "tex2D(tex%d,(%s).xy).%s", n, uv, swz);
    snprintf(g, size, "texture(ps_tex%d,(%s).xy).%s", n, uv, swz);
  }
}

struct mg_material {
  const wz4_op *op;
  uint32_t flags, blendc, blenda;
  int alpha_test, alpha_ref;
  uint32_t kill_light, kill_shadow;
  int32_t kill_features, feature_flags;
  const char *page_name;
  int page_x, page_y;
  mg__module **user;
  int n_user;
  mg_shader **shaders; /* the cache: one per CachedModInfo */
  int n_shaders, cap_shaders;
  mg_material *next;
};

/* ShaderCreator::DoubleSided */
static void mg__double_sided(mg__sc *sc, const char *name)
{
  if (sc->mtrl->feature_flags & MG__MMFF_DOUBLESIDEDLIGHT) {
    mg__bind(sc, "faceflag", MG_SCT_FLOAT, MG_SCB_VFACE, 0);
    mg__H(sc, "  if(faceflag<0) %s = -%s;\n", name, name);
    mg__G(sc, "  if(faceflag<0.0) %s = -%s;\n", name, name);
  }
}

/* --- lights --- */

static void mg__dirlight_ps(mg__sc *sc, mg__module *m)
{
  if (!m->select) return;
  mg__frag_begin(sc, m->name);
  mg__frag_modify(sc, "ws_lightdir");
  mg__frag_modify(sc, "lighti");
  for (int i = 0; i < MG_MAX_LIGHT; i++) {
    if (m->select & (1 << i)) {
      mg__para(sc, mg__pf(sc, "ws_LightDir%d", i));
      mg__B(sc, "  ws_lightdir[%d] = ws_LightDir%d;\n", i, i);
      mg__H(sc, "  lighti[%d] = 1;\n", i);
      mg__G(sc, "  lighti[%d] = 1.0;\n", i);
      sc->light_mask |= 1 << i;
    }
  }
  mg__frag_end(sc);
}

static void mg__pointlight_ps(mg__sc *sc, mg__module *m)
{
  if (!m->select) return;
  mg__frag_begin(sc, m->name);
  mg__input_ps(sc, "ws_pos", MG_SCT_FLOAT3, 0);
  mg__frag_modify(sc, "ws_lightdir");
  mg__frag_modify(sc, "lighti");
  mg__B(sc, "  { float3 delta; float r,dist;\n");
  for (int i = 0; i < MG_MAX_LIGHT; i++) {
    if (m->select & (1 << i)) {
      mg__para(sc, mg__pf(sc, "ws_LightPos%d", i));
      mg__para(sc, mg__pf(sc, "LightRange%d", i));
      mg__B(sc, "    delta = ws_LightPos%d-ws_pos;\n", i);
      mg__B(sc, "    r = rsqrt(dot(delta,delta));\n");
      mg__H(sc, "    dist = 1/(r*LightRange%d);\n", i);
      mg__G(sc, "    dist = 1.0/(r*LightRange%d);\n", i);
      mg__B(sc, "    ws_lightdir[%d] = r*delta;\n", i);
      mg__H(sc, "    lighti[%d] = saturate(1-dist);\n", i);
      mg__G(sc, "    lighti[%d] = saturate(1.0-dist);\n", i);
      sc->light_mask |= 1 << i;
    }
  }
  mg__B(sc, "  }\n");
  mg__frag_end(sc);
}

/* --- shading models --- */

static void mg__flat_ps(mg__sc *sc, mg__module *m)
{
  mg__frag_begin(sc, m->name);
  mg__B(sc, "  col_light += float3(%f,%f,%f);\n", (double)m->color[0], (double)m->color[1], (double)m->color[2]);
  mg__frag_modify(sc, "col_light");
  mg__frag_end(sc);
}

static void mg__lambert_ps(mg__sc *sc, mg__module *m)
{
  mg__frag_begin(sc, m->name);
  mg__para(sc, "Ambient");
  mg__frag_modify(sc, "col_light");
  mg__input_ps(sc, "ws_normal", MG_SCT_FLOAT3, 0);
  if (!(sc->mtrl->feature_flags & MG__MMFF_AMBIENTOFF)) mg__B(sc, "  col_light += Ambient;\n");
  if (sc->light_mask && m->light_flags) {
    mg__frag_read(sc, "ws_lightdir");
    mg__frag_read(sc, "lightshadow");
    mg__frag_read(sc, "lighti");
    mg__B(sc, "  { float l,li,ls;\n");
    mg__B(sc, "    float3 ws_normal_ds = ws_normal;\n");
    mg__double_sided(sc, "ws_normal_ds");
    for (int i = 0; i < MG_MAX_LIGHT; i++) {
      if (sc->light_mask & (1 << i)) {
        mg__para(sc, mg__pf(sc, "LightColFront%d", i));
        mg__para(sc, mg__pf(sc, "LightColMiddle%d", i));
        mg__para(sc, mg__pf(sc, "LightColBack%d", i));
        mg__B(sc, "    li = lighti[%d];\n", i);
        mg__B(sc, "    ls = lightshadow[%d];\n", i);
        mg__B(sc, "    l = (dot(ws_lightdir[%d],normalize(ws_normal_ds)));\n", i);
        if (m->light_flags & 1) mg__B(sc, "    col_light += saturate(l)*lerp(LightColBack%d,LightColFront%d,ls)*li;\n", i, i);
        if (m->light_flags & 2) {
          mg__H(sc, "    col_light += saturate(1-abs(l))*LightColMiddle%d*li;\n", i);
          mg__G(sc, "    col_light += saturate(1.0-abs(l))*LightColMiddle%d*li;\n", i);
        }
        if (m->light_flags & 4) mg__B(sc, "    col_light += saturate(-l)*LightColBack%d*li;\n", i);
      }
    }
    mg__B(sc, "  }\n");
  }
  mg__frag_end(sc);
}

static void mg__phong_ps(mg__sc *sc, mg__module *m)
{
  const char *texname = NULL;
  if (m->tex) texname = mg__get(sc, m->tex);
  mg__frag_begin(sc, m->name);
  mg__para(sc, "Ambient");
  mg__input_ps(sc, "ws_normal", MG_SCT_FLOAT3, 0);
  mg__frag_modify(sc, "col_light");
  if (!(sc->mtrl->feature_flags & MG__MMFF_AMBIENTOFF)) mg__B(sc, "  col_light += Ambient;\n");
  if (sc->light_mask && m->light_flags) {
    mg__input_ps(sc, "ws_eye", MG_SCT_FLOAT3, 0);
    mg__require(sc, "ws_normal", MG_SCT_FLOAT3);
    mg__frag_read(sc, "ws_lightdir");
    mg__frag_read(sc, "lighti");
    mg__frag_read(sc, "lightshadow");
    if (texname) mg__frag_read(sc, texname);
    mg__B(sc, "  { float l,s,li,ls; float3 refl;\n");
    mg__B(sc, "    float3 ws_normal_ds = ws_normal;\n");
    if (sc->mtrl->feature_flags & MG__MMFF_DOUBLESIDEDLIGHT) {
      mg__bind(sc, "faceflag", MG_SCT_FLOAT, MG_SCB_VFACE, 0);
      mg__H(sc, "  if(faceflag<0) ws_normal_ds = -ws_normal_ds;\n");
      mg__G(sc, "  if(faceflag<0.0) ws_normal_ds = -ws_normal_ds;\n");
    }
    const char *sw = "rgba";
    if (texname && (m->texture_flags & 1))
      mg__B(sc, "    float spec = %s.%c*%f;\n", texname, sw[m->specularity_map & 3], (double)m->specular);
    else
      mg__B(sc, "    float spec = %f;\n", (double)m->specular);
    if (texname && (m->texture_flags & 2))
      mg__B(sc, "    float tran = %s.%c*%f;\n", texname, sw[m->transparency_map & 3], (double)m->transpar);
    else
      mg__B(sc, "    float tran = %f;\n", (double)m->transpar);
    if (texname && (m->texture_flags & 4)) {
      mg__B(sc, "    float3 speccol = %s.xyz;\n", texname);
    } else {
      mg__H(sc, "    float3 speccol = 1;\n");
      mg__G(sc, "    float3 speccol = float3(1.0);\n");
    }
    for (int i = 0; i < MG_MAX_LIGHT; i++) {
      if (sc->light_mask & (1 << i)) {
        mg__para(sc, mg__pf(sc, "LightColFront%d", i));
        mg__para(sc, mg__pf(sc, "LightColMiddle%d", i));
        mg__para(sc, mg__pf(sc, "LightColBack%d", i));
        mg__B(sc, "    li = lighti[%d];\n", i);
        mg__B(sc, "    ls = lightshadow[%d];\n", i);
        if (m->light_flags & 7) mg__B(sc, "    l = (dot(ws_lightdir[%d],normalize(ws_normal_ds)));\n", i);
        if (m->light_flags & 1) mg__B(sc, "    col_light += saturate(l)*lerp(LightColBack%d,LightColFront%d,ls)*li;\n", i, i);
        if (m->light_flags & 2) {
          mg__H(sc, "    col_light += saturate(1-abs(l))*LightColMiddle%d*li;\n", i);
          mg__G(sc, "    col_light += saturate(1.0-abs(l))*LightColMiddle%d*li;\n", i);
        }
        if (m->light_flags & 4) mg__B(sc, "    col_light += saturate(-l)*LightColBack%d*li;\n", i);
        if (m->light_flags & 8) {
          mg__B(sc, "    refl = reflect(ws_lightdir[%d],normalize(ws_normal_ds));\n", i);
          mg__B(sc, "    s = saturate(dot(refl,-normalize(ws_eye)));\n");
          mg__B(sc, "    col_specular += (pow(s,spec)*li*ls*tran)*speccol;\n");
        }
      }
    }
    mg__B(sc, "  }\n");
  }
  mg__frag_end(sc);
}

/* --- textures --- */

static void mg__aux_lines(mg__sc *sc, const char *var, int aux, const char *indent)
{
  switch (aux) {
  case 1: mg__B(sc, "%s%s.xyz *= col_aux;\n", indent, var); break;
  case 2:
    mg__H(sc, "%s%s.xyz *= 1-col_aux;\n", indent, var);
    mg__G(sc, "%s%s.xyz *= 1.0-col_aux;\n", indent, var);
    break;
  case 3:
    mg__H(sc, "%s%s.xyz *= saturate(col_aux*2-1);\n", indent, var);
    mg__G(sc, "%s%s.xyz *= saturate(col_aux*2.0-1.0);\n", indent, var);
    break;
  case 4:
    mg__H(sc, "%s%s.xyz *= saturate(1-col_aux*2);\n", indent, var);
    mg__G(sc, "%s%s.xyz *= saturate(1.0-col_aux*2.0);\n", indent, var);
    break;
  default: break;
  }
}

static const char *mg__tex2d_get(mg__sc *sc, mg__module *m)
{
  if (m->var_name) return m->var_name;
  m->var_name = mg__get_temp(sc);
  if (m->uv == 0 && m->transform == 0) {
    m->uv_name = "uv0";
    m->simple_case = 1;
  } else if (m->uv == 1 && m->transform == 0) {
    m->uv_name = "uv1";
    m->simple_case = 1;
  } else {
    m->uv_name = mg__get_temp(sc);
    m->simple_case = 0;
  }
  mg__frag_begin(sc, m->name);
  const int ps = sc->shader_type == MG_SCS_PS;
  switch (m->uv) {
  case 7:
    if (ps)
      mg__input_ps(sc, "cs_normal", MG_SCT_FLOAT3, 0);
    else
      mg__require(sc, "cs_normal", MG_SCT_FLOAT3);
    mg__B(sc, "  float2 %s = normalize(cs_normal).xy*float2(0.5,-0.5)+0.5;\n", m->uv_name);
    break;
  case 8:
    if (ps) {
      mg__input_ps(sc, "cs_normal", MG_SCT_FLOAT3, 0);
      mg__input_ps(sc, "cs_eye", MG_SCT_FLOAT3, 0);
    } else {
      mg__require(sc, "cs_normal", MG_SCT_FLOAT3);
      mg__require(sc, "cs_eye", MG_SCT_FLOAT3);
    }
    mg__B(sc, "  float2 %s = reflect(normalize(cs_eye),normalize(cs_normal)).xy*float2(-0.5,0.5)+0.5;\n", m->uv_name);
    break;
  default:
    if (ps)
      mg__input_ps(sc, m->uv_name, MG_SCT_FLOAT2, 0);
    else
      mg__require(sc, m->uv_name, MG_SCT_FLOAT2);
    break;
  }
  const int slot = mg__texture(sc, m->texture, m->tflags);
  char h[160], g[160];
  mg__tex_read(sc, slot, m->uv_name, "xyzw", h, g, sizeof h);
  mg__H(sc, "  float4 %s = %s;\n", m->var_name, h);
  mg__G(sc, "  float4 %s = %s;\n", m->var_name, g);
  mg__aux_lines(sc, m->var_name, m->aux, "  ");
  mg__frag_first(sc, m->var_name);
  if (m->aux) mg__frag_read(sc, "col_aux");
  mg__frag_end(sc);
  return m->var_name;
}

static void mg__tex2d_vs(mg__sc *sc, mg__module *m)
{
  int index = -1;
  if (m->var_name && !m->simple_case && mg__requires(sc, m->uv_name, &index) && m->uv != 7 && m->uv != 8) {
    const char *temp = m->uv_name;
    if (index >= 0) temp = mg__get_temp(sc);
    int envi = 0;
    mg__frag_begin(sc, m->name);
    mg__frag_first(sc, temp);
    switch (m->uv) {
    case 0:
      mg__require(sc, "uv0", MG_SCT_FLOAT2);
      mg__H(sc, "  float4 %s = float4(uv0,0,1);\n", temp);
      mg__G(sc, "  float4 %s = float4(uv0,0.0,1.0);\n", temp);
      break;
    case 1:
      mg__require(sc, "uv1", MG_SCT_FLOAT2);
      mg__H(sc, "  float4 %s = float4(uv1,0,1);\n", temp);
      mg__G(sc, "  float4 %s = float4(uv1,0.0,1.0);\n", temp);
      break;
    case 2:
      mg__require(sc, "ms_pos", MG_SCT_FLOAT3);
      mg__H(sc, "  float4 %s = float4(ms_pos,1);\n", temp);
      mg__G(sc, "  float4 %s = float4(ms_pos,1.0);\n", temp);
      break;
    case 3:
      mg__require(sc, "ws_pos", MG_SCT_FLOAT3);
      mg__H(sc, "  float4 %s = float4(ws_pos,1);\n", temp);
      mg__G(sc, "  float4 %s = float4(ws_pos,1.0);\n", temp);
      break;
    case 4:
      mg__require(sc, "cs_pos", MG_SCT_FLOAT3);
      mg__H(sc, "  float4 %s = float4(cs_pos,1);\n", temp);
      mg__G(sc, "  float4 %s = float4(cs_pos,1.0);\n", temp);
      break;
    case 5:
      mg__require(sc, "ws_normal", MG_SCT_FLOAT3);
      mg__para(sc, "ws_cs");
      mg__H(sc, "  float4 %s = float4(mul(ws_cs,float4(normalize(ws_normal),0)),1);\n", temp);
      mg__G(sc, "  float4 %s = float4(mul34(ws_cs,float4(normalize(ws_normal),0.0)),1.0);\n", temp);
      envi = 1;
      break;
    case 6:
      mg__require(sc, "cs_reflect", MG_SCT_FLOAT3);
      mg__para(sc, "ws_cs");
      mg__H(sc, "  float4 %s = float4(-cs_reflect,1);\n", temp);
      mg__G(sc, "  float4 %s = float4(-cs_reflect,1.0);\n", temp);
      envi = 1;
      break;
    default: break;
    }
    if (m->transform == 1) {
      mg__B(sc, "  %s.xyz = %s.xyz*%f;\n", temp, temp, (double)m->simple_scale);
    } else if (m->transform == 2) {
      const g_m34 mat = g_srt_matrix(m->scale, m->rot, m->trans);
      mg__B(sc, "  %s.xy = float2(dot(%s.xyzw,float4(%f,%f,%f,%f)),\n", temp, temp, (double)mat.i.x, (double)mat.j.x, (double)mat.k.x, (double)mat.l.x);
      mg__B(sc, "                     dot(%s.xyzw,float4(%f,%f,%f,%f)));\n", temp, (double)mat.i.y, (double)mat.j.y, (double)mat.k.y, (double)mat.l.y);
    } else if (m->transform >= 3 && m->transform < 7) {
      const char *mat = mg__pf(sc, "Matrix%d", m->transform - 3);
      mg__para(sc, mat);
      mg__H(sc, "  %s.xy = mul(%s,%s.xyzw).xy;\n", temp, mat, temp);
      mg__G(sc, "  %s.xy = mul34(%s,%s.xyzw).xy;\n", temp, mat, temp);
    }
    if (envi) mg__B(sc, "  %s.xy = %s.xy*float2(0.5,-0.5)+0.5;\n", temp, temp);
    if (index >= 0) mg__B(sc, "  t%d.%s = %s.xy;\n", index / 4, mg__swizzle[index & 3][2], temp);
    mg__frag_end(sc);
  }
}

static const char *mg__surround_get(mg__sc *sc, mg__module *m)
{
  if (m->var_name && m->var_name[0]) return m->var_name;
  m->var_name = mg__get_temp(sc);
  const char *pos = "ws_pos", *norm = "ws_normal";
  if (sc->shader_type == MG_SCS_VS || (m->space & 15) == 1) {
    pos = "ms_pos";
    norm = "ms_normal";
  }
  if ((m->space & 15) == 2) {
    pos = "ms_posvert";
    norm = "ms_normalvert";
  }
  mg__frag_begin(sc, m->name);
  mg__frag_first(sc, m->var_name);
  if (m->aux) mg__frag_read(sc, "col_aux");
  if (sc->shader_type == MG_SCS_PS) {
    mg__input_ps(sc, norm, MG_SCT_FLOAT3, 0);
    mg__input_ps(sc, pos, MG_SCT_FLOAT3, 0);
  } else {
    mg__require(sc, norm, MG_SCT_FLOAT3);
  }
  mg__B(sc, "  float4 %s;\n", m->var_name);
  mg__B(sc, "  {\n");
  switch (m->transform) {
  case 0: mg__B(sc, "    float3 pos = %s;\n", pos); break;
  case 1: mg__B(sc, "    float3 pos = %s*%f;\n", pos, (double)m->simple_scale); break;
  case 2: {
    const g_m34 mat = g_srt_matrix(m->scale, m->rot, m->trans);
    mg__H(sc, "    float3 pos = float3(dot(float4(%s,1),float4(%f,%f,%f,%f)),\n", pos, (double)mat.i.x, (double)mat.j.x, (double)mat.k.x, (double)mat.l.x);
    mg__H(sc, "                        dot(float4(%s,1),float4(%f,%f,%f,%f)),\n", pos, (double)mat.i.y, (double)mat.j.y, (double)mat.k.y, (double)mat.l.y);
    mg__H(sc, "                        dot(float4(%s,1),float4(%f,%f,%f,%f)));\n", pos, (double)mat.i.z, (double)mat.j.z, (double)mat.k.z, (double)mat.l.z);
    mg__G(sc, "    float3 pos = float3(dot(float4(%s,1.0),float4(%f,%f,%f,%f)),\n", pos, (double)mat.i.x, (double)mat.j.x, (double)mat.k.x, (double)mat.l.x);
    mg__G(sc, "                        dot(float4(%s,1.0),float4(%f,%f,%f,%f)),\n", pos, (double)mat.i.y, (double)mat.j.y, (double)mat.k.y, (double)mat.l.y);
    mg__G(sc, "                        dot(float4(%s,1.0),float4(%f,%f,%f,%f)));\n", pos, (double)mat.i.z, (double)mat.j.z, (double)mat.k.z, (double)mat.l.z);
    break;
  }
  case 3:
  case 4:
  case 5:
  case 6: {
    mg__B(sc, "    float3 pos = %s;\n", pos);
    const char *mat = mg__pf(sc, "Matrix%d", m->transform - 3);
    mg__para(sc, mat);
    mg__H(sc, "    pos = mul(%s,float4(pos.xyz,1)).xyz;\n", mat);
    mg__G(sc, "    pos = mul34(%s,float4(pos.xyz,1.0));\n", mat);
    break;
  }
  default: break;
  }
  const int slot = mg__texture(sc, m->texture, m->tflags);
  const char *uvs[3] = { "pos.xy", "pos.yz", "pos.xz" }, *names[3] = { "_xy", "_yz", "_xz" };
  for (int i = 0; i < 3; i++) {
    char h[160], g[160];
    mg__tex_read(sc, slot, uvs[i], "xyzw", h, g, sizeof h);
    mg__H(sc, "    float4 %s = %s;\n", names[i], h);
    mg__G(sc, "    float4 %s = %s;\n", names[i], g);
  }
  mg__B(sc, "    float3 w = %s*%s;\n", norm, norm);
  if (m->space & 16) mg__B(sc, "     w = w * float3(%f,%f,%f);\n", (double)m->major_axis.x, (double)m->major_axis.y, (double)m->major_axis.z);
  mg__B(sc, "    w = w/(w.x+w.y+w.z);\n");
  mg__B(sc, "    %s = _xy*w.z + _yz*w.x + _xz*w.y;\n", m->var_name);
  mg__aux_lines(sc, m->var_name, m->aux, "    ");
  mg__B(sc, "  }\n");
  mg__frag_end(sc);
  return m->var_name;
}

static const char *mg__const_get(mg__sc *sc, mg__module *m)
{
  if (m->var_name) return m->var_name;
  m->var_name = mg__get_temp(sc);
  mg__frag_begin(sc, m->name);
  mg__frag_first(sc, m->var_name);
  switch (m->source) {
  case 0:
    mg__B(sc, "  float4 %s = float4(%f,%f,%f,%f);\n", m->var_name, (double)m->color[0], (double)m->color[1], (double)m->color[2], (double)m->color[3]);
    break;
  case 1:
  case 2:
  case 3:
  case 4:
  case 5:
  case 6:
  case 7:
  case 8:
    mg__para(sc, mg__pf(sc, "Color%d", m->source - 1));
    mg__H(sc, "  float4 %s = float4(Color%d,1);\n", m->var_name, m->source - 1);
    mg__G(sc, "  float4 %s = float4(Color%d,1.0);\n", m->var_name, m->source - 1);
    break;
  case 9:
    mg__input_ps(sc, "color0", MG_SCT_FLOAT4, 0);
    mg__B(sc, "  float4 %s = color0;\n", m->var_name);
    break;
  case 10:
    mg__input_ps(sc, "color1", MG_SCT_FLOAT4, 0);
    mg__B(sc, "  float4 %s = color1;\n", m->var_name);
    break;
  case 11:
    mg__input_ps(sc, "instplus", MG_SCT_FLOAT4, 0);
    mg__B(sc, "  float4 %s = instplus;\n", m->var_name);
    break;
  case 12:
    mg__input_ps(sc, "cs_pos_z", MG_SCT_FLOAT, 0);
    mg__H(sc, "  float4 %s = cs_pos_z;\n", m->var_name);
    mg__G(sc, "  float4 %s = float4(cs_pos_z);\n", m->var_name);
    break;
  case 13:
    mg__para(sc, "ShellExtrude");
    mg__H(sc, "  float4 %s = ShellExtrude;\n", m->var_name);
    mg__G(sc, "  float4 %s = float4(ShellExtrude);\n", m->var_name);
    break;
  default: break;
  }
  mg__frag_end(sc);
  return m->var_name;
}

static const char *mg__get(mg__sc *sc, mg__module *m)
{
  switch (m->kind) {
  case MG__K_TEX2D: return mg__tex2d_get(sc, m);
  case MG__K_SURROUND: return mg__surround_get(sc, m);
  case MG__K_CONST: return mg__const_get(sc, m);
  default: mg__fail(sc, MG_ERR_FORMAT); return "float4(1,1,1,1)";
  }
}

/* --- fog, clip planes --- */

static void mg__fog_ps(mg__sc *sc, mg__module *m)
{
  mg__frag_begin(sc, m->name);
  mg__frag_modify(sc, "col_fog");
  mg__frag_modify(sc, "fogfactor");
  mg__input_ps(sc, "cs_pos", MG_SCT_FLOAT3, 0);
  mg__para(sc, "FogAdd");
  mg__para(sc, "FogMul");
  mg__para(sc, "FogDensity");
  if ((m->feature_flags & MG__MMFF_FOGISBLACK) == 0) mg__para(sc, "FogColor");
  mg__B(sc, "  {\n");
  mg__B(sc, "    float fog = length(cs_pos);\n");
  mg__B(sc, "    fog = saturate((fog+FogAdd)*FogMul);\n");
  mg__H(sc, "    fog = 2*fog-fog*fog;\n");
  mg__G(sc, "    fog = 2.0*fog-fog*fog;\n");
  mg__B(sc, "    fog = fog*FogDensity;\n");
  mg__H(sc, "    if(fog+fogfactor>1) fog = 1-fogfactor;\n");
  mg__G(sc, "    if(fog+fogfactor>1.0) fog = 1.0-fogfactor;\n");
  mg__B(sc, "    fogfactor += fog;\n");
  if ((m->feature_flags & MG__MMFF_FOGISBLACK) == 0) mg__B(sc, "    col_fog += fog*FogColor;\n");
  mg__B(sc, "  }\n");
  mg__frag_end(sc);
}

static void mg__groundfog_ps(mg__sc *sc, mg__module *m)
{
  mg__frag_begin(sc, m->name);
  mg__frag_modify(sc, "col_fog");
  mg__frag_modify(sc, "fogfactor");
  mg__input_ps(sc, "cs_pos", MG_SCT_FLOAT3, 0);
  mg__para(sc, "GroundFogAdd");
  mg__para(sc, "GroundFogMul");
  mg__para(sc, "GroundFogDensity");
  if ((m->feature_flags & MG__MMFF_FOGISBLACK) == 0) mg__para(sc, "GroundFogColor");
  mg__para(sc, "cs_GroundFogPlane");
  mg__B(sc, "  {\n");
  mg__B(sc, "    float fog = length(cs_pos);\n");
  mg__B(sc, "    float d = dot(normalize(cs_pos),cs_GroundFogPlane.xyz);\n");
  mg__H(sc, "    if(d < 0)\n");
  mg__G(sc, "    if(d < 0.0)\n");
  mg__H(sc, "      fog = min(fog,-dot(float4(cs_pos,1),cs_GroundFogPlane)/-d);\n");
  mg__G(sc, "      fog = min(fog,-dot(float4(cs_pos,1.0),cs_GroundFogPlane)/-d);\n");
  mg__B(sc, "    else \n");
  mg__B(sc, "      fog = min(fog,cs_GroundFogPlane.w/-d);\n");
  mg__B(sc, "    fog = saturate((fog+GroundFogAdd)*GroundFogMul);\n");
  mg__H(sc, "    fog = 3*fog*fog-2*fog*fog*fog;\n");
  mg__G(sc, "    fog = 3.0*fog*fog-2.0*fog*fog*fog;\n");
  mg__B(sc, "    fog = fog*GroundFogDensity;\n");
  mg__H(sc, "    if(fog+fogfactor>1) fog = 1-fogfactor;\n");
  mg__G(sc, "    if(fog+fogfactor>1.0) fog = 1.0-fogfactor;\n");
  mg__B(sc, "    fogfactor += fog;\n");
  if ((m->feature_flags & MG__MMFF_FOGISBLACK) == 0) mg__B(sc, "    col_fog += fog*GroundFogColor;\n");
  mg__B(sc, "  }\n");
  mg__frag_end(sc);
}

static void mg__clipplanes_ps(mg__sc *sc, mg__module *m)
{
  if (!m->planes) return;
  mg__frag_begin(sc, m->name);
  mg__input_ps(sc, "cs_pos", MG_SCT_FLOAT3, 0);
  mg__B(sc, "  {\n");
  mg__H(sc, "    float4 clipdot = 1;\n");
  mg__G(sc, "    float4 clipdot = float4(1.0);\n");
  for (int i = 0; i < 4; i++) {
    if (m->planes & (1 << i)) {
      mg__para(sc, mg__pf(sc, "cs_Clip%d", i));
      mg__H(sc, "    clipdot.%c = dot(float4(cs_pos,1),cs_Clip%d);\n", "xyzw"[i], i);
      mg__G(sc, "    clipdot.%c = dot(float4(cs_pos,1.0),cs_Clip%d);\n", "xyzw"[i], i);
    }
  }
  mg__H(sc, "    clip(clipdot);\n");
  mg__G(sc, "    if(any(lessThan(clipdot,float4(0.0)))) discard;\n");
  mg__B(sc, "  }\n");
  mg__frag_end(sc);
}

/* --- ApplyTexture (Diffuse, Alpha), Displace, SphereSlicer --- */

static void mg__apply_ps(mg__sc *sc, mg__module *m)
{
  const char *tex = mg__get(sc, m->tex);
  mg__frag_begin(sc, m->name);
  mg__frag_modify(sc, m->dest);
  mg__frag_read(sc, tex);
  if (m->aux) mg__frag_read(sc, "col_aux");
  const char *aux_h = "1", *aux_g = "1.0";
  switch (m->aux) {
  case 1: aux_h = aux_g = "col_aux"; break;
  case 2:
    aux_h = "(1-col_aux)";
    aux_g = "(1.0-col_aux)";
    break;
  case 3:
    aux_h = "saturate(col_aux*2-1)";
    aux_g = "saturate(col_aux*2.0-1.0)";
    break;
  case 4:
    aux_h = "saturate(1-col_aux*2)";
    aux_g = "saturate(1.0-col_aux*2.0)";
    break;
  default: break;
  }
  /* InputRemap 1 (saturate(x*2-1)) is overwritten by the default case in the original, so it never takes effect */
  char in[96];
  snprintf(in, sizeof in, "%s.%s", tex, m->swizzle);
  const char *d = m->dest;
  switch (m->op) {
  default:
  case 0:
    mg__H(sc, "  %s += %s * %s;\n", d, in, aux_h);
    mg__G(sc, "  %s += %s * %s;\n", d, in, aux_g);
    break;
  case 1:
    mg__H(sc, "  %s = lerp(%s,%s*%s,%s);\n", d, d, d, in, aux_h);
    mg__G(sc, "  %s = lerp(%s,%s*%s,%s);\n", d, d, d, in, aux_g);
    break;
  case 2:
    mg__H(sc, "  %s -= %s * %s;\n", d, in, aux_h);
    mg__G(sc, "  %s -= %s * %s;\n", d, in, aux_g);
    break;
  case 3:
    mg__H(sc, "  %s = lerp(%s,%s*%s*2,%s);\n", d, d, d, in, aux_h);
    mg__G(sc, "  %s = lerp(%s,%s*%s*2.0,%s);\n", d, d, d, in, aux_g);
    break;
  case 4:
    mg__H(sc, "  %s = lerp(%s,%s*%s*4,%s);\n", d, d, d, in, aux_h);
    mg__G(sc, "  %s = lerp(%s,%s*%s*4.0,%s);\n", d, d, d, in, aux_g);
    break;
  case 5:
    mg__H(sc, "  %s += (1 - %s) * %s * %s;\n", d, d, in, aux_h);
    mg__G(sc, "  %s += (1.0 - %s) * %s * %s;\n", d, d, in, aux_g);
    break;
  case 6:
    mg__H(sc, "  %s = %s * %s;\n", d, in, aux_h);
    mg__G(sc, "  %s = float3(%s * %s);\n", d, in, aux_g);
    break;
  }
  mg__frag_end(sc);
}

static void mg__displace_vs(mg__sc *sc, mg__module *m)
{
  const char *temp = mg__get(sc, m->tex);
  mg__frag_begin(sc, m->name);
  if (m->source > 0) {
    mg__para(sc, mg__pf(sc, "Vector%d", m->source - 1));
    mg__B(sc, "  ms_pos += ms_normal * ((%s.%s+%f)*Vector%d.xyz);\n", temp, m->swizzle, (double)m->bias, m->source - 1);
  } else {
    mg__B(sc, "  ms_pos += ms_normal * ((%s.%s+%f)*%f);\n", temp, m->swizzle, (double)m->bias, (double)m->amount);
  }
  mg__require(sc, "ms_normal", MG_SCT_FLOAT3);
  mg__frag_modify(sc, "ms_pos");
  mg__frag_read(sc, temp);
  mg__frag_end(sc);
}

static void mg__slicer_ps(mg__sc *sc, mg__module *m)
{
  const char *texname = NULL;
  if (m->tex) texname = mg__get(sc, m->tex);
  mg__frag_begin(sc, m->name);
  mg__frag_modify(sc, "col_diffuse");
  mg__frag_modify(sc, "alpha");
  mg__input_ps(sc, "ws_pos", MG_SCT_FLOAT3, 0);
  if (texname) mg__frag_read(sc, texname);
  mg__B(sc, "  {\n");
  if (m->sflags & 4) {
    mg__para(sc, "Vector0");
    mg__para(sc, "Vector1");
    mg__para(sc, "Vector2");
    mg__para(sc, "Vector3");
    mg__para(sc, "Vector4");
    mg__para(sc, "Vector5");
    mg__para(sc, "Color0");
    mg__B(sc, "    float3 c0 = Vector0.xyz; float r0 = Vector0.w;\n");
    mg__B(sc, "    float3 c1 = Vector1.xyz; float r1 = Vector1.w;\n");
    mg__B(sc, "    float3 c2 = Vector2.xyz; float r2 = Vector2.w;\n");
    mg__B(sc, "    float3 c3 = Vector3.xyz; float r3 = Vector3.w;\n");
    mg__B(sc, "    float clipmin=Vector4.x,clipmax=Vector4.x+Vector4.y,colmin=Vector4.z,colmax=Vector4.z+Vector4.w;\n");
    mg__B(sc, "    float3 col=Color0;\n");
    mg__B(sc, "    float amp=Vector5.x,bias=Vector5.y,tamp=Vector5.z;\n");
  } else {
    for (int i = 0; i < 4; i++)
      mg__B(sc, "    float3 c%d = float3(%f,%f,%f); float r%d = %f;\n", i, (double)m->sphere[i][0], (double)m->sphere[i][1], (double)m->sphere[i][2], i,
            (double)m->sphere[i][3]);
    mg__B(sc, "    float clipmin=%f,clipmax=%f,colmin=%f,colmax=%f;\n", (double)m->clip_min, (double)m->clip_max, (double)m->col_min, (double)m->col_max);
    mg__B(sc, "    float3 col=float3(%f,%f,%f);\n", (double)m->scolor[0], (double)m->scolor[1], (double)m->scolor[2]);
    /* the original writes "float amp=%f; bias=%f; tamp=%f;": bias and tamp are never declared, so the HLSL does not compile (the branch is not used) */
    mg__H(sc, "    float amp=%f; bias=%f; tamp=%f;\n", (double)m->amp, (double)m->sbias, (double)m->texamp);
    mg__G(sc, "    float amp=%f, bias=%f, tamp=%f;\n", (double)m->amp, (double)m->sbias, (double)m->texamp);
  }
  mg__B(sc, "    float pot = r0/length(c0-ws_pos) +  r1/length(c1-ws_pos) +  r2/length(c2-ws_pos) +  r3/length(c3-ws_pos);\n");
  if (m->sflags & 8) {
    mg__H(sc, "    pot = 1/pot;\n");
    mg__G(sc, "    pot = 1.0/pot;\n");
  }
  mg__B(sc, "    pot = pot*amp+bias;\n");
  if (texname) mg__B(sc, "    pot += %s.x*tamp;\n", texname);
  switch (m->sflags & 3) {
  case 1: mg__B(sc, "    pot = sin(pot*%f);\n", (double)G_PI2F); break;
  case 2: mg__B(sc, "    pot = frac(pot);\n"); break;
  case 3: mg__B(sc, "    pot = saturate(sin(pot*%f));\n", (double)G_PI2F); break;
  default: break;
  }
  if (m->sflags & 32) {
    mg__H(sc, "    pot = 1-pot;\n");
    mg__G(sc, "    pot = 1.0-pot;\n");
  }
  if (m->sflags & 16)
    mg__B(sc, "    if(!((pot>colmin) && (pot<colmax)))\n");
  else
    mg__B(sc, "    if((pot>colmin) && (pot<colmax))\n");
  mg__B(sc, "    {\n");
  mg__B(sc, "      col_diffuse.xyz = col;\n");
  mg__H(sc, "      alpha = 1;\n");
  mg__G(sc, "      alpha = float3(1.0);\n");
  mg__B(sc, "    }\n");
  mg__B(sc, "    if((pot<clipmin) || (pot>clipmax))\n");
  mg__B(sc, "      discard;\n");
  mg__B(sc, "  }\n");
  mg__frag_end(sc);
}

/* MtrlModule::Start / VS / PS / Post (Post: none of the ported modules has one) */
static void mg__module_start(mg__sc *sc, mg__module *m)
{
  (void)sc;
  if (m->kind == MG__K_TEX2D || m->kind == MG__K_CONST)
    m->var_name = NULL;
  else if (m->kind == MG__K_SURROUND)
    m->var_name = "";
}

static void mg__module_ps(mg__sc *sc, mg__module *m)
{
  switch (m->kind) {
  case MG__K_DIRLIGHT: mg__dirlight_ps(sc, m); break;
  case MG__K_POINTLIGHT: mg__pointlight_ps(sc, m); break;
  case MG__K_FLAT: mg__flat_ps(sc, m); break;
  case MG__K_LAMBERT: mg__lambert_ps(sc, m); break;
  case MG__K_PHONG: mg__phong_ps(sc, m); break;
  case MG__K_FOG: mg__fog_ps(sc, m); break;
  case MG__K_GROUNDFOG: mg__groundfog_ps(sc, m); break;
  case MG__K_CLIPPLANES: mg__clipplanes_ps(sc, m); break;
  case MG__K_APPLY: mg__apply_ps(sc, m); break;
  case MG__K_SLICER: mg__slicer_ps(sc, m); break;
  default: break;
  }
}

static void mg__module_vs(mg__sc *sc, mg__module *m)
{
  switch (m->kind) {
  case MG__K_TEX2D: mg__tex2d_vs(sc, m); break;
  case MG__K_DISPLACE: mg__displace_vs(sc, m); break;
  default: break;
  }
}


/* ======================================================================================================================================== */
/* ShaderCreator::Compile: the skeleton around the fragments, in both languages                                                              */
/* ======================================================================================================================================== */

#define MG__GLSL_HEAD                                                                    \
  "#version 300 es\n"                                                                    \
  "precision highp float;\n"                                                             \
  "precision highp int;\n"                                                               \
  "precision highp sampler2D;\n"                                                         \
  "#define float1 float\n"                                                               \
  "#define float2 vec2\n"                                                                \
  "#define float3 vec3\n"                                                                \
  "#define float4 vec4\n"                                                                \
  "#define lerp mix\n"                                                                   \
  "#define frac fract\n"                                                                 \
  "#define rsqrt inversesqrt\n"                                                          \
  "#define ddx dFdx\n"                                                                   \
  "#define ddy dFdy\n"                                                                   \
  "#define saturate(x) clamp(x,0.0,1.0)\n"                                               \
  "vec3 mul34(vec4 m[3],vec4 v) { return vec3(dot(m[0],v),dot(m[1],v),dot(m[2],v)); }\n" \
  "vec4 mulv44(vec4 v,vec4 m[4]) { return m[0]*v.x+m[1]*v.y+m[2]*v.z+m[3]*v.w; }\n"

static mg_reg *mg__copy_regs(mg__sc *sc, const mg__rl *l)
{
  mg_reg *r = (mg_reg *)mg__ralloc(sc, (size_t)(l->n ? l->n : 1) * sizeof(mg_reg));
  if (!r) return NULL;
  for (int i = 0; i < l->n; i++) {
    r[i].name = mg__rstrdup(sc, l->r[i].name);
    r[i].type = l->r[i].type;
    r[i].bind = l->r[i].bind;
    r[i].index = l->r[i].index;
  }
  return r;
}

static void mg__compile(mg__sc *sc, mg_stage *st)
{
  mg__buf h = { NULL, 0, 0 }, g = { NULL, 0, 0 };
  const int ps = sc->shader_type == MG_SCS_PS;
  mg__fl *fl = sc->frags;
  (void)fl;
  mg__puts(sc, &g, MG__GLSL_HEAD);
  for (int i = 0; i < sc->texs.n; i++) {
    mg__buf *b = &h;
    char tmp[96];
    snprintf(tmp, sizeof tmp, "sampler2D tex%d : register(s%d);\n", i, i);
    mg__puts(sc, b, tmp);
    snprintf(tmp, sizeof tmp, "uniform sampler2D %s_tex%d;\n", ps ? "ps" : "vs", i);
    mg__puts(sc, &g, tmp);
  }
  mg__puts(sc, &h, "void main(\n");
  char tmp[192];
  if (sc->assign_in) {
    for (int i = 0; i < sc->assign_in->map_end; i++) {
      snprintf(tmp, sizeof tmp, "  in float4 t%d : texcoord%d,\n", i, i);
      mg__puts(sc, &h, tmp);
      if (ps) {
        snprintf(tmp, sizeof tmp, "in float4 t%d;\n", i);
        mg__puts(sc, &g, tmp);
      }
    }
  }
  for (int i = 0; i < sc->binds.n; i++) {
    const mg__reg *r = &sc->binds.r[i];
    snprintf(tmp, sizeof tmp, "  in %s %s : %s%d,\n", mg__types[r->type], r->name, mg__binds[r->bind], r->index);
    mg__puts(sc, &h, tmp);
    if (!ps) {
      snprintf(tmp, sizeof tmp, "layout(location=%d) in %s %s;\n", mg__attrib_location(r->bind, r->index), mg__types[r->type], r->name);
      mg__puts(sc, &g, tmp);
    }
  }
  for (int i = 0; i < sc->outputs.n; i++) {
    const mg__reg *r = &sc->outputs.r[i];
    snprintf(tmp, sizeof tmp, "  out %s %s : %s%d,\n", mg__types[r->type], r->name, mg__binds[r->bind], r->index);
    mg__puts(sc, &h, tmp);
    if (r->bind == MG_SCB_UV)
      snprintf(tmp, sizeof tmp, "out %s %s;\n", mg__types[r->type], r->name);
    else if (r->bind == MG_SCB_TARGET)
      snprintf(tmp, sizeof tmp, "layout(location=0) out %s %s;\n", mg__types[r->type], r->name);
    else
      tmp[0] = 0;
    mg__puts(sc, &g, tmp);
  }
  for (int i = 0; i < sc->uniforms.n; i++) {
    const mg__reg *r = &sc->uniforms.r[i];
    snprintf(tmp, sizeof tmp, "  uniform %s %s : register(c%d),\n", mg__types[r->type], r->name, r->index / 4);
    mg__puts(sc, &h, tmp);
    if (r->type == MG_SCT_FLOAT3x4) {
      snprintf(tmp, sizeof tmp, "uniform float4 %s[3];\n", r->name);
      mg__puts(sc, &g, tmp);
    } else {
      mg__fail(sc, MG_ERR_UNSUPPORTED);
    }
  }
  const int para_size = sc->assign->map_end > 1 ? sc->assign->map_end : 1;
  snprintf(tmp, sizeof tmp, "  uniform float4 para[%d] : register(c0)\n", para_size);
  mg__puts(sc, &h, tmp);
  /* the two stages have their own constant arrays and samplers: in one GL program the names must differ */
  snprintf(tmp, sizeof tmp, "uniform float4 %s_para[%d];\n#define para %s_para\n", ps ? "ps" : "vs", para_size, ps ? "ps" : "vs");
  mg__puts(sc, &g, tmp);
  mg__puts(sc, &h, ")\n{\n");
  mg__puts(sc, &g, "void main()\n{\n");
  if (!ps) mg__puts(sc, &g, "  float4 o_ss_pos;\n");
  for (int i = 0; i < sc->binds.n; i++)
    if (ps && sc->binds.r[i].bind == MG_SCB_VFACE) {
      snprintf(tmp, sizeof tmp, "  float %s = gl_FrontFacing ? 1.0 : -1.0;\n", sc->binds.r[i].name);
      mg__puts(sc, &g, tmp);
    }

  /* pre-segment: the varyings and the constants arrive as fragments, so the linker puts them before their users */
  if (sc->assign_in) {
    for (int i = 0; i < sc->inputs.n; i++) {
      const mg__reg *r = &sc->inputs.r[i];
      mg__frag_begin(sc, "inputs");
      if (r->type >= MG_SCT_FLOAT && r->type <= MG_SCT_BOOL)
        mg__B(sc, "  %s %s = t%d.%s;\n", mg__types[r->type], r->name, r->index / 4, mg__swizzle[r->index & 3][mg__typesize[r->type]]);
      else
        mg__fail(sc, MG_ERR_UNSUPPORTED);
      mg__frag_first(sc, r->name);
      mg__frag_end(sc);
    }
  }
  for (int i = 0; i < sc->paras.n; i++) {
    const mg__reg *r = &sc->paras.r[i];
    const int q = r->index / 4;
    mg__frag_begin(sc, "constants");
    switch (r->type) {
    case MG_SCT_FLOAT3x4:
      mg__H(sc, "  %s %s = float3x4(para[%d],para[%d],para[%d]);\n", mg__types[r->type], r->name, q, q + 1, q + 2);
      mg__G(sc, "  float4 %s[3] = float4[3](para[%d],para[%d],para[%d]);\n", r->name, q, q + 1, q + 2);
      break;
    case MG_SCT_FLOAT4x4:
      mg__H(sc, "  %s %s = float4x4(para[%d],para[%d],para[%d],para[%d]);\n", mg__types[r->type], r->name, q, q + 1, q + 2, q + 3);
      mg__G(sc, "  float4 %s[4] = float4[4](para[%d],para[%d],para[%d],para[%d]);\n", r->name, q, q + 1, q + 2, q + 3);
      break;
    case MG_SCT_FLOAT4A4:
      mg__H(sc, "  float4 %s[4] = { para[%d],para[%d],para[%d],para[%d] };\n", r->name, q, q + 1, q + 2, q + 3);
      mg__G(sc, "  float4 %s[4] = float4[4](para[%d],para[%d],para[%d],para[%d]);\n", r->name, q, q + 1, q + 2, q + 3);
      break;
    default:
      if (r->type >= MG_SCT_FLOAT && r->type <= MG_SCT_FLOAT4)
        mg__B(sc, "  %s %s = para[%d].%s;\n", mg__types[r->type], r->name, q, mg__swizzle[r->index & 3][mg__typesize[r->type]]);
      else
        mg__fail(sc, MG_ERR_UNSUPPORTED);
      break;
    }
    mg__frag_first(sc, r->name);
    mg__frag_end(sc);
  }

  mg__make_depend(sc);
  if (!mg__resolve_depend(sc, &h, &g)) mg__fail(sc, MG_ERR_FORMAT); /* circular dependency */
  mg__puts(sc, &h, "}\n");
  if (!ps) mg__puts(sc, &g, "  gl_Position = vec4(o_ss_pos.xy,2.0*o_ss_pos.z-o_ss_pos.w,o_ss_pos.w);\n");
  mg__puts(sc, &g, "}\n");

  if (!sc->oom) {
    st->hlsl = (char *)mg__rstrdup(sc, h.p ? h.p : "");
    st->glsl = (char *)mg__rstrdup(sc, g.p ? g.p : "");
    st->n_paras = sc->paras.n;
    st->n_binds = sc->binds.n;
    st->n_inputs = sc->inputs.n;
    st->n_texs = sc->texs.n;
    st->para_size = para_size;
    st->paras = mg__copy_regs(sc, &sc->paras);
    st->binds = mg__copy_regs(sc, &sc->binds);
    st->inputs = mg__copy_regs(sc, &sc->inputs);
    st->texs = (mg_texref *)mg__ralloc(sc, (size_t)(sc->texs.n ? sc->texs.n : 1) * sizeof(mg_texref));
    if (st->texs) memcpy(st->texs, sc->texs.t, (size_t)sc->texs.n * sizeof(mg_texref));
    st->n_copy = sc->assign->n_loop;
    st->copy = (mg_copy *)mg__ralloc(sc, (size_t)(sc->assign->n_loop ? sc->assign->n_loop : 1) * sizeof(mg_copy));
    if (st->copy) memcpy(st->copy, sc->assign->loop, (size_t)sc->assign->n_loop * sizeof(mg_copy));
  }
  MG_FREE(h.p);
  MG_FREE(g.p);
}

/* ShaderCreator::Init / Shift */
static void mg__sc_init(mg__sc *sc, mg__assign *ass, mg__assign *assi, int shader_type)
{
  sc->outputs.n = sc->inputs.n = sc->binds.n = sc->paras.n = sc->reqs.n = sc->uniforms.n = sc->texs.n = 0;
  sc->assign = ass;
  sc->assign_in = assi;
  sc->next_temp = 0;
  sc->shader_type = shader_type;
  sc->frags = &sc->fl[shader_type == MG_SCS_PS ? 1 : 0];
}

static void mg__sc_shift(mg__sc *sc, mg__assign *ass, mg__assign *assi, int shader_type)
{
  if (shader_type == 0) {
    sc->reqs.n = 0;
    for (int i = 0; i < sc->binds.n && sc->reqs.n < sc->reqs.cap; i++) sc->reqs.r[sc->reqs.n++] = sc->binds.r[i];
  } else {
    sc->reqs.n = 0;
    for (int i = 0; i < sc->inputs.n && sc->reqs.n < sc->reqs.cap; i++) sc->reqs.r[sc->reqs.n++] = sc->inputs.r[i];
  }
  sc->outputs.n = sc->inputs.n = sc->binds.n = sc->paras.n = sc->uniforms.n = sc->texs.n = 0;
  sc->assign = ass;
  sc->assign_in = assi;
  sc->shader_type = shader_type;
  sc->frags = &sc->fl[shader_type == MG_SCS_PS ? 1 : 0];
}

/* ModMtrlType_::Init: the names of everything a module may read and where ModLightEnv keeps it (in floats) */
#define MG__OFF(field) ((int)(offsetof(mg_env, field) / sizeof(float)))

static void mg__reg_para(mg__sc *sc, const char *name, int type, int offset)
{
  mg__reg *r = mg__rl_add(sc, &sc->para_reg);
  if (!r) return;
  r->name = name;
  r->type = type;
  r->index = offset;
}

static void mg__reg_all_paras(mg__sc *sc)
{
  mg__reg_para(sc, "FogMul", MG_SCT_FLOAT, MG__OFF(fog_mul));
  mg__reg_para(sc, "FogAdd", MG_SCT_FLOAT, MG__OFF(fog_add));
  mg__reg_para(sc, "FogDensity", MG_SCT_FLOAT, MG__OFF(fog_density));
  mg__reg_para(sc, "FogColor", MG_SCT_FLOAT3, MG__OFF(fog_color));
  mg__reg_para(sc, "GroundFogMul", MG_SCT_FLOAT, MG__OFF(ground_fog_mul));
  mg__reg_para(sc, "GroundFogAdd", MG_SCT_FLOAT, MG__OFF(ground_fog_add));
  mg__reg_para(sc, "GroundFogDensity", MG_SCT_FLOAT, MG__OFF(ground_fog_density));
  mg__reg_para(sc, "GroundFogColor", MG_SCT_FLOAT3, MG__OFF(ground_fog_color));
  mg__reg_para(sc, "ws_GroundFogPlane", MG_SCT_FLOAT4, MG__OFF(ws_ground_fog_plane));
  for (int i = 0; i < 4; i++) mg__reg_para(sc, mg__pf(sc, "Clip%d", i), MG_SCT_FLOAT4, MG__OFF(clip[0]) + i * 4);
  mg__reg_para(sc, "cs_GroundFogPlane", MG_SCT_FLOAT4, MG__OFF(cs_ground_fog_plane));
  for (int i = 0; i < 4; i++) mg__reg_para(sc, mg__pf(sc, "cs_Clip%d", i), MG_SCT_FLOAT4, MG__OFF(cs_clip[0]) + i * 4);
  mg__reg_para(sc, "Ambient", MG_SCT_FLOAT3, MG__OFF(ambient));
  for (int i = 0; i < MG_MAX_LIGHT; i++) {
    const int b = MG__OFF(lights) + i * (int)(sizeof(mg_light) / sizeof(float));
#define MG__LF(f) (b + (int)(offsetof(mg_light, f) / sizeof(float)))
    mg__reg_para(sc, mg__pf(sc, "LightColFront%d", i), MG_SCT_FLOAT3, MG__LF(col_front));
    mg__reg_para(sc, mg__pf(sc, "LightColMiddle%d", i), MG_SCT_FLOAT3, MG__LF(col_middle));
    mg__reg_para(sc, mg__pf(sc, "LightColBack%d", i), MG_SCT_FLOAT3, MG__LF(col_back));
    mg__reg_para(sc, mg__pf(sc, "ws_LightPos%d", i), MG_SCT_FLOAT3, MG__LF(ws_pos));
    mg__reg_para(sc, mg__pf(sc, "ws_LightDir%d", i), MG_SCT_FLOAT3, MG__LF(ws_dir));
    mg__reg_para(sc, mg__pf(sc, "LightRange%d", i), MG_SCT_FLOAT, MG__LF(range));
    mg__reg_para(sc, mg__pf(sc, "LightInner%d", i), MG_SCT_FLOAT, MG__LF(inner));
    mg__reg_para(sc, mg__pf(sc, "LightOuter%d", i), MG_SCT_FLOAT, MG__LF(outer));
    mg__reg_para(sc, mg__pf(sc, "LightFalloff%d", i), MG_SCT_FLOAT, MG__LF(falloff));
    mg__reg_para(sc, mg__pf(sc, "SM_BaseBias%d", i), MG_SCT_FLOAT, MG__LF(sm_base_bias));
    mg__reg_para(sc, mg__pf(sc, "SM_Filter%d", i), MG_SCT_FLOAT, MG__LF(sm_filter));
    mg__reg_para(sc, mg__pf(sc, "SM_SlopeBias%d", i), MG_SCT_FLOAT, MG__LF(sm_slope_bias));
    mg__reg_para(sc, mg__pf(sc, "SM_BaseBiasOverClipFar%d", i), MG_SCT_FLOAT, MG__LF(sm_base_bias_over_clip_far));
    mg__reg_para(sc, mg__pf(sc, "SM_SlopeBiasOverClipFar%d", i), MG_SCT_FLOAT, MG__LF(sm_slope_bias_over_clip_far));
#undef MG__LF
  }
  for (int i = 0; i < 8; i++) {
    mg__reg_para(sc, mg__pf(sc, "Color%d", i), MG_SCT_FLOAT3, MG__OFF(color[0]) + i * 4);
    mg__reg_para(sc, mg__pf(sc, "Vector%d", i), MG_SCT_FLOAT4, MG__OFF(vector[0]) + i * 4);
  }
  for (int i = 0; i < 4; i++) mg__reg_para(sc, mg__pf(sc, "Matrix%d", i), MG_SCT_FLOAT3x4, MG__OFF(matrix[0]) + i * 12);
  for (int i = 0; i < MG_MAX_TEX; i++) {
    mg__reg_para(sc, mg__pf(sc, "LightProj%d", i), MG_SCT_FLOAT4x4, MG__OFF(light_proj[0]) + i * 16);
    mg__reg_para(sc, mg__pf(sc, "LightMatZ%d", i), MG_SCT_FLOAT4, MG__OFF(light_mat_z[0]) + i * 4);
    mg__reg_para(sc, mg__pf(sc, "LightFarR%d", i), MG_SCT_FLOAT, MG__OFF(light_far_r[0]) + i);
  }
  mg__reg_para(sc, "ws_ss", MG_SCT_FLOAT4x4, MG__OFF(ws_ss));
  mg__reg_para(sc, "ws_cs", MG_SCT_FLOAT3x4, MG__OFF(ws_cs));
  mg__reg_para(sc, "ws_campos", MG_SCT_FLOAT3, MG__OFF(ws_campos));
  mg__reg_para(sc, "ClipFarR", MG_SCT_FLOAT, MG__OFF(clip_far_r));
  mg__reg_para(sc, "ZShaderSlopeBias", MG_SCT_FLOAT, MG__OFF(z_slope_bias));
  mg__reg_para(sc, "ZShaderBaseBiasOverClipFar", MG_SCT_FLOAT, MG__OFF(z_base_bias_over_clip_far));
  mg__reg_para(sc, "ZShaderProjA", MG_SCT_FLOAT, MG__OFF(z_proj_a));
  mg__reg_para(sc, "ZShaderProjB", MG_SCT_FLOAT, MG__OFF(z_proj_b));
  mg__reg_para(sc, "RandomDisc", MG_SCT_FLOAT4A4, MG__OFF(random_disc));
  mg__reg_para(sc, "ShellExtrude", MG_SCT_FLOAT, MG__OFF(shell_extrude));
}

/* ======================================================================================================================================== */
/* ModMtrl::CreateShader                                                                                                                     */
/* ======================================================================================================================================== */

#define MG__MAX_MODULES 192

static void mg__setup_frag(mg__sc *sc, const char *h, const char *g, const char *first1, const char *first2)
{
  mg__frag_begin(sc, "setup");
  mg__H(sc, "%s", h);
  mg__G(sc, "%s", g);
  mg__frag_first(sc, first1);
  if (first2) mg__frag_first(sc, first2);
  mg__frag_end(sc);
}

static mg_result mg__create_shader(const mg_material *mat, const mg_info *info, mg_shader **out)
{
  *out = NULL;
  if ((info->matrix_mode & MG_MATRIX_MASK) != MG_MATRIX_ONE) return MG_ERR_UNSUPPORTED;
  if (info->spot_light || info->shadow) return MG_ERR_UNSUPPORTED;
  const int target = info->render_target;
  if (target != MG_TARGET_MAIN && target != MG_TARGET_ZONLY && target != MG_TARGET_ZNORMAL && target != MG_TARGET_DIST) return MG_ERR_UNSUPPORTED;

  mg__sc sc;
  memset(&sc, 0, sizeof sc);
  mg__arena res = { NULL };
  sc.res = &res;
  sc.mtrl = mat;
  mg_shader *sh = (mg_shader *)mg__ralloc(&sc, sizeof *sh);
  mg__assign *pass = (mg__assign *)mg__alloc(&sc, sizeof(mg__assign));
  mg__assign *vass = (mg__assign *)mg__alloc(&sc, sizeof(mg__assign));
  mg__assign *iass = (mg__assign *)mg__alloc(&sc, sizeof(mg__assign));
  mg__rl_init(&sc, &sc.para_reg, MG__REGS);
  mg__rl_init(&sc, &sc.outputs, 16);
  mg__rl_init(&sc, &sc.inputs, 64);
  mg__rl_init(&sc, &sc.binds, 32);
  mg__rl_init(&sc, &sc.paras, 160);
  mg__rl_init(&sc, &sc.uniforms, 8);
  mg__rl_init(&sc, &sc.reqs, 96);
  sc.texs.t = (mg_texref *)mg__alloc(&sc, 32 * sizeof(mg_texref));
  sc.texs.cap = sc.texs.t ? 32 : 0;
  for (int i = 0; i < 64; i++) snprintf(sc.temp_names[i], sizeof sc.temp_names[i], "temp%02d", i);

  mg__module newm[8];
  mg__module *total[MG__MAX_MODULES];
  int n_total = 0;
  if (!sc.oom) {
    mg__reg_all_paras(&sc);
    memset(newm, 0, sizeof newm);
    int nn = 0;
    int idx_fog = -1;
    if (info->dir_light) {
      mg__module *m = &newm[nn++];
      m->kind = MG__K_DIRLIGHT;
      m->phase = MG__MMP_LIGHT;
      m->name = "dir light";
      m->select = info->dir_light;
      m->shaders = 2;
    }
    if (info->point_light) {
      mg__module *m = &newm[nn++];
      m->kind = MG__K_POINTLIGHT;
      m->phase = MG__MMP_LIGHT;
      m->name = "point light";
      m->select = info->point_light;
      m->shaders = 2;
    }
    if (info->features & MG__MMF_FOG) {
      mg__module *m = &newm[nn++];
      m->kind = MG__K_FOG;
      m->phase = MG__MMP_POST;
      m->name = "fog";
      m->feature_flags = info->feature_flags;
      m->shaders = 2;
      idx_fog = nn - 1;
    }
    if (info->features & MG__MMF_GROUNDFOG) {
      mg__module gm;
      memset(&gm, 0, sizeof gm);
      gm.kind = MG__K_GROUNDFOG;
      gm.phase = MG__MMP_POST;
      gm.name = "GroundFog";
      gm.feature_flags = info->feature_flags;
      gm.shaders = 2;
      if ((info->feature_flags & MG__MMFF_SWAPFOG) && idx_fog >= 0) { /* AddBefore(mod, count-1): in front of the last module */
        newm[nn] = newm[nn - 1];
        newm[nn - 1] = gm;
        nn++;
      } else {
        newm[nn++] = gm;
      }
    }
    if (info->features & MG__MMF_CLIPPLANES) {
      mg__module *m = &newm[nn++];
      m->kind = MG__K_CLIPPLANES;
      m->phase = MG__MMP_POST;
      m->name = "clip planes";
      m->planes = 15;
      m->shaders = 2;
    }
    if (mat->n_user + nn > MG__MAX_MODULES) {
      mg__fail(&sc, MG_ERR_LIMIT);
    } else {
      for (int i = 0; i < mat->n_user; i++) total[n_total++] = mat->user[i];
      for (int i = 0; i < nn; i++) total[n_total++] = &newm[i];
      for (int i = 0; i < n_total - 1; i++)
        for (int j = i + 1; j < n_total; j++)
          if (total[i]->phase > total[j]->phase) {
            mg__module *t = total[i];
            total[i] = total[j];
            total[j] = t;
          }
    }
  }

  if (sc.oom || sc.err != MG_OK || !sh || !pass || !vass || !iass) {
    mg_result r = sc.err != MG_OK ? sc.err : MG_ERR_OUT_OF_MEMORY;
    mg__arena_free(&sc.arena);
    mg__arena_free(&res);
    MG_FREE(sc.th.p);
    MG_FREE(sc.tg.p);
    return r;
  }

  int shadermask = 3;
  if (target == MG_TARGET_DIST || target == MG_TARGET_ZONLY || target == MG_TARGET_ZNORMAL) shadermask = 1;
  int index;

  /* pixel shader */
  mg__assign_init(pass, MG_PS_PARA);
  mg__assign_init(iass, MG_MAX_T);
  mg__sc_init(&sc, pass, iass, MG_SCS_PS);
  sc.light_mask = 0;
  for (int i = 0; i < n_total; i++) mg__module_start(&sc, total[i]);
  mg__output(&sc, "o_color", MG_SCT_FLOAT4, MG_SCB_TARGET, 0);
  mg__setup_frag(&sc, "  float3 col_light = 0;\n", "  float3 col_light = float3(0.0);\n", "col_light", NULL);
  mg__setup_frag(&sc, "  float3 col_diffuse = 1;\n", "  float3 col_diffuse = float3(1.0);\n", "col_diffuse", NULL);
  mg__setup_frag(&sc, "  float3 col_emissive = 0;\n", "  float3 col_emissive = float3(0.0);\n", "col_emissive", NULL);
  mg__setup_frag(&sc, "  float3 col_gloss = 1;\n", "  float3 col_gloss = float3(1.0);\n", "col_gloss", NULL);
  mg__setup_frag(&sc, "  float3 col_specular = 0;\n", "  float3 col_specular = float3(0.0);\n", "col_specular", NULL);
  mg__setup_frag(&sc, "  float3 col_aux = 0;\n", "  float3 col_aux = float3(0.0);\n", "col_aux", NULL);
  mg__setup_frag(&sc, "  float3 col_fog = 0;\n  float fogfactor = 0;\n", "  float3 col_fog = float3(0.0);\n  float fogfactor = 0.0;\n", "col_fog", "fogfactor");
  mg__setup_frag(&sc, "  float3 alpha = 1;\n", "  float3 alpha = float3(1.0);\n", "alpha", NULL);
  mg__setup_frag(&sc, "  float3 ws_lightdir[8];\n", "  float3 ws_lightdir[8];\n", "ws_lightdir", NULL);
  mg__setup_frag(&sc, "  float lighti[8];\n", "  float lighti[8];\n", "lighti", NULL);
  mg__setup_frag(&sc, "  float lightshadow[8] = { 1,1,1,1 ,1,1,1,1 };\n", "  float lightshadow[8] = float[8](1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0);\n",
                 "lightshadow", NULL);
  for (int i = 0; i < n_total; i++)
    if (total[i]->shaders & shadermask) mg__module_ps(&sc, total[i]);

  switch (target) {
  case MG_TARGET_MAIN:
  default:
    mg__frag_begin(&sc, "output");
    mg__B(&sc, "  o_color.xyz = col_specular*col_gloss + col_diffuse*col_light;\n");
    if (info->feature_flags & MG__MMFF_EMISSIVENORIM) {
      mg__input_ps(&sc, "cs_reflect_z", MG_SCT_FLOAT, 0);
      mg__H(&sc, "  if(cs_reflect_z>=0) col_emissive = 0;\n");
      mg__G(&sc, "  if(cs_reflect_z>=0.0) col_emissive = float3(0.0);\n");
    }
    if (info->feature_flags & MG__MMFF_EMISSIVENOCENTER) {
      mg__input_ps(&sc, "cs_reflect_z", MG_SCT_FLOAT, 0);
      mg__H(&sc, "  if(cs_reflect_z<=0) col_emissive = 0;\n");
      mg__G(&sc, "  if(cs_reflect_z<=0.0) col_emissive = float3(0.0);\n");
    }
    if (info->feature_flags & MG__MMFF_EMISSIVESCREEN)
      mg__B(&sc, "  o_color.xyz = (col_emissive + o_color.xyz) - (col_emissive * o_color.xyz);\n");
    else
      mg__B(&sc, "  o_color.xyz = col_emissive + o_color.xyz;\n");
    if (info->feature_flags & MG__MMFF_FOGISBLACK) {
      mg__H(&sc, "  o_color.xyz = o_color.xyz*(1-fogfactor);\n");
      mg__G(&sc, "  o_color.xyz = o_color.xyz*(1.0-fogfactor);\n");
    } else {
      mg__H(&sc, "  o_color.xyz = o_color.xyz*(1-fogfactor) + col_fog;\n");
      mg__G(&sc, "  o_color.xyz = o_color.xyz*(1.0-fogfactor) + col_fog;\n");
    }
    if (info->feature_flags & MG__MMFF_FOGALPHA) {
      mg__H(&sc, "  o_color.w = alpha.r*(1-fogfactor);\n");
      mg__G(&sc, "  o_color.w = alpha.r*(1.0-fogfactor);\n");
    } else {
      mg__B(&sc, "  o_color.w = alpha.r;\n");
    }
    mg__frag_read(&sc, "col_emissive");
    mg__frag_read(&sc, "col_specular");
    mg__frag_read(&sc, "col_gloss");
    mg__frag_read(&sc, "col_diffuse");
    mg__frag_read(&sc, "col_light");
    mg__frag_read(&sc, "col_fog");
    mg__frag_read(&sc, "fogfactor");
    mg__frag_read(&sc, "alpha");
    mg__frag_first(&sc, "o_color");
    mg__frag_end(&sc);
    break;
  case MG_TARGET_DIST:
    mg__frag_begin(&sc, "output");
    mg__frag_first(&sc, "o_color");
    mg__input_ps(&sc, "cs_pos_z", MG_SCT_FLOAT, 0);
    mg__input_ps(&sc, "ws_pos", MG_SCT_FLOAT3, 0);
    mg__input_ps(&sc, "ws_campos", MG_SCT_FLOAT3, 0);
    mg__para(&sc, "ClipFarR");
    mg__para(&sc, "ZShaderSlopeBias");
    mg__para(&sc, "ZShaderBaseBiasOverClipFar");
    mg__B(&sc, "  float bias = ZShaderBaseBiasOverClipFar + ZShaderSlopeBias*(abs(ddx(cs_pos_z))+abs(ddy(cs_pos_z)));\n");
    mg__H(&sc, "  o_color.xyzw = length(ws_pos-ws_campos)*ClipFarR + bias;\n");
    mg__G(&sc, "  o_color.xyzw = float4(length(ws_pos-ws_campos)*ClipFarR + bias);\n");
    mg__frag_end(&sc);
    break;
  case MG_TARGET_ZONLY:
    mg__frag_begin(&sc, "output");
    mg__frag_first(&sc, "o_color");
    mg__input_ps(&sc, "cs_pos_z", MG_SCT_FLOAT, 0);
    mg__para(&sc, "ZShaderSlopeBias");
    mg__para(&sc, "ZShaderBaseBiasOverClipFar");
    mg__B(&sc, "  float bias = ZShaderBaseBiasOverClipFar + ZShaderSlopeBias*(abs(ddx(cs_pos_z))+abs(ddy(cs_pos_z)));\n");
    mg__H(&sc, "  o_color.xyzw = cs_pos_z+bias;\n");
    mg__G(&sc, "  o_color.xyzw = float4(cs_pos_z+bias);\n");
    mg__frag_end(&sc);
    break;
  case MG_TARGET_ZNORMAL:
    mg__frag_begin(&sc, "output");
    mg__frag_first(&sc, "o_color");
    mg__input_ps(&sc, "ss_pos", MG_SCT_FLOAT4, 0);
    mg__input_ps(&sc, "cs_normal", MG_SCT_FLOAT3, 0);
    mg__para(&sc, "ZShaderProjA");
    mg__para(&sc, "ZShaderProjB");
    mg__B(&sc, "  o_color.yzw = normalize(cs_normal.xyz);\n");
    mg__B(&sc, "  o_color.x = ZShaderProjB/(ss_pos.z/ss_pos.w-ZShaderProjA);\n");
    mg__frag_end(&sc);
    break;
  }
  mg__compile(&sc, &sh->ps);

  /* vertex shader */
  mg__assign_init(vass, MG_VS_PARA);
  mg__sc_shift(&sc, vass, NULL, MG_SCS_VS);
  for (int i = 0; i < iass->map_end; i++) mg__output(&sc, mg__pf(&sc, "t%d", i), MG_SCT_FLOAT4, MG_SCB_UV, i);
  mg__output(&sc, "o_ss_pos", MG_SCT_FLOAT4, MG_SCB_POS, 0);
  mg__bind(&sc, "ms_posvert", MG_SCT_FLOAT3, MG_SCB_POSVERT, 0);
  mg__frag_begin(&sc, "original vertex");
  mg__frag_read(&sc, "ms_posvert");
  mg__frag_first(&sc, "always there");
  mg__H(&sc, "  float3 ms_pos = ms_posvert;\n  float4 instplus=1;\n");
  mg__G(&sc, "  float3 ms_pos = ms_posvert;\n  float4 instplus=float4(1.0);\n");
  mg__frag_end(&sc);
  mg__para(&sc, "ws_ss");
  mg__uniform(&sc, "instmat", MG_SCT_FLOAT3x4, 28 * 4);
  for (int i = 0; i < n_total; i++)
    if (total[i]->shaders & shadermask) mg__module_vs(&sc, total[i]);
  if (target == MG_TARGET_DIST || target == MG_TARGET_ZONLY || target == MG_TARGET_ZNORMAL) mg__require(&sc, "ws_normal", MG_SCT_FLOAT3);

  if (mg__requires(&sc, "cs_reflect_z", &index)) {
    mg__frag_begin(&sc, "reflection (eye|normal)");
    mg__frag_first(&sc, "cs_reflect_z");
    mg__require(&sc, "cs_reflect", MG_SCT_FLOAT3);
    mg__B(&sc, "  float1 cs_reflect_z = cs_reflect.z;\n");
    if (index >= 0) mg__B(&sc, "  t%d.%s = cs_reflect_z;\n", index / 4, mg__swizzle[index & 3][1]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "cs_reflect", &index)) {
    mg__frag_begin(&sc, "reflection (eye|normal)");
    mg__frag_first(&sc, "cs_reflect");
    mg__require(&sc, "ws_reflect", MG_SCT_FLOAT3);
    mg__H(&sc, "  float3 cs_reflect = mul(ws_cs,float4(ws_reflect,0));\n");
    mg__G(&sc, "  float3 cs_reflect = mul34(ws_cs,float4(ws_reflect,0.0));\n");
    if (index >= 0) mg__B(&sc, "  t%d.%s = cs_reflect;\n", index / 4, mg__swizzle[index & 3][3]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "cs_eye", &index)) {
    mg__frag_begin(&sc, "input");
    mg__frag_first(&sc, "cs_eye");
    mg__require(&sc, "ws_eye", MG_SCT_FLOAT3);
    mg__H(&sc, "  float3 cs_eye = mul(ws_cs,float4(ws_eye,0));\n");
    mg__G(&sc, "  float3 cs_eye = mul34(ws_cs,float4(ws_eye,0.0));\n");
    if (index >= 0) mg__B(&sc, "  t%d.%s = cs_eye;\n", index / 4, mg__swizzle[index & 3][3]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "ws_reflect", &index)) {
    mg__frag_begin(&sc, "reflection (eye|normal)");
    mg__frag_first(&sc, "ws_reflect");
    mg__require(&sc, "ws_normal", MG_SCT_FLOAT3);
    mg__require(&sc, "ws_eye", MG_SCT_FLOAT3);
    mg__B(&sc, "  float3 ws_reflect = reflect(normalize(ws_eye),normalize(ws_normal));\n");
    if (index >= 0) mg__B(&sc, "  t%d.%s = ws_reflect;\n", index / 4, mg__swizzle[index & 3][3]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "ws_eye", &index)) {
    mg__frag_begin(&sc, "inputs");
    mg__para(&sc, "ws_campos");
    mg__B(&sc, "  float3 ws_eye = ws_campos-ws_pos;\n");
    if (index >= 0) mg__B(&sc, "  t%d.%s = ws_eye;\n", index / 4, mg__swizzle[index & 3][3]);
    mg__frag_first(&sc, "ws_eye");
    mg__frag_read(&sc, "ws_pos");
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "ws_pos", &index)) {
    mg__frag_begin(&sc, "inputs");
    if (index >= 0) mg__B(&sc, "  t%d.%s = ws_pos;\n", index / 4, mg__swizzle[index & 3][3]);
    mg__frag_read(&sc, "ws_pos");
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "ws_campos", &index)) {
    mg__frag_begin(&sc, "inputs");
    mg__para(&sc, "ws_campos");
    if (index >= 0) mg__B(&sc, "  t%d.%s = ws_campos;\n", index / 4, mg__swizzle[index & 3][3]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "ms_pos", &index)) {
    mg__frag_begin(&sc, "inputs");
    if (index >= 0) mg__B(&sc, "  t%d.%s = ms_pos;\n", index / 4, mg__swizzle[index & 3][3]);
    mg__frag_read(&sc, "ws_pos");
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "ms_posvert", &index)) {
    mg__frag_begin(&sc, "inputs");
    if (index >= 0) mg__B(&sc, "  t%d.%s = ms_posvert;\n", index / 4, mg__swizzle[index & 3][3]);
    mg__frag_read(&sc, "ws_posvert");
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "cs_pos", &index)) {
    mg__frag_begin(&sc, "inputs");
    mg__frag_first(&sc, "cs_pos");
    mg__frag_read(&sc, "ws_pos");
    mg__para(&sc, "ws_cs");
    mg__H(&sc, "  float3 cs_pos = mul(ws_cs,float4(ws_pos,1));\n");
    mg__G(&sc, "  float3 cs_pos = mul34(ws_cs,float4(ws_pos,1.0));\n");
    if (index >= 0) mg__B(&sc, "  t%d.%s = cs_pos;\n", index / 4, mg__swizzle[index & 3][3]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "cs_pos_z", &index)) {
    mg__frag_begin(&sc, "inputs");
    mg__frag_first(&sc, "cs_pos_z");
    mg__frag_read(&sc, "ws_pos");
    mg__para(&sc, "ws_cs");
    mg__para(&sc, "ClipFarR");
    mg__H(&sc, "  float cs_pos_z = mul(ws_cs,float4(ws_pos,1)).z*ClipFarR;\n");
    mg__G(&sc, "  float cs_pos_z = mul34(ws_cs,float4(ws_pos,1.0)).z*ClipFarR;\n");
    if (index >= 0) mg__B(&sc, "  t%d.%s = cs_pos_z;\n", index / 4, mg__swizzle[index & 3][1]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "cs_normal", &index)) {
    mg__frag_begin(&sc, "inputs");
    mg__frag_first(&sc, "cs_normal");
    mg__para(&sc, "ws_cs");
    mg__require(&sc, "ws_normal", MG_SCT_FLOAT3);
    mg__H(&sc, "  float3 cs_normal = mul(ws_cs,float4(ws_normal,0));\n");
    mg__G(&sc, "  float3 cs_normal = mul34(ws_cs,float4(ws_normal,0.0));\n");
    if (index >= 0) mg__B(&sc, "  t%d.%s = cs_normal;\n", index / 4, mg__swizzle[index & 3][3]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "ws_bitangent", &index)) {
    mg__frag_begin(&sc, "inputs");
    mg__frag_first(&sc, "ws_bitangent");
    mg__require(&sc, "ws_tangent", MG_SCT_FLOAT3);
    mg__require(&sc, "ws_normal", MG_SCT_FLOAT3);
    mg__B(&sc, "  float3 ws_bitangent = cross(ws_tangent,ws_normal);\n");
    if (index >= 0) mg__B(&sc, "  t%d.%s = ws_bitangent;\n", index / 4, mg__swizzle[index & 3][3]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "ws_normal", &index)) {
    mg__frag_begin(&sc, "inputs");
    mg__frag_first(&sc, "ws_normal");
    mg__require(&sc, "ms_normal", MG_SCT_FLOAT3);
    mg__H(&sc, "  float3 ws_normal = mul(instmat,float4(ms_normal,0));\n");
    mg__G(&sc, "  float3 ws_normal = mul34(instmat,float4(ms_normal,0.0));\n");
    if (index >= 0) mg__B(&sc, "  t%d.%s = ws_normal;\n", index / 4, mg__swizzle[index & 3][3]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "ws_tangent", &index)) {
    mg__frag_begin(&sc, "inputs");
    mg__frag_first(&sc, "ws_tangent");
    mg__require(&sc, "ms_tangent", MG_SCT_FLOAT3);
    mg__H(&sc, "  float3 ws_tangent = mul(instmat,float4(ms_tangent,0));\n");
    mg__G(&sc, "  float3 ws_tangent = mul34(instmat,float4(ms_tangent,0.0));\n");
    if (index >= 0) mg__B(&sc, "  t%d.%s = ws_tangent;\n", index / 4, mg__swizzle[index & 3][3]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "ms_normal", &index)) mg__require(&sc, "ms_normalvert", MG_SCT_FLOAT3);
  if (mg__requires(&sc, "ms_normalvert", &index)) {
    mg__frag_begin(&sc, "inputs");
    mg__frag_first(&sc, "ms_normalvert");
    mg__bind(&sc, "ms_normalvert_pre", MG_SCT_FLOAT3, MG_SCB_NORMAL, 0);
    mg__B(&sc, "  float3 ms_normalvert = ms_normalvert_pre.xyz;\n");
    if (mat->feature_flags & MG__MMFF_NORMALI4) {
      mg__H(&sc, "  ms_normalvert = normalize(ms_normalvert/127.0-1);\n");
      mg__G(&sc, "  ms_normalvert = normalize(ms_normalvert/127.0-1.0);\n");
    }
    if (index >= 0) mg__B(&sc, "  t%d.%s = ms_normalvert;\n", index / 4, mg__swizzle[index & 3][3]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "ms_normal", &index)) {
    mg__frag_begin(&sc, "inputs");
    mg__frag_first(&sc, "ms_normal");
    mg__require(&sc, "ms_normalvert", MG_SCT_FLOAT3);
    mg__B(&sc, "  float3 ms_normal = ms_normalvert;\n");
    if (index >= 0) mg__B(&sc, "  t%d.%s = ms_normal;\n", index / 4, mg__swizzle[index & 3][3]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "ms_tangent", &index)) {
    mg__frag_begin(&sc, "inputs");
    mg__bind(&sc, "ms_tangent", MG_SCT_FLOAT3, MG_SCB_TANGENT, 0);
    if (index >= 0) mg__B(&sc, "  t%d.%s = ms_tangent;\n", index / 4, mg__swizzle[index & 3][3]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "uv0", &index)) {
    mg__frag_begin(&sc, "inputs");
    mg__bind(&sc, "uv0", MG_SCT_FLOAT2, MG_SCB_UV, 0);
    if (index >= 0) mg__B(&sc, "  t%d.%s = uv0;\n", index / 4, mg__swizzle[index & 3][2]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "uv1", &index)) {
    mg__frag_begin(&sc, "inputs");
    mg__bind(&sc, "uv1", MG_SCT_FLOAT2, MG_SCB_UV, 1);
    if (index >= 0) mg__B(&sc, "  t%d.%s = uv1;\n", index / 4, mg__swizzle[index & 3][2]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "color0", &index)) {
    mg__frag_begin(&sc, "inputs");
    mg__bind(&sc, "color0", MG_SCT_FLOAT4, MG_SCB_COLOR, 0);
    if (index >= 0) mg__B(&sc, "  t%d.%s = color0;\n", index / 4, mg__swizzle[index & 3][4]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "color1", &index)) {
    mg__frag_begin(&sc, "inputs");
    mg__bind(&sc, "color1", MG_SCT_FLOAT4, MG_SCB_COLOR, 1);
    if (index >= 0) mg__B(&sc, "  t%d.%s = color1;\n", index / 4, mg__swizzle[index & 3][4]);
    mg__frag_end(&sc);
  }
  if (mg__requires(&sc, "instplus", &index)) {
    mg__frag_begin(&sc, "inputs");
    if (index >= 0) mg__B(&sc, "  t%d.%s = instplus;\n", index / 4, mg__swizzle[index & 3][4]);
    mg__frag_end(&sc);
  }
  mg__frag_begin(&sc, "inputs");
  mg__frag_first(&sc, "ws_pos");
  mg__frag_read(&sc, "ms_pos");
  mg__frag_read(&sc, "instmat");
  mg__H(&sc, "  float3 ws_pos = mul(instmat,float4(ms_pos,1));\n");
  mg__G(&sc, "  float3 ws_pos = mul34(instmat,float4(ms_pos,1.0));\n");
  mg__frag_end(&sc);
  mg__frag_begin(&sc, "inputs");
  mg__frag_first(&sc, "o_ss_pos");
  mg__frag_read(&sc, "ws_pos");
  mg__frag_read(&sc, "ws_ss");
  mg__H(&sc, "  o_ss_pos = mul(float4(ws_pos,1),ws_ss);\n");
  mg__G(&sc, "  o_ss_pos = mulv44(float4(ws_pos,1.0),ws_ss);\n");
  if (mg__requires(&sc, "ss_pos", &index) && index >= 0) mg__B(&sc, "  t%d.%s = o_ss_pos;\n", index / 4, mg__swizzle[index & 3][4]);
  mg__frag_end(&sc);
  mg__sort_binds(&sc);
  mg__compile(&sc, &sh->vs);

  /* the vertex format: what the vertex shader asked of the vertex buffer */
  mg__sc_shift(&sc, NULL, NULL, 0);
  int nd = 0;
  sh->format[nd++] = 0x0001u | 0x0200u; /* sVF_POSITION|sVF_F3 */
  if (mg__requires(&sc, "ms_normalvert_pre", &index)) sh->format[nd++] = (mat->feature_flags & MG__MMFF_NORMALI4) ? (0x0002u | 0x0500u) : (0x0002u | 0x0200u);
  if (mg__requires(&sc, "ms_tangent", &index)) sh->format[nd++] = 0x0003u | 0x0200u;
  if (mg__requires(&sc, "uv0", &index)) sh->format[nd++] = 0x000cu | 0x0100u;
  if (mg__requires(&sc, "uv1", &index)) sh->format[nd++] = 0x000du | 0x0100u;
  sh->format[nd] = 0;
  sh->info = *info;
  sh->n_varyings = iass->map_end;
  sh->n_uniform_mats = 1;
  if (pass->error || vass->error || iass->error) mg__fail(&sc, MG_ERR_LIMIT);

  mg_result r = sc.err;
  if (sc.oom) r = MG_ERR_OUT_OF_MEMORY;
  if (r == MG_OK) sh->block = res.head;
  mg__arena_free(&sc.arena);
  MG_FREE(sc.th.p);
  MG_FREE(sc.tg.p);
  if (r != MG_OK) {
    mg__arena_free(&res);
    return r;
  }
  *out = sh;
  return MG_OK;
}


/* ======================================================================================================================================== */
/* The document: ModMaterial and the module operators                                                                                        */
/* ======================================================================================================================================== */

typedef struct mg__memo {
  const wz4_op *op;
  mg__module **mods;
  int n;
} mg__memo;

struct mg_ctx {
  const wz4_doc *doc;
  bop_cache *bop;
  mg__arena arena; /* modules, their lists, the materials */
  mg__memo *memo;
  int n_memo, cap_memo;
  mg_material *materials;
  char error[320];
};

typedef struct mg__args {
  const wz4_op *op;
  int ok;
} mg__args;

static uint32_t mg__w(mg__args *a, const char *field, int sub)
{
  const int w = a->op->cls ? wz4_field_word(a->op->cls, field) : -1;
  if (w < 0 || (uint32_t)(w + sub) >= a->op->n_words) {
    a->ok = 0;
    return 0;
  }
  return a->op->words[w + sub];
}
static int32_t mg__i(mg__args *a, const char *field, int sub) { return (int32_t)mg__w(a, field, sub); }
static float mg__f(mg__args *a, const char *field, int sub) { return wz4_word_float(mg__w(a, field, sub)); }
static g_v3 mg__v3(mg__args *a, const char *field) { return g_v3_make(mg__f(a, field, 0), mg__f(a, field, 1), mg__f(a, field, 2)); }

static mg_result mg__fail_op(mg_ctx *x, const wz4_op *op, mg_result r, const char *what)
{
  snprintf(x->error, sizeof x->error, "%s (class %s): %s", op && op->name ? op->name : "?", op && op->class_name ? op->class_name : "?", what);
  return r;
}

/* sConvertOldUvFlags; 0 when the flags are not a known addressing mode (the original stops with a fatal error) */
static int mg__convert_old_uv_flags(int32_t flags, int32_t *out)
{
  const int32_t tmp = flags & ~0xf0;
  switch (flags & 0xf0) {
  case 0x00: *out = 0 | tmp; return 1;
  case 0x10: *out = (int32_t)(0x10000000u | 0x01000000u | 0x10u) | tmp; return 1;
  case 0x20: *out = (int32_t)(0x20000000u | 0x02000000u | 0x20u) | tmp; return 1;
  case 0x30: *out = (int32_t)(0x30000000u | 0x03000000u | 0x30u) | tmp; return 1;
  case 0x40: *out = (int32_t)(0x30000000u | 0x03000000u | 0x30u | 0x80u) | tmp; return 1;
  case 0x50: *out = 0x01000000 | tmp; return 1;
  default: return 0;
  }
}

static g_v3 mg__color3(uint32_t c, float amp)
{
  g_v3 v;
  v.x = (float)((c & 0x00ff0000u) >> 16) / 255.0f * amp;
  v.y = (float)((c & 0x0000ff00u) >> 8) / 255.0f * amp;
  v.z = (float)(c & 0x000000ffu) / 255.0f * amp;
  return v;
}

static mg__module *mg__new_module(mg_ctx *x, int kind, int phase, int shaders, const char *name)
{
  mg__module *m = (mg__module *)mg__arena_alloc(&x->arena, sizeof *m);
  if (!m) return NULL;
  m->kind = kind;
  m->phase = phase;
  m->shaders = shaders;
  m->name = name;
  m->scale = g_v3_make(1, 1, 1);
  m->major_axis = g_v3_make(1, 1, 1);
  return m;
}

static int mg__is_pass_op(const wz4_op *op) { return op->cls && (op->cls->flags & (WZ4_CF_STORE | WZ4_CF_LOAD | WZ4_CF_TYPEFROMINPUT)); }

#define MG__MAX_IN    64
#define MG__MAX_DEPTH 32

static mg_result mg__build_mods(mg_ctx *x, const wz4_op *op, int depth, mg__module ***mods, int *n);

/* the texture an operator produces for a Texture2D input */
static mg_result mg__texture_of(mg_ctx *x, const wz4_op *op, const wz4_op *in, const bmp_texture **tex)
{
  if (!in) return mg__fail_op(x, op, MG_ERR_FORMAT, "required texture input is missing");
  if (!x->bop) return mg__fail_op(x, op, MG_ERR_ARGUMENT, "no bitmap cache to make the texture");
  bmp_result r = bop_calc_texture(x->bop, in, tex);
  if (r != BMP_OK || !*tex) {
    snprintf(x->error, sizeof x->error, "%s: the texture could not be made: %s", op->name ? op->name : "?", bop_error(x->bop));
    return r == BMP_ERR_OUT_OF_MEMORY ? MG_ERR_OUT_OF_MEMORY : MG_ERR_TEXTURE;
  }
  return MG_OK;
}

/* ModShader / ModShaderSampler operators: the list of modules each one hands on (its own, then its input's, or the other way round as in the code of the operator) */
static mg_result mg__concat(mg_ctx *x, mg__module ***dst, int *ndst, mg__module *first, mg__module **a, int na, mg__module *last)
{
  const int n = (first ? 1 : 0) + na + (last ? 1 : 0);
  mg__module **l = (mg__module **)mg__arena_alloc(&x->arena, (size_t)(n ? n : 1) * sizeof(mg__module *));
  if (!l) return MG_ERR_OUT_OF_MEMORY;
  int k = 0;
  if (first) l[k++] = first;
  for (int i = 0; i < na; i++) l[k++] = a[i];
  if (last) l[k++] = last;
  *dst = l;
  *ndst = n;
  return MG_OK;
}

static mg_result mg__build_op(mg_ctx *x, const wz4_op *op, int depth, mg__module ***mods, int *n)
{
  const int ci = op->class_index;
  const wz4_op *in[MG__MAX_IN];
  uint32_t n_in = 0;
  if (!wz4_op_inputs(op, in, MG__MAX_IN, &n_in)) return mg__fail_op(x, op, MG_ERR_LIMIT, "too many inputs");
  mg__args a = { op, 1 };
  mg__module *m = NULL;
  mg__module **sub = NULL;
  int nsub = 0;
  mg_result r;

  switch (ci) {
  case WZ4C_ModShader_Flat: {
    m = mg__new_module(x, MG__K_FLAT, MG__MMP_SHADER, 2, "flat shader");
    if (!m) return MG_ERR_OUT_OF_MEMORY;
    const g_v3 c = mg__color3(mg__w(&a, "Color", 0), 1.0f);
    m->color[0] = c.x;
    m->color[1] = c.y;
    m->color[2] = c.z;
    break;
  }
  case WZ4C_ModShader_Lambert:
    m = mg__new_module(x, MG__K_LAMBERT, MG__MMP_SHADER, 2, "lambert shader");
    if (!m) return MG_ERR_OUT_OF_MEMORY;
    m->light_flags = mg__i(&a, "Light", 0);
    break;
  case WZ4C_ModShader_Phong:
    m = mg__new_module(x, MG__K_PHONG, MG__MMP_SHADER, 2, "phong shader");
    if (!m) return MG_ERR_OUT_OF_MEMORY;
    m->specular = mg__f(&a, "Specular", 0);
    m->transpar = mg__f(&a, "Transparency", 0);
    m->light_flags = mg__i(&a, "Light", 0);
    m->texture_flags = mg__i(&a, "UseTexture", 0);
    m->specularity_map = mg__i(&a, "SpecularityMap", 0);
    m->transparency_map = mg__i(&a, "TransparencyMap", 0);
    if (n_in > 0 && in[0]) {
      if ((r = mg__build_mods(x, in[0], depth + 1, &sub, &nsub)) != MG_OK) return r;
      if (nsub < 1) return mg__fail_op(x, op, MG_ERR_FORMAT, "the input has no module");
      m->tex = sub[0];
    }
    if (!a.ok) return mg__fail_op(x, op, MG_ERR_FORMAT, "the document has fewer parameters than the class");
    if ((r = mg__concat(x, mods, n, NULL, sub, nsub, m)) != MG_OK) return r;
    return MG_OK;
  case WZ4C_ModShaderSampler_Tex2D: {
    m = mg__new_module(x, MG__K_TEX2D, MG__MMP_TEXLD, 3, "texture2D");
    if (!m) return MG_ERR_OUT_OF_MEMORY;
    const int32_t fl = mg__i(&a, "Flags", 0);
    if (!mg__convert_old_uv_flags(fl & ~0x40000000, &m->tflags)) return mg__fail_op(x, op, MG_ERR_FORMAT, "unknown texture addressing mode");
    m->uv = mg__i(&a, "UV", 0);
    m->transform = mg__i(&a, "Transform", 0);
    m->aux = mg__i(&a, "Aux", 0);
    m->simple_scale = mg__f(&a, "SimpleScale", 0);
    m->scale = mg__v3(&a, "Scale");
    m->rot = mg__v3(&a, "Rot");
    m->trans = mg__v3(&a, "Trans");
    if (fl & 0x40000000) {
      const float k = 1.0f / G_PI2F;
      m->rot.x *= k;
      m->rot.y *= k;
      m->rot.z *= k;
    }
    if ((r = mg__texture_of(x, op, n_in > 0 ? in[0] : NULL, &m->texture)) != MG_OK) return r;
    break;
  }
  case WZ4C_ModShaderSampler_Tex2DSurround:
    m = mg__new_module(x, MG__K_SURROUND, MG__MMP_PRE, 3, "texture2DSurround");
    if (!m) return MG_ERR_OUT_OF_MEMORY;
    if (!mg__convert_old_uv_flags(mg__i(&a, "Flags", 0), &m->tflags)) return mg__fail_op(x, op, MG_ERR_FORMAT, "unknown texture addressing mode");
    m->aux = mg__i(&a, "Aux", 0);
    m->space = mg__i(&a, "CoordinateSystem", 0);
    m->simple_scale = mg__f(&a, "SimpleScale", 0);
    m->scale = mg__v3(&a, "Scale");
    m->rot = mg__v3(&a, "Rot");
    m->trans = mg__v3(&a, "Trans");
    m->transform = mg__i(&a, "Transform", 0);
    m->major_axis = mg__v3(&a, "MajorAxis");
    if ((r = mg__texture_of(x, op, n_in > 0 ? in[0] : NULL, &m->texture)) != MG_OK) return r;
    break;
  case WZ4C_ModShaderSampler_Const: {
    m = mg__new_module(x, MG__K_CONST, MG__MMP_TEXLD, 3, "const");
    if (!m) return MG_ERR_OUT_OF_MEMORY;
    m->source = mg__i(&a, "Source", 0);
    const uint32_t c = mg__w(&a, "Color", 0);
    const float amp = mg__f(&a, "Amp", 0);
    m->color[0] = (float)((c & 0x00ff0000u) >> 16) / 255.0f * amp;
    m->color[1] = (float)((c & 0x0000ff00u) >> 8) / 255.0f * amp;
    m->color[2] = (float)(c & 0x000000ffu) / 255.0f * amp;
    m->color[3] = (float)((c & 0xff000000u) >> 24) / 255.0f * amp;
    break;
  }
  case WZ4C_ModShader_Diffuse:
  case WZ4C_ModShader_Alpha:
  case WZ4C_ModShader_Displace: {
    if (n_in < 1 || !in[0]) return mg__fail_op(x, op, MG_ERR_FORMAT, "required input is missing");
    if ((r = mg__build_mods(x, in[0], depth + 1, &sub, &nsub)) != MG_OK) return r;
    if (nsub < 1) return mg__fail_op(x, op, MG_ERR_FORMAT, "the input has no module");
    if (ci == WZ4C_ModShader_Displace) {
      m = mg__new_module(x, MG__K_DISPLACE, MG__MMP_PRE, 1, "displace");
      if (!m) return MG_ERR_OUT_OF_MEMORY;
      const int32_t ch = mg__i(&a, "Channel", 0);
      static const char *const sw[4] = { "r", "g", "b", "a" };
      m->swizzle = sw[ch & 3];
      m->bias = (ch & 16) ? -0.5f : 0.0f;
      m->source = (ch & 0xf00) >> 8;
      m->amount = mg__f(&a, "Scale", 0);
    } else {
      m = mg__new_module(x, MG__K_APPLY, MG__MMP_POST, 2, "apply texture");
      if (!m) return MG_ERR_OUT_OF_MEMORY;
      if (ci == WZ4C_ModShader_Diffuse) {
        const int32_t o = mg__i(&a, "Op", 0);
        m->dest = "col_diffuse";
        m->op = o & 15;
        m->aux = mg__i(&a, "Aux", 0);
        m->swizzle = (o & 16) ? "w" : "xyz";
      } else {
        static const char *const sw[4] = { "r", "g", "b", "a" };
        m->dest = "alpha";
        m->op = mg__i(&a, "Op", 0) & 15;
        m->swizzle = sw[mg__i(&a, "Channel", 0) & 3];
      }
    }
    m->tex = sub[0];
    if (!a.ok) return mg__fail_op(x, op, MG_ERR_FORMAT, "the document has fewer parameters than the class");
    if ((r = mg__concat(x, mods, n, m, sub, nsub, NULL)) != MG_OK) return r;
    return MG_OK;
  }
  case WZ4C_ModShader_SphereSlicer: {
    m = mg__new_module(x, MG__K_SLICER, MG__MMP_POST, 3, "sphereslicer");
    if (!m) return MG_ERR_OUT_OF_MEMORY;
    static const char *const names[4] = { "Sphere0", "Sphere1", "Sphere2", "Sphere3" };
    for (int i = 0; i < 4; i++)
      for (int k = 0; k < 4; k++) m->sphere[i][k] = mg__f(&a, names[i], k);
    m->amp = mg__f(&a, "Amp", 0);
    m->sflags = mg__i(&a, "Flags", 0);
    m->clip_min = mg__f(&a, "ClipMin", 0);
    m->clip_max = mg__f(&a, "ClipMax", 0);
    m->col_min = mg__f(&a, "ColMin", 0);
    m->col_max = mg__f(&a, "ColMax", 0);
    const g_v3 c = mg__color3(mg__w(&a, "Color", 0), 1.0f);
    m->scolor[0] = c.x;
    m->scolor[1] = c.y;
    m->scolor[2] = c.z;
    m->sbias = mg__f(&a, "Bias", 0);
    m->texamp = mg__f(&a, "TexAmp", 0);
    if (n_in > 0 && in[0]) {
      if ((r = mg__build_mods(x, in[0], depth + 1, &sub, &nsub)) != MG_OK) return r;
      if (nsub < 1) return mg__fail_op(x, op, MG_ERR_FORMAT, "the input has no module");
      m->tex = sub[0];
    }
    if (!a.ok) return mg__fail_op(x, op, MG_ERR_FORMAT, "the document has fewer parameters than the class");
    if ((r = mg__concat(x, mods, n, NULL, sub, nsub, m)) != MG_OK) return r;
    return MG_OK;
  }
  default: return mg__fail_op(x, op, MG_ERR_UNSUPPORTED, "this module class is not part of the port");
  }
  if (!a.ok) return mg__fail_op(x, op, MG_ERR_FORMAT, "the document has fewer parameters than the class");
  return mg__concat(x, mods, n, NULL, NULL, 0, m);
}

/* memoised: every operator makes its modules once, however many materials and inputs use it */
static mg_result mg__build_mods(mg_ctx *x, const wz4_op *op, int depth, mg__module ***mods, int *n)
{
  if (!op || !op->cls) return mg__fail_op(x, op, MG_ERR_FORMAT, "operator without a class");
  if (depth > MG__MAX_DEPTH) return mg__fail_op(x, op, MG_ERR_LIMIT, "the module graph is too deep (a loop?)");
  if (mg__is_pass_op(op)) {
    const wz4_op *in[MG__MAX_IN];
    uint32_t n_in = 0;
    if (!wz4_op_inputs(op, in, MG__MAX_IN, &n_in) || n_in < 1 || !in[0]) return mg__fail_op(x, op, MG_ERR_FORMAT, "required input is missing");
    return mg__build_mods(x, in[0], depth + 1, mods, n);
  }
  for (int i = 0; i < x->n_memo; i++)
    if (x->memo[i].op == op) {
      *mods = x->memo[i].mods;
      *n = x->memo[i].n;
      return MG_OK;
    }
  mg_result r = mg__build_op(x, op, depth, mods, n);
  if (r != MG_OK) return r;
  if (x->n_memo >= x->cap_memo) {
    const int nc = x->cap_memo ? x->cap_memo * 2 : 32;
    mg__memo *nm = (mg__memo *)MG_MALLOC((size_t)nc * sizeof(mg__memo));
    if (!nm) return MG_ERR_OUT_OF_MEMORY;
    if (x->n_memo) memcpy(nm, x->memo, (size_t)x->n_memo * sizeof(mg__memo));
    MG_FREE(x->memo);
    x->memo = nm;
    x->cap_memo = nc;
  }
  x->memo[x->n_memo].op = op;
  x->memo[x->n_memo].mods = *mods;
  x->memo[x->n_memo].n = *n;
  x->n_memo++;
  return MG_OK;
}

static const wz4_op *mg__material_source(const wz4_op *op)
{
  for (int depth = 0; op && depth < MG__MAX_DEPTH; depth++) {
    if (!mg__is_pass_op(op)) return op;
    const wz4_op *in[MG__MAX_IN];
    uint32_t n = 0;
    if (!wz4_op_inputs(op, in, MG__MAX_IN, &n) || n < 1) return NULL;
    op = in[0];
  }
  return NULL;
}

MG_API bop_cache *mg_ctx_bitmaps(const mg_ctx *x) { return x ? x->bop : NULL; }

MG_API mg_result mg_ctx_new(mg_ctx **out, const wz4_doc *doc, bop_cache *bop)
{
  if (!out) return MG_ERR_ARGUMENT;
  *out = NULL;
  if (!doc) return MG_ERR_ARGUMENT;
  mg_ctx *x = (mg_ctx *)MG_MALLOC(sizeof *x);
  if (!x) return MG_ERR_OUT_OF_MEMORY;
  memset(x, 0, sizeof *x);
  x->doc = doc;
  x->bop = bop;
  *out = x;
  return MG_OK;
}

MG_API void mg_ctx_free(mg_ctx *x)
{
  if (!x) return;
  for (mg_material *m = x->materials; m; m = m->next) {
    for (int i = 0; i < m->n_shaders; i++) {
      mg__arena a;
      a.head = (mg__block *)m->shaders[i]->block;
      mg__arena_free(&a);
    }
    MG_FREE(m->shaders);
  }
  mg__arena_free(&x->arena);
  MG_FREE(x->memo);
  MG_FREE(x);
}

MG_API const char *mg_error(const mg_ctx *x) { return x ? x->error : ""; }

MG_API mg_result mg_material_get(mg_ctx *x, const wz4_op *op, mg_material **out)
{
  if (!x || !op || !out) return MG_ERR_ARGUMENT;
  *out = NULL;
  op = mg__material_source(op);
  if (!op || op->class_index != WZ4C_ModMtrl_ModMaterial) return mg__fail_op(x, op, MG_ERR_FORMAT, "not a ModMaterial");
  for (mg_material *m = x->materials; m; m = m->next)
    if (m->op == op) {
      *out = m;
      return MG_OK;
    }
  const wz4_op *in[MG__MAX_IN];
  uint32_t n_in = 0;
  if (!wz4_op_inputs(op, in, MG__MAX_IN, &n_in)) return mg__fail_op(x, op, MG_ERR_LIMIT, "too many inputs");
  mg__args a = { op, 1 };
  mg_material *m = (mg_material *)mg__arena_alloc(&x->arena, sizeof *m);
  if (!m) return MG_ERR_OUT_OF_MEMORY;
  m->op = op;

  /* the modules of every input, in order, each module once (ModMtrl::Prepare), then ordered by phase with the exchange sort of sSortUp */
  mg__module **all = NULL;
  int n_all = 0, cap_all = 0;
  mg_result r = MG_OK;
  for (uint32_t i = 0; i < n_in && r == MG_OK; i++) {
    if (!in[i]) continue;
    mg__module **mods = NULL;
    int nm = 0;
    if ((r = mg__build_mods(x, in[i], 0, &mods, &nm)) != MG_OK) break;
    for (int k = 0; k < nm; k++) {
      int dup = 0;
      for (int j = 0; j < n_all; j++)
        if (all[j] == mods[k]) dup = 1;
      if (dup) continue;
      if (n_all >= cap_all) {
        const int nc = cap_all ? cap_all * 2 : 16;
        mg__module **na = (mg__module **)mg__arena_alloc(&x->arena, (size_t)nc * sizeof(mg__module *));
        if (!na) {
          r = MG_ERR_OUT_OF_MEMORY;
          break;
        }
        if (n_all) memcpy(na, all, (size_t)n_all * sizeof(mg__module *));
        all = na;
        cap_all = nc;
      }
      all[n_all++] = mods[k];
    }
  }
  if (r != MG_OK) return r;
  for (int i = 0; i < n_all - 1; i++)
    for (int j = i + 1; j < n_all; j++)
      if (all[i]->phase > all[j]->phase) {
        mg__module *t = all[i];
        all[i] = all[j];
        all[j] = t;
      }
  m->user = all;
  m->n_user = n_all;

  /* the blend table of the operator */
  static const uint32_t MB_PMALPHA = 0x00000002u | 0x100u | 0x00060000u, MB_ADD = 0x00000002u | 0x100u | 0x00020000u,
                        MB_SUB = 0x00000002u | 0x300u | 0x00020000u, MB_MUL = 0x00000009u | 0x100u | 0x00010000u, MB_MUL2 = 0x00000009u | 0x100u | 0x00030000u,
                        MB_ADDSMOOTH = 0x00000002u | 0x100u | 0x00040000u, MB_ALPHA = 0x00000005u | 0x100u | 0x00060000u,
                        MB_F_FI = 0x0000000eu | 0x100u | 0x000f0000u;
  const uint32_t blend[16] = { 0, MB_PMALPHA, MB_ADD, MB_SUB, MB_MUL, MB_MUL2, MB_ADDSMOOTH, MB_ALPHA, MB_F_FI, 0, 0, 0, 0, 0, 0, 0 };
  const int32_t bl = mg__i(&a, "Blend", 0);
  uint32_t blendc = blend[bl & 15];
  uint32_t blenda = 0x00000002u | 0x100u | 0x00010000u; /* sMBS_1|sMBO_ADD|sMBD_0 */
  if (bl & 0x30) {
    if (blendc == 0) blendc = 0x00000002u | 0x100u | 0x00010000u;
    if ((bl & 0x30) == 0x10) blenda = 0x00000001u | 0x100u | 0x00020000u;
    if ((bl & 0x30) == 0x20) blenda = 0x00000001u | 0x100u | 0x00010000u;
    if ((bl & 0x30) == 0x30) blenda = 0x00000002u | 0x100u | 0x00060000u;
  }
  m->kill_features = mg__i(&a, "AllowFeatures", 0);
  m->kill_light = (uint8_t)mg__w(&a, "AllowLight", 0);
  m->kill_shadow = (uint8_t)mg__w(&a, "AllowShadow", 0);
  m->feature_flags = mg__i(&a, "FeatureFlags", 0);
  m->flags = mg__w(&a, "Flags", 0);
  m->blendc = blendc;
  m->blenda = blenda;
  m->alpha_test = mg__i(&a, "AlphaTest", 0);
  m->alpha_ref = mg__i(&a, "AlphaRef", 0);
  if (!a.ok) return mg__fail_op(x, op, MG_ERR_FORMAT, "the document has fewer parameters than the class");
  m->page_name = "unknown";
  if (op->page >= 0 && (uint32_t)op->page < x->doc->n_pages) {
    const wz4_page *pg = &x->doc->pages[op->page];
    if (pg->name) m->page_name = pg->name;
    if (!pg->is_tree) {
      m->page_x = op->x;
      m->page_y = op->y;
    }
  }
  m->next = x->materials;
  x->materials = m;
  *out = m;
  return MG_OK;
}

MG_API const wz4_op *mg_material_op(const mg_material *m) { return m ? m->op : NULL; }
MG_API uint32_t mg_material_flags(const mg_material *m) { return m ? m->flags : 0; }
MG_API uint32_t mg_material_blend_color(const mg_material *m) { return m ? m->blendc : 0; }
MG_API uint32_t mg_material_blend_alpha(const mg_material *m) { return m ? m->blenda : 0; }
MG_API int mg_material_alpha_test(const mg_material *m, int *ref)
{
  if (ref) *ref = m ? m->alpha_ref : 0;
  return m ? m->alpha_test : 7;
}
MG_API int mg_material_feature_flags(const mg_material *m) { return m ? m->feature_flags : 0; }
MG_API int mg_material_module_count(const mg_material *m) { return m ? m->n_user : 0; }
MG_API const char *mg_material_page_name(const mg_material *m) { return m ? m->page_name : ""; }
MG_API int mg_material_page_x(const mg_material *m) { return m ? m->page_x : 0; }
MG_API int mg_material_page_y(const mg_material *m) { return m ? m->page_y : 0; }

MG_API void mg_info_make(const mg_material *m, const frame_lightenv *le, int env_index, int render_flags, mg_info *out)
{
  memset(out, 0, sizeof *out);
  out->matrix_mode = (uint8_t)(render_flags & MG_MATRIX_MASK);
  out->render_target = (uint8_t)(render_flags & MG_TARGET_MASK);
  out->light_env = (uint8_t)env_index;
  out->feature_flags = m->feature_flags;
  out->features = le->features & m->kill_features;
  out->dir_light = (uint8_t)(le->dir_light & m->kill_light);
  out->point_light = (uint8_t)(le->point_light & m->kill_light);
  out->spot_light = (uint8_t)(le->spot_light & m->kill_light);
  out->shadow = (uint8_t)(le->shadow & m->kill_light & m->kill_shadow);
  out->shadow_ord = (uint8_t)(le->shadow_ord & out->shadow);
  out->shadow_rand = (uint8_t)(le->shadow_rand & out->shadow);
  out->spot_inner = (uint8_t)(le->spot_inner & m->kill_light);
  out->spot_falloff = (uint8_t)(le->spot_falloff & m->kill_light);
}

MG_API int mg_skip_phase(const mg_material *m, int render_flags, int light_env, int shadows_for_light_env)
{
  const int t = render_flags & MG_TARGET_MASK;
  if ((t == MG_TARGET_ZONLY || t == MG_TARGET_ZNORMAL || t == MG_TARGET_DIST) && (m->flags & MG_MTRL_NOZRENDER)) return 1;
  if (t == MG_TARGET_ZONLY || t == MG_TARGET_DIST) {
    if (m->feature_flags & MG__MMFF_SHADOWCASTOFF) return 1;
    if (!(m->feature_flags & MG__MMFF_SHADOWCASTTOALL) && light_env != shadows_for_light_env) return 1;
  }
  return 0;
}

static int mg__info_equal(const mg_info *a, const mg_info *b)
{
  return a->features == b->features && a->feature_flags == b->feature_flags && a->light_env == b->light_env && a->matrix_mode == b->matrix_mode &&
         a->render_target == b->render_target && a->dir_light == b->dir_light && a->point_light == b->point_light && a->spot_light == b->spot_light &&
         a->shadow == b->shadow && a->shadow_ord == b->shadow_ord && a->shadow_rand == b->shadow_rand && a->spot_inner == b->spot_inner &&
         a->spot_falloff == b->spot_falloff;
}

MG_API mg_result mg_shader_get(mg_ctx *x, mg_material *m, const mg_info *info, const mg_shader **out)
{
  if (!x || !m || !info || !out) return MG_ERR_ARGUMENT;
  *out = NULL;
  for (int i = 0; i < m->n_shaders; i++)
    if (mg__info_equal(&m->shaders[i]->info, info)) {
      *out = m->shaders[i];
      return MG_OK;
    }
  mg_shader *s = NULL;
  mg_result r = mg__create_shader(m, info, &s);
  if (r != MG_OK) {
    snprintf(x->error, sizeof x->error, "%s@%d,%d: %s", m->page_name, m->page_x, m->page_y, mg_result_string(r));
    return r;
  }
  if (m->n_shaders >= m->cap_shaders) {
    const int nc = m->cap_shaders ? m->cap_shaders * 2 : 4;
    mg_shader **ns = (mg_shader **)MG_MALLOC((size_t)nc * sizeof(mg_shader *));
    if (!ns) {
      mg__arena a;
      a.head = (mg__block *)s->block;
      mg__arena_free(&a);
      return MG_ERR_OUT_OF_MEMORY;
    }
    if (m->n_shaders) memcpy(ns, m->shaders, (size_t)m->n_shaders * sizeof(mg_shader *));
    MG_FREE(m->shaders);
    m->shaders = ns;
    m->cap_shaders = nc;
  }
  m->shaders[m->n_shaders++] = s;
  *out = s;
  return MG_OK;
}

/* ======================================================================================================================================== */
/* The constants (ModLightEnv::Init from what the nodes wrote, ModLightEnv::Calc)                                                            */
/* ======================================================================================================================================== */

static void mg__v3f(float *d, g_v3 v, float w)
{
  d[0] = v.x;
  d[1] = v.y;
  d[2] = v.z;
  d[3] = w;
}

/* sMatrix34CM = sMatrix34: the rows of the 3x4 are (i.x j.x k.x l.x), (i.y ...), (i.z ...) */
static void mg__cm(float *d, const g_m34 *m)
{
  d[0] = m->i.x;
  d[1] = m->j.x;
  d[2] = m->k.x;
  d[3] = m->l.x;
  d[4] = m->i.y;
  d[5] = m->j.y;
  d[6] = m->k.y;
  d[7] = m->l.y;
  d[8] = m->i.z;
  d[9] = m->j.z;
  d[10] = m->k.z;
  d[11] = m->l.z;
}

MG_API void mg_env_from_lightenv(mg_env *e, const frame_lightenv *le)
{
  memset(e, 0, sizeof *e);
  e->fog_add = le->fog_add;
  e->fog_mul = le->fog_mul;
  e->fog_density = le->fog_density;
  mg__v3f(e->fog_color, le->fog_color, 0);
  e->ground_fog_add = le->ground_fog_add;
  e->ground_fog_mul = le->ground_fog_mul;
  e->ground_fog_density = le->ground_fog_density;
  mg__v3f(e->ground_fog_color, le->ground_fog_color, 0);
  memcpy(e->ws_ground_fog_plane, &le->ws_ground_fog_plane, sizeof e->ws_ground_fog_plane);
  for (int i = 0; i < 4; i++) memcpy(e->clip[i], &le->clip[i], sizeof e->clip[i]);
  mg__v3f(e->ambient, le->ambient, 0);
  for (int i = 0; i < MG_MAX_LIGHT; i++) {
    const frame_light *l = &le->lights[i];
    mg_light *d = &e->lights[i];
    mg__v3f(d->col_front, l->col_front, 0);
    mg__v3f(d->col_middle, l->col_middle, 0);
    mg__v3f(d->col_back, l->col_back, 0);
    mg__v3f(d->ws_pos, l->ws_pos, 1);
    mg__v3f(d->ws_dir, l->ws_dir, 0);
    d->range = l->range;
    d->inner = l->inner;
    d->outer = l->outer;
    d->falloff = l->falloff;
    d->sm_base_bias = l->sm_base_bias;
    d->sm_filter = l->sm_filter;
    d->sm_slope_bias = l->sm_slope_bias;
    d->mode = l->mode;
    mg__v3f(d->ws_pos_h, l->ws_pos_, 1);
    mg__v3f(d->ws_dir_h, l->ws_dir_, 0);
  }
  for (int i = 0; i < 8; i++) {
    mg__v3f(e->color[i], le->color[i], 0);
    memcpy(e->vector[i], &le->vector[i], sizeof e->vector[i]);
  }
  for (int i = 0; i < 4; i++) mg__cm(e->matrix[i], &le->matrix[i]);
}

MG_API void mg_env_calc(mg_env *e, const g_viewport *view)
{
  memcpy(e->ws_ss, &view->model_screen, sizeof e->ws_ss);
  mg__cm(e->ws_cs, &view->view);
  memcpy(e->cs_ws, &view->camera, sizeof e->cs_ws);
  mg__v3f(e->ws_campos, view->camera.l, 1);
  e->clip_far_r = 1.0f / view->clip_far;
  for (int i = 0; i < MG_MAX_LIGHT; i++) {
    mg_light *l = &e->lights[i];
    l->sm_base_bias_over_clip_far = l->sm_base_bias * e->clip_far_r;
    l->sm_slope_bias_over_clip_far = l->sm_slope_bias * e->clip_far_r;
    if (l->mode & 0x80) {
      const g_v3 d = g_v3_dir_mul(g_v3_make(l->ws_dir_h[0], l->ws_dir_h[1], l->ws_dir_h[2]), &view->camera);
      const g_v3 p = g_v3_pos_mul(g_v3_make(l->ws_pos_h[0], l->ws_pos_h[1], l->ws_pos_h[2]), &view->camera);
      mg__v3f(l->ws_dir, d, 0);
      mg__v3f(l->ws_pos, p, 1);
    }
  }
  g_m44 mat = g_m44_from_m34(&view->camera);
  g_m44_transpose(&mat);
  const g_v4 gp = g_v4_mul_m44(g_v4_make(e->ws_ground_fog_plane[0], e->ws_ground_fog_plane[1], e->ws_ground_fog_plane[2], e->ws_ground_fog_plane[3]), &mat);
  memcpy(e->cs_ground_fog_plane, &gp, sizeof gp);
  for (int i = 0; i < 4; i++) {
    const g_v4 c = g_v4_mul_m44(g_v4_make(e->clip[i][0], e->clip[i][1], e->clip[i][2], e->clip[i][3]), &mat);
    memcpy(e->cs_clip[i], &c, sizeof c);
  }
  e->z_proj_a = view->proj.k.z;
  e->z_proj_b = view->proj.l.z / view->clip_far;
}

MG_API void mg_model_rows(const g_m34 *m, float out[12]) { mg__cm(out, m); }

MG_API void mg_stage_fill(const mg_stage *st, const mg_env *e, float *out)
{
  const int total = st->para_size * 4;
  const int env_floats = (int)(sizeof(mg_env) / sizeof(float));
  const float *src = (const float *)e;
  memset(out, 0, (size_t)total * sizeof(float));
  for (int i = 0; i < st->n_copy; i++) {
    const mg_copy *c = &st->copy[i];
    for (int k = 0; k < c->count; k++)
      if (c->dst + k >= 0 && c->dst + k < total && c->src + k >= 0 && c->src + k < env_floats) out[c->dst + k] = src[c->src + k];
  }
}


#endif /* MATGEN_IMPLEMENTATION_DONE */
#endif /* MATGEN_IMPLEMENTATION */
