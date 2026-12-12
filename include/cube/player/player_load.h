/* player_load.h - the loading of the production in time slices, SDL-free (stb-style single header)
 *
 *   #define PLAYER_LOAD_IMPLEMENTATION in exactly one source file.
 *
 * What the original's player does in `Load()` and `Doc->Load()` (document, then the operators the store "root" needs, with a progress bar)
 * the port does here as a state machine, so that a page can paint a loading bar between the steps: the browser has no threads to spare
 * (no COOP/COEP on static hosting) and a frozen tab for a second or more looks like a crash.
 *
 *   stage 1  the document: the entry of the package is unpacked (the original's CCA) and parsed
 *   stage 2  what "root" needs: the reachable operators, the caches
 *   stage 3  the bitmap and texture operators, one per step (bop_run_*)
 *   stage 4  the mesh and BSP operators, one per step (mop_run_*)
 *   stage 5  the render graph
 *   stage 6  the soundtrack's bytes (decoding is streamed while it plays; ogg.h)
 *
 * pload_step() runs steps until the budget is spent. A step is never cut: the longest single operator (the splittercube's BSP) is the
 * granularity, so a slice lasts the budget plus at most one operator. One-shot loading (the tests, --smoke) is the same state machine with
 * an unlimited budget: there is only one code path, and the tests compare a sliced load with a one-shot one.
 *
 * The GL side of the loading (the drawer, the programs, the warm-up render) needs a context and lives in main.c.
 */
#ifndef PLAYER_LOAD_H_INCLUDED
#define PLAYER_LOAD_H_INCLUDED

#include <stddef.h>
#include <stdint.h>

#include <cube/core/bitmap_ops.h>
#include <cube/core/frame.h>
#include <cube/core/mesh_ops.h>
#include <cube/core/pak.h>
#include <cube/core/wz4.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef PLOAD_API
#ifdef PLAYER_LOAD_STATIC
#define PLOAD_API static
#else
#define PLOAD_API extern
#endif
#endif

#define PLOAD_DOCUMENT_NAME "fr-062_merged2.wz4"
#define PLOAD_SONG_NAME     "sopho (edited).ogg"
#define PLOAD_STORE         "root"

typedef enum pload_stage {
  PLOAD_S_DOCUMENT = 0,
  PLOAD_S_ANALYSE,
  PLOAD_S_BITMAPS,
  PLOAD_S_MESHES,
  PLOAD_S_GRAPH,
  PLOAD_S_SONG,
  PLOAD_S_DONE,
  PLOAD_S_COUNT = PLOAD_S_DONE
} pload_stage;

typedef enum pload_result {
  PLOAD_MORE = 1,  /* the budget is spent, call again */
  PLOAD_DONE = 0,
  PLOAD_ERROR = -1 /* pload_error() says why; the loader does nothing more */
} pload_result;

/* the time: nanoseconds from any steady clock (SDL_GetTicksNS on the player) */
typedef uint64_t (*pload_clock_fn)(void *user);

typedef struct pload pload;

/* The package must stay open and unchanged until pload_free. NULL when out of memory. */
PLOAD_API pload *pload_new(const pak *package);
PLOAD_API void pload_free(pload *l);
/* Runs steps until `budget_ns` have passed on `now` (at least one step is always run). now == NULL or budget_ns == UINT64_MAX: to the end. */
PLOAD_API pload_result pload_step(pload *l, uint64_t budget_ns, pload_clock_fn now, void *user);
/* 0..1: how far the loading is, by the share of each stage in the time the whole takes. Never decreases, 1 when done. */
PLOAD_API double pload_progress(const pload *l);
PLOAD_API pload_stage pload_current(const pload *l);
PLOAD_API const char *pload_stage_name(pload_stage s);
PLOAD_API const char *pload_error(const pload *l);
/* the time each stage took so far, in nanoseconds (the clock of pload_step; zero without one) */
PLOAD_API uint64_t pload_stage_ns(const pload *l, pload_stage s);
/* the longest single step so far (the granularity of the slices) */
PLOAD_API uint64_t pload_longest_step_ns(const pload *l);

/* what has been made; valid from the stage that makes it, until pload_free */
PLOAD_API const wz4_doc *pload_doc(const pload *l);
PLOAD_API const uint8_t *pload_marks(const pload *l); /* the operators "root" needs, doc->n_ops entries */
PLOAD_API uint32_t pload_reached(const pload *l);
PLOAD_API bop_cache *pload_bitmaps(const pload *l);
PLOAD_API const bop_stats *pload_bitmap_stats(const pload *l);
PLOAD_API mop_cache *pload_meshes(const pload *l);
PLOAD_API const mop_stats *pload_mesh_stats(const pload *l);
PLOAD_API frame_graph *pload_graph(const pload *l);
PLOAD_API uint32_t pload_graph_nodes(const pload *l);
PLOAD_API const uint8_t *pload_song(const pload *l, size_t *size);

#ifdef __cplusplus
}
#endif

#endif /* PLAYER_LOAD_H_INCLUDED */

#ifdef PLAYER_LOAD_IMPLEMENTATION
#ifndef PLAYER_LOAD_IMPLEMENTATION_DONE
#define PLAYER_LOAD_IMPLEMENTATION_DONE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef PLOAD_MALLOC
#define PLOAD_MALLOC(n) malloc(n)
#define PLOAD_FREE(p)   free(p)
#endif

struct pload {
  const pak *package;
  pload_stage stage;
  int failed;
  char error[320];
  wz4_doc *doc;
  uint8_t *marks;
  uint32_t reached;
  bop_cache *bitmaps;
  bop_run brun;
  int brun_open;
  bop_stats bstats;
  mop_cache *meshes;
  mop_run mrun;
  int mrun_open;
  mop_stats mstats;
  frame_graph *graph;
  uint8_t *import_data; /* the unpacked .wz4tex the last Import read (see pload__import) */
  uint8_t *song;
  size_t song_size;
  uint64_t stage_ns[PLOAD_S_COUNT];
  uint64_t longest_ns;
  double progress;
};

/* what each stage costs of the whole, from measurements (native and headless Chrome agree to a few percent): see tests/suites/load.c, which
   prints them. Only the proportions matter for the bar. */
static const double pload__weight[PLOAD_S_COUNT] = { 0.002, 0.001, 0.073, 0.875, 0.049, 0.001 }; /* native, release: 646 ms */

PLOAD_API pload *pload_new(const pak *package)
{
  if (!package) return NULL;
  pload *l = (pload *)PLOAD_MALLOC(sizeof *l);
  if (!l) return NULL;
  memset(l, 0, sizeof *l);
  l->package = package;
  return l;
}

PLOAD_API void pload_free(pload *l)
{
  if (!l) return;
  if (l->mrun_open && l->meshes) mop_run_end(l->meshes, &l->mrun);
  frame_graph_free(l->graph);
  mop_cache_free(l->meshes);
  bop_cache_free(l->bitmaps);
  PLOAD_FREE(l->import_data);
  wz4_free(l->doc);
  PLOAD_FREE(l->marks);
  PLOAD_FREE(l->song);
  PLOAD_FREE(l);
}

static pload_result pload__fail(pload *l, const char *what, const char *detail)
{
  snprintf(l->error, sizeof l->error, "%s%s%s", what, detail && detail[0] ? ": " : "", detail ? detail : "");
  l->failed = 1;
  return PLOAD_ERROR;
}

/* The Import operator names a file by the path of the machine it was made on; the original's packfile finds it by the file name. */
static int pload__import(void *user, const char *name, const uint8_t **data, size_t *size)
{
  pload *l = (pload *)user;
  const char *base = name;
  for (const char *c = name; *c; c++)
    if (*c == '/' || *c == '\\') base = c + 1;
  const pak_entry *e = pak_find(l->package, base);
  if (!e) return 1;
  PLOAD_FREE(l->import_data);
  l->import_data = NULL;
  cca_result detail;
  size_t n = 0;
  if (pak_load(l->package, e, &l->import_data, &n, &detail) != PAK_OK) return 2;
  *data = l->import_data;
  *size = n;
  return 0;
}

static const mesh *pload__graph_mesh(void *user, const wz4_op *op)
{
  const mop_obj *o = mop_get(((pload *)user)->meshes, op);
  return o ? o->mesh : NULL;
}

static int pload__graph_texture_size(void *user, const wz4_op *op, int32_t *w, int32_t *h)
{
  const bmp_texture *t = NULL;
  if (bop_calc_texture(((pload *)user)->bitmaps, op, &t) != BMP_OK || !t) return 1;
  *w = t->xsize;
  *h = t->ysize;
  return 0;
}

/* one unit of work of the current stage; returns 1 when the stage is over */
static pload_result pload__unit(pload *l, int *stage_over)
{
  char what[300];
  *stage_over = 0;
  switch (l->stage) {
  case PLOAD_S_DOCUMENT: {
    const pak_entry *e = pak_find(l->package, PLOAD_DOCUMENT_NAME);
    uint8_t *bytes = NULL;
    size_t size = 0;
    cca_result detail = CCA_OK;
    if (!e) return pload__fail(l, "document", "the package has no " PLOAD_DOCUMENT_NAME);
    const pak_result pr = pak_load(l->package, e, &bytes, &size, &detail);
    if (pr != PAK_OK) return pload__fail(l, "document", pr == PAK_ERR_UNPACK ? cca_result_string(detail) : pak_result_string(pr));
    wz4_error err;
    const wz4_result wr = wz4_load(&l->doc, bytes, size, &err);
    PLOAD_FREE(bytes);
    if (wr != WZ4_OK) {
      snprintf(what, sizeof what, "%s (at byte %zu)", err.what, err.offset);
      return pload__fail(l, "document", what);
    }
    *stage_over = 1;
    return PLOAD_MORE;
  }
  case PLOAD_S_ANALYSE: {
    const wz4_op *root = wz4_find_store(l->doc, PLOAD_STORE);
    l->marks = (uint8_t *)PLOAD_MALLOC(l->doc->n_ops ? l->doc->n_ops : 1);
    if (!root || !l->marks) return pload__fail(l, "document", root ? "out of memory" : "it has no store called " PLOAD_STORE);
    l->reached = wz4_reachable(l->doc, root, l->marks);
    const bop_env env = { l->doc->options.texture_quality, pload__import, l };
    l->bitmaps = bop_cache_new(l->doc, &env);
    l->meshes = mop_cache_new(l->doc, NULL);
    if (!l->bitmaps || !l->meshes) return pload__fail(l, "caches", "out of memory");
    if (bop_run_begin(l->bitmaps, l->marks, &l->brun) != BMP_OK) return pload__fail(l, "textures", "cannot start");
    l->brun_open = 1;
    *stage_over = 1;
    return PLOAD_MORE;
  }
  case PLOAD_S_BITMAPS: {
    int finished = 0;
    const bmp_result r = bop_run_step(l->bitmaps, l->marks, &l->brun, &finished);
    if (r != BMP_OK) return pload__fail(l, "textures", bop_error(l->bitmaps)[0] ? bop_error(l->bitmaps) : bmp_result_string(r));
    if (finished) {
      l->bstats = l->brun.st;
      PLOAD_FREE(l->import_data); /* the last import's file */
      l->import_data = NULL;
      if (mop_run_begin(l->meshes, l->marks, &l->mrun) != MOP_OK) return pload__fail(l, "meshes", "cannot start");
      l->mrun_open = 1;
      *stage_over = 1;
    }
    return PLOAD_MORE;
  }
  case PLOAD_S_MESHES: {
    int finished = 0;
    const mop_result r = mop_run_step(l->meshes, l->marks, &l->mrun, &finished);
    if (r != MOP_OK) {
      mop_run_end(l->meshes, &l->mrun);
      l->mrun_open = 0;
      return pload__fail(l, "meshes", mop_error(l->meshes)[0] ? mop_error(l->meshes) : mop_result_string(r));
    }
    if (finished) {
      const mop_result e = mop_run_end(l->meshes, &l->mrun);
      l->mrun_open = 0;
      if (e != MOP_OK) return pload__fail(l, "meshes", mop_result_string(e));
      l->mstats = l->mrun.st;
      *stage_over = 1;
    }
    return PLOAD_MORE;
  }
  case PLOAD_S_GRAPH: {
    const frame_source src = { pload__graph_mesh, pload__graph_texture_size, l };
    what[0] = 0;
    const frame_result gr = frame_graph_new(&l->graph, l->doc, wz4_find_store(l->doc, PLOAD_STORE), &src, what, sizeof what);
    if (gr != FRAME_OK) return pload__fail(l, "render graph", what[0] ? what : frame_result_string(gr));
    *stage_over = 1;
    return PLOAD_MORE;
  }
  case PLOAD_S_SONG: {
    const pak_entry *e = pak_find(l->package, PLOAD_SONG_NAME);
    cca_result detail = CCA_OK;
    if (!e) return pload__fail(l, "music", "the package has no " PLOAD_SONG_NAME);
    const pak_result pr = pak_load(l->package, e, &l->song, &l->song_size, &detail);
    if (pr != PAK_OK) return pload__fail(l, "music", pak_result_string(pr));
    *stage_over = 1;
    return PLOAD_MORE;
  }
  case PLOAD_S_DONE: break;
  }
  return PLOAD_DONE;
}

static double pload__stage_fraction(const pload *l, pload_stage s)
{
  if (s < l->stage) return 1.0;
  if (s > l->stage) return 0.0;
  if (s == PLOAD_S_BITMAPS && l->brun_open && l->brun.total) return (double)l->brun.done / (double)l->brun.total;
  if (s == PLOAD_S_MESHES && l->mrun_open && l->mrun.total) return (double)l->mrun.done / (double)l->mrun.total;
  return 0.0;
}

PLOAD_API pload_result pload_step(pload *l, uint64_t budget_ns, pload_clock_fn now, void *user)
{
  if (!l || l->failed) return PLOAD_ERROR;
  const int timed = now != NULL;
  const int unlimited = !timed || budget_ns == UINT64_MAX;
  const uint64_t begin = timed ? now(user) : 0;
  do {
    if (l->stage == PLOAD_S_DONE) return PLOAD_DONE;
    const uint64_t t0 = timed ? now(user) : 0;
    int over = 0;
    const pload_stage stage = l->stage;
    const pload_result r = pload__unit(l, &over);
    if (timed) {
      const uint64_t dt = now(user) - t0;
      l->stage_ns[stage] += dt;
      if (dt > l->longest_ns) l->longest_ns = dt;
    }
    if (r == PLOAD_ERROR) return PLOAD_ERROR;
    if (over) l->stage = (pload_stage)(l->stage + 1);
    /* the bar never goes back */
    double p = 0;
    for (int s = 0; s < PLOAD_S_COUNT; s++) p += pload__weight[s] * pload__stage_fraction(l, (pload_stage)s);
    if (p > l->progress) l->progress = p;
  } while (l->stage != PLOAD_S_DONE && (unlimited || now(user) - begin < budget_ns));
  if (l->stage == PLOAD_S_DONE) {
    l->progress = 1.0;
    return PLOAD_DONE;
  }
  return PLOAD_MORE;
}

PLOAD_API double pload_progress(const pload *l) { return l ? l->progress : 0.0; }
PLOAD_API pload_stage pload_current(const pload *l) { return l ? l->stage : PLOAD_S_DONE; }
PLOAD_API const char *pload_error(const pload *l) { return l ? l->error : ""; }
PLOAD_API uint64_t pload_stage_ns(const pload *l, pload_stage s) { return l && s < PLOAD_S_COUNT ? l->stage_ns[s] : 0; }
PLOAD_API uint64_t pload_longest_step_ns(const pload *l) { return l ? l->longest_ns : 0; }

PLOAD_API const char *pload_stage_name(pload_stage s)
{
  static const char *const names[] = { "document", "analysis", "bitmaps and textures", "meshes", "render graph", "music", "done" };
  return s <= PLOAD_S_DONE ? names[s] : "?";
}

PLOAD_API const wz4_doc *pload_doc(const pload *l) { return l ? l->doc : NULL; }
PLOAD_API const uint8_t *pload_marks(const pload *l) { return l ? l->marks : NULL; }
PLOAD_API uint32_t pload_reached(const pload *l) { return l ? l->reached : 0; }
PLOAD_API bop_cache *pload_bitmaps(const pload *l) { return l ? l->bitmaps : NULL; }
PLOAD_API const bop_stats *pload_bitmap_stats(const pload *l) { return &l->bstats; }
PLOAD_API mop_cache *pload_meshes(const pload *l) { return l ? l->meshes : NULL; }
PLOAD_API const mop_stats *pload_mesh_stats(const pload *l) { return &l->mstats; }
PLOAD_API frame_graph *pload_graph(const pload *l) { return l ? l->graph : NULL; }
PLOAD_API uint32_t pload_graph_nodes(const pload *l) { return l && l->graph ? frame_graph_node_count(l->graph) : 0; }
PLOAD_API const uint8_t *pload_song(const pload *l, size_t *size)
{
  if (size) *size = l ? l->song_size : 0;
  return l ? l->song : NULL;
}

#endif /* PLAYER_LOAD_IMPLEMENTATION_DONE */
#endif /* PLAYER_LOAD_IMPLEMENTATION */
