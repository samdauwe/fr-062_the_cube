/* frame.h - the render graph of the production and what it does for one frame - single-header C99 library (stb style)

   Builds the tree of render nodes (wz4_demo2.cpp, wz4_demo2nodes.cpp, wz4_modmtrl.cpp, fr062.cpp, wz4_ipp.cpp, tron.cpp) from the Wz4Render operators
   of a loaded document, and replays what wz4player does for one frame (Wz4RenderType_::Show): the animation scripts run in the order the original
   runs them, the cameras and the light environments are set up, and every camera renders: Transform gives each node its model matrices, Prepare
   and Render walk the tree once per pass, and the nodes tell a sink what they would draw. Nothing is drawn here: the sink is the renderer
   (or, in the tests, a recorder that is compared with the original's).

   THE NODES the production reaches: Add (Render), Camera, Clip, Transform, Spline, Beat, Layer2D, ModLight, ModLightEnv, ModSlice, ModMisc, Bloom,
   SSAO, DepthOfField2, and RenderMesh (the conversion the builder inserts between a mesh and a render node). Any other class is refused.

   HOW THE GRAPH IS BUILT is wBuilder + wExecutive: an operator's inputs are found as in wz4_inputs.h; Store, Load and Nop only pass their input on; where
   an input has the wrong type the builder puts a conversion operator between (one per producing operator, shared by all its consumers), and
   Wz4Render::AddChilds makes the children of a node: a child that may collapse (a plain Add without a script) gives its own children instead, the
   children are numbered, and sorted by renderpass*256 + number with the original's exchange sort.

   THE LIGHT ENVIRONMENTS (ModMtrlType->LightEnv[16]) are what the Mod* nodes write and the meshes read. wDocument::Show calls ModMtrlType_::BeginShow
   before every frame, which resets all 16 (ModLightEnv::Init) and aims light 0 against the camera of the player's default viewport; the fields Init
   leaves alone (ws_Pos_, ws_Dir_, LimitShadow*) are zeroed here too: only ModLight sets them, and only headlights read them, which Init switches off.
   So every frame stands on its own.

   NOT DONE HERE: the shadows, the free camera and the MIDI variables (the drawer and the effects are draw.h and fx.h, the sound is player_core.h). A cluster's
   skip phase is modelled; Bloom, SSAO and DepthOfField2 only tell the sink their parameters. An out-of-range light environment index is ignored instead of written to (the original writes
   outside its array).

   USAGE
     In exactly one translation unit:   #define FRAME_IMPLEMENTATION  (plus WZ4_, SCRIPT_, GEOM_, MESH_ and GFXMATH_IMPLEMENTATION)
                                        #include <cube/core/frame.h>

     frame_graph *g;  frame_graph_new(&g, doc, wz4_find_store(doc, "root"), &source, err, sizeof err);
     frame_run(g, time_beat, 1280, 720, &sink);   // time_beat is 16.16 beats
     frame_graph_free(g);

   CONFIGURATION: FRAME_STATIC, FRAME_MALLOC/FRAME_FREE.

   LICENSE: BSD (the original code).
*/
#ifndef FRAME_H_INCLUDED
#define FRAME_H_INCLUDED

#include <cube/core/anim.h>
#include <cube/core/geom.h>
#include <cube/core/mesh.h>
#include <cube/core/script.h>
#include <cube/core/wz4.h>
#include <cube/core/wz4_inputs.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef FRAME_API
#ifdef FRAME_STATIC
#define FRAME_API static
#else
#define FRAME_API extern
#endif
#endif

#define FRAME_MAX_DEPTH     256     /* the longest chain of nodes (and so the deepest recursion) */
#define FRAME_MAX_NODES     65536
#define FRAME_MAX_MATRICES  1048576 /* model matrices of all nodes in one control: a node reached by many paths has one for each */
#define FRAME_LIGHTENVS     16      /* sMAX_LIGHTENV */
#define FRAME_LIGHTS        8       /* MM_MaxLight */
#define FRAME_ID_CONVERSION 0xfffffffeu

typedef enum frame_result {
  FRAME_OK = 0,
  FRAME_ERR_ARGUMENT,
  FRAME_ERR_LIMIT,
  FRAME_ERR_OUT_OF_MEMORY,
  FRAME_ERR_UNSUPPORTED, /* a class or a wiring the production does not use */
  FRAME_ERR_FORMAT       /* the document does not fit the class (a missing parameter, a cycle, a type that does not fit) */
} frame_result;

FRAME_API const char *frame_result_string(frame_result r);

/* what the graph needs from the layers below it; the pointers stay valid as long as the graph lives */
typedef struct frame_source {
  /* the mesh an operator produced, asked for the operator a render node is wired to (a Store, a Load or a Nop gives its input's); NULL when there is none */
  const mesh *(*mesh)(void *user, const wz4_op *op);
  /* the size of the Texture2D an operator produces; 0 on success */
  int (*texture_size)(void *user, const wz4_op *op, int32_t *width, int32_t *height);
  void *user;
} frame_source;

typedef enum frame_kind {
  FRAME_PLAIN = 0, /* Wz4RenderNode: an Add without script, which collapses into its parent */
  FRAME_ADD,       /* RNAdd */
  FRAME_CAMERA,
  FRAME_CLIP,
  FRAME_TRANSFORM,
  FRAME_SPLINE,
  FRAME_BEAT,
  FRAME_LAYER2D,
  FRAME_MODLIGHT,
  FRAME_MODLIGHTENV,
  FRAME_MODSLICE,
  FRAME_MODMISC,
  FRAME_BLOOM,
  FRAME_SSAO,
  FRAME_DOF2,
  FRAME_RENDERMESH
} frame_kind;

typedef struct frame_node frame_node;
struct frame_node {      /* read-only for everyone but frame.h */
  frame_kind kind;
  const wz4_op *op;      /* NULL for what the builder made up */
  const wz4_class_info *cls;
  uint32_t id;           /* page*100000+index of the operator, FRAME_ID_CONVERSION for none */
  uint32_t n_words;
  uint32_t *base, *para; /* ParaBase and Para: the parameter words (NULL for Spline and Beat) */
  int n_childs;
  frame_node **childs;
  int cap_childs;
  int renderpass, renderpass_sort, may_collapse, height;
  uint32_t rec_flags;
  uint32_t mat_epoch;
  int n_matrices, cap_matrices;
  g_m34 *matrices;
  int active;           /* Clip: the result of the last simulation */
  int fld[24];          /* the parameter word of the fields the node reads, by the kind's own numbering */
  const mesh *mesh;     /* RenderMesh */
  g_aabbc *bounds;      /* RenderMesh: the bounds of the mesh's clusters */
  uint8_t *tests;       /* RenderMesh: scratch for the frustum tests, one per cluster */
  uint32_t n_clusters;
  int32_t tex_w, tex_h; /* Layer2D: the first texture's size, 0 for none */
  float doc_screen_y;
  script_code *code;
  script_symbol **anim;
  script_symbol *name_sym; /* Spline, Beat: the variable the spline is bound to; Camera mode 3: the spline it reads */
  script_spline *spline;
};

/* one of the 16 light environments (ModLightEnv); only what the nodes write and the draw reads, not the shadow buffers */
typedef struct frame_light {
  g_v3 col_front, col_middle, col_back, ws_pos, ws_dir;
  float range, inner, outer, falloff;
  int32_t sm_size;
  float sm_base_bias, sm_filter, sm_slope_bias;
  int32_t mode;
  g_v3 ws_pos_, ws_dir_;
} frame_light;

typedef struct frame_lightenv {
  float fog_add, fog_mul, fog_density;
  g_v3 fog_color;
  float ground_fog_add, ground_fog_mul, ground_fog_density;
  g_v3 ground_fog_color;
  g_v4 ws_ground_fog_plane;
  g_v4 clip[4];
  g_v3 ambient;
  frame_light lights[FRAME_LIGHTS];
  g_v3 limit_shadow_center, limit_shadow_radius;
  int32_t features;
  uint8_t dir_light, point_light, spot_light, shadow, shadow_ord, shadow_rand, spot_inner, spot_falloff, limit_shadow, limit_shadow_flags;
  g_v3 color[8];
  g_v4 vector[8];
  g_m34 matrix[4];
} frame_lightenv;

/* sRF_TARGET_*: what a pass renders to */
enum { FRAME_TARGET_MAIN = 1, FRAME_TARGET_ZONLY = 2, FRAME_TARGET_ZNORMAL = 3, FRAME_TARGET_WIRE = 4, FRAME_TARGET_MASK = 7 };
/* wRF_*: what a control renders */
enum { FRAME_RF_WIRE = 1, FRAME_RF_MAIN = 2, FRAME_RF_Z = 4, FRAME_RF_ZLOWRES = 8, FRAME_RF_FREECAM = 0x100 };
/* the clear flags a camera passes: sCLEAR_COLOR, sCLEAR_ZBUFFER, sST_SCISSOR */
enum { FRAME_CLEAR_COLOR = 1, FRAME_CLEAR_Z = 2, FRAME_CLEAR_ALL = 3, FRAME_CLEAR_SCISSOR = 0x20 };

/* a RenderControl: what a camera (or the default camera) renders */
typedef struct frame_control {
  const frame_node *root;
  int zonly; /* RenderControlZ */
  int clear_flags;
  uint32_t clear_color;
  uint32_t render_flags;
  const g_viewport *view;
  const frame_lightenv *envs; /* FRAME_LIGHTENVS of them */
  int32_t window[4];          /* the target spec's window: x0, y0, x1, y1 */
} frame_control;

/* The calls, in the order the original makes them. Any callback may be NULL. */
typedef struct frame_sink {
  void *user;
  void (*sim_calc)(void *user, const frame_node *n);                         /* a node's script runs (SimulateCalc) */
  void (*sim_childs)(void *user, const frame_node *n);                       /* a node has evaluated its parameters and simulates its children */
  void (*control)(void *user, const frame_control *c);                       /* a camera renders: the matrices are made (Transform), the passes follow */
  void (*prepare_mesh)(void *user, const frame_node *n);                     /* RNRenderMesh::Prepare */
  void (*layer_quad)(void *user, const frame_node *n, const float quad[16]); /* RNLayer2D::Prepare: x0 y0 x1 y1, uv0 (4), uv1 (4), z, colour (as bits), 0, 0 */
  void (*pass)(void *user, int mode, int begin);                             /* FRAME_TARGET_*: begin 1 or end 0 */
  /* Wz4Mesh::Render: one matrix of the node; tests[i] is G_TEST_OUT/CLIP/IN for cluster i (n_clusters of them) */
  void (*draw_mesh)(void *user, const frame_node *n, int mode, const g_m34 *mat, const uint8_t *tests, uint32_t n_clusters);
  void (*draw_instances)(void *user, const frame_node *n, int mode); /* Wz4Mesh::RenderInst: all the node's matrices */
  void (*layer_draw)(void *user, const frame_node *n);               /* RNLayer2D::Render in the main pass */
  void (*effect)(void *user, const frame_node *n);                   /* Bloom, SSAO, DepthOfField2 in the main pass */
  void (*control_end)(void *user, const frame_control *c);
} frame_sink;

typedef struct frame_graph frame_graph;

/* root: the operator whose Wz4Render the player shows ("root"). The graph keeps pointers into doc. */
/* error (may be NULL) gets a message when the graph cannot be built */
FRAME_API frame_result frame_graph_new(frame_graph **out, const wz4_doc *doc, const wz4_op *root, const frame_source *source, char *error, size_t error_size);
FRAME_API void frame_graph_free(frame_graph *g);
FRAME_API const frame_node *frame_graph_root(const frame_graph *g);
FRAME_API uint32_t frame_graph_node_count(const frame_graph *g);
FRAME_API const frame_node *frame_graph_node(const frame_graph *g, uint32_t index);
/* what the player does for one frame at TimeBeat (16.16 beats) on a target of width x height pixels */
FRAME_API frame_result frame_run(frame_graph *g, int32_t time_beat, int32_t width, int32_t height, const frame_sink *sink);
FRAME_API const frame_lightenv *frame_graph_lightenvs(const frame_graph *g);
/* after frame_run: whether any camera rendered, and whether one of them asks the player to take over its position (pi.SetCam) */
FRAME_API void frame_graph_camera(const frame_graph *g, int *camera_flag, int *set_cam);

#ifdef __cplusplus
}
#endif
#endif /* FRAME_H_INCLUDED */

#ifdef FRAME_IMPLEMENTATION
#ifndef FRAME_IMPLEMENTATION_DONE
#define FRAME_IMPLEMENTATION_DONE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef FRAME_MALLOC
#define FRAME_MALLOC(n) malloc(n)
#define FRAME_FREE(p)   free(p)
#endif

#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#elif defined(__GNUC__)
#pragma GCC push_options
#pragma GCC optimize("fp-contract=off")
#endif

FRAME_API const char *frame_result_string(frame_result r)
{
  switch (r) {
  case FRAME_OK: return "ok";
  case FRAME_ERR_ARGUMENT: return "bad argument";
  case FRAME_ERR_LIMIT: return "over a limit";
  case FRAME_ERR_OUT_OF_MEMORY: return "out of memory";
  case FRAME_ERR_UNSUPPORTED: return "not supported";
  case FRAME_ERR_FORMAT: return "the document does not fit the class";
  }
  return "?";
}

#define FRAME_MAX_INPUTS 64
#define FRAME_MAX_CHILDS 65536

struct frame_graph {
  const wz4_doc *doc;
  frame_source source;
  script_ctx *script;
  script_symbol *sym_time, *sym_base_time, *sym_local_time, *sym_low_quality;
  uint32_t n_slots;
  frame_node **memo; /* by op id: the node an operator made */
  uint8_t *state;    /* 0 new, 1 being built, 2 done */
  uint32_t n_nodes, cap_nodes;
  frame_node **nodes;
  struct frame_conv {
    const wz4_op *producer;
    int cls;
    frame_node *node;
  } *convs;
  uint32_t n_convs, cap_convs;
  frame_node *root;
  char error[256];

  /* Wz4RenderContext and the one ModMtrlType */
  frame_lightenv envs[FRAME_LIGHTENVS];
  uint32_t render_flags;
  int camera_flag, set_cam, disable_shadow;
  g_m34 set_cam_matrix;
  float set_cam_zoom;
  g_m34 shake;
  g_viewport view, default_view;
  int32_t window[4];
  int32_t target_w, target_h;
  float aspect;
  uint32_t rec_mask;
  int render_mode;
  g_frustum frustum;
  uint32_t mat_epoch;
  uint32_t matrix_total;
  const frame_sink *sink;
  frame_result failed;
};

static frame_result frame__fail(frame_graph *g, frame_result r, const char *what, const wz4_op *op)
{
  if (op)
    snprintf(g->error, sizeof g->error, "%d.%d (%s): %s", (int)op->page, (int)op->index, op->class_name ? op->class_name : "?", what);
  else
    snprintf(g->error, sizeof g->error, "%s", what);
  return r;
}

/* ---- fields ---- */

#define FRAME_FLOAT(n, i)    wz4_word_float((n)->para[(n)->fld[i]])
#define FRAME_INT(n, i)      ((int32_t)(n)->para[(n)->fld[i]])
#define FRAME_V3(n, i)       g_v3_make(FRAME_FLOAT(n, i), wz4_word_float((n)->para[(n)->fld[i] + 1]), wz4_word_float((n)->para[(n)->fld[i] + 2]))
#define FRAME_FLOAT_AT(n, w) wz4_word_float((n)->para[w])

enum {
  CAM_TARGET,
  CAM_POSITION,
  CAM_TILT,
  CAM_ZOOM,
  CAM_NEAR,
  CAM_FAR,
  CAM_DISTANCE,
  CAM_CLEARCOLOR,
  CAM_RENDERPASS,
  CAM_MODE,
  CAM_ROT,
  CAM_CLEAR,
  CAM_SPLINETIME
};
static const char *const frame__camera_fields[] = { "Target",     "Position",   "Tilt", "Zoom", "ClipNear", "ClipFar",   "Distance",
                                                    "ClearColor", "Renderpass", "Mode", "Rot",  "Clear",    "SplineTime" };
enum { CLIP_START, CLIP_LENGTH, CLIP_FLAGS, CLIP_RENDERPASS, CLIP_TIME0, CLIP_TIME1, CLIP_ENABLE, CLIP_LOCALOFFSET };
static const char *const frame__clip_fields[] = { "StartTime", "Length", "Flags", "Renderpass", "Time0", "Time1", "Enable", "LocalOffset" };
enum { TR_SCALE, TR_ROT, TR_TRANS, TR_RENDERPASS };
static const char *const frame__transform_fields[] = { "Scale", "Rot", "Trans", "Renderpass" };
enum { L2_RENDERPASS, L2_CENTER, L2_SIZE, L2_SCALEUV, L2_SCROLLUV, L2_COLOR, L2_ASPECT, L2_ALIGN, L2_SCALEUV2, L2_SCROLLUV2 };
static const char *const frame__layer2d_fields[] = {
  "Renderpass", "Center", "Size", "ScaleUV", "ScrollUV", "Color", "Aspect", "Align", "ScaleUV2", "ScrollUV2"
};
enum { ML_INDEX, ML_RENDERPASS, ML_AMBIENT, ML_MODE0, ML_LIMITSHADOWS, ML_LIMITCENTER, ML_LIMITRADIUS, ML_TRANSFORMENABLE, ML_SCALE };
static const char *const frame__modlight_fields[] = { "Index",       "Renderpass",  "Ambient",         "Mode0", "LimitShadows",
                                                      "LimitCenter", "LimitRadius", "TransformEnable", "Scale" };
enum { MM_INDEX, MM_RENDERPASS, MM_COLOR0, MM_VECTOR0, MM_SCALE0 };
static const char *const frame__modmisc_fields[] = { "Index", "Renderpass", "Color0", "Vector0", "Scale0" };
enum {
  ME_INDEX,
  ME_RENDERPASS,
  ME_FEATURES,
  ME_FOGNEAR,
  ME_FOGFAR,
  ME_FOGDENSITY,
  ME_FOGCOLOR,
  ME_GFNEAR,
  ME_GFFAR,
  ME_GFDENSITY,
  ME_GFCOLOR,
  ME_GFPLANE,
  ME_CLIPENABLE,
  ME_CLIP0
};
static const char *const frame__modlightenv_fields[] = { "Index",          "Renderpass",     "Features",      "FogNear",      "FogFar",
                                                         "FogDensity",     "FogColor",       "GroundFogNear", "GroundFogFar", "GroundFogDensity",
                                                         "GroundFogColor", "GroundFogPlane", "ClipEnable",    "Clip0" };
enum { MS_INDEX, MS_RENDERPASS, MS_POS0, MS_AMP, MS_BIAS, MS_TEXAMP, MS_CLIPPHASE, MS_CLIPSIZE, MS_COLPHASE, MS_COLSIZE, MS_COLOR };
static const char *const frame__modslice_fields[] = { "Index",     "Renderpass", "Pos0",     "Amp",     "Bias", "TexAmp",
                                                      "ClipPhase", "ClipSize",   "ColPhase", "ColSize", "Color" };
enum { RM_LIGHTENV, RM_RENDERPASS, RM_INSTANCES };
static const char *const frame__rendermesh_fields[] = { "LightEnv", "Renderpass", "Instances" };
enum { BL_USEZBUF };
static const char *const frame__bloom_fields[] = { "UseZBuf" };
enum { RP_RENDERPASS };
static const char *const frame__renderpass_fields[] = { "Renderpass" };

static int frame__fields(frame_node *n, const char *const *names, int count)
{
  for (int i = 0; i < count; i++) {
    n->fld[i] = wz4_field_word(n->cls, names[i]);
    if (n->fld[i] < 0 || (uint32_t)n->fld[i] >= n->n_words) return 0;
  }
  return 1;
}

/* ---- nodes ---- */

static void frame__node_free(frame_node *n)
{
  if (!n) return;
  FRAME_FREE(n->base);
  FRAME_FREE(n->para);
  FRAME_FREE(n->childs);
  FRAME_FREE(n->matrices);
  FRAME_FREE(n->bounds);
  FRAME_FREE(n->tests);
  FRAME_FREE(n->anim);
  script_code_free(n->code);
  script_spline_free(n->spline);
  FRAME_FREE(n);
}

FRAME_API void frame_graph_free(frame_graph *g)
{
  if (!g) return;
  for (uint32_t i = 0; i < g->n_nodes; i++) frame__node_free(g->nodes[i]);
  FRAME_FREE(g->nodes);
  FRAME_FREE(g->memo);
  FRAME_FREE(g->state);
  FRAME_FREE(g->convs);
  script_ctx_free(g->script);
  FRAME_FREE(g);
}

static void *frame__alloc_zero(size_t n)
{
  void *p = FRAME_MALLOC(n ? n : 1);
  if (p) memset(p, 0, n ? n : 1);
  return p;
}

static frame_node *frame__node_new(frame_graph *g, frame_kind kind, const wz4_op *op, const wz4_class_info *cls)
{
  if (g->n_nodes >= FRAME_MAX_NODES) return NULL;
  if (g->n_nodes == g->cap_nodes) {
    const uint32_t cap = g->cap_nodes ? g->cap_nodes * 2 : 64;
    frame_node **a = (frame_node **)FRAME_MALLOC(sizeof(frame_node *) * cap);
    if (!a) return NULL;
    if (g->n_nodes) memcpy(a, g->nodes, sizeof(frame_node *) * g->n_nodes);
    FRAME_FREE(g->nodes);
    g->nodes = a;
    g->cap_nodes = cap;
  }
  frame_node *n = (frame_node *)frame__alloc_zero(sizeof *n);
  if (!n) return NULL;
  n->kind = kind;
  n->op = op;
  n->cls = cls;
  n->height = 1;
  if (op && op->page >= 0)
    n->id = (uint32_t)op->page * 100000u + (uint32_t)op->index;
  else
    n->id = FRAME_ID_CONVERSION;
  g->nodes[g->n_nodes++] = n;
  return n;
}

/* the node's parameters: the operator's words, or the class defaults of an operator the builder made up */
static int frame__node_params(frame_node *n)
{
  n->n_words = (uint32_t)n->cls->para_words;
  n->base = (uint32_t *)frame__alloc_zero(sizeof(uint32_t) * n->n_words);
  n->para = (uint32_t *)frame__alloc_zero(sizeof(uint32_t) * n->n_words);
  if (!n->base || !n->para) return 0;
  if (n->op) {
    const uint32_t c = n->op->n_words < n->n_words ? n->op->n_words : n->n_words;
    if (c) memcpy(n->base, n->op->words, sizeof(uint32_t) * c);
  } else {
    for (int i = 0; i < n->cls->n_defaults; i++)
      if (n->cls->defaults[i].index >= 0 && (uint32_t)n->cls->defaults[i].index < n->n_words) n->base[n->cls->defaults[i].index] = n->cls->defaults[i].value;
  }
  memcpy(n->para, n->base, sizeof(uint32_t) * n->n_words);
  return 1;
}

/* Wz4Render::AddCode: the script of the first string, if there is one (an empty one counts: it still flushes the locals) */
static int frame__node_code(frame_graph *g, frame_node *n)
{
  const char *text = NULL;
  if (n->op) {
    if (n->op->n_strings > 0 && n->op->strings) text = n->op->strings[0];
  } else if (n->cls->para_strings > 0) {
    text = "";
  }
  if (text) {
    n->code = script_code_new(text);
    if (!n->code) return 0;
  }
  if (n->cls->n_anims > 0) {
    n->anim = (script_symbol **)frame__alloc_zero(sizeof(script_symbol *) * (size_t)n->cls->n_anims);
    if (!n->anim || !anim_init(g->script, n->cls, n->anim)) return 0;
  }
  return 1;
}

static int frame__is_pass(const wz4_op *op) { return op->cls && (op->cls->flags & (WZ4_CF_STORE | WZ4_CF_LOAD | WZ4_CF_TYPEFROMINPUT)); }

/* the type an operator delivers; AnyType operators have the type of their first input */
static int frame__type(const wz4_op *op)
{
  for (int depth = 0; op && op->cls && depth < FRAME_MAX_DEPTH * 4; depth++) {
    if (op->cls->type != WZ4T_AnyType && !(op->cls->flags & WZ4_CF_TYPEFROMINPUT)) return op->cls->type;
    const wz4_op *in[FRAME_MAX_INPUTS];
    uint32_t n = 0;
    if (!wz4_op_inputs(op, in, FRAME_MAX_INPUTS, &n) || n < 1) return op->cls->type;
    op = in[0];
  }
  return -1;
}

/* what a chain of Store, Load and Nop operators hands on; NULL for a chain that ends in nothing */
static const wz4_op *frame__resolve(const wz4_op *op)
{
  for (int depth = 0; op && depth < FRAME_MAX_DEPTH * 4; depth++) {
    if (!op->cls || !frame__is_pass(op)) return op;
    const wz4_op *in[FRAME_MAX_INPUTS];
    uint32_t n = 0;
    if (!wz4_op_inputs(op, in, FRAME_MAX_INPUTS, &n) || n < 1) return NULL;
    op = in[0];
  }
  return NULL;
}

static frame_result frame__build(frame_graph *g, const wz4_op *op, int depth, frame_node **out);

static frame_result frame__add_child(frame_graph *g, frame_node *parent, frame_node *c, const wz4_op *op)
{
  if (parent->n_childs >= FRAME_MAX_CHILDS) return frame__fail(g, FRAME_ERR_LIMIT, "too many children", op);
  if (parent->n_childs == parent->cap_childs) {
    const int cap = parent->cap_childs ? parent->cap_childs * 2 : 4;
    frame_node **a = (frame_node **)FRAME_MALLOC(sizeof(frame_node *) * (size_t)cap);
    if (!a) return frame__fail(g, FRAME_ERR_OUT_OF_MEMORY, "out of memory", op);
    if (parent->n_childs) memcpy(a, parent->childs, sizeof(frame_node *) * (size_t)parent->n_childs);
    FRAME_FREE(parent->childs);
    parent->childs = a;
    parent->cap_childs = cap;
  }
  parent->childs[parent->n_childs++] = c;
  if (c->height + 1 > parent->height) parent->height = c->height + 1;
  if (parent->height > FRAME_MAX_DEPTH) return frame__fail(g, FRAME_ERR_LIMIT, "the render graph is too deep", op);
  return FRAME_OK;
}

/* the node an input of `consumer` gives: the node of the operator behind it, or the conversion the builder puts in between */
static frame_result frame__input_node(frame_graph *g, const wz4_op *consumer, uint32_t k, const wz4_op *in, int depth, frame_node **out)
{
  *out = NULL;
  const wz4_class_info *cls = consumer->cls;
  const int ni = cls->n_inputs;
  const int want = ni > 0 ? cls->inputs[(int)k < ni ? (int)k : ni - 1].type : WZ4T_AnyType;
  const int have = frame__type(in);
  if (have < 0) return frame__fail(g, FRAME_ERR_FORMAT, "an input has no type", consumer);
  if (wz4_type_is(have, want)) {
    const wz4_op *src = frame__resolve(in);
    if (!src) return FRAME_OK;
    return frame__build(g, src, depth + 1, out);
  }
  const int ci = wz4_find_conversion(have, want);
  if (ci < 0) return frame__fail(g, FRAME_ERR_FORMAT, "an input has the wrong type", consumer);
  if (ci != WZ4C_Wz4Render_RenderMesh) return frame__fail(g, FRAME_ERR_UNSUPPORTED, "a conversion the production does not use", consumer);
  for (uint32_t i = 0; i < g->n_convs; i++)
    if (g->convs[i].producer == in && g->convs[i].cls == ci) {
      *out = g->convs[i].node;
      return FRAME_OK;
    }
  const wz4_op *src = frame__resolve(in);
  /* asked for the operator the consumer is wired to: a Store or a Load shares the mesh of what is behind it */
  const mesh *m = src && g->source.mesh ? g->source.mesh(g->source.user, in) : NULL;
  if (!m) return frame__fail(g, FRAME_ERR_FORMAT, "a mesh a render node needs is not there", consumer);
  frame_node *n = frame__node_new(g, FRAME_RENDERMESH, NULL, wz4_class(ci));
  if (!n) return frame__fail(g, FRAME_ERR_OUT_OF_MEMORY, "out of memory", consumer);
  if (!frame__node_params(n) || !frame__node_code(g, n)) return frame__fail(g, FRAME_ERR_OUT_OF_MEMORY, "out of memory", consumer);
  if (!frame__fields(n, frame__rendermesh_fields, 3)) return frame__fail(g, FRAME_ERR_FORMAT, "the class lacks a field", consumer);
  n->renderpass = FRAME_INT(n, RM_RENDERPASS);
  n->mesh = m;
  n->n_clusters = m->n_clusters;
  n->bounds = (g_aabbc *)frame__alloc_zero(sizeof(g_aabbc) * (size_t)(m->n_clusters ? m->n_clusters : 1));
  n->tests = (uint8_t *)frame__alloc_zero(m->n_clusters ? m->n_clusters : 1);
  if (!n->bounds || !n->tests) return frame__fail(g, FRAME_ERR_OUT_OF_MEMORY, "out of memory", consumer);
  const mesh_result mr = mesh_cluster_bounds(m, n->bounds);
  if (mr != MESH_OK) return frame__fail(g, mr == MESH_ERR_OUT_OF_MEMORY ? FRAME_ERR_OUT_OF_MEMORY : FRAME_ERR_FORMAT, "the mesh cannot be bounded", consumer);
  if (g->n_convs == g->cap_convs) {
    const uint32_t cap = g->cap_convs ? g->cap_convs * 2 : 8;
    struct frame_conv *a = (struct frame_conv *)FRAME_MALLOC(sizeof *a * cap);
    if (!a) return frame__fail(g, FRAME_ERR_OUT_OF_MEMORY, "out of memory", consumer);
    if (g->n_convs) memcpy(a, g->convs, sizeof *a * g->n_convs);
    FRAME_FREE(g->convs);
    g->convs = a;
    g->cap_convs = cap;
  }
  g->convs[g->n_convs].producer = in;
  g->convs[g->n_convs].cls = ci;
  g->convs[g->n_convs].node = n;
  g->n_convs++;
  *out = n;
  return FRAME_OK;
}

/* Renderpass*256 + min(number, 255), wrapping around as the original's int arithmetic does on every machine it ran on */
static int frame__sort_key(int renderpass, int number) { return (int)((uint32_t)renderpass * 256u + (uint32_t)(number < 255 ? number : 255)); }

/* Wz4Render::AddChilds(cmd, rp, first, last = all inputs) */
static frame_result frame__add_childs(frame_graph *g, frame_node *parent, const wz4_op *op, int rp, uint32_t first, int depth)
{
  parent->renderpass = rp;
  const wz4_op *in[FRAME_MAX_INPUTS];
  uint32_t n = 0;
  if (!wz4_op_inputs(op, in, FRAME_MAX_INPUTS, &n)) return frame__fail(g, FRAME_ERR_LIMIT, "too many inputs", op);
  int sort = 0;
  for (uint32_t k = first; k < n; k++) {
    if (!in[k]) continue;
    frame_node *c = NULL;
    frame_result r = frame__input_node(g, op, k, in[k], depth, &c);
    if (r != FRAME_OK) return r;
    if (!c) continue;
    if (c->may_collapse) {
      for (int i = 0; i < c->n_childs; i++) {
        frame_node *cc = c->childs[i];
        if ((r = frame__add_child(g, parent, cc, op)) != FRAME_OK) return r;
        cc->renderpass_sort = frame__sort_key(cc->renderpass, sort);
        sort++;
      }
    } else {
      if ((r = frame__add_child(g, parent, c, op)) != FRAME_OK) return r;
      c->renderpass_sort = frame__sort_key(c->renderpass, sort);
      sort++;
    }
  }
  /* sSortUp(Childs, &RenderpassSort): the original's exchange sort */
  for (int i = 0; i < parent->n_childs - 1; i++)
    for (int j = i + 1; j < parent->n_childs; j++)
      if (parent->childs[i]->renderpass_sort > parent->childs[j]->renderpass_sort) {
        frame_node *t = parent->childs[i];
        parent->childs[i] = parent->childs[j];
        parent->childs[j] = t;
      }
  if (rp == 0 && parent->n_childs == 1) parent->renderpass = parent->childs[0]->renderpass;
  return FRAME_OK;
}

/* RNBeat::Init: the byte pattern of the array becomes a one-channel spline */
static frame_result frame__beat_spline(frame_graph *g, frame_node *n, const wz4_op *op)
{
  const wz4_class_info *cls = n->cls;
  static const char *const names[] = { "Tempo", "Mode", "Attack", "Release", "Amp", "Bias", "Timeshift", "SplineFlags", "Levels" };
  int f[9];
  for (int i = 0; i < 9; i++) {
    f[i] = wz4_field_word(cls, names[i]);
    if (f[i] < 0) return frame__fail(g, FRAME_ERR_FORMAT, "the class lacks a field", op);
  }
  int level[16], att[16], rel[16];
  for (int i = 0; i < 16; i++) {
    char name[16];
    snprintf(name, sizeof name, "Level%d", i);
    level[i] = wz4_field_word(cls, name);
    snprintf(name, sizeof name, "Att%d", i);
    att[i] = wz4_field_word(cls, name);
    snprintf(name, sizeof name, "Rel%d", i);
    rel[i] = wz4_field_word(cls, name);
    if (level[i] < 0 || att[i] < 0 || rel[i] < 0) return frame__fail(g, FRAME_ERR_FORMAT, "the class lacks a field", op);
  }
  const uint32_t *w = op->words;
  for (int i = 0; i < 9; i++)
    if ((uint32_t)f[i] >= op->n_words) return frame__fail(g, FRAME_ERR_FORMAT, "the operator has fewer parameters than the class", op);
  for (int i = 0; i < 16; i++)
    if ((uint32_t)level[i] >= op->n_words || (uint32_t)att[i] >= op->n_words || (uint32_t)rel[i] >= op->n_words)
      return frame__fail(g, FRAME_ERR_FORMAT, "the operator has fewer parameters than the class", op);
  const int32_t tempo = (int32_t)w[f[0]], mode = (int32_t)w[f[1]], levels = (int32_t)w[f[8]];
  const float attack = wz4_word_float(w[f[2]]), release = wz4_word_float(w[f[3]]), amp = wz4_word_float(w[f[4]]), bias = wz4_word_float(w[f[5]]);
  const float timeshift = wz4_word_float(w[f[6]]);
  const int32_t spline_flags = (int32_t)w[f[7]];
  if (tempo < 0 || tempo > 30) return frame__fail(g, FRAME_ERR_FORMAT, "the tempo is out of range", op);
  const uint32_t ac = op->n_array;
  if (op->array_words != 4 && ac) return frame__fail(g, FRAME_ERR_FORMAT, "the beat array does not have 16 bytes per entry", op);
  if (ac > (1u << 20)) return frame__fail(g, FRAME_ERR_LIMIT, "the beat array is too long", op);
  const int max = (int)(ac * 16);
  const float tf = 1.0f / (float)(1 << tempo);

  uint8_t *bytes = (uint8_t *)FRAME_MALLOC((size_t)(max ? max : 1));
  script_key *keys = (script_key *)FRAME_MALLOC(sizeof(script_key) * ((size_t)max * 4 + 1));
  if (!bytes || !keys) {
    FRAME_FREE(bytes);
    FRAME_FREE(keys);
    return frame__fail(g, FRAME_ERR_OUT_OF_MEMORY, "out of memory", op);
  }
#define BEAT_BYTE(i) ((uint8_t)((op->array[(i) / 4] >> (8 * ((i) % 4))) & 255))
  /* the loop: the bytes between a loop start and a loop end repeat until a loop done */
  int ls = 0, le = 0, loop = 0, li = 0;
  for (int i = 0; i < max; i++) {
    switch (BEAT_BYTE(i) & 0xc0) {
    case 0x40:
      ls = i;
      loop = 0;
      break;
    case 0x80:
      le = i + 1;
      loop = 1;
      li = ls;
      break;
    case 0xc0: loop = 0; break;
    default: break;
    }
    if (loop == 2) {
      bytes[i] = BEAT_BYTE(li);
      li++;
      if (li == le) li = ls;
    } else {
      bytes[i] = BEAT_BYTE(i);
    }
    if (loop == 1) loop = 2;
  }
#undef BEAT_BYTE

  int nk = 0;
  float d0 = release, d1 = attack, t0 = -1000, v0 = 0;
  for (int i = 0; i < max; i++) {
    int val = bytes[i] & 0x0f;
    if (levels < val) val = levels;
    if (val <= 0) continue;
    const float v1 = wz4_word_float(w[level[val]]);
    if (mode & 32) d1 = attack * wz4_word_float(w[att[val]]);
    float t1 = (float)i * tf + timeshift;
    if (t1 <= t0) continue; /* the old attack is not finished: the original does not care */
    if (mode & 16) {        /* normal attack mode */
      const float t0e = t0 + v0 * d0;
      float v = 0;
      if (t0e < t1) {
        keys[nk].time = t0e;
        keys[nk++].value = bias;
        keys[nk].time = t1;
        keys[nk++].value = bias;
      } else {
        keys[nk].time = t1;
        v = v0 - (t1 - t0) / d0;
        keys[nk++].value = v * amp + bias;
      }
      const float rise = (v1 - v) * d1;
      t1 += 0 > rise ? 0 : rise;
      keys[nk].time = t1;
      keys[nk++].value = v1 * amp + bias;
    } else { /* preattack mode */
      const float t0e = t0 + v0 * d0;
      const float t1e = t1 - v1 * d1;
      if (t0e < t1e) {
        keys[nk].time = t0e;
        keys[nk++].value = bias;
        keys[nk].time = t1e;
        keys[nk++].value = bias;
      } else { /* the hard case: where the two ramps cross */
        float t = (d0 * d1 * v0 - d0 * d1 * v1 + d0 * t1 + d1 * t0) / (d0 + d1);
        float v;
        if (t <= t0) {
          t = t0;
          v = v1 - (t1 - t) / d1;
        } else if (t >= t1) {
          t = t1;
          v = v0 - (t - t0) / d0;
        } else {
          v = v0 - (t - t0) / d0;
        }
        keys[nk].time = t;
        keys[nk++].value = v * amp + bias;
      }
    }
    keys[nk].time = t1; /* the tip */
    keys[nk++].value = v1 * amp + bias;
    if (mode & 32) d0 = release * wz4_word_float(w[rel[val]]);
    t0 = t1;
    v0 = v1;
  }
  if (v0 > 0) {
    keys[nk].time = t0 + v0 * d0;
    keys[nk++].value = bias;
  }
  n->spline = script_spline_from_keys((mode & 15) ? SCRIPT_SPLINE_HERMITE : SCRIPT_SPLINE_LINEAR, spline_flags, (float)max * tf, keys, nk);
  FRAME_FREE(bytes);
  FRAME_FREE(keys);
  if (!n->spline) return frame__fail(g, FRAME_ERR_OUT_OF_MEMORY, "out of memory", op);
  return FRAME_OK;
}

static frame_result frame__node_name(frame_graph *g, frame_node *n, const wz4_op *op, const char *fallback)
{
  const char *name = op->n_strings > 0 && op->strings && op->strings[0] ? op->strings[0] : fallback;
  n->name_sym = script_symbol_add(g->script, name);
  return n->name_sym ? FRAME_OK : frame__fail(g, FRAME_ERR_OUT_OF_MEMORY, "out of memory", op);
}

#define FRAME_FIELDS(n, names, count, op)                                                                        \
  do {                                                                                                           \
    if (!frame__fields(n, names, count)) return frame__fail(g, FRAME_ERR_FORMAT, "the class lacks a field", op); \
  } while (0)

/* every field of a run of `count` consecutive words must follow the first one at `stride` (a fake overlay of the original) */
static int frame__stride(const wz4_class_info *cls, const char *prefix, const char *suffix, int first, int stride, int count)
{
  for (int i = 1; i < count; i++) {
    char name[48];
    snprintf(name, sizeof name, "%s%d%s", prefix, i, suffix);
    if (wz4_field_word(cls, name) != first + i * stride) return 0;
  }
  return 1;
}

static frame_result frame__build_op(frame_graph *g, const wz4_op *op, int depth, frame_node **out)
{
  frame_kind kind;
  int rp_first = 0; /* the first input that becomes a child */
  int adds_childs = 1;
  switch (op->class_index) {
  case WZ4C_Wz4Render_Render: {
    const int plain = !(op->n_strings > 0 && op->strings && op->strings[0] && op->strings[0][0]);
    kind = plain ? FRAME_PLAIN : FRAME_ADD;
    break;
  }
  case WZ4C_Wz4Render_Camera:
    kind = FRAME_CAMERA;
    rp_first = 1;
    break;
  case WZ4C_Wz4Render_Clip: kind = FRAME_CLIP; break;
  case WZ4C_Wz4Render_Transform: kind = FRAME_TRANSFORM; break;
  case WZ4C_Wz4Render_Spline: kind = FRAME_SPLINE; break;
  case WZ4C_Wz4Render_Beat: kind = FRAME_BEAT; break;
  case WZ4C_Wz4Render_Layer2D:
    kind = FRAME_LAYER2D;
    adds_childs = 0;
    break;
  case WZ4C_Wz4Render_ModLight: kind = FRAME_MODLIGHT; break;
  case WZ4C_Wz4Render_ModLightEnv: kind = FRAME_MODLIGHTENV; break;
  case WZ4C_Wz4Render_ModSlice: kind = FRAME_MODSLICE; break;
  case WZ4C_Wz4Render_ModMisc: kind = FRAME_MODMISC; break;
  case WZ4C_Wz4Render_Bloom: kind = FRAME_BLOOM; break;
  case WZ4C_Wz4Render_SSAO: kind = FRAME_SSAO; break;
  case WZ4C_Wz4Render_DepthOfField2: kind = FRAME_DOF2; break;
  default: return frame__fail(g, FRAME_ERR_UNSUPPORTED, "a render node the production does not use", op);
  }
  frame_node *n = frame__node_new(g, kind, op, op->cls);
  if (!n) return frame__fail(g, g->n_nodes >= FRAME_MAX_NODES ? FRAME_ERR_LIMIT : FRAME_ERR_OUT_OF_MEMORY, "cannot make a node", op);
  if (kind != FRAME_SPLINE && kind != FRAME_BEAT && kind != FRAME_PLAIN && kind != FRAME_ADD) {
    if (!frame__node_params(n)) return frame__fail(g, FRAME_ERR_OUT_OF_MEMORY, "out of memory", op);
  }
  if (kind == FRAME_SPLINE || kind == FRAME_BEAT) { /* `cmd->Strings[0] = 0`: no code, the string is the name */
    if (frame__node_name(g, n, op, kind == FRAME_SPLINE ? "spline" : "beat") != FRAME_OK) return FRAME_ERR_OUT_OF_MEMORY;
  } else if (!frame__node_code(g, n)) {
    return frame__fail(g, FRAME_ERR_OUT_OF_MEMORY, "out of memory", op);
  }
  n->may_collapse = kind == FRAME_PLAIN;
  if (kind == FRAME_PLAIN) n->renderpass = 0;

  int rp = 0;
  switch (kind) {
  case FRAME_CAMERA:
    FRAME_FIELDS(n, frame__camera_fields, 13, op);
    rp = FRAME_INT(n, CAM_RENDERPASS);
    if ((FRAME_INT(n, CAM_MODE) & 15) == 3) {
      const char *name = op->n_strings > 1 && op->strings ? op->strings[1] : NULL;
      if (name) {
        n->name_sym = script_symbol_add(g->script, name);
        if (!n->name_sym) return frame__fail(g, FRAME_ERR_OUT_OF_MEMORY, "out of memory", op);
      }
    }
    break;
  case FRAME_CLIP:
    FRAME_FIELDS(n, frame__clip_fields, 8, op);
    rp = FRAME_INT(n, CLIP_RENDERPASS);
    break;
  case FRAME_TRANSFORM:
    FRAME_FIELDS(n, frame__transform_fields, 4, op);
    rp = FRAME_INT(n, TR_RENDERPASS);
    break;
  case FRAME_LAYER2D:
    FRAME_FIELDS(n, frame__layer2d_fields, 10, op);
    rp = FRAME_INT(n, L2_RENDERPASS);
    break;
  case FRAME_MODLIGHT:
    FRAME_FIELDS(n, frame__modlight_fields, 9, op);
    if (!frame__stride(n->cls, "Mode", "", n->fld[ML_MODE0], 28, FRAME_LIGHTS))
      return frame__fail(g, FRAME_ERR_FORMAT, "the lights are not 28 words apart", op);
    rp = FRAME_INT(n, ML_RENDERPASS);
    break;
  case FRAME_MODMISC:
    FRAME_FIELDS(n, frame__modmisc_fields, 5, op);
    if (!frame__stride(n->cls, "Color", "", n->fld[MM_COLOR0], 2, 8) || !frame__stride(n->cls, "Amp", "", n->fld[MM_COLOR0] + 1, 2, 8) ||
        !frame__stride(n->cls, "Vector", "", n->fld[MM_VECTOR0], 3, 8) || !frame__stride(n->cls, "Scale", "", n->fld[MM_SCALE0], 9, 4))
      return frame__fail(g, FRAME_ERR_FORMAT, "the colours, vectors or matrices are not where the original overlays them", op);
    rp = FRAME_INT(n, MM_RENDERPASS);
    break;
  case FRAME_MODLIGHTENV:
    FRAME_FIELDS(n, frame__modlightenv_fields, 14, op);
    for (int i = 1; i < 4; i++) {
      char name[8];
      snprintf(name, sizeof name, "Clip%d", i);
      if (wz4_field_word(n->cls, name) != n->fld[ME_CLIP0] + 4 * i) return frame__fail(g, FRAME_ERR_FORMAT, "the clip planes are not consecutive", op);
    }
    rp = FRAME_INT(n, ME_RENDERPASS);
    break;
  case FRAME_MODSLICE:
    FRAME_FIELDS(n, frame__modslice_fields, 11, op);
    if (!frame__stride(n->cls, "Pos", "", n->fld[MS_POS0], 4, 4) || !frame__stride(n->cls, "Size", "", n->fld[MS_POS0] + 3, 4, 4))
      return frame__fail(g, FRAME_ERR_FORMAT, "the slice positions are not where the original reads them", op);
    rp = FRAME_INT(n, MS_RENDERPASS);
    break;
  case FRAME_SSAO:
  case FRAME_DOF2:
    FRAME_FIELDS(n, frame__renderpass_fields, 1, op);
    rp = FRAME_INT(n, RP_RENDERPASS);
    break;
  case FRAME_BLOOM: FRAME_FIELDS(n, frame__bloom_fields, 1, op); break;
  default: break;
  }

  if (kind == FRAME_SPLINE) {
    const int32_t dims = (int32_t)op->words[wz4_field_word(op->cls, "Dimensions")], mode = (int32_t)op->words[wz4_field_word(op->cls, "Spline")];
    const int32_t flags = (int32_t)op->words[wz4_field_word(op->cls, "Flags")], grab = (int32_t)op->words[wz4_field_word(op->cls, "GrabCamMode")];
    const float max_time = wz4_word_float(op->words[wz4_field_word(op->cls, "MaxTime")]);
    if (wz4_field_word(op->cls, "Dimensions") < 0 || wz4_field_word(op->cls, "Spline") < 0 || wz4_field_word(op->cls, "Flags") < 0 ||
        wz4_field_word(op->cls, "GrabCamMode") < 0 || wz4_field_word(op->cls, "MaxTime") < 0)
      return frame__fail(g, FRAME_ERR_FORMAT, "the class lacks a field", op);
    if (dims < 0 || dims > 7) return frame__fail(g, FRAME_ERR_FORMAT, "a spline has 1 to 8 dimensions", op);
    if (op->array_words != 4 && op->n_array) return frame__fail(g, FRAME_ERR_FORMAT, "the spline array does not have 4 words per key", op);
    n->spline = script_spline_from_op(dims, mode, flags, max_time, grab, op->array, op->n_array);
    if (!n->spline) return frame__fail(g, FRAME_ERR_OUT_OF_MEMORY, "out of memory", op);
  } else if (kind == FRAME_BEAT) {
    const frame_result r = frame__beat_spline(g, n, op);
    if (r != FRAME_OK) return r;
  }

  if (kind == FRAME_LAYER2D) {
    const wz4_op *in[FRAME_MAX_INPUTS];
    uint32_t ni = 0;
    if (!wz4_op_inputs(op, in, FRAME_MAX_INPUTS, &ni) || ni < 1 || !in[0]) return frame__fail(g, FRAME_ERR_FORMAT, "a Layer2D needs a texture", op);
    if (!g->source.texture_size || g->source.texture_size(g->source.user, in[0], &n->tex_w, &n->tex_h) != 0 || n->tex_w < 1 || n->tex_h < 1)
      return frame__fail(g, FRAME_ERR_FORMAT, "the texture of a Layer2D is not there", op);
    n->doc_screen_y = (float)g->doc->options.screen_y;
    n->renderpass = rp;
  } else if (adds_childs) {
    const frame_result r =
      frame__add_childs(g, n, op, kind == FRAME_PLAIN || kind == FRAME_ADD || kind == FRAME_SPLINE || kind == FRAME_BEAT || kind == FRAME_BLOOM ? 0 : rp,
                        (uint32_t)rp_first, depth);
    if (r != FRAME_OK) return r;
  }
  if (kind == FRAME_CAMERA) {
    const wz4_op *in[FRAME_MAX_INPUTS];
    uint32_t ni = 0;
    if (wz4_op_inputs(op, in, FRAME_MAX_INPUTS, &ni) && ni > 0 && in[0]) return frame__fail(g, FRAME_ERR_UNSUPPORTED, "a camera with a render target", op);
  }
  *out = n;
  return FRAME_OK;
}

static frame_result frame__build(frame_graph *g, const wz4_op *op, int depth, frame_node **out)
{
  *out = NULL;
  if (depth > FRAME_MAX_DEPTH) return frame__fail(g, FRAME_ERR_LIMIT, "the render graph is too deep", op);
  if (!op->cls || op->id >= g->n_slots) return frame__fail(g, FRAME_ERR_FORMAT, "an unknown operator", op);
  if (g->state[op->id] == 1) return frame__fail(g, FRAME_ERR_FORMAT, "the render graph has a cycle", op);
  if (g->state[op->id] == 2) {
    *out = g->memo[op->id];
    return FRAME_OK;
  }
  g->state[op->id] = 1;
  frame_node *n = NULL;
  const frame_result r = frame__build_op(g, op, depth, &n);
  g->state[op->id] = 2;
  if (r != FRAME_OK) return r;
  g->memo[op->id] = n;
  *out = n;
  return FRAME_OK;
}

FRAME_API frame_result frame_graph_new(frame_graph **out, const wz4_doc *doc, const wz4_op *root, const frame_source *source, char *error, size_t error_size)
{
  if (error && error_size) error[0] = 0;
  if (!out) return FRAME_ERR_ARGUMENT;
  *out = NULL;
  if (!doc || !root || !source) return FRAME_ERR_ARGUMENT;
  frame_graph *g = (frame_graph *)frame__alloc_zero(sizeof *g);
  if (!g) return FRAME_ERR_OUT_OF_MEMORY;
  g->doc = doc;
  g->source = *source;
  g->n_slots = doc->n_ops + doc->n_defaults;
  g->memo = (frame_node **)frame__alloc_zero(sizeof(frame_node *) * (size_t)g->n_slots);
  g->state = (uint8_t *)frame__alloc_zero((size_t)g->n_slots);
  g->script = script_ctx_new();
  if (!g->memo || !g->state || !g->script) {
    frame_graph_free(g);
    return FRAME_ERR_OUT_OF_MEMORY;
  }
  g->sym_time = script_symbol_add(g->script, "time");
  g->sym_base_time = script_symbol_add(g->script, "basetime");
  g->sym_local_time = script_symbol_add(g->script, "localtime");
  g->sym_low_quality = script_symbol_add(g->script, "lowquality");
  if (!g->sym_time || !g->sym_base_time || !g->sym_local_time || !g->sym_low_quality) {
    frame_graph_free(g);
    return FRAME_ERR_OUT_OF_MEMORY;
  }
  frame_result r = FRAME_OK;
  const wz4_op *src = frame__resolve(root);
  if (!src || frame__type(root) != WZ4T_Wz4Render)
    r = frame__fail(g, FRAME_ERR_FORMAT, "the root does not make a render tree", root);
  else
    r = frame__build(g, src, 0, &g->root);
  if (r == FRAME_OK && !g->root) r = frame__fail(g, FRAME_ERR_FORMAT, "the root does not make a render tree", root);
  if (r != FRAME_OK) {
    if (error && error_size) snprintf(error, error_size, "%s", g->error);
    frame_graph_free(g);
    return r;
  }
  g_m34_init(&g->shake);
  *out = g;
  return FRAME_OK;
}

FRAME_API const frame_node *frame_graph_root(const frame_graph *g) { return g ? g->root : NULL; }
FRAME_API uint32_t frame_graph_node_count(const frame_graph *g) { return g ? g->n_nodes : 0; }
FRAME_API const frame_node *frame_graph_node(const frame_graph *g, uint32_t index) { return g && index < g->n_nodes ? g->nodes[index] : NULL; }
FRAME_API const frame_lightenv *frame_graph_lightenvs(const frame_graph *g) { return g ? g->envs : NULL; }
FRAME_API void frame_graph_camera(const frame_graph *g, int *camera_flag, int *set_cam)
{
  if (camera_flag) *camera_flag = g ? g->camera_flag : 0;
  if (set_cam) *set_cam = g ? g->set_cam : 0;
}

/* ---- running a frame ---- */

static void frame__env_init(frame_lightenv *e)
{
  memset(e, 0, sizeof *e);
  e->fog_color = g_v3_make(1, 1, 1);
  e->ground_fog_color = g_v3_make(1, 1, 1);
  e->ws_ground_fog_plane = g_v4_make(0, 0, 0, 1);
  for (int i = 0; i < 4; i++) e->clip[i] = g_v4_make(0, 0, 0, 1);
  for (int i = 0; i < FRAME_LIGHTS; i++) {
    e->lights[i].ws_dir = g_v3_make(0, 1, 0);
    e->lights[i].sm_size = 8;
  }
  e->lights[0].col_front = g_v3_make(1, 1, 1);
  e->lights[0].mode = 1;
  e->dir_light = 1;
  for (int i = 0; i < 4; i++) g_m34_init(&e->matrix[i]);
}

static frame_lightenv *frame__env(frame_graph *g, int32_t index) { return index >= 0 && index < FRAME_LIGHTENVS ? &g->envs[index] : NULL; }

/* sVector30/31::InitColor(col, amp) */
static g_v3 frame__color(uint32_t col, float amp)
{
  g_v3 v;
  v.x = (float)((col & 0x00ff0000u) >> 16) / 255.0f;
  v.y = (float)((col & 0x0000ff00u) >> 8) / 255.0f;
  v.z = (float)(col & 0x000000ffu) / 255.0f;
  v.x *= amp;
  v.y *= amp;
  v.z *= amp;
  return v;
}

static float frame__sym_float(const script_symbol *s)
{
  float f = 0;
  return script_symbol_get_float(s, &f) ? f : 0;
}

static int frame__simulate(frame_graph *g, frame_node *n);

static int frame__calc(frame_graph *g, frame_node *n)
{
  if (g->sink && g->sink->sim_calc) g->sink->sim_calc(g->sink->user, n);
  if (n->code) {
    (void)script_code_execute(n->code, g->script);
    script_flush_local(g->script);
  }
  return 1;
}

static int frame__simulate_childs(frame_graph *g, frame_node *n)
{
  if (g->sink && g->sink->sim_childs) g->sink->sim_childs(g->sink->user, n);
  n->rec_flags |= 1;
  if (n->n_childs == 1) {
    frame_node *c = n->childs[0];
    if (!(c->rec_flags & 1)) return frame__simulate(g, c);
    return 1;
  }
  for (int i = 0; i < n->n_childs; i++) {
    frame_node *c = n->childs[i];
    if (c->rec_flags & 1) continue;
    script_push_global(g->script);
    if (!script_protect_global(g->script)) {
      script_pop_global(g->script);
      g->failed = FRAME_ERR_OUT_OF_MEMORY;
      return 0;
    }
    const int ok = frame__simulate(g, c);
    script_pop_global(g->script);
    if (!ok) return 0;
  }
  return 1;
}

static int frame__start(frame_graph *g, frame_node *n)
{
  memcpy(n->para, n->base, sizeof(uint32_t) * n->n_words);
  if (n->anim) anim_bind(g->script, n->cls, n->anim, n->para);
  return 1;
}

/* Wz4RenderNode::SetTimeAndSimulate: note that `time` is left at the base time, not at what it was */
static int frame__set_time_and_simulate(frame_graph *g, frame_node *n, float newtime, float localoffset)
{
  const float time = frame__sym_float(g->sym_base_time);
  const float oldlocal = frame__sym_float(g->sym_local_time);
  script_symbol_set_float(g->sym_time, newtime);
  script_symbol_set_float(g->sym_local_time, time + localoffset);
  const int ok = frame__simulate_childs(g, n);
  script_symbol_set_float(g->sym_time, time);
  script_symbol_set_float(g->sym_local_time, oldlocal);
  return ok;
}

static int frame__control(frame_graph *g, frame_node *root, int clrflg, uint32_t clrcol, int zonly);

static int frame__sim_camera(frame_graph *g, frame_node *n)
{
  frame__start(g, n);
  g->camera_flag = 1;
  const g_viewport oldview = g->view;
  const uint32_t oldflags = g->render_flags;
  g->render_flags &= ~(uint32_t)FRAME_RF_WIRE;
  g->render_flags |= FRAME_RF_MAIN;
  frame__calc(g, n);

  float zoom = FRAME_FLOAT(n, CAM_ZOOM);
  const int32_t clear = FRAME_INT(n, CAM_CLEAR);
  if (!(g->render_flags & FRAME_RF_FREECAM) || (clear & 0x40)) {
    g_m34 mat, tilt;
    g_m34_init(&mat);
    g_m34_init(&tilt);
    const int32_t mode = FRAME_INT(n, CAM_MODE) & 15;
    const g_v3 rot = FRAME_V3(n, CAM_ROT);
    switch (mode) {
    case 0: g_m34_look_at(&mat, FRAME_V3(n, CAM_TARGET), FRAME_V3(n, CAM_POSITION)); break;
    case 1:
      g_m34_euler_xyz(&mat, rot.x * G_PI2F, rot.y * G_PI2F, rot.z * G_PI2F);
      mat.l = FRAME_V3(n, CAM_POSITION);
      break;
    case 2:
      g_m34_euler_xyz(&mat, rot.x * G_PI2F, rot.y * G_PI2F, rot.z * G_PI2F);
      mat.l = g_v3_sub(FRAME_V3(n, CAM_TARGET), g_v3_scale(mat.k, FRAME_FLOAT(n, CAM_DISTANCE)));
      break;
    case 3: {
      const script_spline *sp = script_symbol_spline(n->name_sym);
      if (sp) {
        float data[8];
        memset(data, 0, sizeof data);
        const int count = sp->count;
        script_spline_eval(sp, FRAME_FLOAT(n, CAM_SPLINETIME), data, count);
        if (sp->bindings == 2 || sp->bindings == 3) {
          if (sp->bindings == 2) {
            g_m34_euler_xyz(&mat, data[3] * G_PI2F, data[4] * G_PI2F, data[5] * G_PI2F);
            mat.l = g_v3_make(data[0], data[1], data[2]);
          } else {
            g_m34_look_at(&mat, g_v3_make(data[3], data[4], data[5]), g_v3_make(data[0], data[1], data[2]));
          }
          if (count >= 6) zoom = data[6];
          if (count >= 7) {
            g_m34_euler_xyz(&tilt, 0, 0, data[7] * G_PI2F);
            mat = g_m34_mul(&tilt, &mat);
          }
        }
      }
      break;
    }
    default: break;
    }
    if (mode != 3) {
      g_m34_euler_xyz(&tilt, 0, 0, FRAME_FLOAT(n, CAM_TILT) * G_PI2F);
      mat = g_m34_mul(&tilt, &mat);
    }
    g_viewport v;
    g_viewport_init(&v);
    v.camera = g_m34_mul(&g->shake, &mat);
    v.clip_near = FRAME_FLOAT(n, CAM_NEAR);
    v.clip_far = FRAME_FLOAT(n, CAM_FAR);
    g_viewport_set_target(&v, g->window[0], g->window[1], g->window[2], g->window[3], g->target_w, g->target_h, g->aspect);
    g_viewport_set_zoom(&v, zoom);
    if (clear & 16) v.orthogonal = G_VO_ORTHOGONAL;
    g_viewport_prepare(&v);
    g->disable_shadow = (clear & 0x80) ? 1 : 0;
    g->view = v;
    if (!(clear & 0x60)) {
      g->set_cam = 1;
      g->set_cam_matrix = mat;
      g->set_cam_zoom = zoom;
    }
  }

  if (!frame__simulate_childs(g, n)) return 0;

  int clrflg = 0;
  if (clear & 1) clrflg |= FRAME_CLEAR_COLOR;
  if (clear & 2) clrflg |= FRAME_CLEAR_Z;
  clrflg |= FRAME_CLEAR_SCISSOR; /* the camera has no render target of its own */
  const int ok = (oldflags & FRAME_RF_Z) ? frame__control(g, n, 0, 0, 1) : frame__control(g, n, clrflg, n->para[n->fld[CAM_CLEARCOLOR]], 0);
  g->view = oldview;
  g->render_flags = oldflags;
  return ok;
}

static int frame__sim_clip(frame_graph *g, frame_node *n)
{
  frame__start(g, n);
  frame__calc(g, n);
  const float start = FRAME_FLOAT(n, CLIP_START), length = FRAME_FLOAT(n, CLIP_LENGTH), t0 = FRAME_FLOAT(n, CLIP_TIME0), t1 = FRAME_FLOAT(n, CLIP_TIME1);
  const int32_t flags = FRAME_INT(n, CLIP_FLAGS), enable = FRAME_INT(n, CLIP_ENABLE);
  if (flags & 4) { /* local */
    const float time = frame__sym_float(g->sym_local_time) + FRAME_FLOAT(n, CLIP_LOCALOFFSET);
    n->active = (time >= start && time < start + length);
    if (n->active && enable) return frame__set_time_and_simulate(g, n, (time - start) / length * (t1 - t0) + t0, -start + t0 * length / (t1 - t0));
  } else {
    const float time = frame__sym_float(g->sym_base_time);
    n->active = (time >= start && time < start + length);
    if (n->active && enable) {
      if (flags & 1) return frame__set_time_and_simulate(g, n, (time - start) / length * (t1 - t0) + t0, -start + t0 * length / (t1 - t0));
      return frame__simulate_childs(g, n);
    }
  }
  return 1;
}

static int frame__sim_spline(frame_graph *g, frame_node *n)
{
  script_push_global(g->script);
  script_value *v = script_make_spline_value(g->script, n->spline);
  if (!v) {
    script_pop_global(g->script);
    g->failed = FRAME_ERR_OUT_OF_MEMORY;
    return 0;
  }
  script_bind_global(g->script, n->name_sym, v);
  frame__calc(g, n);
  const int ok = frame__simulate_childs(g, n);
  script_pop_global(g->script);
  return ok;
}

static void frame__sim_modlight(frame_graph *g, frame_node *n)
{
  g_m34 trans;
  g_m34_init(&trans);
  if (FRAME_INT(n, ML_TRANSFORMENABLE) & 1) {
    const int s = n->fld[ML_SCALE];
    trans = g_srt_matrix(g_v3_make(FRAME_FLOAT_AT(n, s), FRAME_FLOAT_AT(n, s + 1), FRAME_FLOAT_AT(n, s + 2)),
                         g_v3_make(FRAME_FLOAT_AT(n, s + 3), FRAME_FLOAT_AT(n, s + 4), FRAME_FLOAT_AT(n, s + 5)),
                         g_v3_make(FRAME_FLOAT_AT(n, s + 6), FRAME_FLOAT_AT(n, s + 7), FRAME_FLOAT_AT(n, s + 8)));
  }
  frame_lightenv *env = frame__env(g, FRAME_INT(n, ML_INDEX));
  if (!env) return;
  env->ambient = frame__color(n->para[n->fld[ML_AMBIENT]], 1.0f);
  /* the original's "fake" overlay: 28 words per light, from Mode0 */
  env->dir_light = env->point_light = env->spot_light = env->shadow = env->shadow_ord = env->shadow_rand = env->spot_inner = env->spot_falloff = 0;
  for (int i = 0; i < FRAME_LIGHTS; i++) {
    const uint32_t *fp = &n->para[n->fld[ML_MODE0] + 28 * i];
    const int32_t mode = (int32_t)fp[0];
    frame_light *l = &env->lights[i];
    l->col_front = frame__color(fp[1], wz4_word_float(fp[2]));
    l->col_middle = frame__color(fp[3], wz4_word_float(fp[4]));
    l->col_back = frame__color(fp[5], wz4_word_float(fp[6]));
    l->ws_pos = g_v3_make(wz4_word_float(fp[7]), wz4_word_float(fp[8]), wz4_word_float(fp[9]));
    l->ws_dir = g_v3_unit(g_v3_neg(g_v3_make(wz4_word_float(fp[10]), wz4_word_float(fp[11]), wz4_word_float(fp[12]))));
    l->range = wz4_word_float(fp[13]);
    const float inner = wz4_word_float(fp[14]), outer = wz4_word_float(fp[15]);
    l->inner = inner > outer ? inner : outer;
    l->outer = outer;
    l->falloff = wz4_word_float(fp[16]);
    l->sm_size = (int32_t)fp[17];
    l->sm_base_bias = wz4_word_float(fp[18]);
    l->sm_filter = wz4_word_float(fp[19]) / (float)(1 << (l->sm_size & 15));
    l->sm_slope_bias = wz4_word_float(fp[20]);
    if ((mode & 15) == 1) env->dir_light = (uint8_t)(env->dir_light | (1u << i));
    if ((mode & 15) == 2) env->point_light = (uint8_t)(env->point_light | (1u << i));
    if ((mode & 15) == 3) env->spot_light = (uint8_t)(env->spot_light | (1u << i));
    if (mode & 16) env->shadow = (uint8_t)(env->shadow | (1u << i));
    if (mode & 32) env->spot_inner = (uint8_t)(env->spot_inner | (1u << i));
    if (mode & 64) env->spot_falloff = (uint8_t)(env->spot_falloff | (1u << i));
    if (!(mode & 128)) { /* not a headlight */
      l->ws_pos = g_v3_pos_mul(l->ws_pos, &trans);
      l->ws_dir = g_v3_dir_mul(l->ws_dir, &trans);
    }
    l->ws_pos_ = l->ws_pos;
    l->ws_dir_ = l->ws_dir;
    l->mode = mode;
    if ((l->sm_size & 0x30000) == 0x10000) env->shadow_ord = (uint8_t)(env->shadow_ord | (1u << i));
    if ((l->sm_size & 0x30000) == 0x20000) env->shadow_rand = (uint8_t)(env->shadow_rand | (1u << i));
    env->shadow = (uint8_t)(env->shadow & (env->dir_light | env->point_light | env->spot_light));
    env->shadow_ord = (uint8_t)(env->shadow_ord & env->shadow);
    env->shadow_rand = (uint8_t)(env->shadow_rand & env->shadow);
  }
  const int32_t ls = FRAME_INT(n, ML_LIMITSHADOWS);
  env->limit_shadow = (uint8_t)(ls & 255);
  env->limit_shadow_flags = (uint8_t)((ls >> 8) & 255);
  env->limit_shadow_center = FRAME_V3(n, ML_LIMITCENTER);
  env->limit_shadow_radius = FRAME_V3(n, ML_LIMITRADIUS);
}

static void frame__sim_modmisc(frame_graph *g, frame_node *n)
{
  frame_lightenv *env = frame__env(g, FRAME_INT(n, MM_INDEX));
  if (!env) return;
  for (int i = 0; i < 8; i++) {
    const int w = n->fld[MM_VECTOR0] + 3 * i;
    env->vector[i] = g_v4_make(FRAME_FLOAT_AT(n, w), FRAME_FLOAT_AT(n, w + 1), FRAME_FLOAT_AT(n, w + 2), 0);
    env->color[i] = frame__color(n->para[n->fld[MM_COLOR0] + 2 * i], FRAME_FLOAT_AT(n, n->fld[MM_COLOR0] + 2 * i + 1));
  }
  for (int i = 0; i < 4; i++) {
    const int s = n->fld[MM_SCALE0] + 9 * i;
    env->matrix[i] = g_srt_matrix(g_v3_make(FRAME_FLOAT_AT(n, s), FRAME_FLOAT_AT(n, s + 1), FRAME_FLOAT_AT(n, s + 2)),
                                  g_v3_make(FRAME_FLOAT_AT(n, s + 3), FRAME_FLOAT_AT(n, s + 4), FRAME_FLOAT_AT(n, s + 5)),
                                  g_v3_make(FRAME_FLOAT_AT(n, s + 6), FRAME_FLOAT_AT(n, s + 7), FRAME_FLOAT_AT(n, s + 8)));
  }
}

static void frame__sim_modlightenv(frame_graph *g, frame_node *n)
{
  frame_lightenv *env = frame__env(g, FRAME_INT(n, ME_INDEX));
  if (!env) return;
  env->features = FRAME_INT(n, ME_FEATURES);
  env->fog_add = -FRAME_FLOAT(n, ME_FOGNEAR);
  const float fog_far = FRAME_FLOAT(n, ME_FOGFAR);
  env->fog_mul = 1.0f / (0.001f > fog_far ? 0.001f : fog_far);
  env->fog_density = FRAME_FLOAT(n, ME_FOGDENSITY);
  env->fog_color = frame__color(n->para[n->fld[ME_FOGCOLOR]], 1.0f);
  env->ground_fog_add = -FRAME_FLOAT(n, ME_GFNEAR);
  const float gf = FRAME_FLOAT(n, ME_GFFAR) - FRAME_FLOAT(n, ME_GFNEAR);
  env->ground_fog_mul = 1.0f / (0.001f > gf ? 0.001f : gf);
  env->ground_fog_density = FRAME_FLOAT(n, ME_GFDENSITY);
  env->ground_fog_color = frame__color(n->para[n->fld[ME_GFCOLOR]], 1.0f);
  {
    const int w = n->fld[ME_GFPLANE];
    const g_v3 u = g_v3_unit(g_v3_make(FRAME_FLOAT_AT(n, w), FRAME_FLOAT_AT(n, w + 1), FRAME_FLOAT_AT(n, w + 2)));
    env->ws_ground_fog_plane = g_v4_make(u.x, u.y, u.z, FRAME_FLOAT_AT(n, w + 3));
  }
  for (int i = 0; i < 4; i++) env->clip[i] = g_v4_make(0, 0, 0, 1);
  const int32_t enable = FRAME_INT(n, ME_CLIPENABLE);
  for (int i = 0; i < 4; i++)
    if (enable & (1 << i)) {
      const int w = n->fld[ME_CLIP0] + 4 * i;
      const g_v3 u = g_v3_unit(g_v3_make(FRAME_FLOAT_AT(n, w), FRAME_FLOAT_AT(n, w + 1), FRAME_FLOAT_AT(n, w + 2)));
      env->clip[i] = g_v4_make(u.x, u.y, u.z, FRAME_FLOAT_AT(n, w + 3));
    }
}

static void frame__sim_modslice(frame_graph *g, frame_node *n)
{
  frame_lightenv *env = frame__env(g, FRAME_INT(n, MS_INDEX));
  if (!env) return;
  for (int i = 0; i < 4; i++) {
    const int w = n->fld[MS_POS0] + 4 * i;
    env->vector[i] = g_v4_make(FRAME_FLOAT_AT(n, w), FRAME_FLOAT_AT(n, w + 1), FRAME_FLOAT_AT(n, w + 2), FRAME_FLOAT_AT(n, w + 3));
  }
  env->vector[4].x = FRAME_FLOAT(n, MS_CLIPPHASE);
  env->vector[4].y = FRAME_FLOAT(n, MS_CLIPSIZE);
  env->vector[4].z = FRAME_FLOAT(n, MS_COLPHASE);
  env->vector[4].w = FRAME_FLOAT(n, MS_COLSIZE);
  env->vector[5].x = FRAME_FLOAT(n, MS_AMP);
  env->vector[5].y = FRAME_FLOAT(n, MS_BIAS);
  env->vector[5].z = FRAME_FLOAT(n, MS_TEXAMP);
  env->color[0] = frame__color(n->para[n->fld[MS_COLOR]], 1.0f);
}

static int frame__simulate(frame_graph *g, frame_node *n)
{
  if (g->failed) return 0;
  switch (n->kind) {
  case FRAME_PLAIN:
  case FRAME_ADD: frame__calc(g, n); return frame__simulate_childs(g, n);
  case FRAME_CAMERA: return frame__sim_camera(g, n);
  case FRAME_CLIP: return frame__sim_clip(g, n);
  case FRAME_SPLINE:
  case FRAME_BEAT: return frame__sim_spline(g, n);
  case FRAME_RENDERMESH:
    frame__start(g, n);
    frame__calc(g, n);
    return 1;
  case FRAME_TRANSFORM:
  case FRAME_LAYER2D:
    frame__start(g, n);
    frame__calc(g, n);
    return frame__simulate_childs(g, n);
  case FRAME_MODLIGHT:
  case FRAME_MODMISC:
  case FRAME_MODLIGHTENV:
  case FRAME_MODSLICE:
    frame__start(g, n);
    frame__calc(g, n);
    if (!frame__simulate_childs(g, n)) return 0;
    if (n->kind == FRAME_MODLIGHT)
      frame__sim_modlight(g, n);
    else if (n->kind == FRAME_MODMISC)
      frame__sim_modmisc(g, n);
    else if (n->kind == FRAME_MODLIGHTENV)
      frame__sim_modlightenv(g, n);
    else
      frame__sim_modslice(g, n);
    return 1;
  case FRAME_BLOOM:
  case FRAME_SSAO:
  case FRAME_DOF2:
    frame__start(g, n);
    frame__calc(g, n);
    if (!frame__simulate_childs(g, n)) return 0;
    if (n->kind == FRAME_BLOOM) {
      if (FRAME_INT(n, BL_USEZBUF)) g->render_flags |= FRAME_RF_Z;
    } else {
      g->render_flags |= FRAME_RF_Z | FRAME_RF_ZLOWRES;
    }
    return 1;
  }
  return 1;
}

/* ---- Transform, Prepare, Render ---- */

static int frame__clip_open(const frame_node *n) { return n->active && FRAME_INT(n, CLIP_ENABLE); }

static int frame__transform(frame_graph *g, frame_node *n, const g_m34 *mat);

static int frame__transform_childs(frame_graph *g, frame_node *n, const g_m34 *mat)
{
  if (++g->matrix_total > FRAME_MAX_MATRICES) {
    g->failed = FRAME_ERR_LIMIT;
    return 0;
  }
  if (n->n_matrices == n->cap_matrices) {
    const int cap = n->cap_matrices ? n->cap_matrices * 2 : 2;
    g_m34 *a = (g_m34 *)FRAME_MALLOC(sizeof(g_m34) * (size_t)cap);
    if (!a) {
      g->failed = FRAME_ERR_OUT_OF_MEMORY;
      return 0;
    }
    if (n->n_matrices) memcpy(a, n->matrices, sizeof(g_m34) * (size_t)n->n_matrices);
    FRAME_FREE(n->matrices);
    n->matrices = a;
    n->cap_matrices = cap;
  }
  n->matrices[n->n_matrices++] = *mat;
  for (int i = 0; i < n->n_childs; i++)
    if (!frame__transform(g, n->childs[i], mat)) return 0;
  return 1;
}

static int frame__transform(frame_graph *g, frame_node *n, const g_m34 *mat)
{
  if (n->kind == FRAME_CLIP && !frame__clip_open(n)) return 1;
  if (n->kind == FRAME_TRANSFORM) {
    const g_m34 mul = g_srt_matrix(FRAME_V3(n, TR_SCALE), FRAME_V3(n, TR_ROT), FRAME_V3(n, TR_TRANS));
    const g_m34 m = g_m34_mul(&mul, mat);
    return frame__transform_childs(g, n, &m);
  }
  return frame__transform_childs(g, n, mat);
}

static void frame__clear_matrices(frame_graph *g, frame_node *n)
{
  if (n->mat_epoch == g->mat_epoch) return;
  n->mat_epoch = g->mat_epoch;
  n->n_matrices = 0;
  for (int i = 0; i < n->n_childs; i++) frame__clear_matrices(g, n->childs[i]);
}

static void frame__prepare(frame_graph *g, frame_node *n);

static void frame__prepare_childs(frame_graph *g, frame_node *n)
{
  for (int i = 0; i < n->n_childs; i++) {
    frame_node *c = n->childs[i];
    if (!(c->rec_flags & g->rec_mask)) {
      c->rec_flags |= g->rec_mask;
      frame__prepare(g, c);
    }
  }
}

static void frame__layer_quad(frame_graph *g, frame_node *n)
{
  const float screen_x = (float)(g->window[2] - g->window[0]), screen_y = (float)(g->window[3] - g->window[1]);
  const int32_t aspect_para = FRAME_INT(n, L2_ASPECT), align = FRAME_INT(n, L2_ALIGN);
  float aspect = 1.0f;
  switch (aspect_para & 3) {
  case 1: aspect = screen_x / screen_y; break;
  case 2: aspect = (float)n->tex_w / (float)n->tex_h; break;
  default: break;
  }
  float size_y = screen_y;
  if (aspect_para & 4) size_y *= (float)n->tex_h / n->doc_screen_y;
  float size_x = size_y * aspect;
  if (!(aspect_para & 4)) {
    if (size_y > screen_y) {
      size_x *= screen_y / size_y;
      size_y = screen_y;
    }
    if (size_x > screen_x) {
      size_y *= screen_x / size_x;
      size_x = screen_x;
    }
  }
  float xalign = 0, yalign = 0;
  switch (align & 3) {
  case 0: xalign = 0.0f; break;
  case 1: xalign = 0.5f; break;
  case 2: xalign = 1.0f; break;
  default: break;
  }
  switch (align & 12) {
  case 0: yalign = 0.0f; break;
  case 4: yalign = 0.5f; break;
  case 8: yalign = 1.0f; break;
  default: break;
  }
  const int c = n->fld[L2_CENTER], s = n->fld[L2_SIZE], su = n->fld[L2_SCALEUV], sr = n->fld[L2_SCROLLUV], su2 = n->fld[L2_SCALEUV2],
            sr2 = n->fld[L2_SCROLLUV2];
  float q[16];
  memset(q, 0, sizeof q);
  q[0] = FRAME_FLOAT_AT(n, c) * screen_x - FRAME_FLOAT_AT(n, s) * size_x * xalign;
  q[2] = FRAME_FLOAT_AT(n, c) * screen_x + FRAME_FLOAT_AT(n, s) * size_x * (1 - xalign);
  q[1] = FRAME_FLOAT_AT(n, c + 1) * screen_y - FRAME_FLOAT_AT(n, s + 1) * size_y * yalign;
  q[3] = FRAME_FLOAT_AT(n, c + 1) * screen_y + FRAME_FLOAT_AT(n, s + 1) * size_y * (1 - yalign);
  q[4] = FRAME_FLOAT_AT(n, sr);
  q[6] = FRAME_FLOAT_AT(n, sr) + FRAME_FLOAT_AT(n, su);
  q[5] = FRAME_FLOAT_AT(n, sr + 1);
  q[7] = FRAME_FLOAT_AT(n, sr + 1) + FRAME_FLOAT_AT(n, su + 1);
  q[8] = FRAME_FLOAT_AT(n, sr2);
  q[10] = FRAME_FLOAT_AT(n, sr2) + FRAME_FLOAT_AT(n, su2);
  q[9] = FRAME_FLOAT_AT(n, sr2 + 1);
  q[11] = FRAME_FLOAT_AT(n, sr2 + 1) + FRAME_FLOAT_AT(n, su2 + 1);
  q[12] = 0.0f;
  memcpy(&q[13], &n->para[n->fld[L2_COLOR]], sizeof(uint32_t));
  if (g->sink && g->sink->layer_quad) g->sink->layer_quad(g->sink->user, n, q);
}

static void frame__prepare(frame_graph *g, frame_node *n)
{
  switch (n->kind) {
  case FRAME_CLIP:
    if (frame__clip_open(n)) frame__prepare_childs(g, n);
    break;
  case FRAME_RENDERMESH:
    if (g->sink && g->sink->prepare_mesh) g->sink->prepare_mesh(g->sink->user, n);
    break;
  case FRAME_LAYER2D: frame__layer_quad(g, n); break;
  default: frame__prepare_childs(g, n); break;
  }
}

static void frame__render(frame_graph *g, frame_node *n);

static void frame__render_childs(frame_graph *g, frame_node *n)
{
  for (int i = 0; i < n->n_childs; i++) {
    frame_node *c = n->childs[i];
    if (!(c->rec_flags & g->rec_mask)) {
      c->rec_flags |= g->rec_mask;
      frame__render(g, c);
    }
  }
}

static void frame__render(frame_graph *g, frame_node *n)
{
  const frame_sink *sink = g->sink;
  switch (n->kind) {
  case FRAME_CLIP:
    if (frame__clip_open(n)) frame__render_childs(g, n);
    break;
  case FRAME_MODLIGHT:
  case FRAME_MODMISC:
  case FRAME_MODLIGHTENV:
  case FRAME_MODSLICE: break; /* their Render does nothing */
  case FRAME_RENDERMESH:
    if (FRAME_INT(n, RM_INSTANCES)) {
      if (sink && sink->draw_instances) sink->draw_instances(sink->user, n, g->render_mode);
    } else {
      for (int i = 0; i < n->n_matrices; i++) {
        g_frustum fri;
        g_frustum_transform(&fri, &g->frustum, &n->matrices[i]);
        for (uint32_t c = 0; c < n->n_clusters; c++) n->tests[c] = (uint8_t)g_frustum_is_inside(&fri, &n->bounds[c]);
        if (sink && sink->draw_mesh) sink->draw_mesh(sink->user, n, g->render_mode, &n->matrices[i], n->tests, n->n_clusters);
      }
    }
    break;
  case FRAME_LAYER2D:
    if ((g->render_mode & FRAME_TARGET_MASK) == FRAME_TARGET_MAIN && sink && sink->layer_draw) sink->layer_draw(sink->user, n);
    break;
  case FRAME_BLOOM:
  case FRAME_SSAO:
  case FRAME_DOF2:
    frame__render_childs(g, n);
    if ((g->render_mode & FRAME_TARGET_MASK) == FRAME_TARGET_MAIN && sink && sink->effect) sink->effect(sink->user, n);
    break;
  default: frame__render_childs(g, n); break;
  }
}

static int frame__next_mask(frame_graph *g)
{
  g->rec_mask *= 2;
  if (!g->rec_mask) {
    g->failed = FRAME_ERR_LIMIT;
    return 0;
  }
  return 1;
}

static int frame__pass(frame_graph *g, frame_node *root, int mode)
{
  g->render_mode = mode;
  if (g->sink && g->sink->pass) g->sink->pass(g->sink->user, mode, 1);
  frame__render(g, root);
  if (g->sink && g->sink->pass) g->sink->pass(g->sink->user, mode, 0);
  g->render_mode = 0;
  return frame__next_mask(g);
}

/* Wz4RenderContext::RenderControl and RenderControlZ */
static int frame__control(frame_graph *g, frame_node *root, int clrflg, uint32_t clrcol, int zonly)
{
  g_m34 mat;
  g_m34_init(&mat);
  g->mat_epoch++;
  frame__clear_matrices(g, root);
  g->matrix_total = 0;
  if (!frame__transform(g, root, &mat)) return 0;
  g_frustum_init(&g->frustum, &g->view.model_screen);

  frame_control c;
  c.root = root;
  c.zonly = zonly;
  c.clear_flags = clrflg;
  c.clear_color = clrcol;
  c.render_flags = g->render_flags;
  c.view = &g->view;
  c.envs = g->envs;
  for (int i = 0; i < 4; i++) c.window[i] = g->window[i];
  if (g->sink && g->sink->control) g->sink->control(g->sink->user, &c);

  frame__prepare(g, root);
  if (!frame__next_mask(g)) return 0;
  if (zonly) {
    if (!frame__pass(g, root, FRAME_TARGET_ZONLY)) return 0;
  } else {
    if (g->render_flags & FRAME_RF_WIRE) {
      if (!frame__pass(g, root, FRAME_TARGET_WIRE)) return 0;
    }
    if (g->render_flags & FRAME_RF_Z) {
      if (!frame__pass(g, root, FRAME_TARGET_ZNORMAL)) return 0;
    }
    if (g->render_flags & FRAME_RF_MAIN) {
      if (!frame__pass(g, root, FRAME_TARGET_MAIN)) return 0;
    }
  }
  if (g->sink && g->sink->control_end) g->sink->control_end(g->sink->user, &c);
  return 1;
}

static void frame__clear_rec_flags(frame_graph *g, frame_node *n)
{
  if (n->mat_epoch == g->mat_epoch) return;
  n->mat_epoch = g->mat_epoch;
  n->rec_flags = 0;
  for (int i = 0; i < n->n_childs; i++) frame__clear_rec_flags(g, n->childs[i]);
}

FRAME_API frame_result frame_run(frame_graph *g, int32_t time_beat, int32_t width, int32_t height, const frame_sink *sink)
{
  if (!g || width < 1 || height < 1) return FRAME_ERR_ARGUMENT;
  g->sink = sink;
  g->failed = FRAME_OK;
  g->render_flags = FRAME_RF_MAIN;
  g->camera_flag = 0;
  g->set_cam = 0;
  g->disable_shadow = 0;
  g->render_mode = 0;
  g->window[0] = 0;
  g->window[1] = 0;
  g->window[2] = width;
  g->window[3] = height;
  g->target_w = width;
  g->target_h = height;
  g->aspect = (float)width / (float)height;
  g_m34_init(&g->shake);

  /* the player's default viewport (DoPaint) */
  g_viewport_init(&g->default_view);
  g_viewport_set_target(&g->default_view, 0, 0, width, height, width, height, g->aspect);
  g_viewport_prepare(&g->default_view);
  g->view = g->default_view;

  /* ModMtrlType_::BeginShow */
  for (int i = 0; i < FRAME_LIGHTENVS; i++) {
    frame__env_init(&g->envs[i]);
    g->envs[i].lights[0].ws_dir = g_v3_neg(g->default_view.camera.k);
  }

  g->mat_epoch++;
  frame__clear_rec_flags(g, g->root);
  g->rec_mask = 2;

  script_begin(g->script);
  script_value *v_time = script_make_value(g->script, SCRIPT_FLOAT, 1), *v_base = script_make_value(g->script, SCRIPT_FLOAT, 1);
  script_value *v_local = script_make_value(g->script, SCRIPT_FLOAT, 1), *v_low = script_make_value(g->script, SCRIPT_INT, 1);
  if (!v_time || !v_base || !v_local || !v_low) {
    script_end(g->script);
    return FRAME_ERR_OUT_OF_MEMORY;
  }
  {
    const float base = (float)time_beat / 65536.0f;
    const float time = gm_modf((float)time_beat / 65536.0f / 16, 1);
    memcpy(script_value_words(v_base), &base, sizeof base);
    memcpy(script_value_words(v_time), &time, sizeof time);
    memcpy(script_value_words(v_local), &base, sizeof base);
    script_value_words(v_low)[0] = 0;
  }
  script_bind_global(g->script, g->sym_time, v_time);
  script_bind_global(g->script, g->sym_base_time, v_base);
  script_bind_global(g->script, g->sym_local_time, v_local);
  script_bind_global(g->script, g->sym_low_quality, v_low);

  const int ok = frame__simulate(g, g->root);
  script_end(g->script);
  if (!ok) return g->failed ? g->failed : FRAME_ERR_LIMIT;

  if (g->camera_flag == 0) { /* no camera: the default one */
    g->view = g->default_view;
    if (!frame__control(g, g->root, FRAME_CLEAR_ALL, 0xff000000u, 0)) return g->failed ? g->failed : FRAME_ERR_LIMIT;
  }
  return FRAME_OK;
}

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif

#endif /* FRAME_IMPLEMENTATION_DONE */
#endif /* FRAME_IMPLEMENTATION */
