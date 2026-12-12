/* draw.h - the drawer of the cube: render-graph events -> materials, shaders and OpenGL draws - single-header C99 library (stb style)

   It is the sink of frame.h (the calls Wz4RenderContext, RNRenderMesh and Wz4Mesh::Render make in the original) and does what the original's
   draw path does for a mesh: for every cluster the frustum keeps (frame.h marks them), take the cluster's material, ask it to skip the phase (ModMtrl::SkipPhase),
   make the CachedModInfo of the cluster's light environment, find or make the shader (matgen.h), set the constants and the render state, and draw the
   cluster's vertex and index buffers (Wz4Mesh::ChargeSolid builds them from the cluster's faces).

   TWO PARTS.
     * The plan (no OpenGL): every cluster a pass would draw becomes an rd_item (material, shader, light environment, matrix, mode). With gl == NULL this is all
       that happens, and the tests compare the plan with the original's ("mpass" lines of tests/data/oracle_shaders.txt).
     * The GL part (gl != NULL): programs from the shaders' GLSL, textures and samplers from the materials' Texture2D objects, vertex arrays from the meshes, the
       state of a material (z, cull, blend, colour mask), and an offscreen target the picture is drawn to.

   DIRECT3D 9 -> OPENGL. The original draws with Direct3D 9; what changes here is spelled out once:
     * clip space: the shaders write D3D's z (0..w); the vertex shader's last line maps it to GL's -w..w (matgen.h);
     * winding: Direct3D's front face is the clockwise one, so GL's front face is CW; sMTRL_CULLON culls the back face, CULLINV the front face, and a matrix with a
       negative determinant (a mirror) swaps them again (ModMtrl::Set's "variant");
     * textures: row 0 of a texture is v = 0 in both; ARGB8888 is converted to RGBA, I8 and A8 expand to RGBA8 the way Direct3D's L8 and A8 read; R32F stays R32F
       (read in the vertex shader with textureLod; filtered linearly only when the driver can);
     * texture addressing: tile, clamp and mirror map directly, the two border modes become clamp-to-edge (OpenGL ES 3.0 has no border colour).
   WHAT THE PRODUCTION DOES NOT NEED, and is therefore not here: the default material (every cluster the frames draw has a ModMaterial: measured), alpha test (all its
   materials have it off), instanced meshes, skinned meshes, the wireframe pass, shadow passes and multisampling.

   USAGE
     In exactly one translation unit:   #define DRAW_IMPLEMENTATION   (and the implementations of what it includes)
                                        #include <cube/render/draw.h>

     rd *d;  rd_new(&d, gl_or_NULL, mg_ctx, err, sizeof err);   rd_set_target(d, 1280, 720);
     frame_sink s;  rd_get_sink(d, &s);   frame_run(graph, time, 1280, 720, &s);   rd_present(d, win_w, win_h, x0, y0, x1, y1);

   CONFIGURATION: DRAW_STATIC, RD_MALLOC/RD_FREE (RD_MALLOC returns NULL on failure).

   LICENSE: BSD (the original code).
*/
#ifndef DRAW_H_INCLUDED
#define DRAW_H_INCLUDED

#include <cube/core/frame.h>
#include <cube/core/matgen.h>
#include <cube/core/mesh.h>
#include <cube/render/fx.h>
#include <cube/render/glr.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef RD_API
#ifdef DRAW_STATIC
#define RD_API static
#else
#define RD_API extern
#endif
#endif

typedef enum rd_result { RD_OK = 0, RD_ERR_ARGUMENT, RD_ERR_OUT_OF_MEMORY, RD_ERR_GL } rd_result;

typedef struct rd rd;

/* one cluster of a draw: what the plan records */
typedef struct rd_item {
  const frame_node *node;
  const mesh *mesh;
  mg_material *mtrl;
  const mg_shader *shader;
  int32_t mode, env, cluster, variant; /* variant: 0, or 1 for a matrix that mirrors */
  g_m34 mat;
} rd_item;

typedef struct rd_stats {
  uint32_t passes[8];        /* by FRAME_TARGET_* */
  uint32_t draws;            /* clusters drawn (planned when there is no GL) */
  uint32_t skipped_phase;    /* ModMtrl::SkipPhase said no */
  uint32_t skipped_material; /* a cluster without a ModMaterial (the original draws its default material: not ported) or one the port cannot make */
  uint32_t skipped_mode;     /* wire and shadow passes */
  uint32_t instanced_nodes;  /* Wz4Mesh::RenderInst: not ported */
  uint32_t effects, layers;  /* the main pass's Bloom/SSAO/DepthOfField and 2D layers */
  uint32_t effects_drawn;    /* the effects that changed the picture */
  uint32_t shaders, programs, programs_failed, textures, geometries;
  uint64_t geometry_bytes;   /* vertex and index data uploaded to the GPU */
  uint32_t geometry_lost;    /* a draw needed geometry that was not uploaded before the mesh's faces were freed (rd_keep_mesh): the draw is skipped */
  uint32_t gl_errors;
} rd_stats;

/* gl may be NULL: only the plan is made. `error` (may be NULL) receives the reason when it fails. */
RD_API rd_result rd_new(rd **out, glr *gl, mg_ctx *mg, char *error, size_t error_size);
RD_API void rd_free(rd *d);
/* The calls of frame_run. The pointers stay valid as long as `d`. */
RD_API void rd_get_sink(rd *d, frame_sink *sink);
RD_API const rd_stats *rd_get_stats(const rd *d);
/* The last problem (a program that does not link, a shader that cannot be made); "" when there is none. */
RD_API const char *rd_error(const rd *d);
/* RNLayer2D::Init's blend of the Blend parameter: sMBS_/sMBO_/sMBD_ words for colour and alpha (0xffffffff: the alpha as the colour) */
RD_API void rd_layer_blend(int32_t para_blend, uint32_t *color, uint32_t *alpha);
/* the post effects: with no GL they run as a plan (fx_set_recorder gets every quad) */
RD_API fx *rd_fx(rd *d);
/* which post effects and 2D layers are drawn (RD_FX_* bits; all of them at first): a debugging switch */
enum { RD_FX_BLOOM = 1, RD_FX_SSAO = 2, RD_FX_DOF = 4, RD_FX_LAYERS = 8, RD_FX_ALL = 15 };
RD_API void rd_set_effects(rd *d, unsigned mask);

/* the OpenGL state of a material for a draw (ModMtrl's flags and blend codes through Direct3D 9's meaning, see the header): pure, for the tests and for rd itself */
typedef struct rd_state {
  int z_test, z_write;
  unsigned int z_func;
  int cull;
  unsigned int cull_face;
  int blend;
  unsigned int src_rgb, dst_rgb, src_a, dst_a, op_rgb, op_a;
  float blend_color;
  int mask[4]; /* red, green, blue, alpha: 1 = written */
} rd_state;
RD_API void rd_material_state(const mg_material *m, int mirrored, rd_state *out);

/* the clusters of the pass in progress, or of the last one (the plan is reset when a pass begins) */
RD_API uint32_t rd_plan_count(const rd *d);
RD_API const rd_item *rd_plan_item(const rd *d, uint32_t i);
/* The constants a planned item sends (called from the frame's draw callback, while the control is in progress): the pixel and vertex stages' constant arrays
   (MG_PS_PARA*4 floats each, see mg_stage_fill) and the world matrix as the vertex shader reads it. Tests compare them with the original's. */
RD_API int rd_item_constants(rd *d, const rd_item *it, float *ps, float *vs, float model[12]);

/* ---- the GL part ---- */

/* the offscreen colour target (RGBA8) and its depth buffer; the picture of frame_run is in it */
RD_API rd_result rd_set_target(rd *d, int width, int height);
/* the framebuffer of the picture as it is now (the effects take turns on two; 0 without GL) */
RD_API unsigned int rd_target_fbo(const rd *d);
/* reads the picture back as RGBA bytes, top row first (width*height*4 bytes) */
RD_API rd_result rd_read_target(rd *d, uint8_t *rgba);
/* blits the picture into the window's framebuffer (the rectangle x0,y0..x1,y1 of the window, y down) */
RD_API void rd_present(rd *d, int win_w, int win_h, int x0, int y0, int x1, int y1);
/* Polls the GL error flag into the statistics (what the passes do at their end, for callers that drew outside them). */
RD_API void rd_poll_errors(rd *d);
/* Compiles the program of a shader now (it is otherwise made at its first draw); 0 on success, -1 when it does not compile or there is no GL. */
RD_API int rd_compile_shader(rd *d, const mg_shader *s);
/* Compiles the programs of every shader made so far; returns how many failed. */
RD_API int rd_compile_all(rd *d, uint32_t *compiled);
/* Makes the shader of every ModMaterial among the ops marked in marks[] (doc->n_ops entries) for every combination of pass (main, Z/normal), features
   (none, fog, fog + ground fog, all), directional and point light masks the tests' grid covers, and compiles it. *made counts the distinct shaders,
   *compiled those that linked; returns how many failed (to be made or to link), or -1 without GL. */
RD_API int rd_compile_grid(rd *d, const wz4_doc *doc, const uint8_t *marks, uint32_t *made, uint32_t *compiled);
/* Uploads every texture the document makes (the MakeTexture, MakeTexture2 and Import operators among the marked ones) now, so that no frame has to
   when the demo first shows one: a draw only uploads what it uses, and the 2D text layers appear between any two sampled times. Returns how many
   textures it made, or -1 without GL. */
RD_API int rd_upload_textures(rd *d, const wz4_doc *doc, const uint8_t *marks);
/* The drawer remembers which clusters of a mesh have faces (it asks the faces); call this for a mesh before its faces are freed (mop_drop_geometry's `keep`). */
RD_API void rd_keep_mesh(rd *d, const mesh *m);
/* Waits until the GPU has finished what was drawn (glFinish and a one-pixel read-back): a frame time measured around it is the frame's own. */
RD_API void rd_finish(rd *d);
/* Reproduces the reference recording where it differs from the original's shader text: the depth pass of the sin-mode sphere slicer (the 28 to 40 s scene) cuts no
   holes, so the SSAO of that scene sees solid surfaces. Off by default: the port follows the original's HLSL. Takes effect for programs made afterwards. */
RD_API void rd_set_z_solid_slicer(rd *d, int on);

#ifdef __cplusplus
}
#endif
#endif /* DRAW_H_INCLUDED */

#ifdef DRAW_IMPLEMENTATION
#ifndef DRAW_IMPLEMENTATION_DONE
#define DRAW_IMPLEMENTATION_DONE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef RD_MALLOC
#define RD_MALLOC(n) malloc(n)
#define RD_FREE(p)   free(p)
#endif

#include <cube/core/wz4_inputs.h>

#define RD__UNIT_VS 8 /* the vertex shader's textures use the units from here on */

typedef struct rd__prog {
  const mg_shader *sh;
  GLRuint id;
  int state; /* 0 not tried, 1 linked, 2 failed */
  GLRint loc_ps_para, loc_vs_para, loc_instmat;
} rd__prog;

typedef struct rd__tex {
  const bmp_texture *t;
  GLRuint id;
  int is_float;
} rd__tex;

typedef struct rd__sampler {
  int32_t flags, nearest;
  GLRuint id;
} rd__sampler;

typedef struct rd__geo {
  const mesh *m;
  int32_t cluster, geoindex;
  uint32_t fmt; /* hash of the vertex format */
  GLRuint vao, vbo, ibo;
  int32_t count;
  GLRenum itype;
} rd__geo;

/* what the plan needs to know about a mesh: which clusters have faces (the others have no geometry and are not drawn) */
typedef struct rd__meshinfo {
  const mesh *m;
  uint8_t *has_faces;
} rd__meshinfo;

struct rd {
  int z_solid_slicer;
  glr *gl;
  glr_funcs f;
  mg_ctx *mg;
  char error[320];
  rd_stats st;

  rd_item *plan;
  uint32_t n_plan, cap_plan;
  int mode;      /* the pass in progress */
  int gl_active; /* a pass of the main target is in progress */

  const frame_control *ctl;
  mg_env envs[FRAME_LIGHTENVS];
  uint32_t env_ready;

  rd__meshinfo *minfo;
  int n_minfo, cap_minfo;
  rd__prog *progs;
  int n_progs, cap_progs;
  rd__tex *texs;
  int n_texs, cap_texs;
  rd__sampler *samplers;
  int n_samplers, cap_samplers;
  rd__geo *geos;
  int n_geos, cap_geos;

  int tw, th;
  GLRuint fbos[2], colors[2], depth; /* the picture: two RGBA8 targets that the effects take turns on (fx.h), with one depth buffer */
  fx *fx;                            /* the post effects and the Z/normal target */
  unsigned fx_mask;                  /* RD_FX_* that are drawn */
  const char *skip;                  /* CUBE_SKIP_MATERIALS: a debugging switch */
  struct rd__quad {
    const frame_node *n;
    float q[16];
  } quads[32]; /* the Layer2D quads Prepare made, for the main pass */
  int n_quads;
  struct rd__lprog {
    GLRuint id;
    GLRint rect, uva, uvb, col, scr;
    int state;
  } lprog[4];    /* Layer2dMtrl: the permutation of the second texture's mix */
  GLRuint lvao;
  int zn_active; /* the Z/normal pass is drawing into its target */
  int trace;     /* CUBE_TRACE_DRAWS=0 in the environment: one line per cluster drawn on stderr; =1: and the pixel shader's constants */
};

static void rd__seterr(rd *d, const char *msg)
{
  size_t n = strlen(msg); /* a driver's log is cut to fit */
  if (n >= sizeof d->error) n = sizeof d->error - 1;
  memcpy(d->error, msg, n);
  d->error[n] = 0;
}

/* ---- the plan ---- */

static int rd__grow(void **arr, int n, int *cap, size_t esz)
{
  if (n < *cap) return 1;
  const int nc = *cap ? *cap * 2 : 16;
  void *p = RD_MALLOC((size_t)nc * esz);
  if (!p) return 0;
  if (n) memcpy(p, *arr, (size_t)n * esz);
  RD_FREE(*arr);
  *arr = p;
  *cap = nc;
  return 1;
}

static const rd__meshinfo *rd__mesh_info(rd *d, const mesh *m)
{
  for (int i = 0; i < d->n_minfo; i++)
    if (d->minfo[i].m == m) return &d->minfo[i];
  if (!rd__grow((void **)&d->minfo, d->n_minfo, &d->cap_minfo, sizeof(rd__meshinfo))) return NULL;
  uint8_t *has = (uint8_t *)RD_MALLOC(m->n_clusters ? m->n_clusters : 1);
  if (!has) return NULL;
  memset(has, 0, m->n_clusters ? m->n_clusters : 1);
  for (uint32_t i = 0; i < m->n_faces; i++)
    if (m->faces[i].cluster >= 0 && (uint32_t)m->faces[i].cluster < m->n_clusters) has[m->faces[i].cluster] = 1;
  rd__meshinfo *mi = &d->minfo[d->n_minfo++];
  mi->m = m;
  mi->has_faces = has;
  return mi;
}

static void rd__plan_reset(rd *d) { d->n_plan = 0; }

static rd_item *rd__plan_add(rd *d)
{
  if (d->n_plan >= d->cap_plan) {
    const uint32_t nc = d->cap_plan ? d->cap_plan * 2 : 64;
    rd_item *p = (rd_item *)RD_MALLOC((size_t)nc * sizeof(rd_item));
    if (!p) return NULL;
    if (d->n_plan) memcpy(p, d->plan, (size_t)d->n_plan * sizeof(rd_item));
    RD_FREE(d->plan);
    d->plan = p;
    d->cap_plan = nc;
  }
  return &d->plan[d->n_plan++];
}

static int rd__node_env(const frame_node *n)
{
  const int w = n->cls ? wz4_field_word(n->cls, "LightEnv") : -1;
  if (w < 0 || (uint32_t)w >= n->n_words) return 0;
  const int32_t e = (int32_t)n->para[w];
  return e < 0 ? 0 : (e >= FRAME_LIGHTENVS ? FRAME_LIGHTENVS - 1 : e);
}

static void rd__draw_item(rd *d, const rd_item *it);
static void rd__layer_draw(rd *d, const frame_node *n);

static void rd__draw_mesh(void *user, const frame_node *n, int mode, const g_m34 *mat, const uint8_t *tests, uint32_t n_clusters)
{
  rd *d = (rd *)user;
  const mesh *m = n->mesh;
  if (!m || !d->ctl) return;
  const int t = mode & FRAME_TARGET_MASK;
  if (t == FRAME_TARGET_WIRE || t == FRAME_TARGET_ZONLY) {
    d->st.skipped_mode++;
    return;
  }
  const rd__meshinfo *mi = rd__mesh_info(d, m);
  if (!mi) {
    rd__seterr(d, "out of memory");
    return;
  }
  const int env = rd__node_env(n);
  const frame_lightenv *le = &d->ctl->envs[env];
  const float det = g_m34_det3(mat);
  for (uint32_t c = 0; c < n_clusters && c < m->n_clusters; c++) {
    if (tests[c] == G_TEST_OUT || !mi->has_faces[c]) continue;
    const wz4_op *op = (const wz4_op *)m->clusters[c].mtrl;
    mg_material *mtrl = NULL;
    if (!op || mg_material_get(d->mg, op, &mtrl) != MG_OK) {
      d->st.skipped_material++;
      if (op) rd__seterr(d, mg_error(d->mg));
      continue;
    }
    if (mg_skip_phase(mtrl, mode, env, -1)) {
      d->st.skipped_phase++;
      continue;
    }
    mg_info info;
    mg_info_make(mtrl, le, env, (mode & FRAME_TARGET_MASK) | MG_MATRIX_ONE, &info);
    const mg_shader *sh = NULL;
    if (mg_shader_get(d->mg, mtrl, &info, &sh) != MG_OK) {
      d->st.skipped_material++;
      rd__seterr(d, mg_error(d->mg));
      continue;
    }
    rd_item *it = rd__plan_add(d);
    if (!it) {
      rd__seterr(d, "out of memory");
      return;
    }
    it->node = n;
    it->mesh = m;
    it->mtrl = mtrl;
    it->shader = sh;
    it->mode = t;
    it->env = env;
    it->cluster = (int32_t)c;
    it->variant = det > 0 ? 0 : 1;
    it->mat = *mat;
    d->st.draws++;
    if (d->gl) rd__draw_item(d, it);
  }
}

/* ---- GL: the target ---- */

/* the picture's target and the control's window of it (the target spec of a camera) */
static GLRuint rd__fbo(const rd *d) { return d->fx ? fx_screen_fbo(d->fx) : d->fbos[0]; }

static void rd__bind_main(rd *d)
{
  const glr_funcs *f = &d->f;
  const frame_control *c = d->ctl;
  f->glBindFramebuffer(GLR_FRAMEBUFFER, rd__fbo(d));
  const int x = c->window[0], w = c->window[2] - c->window[0], h = c->window[3] - c->window[1];
  const int y = d->th - c->window[3];
  f->glViewport(x, y, w, h);
  f->glEnable(GLR_SCISSOR_TEST);
  f->glScissor(x, y, w, h);
}

static void rd__control(void *user, const frame_control *c)
{
  rd *d = (rd *)user;
  d->ctl = c;
  d->env_ready = 0;
  d->n_quads = 0;
  if (d->trace)
    fprintf(stderr, "control window %d,%d..%d,%d rf=%u clear=%d col=%08x\n", c->window[0], c->window[1], c->window[2], c->window[3], c->render_flags,
            c->clear_flags, (unsigned)c->clear_color);
  if (d->fx) fx_control_begin(d->fx);
  if (!d->gl || !d->fbos[0]) return;
  const glr_funcs *f = &d->f;
  rd__bind_main(d);
  f->glColorMask(1, 1, 1, 1);
  f->glDepthMask(1);
  f->glClearColor((float)((c->clear_color >> 16) & 255) / 255.0f, (float)((c->clear_color >> 8) & 255) / 255.0f, (float)(c->clear_color & 255) / 255.0f,
                  (float)((c->clear_color >> 24) & 255) / 255.0f);
  GLRuint bits = 0;
  if (c->clear_flags & FRAME_CLEAR_COLOR) bits |= GLR_COLOR_BUFFER_BIT;
  if (c->clear_flags & FRAME_CLEAR_Z) bits |= GLR_DEPTH_BUFFER_BIT;
  if (bits) f->glClear(bits);
  f->glFrontFace(GLR_CW);
}

static void rd__control_end(void *user, const frame_control *c)
{
  rd *d = (rd *)user;
  (void)c;
  d->ctl = NULL;
  if (d->fx) fx_control_end(d->fx);
  if (d->gl) {
    d->f.glDisable(GLR_SCISSOR_TEST);
    if (glr_poll_error(d->gl)) d->st.gl_errors++;
  }
}

static void rd__pass(void *user, int mode, int begin)
{
  rd *d = (rd *)user;
  const int t = mode & FRAME_TARGET_MASK;
  if (d->trace) fprintf(stderr, "pass %d %s\n", t, begin ? "begin" : "end");
  if (begin) {
    d->mode = t;
    d->st.passes[t & 7]++;
    rd__plan_reset(d);
    d->zn_active = 0;
    if (d->fx && (!d->gl || d->fbos[0]) && t == FRAME_TARGET_ZNORMAL) d->zn_active = fx_ztarget_begin(d->fx);
  } else {
    if (d->zn_active) {
      /* Wz4RenderContext::RenderControl: the low-res copy for the effects that ask for it, then the picture's target again */
      fx_ztarget_end(d->fx, d->ctl && (d->ctl->render_flags & FRAME_RF_ZLOWRES));
      if (d->gl) rd__bind_main(d);
    }
    d->zn_active = 0;
    d->mode = 0;
  }
}

static void rd__draw_instances(void *user, const frame_node *n, int mode)
{
  rd *d = (rd *)user;
  (void)n;
  (void)mode;
  d->st.instanced_nodes++;
}
static void rd__effect(void *user, const frame_node *n)
{
  rd *d = (rd *)user;
  d->st.effects++;
  const unsigned bit = n->kind == FRAME_BLOOM ? RD_FX_BLOOM : n->kind == FRAME_SSAO ? RD_FX_SSAO : RD_FX_DOF;
  if ((d->fx_mask & bit) && d->fx && d->ctl && d->ctl->view && fx_effect(d->fx, n, d->ctl->view)) {
    d->st.effects_drawn++;
    if (d->gl) rd__bind_main(d); /* the picture is the other target now, and the effects left their own viewport */
  }
  if (d->trace) {
    fprintf(stderr, "effect op=%u.%u kind=%d", n->id / 100000, n->id % 100000, (int)n->kind);
    for (int i = 0; i < n->cls->n_fields; i++) {
      const wz4_field_info *fi = &n->cls->fields[i];
      fprintf(stderr, " %s=", fi->name);
      for (int k = 0; k < fi->words && k < 4; k++) {
        const uint32_t w = n->para[fi->word + k];
        if (fi->kind == WZ4_FIELD_FLOAT)
          fprintf(stderr, "%s%g", k ? "," : "", (double)wz4_word_float(w));
        else
          fprintf(stderr, "%s%d", k ? "," : "", (int)w);
      }
    }
    fputc('\n', stderr);
  }
}
static void rd__layer_quad(void *user, const frame_node *n, const float q[16])
{
  rd *d = (rd *)user;
  int i = 0;
  while (i < d->n_quads && d->quads[i].n != n) i++;
  if (i == d->n_quads) {
    if (i >= 32) return;
    d->n_quads++;
  }
  d->quads[i].n = n;
  memcpy(d->quads[i].q, q, 16 * sizeof(float));
}

static void rd__layer(void *user, const frame_node *n)
{
  rd *d = (rd *)user;
  d->st.layers++;
  if (d->gl && d->fbos[0] && (d->fx_mask & RD_FX_LAYERS)) rd__layer_draw(d, n);
  if (d->trace) {
    fprintf(stderr, "layer tex %dx%d", (int)n->tex_w, (int)n->tex_h);
    for (int i = 0; i < n->cls->n_fields; i++) {
      const wz4_field_info *fi = &n->cls->fields[i];
      fprintf(stderr, " %s=", fi->name);
      for (int k = 0; k < fi->words && k < 4; k++) {
        const uint32_t w = n->para[fi->word + k];
        if (fi->kind == WZ4_FIELD_FLOAT)
          fprintf(stderr, "%s%g", k ? "," : "", (double)wz4_word_float(w));
        else
          fprintf(stderr, "%s%d", k ? "," : "", (int)w);
      }
    }
    fputc('\n', stderr);
  }
}

RD_API void rd_get_sink(rd *d, frame_sink *s)
{
  memset(s, 0, sizeof *s);
  s->user = d;
  s->control = rd__control;
  s->control_end = rd__control_end;
  s->pass = rd__pass;
  s->draw_mesh = rd__draw_mesh;
  s->draw_instances = rd__draw_instances;
  s->effect = rd__effect;
  s->layer_draw = rd__layer;
  s->layer_quad = rd__layer_quad;
}

RD_API const rd_stats *rd_get_stats(const rd *d) { return d ? &d->st : NULL; }
RD_API const char *rd_error(const rd *d) { return d ? d->error : ""; }
RD_API fx *rd_fx(rd *d) { return d ? d->fx : NULL; }
RD_API void rd_set_effects(rd *d, unsigned mask)
{
  if (d) d->fx_mask = mask & RD_FX_ALL;
}
RD_API uint32_t rd_plan_count(const rd *d) { return d ? d->n_plan : 0; }
RD_API const rd_item *rd_plan_item(const rd *d, uint32_t i) { return d && i < d->n_plan ? &d->plan[i] : NULL; }

/* ---- GL: textures ---- */

static GLRuint rd__texture_get(rd *d, const bmp_texture *t)
{
  for (int i = 0; i < d->n_texs; i++)
    if (d->texs[i].t == t) return d->texs[i].id;
  if (!rd__grow((void **)&d->texs, d->n_texs, &d->cap_texs, sizeof(rd__tex))) return 0;
  const glr_funcs *f = &d->f;
  const int fmt = t->format & BMP_TEX_FORMAT;
  if (fmt != BMP_TEX_ARGB8888 && fmt != BMP_TEX_I8 && fmt != BMP_TEX_A8 && fmt != BMP_TEX_R32F) {
    rd__seterr(d, "a texture format the drawer does not upload");
    return 0;
  }
  GLRuint id = 0;
  f->glGenTextures(1, &id);
  f->glBindTexture(GLR_TEXTURE_2D, id);
  f->glPixelStorei(GLR_UNPACK_ALIGNMENT, 1);
  f->glTexParameteri(GLR_TEXTURE_2D, GLR_TEXTURE_MAX_LEVEL, t->mipmaps > 0 ? t->mipmaps - 1 : 0);
  for (int32_t lv = 0; lv < t->mipmaps; lv++) {
    size_t off = 0, bytes = 0;
    int32_t w = 0, h = 0;
    if (!bmp_texture_level(t, lv, &off, &w, &h, &bytes)) break;
    const uint8_t *src = t->data + off;
    if (fmt == BMP_TEX_R32F) {
      f->glTexImage2D(GLR_TEXTURE_2D, lv, (GLRint)GLR_R32F, w, h, 0, GLR_RED, GLR_FLOAT, src);
    } else {
      const size_t n = (size_t)w * (size_t)h;
      uint8_t *px = (uint8_t *)RD_MALLOC(n * 4);
      if (!px) {
        f->glDeleteTextures(1, &id);
        return 0;
      }
      for (size_t i = 0; i < n; i++) {
        if (fmt == BMP_TEX_ARGB8888) { /* bytes B G R A in memory */
          px[i * 4 + 0] = src[i * 4 + 2];
          px[i * 4 + 1] = src[i * 4 + 1];
          px[i * 4 + 2] = src[i * 4 + 0];
          px[i * 4 + 3] = src[i * 4 + 3];
        } else if (fmt == BMP_TEX_I8) { /* Direct3D's L8: (l, l, l, 1) */
          px[i * 4 + 0] = px[i * 4 + 1] = px[i * 4 + 2] = src[i];
          px[i * 4 + 3] = 255;
        } else { /* A8: (0, 0, 0, a) */
          px[i * 4 + 0] = px[i * 4 + 1] = px[i * 4 + 2] = 0;
          px[i * 4 + 3] = src[i];
        }
      }
      f->glTexImage2D(GLR_TEXTURE_2D, lv, (GLRint)GLR_RGBA8, w, h, 0, GLR_RGBA, GLR_UNSIGNED_BYTE, px);
      RD_FREE(px);
    }
  }
  rd__tex *e = &d->texs[d->n_texs++];
  e->t = t;
  e->id = id;
  e->is_float = fmt == BMP_TEX_R32F;
  d->st.textures++;
  return id;
}

static GLRenum rd__wrap(int32_t flags, int32_t clamp_bit, int32_t mirror_bit, int32_t mask)
{
  const int32_t a = flags & mask;
  if (a == clamp_bit) return GLR_CLAMP_TO_EDGE;
  if (a == mirror_bit) return GLR_MIRRORED_REPEAT;
  if (a == mask) return GLR_CLAMP_TO_EDGE; /* border: no border colour in ES 3.0 */
  return GLR_REPEAT;
}

static GLRuint rd__sampler_get(rd *d, int32_t flags, int nearest)
{
  for (int i = 0; i < d->n_samplers; i++)
    if (d->samplers[i].flags == flags && d->samplers[i].nearest == nearest) return d->samplers[i].id;
  if (!rd__grow((void **)&d->samplers, d->n_samplers, &d->cap_samplers, sizeof(rd__sampler))) return 0;
  const glr_funcs *f = &d->f;
  GLRuint id = 0;
  f->glGenSamplers(1, &id);
  GLRenum mn = GLR_LINEAR_MIPMAP_LINEAR, mg = GLR_LINEAR;
  switch (flags & 3) {
  case 2:
    mn = GLR_NEAREST_MIPMAP_NEAREST;
    mg = GLR_NEAREST;
    break;                                       /* sMTF_LEVEL0: point + point */
  case 3: mn = GLR_LINEAR_MIPMAP_NEAREST; break; /* LEVEL1: linear + point mip */
  default: break;                                /* LEVEL2 trilinear, LEVEL3 trilinear (+ anisotropy below) */
  }
  if (nearest) mn = mg = GLR_NEAREST;
  f->glSamplerParameteri(id, GLR_TEXTURE_MIN_FILTER, (GLRint)mn);
  f->glSamplerParameteri(id, GLR_TEXTURE_MAG_FILTER, (GLRint)mg);
  f->glSamplerParameteri(id, GLR_TEXTURE_WRAP_S, (GLRint)rd__wrap(flags, 0x10000000, 0x20000000, 0x30000000));
  f->glSamplerParameteri(id, GLR_TEXTURE_WRAP_T, (GLRint)rd__wrap(flags, 0x01000000, 0x02000000, 0x03000000));
  if ((flags & 3) == 1 && d->gl && glr_get_caps(d->gl)->ext_anisotropic) f->glSamplerParameterf(id, GLR_TEXTURE_MAX_ANISOTROPY, 8.0f);
  rd__sampler *s = &d->samplers[d->n_samplers++];
  s->flags = flags;
  s->nearest = nearest;
  s->id = id;
  return id;
}

/* ---- GL: programs ---- */

static rd__prog *rd__prog_get(rd *d, const mg_shader *sh)
{
  for (int i = 0; i < d->n_progs; i++)
    if (d->progs[i].sh == sh) return &d->progs[i];
  if (!rd__grow((void **)&d->progs, d->n_progs, &d->cap_progs, sizeof(rd__prog))) return NULL;
  rd__prog *p = &d->progs[d->n_progs++];
  memset(p, 0, sizeof *p);
  p->sh = sh;
  d->st.shaders++;
  return p;
}

static int rd__prog_link(rd *d, rd__prog *p)
{
  if (p->state) return p->state == 1 ? 0 : -1;
  char log[1024];
  const char *ps_text = p->sh->ps.glsl;
  char *patched = NULL;
  /* --z-solid-slicer: the depth pass of the sin-mode sphere slicer cuts no holes (what the reference recording shows, see doc/REFERENCE.md) */
  if (d->z_solid_slicer && p->sh->info.render_target == MG_TARGET_ZNORMAL && strstr(ps_text, "sin(") && strstr(ps_text, "discard;")) {
    patched = (char *)RD_MALLOC(strlen(ps_text) + 1);
    if (patched) {
      strcpy(patched, ps_text);
      for (char *q = patched; (q = strstr(q, "discard;")) != NULL; q += 8) memcpy(q, "       ;", 8);
      ps_text = patched;
    }
  }
  p->id = glr_program_create(d->gl, p->sh->vs.glsl, ps_text, log, sizeof log);
  RD_FREE(patched);
  if (!p->id) {
    p->state = 2;
    d->st.programs_failed++;
    rd__seterr(d, log);
    return -1;
  }
  const glr_funcs *f = &d->f;
  f->glUseProgram(p->id);
  p->loc_ps_para = f->glGetUniformLocation(p->id, "ps_para");
  p->loc_vs_para = f->glGetUniformLocation(p->id, "vs_para");
  p->loc_instmat = f->glGetUniformLocation(p->id, "instmat");
  char name[32];
  for (int i = 0; i < p->sh->ps.n_texs; i++) {
    snprintf(name, sizeof name, "ps_tex%d", i);
    const GLRint l = f->glGetUniformLocation(p->id, name);
    if (l >= 0) f->glUniform1i(l, i);
  }
  for (int i = 0; i < p->sh->vs.n_texs; i++) {
    snprintf(name, sizeof name, "vs_tex%d", i);
    const GLRint l = f->glGetUniformLocation(p->id, name);
    if (l >= 0) f->glUniform1i(l, RD__UNIT_VS + i);
  }
  p->state = 1;
  d->st.programs++;
  return 0;
}

RD_API void rd_poll_errors(rd *d)
{
  if (d && d->gl && glr_poll_error(d->gl)) d->st.gl_errors++;
}

RD_API int rd_compile_shader(rd *d, const mg_shader *s)
{
  if (!d || !d->gl || !s) return -1;
  rd__prog *p = rd__prog_get(d, s);
  return p ? rd__prog_link(d, p) : -1;
}

RD_API int rd_compile_all(rd *d, uint32_t *compiled)
{
  int failed = 0;
  uint32_t ok = 0;
  if (!d || !d->gl) return -1;
  for (int i = 0; i < d->n_progs; i++) {
    if (rd__prog_link(d, &d->progs[i]) == 0)
      ok++;
    else
      failed++;
  }
  if (compiled) *compiled = ok;
  return failed;
}

RD_API int rd_compile_grid(rd *d, const wz4_doc *doc, const uint8_t *marks, uint32_t *made, uint32_t *compiled)
{
  static const int targets[2] = { MG_TARGET_MAIN, MG_TARGET_ZNORMAL }, feats[4] = { 0, 1, 3, 7 }, dirs[3] = { 0, 2, 3 }, points[3] = { 0, 1, 3 };
  int failed = 0;
  if (!d || !d->gl || !doc || !marks) return -1;
  for (uint32_t i = 0; i < doc->n_ops; i++) {
    const wz4_op *op = doc->ops[i];
    if (!marks[i] || op->class_index != WZ4C_ModMtrl_ModMaterial) continue;
    mg_material *m = NULL;
    if (mg_material_get(d->mg, op, &m) != MG_OK) {
      failed++;
      rd__seterr(d, mg_error(d->mg));
      continue;
    }
    for (int t = 0; t < 2; t++)
      for (int f = 0; f < 4; f++)
        for (int a = 0; a < 3; a++)
          for (int b = 0; b < 3; b++) {
            frame_lightenv le;
            memset(&le, 0, sizeof le);
            le.features = feats[f];
            le.dir_light = (uint8_t)dirs[a];
            le.point_light = (uint8_t)points[b];
            mg_info info;
            mg_info_make(m, &le, 0, targets[t] | MG_MATRIX_ONE, &info);
            const mg_shader *sh = NULL;
            if (mg_shader_get(d->mg, m, &info, &sh) != MG_OK) {
              failed++;
              rd__seterr(d, mg_error(d->mg));
              continue;
            }
            rd__prog *p = rd__prog_get(d, sh);
            if (!p || (p->state == 0 && rd__prog_link(d, p) != 0)) failed++;
          }
  }
  uint32_t ok = 0;
  for (int i = 0; i < d->n_progs; i++) ok += d->progs[i].state == 1;
  if (made) *made = (uint32_t)d->n_progs;
  if (compiled) *compiled = ok;
  return failed;
}

RD_API void rd_set_z_solid_slicer(rd *d, int on)
{
  if (d) d->z_solid_slicer = on != 0;
}

RD_API void rd_finish(rd *d)
{
  if (!d || !d->gl || !d->fbos[0]) return;
  const glr_funcs *f = &d->f;
  f->glFinish();
  /* glFinish is only a flush in a browser: reading a pixel of the picture is what makes the call wait for the GPU everywhere */
  uint8_t px[4];
  f->glBindFramebuffer(GLR_FRAMEBUFFER, rd__fbo(d));
  f->glReadPixels(0, 0, 1, 1, GLR_RGBA, GLR_UNSIGNED_BYTE, px);
  f->glBindFramebuffer(GLR_FRAMEBUFFER, 0);
}

RD_API void rd_keep_mesh(rd *d, const mesh *m)
{
  if (d && m) (void)rd__mesh_info(d, m);
}

RD_API int rd_upload_textures(rd *d, const wz4_doc *doc, const uint8_t *marks)
{
  if (!d || !d->gl || !doc || !marks) return -1;
  bop_cache *bc = mg_ctx_bitmaps(d->mg);
  int made = 0;
  for (uint32_t i = 0; i < doc->n_ops; i++) {
    const wz4_op *op = doc->ops[i];
    const int ci = op->class_index;
    if (!marks[op->id] || (ci != WZ4C_Texture2D_MakeTexture && ci != WZ4C_Texture2D_MakeTexture2 && ci != WZ4C_Texture2D_Import)) continue;
    const bmp_texture *t = NULL;
    if (bop_calc_texture(bc, op, &t) != BMP_OK || !t) continue;
    const int before = d->n_texs;
    if (rd__texture_get(d, t)) made += d->n_texs - before;
  }
  return made;
}

/* ---- GL: geometry (Wz4Mesh::ChargeSolid for one cluster) ---- */

static uint32_t rd__fmt_hash(const uint32_t *fmt)
{
  uint32_t h = 2166136261u;
  for (; *fmt; fmt++) {
    h ^= *fmt;
    h *= 16777619u;
  }
  return h;
}

static int rd__fmt_stride(const uint32_t *fmt)
{
  int s = 0;
  for (; *fmt; fmt++) {
    switch (*fmt) {
    case 0x0201u:
    case 0x0202u:
    case 0x0203u: s += 12; break;
    case 0x0502u: s += 4; break;
    case 0x010cu:
    case 0x010du: s += 8; break;
    default: return -1;
    }
  }
  return s;
}

static rd__geo *rd__geo_get(rd *d, const mesh *m, int32_t cluster, int geoindex, const uint32_t *fmt)
{
  const uint32_t fh = rd__fmt_hash(fmt);
  for (int i = 0; i < d->n_geos; i++) {
    rd__geo *g = &d->geos[i];
    /* the depth pass and the main pass ask for the same cluster, mostly in the same vertex format: one upload serves both (the data depends on the format only) */
    if (g->m == m && g->cluster == cluster && g->fmt == fh) return g;
  }
  const int stride = rd__fmt_stride(fmt);
  if (stride < 0) {
    rd__seterr(d, "a vertex format the drawer does not know");
    return NULL;
  }
  if (!rd__grow((void **)&d->geos, d->n_geos, &d->cap_geos, sizeof(rd__geo))) return NULL;

  /* the cluster's faces as triangle fans, the vertices in order of first use */
  uint32_t ic = 0;
  for (uint32_t i = 0; i < m->n_faces; i++)
    if (m->faces[i].cluster == cluster) ic += (uint32_t)(m->faces[i].count - 2) * 3u;
  if (ic == 0) {
    const rd__meshinfo *mi = rd__mesh_info(d, m);
    if (mi && cluster >= 0 && (uint32_t)cluster < m->n_clusters && mi->has_faces[cluster]) d->st.geometry_lost++;
    return NULL;
  }
  int32_t *map = (int32_t *)RD_MALLOC((size_t)m->n_vertices * sizeof(int32_t) + 1);
  int32_t *rev = (int32_t *)RD_MALLOC((size_t)m->n_vertices * sizeof(int32_t) + 1);
  uint32_t *il = (uint32_t *)RD_MALLOC((size_t)ic * sizeof(uint32_t));
  if (!map || !rev || !il) {
    RD_FREE(map);
    RD_FREE(rev);
    RD_FREE(il);
    return NULL;
  }
  for (uint32_t i = 0; i < m->n_vertices; i++) map[i] = -1;
  uint32_t vc = 0, k = 0;
  for (uint32_t i = 0; i < m->n_faces; i++) {
    const mesh_face *fc = &m->faces[i];
    if (fc->cluster != cluster) continue;
    for (int j = 2; j < fc->count; j++) {
      const int32_t tri[3] = { fc->vertex[0], fc->vertex[j - 1], fc->vertex[j] };
      for (int q = 0; q < 3; q++) {
        const int32_t v = tri[q];
        if (map[v] < 0) {
          map[v] = (int32_t)vc;
          rev[vc++] = v;
        }
        il[k++] = (uint32_t)map[v];
      }
    }
  }
  uint8_t *vb = (uint8_t *)RD_MALLOC((size_t)vc * (size_t)stride);
  const int wide = ic > 65534;
  uint8_t *ib = (uint8_t *)RD_MALLOC((size_t)ic * (wide ? 4u : 2u));
  if (!vb || !ib) {
    RD_FREE(vb);
    RD_FREE(ib);
    RD_FREE(map);
    RD_FREE(rev);
    RD_FREE(il);
    return NULL;
  }
  for (uint32_t i = 0; i < vc; i++) {
    const mesh_vertex *v = &m->vertices[rev[i]];
    float *fp = (float *)(vb + (size_t)i * (size_t)stride);
    uint32_t *up;
    for (const uint32_t *ds = fmt; *ds; ds++) {
      switch (*ds) {
      case 0x0201u:
        fp[0] = v->pos.x;
        fp[1] = v->pos.y;
        fp[2] = v->pos.z;
        fp += 3;
        break;
      case 0x0202u:
        fp[0] = v->normal.x;
        fp[1] = v->normal.y;
        fp[2] = v->normal.z;
        fp += 3;
        break;
      case 0x0203u:
        fp[0] = v->tangent.x;
        fp[1] = v->tangent.y;
        fp[2] = v->tangent.z;
        fp += 3;
        break;
      case 0x0502u: {
        float nx = v->normal.x * 127.0f + 128.0f, ny = v->normal.y * 127.0f + 128.0f, nz = v->normal.z * 127.0f + 128.0f;
        nx = nx < 0 ? 0 : (nx > 254 ? 254 : nx);
        ny = ny < 0 ? 0 : (ny > 254 ? 254 : ny);
        nz = nz < 0 ? 0 : (nz > 254 ? 254 : nz);
        up = (uint32_t *)fp;
        *up = (uint32_t)(int)nx | ((uint32_t)(int)ny << 8) | ((uint32_t)(int)nz << 16);
        fp += 1;
        break;
      }
      case 0x010cu:
        fp[0] = v->u0;
        fp[1] = v->v0;
        fp += 2;
        break;
      case 0x010du:
        fp[0] = v->u1;
        fp[1] = v->v1;
        fp += 2;
        break;
      default: break;
      }
    }
  }
  for (uint32_t i = 0; i < ic; i++) {
    if (wide)
      ((uint32_t *)ib)[i] = il[i];
    else
      ((uint16_t *)ib)[i] = (uint16_t)il[i];
  }
  const glr_funcs *f = &d->f;
  rd__geo *g = &d->geos[d->n_geos];
  memset(g, 0, sizeof *g);
  g->m = m;
  g->cluster = cluster;
  g->geoindex = geoindex;
  g->fmt = fh;
  g->count = (int32_t)ic;
  g->itype = wide ? GLR_UNSIGNED_INT : GLR_UNSIGNED_SHORT;
  f->glGenVertexArrays(1, &g->vao);
  f->glBindVertexArray(g->vao);
  f->glGenBuffers(1, &g->vbo);
  f->glBindBuffer(GLR_ARRAY_BUFFER, g->vbo);
  f->glBufferData(GLR_ARRAY_BUFFER, (GLRsizeiptr)((size_t)vc * (size_t)stride), vb, GLR_STATIC_DRAW);
  f->glGenBuffers(1, &g->ibo);
  f->glBindBuffer(GLR_ELEMENT_ARRAY_BUFFER, g->ibo);
  f->glBufferData(GLR_ELEMENT_ARRAY_BUFFER, (GLRsizeiptr)((size_t)ic * (wide ? 4u : 2u)), ib, GLR_STATIC_DRAW);
  size_t off = 0;
  for (const uint32_t *ds = fmt; *ds; ds++) {
    GLRuint loc = 0;
    GLRint n = 3;
    GLRenum type = GLR_FLOAT;
    size_t size = 12;
    switch (*ds) {
    case 0x0201u: loc = 0; break;
    case 0x0202u: loc = 1; break;
    case 0x0203u: loc = 2; break;
    case 0x0502u:
      loc = 1;
      n = 4;
      type = GLR_UNSIGNED_BYTE;
      size = 4;
      break;
    case 0x010cu:
      loc = 3;
      n = 2;
      size = 8;
      break;
    case 0x010du:
      loc = 4;
      n = 2;
      size = 8;
      break;
    default: break;
    }
    f->glEnableVertexAttribArray(loc);
    f->glVertexAttribPointer(loc, n, type, 0, stride, (const void *)off);
    off += size;
  }
  f->glBindVertexArray(0);
  RD_FREE(vb);
  RD_FREE(ib);
  RD_FREE(map);
  RD_FREE(rev);
  RD_FREE(il);
  d->n_geos++;
  d->st.geometries++;
  d->st.geometry_bytes += (uint64_t)vc * (uint64_t)stride + (uint64_t)ic * (wide ? 4u : 2u);
  return g;
}

/* ---- GL: the state of a material and the draw ---- */

static GLRenum rd__blend_factor(uint32_t v)
{
  switch (v) {
  case 1: return GLR_ZERO;
  case 2: return GLR_ONE;
  case 3: return GLR_SRC_COLOR;
  case 4: return GLR_ONE_MINUS_SRC_COLOR;
  case 5: return GLR_SRC_ALPHA;
  case 6: return GLR_ONE_MINUS_SRC_ALPHA;
  case 7: return GLR_DST_ALPHA;
  case 8: return GLR_ONE_MINUS_DST_ALPHA;
  case 9: return GLR_DST_COLOR;
  case 10: return GLR_ONE_MINUS_DST_COLOR;
  case 11: return GLR_SRC_ALPHA_SATURATE;
  case 14: return GLR_CONSTANT_COLOR;
  case 15: return GLR_ONE_MINUS_CONSTANT_COLOR;
  default: return GLR_ONE;
  }
}

static GLRenum rd__blend_op(uint32_t v)
{
  switch (v) {
  case 2: return GLR_FUNC_SUBTRACT;
  case 3: return GLR_FUNC_REVERSE_SUBTRACT;
  case 4: return GLR_MIN;
  case 5: return GLR_MAX;
  default: return GLR_FUNC_ADD;
  }
}

RD_API void rd_material_state(const mg_material *m, int mirrored, rd_state *o)
{
  const uint32_t fl = mg_material_flags(m);
  const uint32_t bc = mg_material_blend_color(m), ba = mg_material_blend_alpha(m);
  memset(o, 0, sizeof *o);
  /* z (ModMtrl's flags: sMTRL_ZREAD 1, ZWRITE 2; the function is the material's, less-equal) */
  switch (fl & MG_MTRL_ZMASK) {
  case 0: break;
  case MG_MTRL_ZREAD:
    o->z_test = 1;
    o->z_func = GLR_LEQUAL;
    break;
  case MG_MTRL_ZWRITE:
    o->z_test = 1;
    o->z_write = 1;
    o->z_func = GLR_ALWAYS;
    break;
  default:
    o->z_test = 1;
    o->z_write = 1;
    o->z_func = GLR_LEQUAL;
    break;
  }
  /* cull: ON culls what Direct3D calls counter-clockwise (the back face, as the front face is clockwise), INV the other; a mirroring matrix swaps them */
  uint32_t cull = fl & MG_MTRL_CULLMASK;
  if (mirrored && (cull == MG_MTRL_CULLON || cull == MG_MTRL_CULLINV)) cull ^= MG_MTRL_CULLON ^ MG_MTRL_CULLINV;
  if (cull == MG_MTRL_CULLON || cull == MG_MTRL_CULLINV) {
    o->cull = 1;
    o->cull_face = cull == MG_MTRL_CULLON ? GLR_BACK : GLR_FRONT;
  }
  o->mask[0] = (fl & MG_MTRL_MSK_RED) ? 0 : 1;
  o->mask[1] = (fl & MG_MTRL_MSK_GREEN) ? 0 : 1;
  o->mask[2] = (fl & MG_MTRL_MSK_BLUE) ? 0 : 1;
  o->mask[3] = (fl & MG_MTRL_MSK_ALPHA) ? 0 : 1;
  if (bc) {
    o->blend = 1;
    const uint32_t sa = ba == 0xffffffffu ? bc : ba;
    o->src_rgb = rd__blend_factor(bc & 15u);
    o->dst_rgb = rd__blend_factor((bc >> 16) & 15u);
    o->src_a = rd__blend_factor(sa & 15u);
    o->dst_a = rd__blend_factor((sa >> 16) & 15u);
    o->op_rgb = rd__blend_op((bc >> 8) & 7u);
    o->op_a = rd__blend_op((sa >> 8) & 7u);
    int ref = 0;
    mg_material_alpha_test(m, &ref);
    o->blend_color = (float)(ref & 255) / 255.0f; /* BlendFactor = AlphaRef in every byte */
  }
}

static void rd__set_state(rd *d, const mg_material *m, int variant)
{
  const glr_funcs *f = &d->f;
  rd_state s;
  rd_material_state(m, variant, &s);
  if (s.z_test) {
    f->glEnable(GLR_DEPTH_TEST);
    f->glDepthMask((GLRboolean)s.z_write);
    f->glDepthFunc(s.z_func);
  } else {
    f->glDisable(GLR_DEPTH_TEST);
  }
  if (s.cull) {
    f->glEnable(GLR_CULL_FACE);
    f->glCullFace(s.cull_face);
  } else {
    f->glDisable(GLR_CULL_FACE);
  }
  f->glColorMask((GLRboolean)s.mask[0], (GLRboolean)s.mask[1], (GLRboolean)s.mask[2], (GLRboolean)s.mask[3]);
  if (s.blend) {
    f->glEnable(GLR_BLEND);
    f->glBlendFuncSeparate(s.src_rgb, s.dst_rgb, s.src_a, s.dst_a);
    f->glBlendEquationSeparate(s.op_rgb, s.op_a);
    f->glBlendColor(s.blend_color, s.blend_color, s.blend_color, s.blend_color);
  } else {
    f->glDisable(GLR_BLEND);
  }
}

/* the light environment of the control in progress, calculated once for the camera (ModLightEnv::Calc) */
static const mg_env *rd__env_get(rd *d, int index)
{
  if (!(d->env_ready & (1u << index))) {
    mg_env_from_lightenv(&d->envs[index], &d->ctl->envs[index]);
    mg_env_calc(&d->envs[index], d->ctl->view);
    d->env_ready |= 1u << index;
  }
  return &d->envs[index];
}

RD_API int rd_item_constants(rd *d, const rd_item *it, float *ps, float *vs, float model[12])
{
  if (!d || !it || !d->ctl || !it->shader || it->env < 0 || it->env >= FRAME_LIGHTENVS) return 0;
  const mg_env *env = rd__env_get(d, it->env);
  mg_stage_fill(&it->shader->ps, env, ps);
  mg_stage_fill(&it->shader->vs, env, vs);
  mg_model_rows(&it->mat, model);
  return 1;
}

static void rd__draw_item(rd *d, const rd_item *it)
{
  if (!d->fbos[0]) return;
  if (it->mode == FRAME_TARGET_ZNORMAL && !d->zn_active) return; /* no target for it: it must never land in the picture */
  if (d->skip) {                                                 /* CUBE_SKIP_MATERIALS="name@x,y name@x,y": what the picture looks like without them */
    char nm[128];
    snprintf(nm, sizeof nm, "%s@%d,%d", mg_material_page_name(it->mtrl), mg_material_page_x(it->mtrl), mg_material_page_y(it->mtrl));
    if (strstr(d->skip, nm)) return;
  }
  const glr_funcs *f = &d->f;
  const mg_shader *sh = it->shader;
  rd__prog *p = rd__prog_get(d, sh);
  if (!p || rd__prog_link(d, p) != 0) return;
  const int geoindex = it->mode == FRAME_TARGET_MAIN ? 0 : 1;
  rd__geo *g = rd__geo_get(d, it->mesh, it->cluster, geoindex, sh->format);
  if (!g) return;

  const mg_env *env = rd__env_get(d, it->env);

  f->glUseProgram(p->id);
  float buf[MG_PS_PARA * 4];
  if (p->loc_ps_para >= 0) {
    mg_stage_fill(&sh->ps, env, buf);
    f->glUniform4fv(p->loc_ps_para, sh->ps.para_size, buf);
    if (d->trace > 2) fprintf(stderr, "---- pixel shader ----\n%s----\n", sh->ps.glsl);
    if (d->trace > 1)
      for (int i = 0; i < sh->ps.para_size; i++)
        fprintf(stderr, "  ps_para[%d] = %g %g %g %g\n", i, (double)buf[i * 4], (double)buf[i * 4 + 1], (double)buf[i * 4 + 2], (double)buf[i * 4 + 3]);
  }
  if (p->loc_vs_para >= 0) {
    mg_stage_fill(&sh->vs, env, buf);
    f->glUniform4fv(p->loc_vs_para, sh->vs.para_size, buf);
  }
  if (p->loc_instmat >= 0) {
    float rows[12];
    mg_model_rows(&it->mat, rows);
    f->glUniform4fv(p->loc_instmat, 3, rows);
  }
  for (int i = 0; i < sh->ps.n_texs; i++) {
    const mg_texref *t = &sh->ps.texs[i];
    const GLRuint id = rd__texture_get(d, t->tex);
    f->glActiveTexture(GLR_TEXTURE0 + (GLRenum)i);
    f->glBindTexture(GLR_TEXTURE_2D, id);
    int is_float = (t->tex->format & BMP_TEX_FORMAT) == BMP_TEX_R32F;
    f->glBindSampler((GLRuint)i, rd__sampler_get(d, t->flags, is_float && !glr_get_caps(d->gl)->float_linear));
  }
  for (int i = 0; i < sh->vs.n_texs; i++) {
    const mg_texref *t = &sh->vs.texs[i];
    const GLRuint id = rd__texture_get(d, t->tex);
    const GLRuint unit = (GLRuint)(RD__UNIT_VS + i);
    f->glActiveTexture(GLR_TEXTURE0 + unit);
    f->glBindTexture(GLR_TEXTURE_2D, id);
    int is_float = (t->tex->format & BMP_TEX_FORMAT) == BMP_TEX_R32F;
    f->glBindSampler(unit, rd__sampler_get(d, t->flags, is_float && !glr_get_caps(d->gl)->float_linear));
  }
  rd__set_state(d, it->mtrl, it->variant);
  if (d->trace)
    fprintf(stderr, "draw %s@%d,%d mode %d env %d cluster %d variant %d feat %x dir %x point %x ps_para %d vs_para %d tris %d\n",
            mg_material_page_name(it->mtrl), mg_material_page_x(it->mtrl), mg_material_page_y(it->mtrl), it->mode, it->env, it->cluster, it->variant,
            sh->info.features, sh->info.dir_light, sh->info.point_light, sh->ps.para_size, sh->vs.para_size, g->count / 3);
  f->glBindVertexArray(g->vao);
  f->glDrawElements(GLR_TRIANGLES, g->count, g->itype, NULL);
}

/* ---- Layer2D (RNLayer2D::Init/Render, Layer2dMtrl) ---- */

static const char rd__layer_vs[] = "#version 300 es\n"
                                   "uniform vec4 rect;\n"
                                   "uniform vec4 uva;\n"
                                   "uniform vec4 uvb;\n"
                                   "uniform vec4 col;\n"
                                   "uniform vec4 scr;\n"
                                   "out vec2 v_uv0;\n"
                                   "out vec2 v_uv1;\n"
                                   "out vec4 v_col;\n"
                                   "void main() {\n"
                                   "  vec2 s = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1));\n"
                                   "  vec2 p = mix(rect.xy, rect.zw, s);\n"
                                   "  v_uv0 = mix(uva.xy, uva.zw, s);\n"
                                   "  v_uv1 = mix(uvb.xy, uvb.zw, s);\n"
                                   "  v_col = col;\n"
                                   "  gl_Position = vec4(p.x / scr.x * 2.0 - 1.0, 1.0 - p.y / scr.y * 2.0, 0.0, 1.0);\n"
                                   "}\n";

/* T1 is the mix of the second texture: 0 off, 1 mul, 2 add, 3 sub (Layer2dMtrlPSPerm) */
static const char rd__layer_fs[] = "precision highp float;\n"
                                   "precision highp sampler2D;\n"
                                   "in vec2 v_uv0;\n"
                                   "in vec2 v_uv1;\n"
                                   "in vec4 v_col;\n"
                                   "out vec4 result;\n"
                                   "uniform sampler2D s0;\n"
                                   "uniform sampler2D s1;\n"
                                   "void main() {\n"
                                   "#if T1 == 0\n"
                                   "  result = v_col * texture(s0, v_uv0);\n"
                                   "#elif T1 == 1\n"
                                   "  result = v_col * (texture(s0, v_uv0) * texture(s1, v_uv1));\n"
                                   "#elif T1 == 2\n"
                                   "  result = v_col * (texture(s0, v_uv0) + texture(s1, v_uv1));\n"
                                   "#else\n"
                                   "  result = v_col * (texture(s0, v_uv0) - texture(s1, v_uv1));\n"
                                   "#endif\n"
                                   "}\n";

/* The blend of RNLayer2D::Init: Para.Blend & 15 picks one of 11 (the other five are sMB_OFF, as the original's array of 16 with 11 values leaves them), the bits
   0x30000 give the alpha channel a blend of its own. The values are those of graphics.hpp: sMBS_x | sMBO_x | sMBD_x. */
RD_API void rd_layer_blend(int32_t para_blend, uint32_t *color, uint32_t *alpha)
{
  enum {
    S0 = 1,
    S1 = 2,
    SDC = 9,
    SSA = 5,
    SDA = 7,
    SDAI = 8,
    OADD = 0x100,
    OSUBR = 0x300,
    D0 = 0x10000,
    D1 = 0x20000,
    DSC = 0x30000,
    DSCI = 0x40000,
    DSAI = 0x60000
  };
  const uint32_t blend[16] = { 0u,
                               S1 | OADD | DSAI,  /* sMB_PMALPHA */
                               S1 | OADD | D1,    /* sMB_ADD */
                               S1 | OSUBR | D1,   /* sMB_SUB */
                               SDC | OADD | D0,   /* sMB_MUL */
                               SDC | OADD | DSC,  /* sMB_MUL2 */
                               S1 | OADD | DSCI,  /* sMB_ADDSMOOTH */
                               SSA | OADD | DSAI, /* sMB_ALPHA */
                               S1 | OADD | DSCI,  /* monochrome */
                               SDA | OADD | D1,   /* add dest alpha */
                               SDAI | OADD | D1,  /* add inv dest alpha */
                               0u,
                               0u,
                               0u,
                               0u,
                               0u };
  uint32_t bc = blend[para_blend & 15];
  uint32_t ba = 0xffffffffu; /* sMB_SAMEASCOLOR */
  if (para_blend & 0x30000) {
    if (bc == 0u) bc = S1 | OADD | D0;
    if ((para_blend & 0x30000) == 0x10000) ba = S0 | OADD | D1;
    if ((para_blend & 0x30000) == 0x20000) ba = S0 | OADD | D0;
    if ((para_blend & 0x30000) == 0x30000) ba = S1 | OADD | DSAI;
  }
  *color = bc;
  *alpha = ba;
}

static struct rd__lprog *rd__layer_prog(rd *d, int t1)
{
  struct rd__lprog *p = &d->lprog[t1 & 3];
  if (p->state) return p->state == 1 ? p : NULL;
  p->state = 2;
  char fs[1024], log[512];
  snprintf(fs, sizeof fs, "#version 300 es\n#define T1 %d\n%s", t1, rd__layer_fs);
  p->id = glr_program_create(d->gl, rd__layer_vs, fs, log, sizeof log);
  if (!p->id) {
    rd__seterr(d, log);
    return NULL;
  }
  const glr_funcs *f = &d->f;
  f->glUseProgram(p->id);
  p->rect = f->glGetUniformLocation(p->id, "rect");
  p->uva = f->glGetUniformLocation(p->id, "uva");
  p->uvb = f->glGetUniformLocation(p->id, "uvb");
  p->col = f->glGetUniformLocation(p->id, "col");
  p->scr = f->glGetUniformLocation(p->id, "scr");
  f->glUniform1i(f->glGetUniformLocation(p->id, "s0"), 0);
  f->glUniform1i(f->glGetUniformLocation(p->id, "s1"), 1);
  p->state = 1;
  return p;
}

/* RNLayer2D::Render in the main pass: the quad Prepare made, in pixels of the target, drawn with the node's blend over the picture as it is */
static void rd__layer_draw(rd *d, const frame_node *n)
{
  const float *q = NULL;
  for (int i = 0; i < d->n_quads; i++)
    if (d->quads[i].n == n) q = d->quads[i].q;
  if (!q || !n->op || !d->ctl) return;
  const wz4_op *in[FRAME_MAX_INPUTS];
  uint32_t ni = 0;
  if (!wz4_op_inputs(n->op, in, FRAME_MAX_INPUTS, &ni) || ni < 1 || !in[0]) return;
  bop_cache *bop = mg_ctx_bitmaps(d->mg);
  const bmp_texture *tex[2] = { NULL, NULL };
  if (!bop || bop_calc_texture(bop, in[0], &tex[0]) != BMP_OK || !tex[0]) return;
  if (ni >= 2 && in[1] && bop_calc_texture(bop, in[1], &tex[1]) != BMP_OK) tex[1] = NULL;
  const int w_blend = wz4_field_word(n->cls, "Blend"), w_filter = wz4_field_word(n->cls, "Filter"), w_mix = wz4_field_word(n->cls, "Mix");
  if (w_blend < 0 || w_filter < 0 || w_mix < 0) return;
  const int32_t blend = (int32_t)n->para[w_blend], filter = (int32_t)n->para[w_filter], mix = (int32_t)n->para[w_mix];
  const int t1 = tex[1] ? (mix + 1) & 3 : 0; /* MixMode+1 selects T1Mul..T1Sub; a missing second texture is T1Off */
  struct rd__lprog *p = rd__layer_prog(d, t1);
  if (!p) return;
  const glr_funcs *f = &d->f;
  /* sConvertOldUvFlags: the address mode of the old flags to the new ones */
  int32_t flags = filter & ~0xf0;
  switch (filter & 0xf0) {
  case 0x10: flags |= 0x11000000; break;
  case 0x20: flags |= 0x22000000; break;
  case 0x30: flags |= 0x33000000; break;
  case 0x40: flags |= 0x33000000 | 0x80; break;
  case 0x50: flags |= 0x01000000; break;
  default: break;
  }
  uint32_t bc, ba;
  rd_layer_blend(blend, &bc, &ba);
  f->glUseProgram(p->id);
  for (int i = 0; i < (tex[1] ? 2 : 1); i++) {
    f->glActiveTexture(GLR_TEXTURE0 + (GLRuint)i);
    f->glBindTexture(GLR_TEXTURE_2D, rd__texture_get(d, tex[i]));
    f->glBindSampler((GLRuint)i, rd__sampler_get(d, flags, ((tex[i]->format & BMP_TEX_FORMAT) == BMP_TEX_R32F) && !glr_get_caps(d->gl)->float_linear));
  }
  uint32_t colbits;
  memcpy(&colbits, &q[13], 4);
  float col[4];
  fx_color(colbits, col);
  const float rect[4] = { q[0], q[1], q[2], q[3] }, uva[4] = { q[4], q[5], q[6], q[7] }, uvb[4] = { q[8], q[9], q[10], q[11] };
  const float scr[4] = { (float)(d->ctl->window[2] - d->ctl->window[0]), (float)(d->ctl->window[3] - d->ctl->window[1]), 0, 0 };
  f->glUniform4fv(p->rect, 1, rect);
  f->glUniform4fv(p->uva, 1, uva);
  f->glUniform4fv(p->uvb, 1, uvb);
  f->glUniform4fv(p->col, 1, col);
  f->glUniform4fv(p->scr, 1, scr);
  f->glDisable(GLR_DEPTH_TEST);
  f->glDisable(GLR_CULL_FACE);
  f->glColorMask(1, 1, 1, 1);
  if (bc) {
    const uint32_t sa = ba == 0xffffffffu ? bc : ba;
    f->glEnable(GLR_BLEND);
    f->glBlendFuncSeparate(rd__blend_factor(bc & 15u), rd__blend_factor((bc >> 16) & 15u), rd__blend_factor(sa & 15u), rd__blend_factor((sa >> 16) & 15u));
    f->glBlendEquationSeparate(rd__blend_op((bc >> 8) & 7u), rd__blend_op((sa >> 8) & 7u));
  } else {
    f->glDisable(GLR_BLEND);
  }
  if (!d->lvao) f->glGenVertexArrays(1, &d->lvao);
  f->glBindVertexArray(d->lvao);
  f->glDrawArrays(GLR_TRIANGLE_STRIP, 0, 4);
  f->glDisable(GLR_BLEND);
}

/* ---- the target ---- */

RD_API rd_result rd_set_target(rd *d, int width, int height)
{
  if (!d || width < 1 || height < 1) return RD_ERR_ARGUMENT;
  if (!d->gl) {
    d->tw = width;
    d->th = height;
    if (d->fx) fx_set_screen(d->fx, width, height, NULL, NULL);
    return RD_OK;
  }
  const glr_funcs *f = &d->f;
  if (d->fbos[0]) {
    for (int i = 0; i < 2; i++) {
      f->glDeleteFramebuffers(1, &d->fbos[i]);
      f->glDeleteTextures(1, &d->colors[i]);
    }
    f->glDeleteRenderbuffers(1, &d->depth);
    d->fbos[0] = d->fbos[1] = d->colors[0] = d->colors[1] = d->depth = 0;
  }
  f->glGenRenderbuffers(1, &d->depth);
  f->glBindRenderbuffer(GLR_RENDERBUFFER, d->depth);
  f->glRenderbufferStorage(GLR_RENDERBUFFER, GLR_DEPTH_COMPONENT24, width, height);
  GLRenum status = GLR_FRAMEBUFFER_COMPLETE;
  for (int i = 0; i < 2; i++) {
    f->glGenTextures(1, &d->colors[i]);
    f->glBindTexture(GLR_TEXTURE_2D, d->colors[i]);
    f->glTexParameteri(GLR_TEXTURE_2D, GLR_TEXTURE_MIN_FILTER, (GLRint)GLR_LINEAR);
    f->glTexParameteri(GLR_TEXTURE_2D, GLR_TEXTURE_MAG_FILTER, (GLRint)GLR_LINEAR);
    f->glTexImage2D(GLR_TEXTURE_2D, 0, (GLRint)GLR_RGBA8, width, height, 0, GLR_RGBA, GLR_UNSIGNED_BYTE, NULL);
    f->glGenFramebuffers(1, &d->fbos[i]);
    f->glBindFramebuffer(GLR_FRAMEBUFFER, d->fbos[i]);
    f->glFramebufferTexture2D(GLR_FRAMEBUFFER, GLR_COLOR_ATTACHMENT0, GLR_TEXTURE_2D, d->colors[i], 0);
    f->glFramebufferRenderbuffer(GLR_FRAMEBUFFER, GLR_DEPTH_ATTACHMENT, GLR_RENDERBUFFER, d->depth);
    if (f->glCheckFramebufferStatus(GLR_FRAMEBUFFER) != GLR_FRAMEBUFFER_COMPLETE) status = 0;
  }
  f->glBindFramebuffer(GLR_FRAMEBUFFER, 0);
  d->tw = width;
  d->th = height;
  if (d->fx) fx_set_screen(d->fx, width, height, d->colors, d->fbos);
  if (status != GLR_FRAMEBUFFER_COMPLETE) {
    rd__seterr(d, "the offscreen target is not complete");
    return RD_ERR_GL;
  }
  return RD_OK;
}

RD_API unsigned int rd_target_fbo(const rd *d) { return d ? rd__fbo(d) : 0; }

RD_API rd_result rd_read_target(rd *d, uint8_t *rgba)
{
  if (!d || !d->gl || !d->fbos[0] || !rgba) return RD_ERR_ARGUMENT;
  const glr_funcs *f = &d->f;
  f->glBindFramebuffer(GLR_FRAMEBUFFER, rd__fbo(d));
  f->glPixelStorei(GLR_UNPACK_ALIGNMENT, 1);
  f->glReadPixels(0, 0, d->tw, d->th, GLR_RGBA, GLR_UNSIGNED_BYTE, rgba);
  f->glBindFramebuffer(GLR_FRAMEBUFFER, 0);
  for (int a = 0, b = d->th - 1; a < b; a++, b--) { /* GL's rows run bottom up */
    uint8_t *ra = rgba + (size_t)a * (size_t)d->tw * 4, *rb = rgba + (size_t)b * (size_t)d->tw * 4;
    for (size_t i = 0; i < (size_t)d->tw * 4; i++) {
      const uint8_t t = ra[i];
      ra[i] = rb[i];
      rb[i] = t;
    }
  }
  return glr_poll_error(d->gl) ? RD_ERR_GL : RD_OK;
}

RD_API void rd_present(rd *d, int win_w, int win_h, int x0, int y0, int x1, int y1)
{
  if (!d || !d->gl || !d->fbos[0] || x1 <= x0 || y1 <= y0) return;
  const glr_funcs *f = &d->f;
  f->glDisable(GLR_SCISSOR_TEST);
  f->glBindFramebuffer(GLR_READ_FRAMEBUFFER, rd__fbo(d));
  f->glBindFramebuffer(GLR_DRAW_FRAMEBUFFER, 0);
  f->glColorMask(1, 1, 1, 1);
  f->glBlitFramebuffer(0, 0, d->tw, d->th, x0, win_h - y1, x1, win_h - y0, GLR_COLOR_BUFFER_BIT, GLR_LINEAR);
  f->glBindFramebuffer(GLR_FRAMEBUFFER, 0);
  (void)win_w;
}

/* ---- lifetime ---- */

RD_API rd_result rd_new(rd **out, glr *gl, mg_ctx *mg, char *error, size_t error_size)
{
  if (error && error_size) error[0] = 0;
  if (!out || !mg) return RD_ERR_ARGUMENT;
  *out = NULL;
  rd *d = (rd *)RD_MALLOC(sizeof *d);
  if (!d) {
    if (error && error_size) snprintf(error, error_size, "out of memory");
    return RD_ERR_OUT_OF_MEMORY;
  }
  memset(d, 0, sizeof *d);
  d->gl = gl;
  d->mg = mg;
  d->fx_mask = RD_FX_ALL;
  d->skip = getenv("CUBE_SKIP_MATERIALS");
  d->trace = getenv("CUBE_TRACE_DRAWS") ? atoi(getenv("CUBE_TRACE_DRAWS")) + 1 : 0;
  if (gl) glr_get_funcs(gl, &d->f);
  if (fx_new(&d->fx, gl, error, error_size) != FX_OK) {
    RD_FREE(d);
    return RD_ERR_OUT_OF_MEMORY;
  }
  *out = d;
  return RD_OK;
}

RD_API void rd_free(rd *d)
{
  if (!d) return;
  if (d->gl) {
    const glr_funcs *f = &d->f;
    for (int i = 0; i < d->n_progs; i++)
      if (d->progs[i].id) f->glDeleteProgram(d->progs[i].id);
    for (int i = 0; i < 4; i++)
      if (d->lprog[i].id) f->glDeleteProgram(d->lprog[i].id);
    if (d->lvao) f->glDeleteVertexArrays(1, &d->lvao);
    for (int i = 0; i < d->n_texs; i++) f->glDeleteTextures(1, &d->texs[i].id);
    for (int i = 0; i < d->n_samplers; i++) f->glDeleteSamplers(1, &d->samplers[i].id);
    for (int i = 0; i < d->n_geos; i++) {
      f->glDeleteVertexArrays(1, &d->geos[i].vao);
      f->glDeleteBuffers(1, &d->geos[i].vbo);
      f->glDeleteBuffers(1, &d->geos[i].ibo);
    }
    if (d->fbos[0]) {
      for (int i = 0; i < 2; i++) {
        f->glDeleteFramebuffers(1, &d->fbos[i]);
        f->glDeleteTextures(1, &d->colors[i]);
      }
      f->glDeleteRenderbuffers(1, &d->depth);
    }
  }
  fx_free(d->fx);
  for (int i = 0; i < d->n_minfo; i++) RD_FREE(d->minfo[i].has_faces);
  RD_FREE(d->minfo);
  RD_FREE(d->progs);
  RD_FREE(d->texs);
  RD_FREE(d->samplers);
  RD_FREE(d->geos);
  RD_FREE(d->plan);
  RD_FREE(d);
}

#endif /* DRAW_IMPLEMENTATION_DONE */
#endif /* DRAW_IMPLEMENTATION */
