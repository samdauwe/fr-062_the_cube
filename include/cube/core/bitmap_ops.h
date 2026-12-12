/* bitmap_ops.h - the bitmap and texture operators of the document - single-header C99 library (stb style)

   Evaluates what wz3_bitmap_ops.ops and basic_ops.ops define for the production: the generators Flat, Perlin, Cell, the sampler Rotate,
   the conversions MakeTexture (I8, ...) and MakeTexture2 (R32F, ...) and Import of a .wz4tex, over a loaded document (wz4.h), with the
   algorithms of bitmap.h. The operators of the other types (meshes, render nodes, ...) are not evaluated here: asking for one is an error.

   HOW AN OPERATOR FINDS ITS INPUTS is wBuilder::ParseR (wz4lib/build.cpp): for each input of the class, in order, a link's `select` says
   whether it takes the next stack input (0), the store the link names (1), nothing (2) or a specific stack input (3..); a default op fills an
   input that stays empty. Store and Load are plain pass-throughs. When the type that comes out is not the type the class asks for, the
   builder inserts the document's conversion (wOp::MakeConversionTo): here a GenBitmap that goes where a Texture2D is wanted becomes the
   result of MakeTexture2 with its default parameters (format "default": ARGB8888 with a full mip chain at texture quality 0), which is what
   the 4 reachable conversions of the production do (tests/data/oracle_bitmaps.txt, lines `conversion`).

   Results are memoised per operator and owned by the cache; bop_release() lets a caller free a big intermediate bitmap early.

   USAGE
     In exactly one translation unit:   #define BITMAP_OPS_IMPLEMENTATION  (plus BITMAP_IMPLEMENTATION, WZ4_IMPLEMENTATION, GFXMATH_IMPLEMENTATION)
                                        #include <cube/core/bitmap_ops.h>

     bop_env env = { 0, my_loader, my_user };            // texture quality 0, how to read a file by name
     bop_cache *c = bop_cache_new(doc, &env);
     const bop_obj *o;  bop_calc(c, wz4_find_store(doc, "cell1"), &o);   // o->type == BOP_TEXTURE, o->tex
     bop_cache_free(c);

   CONFIGURATION: BITMAP_OPS_STATIC, BOP_MALLOC/BOP_FREE.

   LICENSE: BSD (the original code).
*/
#ifndef BITMAP_OPS_H_INCLUDED
#define BITMAP_OPS_H_INCLUDED

#include <cube/core/bitmap.h>
#include <cube/core/wz4.h>
#include <cube/core/wz4_inputs.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef BOP_API
#ifdef BITMAP_OPS_STATIC
#define BOP_API static
#else
#define BOP_API extern
#endif
#endif

typedef enum bop_type { BOP_NONE = 0, BOP_GEN, BOP_TEXTURE } bop_type;

typedef struct bop_obj {
  bop_type type;
  bmp_gen *gen;
  bmp_texture *tex;
} bop_obj;

/* Reads the file the Import operator names (the name as stored, a Windows path: the loader decides how to find it, the original's
   packfile matches the file name). Returns 0 and sets *data and *size, which stay valid until the next call; anything else is "not found". */
typedef int (*bop_load_fn)(void *user, const char *name, const uint8_t **data, size_t *size);

typedef struct bop_env {
  int32_t texture_quality; /* wDocOptions::TextureQuality: 0 full (the player), 1 DXT, 2 low */
  bop_load_fn load;
  void *user;
} bop_env;

typedef struct bop_cache bop_cache;

BOP_API bop_cache *bop_cache_new(const wz4_doc *doc, const bop_env *env);
BOP_API void bop_cache_free(bop_cache *c);
/* Evaluates `op` (a page op or a default op). *out is owned by the cache. */
BOP_API bmp_result bop_calc(bop_cache *c, const wz4_op *op, const bop_obj **out);
/* Like bop_calc, but wants a Texture2D: a bitmap is converted with the default MakeTexture2 (and the result memoised). */
BOP_API bmp_result bop_calc_texture(bop_cache *c, const wz4_op *op, const bmp_texture **out);
/* Frees the result of one op, or of the op a Store/Load passes on (computed again if asked for). */
BOP_API void bop_release(bop_cache *c, const wz4_op *op);
/* The message of the last failure: which op and why. */
BOP_API const char *bop_error(const bop_cache *c);
/* How many operators have been run (not counting memoised answers), for the tests. */
BOP_API uint32_t bop_runs(const bop_cache *c);

typedef struct bop_stats {
  uint32_t bitmap_ops, texture_ops; /* operators run: generators and samplers; MakeTexture, MakeTexture2, Import */
  uint32_t bitmaps, textures;       /* objects held, a Store or a Load shares its source's */
  uint32_t imports;                 /* the textures read from a file */
  uint64_t bytes;                   /* what they occupy */
} bop_stats;
/* Runs every bitmap and texture operator among the page ops marked in marks[] (doc->n_ops entries, as wz4_reachable fills them), in file
   order, and counts what they made. Stops at the first operator that fails (bop_error says which). */
BOP_API bmp_result bop_calc_all(bop_cache *c, const uint8_t *marks, bop_stats *stats);

/* The same in steps, so that a player can draw a loading bar between them: bop_calc_all is bop_run_begin and bop_run_step to the end, so the
   two cannot differ. One step runs the next marked operator (a generator takes up to a few hundred milliseconds at the largest). */
typedef struct bop_run {
  uint32_t next;  /* index of the next operator to look at */
  uint32_t total; /* operators the run will run (marked generators and samplers) */
  uint32_t done;
  bop_stats st;
} bop_run;
BOP_API bmp_result bop_run_begin(bop_cache *c, const uint8_t *marks, bop_run *run);
/* Runs one operator. *finished is set when none is left (then the stats are complete); returns the operator's failure. */
BOP_API bmp_result bop_run_step(bop_cache *c, const uint8_t *marks, bop_run *run, int *finished);

#ifdef __cplusplus
}
#endif
#endif /* BITMAP_OPS_H_INCLUDED */

#ifdef BITMAP_OPS_IMPLEMENTATION
#ifndef BITMAP_OPS_IMPLEMENTATION_DONE
#define BITMAP_OPS_IMPLEMENTATION_DONE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef BOP_MALLOC
#define BOP_MALLOC(n) malloc(n)
#define BOP_FREE(p)   free(p)
#endif

enum { BOP_STATE_NEW = 0, BOP_STATE_RUNNING, BOP_STATE_DONE };

typedef struct bop__slot {
  uint8_t state;
  struct bop__slot *alias; /* a Store/Load/pass-through: the slot that owns the data (never itself an alias) */
  bop_obj obj;
  bmp_texture *converted;  /* the default MakeTexture2 of a bitmap result, made on demand */
} bop__slot;

struct bop_cache {
  const wz4_doc *doc;
  bop_env env;
  uint32_t n_slots;
  bop__slot *slots;
  uint32_t runs;
  int depth;
  char error[256];
};

#define BOP_MAX_DEPTH 256

BOP_API bop_cache *bop_cache_new(const wz4_doc *doc, const bop_env *env)
{
  if (!doc) return NULL;
  bop_cache *c = (bop_cache *)BOP_MALLOC(sizeof *c);
  if (!c) return NULL;
  memset(c, 0, sizeof *c);
  c->doc = doc;
  if (env) c->env = *env;
  c->n_slots = doc->n_ops + doc->n_defaults;
  c->slots = (bop__slot *)BOP_MALLOC(sizeof(bop__slot) * (c->n_slots ? c->n_slots : 1));
  if (!c->slots) {
    BOP_FREE(c);
    return NULL;
  }
  memset(c->slots, 0, sizeof(bop__slot) * (c->n_slots ? c->n_slots : 1));
  return c;
}

static void bop__free_slot(bop__slot *s)
{
  bmp_gen_free(s->obj.gen);
  bmp_texture_free(s->obj.tex);
  bmp_texture_free(s->converted);
  memset(s, 0, sizeof *s);
}

BOP_API void bop_cache_free(bop_cache *c)
{
  if (!c) return;
  for (uint32_t i = 0; i < c->n_slots; i++) bop__free_slot(&c->slots[i]);
  BOP_FREE(c->slots);
  BOP_FREE(c);
}

BOP_API const char *bop_error(const bop_cache *c) { return c ? c->error : ""; }
BOP_API uint32_t bop_runs(const bop_cache *c) { return c ? c->runs : 0; }

BOP_API void bop_release(bop_cache *c, const wz4_op *op)
{
  if (!c || !op || op->id >= c->n_slots || c->slots[op->id].state != BOP_STATE_DONE) return;
  bop__slot *s = &c->slots[op->id];
  bop__free_slot(s->alias ? s->alias : s); /* a pass-through op releases what it passes on; the others that share it compute again */
}

static bmp_result bop__fail(bop_cache *c, const wz4_op *op, bmp_result r, const char *what)
{
  if (!c->error[0]) {
    if (op)
      snprintf(c->error, sizeof c->error, "%s %s (op %d.%d): %s", op->class_name, op->type_name, (int)op->page, (int)op->index, what);
    else
      snprintf(c->error, sizeof c->error, "%s", what);
  }
  return r;
}

static int bop__word(const wz4_class_info *cls, const char *field) { return wz4_field_word(cls, field); }

typedef struct bop__args {
  const wz4_op *op;
  int ok;
} bop__args;

static uint32_t bop__w(bop__args *a, const char *field, int sub)
{
  const int w = bop__word(a->op->cls, field);
  if (w < 0 || (uint32_t)(w + sub) >= a->op->n_words) {
    a->ok = 0;
    return 0;
  }
  return a->op->words[w + sub];
}
static int32_t bop__i(bop__args *a, const char *field) { return (int32_t)bop__w(a, field, 0); }
static float bop__f(bop__args *a, const char *field, int sub) { return wz4_word_float(bop__w(a, field, sub)); }

/* the input of the class, in the order ParseR maps them (wz4_inputs.h). in[k] is NULL for an input that is not connected */
static int bop__inputs(const wz4_op *op, const wz4_op **in, uint32_t max)
{
  uint32_t n;
  return wz4_op_inputs(op, in, max, &n);
}

static bmp_result bop__size(bop_cache *c, const wz4_op *op, int32_t word, int32_t *x, int32_t *y)
{
  const int32_t ex = word & 0xff, ey = (word >> 8) & 0xff;
  if (ex > 12 || ey > 12) return bop__fail(c, op, BMP_ERR_LIMIT, "size exponent over 12");
  *x = 1 << ex;
  *y = 1 << ey;
  return BMP_OK;
}

static bmp_result bop__run(bop_cache *c, const wz4_op *op, bop__slot *slot);

static bmp_result bop__calc(bop_cache *c, const wz4_op *op, bop__slot **out)
{
  if (!op || op->id >= c->n_slots) return bop__fail(c, NULL, BMP_ERR_ARGUMENT, "no such operator");
  bop__slot *s = &c->slots[op->id];
  if (s->state == BOP_STATE_DONE) {
    if (!s->alias) {
      *out = s;
      return BMP_OK;
    }
    if (s->alias->state == BOP_STATE_DONE) { /* the owner may have been released: then this op is computed again */
      *out = s->alias;
      return BMP_OK;
    }
    s->state = BOP_STATE_NEW;
    s->alias = NULL;
  }
  if (s->state == BOP_STATE_RUNNING) return bop__fail(c, op, BMP_ERR_FORMAT, "cyclic connection");
  if (c->depth >= BOP_MAX_DEPTH) return bop__fail(c, op, BMP_ERR_LIMIT, "operators nested too deep");
  s->state = BOP_STATE_RUNNING;
  c->depth++;
  const bmp_result r = bop__run(c, op, s);
  c->depth--;
  if (r != BMP_OK) {
    bop__free_slot(s);
    return r;
  }
  s->state = BOP_STATE_DONE;
  *out = s->alias ? s->alias : s;
  return BMP_OK;
}

/* the object an input delivers, converted if the class asks for another type */
static bmp_result bop__input(bop_cache *c, const wz4_op *op, const wz4_op *in, int want_type, bop__slot **out)
{
  if (!in) return bop__fail(c, op, BMP_ERR_ARGUMENT, "required input is missing");
  bop__slot *s;
  bmp_result r = bop__calc(c, in, &s);
  if (r != BMP_OK) return r;
  if (want_type == WZ4T_Texture2D && s->obj.type == BOP_GEN) { /* the conversion of the document: MakeTexture2 with its defaults */
    if (!s->converted) {
      r = bmp_make_texture2(s->obj.gen, 0, c->env.texture_quality, &s->converted);
      if (r != BMP_OK) return bop__fail(c, in, r, bmp_result_string(r));
      c->runs++;
    }
  }
  *out = s;
  return BMP_OK;
}

static bmp_result bop__run(bop_cache *c, const wz4_op *op, bop__slot *slot)
{
  const wz4_class_info *cls = op->cls;
  if (!cls) return bop__fail(c, op, BMP_ERR_UNSUPPORTED, "class is not in the table");
  const wz4_op *in[8];
  if (!bop__inputs(op, in, 8)) return bop__fail(c, op, BMP_ERR_UNSUPPORTED, "too many inputs");
  bop__args a = { op, 1 };
  bmp_result r;
  const int ci = op->class_index;

  if (cls->flags & (WZ4_CF_STORE | WZ4_CF_LOAD)) { /* a pass-through: this op is its input */
    bop__slot *src;
    r = bop__input(c, op, in[0], cls->type, &src);
    if (r != BMP_OK) return r;
    slot->alias = src;
    c->runs++;
    return BMP_OK;
  }

  if (ci == WZ4C_GenBitmap_Flat || ci == WZ4C_GenBitmap_Perlin || ci == WZ4C_GenBitmap_Cell) {
    int32_t xs = 0, ys = 0;
    r = bop__size(c, op, bop__i(&a, "Size"), &xs, &ys);
    if (r != BMP_OK) return r;
    r = bmp_gen_new(&slot->obj.gen, xs, ys);
    if (r != BMP_OK) return bop__fail(c, op, r, bmp_result_string(r));
    slot->obj.type = BOP_GEN;
    if (ci == WZ4C_GenBitmap_Flat) {
      bmp_gen_flat(slot->obj.gen, (uint32_t)bop__i(&a, "Color"));
    } else if (ci == WZ4C_GenBitmap_Perlin) {
      r = bmp_gen_perlin(slot->obj.gen, bop__i(&a, "Frequency"), bop__i(&a, "Octaves"), bop__f(&a, "FadeOff", 0), bop__i(&a, "Seed"), bop__i(&a, "Mode"),
                         bop__f(&a, "Amplify", 0), bop__f(&a, "Gamma", 0), (uint32_t)bop__i(&a, "Color0"), (uint32_t)bop__i(&a, "Color1"));
    } else {
      r = bmp_gen_cell(slot->obj.gen, (uint32_t)bop__i(&a, "Color0"), (uint32_t)bop__i(&a, "Color1"), (uint32_t)bop__i(&a, "Color2"), bop__i(&a, "Max"),
                       bop__i(&a, "Seed"), bop__f(&a, "Amplify", 0), bop__f(&a, "Gamma", 0), bop__i(&a, "Mode"), bop__f(&a, "MinDistance", 0),
                       bop__i(&a, "Percentage"), bop__f(&a, "Aspect", 0));
    }
    if (!a.ok) return bop__fail(c, op, BMP_ERR_FORMAT, "the document has fewer parameters than the class");
    if (r != BMP_OK) return bop__fail(c, op, r, bmp_result_string(r));
    c->runs++;
    return BMP_OK;
  }

  if (ci == WZ4C_GenBitmap_Rotate) {
    bop__slot *src;
    r = bop__input(c, op, in[0], WZ4T_GenBitmap, &src);
    if (r != BMP_OK) return r;
    if (src->obj.type != BOP_GEN) return bop__fail(c, op, BMP_ERR_ARGUMENT, "input is not a bitmap");
    const int32_t size = bop__i(&a, "Size");
    int32_t sx = size & 0xff, sy = (size >> 8) & 0xff;
    if (sx > 13 || sy > 13) return bop__fail(c, op, BMP_ERR_LIMIT, "size exponent over 12");
    sx = sx ? 1 << (sx - 1) : src->obj.gen->xsize;
    sy = sy ? 1 << (sy - 1) : src->obj.gen->ysize;
    r = bmp_gen_new(&slot->obj.gen, sx, sy);
    if (r != BMP_OK) return bop__fail(c, op, r, bmp_result_string(r));
    slot->obj.type = BOP_GEN;
    r = bmp_gen_rotate(slot->obj.gen, src->obj.gen, bop__f(&a, "Center", 0), bop__f(&a, "Center", 1), bop__f(&a, "Angle", 0), bop__f(&a, "Scale", 0),
                       bop__f(&a, "Scale", 1), bop__f(&a, "Offset", 0), bop__f(&a, "Offset", 1), bop__i(&a, "Flags"));
    if (!a.ok) return bop__fail(c, op, BMP_ERR_FORMAT, "the document has fewer parameters than the class");
    if (r != BMP_OK) return bop__fail(c, op, r, bmp_result_string(r));
    c->runs++;
    return BMP_OK;
  }

  if (ci == WZ4C_Texture2D_MakeTexture || ci == WZ4C_Texture2D_MakeTexture2) {
    bop__slot *src;
    r = bop__input(c, op, in[0], WZ4T_GenBitmap, &src);
    if (r != BMP_OK) return r;
    if (src->obj.type != BOP_GEN) return bop__fail(c, op, BMP_ERR_ARGUMENT, "input is not a bitmap");
    if (ci == WZ4C_Texture2D_MakeTexture)
      r = bmp_make_texture(src->obj.gen, bop__i(&a, "Format"), bop__i(&a, "Flags"), &slot->obj.tex);
    else
      r = bmp_make_texture2(src->obj.gen, bop__i(&a, "Format"), c->env.texture_quality, &slot->obj.tex);
    if (!a.ok) return bop__fail(c, op, BMP_ERR_FORMAT, "the document has fewer parameters than the class");
    if (r != BMP_OK) return bop__fail(c, op, r, bmp_result_string(r));
    slot->obj.type = BOP_TEXTURE;
    c->runs++;
    return BMP_OK;
  }

  if (ci == WZ4C_Texture2D_Import) {
    if (op->n_strings < 1 || !op->strings[0]) return bop__fail(c, op, BMP_ERR_FORMAT, "no file name");
    if (!c->env.load) return bop__fail(c, op, BMP_ERR_UNSUPPORTED, "no file loader");
    const uint8_t *data;
    size_t size;
    if (c->env.load(c->env.user, op->strings[0], &data, &size) != 0) {
      char what[200];
      snprintf(what, sizeof what, "cannot load %.150s", op->strings[0]);
      return bop__fail(c, op, BMP_ERR_ARGUMENT, what);
    }
    size_t where = 0;
    r = bmp_texture_read(data, size, &slot->obj.tex, &where);
    if (r != BMP_OK) {
      char what[200];
      snprintf(what, sizeof what, "%s: %s at byte %zu", op->strings[0], bmp_result_string(r), where);
      return bop__fail(c, op, r, what);
    }
    slot->obj.type = BOP_TEXTURE;
    c->runs++;
    return BMP_OK;
  }

  return bop__fail(c, op, BMP_ERR_UNSUPPORTED, "operator is not a bitmap or texture operator");
}

static int bop__is_gen(int ci) { return ci == WZ4C_GenBitmap_Flat || ci == WZ4C_GenBitmap_Perlin || ci == WZ4C_GenBitmap_Cell || ci == WZ4C_GenBitmap_Rotate; }
static int bop__is_tex(int ci) { return ci == WZ4C_Texture2D_MakeTexture || ci == WZ4C_Texture2D_MakeTexture2 || ci == WZ4C_Texture2D_Import; }

BOP_API bmp_result bop_run_begin(bop_cache *c, const uint8_t *marks, bop_run *run)
{
  if (!c || !marks || !run) return BMP_ERR_ARGUMENT;
  memset(run, 0, sizeof *run);
  for (uint32_t i = 0; i < c->doc->n_ops; i++) {
    const wz4_op *op = c->doc->ops[i];
    if (marks[op->id] && (bop__is_gen(op->class_index) || bop__is_tex(op->class_index))) run->total++;
  }
  return BMP_OK;
}

BOP_API bmp_result bop_run_step(bop_cache *c, const uint8_t *marks, bop_run *run, int *finished)
{
  if (!c || !marks || !run || !finished) return BMP_ERR_ARGUMENT;
  *finished = 0;
  while (run->next < c->doc->n_ops) {
    const wz4_op *op = c->doc->ops[run->next++];
    const int ci = op->class_index;
    const int gen = bop__is_gen(ci);
    if (!marks[op->id] || (!gen && !bop__is_tex(ci))) continue;
    const bop_obj *o;
    const bmp_result r = bop_calc(c, op, &o);
    if (r != BMP_OK) return r;
    run->done++;
    if (gen) {
      run->st.bitmap_ops++;
      run->st.bitmaps++;
      run->st.bytes += (uint64_t)o->gen->xsize * (uint64_t)o->gen->ysize * 8u;
    } else {
      run->st.texture_ops++;
      run->st.textures++;
      run->st.bytes += o->tex->data_size;
      if (ci == WZ4C_Texture2D_Import) run->st.imports++;
    }
    return BMP_OK;
  }
  *finished = 1;
  return BMP_OK;
}

BOP_API bmp_result bop_calc_all(bop_cache *c, const uint8_t *marks, bop_stats *stats)
{
  bop_run run;
  bmp_result r = bop_run_begin(c, marks, &run);
  int finished = 0;
  while (r == BMP_OK && !finished) r = bop_run_step(c, marks, &run, &finished);
  if (r != BMP_OK) return r;
  if (stats) *stats = run.st;
  return BMP_OK;
}

BOP_API bmp_result bop_calc(bop_cache *c, const wz4_op *op, const bop_obj **out)
{
  if (!c || !out) return BMP_ERR_ARGUMENT;
  *out = NULL;
  c->error[0] = 0;
  bop__slot *s;
  const bmp_result r = bop__calc(c, op, &s);
  if (r == BMP_OK) *out = &s->obj;
  return r;
}

BOP_API bmp_result bop_calc_texture(bop_cache *c, const wz4_op *op, const bmp_texture **out)
{
  if (!c || !out) return BMP_ERR_ARGUMENT;
  *out = NULL;
  c->error[0] = 0;
  bop__slot *s;
  bmp_result r = bop__input(c, op, op, WZ4T_Texture2D, &s);
  if (r != BMP_OK) return r;
  if (s->obj.type == BOP_TEXTURE)
    *out = s->obj.tex;
  else if (s->obj.type == BOP_GEN && s->converted)
    *out = s->converted;
  else
    return bop__fail(c, op, BMP_ERR_ARGUMENT, "not a texture");
  return BMP_OK;
}

#endif /* BITMAP_OPS_IMPLEMENTATION_DONE */
#endif /* BITMAP_OPS_IMPLEMENTATION */
