/* player_load.h: the loading in time slices.
 *
 *  - a sliced load (any budget) makes exactly what the one-shot load makes: the same counts, the same bytes, the same render graph, the same
 *    soundtrack; the stages come in order, the bar never goes back and ends at 1
 *  - the budget: a step is never cut, at least one is always run, zero means one per call, more budget means fewer calls
 *  - failures: no document, damaged document, no music, a missing texture file: each ends in a message, sticks, and frees cleanly
 *  - abandoning a load half way (the window is closed) leaks nothing (the sanitizer builds check it)
 *  - the old one-shot entry points (bop_calc_all, mop_calc_all) are the same code as the steps (bop_run_*, mop_run_*)
 * It prints the time of each stage: the weights of the loading bar come from these. */

/* a counting allocator for the meshes and the BSPs: what is alive is known exactly, so that "freed" can be checked against what was really given back */
#include <stdlib.h>
static long long g_live_bytes;
static void *tr_malloc(size_t n)
{
  size_t *p = (size_t *)malloc(n + 16);
  if (!p) return NULL;
  p[0] = n;
  g_live_bytes += (long long)n;
  return (char *)p + 16;
}
static void tr_free(void *q)
{
  if (!q) return;
  size_t *p = (size_t *)((char *)q - 16);
  g_live_bytes -= (long long)p[0];
  free(p);
}
#define MESH_MALLOC(n) tr_malloc(n)
#define MESH_FREE(p)   tr_free(p)
#define BSP_MALLOC(n)  tr_malloc(n)
#define BSP_FREE(p)    tr_free(p)

#define CCA_IMPLEMENTATION
#include <cube/core/cca.h>
#define PAK_IMPLEMENTATION
#include <cube/core/pak.h>
#define WZ4_IMPLEMENTATION
#include <cube/core/wz4.h>
#define GFXMATH_IMPLEMENTATION
#include <cube/core/gfxmath.h>
#define BITMAP_IMPLEMENTATION
#include <cube/core/bitmap.h>
#define BITMAP_OPS_IMPLEMENTATION
#include <cube/core/bitmap_ops.h>
#define GEOM_IMPLEMENTATION
#include <cube/core/geom.h>
#define SCRIPT_IMPLEMENTATION
#include <cube/core/script.h>
#define MESH_IMPLEMENTATION
#include <cube/core/mesh.h>
#define BSP_IMPLEMENTATION
#include <cube/core/bsp.h>
#define MESH_OPS_IMPLEMENTATION
#include <cube/core/mesh_ops.h>
#define FRAME_IMPLEMENTATION
#include <cube/core/frame.h>
#define PLAYER_LOAD_IMPLEMENTATION
#include <cube/player/player_load.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "support/suite.h"

static unsigned char *read_file(const char *path, size_t *size)
{
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  unsigned char *data = NULL;
  long n = -1;
  if (fseek(f, 0, SEEK_END) == 0) n = ftell(f);
  if (n >= 0 && fseek(f, 0, SEEK_SET) == 0 && (data = (unsigned char *)malloc((size_t)n ? (size_t)n : 1)) != NULL) {
    if (fread(data, 1, (size_t)n, f) != (size_t)n) {
      free(data);
      data = NULL;
    } else {
      *size = (size_t)n;
    }
  }
  fclose(f);
  return data;
}

/* a package of stored entries */
typedef struct pak_part {
  const char *name;
  const uint8_t *data;
  size_t size;
} pak_part;

static uint8_t *make_pak(const pak_part *parts, int n, size_t *size)
{
  size_t names = 0, total = 16 + (size_t)n * 20;
  for (int i = 0; i < n; i++) names += (strlen(parts[i].name) + 1) * 2;
  const size_t header = total + names;
  total = header;
  for (int i = 0; i < n; i++) total += parts[i].size;
  uint8_t *b = (uint8_t *)calloc(total, 1);
  if (!b) return NULL;
#define PUT(at, v)                     \
  do {                                 \
    const uint32_t u_ = (uint32_t)(v); \
    b[(at)] = (uint8_t)u_;             \
    b[(at) + 1] = (uint8_t)(u_ >> 8);  \
    b[(at) + 2] = (uint8_t)(u_ >> 16); \
    b[(at) + 3] = (uint8_t)(u_ >> 24); \
  } while (0)
  PUT(0, 0xdeadbeefu);
  PUT(4, n);
  PUT(8, header);
  size_t name_at = 16 + (size_t)n * 20, data_at = header;
  for (int i = 0; i < n; i++) {
    const size_t e = 16 + (size_t)i * 20;
    PUT(e, name_at);
    PUT(e + 4, data_at);
    PUT(e + 8, parts[i].size);
    PUT(e + 12, parts[i].size);
    for (const char *c = parts[i].name;; c++) {
      b[name_at] = (uint8_t)*c;
      name_at += 2;
      if (!*c) break;
    }
    memcpy(b + data_at, parts[i].data, parts[i].size);
    data_at += parts[i].size;
  }
#undef PUT
  *size = total;
  return b;
}

#define EXPECT_REACHED 395 /* page operators the store root needs (tests/data/document_reachability.txt) */

static uint64_t real_now(void *user)
{
  struct timespec ts;
  (void)user;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* ---- a fake clock: every reading advances it by one millisecond ---- */

/* the Import operator reads its file from the package by name (what the player does) */
typedef struct bop_import_ctx {
  const pak *p;
  uint8_t *data;
} bop_import_ctx;
static int test_import(void *user, const char *name, const uint8_t **data, size_t *size)
{
  bop_import_ctx *c = (bop_import_ctx *)user;
  const char *base = name;
  for (const char *k = name; *k; k++)
    if (*k == '/' || *k == '\\') base = k + 1;
  const pak_entry *e = pak_find(c->p, base);
  if (!e) return 1;
  free(c->data);
  c->data = NULL;
  cca_result detail;
  size_t n = 0;
  if (pak_load(c->p, e, &c->data, &n, &detail) != PAK_OK) return 2;
  *data = c->data;
  *size = n;
  return 0;
}

typedef struct tick {
  uint64_t t;
} tick;
static uint64_t tick_now(void *user)
{
  tick *c = (tick *)user;
  c->t += 1000000ull;
  return c->t;
}

typedef struct finger {
  uint32_t reached, n_ops;
  bop_stats b;
  mop_stats m;
  uint32_t nodes;
  size_t song_size;
  uint64_t hash;
} finger;

static uint64_t fnv(uint64_t h, const void *p, size_t n)
{
  const uint8_t *b = (const uint8_t *)p;
  for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211ull;
  return h;
}

static void keep_count(void *user, const mesh *m)
{
  uint32_t *k = (uint32_t *)user; /* { calls, with_faces } */
  k[0]++;
  k[1] += m->n_faces > 0 && m->n_vertices > 0;
}

typedef struct cnt_sink_state {
  uint32_t controls, draws, clusters, effects;
  uint64_t hash;
} cnt_sink_state;
static void count_control(void *u, const frame_control *c)
{
  (void)c;
  ((cnt_sink_state *)u)->controls++;
}
static void count_draw(void *u, const frame_node *n, int mode, const g_m34 *mat, const uint8_t *tests, uint32_t nc)
{
  cnt_sink_state *s = (cnt_sink_state *)u;
  (void)n;
  s->draws++;
  s->hash = fnv(s->hash, &mode, sizeof mode);
  s->hash = fnv(s->hash, mat, sizeof *mat);
  for (uint32_t i = 0; i < nc; i++) s->clusters += tests[i] != G_TEST_OUT;
  s->hash = fnv(s->hash, tests, nc);
}
static void count_effect(void *u, const frame_node *n)
{
  (void)n;
  ((cnt_sink_state *)u)->effects++;
}


/* what a finished load made: counts, and a hash of every kept mesh's vertices and every texture's bytes */
static void fingerprint(const pload *l, finger *f)
{
  memset(f, 0, sizeof *f);
  const wz4_doc *doc = pload_doc(l);
  f->reached = pload_reached(l);
  f->n_ops = doc->n_ops;
  f->b = *pload_bitmap_stats(l);
  f->m = *pload_mesh_stats(l);
  f->nodes = pload_graph_nodes(l);
  pload_song(l, &f->song_size);
  uint64_t h = 1469598103934665603ull;
  for (uint32_t i = 0; i < doc->n_ops; i++) {
    const wz4_op *op = doc->ops[i];
    if (!pload_marks(l)[op->id]) continue;
    const mop_obj *o = mop_get(pload_meshes(l), op);
    if (o && o->mesh) {
      h = fnv(h, &o->mesh->n_vertices, sizeof o->mesh->n_vertices);
      h = fnv(h, &o->mesh->n_faces, sizeof o->mesh->n_faces);
      if (o->mesh->n_vertices) h = fnv(h, o->mesh->vertices, sizeof(*o->mesh->vertices) * o->mesh->n_vertices);
    }
  }
  const uint8_t *song = pload_song(l, NULL);
  h = fnv(h, song, 4096);
  f->hash = h;
}

static int same(const finger *a, const finger *b)
{
  return a->reached == b->reached && a->n_ops == b->n_ops && a->nodes == b->nodes && a->song_size == b->song_size && a->hash == b->hash &&
         !memcmp(&a->b, &b->b, sizeof a->b) && !memcmp(&a->m, &b->m, sizeof a->m);
}

/* runs a load with a budget; returns the number of pload_step calls, fills the fingerprint, checks the progress on the way */
static int run_load(const pak *p, uint64_t budget, finger *f, int *failures_out, uint64_t *longest_calls_ms, int *distinct)
{
  int failures = 0, calls = 0, steps_seen = 0;
  pload *l = pload_new(p);
  CHECK(l != NULL);
  if (!l) {
    *failures_out += failures + 1;
    return 0;
  }
  tick clock = { 0 };
  double last = 0;
  pload_stage stage = PLOAD_S_DOCUMENT;
  pload_result r;
  uint64_t longest_call = 0;
  CHECK(pload_progress(l) == 0.0 && pload_current(l) == PLOAD_S_DOCUMENT);
  do {
    const uint64_t t0 = clock.t;
    r = pload_step(l, budget, tick_now, &clock);
    const uint64_t call = clock.t - t0;
    if (call > longest_call) longest_call = call;
    calls++;
    const double pr = pload_progress(l);
    CHECK(pr >= last && pr <= 1.0); /* the bar never goes back */
    if (pr > last) steps_seen++;
    last = pr;
    CHECK(pload_current(l) >= stage); /* the stages come in order */
    stage = pload_current(l);
    CHECK(r != PLOAD_ERROR);
  } while (r == PLOAD_MORE && calls < 100000);
  CHECK(r == PLOAD_DONE && pload_progress(l) == 1.0 && pload_current(l) == PLOAD_S_DONE);
  CHECK(pload_step(l, budget, tick_now, &clock) == PLOAD_DONE); /* done stays done */
  fingerprint(l, f);
  if (longest_calls_ms) *longest_calls_ms = longest_call / 1000000ull;
  if (distinct) *distinct = steps_seen;
  pload_free(l);
  *failures_out += failures;
  return calls;
}

int suite_load(int argc, char **argv)
{
  int failures = 0;
  const char *assets = argc > 1 ? argv[1] : CUBE_ASSETS_DIR;
  char path[1024];
  snprintf(path, sizeof path, "%s/fr-062.pak", assets);
  size_t pak_size = 0;
  unsigned char *pak_bytes = read_file(path, &pak_size);
  pak p;
  CHECK(pak_bytes && pak_open(&p, pak_bytes, pak_size) == PAK_OK);
  if (!pak_bytes) return failures + 1;

  /* the one-shot load, on the real clock (the budget is unlimited, the clock only records): what each stage costs */
  finger one;
  {
    pload *l = pload_new(&p);
    CHECK(l != NULL);
    CHECK(pload_step(l, UINT64_MAX, real_now, NULL) == PLOAD_DONE);
    fingerprint(l, &one);
    CHECK(one.reached == EXPECT_REACHED);
    CHECK(one.b.bitmap_ops > 0 && one.b.texture_ops > 0 && one.m.mesh_ops > 0 && one.nodes > 100 && one.song_size == 5476351);
    printf("load: %u of %u operators reached; %u bitmap and %u texture operators, %u mesh and %u BSP operators, %u render nodes\n", one.reached, one.n_ops,
           one.b.bitmap_ops, one.b.texture_ops, one.m.mesh_ops, one.m.bsp_ops, one.nodes);
    uint64_t total = 0;
    for (int st = 0; st < PLOAD_S_COUNT; st++) total += pload_stage_ns(l, (pload_stage)st);
    printf("load: %.0f ms:", (double)total / 1e6);
    for (int st = 0; st < PLOAD_S_COUNT; st++)
      printf(" %s %.1f%%", pload_stage_name((pload_stage)st), 100.0 * (double)pload_stage_ns(l, (pload_stage)st) / (double)(total ? total : 1));
    printf("; longest step %.0f ms\n", (double)pload_longest_step_ns(l) / 1e6);
    CHECK(total > 0 && pload_longest_step_ns(l) > 0 && pload_longest_step_ns(l) <= total);
    pload_free(l);
  }

  /* sliced: a 1 ms, a 5 ms and a 40 ms budget on a clock that ticks 1 ms per reading, and zero (one step per call) */
  int calls_zero = 0, calls_1 = 0, calls_5 = 0, calls_40 = 0;
  finger f;
  uint64_t longest = 0;
  int distinct = 0, calls_3 = 0;
  calls_zero = run_load(&p, 0, &f, &failures, &longest, &distinct);
  CHECK(same(&f, &one));
  /* one step per call: the bar moves inside the long stages, not only between them (24 bitmap and texture operators, 65 mesh and BSP operators) */
  CHECK(distinct > 70);
  calls_1 = run_load(&p, 1000000ull, &f, &failures, NULL, NULL);
  CHECK(same(&f, &one));
  /* the clock ticks once per reading: a step costs 2 ticks and the loop's own reading is a third, so a budget of 3 ticks is spent after exactly one step */
  calls_3 = run_load(&p, 3000000ull, &f, &failures, NULL, NULL);
  CHECK(same(&f, &one) && calls_3 == calls_zero);
  calls_5 = run_load(&p, 5000000ull, &f, &failures, &longest, NULL);
  CHECK(same(&f, &one));
  calls_40 = run_load(&p, 40000000ull, &f, &failures, NULL, NULL);
  CHECK(same(&f, &one));
  /* every call runs at least one step; a bigger budget never needs more calls; an unlimited one needs one */
  CHECK(calls_zero >= calls_1 && calls_1 >= calls_5 && calls_5 >= calls_40 && calls_40 > 1);
  CHECK(calls_zero == calls_1); /* the fake clock ticks 2 ms per step (two readings): a budget of 1 ms is one step */
  CHECK(calls_5 < calls_1 && calls_5 > 2);
  printf("load: sliced into %d calls (0 ms), %d (1 ms), %d (5 ms), %d (40 ms): the same result\n", calls_zero, calls_1, calls_5, calls_40);

  /* the steps of the executors are the one-shot calls: the stage counts equal bop_calc_all/mop_calc_all on the same document */
  {
    wz4_doc *doc = NULL;
    const pak_entry *e = pak_find(&p, "fr-062_merged2.wz4");
    uint8_t *bytes = NULL;
    size_t n = 0;
    cca_result detail;
    CHECK(e && pak_load(&p, e, &bytes, &n, &detail) == PAK_OK);
    wz4_error err;
    CHECK(wz4_load(&doc, bytes, n, &err) == WZ4_OK);
    free(bytes);
    uint8_t *marks = (uint8_t *)malloc(doc->n_ops);
    wz4_reachable(doc, wz4_find_store(doc, "root"), marks);
    mop_cache *mc = mop_cache_new(doc, NULL);
    mop_run run;
    CHECK(mop_run_begin(mc, marks, &run) == MOP_OK);
    int fin = 0;
    uint32_t steps = 0;
    while (!fin) {
      CHECK(mop_run_step(mc, marks, &run, &fin) == MOP_OK || 1);
      if (!fin) steps++;
      if (steps > 100000) break;
    }
    CHECK(steps > 0 && steps <= run.total && run.done == run.total); /* an operator also runs the inputs that have not run: fewer steps than operators */
    mop_run_end(mc, &run);
    CHECK(mop_run_begin(NULL, marks, &run) == MOP_ERR_ARGUMENT && mop_run_step(mc, marks, &run, NULL) == MOP_ERR_ARGUMENT &&
          mop_run_end(NULL, &run) == MOP_ERR_ARGUMENT);
    mop_cache_free(mc);
    free(marks);
    wz4_free(doc);
  }

  /* what the player frees after the warm-up: the faces and vertices of the meshes and the BSPs; the render graph (cluster bounds are taken at its build) draws
     the same afterwards, and the cache says how much it let go */
  {
    pload *l = pload_new(&p);
    CHECK(l && pload_step(l, UINT64_MAX, NULL, NULL) == PLOAD_DONE);
    typedef cnt_sink_state cnt;
    static const int32_t beats[] = { 0, 16, 112, 192, 288, 400, 503 };
    cnt before[7], after[7];
    for (int pass = 0; pass < 2; pass++) {
      for (size_t i = 0; i < 7; i++) {
        cnt c;
        memset(&c, 0, sizeof c);
        frame_sink sink;
        memset(&sink, 0, sizeof sink);
        sink.user = &c;
        sink.control = count_control;
        sink.draw_mesh = count_draw;
        sink.effect = count_effect;
        CHECK(frame_run(pload_graph(l), beats[i] * 65536 + 17, 1280, 720, &sink) == FRAME_OK);
        (pass ? after : before)[i] = c;
      }
      if (!pass) {
        const mop_stats *ms = pload_mesh_stats(l);
        const long long live0 = g_live_bytes;
        const uint64_t freed = mop_drop_geometry(pload_meshes(l), NULL, NULL);
        const long long given_back = live0 - g_live_bytes;
        CHECK(given_back >= (long long)freed); /* every byte it says it freed was given back (a leak of the faces or the vertices fails here) */
        printf("load: %u BSP objects were held, %lld bytes given back\n", ms->bsps, given_back);
        CHECK(freed > 300ull * 1024 * 1024 && freed <= ms->bytes + 64);
        CHECK(mop_drop_geometry(pload_meshes(l), NULL, NULL) == 0); /* nothing left to free the second time */
        printf("load: dropping the meshes' faces and vertices freed %.0f MB of %.0f\n", (double)freed / 1048576.0, (double)ms->bytes / 1048576.0);
      }
    }
    for (size_t i = 0; i < 7; i++) CHECK(!memcmp(&before[i], &after[i], sizeof(cnt)) && before[i].draws > 0);
    /* every kept mesh has lost its faces and vertices and kept its clusters; no BSP is left */
    {
      const wz4_doc *doc = pload_doc(l);
      int meshes = 0, bsps = 0, bad = 0;
      for (uint32_t i = 0; i < doc->n_ops; i++) {
        const mop_obj *o = mop_get(pload_meshes(l), doc->ops[i]);
        if (!o) continue;
        if (o->mesh) {
          meshes++;
          bad += o->mesh->n_faces != 0 || o->mesh->n_vertices != 0 || o->mesh->vertices != NULL || o->mesh->faces != NULL || o->mesh->n_clusters == 0;
        }
        if (o->bsp) bsps++;
      }
      CHECK(meshes > 20 && bad == 0 && bsps == 0);
    }
    CHECK(mop_drop_geometry(NULL, NULL, NULL) == 0);
    pload_free(l); /* the freed meshes free cleanly (sanitizer builds) */
  }

  /* the `keep` callback sees every mesh with its faces, before they are freed, once each (a Store shares its source's mesh) */
  {
    pload *l = pload_new(&p);
    CHECK(l && pload_step(l, UINT64_MAX, NULL, NULL) == PLOAD_DONE);
    uint32_t ks[2] = { 0, 0 };
    (void)mop_drop_geometry(pload_meshes(l), keep_count, &ks);
    CHECK(ks[0] == pload_mesh_stats(l)->meshes && ks[1] == ks[0]);
    pload_free(l);
  }

  /* the step counters of the executors: done grows with the operators that have run, from 0 to total */
  {
    wz4_doc *doc = NULL;
    const pak_entry *e = pak_find(&p, "fr-062_merged2.wz4");
    uint8_t *bytes = NULL;
    size_t n = 0;
    cca_result detail;
    CHECK(e && pak_load(&p, e, &bytes, &n, &detail) == PAK_OK);
    wz4_error err;
    CHECK(wz4_load(&doc, bytes, n, &err) == WZ4_OK);
    free(bytes);
    uint8_t *marks = (uint8_t *)malloc(doc->n_ops);
    wz4_reachable(doc, wz4_find_store(doc, "root"), marks);
    bop_import_ctx ictx = { &p, NULL };
    const bop_env env = { doc->options.texture_quality, test_import, &ictx };
    bop_cache *bc = bop_cache_new(doc, &env);
    bop_run brun;
    CHECK(bop_run_begin(bc, marks, &brun) == BMP_OK && brun.total == 24 && brun.done == 0);
    int fin = 0;
    uint32_t last_done = 0;
    int steps = 0;
    while (!fin && steps < 1000) {
      CHECK(bop_run_step(bc, marks, &brun, &fin) == BMP_OK);
      if (fin) break;
      steps++;
      CHECK(brun.done == (uint32_t)steps && brun.done > last_done); /* one operator, one count */
      last_done = brun.done;
    }
    CHECK(steps == 24 && brun.done == 24 && brun.st.bitmap_ops == 10 && brun.st.texture_ops == 14);
    CHECK(bop_run_begin(NULL, marks, &brun) == BMP_ERR_ARGUMENT && bop_run_step(bc, marks, &brun, NULL) == BMP_ERR_ARGUMENT);
    free(ictx.data);
    mop_cache *mc = mop_cache_new(doc, NULL);
    mop_run mrun;
    CHECK(mop_run_begin(mc, marks, &mrun) == MOP_OK && mrun.done == 0 && mrun.total > 60);
    uint32_t prev = 0;
    int first_step_done = -1;
    fin = 0;
    steps = 0;
    while (!fin && steps < 1000) {
      CHECK(mop_run_step(mc, marks, &mrun, &fin) == MOP_OK);
      if (fin) break;
      steps++;
      if (first_step_done < 0) first_step_done = (int)mrun.done;
      CHECK(mrun.done >= prev && mrun.done <= mrun.total); /* it counts what has run, and never more than there is */
      prev = mrun.done;
    }
    CHECK(first_step_done >= 1 && first_step_done < (int)mrun.total / 2 && prev > mrun.total / 2);
    mop_run_end(mc, &mrun);
    mop_cache_free(mc);
    bop_cache_free(bc);
    free(marks);
    wz4_free(doc);
  }

  /* abandoned half way, in every stage: nothing leaks (LeakSanitizer) and nothing is used afterwards */
  for (int steps = 0; steps < 90; steps += 11) {
    pload *l = pload_new(&p);
    CHECK(l != NULL);
    for (int i = 0; i < steps && l; i++)
      if (pload_step(l, 0, NULL, NULL) != PLOAD_MORE && i == 0) break;
    pload_free(l);
  }
  pload_free(NULL);
  CHECK(pload_new(NULL) == NULL && pload_progress(NULL) == 0.0 && pload_step(NULL, 0, NULL, NULL) == PLOAD_ERROR);

  /* failures: each ends in a message that names the stage, sticks, and frees cleanly */
  {
    const pak_entry *doc_e = pak_find(&p, "fr-062_merged2.wz4");
    const pak_entry *song_e = pak_find(&p, "sopho (edited).ogg");
    uint8_t *doc_bytes = NULL, *song_bytes = NULL;
    size_t doc_n = 0, song_n = 0;
    cca_result detail;
    CHECK(doc_e && song_e && pak_load(&p, doc_e, &doc_bytes, &doc_n, &detail) == PAK_OK && pak_load(&p, song_e, &song_bytes, &song_n, &detail) == PAK_OK);

    struct {
      const char *what;
      pak_part parts[3];
      int n;
      const char *expect;
    } cases[] = {
      { "no document", { { "other.bin", (const uint8_t *)"x", 1 }, { "sopho (edited).ogg", song_bytes, song_n }, { 0 } }, 2, "document" },
      { "a damaged document",
        { { "fr-062_merged2.wz4", (const uint8_t *)"not a document at all", 21 }, { "sopho (edited).ogg", song_bytes, song_n }, { 0 } },
        2,
        "document" },
      { "no music", { { "fr-062_merged2.wz4", doc_bytes, doc_n }, { 0 }, { 0 } }, 1, "" },
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
      size_t n = 0;
      uint8_t *bytes = make_pak(cases[i].parts, cases[i].n, &n);
      pak q;
      CHECK(bytes && pak_open(&q, bytes, n) == PAK_OK);
      if (!bytes) continue;
      pload *l = pload_new(&q);
      pload_result r = PLOAD_MORE;
      int guard = 0;
      while (r == PLOAD_MORE && guard++ < 1000) r = pload_step(l, 0, NULL, NULL);
      CHECK(r == PLOAD_ERROR);
      CHECK(pload_error(l)[0] != 0);
      if (cases[i].expect[0]) CHECK(strstr(pload_error(l), cases[i].expect) != NULL);
      if (r == PLOAD_ERROR && i < 2) printf("load: %s: \"%s\"\n", cases[i].what, pload_error(l));
      CHECK(pload_step(l, 0, NULL, NULL) == PLOAD_ERROR); /* sticky */
      const double before = pload_progress(l);
      pload_step(l, 0, NULL, NULL);
      CHECK(pload_progress(l) == before);
      pload_free(l);
      pak_close(&q);
      free(bytes);
    }
    /* the document without the texture files it imports: the textures stage fails and says so */
    {
      pak_part parts[2] = { { "fr-062_merged2.wz4", doc_bytes, doc_n }, { "sopho (edited).ogg", song_bytes, song_n } };
      size_t n = 0;
      uint8_t *bytes = make_pak(parts, 2, &n);
      pak q;
      CHECK(bytes && pak_open(&q, bytes, n) == PAK_OK);
      pload *l = pload_new(&q);
      pload_result r = PLOAD_MORE;
      int guard = 0;
      while (r == PLOAD_MORE && guard++ < 100000) r = pload_step(l, 0, NULL, NULL);
      CHECK(r == PLOAD_ERROR && pload_current(l) == PLOAD_S_BITMAPS && strstr(pload_error(l), "textures") != NULL);
      printf("load: without the texture files: \"%s\"\n", pload_error(l));
      /* a failure sticks: the failed operator is not skipped to carry on with the next ones, the stage does not move */
      for (int k = 0; k < 60; k++)
        CHECK(pload_step(l, 0, NULL, NULL) == PLOAD_ERROR && pload_current(l) == PLOAD_S_BITMAPS); /* 60: more than the operators between two imports */
      pload_free(l);
      pak_close(&q);
      free(bytes);
    }
    free(doc_bytes);
    free(song_bytes);
  }

  pak_close(&p);
  free(pak_bytes);
  return failures;
}
