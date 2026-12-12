/* mesh_ops.h - the mesh and BSP operators of the document - single-header C99 library (stb style)

   Evaluates what wz4_mesh_ops.ops and wz4_bsp_ops.ops define for the production: the generators Grid and Cube, the modifiers Transform, TransformEx,
   Invert and SetMaterial, the combiners Add and Multiply (old), and the three BSP operators FromMesh, SliceAndDice and BSPToMesh, over a loaded
   document (wz4.h), with the algorithms of mesh.h and bsp.h. The operators of the other types (render nodes, particles, ...) are not evaluated here:
   asking for one is an error; they take the meshes through bop/mop_calc_all's pinned results.

   HOW AN OPERATOR FINDS ITS INPUTS is wBuilder::ParseR (wz4_inputs.h). Store and Load are plain pass-throughs: the object is shared.

   MEMORY. The meshes of the production are big (the splitter cube has 265,024 faces and 625,952 vertices, a morph grid 811,200 vertices), and the
   operators that modify their input (Transform, TransformEx, Invert, SetMaterial) work in place in the original, when nothing else uses the input
   (wExecutive: `in->RefCount==1`). mop_calc_all does the same: it first counts the consumers of every result among the operators it will run,
   marks the results that something else needs (a render operator, a store that is read later) as pinned, and frees every other result as soon as
   its last consumer has run; the last consumer takes it over instead of copying it. mop_calc (a single operator, on demand) keeps everything.

   USAGE
     In exactly one translation unit:   #define MESH_OPS_IMPLEMENTATION  (plus MESH_, BSP_, GEOM_, GFXMATH_ and WZ4_IMPLEMENTATION)
                                        #include <cube/core/mesh_ops.h>

     mop_cache *c = mop_cache_new(doc, NULL);
     const mop_obj *o;  mop_calc(c, wz4_find_store(doc, "morphgrid"), &o);   // o->type == MOP_MESH, o->mesh
     mop_cache_free(c);

   CONFIGURATION: MESH_OPS_STATIC, MOP_MALLOC/MOP_FREE.

   LICENSE: BSD (the original code).
*/
#ifndef MESH_OPS_H_INCLUDED
#define MESH_OPS_H_INCLUDED

#include <cube/core/bsp.h>
#include <cube/core/mesh.h>
#include <cube/core/wz4.h>
#include <cube/core/wz4_inputs.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef MOP_API
#ifdef MESH_OPS_STATIC
#define MOP_API static
#else
#define MOP_API extern
#endif
#endif

typedef enum mop_result {
  MOP_OK = 0,
  MOP_ERR_ARGUMENT,
  MOP_ERR_LIMIT,
  MOP_ERR_OUT_OF_MEMORY,
  MOP_ERR_UNSUPPORTED, /* an operator or class this layer does not evaluate */
  MOP_ERR_FORMAT,      /* the document does not fit the class (too few parameters, a missing input, a cycle) */
  MOP_ERR_OPERATOR     /* the operator itself failed (the original's cmd->SetError); mop_error says why */
} mop_result;

MOP_API const char *mop_result_string(mop_result r);

typedef enum mop_type { MOP_NONE = 0, MOP_MESH, MOP_BSP } mop_type;

typedef struct mop_obj {
  mop_type type;
  const mesh *mesh;
  const bsp *bsp;
} mop_obj;

/* Called after an operator has run, before its inputs are released: the observer sees every intermediate result. */
typedef void (*mop_observe_fn)(void *user, const wz4_op *op, const mop_obj *obj);

typedef struct mop_env {
  mop_observe_fn observe;
  void *user;
} mop_env;

typedef struct mop_cache mop_cache;

MOP_API mop_cache *mop_cache_new(const wz4_doc *doc, const mop_env *env);
MOP_API void mop_cache_free(mop_cache *c);
/* Evaluates `op` and what it needs; everything is kept. *out is owned by the cache. */
MOP_API mop_result mop_calc(mop_cache *c, const wz4_op *op, const mop_obj **out);
/* The result of an operator that mop_calc_all kept (pinned), or NULL. */
MOP_API const mop_obj *mop_get(mop_cache *c, const wz4_op *op);
/* Frees the result of one op (computed again if asked for). */
MOP_API void mop_release(mop_cache *c, const wz4_op *op);
/* Frees the vertices and faces of every mesh the cache holds, and its BSPs (the results of BSPToMesh are meshes: the BSP trees are not needed any more), and
   returns how many bytes that was. `keep` (may be NULL) is called for each mesh first, to take what the caller still wants from its faces. After this the
   cache must not run operators again and the meshes are only good for their clusters. */
MOP_API uint64_t mop_drop_geometry(mop_cache *c, void (*keep)(void *user, const mesh *m), void *user);
MOP_API const char *mop_error(const mop_cache *c);
MOP_API uint32_t mop_runs(const mop_cache *c);

typedef struct mop_stats {
  uint32_t mesh_ops, bsp_ops; /* operators run, without Store and Load */
  uint32_t meshes, bsps;      /* objects held at the end: the pinned results (a Store or a Load shares its source's) */
  uint64_t vertices, faces;   /* of the meshes held */
  uint64_t bytes;             /* what they occupy */
  uint64_t peak_bytes;        /* the most the finished results occupied at one time */
} mop_stats;
/* Runs every mesh and BSP operator among the page ops marked in marks[] (doc->n_ops entries, as wz4_reachable fills them) in file order. The
   consumers are counted first: what no other operator needs is freed as soon as its last consumer has run. Stops at the first failure. */
MOP_API mop_result mop_calc_all(mop_cache *c, const uint8_t *marks, mop_stats *stats);

/* The same in steps: mop_calc_all is mop_run_begin, mop_run_step to the end and mop_run_end, so the two cannot differ. One step runs the
   next operator that has to run (the biggest, the splittercube's BSP, takes a few hundred milliseconds). A run that is not taken to its end
   must still be ended (mop_run_end), which makes the cache usable for other calls again. */
typedef struct mop_run {
  uint32_t next;  /* index of the next operator to look at */
  uint32_t total; /* operators the run will run */
  uint32_t done;
  mop_result result;
  mop_stats st;
} mop_run;
MOP_API mop_result mop_run_begin(mop_cache *c, const uint8_t *marks, mop_run *run);
MOP_API mop_result mop_run_step(mop_cache *c, const uint8_t *marks, mop_run *run, int *finished);
/* Fills run->st (what is held, when the run succeeded) and returns the run's result. */
MOP_API mop_result mop_run_end(mop_cache *c, mop_run *run);

#ifdef __cplusplus
}
#endif
#endif /* MESH_OPS_H_INCLUDED */

#ifdef MESH_OPS_IMPLEMENTATION
#ifndef MESH_OPS_IMPLEMENTATION_DONE
#define MESH_OPS_IMPLEMENTATION_DONE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef MOP_MALLOC
#define MOP_MALLOC(n) malloc(n)
#define MOP_FREE(p)   free(p)
#endif

MOP_API const char *mop_result_string(mop_result r)
{
  switch (r) {
  case MOP_OK: return "ok";
  case MOP_ERR_ARGUMENT: return "bad argument";
  case MOP_ERR_LIMIT: return "over a limit";
  case MOP_ERR_OUT_OF_MEMORY: return "out of memory";
  case MOP_ERR_UNSUPPORTED: return "not supported";
  case MOP_ERR_FORMAT: return "the document does not fit the class";
  case MOP_ERR_OPERATOR: return "the operator failed";
  }
  return "?";
}

/* what one result holds; a Store or a Load shares it with its source (refs) */
typedef struct mop__obj {
  int refs;
  mesh *m;
  bsp *b;
  uint64_t bytes;
  uint32_t seen; /* for the statistics */
} mop__obj;

enum { MOP_STATE_NEW = 0, MOP_STATE_RUNNING, MOP_STATE_DONE };

typedef struct mop__slot {
  uint8_t state;
  uint8_t ran;     /* has run in the current mop_calc_all */
  uint8_t pinned;  /* something other than a mesh operator needs the result: kept */
  int32_t pending; /* consumers that have not run yet (only while mop_calc_all counts) */
  mop__obj *obj;
  mop_obj view;
} mop__slot;

struct mop_cache {
  const wz4_doc *doc;
  mop_env env;
  uint32_t n_slots;
  mop__slot *slots;
  uint32_t runs;
  int depth;
  int counted;                    /* mop_calc_all: pending and pinned are valid, results may be released and taken over */
  uint64_t live_bytes, peak_bytes;
  uint32_t n_mesh_ops, n_bsp_ops; /* run in the current mop_calc_all */
  uint32_t seen_epoch;
  char error[256];
};

#define MOP_MAX_DEPTH  256
#define MOP_MAX_INPUTS 64

MOP_API mop_cache *mop_cache_new(const wz4_doc *doc, const mop_env *env)
{
  if (!doc) return NULL;
  mop_cache *c = (mop_cache *)MOP_MALLOC(sizeof *c);
  if (!c) return NULL;
  memset(c, 0, sizeof *c);
  c->doc = doc;
  if (env) c->env = *env;
  c->n_slots = doc->n_ops + doc->n_defaults;
  c->slots = (mop__slot *)MOP_MALLOC(sizeof(mop__slot) * (c->n_slots ? c->n_slots : 1));
  if (!c->slots) {
    MOP_FREE(c);
    return NULL;
  }
  memset(c->slots, 0, sizeof(mop__slot) * (c->n_slots ? c->n_slots : 1));
  return c;
}

static uint64_t mop__mesh_bytes(const mesh *m)
{ return (uint64_t)m->cap_vertices * sizeof(mesh_vertex) + (uint64_t)m->cap_faces * sizeof(mesh_face) + (uint64_t)m->cap_clusters * sizeof(mesh_cluster); }

static void mop__obj_unref(mop_cache *c, mop__obj *o)
{
  if (!o || --o->refs > 0) return;
  c->live_bytes -= o->bytes;
  mesh_free(o->m);
  bsp_free(o->b);
  MOP_FREE(o);
}

static mop__obj *mop__obj_new(mesh *m, bsp *b)
{
  mop__obj *o = (mop__obj *)MOP_MALLOC(sizeof *o);
  if (!o) return NULL;
  memset(o, 0, sizeof *o);
  o->refs = 1;
  o->m = m;
  o->b = b;
  return o;
}

/* an object has its final size when its operator is done */
static void mop__obj_account(mop_cache *c, mop__obj *o)
{
  o->bytes = o->m ? mop__mesh_bytes(o->m) : 0;
  c->live_bytes += o->bytes;
  if (c->live_bytes > c->peak_bytes) c->peak_bytes = c->live_bytes;
}

static void mop__free_slot(mop_cache *c, mop__slot *s)
{
  mop__obj_unref(c, s->obj);
  s->obj = NULL;
  s->state = MOP_STATE_NEW;
  memset(&s->view, 0, sizeof s->view);
}

MOP_API void mop_cache_free(mop_cache *c)
{
  if (!c) return;
  for (uint32_t i = 0; i < c->n_slots; i++) mop__free_slot(c, &c->slots[i]);
  MOP_FREE(c->slots);
  MOP_FREE(c);
}

MOP_API const char *mop_error(const mop_cache *c) { return c ? c->error : ""; }
MOP_API uint32_t mop_runs(const mop_cache *c) { return c ? c->runs : 0; }

MOP_API void mop_release(mop_cache *c, const wz4_op *op)
{
  if (!c || !op || op->id >= c->n_slots) return;
  mop__free_slot(c, &c->slots[op->id]);
}

static mop_result mop__fail(mop_cache *c, const wz4_op *op, mop_result r, const char *what)
{
  if (!c->error[0]) {
    if (op)
      snprintf(c->error, sizeof c->error, "%s %s (op %d.%d): %s", op->class_name, op->type_name, (int)op->page, (int)op->index, what);
    else
      snprintf(c->error, sizeof c->error, "%s", what);
  }
  return r;
}

static mop_result mop__from_mesh(mesh_result r)
{
  switch (r) {
  case MESH_OK: return MOP_OK;
  case MESH_ERR_ARGUMENT: return MOP_ERR_ARGUMENT;
  case MESH_ERR_LIMIT: return MOP_ERR_LIMIT;
  case MESH_ERR_OUT_OF_MEMORY: return MOP_ERR_OUT_OF_MEMORY;
  default: return MOP_ERR_FORMAT;
  }
}

static mop_result mop__from_bsp(bsp_error e)
{
  switch (e) {
  case BSP_OK: return MOP_OK;
  case BSP_ERR_OUT_OF_MEMORY: return MOP_ERR_OUT_OF_MEMORY;
  case BSP_ERR_LIMIT: return MOP_ERR_LIMIT;
  case BSP_ERR_ARGUMENT:
  case BSP_ERR_BAD_MESH: return MOP_ERR_FORMAT;
  default: return MOP_ERR_OPERATOR;
  }
}

typedef struct mop__args {
  const wz4_op *op;
  int ok;
} mop__args;

static uint32_t mop__w(mop__args *a, const char *field, int sub)
{
  const int w = wz4_field_word(a->op->cls, field);
  if (w < 0 || (uint32_t)(w + sub) >= a->op->n_words) {
    a->ok = 0;
    return 0;
  }
  return a->op->words[w + sub];
}
static int32_t mop__i(mop__args *a, const char *field, int sub) { return (int32_t)mop__w(a, field, sub); }
static float mop__f(mop__args *a, const char *field, int sub) { return wz4_word_float(mop__w(a, field, sub)); }
static g_v3 mop__v3(mop__args *a, const char *field) { return g_v3_make(mop__f(a, field, 0), mop__f(a, field, 1), mop__f(a, field, 2)); }

/* Store, Load and the ops without code (Nop: the type comes from the input) hand input 0 on: the executive gives them the output of their input */
static int mop__is_pass(const wz4_op *op) { return op->cls && (op->cls->flags & (WZ4_CF_STORE | WZ4_CF_LOAD | WZ4_CF_TYPEFROMINPUT)); }

/* the type an op delivers; AnyType ops have the type of their first input */
static int mop__type(const wz4_op *op)
{
  for (int depth = 0; op && op->cls && depth < MOP_MAX_DEPTH; depth++) {
    if (op->cls->type != WZ4T_AnyType && !(op->cls->flags & WZ4_CF_TYPEFROMINPUT)) return op->cls->type;
    const wz4_op *in[MOP_MAX_INPUTS];
    uint32_t n = 0;
    if (!wz4_op_inputs(op, in, MOP_MAX_INPUTS, &n) || n < 1) return op->cls->type;
    op = in[0];
  }
  return -1;
}
static int mop__is_mesh_type(const wz4_op *op)
{
  const int t = mop__type(op);
  return t == WZ4T_Wz4Mesh || t == WZ4T_Wz4BSP;
}

/* the operators this layer runs */
static int mop__evaluates(const wz4_op *op)
{
  if (!op->cls) return 0;
  if (mop__is_pass(op)) return mop__is_mesh_type(op);
  switch (op->class_index) {
  case WZ4C_Wz4Mesh_Grid:
  case WZ4C_Wz4Mesh_Cube:
  case WZ4C_Wz4Mesh_Add:
  case WZ4C_Wz4Mesh_Transform:
  case WZ4C_Wz4Mesh_TransformEx:
  case WZ4C_Wz4Mesh_Invert:
  case WZ4C_Wz4Mesh_Multiply:
  case WZ4C_Wz4Mesh_SetMaterial:
  case WZ4C_Wz4Mesh_BSPToMesh:
  case WZ4C_Wz4BSP_FromMesh:
  case WZ4C_Wz4BSP_SliceAndDice: return 1;
  default: return 0;
  }
}

/* the operator a material comes from: Store and Load only pass it on (the original compares the material objects by pointer) */
static const wz4_op *mop__material_source(const wz4_op *op)
{
  for (int depth = 0; op && depth < MOP_MAX_DEPTH; depth++) {
    if (!mop__is_pass(op)) return op;
    const wz4_op *in[MOP_MAX_INPUTS];
    uint32_t n = 0;
    if (!wz4_op_inputs(op, in, MOP_MAX_INPUTS, &n) || n < 1) return NULL;
    op = in[0];
  }
  return NULL;
}

static mop_result mop__run(mop_cache *c, const wz4_op *op, mop__slot *slot);

/* a result that has been consumed once more: freed when nothing needs it any more */
static void mop__consume(mop_cache *c, mop__slot *in)
{
  if (!c->counted) return;
  if (--in->pending <= 0 && !in->pinned) mop__free_slot(c, in);
}

static mop_result mop__calc(mop_cache *c, const wz4_op *op, mop__slot **out)
{
  if (!op || op->id >= c->n_slots) return mop__fail(c, NULL, MOP_ERR_ARGUMENT, "no such operator");
  mop__slot *s = &c->slots[op->id];
  if (s->state == MOP_STATE_DONE) {
    *out = s;
    return MOP_OK;
  }
  if (s->state == MOP_STATE_RUNNING) return mop__fail(c, op, MOP_ERR_FORMAT, "cyclic connection");
  if (c->depth >= MOP_MAX_DEPTH) return mop__fail(c, op, MOP_ERR_LIMIT, "operators nested too deep");
  s->state = MOP_STATE_RUNNING;
  c->depth++;
  const mop_result r = mop__run(c, op, s);
  c->depth--;
  if (r != MOP_OK) {
    mop__free_slot(c, s);
    return r;
  }
  s->state = MOP_STATE_DONE;
  s->ran = 1;
  s->view.type = s->obj->b ? MOP_BSP : MOP_MESH;
  s->view.mesh = s->obj->m;
  s->view.bsp = s->obj->b;
  *out = s;
  return MOP_OK;
}

/* the mesh an input delivers */
static mop_result mop__input_mesh(mop_cache *c, const wz4_op *op, const wz4_op *in, mop__slot **out)
{
  if (!in) return mop__fail(c, op, MOP_ERR_FORMAT, "required input is missing");
  mop_result r = mop__calc(c, in, out);
  if (r != MOP_OK) return r;
  if (!(*out)->obj || !(*out)->obj->m) return mop__fail(c, op, MOP_ERR_FORMAT, "input is not a mesh");
  return MOP_OK;
}

static mop_result mop__input_bsp(mop_cache *c, const wz4_op *op, const wz4_op *in, mop__slot **out)
{
  if (!in) return mop__fail(c, op, MOP_ERR_FORMAT, "required input is missing");
  mop_result r = mop__calc(c, in, out);
  if (r != MOP_OK) return r;
  if (!(*out)->obj || !(*out)->obj->b) return mop__fail(c, op, MOP_ERR_FORMAT, "input is not a BSP tree");
  return MOP_OK;
}

/* The object a modifying operator works on: the input's own when nothing else needs it (the original's passinput), else a copy. */
static mop_result mop__edit_mesh(mop_cache *c, const wz4_op *op, mop__slot *in, mop__slot *slot, int *took)
{
  *took = 0;
  mop__obj *o = in->obj;
  if (c->counted && !in->pinned && in->pending == 1 && o->refs == 1) {
    slot->obj = o; /* the input slot gives it up: this operator is its last consumer */
    in->obj = NULL;
    in->state = MOP_STATE_NEW;
    in->pending = 0;
    c->live_bytes -= o->bytes;
    *took = 1;
    return MOP_OK;
  }
  mesh *m = NULL;
  mop_result r = mop__from_mesh(mesh_clone(&m, o->m));
  if (r != MOP_OK) return mop__fail(c, op, r, "cannot copy the input");
  slot->obj = mop__obj_new(m, NULL);
  if (!slot->obj) {
    mesh_free(m);
    return mop__fail(c, op, MOP_ERR_OUT_OF_MEMORY, "out of memory");
  }
  return MOP_OK;
}

static mop_result mop__finish(mop_cache *c, const wz4_op *op, mop__slot *slot)
{
  mesh_trim(slot->obj->m);
  mop__obj_account(c, slot->obj);
  c->runs++;
  if (op->class_index == WZ4C_Wz4BSP_FromMesh || op->class_index == WZ4C_Wz4BSP_SliceAndDice)
    c->n_bsp_ops++;
  else
    c->n_mesh_ops++;
  if (c->env.observe) {
    mop_obj v;
    v.type = slot->obj->b ? MOP_BSP : MOP_MESH;
    v.mesh = slot->obj->m;
    v.bsp = slot->obj->b;
    c->env.observe(c->env.user, op, &v);
  }
  return MOP_OK;
}

static mop_result mop__new_mesh_obj(mop_cache *c, const wz4_op *op, mop__slot *slot, mesh **m)
{
  mop_result r = mop__from_mesh(mesh_new(m));
  if (r != MOP_OK) return mop__fail(c, op, r, "out of memory");
  slot->obj = mop__obj_new(*m, NULL);
  if (!slot->obj) {
    mesh_free(*m);
    *m = NULL;
    return mop__fail(c, op, MOP_ERR_OUT_OF_MEMORY, "out of memory");
  }
  return MOP_OK;
}

static mop_result mop__run(mop_cache *c, const wz4_op *op, mop__slot *slot)
{
  const wz4_class_info *cls = op->cls;
  if (!cls) return mop__fail(c, op, MOP_ERR_UNSUPPORTED, "class is not in the table");
  if (!mop__is_pass(op) && !mop__evaluates(op)) return mop__fail(c, op, MOP_ERR_UNSUPPORTED, "operator is not a mesh or BSP operator");
  const wz4_op *in[MOP_MAX_INPUTS];
  uint32_t n_in = 0;
  if (!wz4_op_inputs(op, in, MOP_MAX_INPUTS, &n_in)) return mop__fail(c, op, MOP_ERR_LIMIT, "too many inputs");
  mop__args a = { op, 1 };
  mop_result r;
  mesh *m = NULL;
  const int ci = op->class_index;
  mop__slot *src = NULL;

  if (mop__is_pass(op)) { /* a pass-through: this op is its input */
    if (n_in < 1) return mop__fail(c, op, MOP_ERR_FORMAT, "required input is missing");
    if (!in[0]) return mop__fail(c, op, MOP_ERR_FORMAT, "required input is missing");
    r = mop__calc(c, in[0], &src);
    if (r != MOP_OK) return r;
    slot->obj = src->obj;
    slot->obj->refs++;
    c->runs++;
    if (c->env.observe) {
      mop_obj v;
      v.type = slot->obj->b ? MOP_BSP : MOP_MESH;
      v.mesh = slot->obj->m;
      v.bsp = slot->obj->b;
      c->env.observe(c->env.user, op, &v);
    }
    mop__consume(c, src);
    return MOP_OK;
  }

  if (ci == WZ4C_Wz4Mesh_Grid || ci == WZ4C_Wz4Mesh_Cube) {
    if ((r = mop__new_mesh_obj(c, op, slot, &m)) != MOP_OK) return r;
    if (ci == WZ4C_Wz4Mesh_Grid) {
      const int32_t tx = mop__i(&a, "Tesselate", 0), tz = mop__i(&a, "Tesselate", 1), sides = mop__i(&a, "Sides", 0);
      const float size = mop__f(&a, "Size", 0);
      if (!a.ok) return mop__fail(c, op, MOP_ERR_FORMAT, "the document has fewer parameters than the class");
      r = mop__from_mesh(mesh_op_grid(m, tx, tz, sides, size));
    } else {
      const int32_t tx = mop__i(&a, "Tesselate", 0), ty = mop__i(&a, "Tesselate", 1), tz = mop__i(&a, "Tesselate", 2);
      const g_v3 scale = mop__v3(&a, "Scale");
      if (!a.ok) return mop__fail(c, op, MOP_ERR_FORMAT, "the document has fewer parameters than the class");
      r = mop__from_mesh(mesh_op_cube(m, tx, ty, tz, scale));
    }
    if (r != MOP_OK) return mop__fail(c, op, r, "cannot make the mesh");
    return mop__finish(c, op, slot);
  }

  if (ci == WZ4C_Wz4Mesh_Transform || ci == WZ4C_Wz4Mesh_TransformEx || ci == WZ4C_Wz4Mesh_Invert || ci == WZ4C_Wz4Mesh_SetMaterial) {
    int took;
    const wz4_op *material = NULL;
    if (ci == WZ4C_Wz4Mesh_SetMaterial) {
      if (n_in < 2 || !in[1]) return mop__fail(c, op, MOP_ERR_FORMAT, "required input is missing");
      material = mop__material_source(in[1]);
      if (!material) return mop__fail(c, op, MOP_ERR_FORMAT, "material input is missing");
    }
    if ((r = mop__input_mesh(c, op, in[0], &src)) != MOP_OK) return r;
    /* read the parameters before the input is given up */
    g_v3 scale = g_v3_make(1, 1, 1), rot = g_v3_make(0, 0, 0), trans = g_v3_make(0, 0, 0);
    int32_t selection = 0, flags = 0, cluster = 0;
    if (ci == WZ4C_Wz4Mesh_Transform || ci == WZ4C_Wz4Mesh_TransformEx) {
      scale = mop__v3(&a, "Scale");
      rot = mop__v3(&a, "Rot");
      trans = mop__v3(&a, "Trans");
      selection = mop__i(&a, "Selection", 0);
      if (ci == WZ4C_Wz4Mesh_TransformEx) flags = mop__i(&a, "Flags", 0);
    } else if (ci == WZ4C_Wz4Mesh_Invert) {
      selection = mop__i(&a, "Selection", 0);
    } else {
      selection = mop__i(&a, "Selection", 0);
      cluster = mop__i(&a, "Cluster", 0);
    }
    if (!a.ok) return mop__fail(c, op, MOP_ERR_FORMAT, "the document has fewer parameters than the class");
    if ((r = mop__edit_mesh(c, op, src, slot, &took)) != MOP_OK) return r;
    m = slot->obj->m;
    if (ci == WZ4C_Wz4Mesh_Transform)
      r = mop__from_mesh(mesh_op_transform(m, scale, rot, trans, selection));
    else if (ci == WZ4C_Wz4Mesh_TransformEx)
      r = mop__from_mesh(mesh_op_transform_ex(m, scale, rot, trans, flags, selection));
    else if (ci == WZ4C_Wz4Mesh_Invert)
      r = mop__from_mesh(mesh_op_invert(m, selection));
    else
      r = mop__from_mesh(mesh_op_set_material(m, selection, cluster, material));
    if (r != MOP_OK) return mop__fail(c, op, r, "the operator failed");
    mop__finish(c, op, slot);
    if (!took) mop__consume(c, src);
    return MOP_OK;
  }

  if (ci == WZ4C_Wz4Mesh_Multiply) {
    if ((r = mop__input_mesh(c, op, in[0], &src)) != MOP_OK) return r;
    const g_v3 scale = mop__v3(&a, "Scale"), rot = mop__v3(&a, "Rot"), trans = mop__v3(&a, "Trans");
    const int32_t count = mop__i(&a, "Count", 0), flags = mop__i(&a, "Flags", 0);
    if (!a.ok) return mop__fail(c, op, MOP_ERR_FORMAT, "the document has fewer parameters than the class");
    if ((r = mop__new_mesh_obj(c, op, slot, &m)) != MOP_OK) return r;
    r = mop__from_mesh(mesh_op_multiply_old(m, src->obj->m, scale, rot, trans, count, flags));
    if (r != MOP_OK) return mop__fail(c, op, r, "the operator failed");
    mop__finish(c, op, slot);
    mop__consume(c, src);
    return MOP_OK;
  }

  if (ci == WZ4C_Wz4Mesh_Add) {
    if ((r = mop__new_mesh_obj(c, op, slot, &m)) != MOP_OK) return r;
    mop__slot *srcs[MOP_MAX_INPUTS];
    uint32_t n_src = 0;
    for (uint32_t k = 0; k < n_in; k++) {
      if (!in[k]) continue; /* an optional input that is not connected */
      mop__slot *s;
      if ((r = mop__input_mesh(c, op, in[k], &s)) != MOP_OK) return r;
      srcs[n_src++] = s;
    }
    for (uint32_t k = 0; k < n_src; k++)
      if ((r = mop__from_mesh(mesh_add(m, srcs[k]->obj->m))) != MOP_OK) return mop__fail(c, op, r, "the operator failed");
    mop__finish(c, op, slot);
    /* an input listed twice is consumed twice, as it was counted */
    for (uint32_t k = 0; k < n_src; k++) mop__consume(c, srcs[k]);
    return MOP_OK;
  }

  if (ci == WZ4C_Wz4BSP_FromMesh) {
    if ((r = mop__input_mesh(c, op, in[0], &src)) != MOP_OK) return r;
    const int32_t thickness = mop__i(&a, "PlaneThickness", 0);
    if (!a.ok) return mop__fail(c, op, MOP_ERR_FORMAT, "the document has fewer parameters than the class");
    bsp *b = NULL;
    bsp_error e = bsp_new(&b);
    if (e == BSP_OK) e = bsp_from_mesh(b, src->obj->m, bsp_plane_thickness(thickness));
    if (e != BSP_OK) {
      bsp_free(b);
      return mop__fail(c, op, mop__from_bsp(e), bsp_error_string(e));
    }
    slot->obj = mop__obj_new(NULL, b);
    if (!slot->obj) {
      bsp_free(b);
      return mop__fail(c, op, MOP_ERR_OUT_OF_MEMORY, "out of memory");
    }
    mop__finish(c, op, slot);
    mop__consume(c, src);
    return MOP_OK;
  }

  if (ci == WZ4C_Wz4BSP_SliceAndDice) {
    if ((r = mop__input_bsp(c, op, in[0], &src)) != MOP_OK) return r;
    const float min_size = mop__f(&a, "MinSize", 0), max_size = mop__f(&a, "MaxSize", 0), prob = mop__f(&a, "RandomPlanesAtMin", 0);
    const int32_t seed = mop__i(&a, "RandomSeed", 0), max_splits = mop__i(&a, "MaxSplits", 0);
    if (!a.ok) return mop__fail(c, op, MOP_ERR_FORMAT, "the document has fewer parameters than the class");
    bsp *b = NULL;
    bsp_error e = bsp_copy(&b, src->obj->b); /* CopyFrom */
    if (e == BSP_OK) e = bsp_make_random_splits(b, prob, min_size < max_size ? min_size : max_size, max_size, seed, max_splits);
    if (e != BSP_OK) {
      bsp_free(b);
      return mop__fail(c, op, mop__from_bsp(e), bsp_error_string(e));
    }
    slot->obj = mop__obj_new(NULL, b);
    if (!slot->obj) {
      bsp_free(b);
      return mop__fail(c, op, MOP_ERR_OUT_OF_MEMORY, "out of memory");
    }
    mop__finish(c, op, slot);
    mop__consume(c, src);
    return MOP_OK;
  }

  if (ci == WZ4C_Wz4Mesh_BSPToMesh) {
    if ((r = mop__input_bsp(c, op, in[0], &src)) != MOP_OK) return r;
    const float explode = mop__f(&a, "Explode", 0);
    if (!a.ok) return mop__fail(c, op, MOP_ERR_FORMAT, "the document has fewer parameters than the class");
    if ((r = mop__new_mesh_obj(c, op, slot, &m)) != MOP_OK) return r;
    const bsp_error e = bsp_generate_polyhedra(src->obj->b, m, explode);
    if (e != BSP_OK) return mop__fail(c, op, mop__from_bsp(e), bsp_error_string(e));
    mop__finish(c, op, slot);
    mop__consume(c, src);
    return MOP_OK;
  }

  return mop__fail(c, op, MOP_ERR_UNSUPPORTED, "operator is not a mesh or BSP operator");
}

/* the consumers among the operators that will run, and what something else needs */
static void mop__count(mop_cache *c, const uint8_t *marks)
{
  const wz4_doc *d = c->doc;
  for (uint32_t i = 0; i < c->n_slots; i++) {
    c->slots[i].pending = 0;
    c->slots[i].pinned = 0;
    c->slots[i].ran = 0;
  }
  for (uint32_t i = 0; i < d->n_ops; i++) {
    const wz4_op *op = d->ops[i];
    if (!marks[op->id] || !op->cls) continue;
    const wz4_op *in[MOP_MAX_INPUTS];
    uint32_t n = 0;
    if (!wz4_op_inputs(op, in, MOP_MAX_INPUTS, &n)) continue;
    const int ours = mop__evaluates(op);
    for (uint32_t k = 0; k < n; k++) {
      const wz4_op *p = in[k];
      if (!p || p->id >= c->n_slots || !mop__is_mesh_type(p)) continue;
      if (ours)
        c->slots[p->id].pending++;
      else
        c->slots[p->id].pinned = 1;
    }
  }
  /* a result nobody consumes is an end result: kept */
  for (uint32_t i = 0; i < d->n_ops; i++) {
    const wz4_op *op = d->ops[i];
    if (marks[op->id] && mop__evaluates(op) && c->slots[op->id].pending == 0) c->slots[op->id].pinned = 1;
  }
}

MOP_API mop_result mop_run_begin(mop_cache *c, const uint8_t *marks, mop_run *run)
{
  if (!c || !marks || !run) return MOP_ERR_ARGUMENT;
  memset(run, 0, sizeof *run);
  c->error[0] = 0;
  c->peak_bytes = c->live_bytes;
  c->n_mesh_ops = c->n_bsp_ops = 0;
  mop__count(c, marks);
  c->counted = 1;
  for (uint32_t i = 0; i < c->doc->n_ops; i++) {
    const wz4_op *op = c->doc->ops[i];
    if (marks[op->id] && mop__evaluates(op) && !c->slots[op->id].ran) run->total++;
  }
  return MOP_OK;
}

MOP_API mop_result mop_run_step(mop_cache *c, const uint8_t *marks, mop_run *run, int *finished)
{
  if (!c || !marks || !run || !finished) return MOP_ERR_ARGUMENT;
  *finished = 0;
  while (run->next < c->doc->n_ops) {
    const wz4_op *op = c->doc->ops[run->next++];
    if (!marks[op->id] || !mop__evaluates(op) || c->slots[op->id].ran) continue;
    mop__slot *s;
    const mop_result r = mop__calc(c, op, &s);
    if (r != MOP_OK) {
      run->result = r;
      return r;
    }
    /* an operator also runs what it needs that has not run yet: count what has run, not the steps taken */
    run->done = 0;
    for (uint32_t i = 0; i < c->doc->n_ops; i++) {
      const wz4_op *o = c->doc->ops[i];
      if (marks[o->id] && mop__evaluates(o) && c->slots[o->id].ran) run->done++;
    }
    return MOP_OK;
  }
  *finished = 1;
  run->done = run->total;
  return MOP_OK;
}

MOP_API mop_result mop_run_end(mop_cache *c, mop_run *run)
{
  if (!c || !run) return MOP_ERR_ARGUMENT;
  c->counted = 0;
  mop_stats st;
  memset(&st, 0, sizeof st);
  st.mesh_ops = c->n_mesh_ops;
  st.bsp_ops = c->n_bsp_ops;
  if (run->result != MOP_OK) {
    run->st = st;
    return run->result;
  }
  /* what is held now */
  c->seen_epoch++;
  for (uint32_t i = 0; i < c->n_slots; i++) {
    const mop__obj *o = c->slots[i].state == MOP_STATE_DONE ? c->slots[i].obj : NULL;
    if (!o || ((mop__obj *)o)->seen == c->seen_epoch) continue;
    ((mop__obj *)o)->seen = c->seen_epoch;
    if (o->m) {
      st.meshes++;
      st.vertices += o->m->n_vertices;
      st.faces += o->m->n_faces;
      st.bytes += o->bytes;
    } else {
      st.bsps++;
    }
  }
  st.peak_bytes = c->peak_bytes;
  run->st = st;
  return MOP_OK;
}

MOP_API mop_result mop_calc_all(mop_cache *c, const uint8_t *marks, mop_stats *stats)
{
  mop_run run;
  mop_result r = mop_run_begin(c, marks, &run);
  if (r != MOP_OK) return r;
  int finished = 0;
  while (r == MOP_OK && !finished) r = mop_run_step(c, marks, &run, &finished);
  r = mop_run_end(c, &run);
  if (r != MOP_OK) return r;
  if (stats) *stats = run.st;
  return MOP_OK;
}

MOP_API mop_result mop_calc(mop_cache *c, const wz4_op *op, const mop_obj **out)
{
  if (!c || !out) return MOP_ERR_ARGUMENT;
  *out = NULL;
  c->error[0] = 0;
  c->counted = 0;
  mop__slot *s;
  const mop_result r = mop__calc(c, op, &s);
  if (r == MOP_OK) *out = &s->view;
  return r;
}

MOP_API uint64_t mop_drop_geometry(mop_cache *c, void (*keep)(void *user, const mesh *m), void *user)
{
  if (!c) return 0;
  uint64_t freed = 0;
  c->seen_epoch++;
  for (uint32_t i = 0; i < c->n_slots; i++) {
    mop__obj *o = c->slots[i].state == MOP_STATE_DONE ? c->slots[i].obj : NULL;
    if (!o || o->seen == c->seen_epoch) continue;
    o->seen = c->seen_epoch;
    if (o->m) {
      if (keep) keep(user, o->m);
      freed += (uint64_t)o->m->cap_vertices * sizeof(mesh_vertex) + (uint64_t)o->m->cap_faces * sizeof(mesh_face);
      mesh_drop_geometry(o->m);
      c->live_bytes -= o->bytes;
      o->bytes = mop__mesh_bytes(o->m);
      c->live_bytes += o->bytes;
    }
    if (o->b) {
      bsp_free(o->b);
      o->b = NULL;
    }
  }
  return freed;
}

MOP_API const mop_obj *mop_get(mop_cache *c, const wz4_op *op)
{
  if (!c || !op || op->id >= c->n_slots || c->slots[op->id].state != MOP_STATE_DONE) return NULL;
  return &c->slots[op->id].view;
}

#endif /* MESH_OPS_IMPLEMENTATION_DONE */
#endif /* MESH_OPS_IMPLEMENTATION */
