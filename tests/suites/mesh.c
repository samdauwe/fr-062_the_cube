/* geom.h, mesh.h and bsp.h (argv[1] = assets/, argv[2] = tests/data/).
 *
 * What is the truth and where it comes from:
 *  - tests/data/oracle_meshes.txt: the ORIGINAL code (tools/oracle -meshes) ran every mesh and BSP operator that is reachable from the root of
 *    the production; the suite runs the same operators, from the pak, through the operator layer and compares the vertices, the faces and the clusters;
 *  - tests/data/mesh_cases.txt / oracle_meshcases.txt: ~1,750 steps with synthetic parameters (all selections, mirrors, tessellations, Add of several
 *    meshes, BSP slicing with many thicknesses and seeds), run by the original's own generated operator code and by mesh.h and bsp.h;
 *  - properties that need no oracle: matrix algebra, the closure of the meshes, hostile parameters, an allocation that fails at every point.
 * Run under ASan/UBSan. */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* an allocator that can be told to fail: every allocation is counted, the k-th one returns NULL */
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
#define MESH_MALLOC(n) t_malloc(n)
#define MESH_FREE(p)   t_free(p)
#define BSP_MALLOC(n)  t_malloc(n)
#define BSP_FREE(p)    t_free(p)
#define MOP_MALLOC(n)  t_malloc(n)
#define MOP_FREE(p)    t_free(p)
#define WZ4_MALLOC(n)  t_malloc(n)
#define WZ4_FREE(p)    t_free(p)

#define CCA_IMPLEMENTATION
#include <cube/core/cca.h>
#define PAK_IMPLEMENTATION
#include <cube/core/pak.h>
#define GFXMATH_IMPLEMENTATION
#include <cube/core/gfxmath.h>
#define GEOM_IMPLEMENTATION
#include <cube/core/geom.h>
#define MESH_IMPLEMENTATION
#include <cube/core/mesh.h>
#define BSP_IMPLEMENTATION
#include <cube/core/bsp.h>
#define WZ4_IMPLEMENTATION
#include <cube/core/wz4.h>
#define MESH_OPS_IMPLEMENTATION
#include <cube/core/mesh_ops.h>

#include "support/suite.h"
#include "support/wz4_writer.h"

/* ---- helpers ---- */

static uint32_t fnv_bytes(uint32_t h, const void *p, size_t n)
{
  const unsigned char *c = (const unsigned char *)p;
  for (size_t i = 0; i < n; i++) {
    h ^= c[i];
    h *= 16777619u;
  }
  return h;
}

static float bitsf(uint32_t u)
{
  float f;
  memcpy(&f, &u, 4);
  return f;
}

static unsigned char *read_file(const char *path, size_t *size)
{
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  const long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  unsigned char *p = (unsigned char *)malloc((size_t)n + 1);
  if (!p || fread(p, 1, (size_t)n, f) != (size_t)n) {
    free(p);
    fclose(f);
    return NULL;
  }
  p[n] = 0;
  fclose(f);
  if (size) *size = (size_t)n;
  return p;
}

static char *read_data_file(const char *dir, const char *name)
{
  char path[1024];
  snprintf(path, sizeof path, "%s/%s", dir, name);
  return (char *)read_file(path, NULL);
}

/* the mesh as the oracle describes it: counts, the hash of the vertices and of the faces, the faces per cluster and, for the steps, the materials */
static uint32_t hash_vertices(const mesh *m)
{
  uint32_t h = 2166136261u;
  for (uint32_t i = 0; i < m->n_vertices; i++) {
    const mesh_vertex *v = &m->vertices[i];
    const float f[15] = { v->pos.x,     v->pos.y,  v->pos.z, v->normal.x, v->normal.y, v->normal.z, v->tangent.x, v->tangent.y,
                          v->tangent.z, v->bisign, v->u0,    v->v0,       v->u1,       v->v1,       v->select };
    h = fnv_bytes(h, f, sizeof f);
  }
  return h;
}

static uint32_t hash_faces(const mesh *m)
{
  uint32_t h = 2166136261u;
  for (uint32_t i = 0; i < m->n_faces; i++) {
    const mesh_face *f = &m->faces[i];
    uint32_t w[8] = { (uint32_t)f->cluster, f->count, f->select, f->selected, 0, 0, 0, 0 };
    for (int k = 0; k < f->count; k++) w[4 + k] = (uint32_t)f->vertex[k];
    h = fnv_bytes(h, w, sizeof w);
  }
  return h;
}

static int fake_mtrl[3];

static void describe_mesh(char *out, size_t cap, const mesh *m, int with_mtrl)
{
  size_t n = (size_t)snprintf(out, cap, "result=mesh faces=%u verts=%u clusters=%u vfnv=%08x ffnv=%08x cl=", m->n_faces, m->n_vertices, m->n_clusters,
                              hash_vertices(m), hash_faces(m));
  for (uint32_t c = 0; c < m->n_clusters && n < cap; c++) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < m->n_faces; i++) count += (uint32_t)m->faces[i].cluster == c;
    n += (size_t)snprintf(out + n, cap - n, "%s%u", c ? "," : "", count);
  }
  if (with_mtrl) {
    n += (size_t)snprintf(out + n, cap - n, " mt=");
    for (uint32_t c = 0; c < m->n_clusters && n < cap; c++) {
      int id = 0;
      for (int k = 0; k < 3; k++)
        if (m->clusters[c].mtrl == &fake_mtrl[k]) id = k + 1;
      n += (size_t)snprintf(out + n, cap - n, "%s%d", c ? "," : "", id);
    }
  }
}

/* the text after " result=" up to the end of the line, without a trailing newline */
static void result_of(const char *line, char *out, size_t cap)
{
  const char *p = strstr(line, "result=");
  if (!p) p = "";
  size_t n = 0;
  while (p[n] && p[n] != '\n' && p[n] != '\r' && n + 1 < cap) {
    out[n] = p[n];
    n++;
  }
  out[n] = 0;
}

/* ================================================================================================================================
   1. synthetic steps against the original
   ================================================================================================================================ */

typedef struct stepper {
  mesh *cur;
  mesh *slot[8];
  bsp *bsp;
  int64_t identical, steps, mismatch;
} stepper;

static void stepper_free(stepper *s)
{
  mesh_free(s->cur);
  for (int i = 0; i < 8; i++) mesh_free(s->slot[i]);
  bsp_free(s->bsp);
  memset(s, 0, sizeof *s);
}

static g_v3 v3(uint32_t a, uint32_t b, uint32_t c) { return g_v3_make(bitsf(a), bitsf(b), bitsf(c)); }

/* the generator of the selections of "selrand", the same as the oracle's */
static void selrand(mesh *m, uint32_t x)
{
  static const float vs[5] = { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f };
  static const uint8_t fs[4] = { 0, 1, 128, 255 };
  for (uint32_t i = 0; i < m->n_vertices; i++) {
    x = x * 1664525u + 1013904223u;
    m->vertices[i].select = vs[(x >> 16) % 5];
  }
  for (uint32_t i = 0; i < m->n_faces; i++) {
    x = x * 1664525u + 1013904223u;
    m->faces[i].select = fs[(x >> 16) % 4];
  }
}

/* returns 1 and fills got when the step ran, 0 for "parse error" / "unknown" (the oracle's words are put into got) */
static int run_case_line(stepper *s, const char *kind, const char *a, char *got, size_t cap)
{
  uint32_t u[9];
  int i[4];
  got[0] = 0;
#define PARSE_ERROR()                  \
  do {                                 \
    snprintf(got, cap, "parse error"); \
    return 2;                          \
  } while (0)
#define REPORT_MESH(r)                    \
  do {                                    \
    if ((r) == MESH_OK)                   \
      describe_mesh(got, cap, s->cur, 1); \
    else                                  \
      snprintf(got, cap, "result=error"); \
    return 1;                             \
  } while (0)
  if (!strcmp(kind, "grid")) {
    unsigned sz;
    if (sscanf(a, "%d %d %d %x", &i[0], &i[1], &i[2], &sz) != 4) PARSE_ERROR();
    mesh_free(s->cur);
    s->cur = NULL;
    mesh_result r = mesh_new(&s->cur);
    if (r == MESH_OK) r = mesh_op_grid(s->cur, i[0], i[1], i[2], bitsf(sz));
    REPORT_MESH(r);
  }
  if (!strcmp(kind, "cube")) {
    if (sscanf(a, "%d %d %d %x %x %x", &i[0], &i[1], &i[2], &u[0], &u[1], &u[2]) != 6) PARSE_ERROR();
    mesh_free(s->cur);
    s->cur = NULL;
    mesh_result r = mesh_new(&s->cur);
    if (r == MESH_OK) r = mesh_op_cube(s->cur, i[0], i[1], i[2], v3(u[0], u[1], u[2]));
    REPORT_MESH(r);
  }
  if (!s->cur && strcmp(kind, "load") && strcmp(kind, "add") && strcmp(kind, "bslice") && strcmp(kind, "bsp2mesh")) {
    snprintf(got, cap, "unknown");
    return 2;
  }
  if (!strcmp(kind, "selrand")) {
    if (sscanf(a, "%d", &i[0]) != 1) PARSE_ERROR();
    selrand(s->cur, (uint32_t)i[0]);
    describe_mesh(got, cap, s->cur, 1);
    return 1;
  }
  if (!strcmp(kind, "transform")) {
    if (sscanf(a, "%x %x %x %x %x %x %x %x %x %d", &u[0], &u[1], &u[2], &u[3], &u[4], &u[5], &u[6], &u[7], &u[8], &i[0]) != 10) PARSE_ERROR();
    REPORT_MESH(mesh_op_transform(s->cur, v3(u[0], u[1], u[2]), v3(u[3], u[4], u[5]), v3(u[6], u[7], u[8]), i[0]));
  }
  if (!strcmp(kind, "transformex")) {
    if (sscanf(a, "%x %x %x %x %x %x %x %x %x %d %d", &u[0], &u[1], &u[2], &u[3], &u[4], &u[5], &u[6], &u[7], &u[8], &i[0], &i[1]) != 11) PARSE_ERROR();
    REPORT_MESH(mesh_op_transform_ex(s->cur, v3(u[0], u[1], u[2]), v3(u[3], u[4], u[5]), v3(u[6], u[7], u[8]), i[0], i[1]));
  }
  if (!strcmp(kind, "invert")) {
    if (sscanf(a, "%d", &i[0]) != 1) PARSE_ERROR();
    REPORT_MESH(mesh_op_invert(s->cur, i[0]));
  }
  if (!strcmp(kind, "multiply")) {
    int count, flags;
    if (sscanf(a, "%x %x %x %x %x %x %x %x %x %d %d", &u[0], &u[1], &u[2], &u[3], &u[4], &u[5], &u[6], &u[7], &u[8], &count, &flags) != 11) PARSE_ERROR();
    mesh *out = NULL;
    mesh_result r = mesh_new(&out);
    if (r == MESH_OK) r = mesh_op_multiply_old(out, s->cur, v3(u[0], u[1], u[2]), v3(u[3], u[4], u[5]), v3(u[6], u[7], u[8]), count, flags);
    mesh_free(s->cur);
    s->cur = out;
    REPORT_MESH(r);
  }
  if (!strcmp(kind, "setmat")) {
    int mt;
    if (sscanf(a, "%d %d %d", &i[0], &i[1], &mt) != 3 || mt < 1 || mt > 3) PARSE_ERROR();
    REPORT_MESH(mesh_op_set_material(s->cur, i[0], i[1], &fake_mtrl[mt - 1]));
  }
  if (!strcmp(kind, "save")) {
    if (sscanf(a, "%d", &i[0]) != 1 || i[0] < 0 || i[0] > 7) PARSE_ERROR();
    mesh_free(s->slot[i[0]]);
    s->slot[i[0]] = NULL;
    const mesh_result r = mesh_clone(&s->slot[i[0]], s->cur);
    if (r != MESH_OK) return 0;
    describe_mesh(got, cap, s->slot[i[0]], 1);
    return 1;
  }
  if (!strcmp(kind, "load")) {
    if (sscanf(a, "%d", &i[0]) != 1 || i[0] < 0 || i[0] > 7 || !s->slot[i[0]]) PARSE_ERROR();
    mesh_free(s->cur);
    s->cur = NULL;
    if (mesh_clone(&s->cur, s->slot[i[0]]) != MESH_OK) return 0;
    describe_mesh(got, cap, s->cur, 1);
    return 1;
  }
  if (!strcmp(kind, "add")) {
    mesh *out = NULL;
    mesh_result r = mesh_new(&out);
    const char *q = a;
    int v, n;
    while (r == MESH_OK && sscanf(q, "%d%n", &v, &n) == 1) {
      q += n;
      if (v >= 0 && v < 8 && s->slot[v]) r = mesh_add(out, s->slot[v]);
    }
    mesh_free(s->cur);
    s->cur = out;
    REPORT_MESH(r);
  }
  if (!strcmp(kind, "bspfrom")) {
    if (sscanf(a, "%d", &i[0]) != 1) PARSE_ERROR();
    bsp_free(s->bsp);
    s->bsp = NULL;
    bsp_error e = bsp_new(&s->bsp);
    if (e == BSP_OK) e = bsp_from_mesh(s->bsp, s->cur, bsp_plane_thickness(i[0]));
    if (e != BSP_OK) {
      bsp_free(s->bsp);
      s->bsp = NULL;
    }
    snprintf(got, cap, "result=%s", e == BSP_OK ? "bsp" : "error");
    return 1;
  }
  if (!strcmp(kind, "bslice")) {
    unsigned mn, mx, pr;
    if (sscanf(a, "%x %x %x %d %d", &mn, &mx, &pr, &i[0], &i[1]) != 5) PARSE_ERROR();
    if (!s->bsp) {
      snprintf(got, cap, "unknown");
      return 2;
    }
    bsp *copy = NULL;
    bsp_error e = bsp_copy(&copy, s->bsp);
    if (e == BSP_OK) e = bsp_make_random_splits(copy, bitsf(pr), bitsf(mn) < bitsf(mx) ? bitsf(mn) : bitsf(mx), bitsf(mx), i[0], i[1]);
    bsp_free(s->bsp);
    s->bsp = copy;
    snprintf(got, cap, "result=%s", e == BSP_OK ? "bsp" : "error");
    return 1;
  }
  if (!strcmp(kind, "bsp2mesh")) {
    unsigned ex;
    if (sscanf(a, "%x", &ex) != 1) PARSE_ERROR();
    if (!s->bsp) {
      snprintf(got, cap, "unknown");
      return 2;
    }
    mesh_free(s->cur);
    s->cur = NULL;
    mesh_result r = mesh_new(&s->cur);
    bsp_error e = r == MESH_OK ? bsp_generate_polyhedra(s->bsp, s->cur, bitsf(ex)) : BSP_ERR_OUT_OF_MEMORY;
    REPORT_MESH(e == BSP_OK ? MESH_OK : MESH_ERR_LIMIT);
  }
  snprintf(got, cap, "unknown");
  return 2;
}

static int check_cases(const char *dir)
{
  int failures = 0;
  char *cases = read_data_file(dir, "mesh_cases.txt");
  char *oracle = read_data_file(dir, "oracle_meshcases.txt");
  if (!cases || !oracle) {
    printf("cannot read the case files\n");
    free(cases);
    free(oracle);
    return 1;
  }
  size_t n_exp = 0;
  char **exp = (char **)calloc(16384, sizeof(char *));
  for (char *l = strtok(oracle, "\n"); l && n_exp < 16384; l = strtok(NULL, "\n"))
    if (!strncmp(l, "case ", 5)) exp[n_exp++] = l;

  stepper st;
  memset(&st, 0, sizeof st);
  int counts[16] = { 0 };
  static const char *const names[] = { "grid",   "cube", "selrand", "transform", "transformex", "invert", "multiply",
                                       "setmat", "save", "load",    "add",       "bspfrom",     "bslice", "bsp2mesh" };
  size_t k = 0;
  char *save = NULL;
  for (char *l = strtok_r(cases, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
    if (l[0] == '#' || !l[0]) continue;
    char kind[32];
    int n = 0;
    if (sscanf(l, "%31s %n", kind, &n) < 1) continue;
    if (k >= n_exp) {
      printf("more steps than expected lines\n");
      failures++;
      break;
    }
    char got[4096], want[4096];
    /* the expected line is "case N kind result=..." or "case N kind unknown" / "parse error" */
    const char *e = exp[k];
    if (strstr(e, "result="))
      result_of(e, want, sizeof want);
    else
      snprintf(want, sizeof want, "%s", strstr(e, "parse error") ? "parse error" : "unknown");
    const int ran = run_case_line(&st, kind, l + n, got, sizeof got);
    st.steps++;
    if (!ran || strcmp(got, want)) {
      st.mismatch++;
      if (st.mismatch <= 8) printf("step %zu (%s): %s\n  original: %s\n  here:     %s\n", k, kind, l, want, ran ? got : "(failed)");
    } else {
      st.identical++;
    }
    for (int q = 0; q < 14; q++)
      if (!strcmp(kind, names[q])) counts[q]++;
    k++;
  }
  printf("synthetic steps: %lld, identical to the original: %lld (", (long long)st.steps, (long long)st.identical);
  for (int q = 0; q < 14; q++) printf("%s%s %d", q ? ", " : "", names[q], counts[q]);
  printf(")\n");
  CHECK(st.mismatch == 0);
  CHECK(k == n_exp && k > 2000);
  stepper_free(&st);
  free(exp);
  free(cases);
  free(oracle);
  return failures;
}


/* ================================================================================================================================
   2. the document: every reachable mesh and BSP operator, against the original
   ================================================================================================================================ */

typedef struct pakfile {
  unsigned char *file;
  size_t size;
  pak p;
  int open;
} pakfile;

static int open_pak(pakfile *pf, const char *assets)
{
  char path[1024];
  snprintf(path, sizeof path, "%s/fr-062.pak", assets);
  memset(pf, 0, sizeof *pf);
  pf->file = read_file(path, &pf->size);
  if (!pf->file) return 0;
  if (pak_open(&pf->p, pf->file, pf->size) != PAK_OK) return 0;
  pf->open = 1;
  return 1;
}
static void close_pak(pakfile *pf)
{
  if (pf->open) pak_close(&pf->p);
  free(pf->file);
}

static wz4_doc *load_document(pakfile *pf, int *failures)
{
  const pak_entry *e = pak_find(&pf->p, "fr-062_merged2.wz4");
  uint8_t *out = NULL;
  size_t n = 0;
  cca_result detail;
  wz4_doc *doc = NULL;
  if (!e || pak_load(&pf->p, e, &out, &n, &detail) != PAK_OK) {
    printf("the document cannot be unpacked\n");
    (*failures)++;
    return NULL;
  }
  wz4_error err;
  if (wz4_load(&doc, out, n, &err) != WZ4_OK) {
    printf("the document does not load: %s\n", err.what);
    (*failures)++;
  }
  free(out);
  return doc;
}

typedef struct observed {
  char **text; /* by op id: what the operator made, as the oracle prints it */
  uint32_t n;
  int bad;
} observed;

static void observe(void *user, const wz4_op *op, const mop_obj *o)
{
  observed *ob = (observed *)user;
  if (op->id >= ob->n || ob->text[op->id]) return; /* a Store or a Load shares what it passes on; the first answer stays */
  char buf[4096];
  if (o->type == MOP_MESH)
    describe_mesh(buf, sizeof buf, o->mesh, 0);
  else
    snprintf(buf, sizeof buf, "result=bsp");
  ob->text[op->id] = (char *)malloc(strlen(buf) + 1);
  if (ob->text[op->id]) strcpy(ob->text[op->id], buf);
}

static const wz4_op *op_at(const wz4_doc *d, int page, int index)
{
  if (page < 0 || (uint32_t)page >= d->n_pages || index < 0 || (uint32_t)index >= d->pages[page].n_ops) return NULL;
  return d->pages[page].ops[index];
}

/* the text after " result=" up to the end of the line */
static int check_document(const char *assets, const char *dir)
{
  int failures = 0;
  pakfile pf;
  if (!open_pak(&pf, assets)) {
    printf("cannot open the package\n");
    close_pak(&pf);
    return 1;
  }
  wz4_doc *doc = load_document(&pf, &failures);
  char *fixture = read_data_file(dir, "oracle_meshes.txt");
  if (!doc || !fixture) {
    printf("no document or no fixture\n");
    free(fixture);
    wz4_free(doc);
    close_pak(&pf);
    return failures + 1;
  }
  uint8_t *marks = (uint8_t *)calloc(doc->n_ops ? doc->n_ops : 1, 1);
  const wz4_op *root = wz4_find_store(doc, "root");
  CHECK(root != NULL);
  if (root) wz4_reachable(doc, root, marks);
  observed ob;
  ob.n = doc->n_ops + doc->n_defaults;
  ob.text = (char **)calloc(ob.n ? ob.n : 1, sizeof(char *));
  ob.bad = 0;
  mop_env env = { observe, &ob };
  mop_cache *cache = mop_cache_new(doc, &env);
  CHECK(cache != NULL);
  mop_stats st;
  memset(&st, 0, sizeof st);
  const mop_result r = cache ? mop_calc_all(cache, marks, &st) : MOP_ERR_ARGUMENT;
  if (r != MOP_OK) printf("mop_calc_all: %s (%s)\n", mop_result_string(r), mop_error(cache));
  CHECK(r == MOP_OK);

  int ops = 0, meshes = 0, bsps = 0, bad = 0;
  for (char *line = strtok(fixture, "\n"); line; line = strtok(NULL, "\n")) {
    int page, index;
    if (strncmp(line, "meshop ", 7) || sscanf(line + 7, "%d.%d", &page, &index) != 2) continue;
    const wz4_op *op = op_at(doc, page, index);
    const char *cn = strstr(line, "class=");
    char expect[4096];
    result_of(line, expect, sizeof expect);
    CHECK(op && cn && !strncmp(cn + 6, op->class_name, strlen(op->class_name)));
    const char *got = op && op->id < ob.n && ob.text[op->id] ? ob.text[op->id] : "(not computed)";
    if (strcmp(expect, got)) {
      if (bad < 6) printf("%s\n  original: %s\n  here:     %s\n", line, expect, got);
      bad++;
    }
    ops++;
    if (!strncmp(expect, "result=bsp", 10))
      bsps++;
    else
      meshes++;
  }
  CHECK(bad == 0);
  CHECK(ops == 65 && bsps == 2 && meshes == 63);
  printf("document: %d operators (%d meshes, %d BSP trees) equal the original's; kept %u meshes (%llu faces, %llu vertices, %llu MB), peak %llu MB\n", ops,
         meshes, bsps, st.meshes, (unsigned long long)st.faces, (unsigned long long)st.vertices, (unsigned long long)(st.bytes >> 20),
         (unsigned long long)(st.peak_bytes >> 20));
  CHECK(st.mesh_ops + st.bsp_ops >= (uint32_t)ops);
  if (getenv("MESH_DEBUG"))
    for (uint32_t i = 0; i < doc->n_ops; i++) {
      const mop_obj *o = mop_get(cache, doc->ops[i]);
      if (o && o->mesh)
        printf("kept %d.%d %s %s verts=%u faces=%u\n", doc->ops[i]->page, doc->ops[i]->index, doc->ops[i]->class_name, doc->ops[i]->name, o->mesh->n_vertices,
               o->mesh->n_faces);
    }

  for (uint32_t i = 0; i < ob.n; i++) free(ob.text[i]);
  free(ob.text);
  mop_cache_free(cache);
  free(marks);
  free(fixture);
  wz4_free(doc);
  close_pak(&pf);
  return failures;
}

/* ================================================================================================================================
   3. properties that need no oracle
   ================================================================================================================================ */

static uint32_t rng_state = 0x62b17a3du;
static uint32_t rnd(void)
{
  rng_state = rng_state * 1664525u + 1013904223u;
  return rng_state >> 8;
}
static float rnd_float(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffff) / 65535.0f); }

static double mesh_volume(const mesh *m)
{
  double vol = 0;
  for (uint32_t i = 0; i < m->n_faces; i++) {
    const mesh_face *f = &m->faces[i];
    for (int k = 2; k < f->count; k++) {
      const g_v3 a = m->vertices[f->vertex[0]].pos, b = m->vertices[f->vertex[k - 1]].pos, c = m->vertices[f->vertex[k]].pos;
      vol += ((double)a.x * ((double)b.y * c.z - (double)b.z * c.y) - (double)a.y * ((double)b.x * c.z - (double)b.z * c.x) +
              (double)a.z * ((double)b.x * c.y - (double)b.y * c.x)) /
             6.0;
    }
  }
  return vol;
}

static mesh *make_cube(int tx, int ty, int tz, float sx, float sy, float sz)
{
  mesh *m = NULL;
  if (mesh_new(&m) != MESH_OK) return NULL;
  if (mesh_op_cube(m, tx, ty, tz, g_v3_make(sx, sy, sz)) != MESH_OK) {
    mesh_free(m);
    return NULL;
  }
  return m;
}

static int near_d(double a, double b, double tol) { return fabs(a - b) <= tol; }

static int check_geometry(void)
{
  int failures = 0;
  /* the matrices: an inverse times the matrix is the identity; the rotation of an SRT with scale 1 is orthonormal with determinant 1 */
  for (int i = 0; i < 200; i++) {
    const g_m34 m =
      g_srt_matrix(g_v3_make(rnd_float(0.5f, 2), rnd_float(0.5f, 2), rnd_float(0.5f, 2)), g_v3_make(rnd_float(-1, 1), rnd_float(-1, 1), rnd_float(-1, 1)),
                   g_v3_make(rnd_float(-3, 3), rnd_float(-3, 3), rnd_float(-3, 3)));
    g_m34 inv = m;
    CHECK(g_m34_invert3(&inv) == 1);
    const g_m34 id = g_m34_mul(&m, &inv);
    CHECK(near_d(id.i.x, 1, 1e-4) && near_d(id.j.y, 1, 1e-4) && near_d(id.k.z, 1, 1e-4) && near_d(id.i.y, 0, 1e-4) && near_d(id.i.z, 0, 1e-4) &&
          near_d(id.j.x, 0, 1e-4) && near_d(id.j.z, 0, 1e-4) && near_d(id.k.x, 0, 1e-4) && near_d(id.k.y, 0, 1e-4));
    const g_m34 r = g_srt_matrix(g_v3_make(1, 1, 1), g_v3_make(rnd_float(-1, 1), rnd_float(-1, 1), rnd_float(-1, 1)), g_v3_make(0, 0, 0));
    CHECK(near_d(g_v3_length(r.i), 1, 1e-5) && near_d(g_v3_length(r.j), 1, 1e-5) && near_d(g_v3_length(r.k), 1, 1e-5));
    CHECK(near_d(g_v3_dot(r.i, r.j), 0, 1e-5) && near_d(g_v3_dot(r.j, r.k), 0, 1e-5) && near_d(g_m34_det3(&r), 1, 1e-5));
  }
  /* a singular matrix has no inverse and stays as it was */
  {
    g_m34 z;
    g_m34_init(&z);
    z.j = g_v3_make(0, 0, 0);
    const g_m34 before = z;
    CHECK(g_m34_invert3(&z) == 0 && !memcmp(&z, &before, sizeof z));
  }
  CHECK(g_v3_unit(g_v3_make(0, 0, 0)).x == 1.0f && g_v3_unit(g_v3_make(0, 3, 4)).y == 0.6f);
  CHECK(g_v3_max_axis_abs(g_v3_make(1, -5, 2)) == 1 && g_v3_max_axis_abs(g_v3_make(0, 0, 0)) == 2 && g_v3_max_axis_abs(g_v3_make(3, 3, 1)) == 1 &&
        g_v3_max_axis_abs(g_v3_make(-4, 1, 3)) == 0); /* ties go to the later axis */
  g_box b;
  g_box_clear(&b);
  g_box_add(&b, g_v3_make(1, 2, 3));
  g_box_add(&b, g_v3_make(-1, 5, 0));
  CHECK(b.min.x == -1 && b.max.y == 5 && b.min.z == 0 && g_box_center(&b).y == 3.5f);

  /* the cube: counts, closed, outward, the volume */
  for (int t = 0; t < 40; t++) {
    const int tx = 1 + (int)(rnd() % 4), ty = 1 + (int)(rnd() % 4), tz = 1 + (int)(rnd() % 4);
    const float sx = rnd_float(0.5f, 3), sy = rnd_float(0.5f, 3), sz = rnd_float(0.5f, 3);
    mesh *m = make_cube(tx, ty, tz, sx, sy, sz);
    CHECK(m && mesh_check(m));
    if (!m) continue;
    CHECK(m->n_faces == (uint32_t)(2 * (tx * ty + ty * tz + tx * tz)));
    CHECK(m->n_vertices == (uint32_t)(2 * ((tx + 1) * (ty + 1) + (ty + 1) * (tz + 1) + (tx + 1) * (tz + 1))));
    CHECK(near_d(mesh_volume(m), (double)sx * sy * sz, 1e-3 * sx * sy * sz));
    int unit = 1;
    for (uint32_t i = 0; i < m->n_vertices; i++) unit &= near_d(g_v3_length(m->vertices[i].normal), 1, 1e-5);
    CHECK(unit);
    /* Invert negates the volume; a mirror (negative scale) keeps it positive because the faces are flipped with it */
    mesh *c = NULL;
    CHECK(mesh_clone(&c, m) == MESH_OK);
    CHECK(mesh_op_invert(c, 0) == MESH_OK && near_d(mesh_volume(c), -mesh_volume(m), 1e-6));
    CHECK(mesh_op_transform(m, g_v3_make(-1, 1, 1), g_v3_make(0, 0, 0), g_v3_make(0, 0, 0), 0) == MESH_OK &&
          near_d(mesh_volume(m), (double)sx * sy * sz, 1e-3 * sx * sy * sz));
    mesh_free(c);
    mesh_free(m);
  }
  /* Multiply of count n: n copies; Add: the sum */
  {
    mesh *a = make_cube(1, 2, 1, 1, 1, 1), *m = NULL;
    CHECK(a && mesh_new(&m) == MESH_OK);
    CHECK(mesh_op_multiply_old(m, a, g_v3_make(1, 1, 1), g_v3_make(0, 0, 0), g_v3_make(2, 0, 0), 5, 1) == MESH_OK);
    CHECK(m->n_faces == 5 * a->n_faces && m->n_vertices == 5 * a->n_vertices && m->n_clusters == 1 && near_d(mesh_volume(m), 5 * mesh_volume(a), 1e-4));
    /* the Center flag moves the middle of the row to the origin */
    g_box bb;
    g_box_clear(&bb);
    for (uint32_t i = 0; i < m->n_vertices; i++) g_box_add(&bb, m->vertices[i].pos);
    CHECK(near_d(g_box_center(&bb).x, 0, 1e-4));
    CHECK(mesh_add(m, a) == MESH_OK && m->n_faces == 6 * a->n_faces);
    mesh_free(m);
    mesh_free(a);
  }
  /* SetMaterial: the material of a selection is a new cluster, an unused one disappears at the next Add (MergeClusters) */
  {
    mesh *m = make_cube(2, 2, 2, 1, 1, 1), *o = NULL;
    CHECK(m && mesh_new(&o) == MESH_OK);
    for (uint32_t i = 0; i < m->n_faces; i++) m->faces[i].select = (uint8_t)(i & 1 ? 255 : 0);
    CHECK(mesh_op_set_material(m, 2, 0, &fake_mtrl[0]) == MESH_OK && m->n_clusters == 2 && m->clusters[1].mtrl == &fake_mtrl[0]);
    uint32_t n1 = 0;
    for (uint32_t i = 0; i < m->n_faces; i++) n1 += m->faces[i].cluster == 1;
    CHECK(n1 == m->n_faces / 2);
    CHECK(mesh_op_set_material(m, 0, 0, &fake_mtrl[1]) == MESH_OK && m->n_clusters == 1 && m->clusters[0].mtrl == &fake_mtrl[1]);
    CHECK(mesh_op_set_material(m, 1, 0, &fake_mtrl[2]) == MESH_OK && m->n_clusters == 2); /* nothing selected: an empty cluster... */
    CHECK(mesh_add(o, m) == MESH_OK && o->n_clusters == 1);                               /* ...that Add drops */
    mesh_free(o);
    mesh_free(m);
  }
  return failures;
}

/* what a hostile caller can do */
static int check_hostile(void)
{
  int failures = 0;
  mesh *m = NULL;
  CHECK(mesh_new(NULL) == MESH_ERR_ARGUMENT && mesh_clone(&m, NULL) == MESH_ERR_ARGUMENT && m == NULL);
  mesh_free(NULL);
  bsp_free(NULL);
  /* tessellation outside 1..4096 and sizes over the limit are refused before anything is allocated */
  CHECK(mesh_new(&m) == MESH_OK);
  CHECK(mesh_op_grid(m, 0, 4, 0, 1) == MESH_ERR_LIMIT && mesh_op_grid(m, 4, -1, 0, 1) == MESH_ERR_LIMIT && mesh_op_grid(m, 4097, 1, 0, 1) == MESH_ERR_LIMIT);
  CHECK(mesh_op_grid(m, 4096, 4096, 0, 1) == MESH_ERR_LIMIT && mesh_is_empty(m));
  CHECK(mesh_op_cube(m, 0, 1, 1, g_v3_make(1, 1, 1)) == MESH_ERR_LIMIT && mesh_op_cube(m, 4096, 4096, 4096, g_v3_make(1, 1, 1)) == MESH_ERR_LIMIT &&
        mesh_is_empty(m));
  CHECK(mesh_op_grid(NULL, 1, 1, 0, 1) == MESH_ERR_ARGUMENT && mesh_op_cube(NULL, 1, 1, 1, g_v3_make(1, 1, 1)) == MESH_ERR_ARGUMENT);
  /* a generator wants an empty mesh */
  CHECK(mesh_op_grid(m, 2, 2, 0, 1) == MESH_OK && mesh_op_grid(m, 2, 2, 0, 1) == MESH_ERR_ARGUMENT);
  /* odd values the original takes: unknown Sides, nan, infinity, zero: they run and the mesh stays well formed */
  {
    const float odd[] = { 0.0f, -0.0f, 1e30f, -1e30f, INFINITY, -INFINITY, NAN, 1e-30f };
    for (size_t i = 0; i < sizeof odd / sizeof odd[0]; i++) {
      mesh *g = NULL;
      CHECK(mesh_new(&g) == MESH_OK && mesh_op_grid(g, 3, 3, 7, odd[i]) == MESH_OK && mesh_check(g));
      CHECK(mesh_op_transform(g, g_v3_make(odd[i], 1, odd[(i + 1) % 8]), g_v3_make(odd[(i + 2) % 8], 0, 0), g_v3_make(0, odd[(i + 3) % 8], 0), 0) == MESH_OK &&
            mesh_check(g));
      CHECK(mesh_op_transform_ex(g, g_v3_make(1, odd[i], 1), g_v3_make(0, 0, 0), g_v3_make(odd[i], 0, 0), 0x33, 6) == MESH_OK && mesh_check(g));
      mesh_free(g);
    }
  }
  /* selection and flag words that mean nothing are the defaults of the original's switches */
  CHECK(mesh_op_invert(m, 99) == MESH_OK && mesh_op_invert(m, -1) == MESH_OK &&
        mesh_op_transform(m, g_v3_make(1, 1, 1), g_v3_make(0, 0, 0), g_v3_make(0, 0, 0), 99) == MESH_OK);
  CHECK(mesh_op_set_material(m, 4, -1, &fake_mtrl[0]) == MESH_OK && mesh_op_set_material(m, 4, 1 << 20, &fake_mtrl[0]) == MESH_OK &&
        m->clusters[0].mtrl == NULL);
  CHECK(mesh_op_set_material(NULL, 0, 0, NULL) == MESH_ERR_ARGUMENT);
  /* Multiply: count 1..1024, and the result must stay under the limits */
  {
    mesh *o = NULL;
    CHECK(mesh_new(&o) == MESH_OK);
    CHECK(mesh_op_multiply_old(o, m, g_v3_make(1, 1, 1), g_v3_make(0, 0, 0), g_v3_make(1, 0, 0), 0, 0) == MESH_ERR_LIMIT);
    CHECK(mesh_op_multiply_old(o, m, g_v3_make(1, 1, 1), g_v3_make(0, 0, 0), g_v3_make(1, 0, 0), 1025, 0) == MESH_ERR_LIMIT);
    mesh *big = make_cube(64, 64, 64, 1, 1, 1);
    CHECK(big && mesh_op_multiply_old(o, big, g_v3_make(1, 1, 1), g_v3_make(0, 0, 0), g_v3_make(1, 0, 0), 1024, 0) == MESH_ERR_LIMIT && mesh_is_empty(o));
    mesh_free(big);
    CHECK(mesh_op_multiply_old(m, m, g_v3_make(1, 1, 1), g_v3_make(0, 0, 0), g_v3_make(1, 0, 0), 2, 0) == MESH_ERR_ARGUMENT); /* not an empty output */
    mesh_free(o);
  }
  /* Add of a mesh to itself doubles it (the original reads the array it grows: the result there is undefined) or is refused, never a crash */
  {
    mesh *a = make_cube(1, 1, 1, 1, 1, 1);
    const uint32_t nf = a ? a->n_faces : 0;
    const mesh_result r = a ? mesh_add(a, a) : MESH_ERR_ARGUMENT;
    CHECK(a && (r == MESH_ERR_ARGUMENT || (r == MESH_OK && a->n_faces == 2 * nf && mesh_check(a))));
    mesh_free(a);
  }
  /* a mesh that is not well formed is refused by what reads the vertices of its faces */
  {
    mesh *a = make_cube(1, 1, 1, 1, 1, 1), *b = make_cube(1, 1, 1, 1, 1, 1);
    CHECK(a && b);
    if (a && b) {
      a->faces[3].vertex[1] = (int32_t)a->n_vertices; /* out of range */
      CHECK(!mesh_check(a));
      bsp *t = NULL;
      CHECK(bsp_new(&t) == BSP_OK && bsp_from_mesh(t, a, 2e-5f) == BSP_ERR_BAD_MESH);
      CHECK(mesh_add(b, a) == MESH_ERR_BAD_MESH && mesh_calc_normal_and_tangents(a) == MESH_ERR_BAD_MESH &&
            mesh_split_clusters_chunked(a, 74) == MESH_ERR_BAD_MESH);
      bsp_free(t);
      a->faces[3].vertex[1] = 0;
      a->faces[2].cluster = 9; /* a cluster that is not there */
      CHECK(!mesh_check(a) && mesh_split_clusters_chunked(a, 74) == MESH_ERR_BAD_MESH);
      a->faces[2].cluster = 0;
      a->faces[1].count = 5; /* neither a triangle nor a quad */
      CHECK(!mesh_check(a));
    }
    mesh_free(a);
    mesh_free(b);
  }
  /* BSP: no mesh, no faces, thicknesses at the extremes, absurd slicing parameters */
  {
    bsp *t = NULL;
    mesh *e = NULL, *out = NULL;
    CHECK(bsp_new(&t) == BSP_OK && mesh_new(&e) == MESH_OK && mesh_new(&out) == MESH_OK);
    CHECK(bsp_from_mesh(NULL, e, 1e-5f) == BSP_ERR_ARGUMENT && bsp_from_mesh(t, NULL, 1e-5f) == BSP_ERR_ARGUMENT);
    CHECK(bsp_make_random_splits(t, 0.1f, 0.1f, 0.5f, 1, 10) == BSP_ERR_ARGUMENT); /* no tree yet */
    CHECK(bsp_generate_polyhedra(t, out, 0.0f) == BSP_ERR_ARGUMENT && bsp_copy(NULL, t) == BSP_ERR_ARGUMENT);
    CHECK(bsp_from_mesh(t, e, 1e-5f) == BSP_OK);                                   /* an empty mesh is an empty tree */
    CHECK(bsp_make_random_splits(t, 0.1f, 0.1f, 0.5f, 1, 10) == BSP_OK);
    CHECK(bsp_generate_polyhedra(t, out, 0.0f) == BSP_OK && out->n_faces == 0 && out->n_clusters == 1);
    mesh_free(out);
    out = NULL;
    mesh *c = make_cube(1, 1, 1, 1, 1, 1);
    CHECK(c != NULL);
    static const float eps[] = { 0.0f, 1e-10f, 1e-4f, 1e-2f, 2.0f, 100.0f, NAN, INFINITY, -1.0f };
    for (size_t i = 0; c && i < sizeof eps / sizeof eps[0]; i++) {
      bsp *u = NULL;
      CHECK(bsp_new(&u) == BSP_OK);
      const bsp_error er = bsp_from_mesh(u, c, eps[i]);
      if (er == BSP_OK) { /* whatever the tree is, slicing and generating terminate and report */
        const bsp_error es = bsp_make_random_splits(u, 0.5f, 0.0f, 0.3f, (int32_t)i, 100);
        CHECK(es == BSP_OK || es == BSP_ERR_LIMIT || es == BSP_ERR_ROUNDOFF || es == BSP_ERR_INTERNAL || es == BSP_ERR_NONPLANAR_POLY ||
              es == BSP_ERR_CANT_HIT_CLIP_PLANE || es == BSP_ERR_CANT_HIT_BOTH_PLANES || es == BSP_ERR_DEGENERATE_POLY || es == BSP_ERR_NONPLANAR_INPUT);
        mesh *o2 = NULL;
        CHECK(mesh_new(&o2) == MESH_OK);
        if (es == BSP_OK) {
          const bsp_error eg = bsp_generate_polyhedra(u, o2, 0.0f);
          CHECK(eg == BSP_OK ? mesh_check(o2) : 1);
        }
        mesh_free(o2);
      }
      bsp_free(u);
    }
    /* parameters at the edges of their ranges */
    static const float sizes[][2] = { { 0.0f, 0.0f }, { 0.0f, 1e-3f }, { 5.0f, 0.1f }, { 0.0f, 100.0f }, { -1.0f, -0.5f }, { 0.0f, NAN } };
    for (size_t i = 0; c && i < sizeof sizes / sizeof sizes[0]; i++) {
      bsp *u = NULL;
      CHECK(bsp_new(&u) == BSP_OK && bsp_from_mesh(u, c, 2e-5f) == BSP_OK);
      const bsp_error es = bsp_make_random_splits(u, 0.1f, sizes[i][0], sizes[i][1], 1, i == 1 ? 60 : 1000);
      CHECK(es == BSP_OK || es == BSP_ERR_LIMIT || es == BSP_ERR_ROUNDOFF || es == BSP_ERR_INTERNAL || es == BSP_ERR_NONPLANAR_POLY ||
            es == BSP_ERR_CANT_HIT_CLIP_PLANE || es == BSP_ERR_CANT_HIT_BOTH_PLANES || es == BSP_ERR_DEGENERATE_POLY || es == BSP_ERR_NONPLANAR_INPUT);
      bsp_free(u);
    }
    CHECK(bsp_plane_thickness(-5) == bsp_plane_thickness(0) && bsp_plane_thickness(99) == bsp_plane_thickness(6) && bsp_plane_thickness(3) == 2e-5f);
    CHECK(strlen(bsp_error_string(BSP_OK)) && strlen(bsp_error_string((bsp_error)99)));
    mesh_free(c);
    mesh_free(e);
    bsp_free(t);
  }
  mesh_free(m);
  return failures;
}

/* BSP slicing: the pieces make up the solid: their volumes add up, every piece is closed and convex enough that the faces are planar polygons */
static int check_bsp_properties(void)
{
  int failures = 0;
  for (int t = 0; t < 12; t++) {
    const float sx = rnd_float(0.5f, 2), sy = rnd_float(0.5f, 2), sz = rnd_float(0.5f, 2);
    mesh *c = make_cube(1, 1, 1, sx, sy, sz), *out = NULL;
    bsp *b = NULL;
    CHECK(c && mesh_new(&out) == MESH_OK && bsp_new(&b) == BSP_OK);
    if (!c || !out || !b) continue;
    CHECK(bsp_from_mesh(b, c, bsp_plane_thickness(3)) == BSP_OK);
    CHECK(bsp_make_random_splits(b, 0.2f, 0.05f, 0.4f, t + 1, 400) == BSP_OK);
    CHECK(bsp_generate_polyhedra(b, out, 0.0f) == BSP_OK);
    CHECK(mesh_check(out) && out->n_faces > 12 && out->n_chunks > 1);
    /* the chunk of a vertex is the piece: every face's vertices are of one piece, and the pieces are numbered in order */
    int one_piece = 1;
    for (uint32_t i = 0; i < out->n_faces; i++) {
      const mesh_face *f = &out->faces[i];
      for (int k = 1; k < f->count; k++) one_piece &= out->vertices[f->vertex[k]].chunk == out->vertices[f->vertex[0]].chunk;
      one_piece &= (uint32_t)out->vertices[f->vertex[0]].chunk < out->n_chunks;
    }
    CHECK(one_piece);
    CHECK(near_d(mesh_volume(out), (double)sx * sy * sz, 2e-3 * sx * sy * sz));
    /* a copy of the tree slices the same: the original's CopyFrom is a real copy */
    bsp *b2 = NULL;
    mesh *out2 = NULL;
    CHECK(bsp_copy(&b2, b) == BSP_OK && mesh_new(&out2) == MESH_OK && bsp_generate_polyhedra(b2, out2, 0.0f) == BSP_OK);
    CHECK(out2->n_faces == out->n_faces && hash_vertices(out2) == hash_vertices(out) && hash_faces(out2) == hash_faces(out));
    /* the exploded pieces are the same pieces, moved apart: same faces and volume of every piece's own... the vertex count is unchanged */
    mesh *ex = NULL;
    CHECK(mesh_new(&ex) == MESH_OK && bsp_generate_polyhedra(b, ex, 1.0f) == BSP_OK && ex->n_faces == out->n_faces && ex->n_vertices == out->n_vertices);
    mesh_free(ex);
    mesh_free(out2);
    bsp_free(b2);
    mesh_free(out);
    mesh_free(c);
    bsp_free(b);
  }
  /* SplitClustersChunked: 74 chunks per cluster at most, in order, and SetMaterial of a mesh with chunks splits again */
  {
    mesh *m = NULL;
    CHECK(mesh_new(&m) == MESH_OK && mesh_add_default_cluster(m) == MESH_OK);
    mesh_vertex *v;
    mesh_face *f = NULL;
    const uint32_t chunks = 300;
    CHECK(mesh_append_vertices(m, chunks * 3, &v) == MESH_OK);
    for (uint32_t i = 0; i < chunks * 3; i++) v[i].chunk = (int32_t)(i / 3);
    CHECK(mesh_append_faces(m, chunks, 3, &f) == MESH_OK);
    for (uint32_t i = 0; i < chunks; i++) {
      f[i].vertex[0] = (int32_t)(i * 3);
      f[i].vertex[1] = (int32_t)(i * 3 + 1);
      f[i].vertex[2] = (int32_t)(i * 3 + 2);
    }
    m->n_chunks = chunks;
    CHECK(mesh_split_clusters_chunked(m, 74) == MESH_OK && m->n_clusters == 5); /* 74+74+74+74+4 */
    uint32_t per[8] = { 0 };
    for (uint32_t i = 0; i < m->n_faces; i++) per[m->faces[i].cluster]++;
    CHECK(per[0] == 74 && per[1] == 74 && per[2] == 74 && per[3] == 74 && per[4] == 4);
    CHECK(mesh_split_clusters_chunked(m, 74) == MESH_OK && m->n_clusters == 5); /* a second run changes nothing */
    CHECK(mesh_op_set_material(m, 0, 0, &fake_mtrl[0]) == MESH_OK && m->n_clusters == 5 && m->clusters[4].mtrl == &fake_mtrl[0]);
    CHECK(mesh_split_clusters_chunked(m, 0) == MESH_ERR_ARGUMENT && mesh_split_clusters_chunked(NULL, 74) == MESH_ERR_ARGUMENT);
    mesh_free(m);
  }
  return failures;
}

/* the helpers of bsp.h, directly: what the differential steps reach only by luck */
static int check_bsp_helpers(void)
{
  int failures = 0;
  /* a point at exactly the thickness is on the plane */
  CHECK(bsp__classify_point(g_v3_make(0.5f, 0, 0), g_v4_make(1, 0, 0, 0), 0.5f) == 0 &&
        bsp__classify_point(g_v3_make(-0.5f, 0, 0), g_v4_make(1, 0, 0, 0), 0.5f) == 0);
  CHECK(bsp__classify_point(g_v3_make(0.75f, 0, 0), g_v4_make(1, 0, 0, 0), 0.5f) == 1 &&
        bsp__classify_point(g_v3_make(-0.75f, 0, 0), g_v4_make(1, 0, 0, 0), 0.5f) == -1);
  /* an edge cut by a plane: the middle; a point that is off the projection plane is moved by half the distance, and if that is not enough it is an error */
  g_v3 out;
  CHECK(bsp__split_edge(g_v3_make(0, 0, 0), g_v3_make(1, 0, 0), g_v4_make(1, 0, 0, -0.5f), g_v4_make(0, 0, 1, 0), &out, 1e-5f) == BSP_OK && out.x == 0.5f &&
        out.z == 0);
  CHECK(bsp__split_edge(g_v3_make(0, 0, 0), g_v3_make(1, 0, 0), g_v4_make(1, 0, 0, -0.5f), g_v4_make(0, 0, 1, -1.5e-5f), &out, 1e-5f) == BSP_OK &&
        out.z == 7.5e-6f);
  CHECK(bsp__split_edge(g_v3_make(0, 0, 0), g_v3_make(1, 0, 0), g_v4_make(1, 0, 0, -0.5f), g_v4_make(0, 0, 1, -0.001f), &out, 1e-5f) ==
        BSP_ERR_CANT_HIT_BOTH_PLANES);
  CHECK(bsp__split_edge(g_v3_make(0, 0, 0), g_v3_make(1, 0, 0), g_v4_make(1, 0, 0, -0.5f), g_v4_make(0, 0, 1, 0), &out, -1.0f) ==
        BSP_ERR_CANT_HIT_CLIP_PLANE); /* no thickness that holds */
  /* the child boxes of a plane on the border of the box: one side is empty, which one is told by its bit */
  {
    g_box box, bb[2];
    int empty;
    box.min = g_v3_make(0, 0, 0);
    box.max = g_v3_make(1, 1, 1);
    bsp__child_boxes(&box, g_v4_make(1, 0, 0, 0), bb, &empty);
    CHECK(empty == 1 && bb[0].max.x == 0 && bb[1].min.x == 0 && bb[1].max.x == 1);
    bsp__child_boxes(&box, g_v4_make(1, 0, 0, -1), bb, &empty);
    CHECK(empty == 2 && bb[1].min.x == 1);
    bsp__child_boxes(&box, g_v4_make(1, 0, 0, -0.5f), bb, &empty);
    CHECK(empty == 0 && bb[0].max.x == 0.5f && bb[1].min.x == 0.5f);
    bsp__child_boxes(&box, g_v4_make(-1, 0, 0, 0.5f), bb, &empty); /* the same plane the other way round: the sides swap */
    CHECK(empty == 0 && bb[1].max.x == 0.5f && bb[0].min.x == 0.5f);
  }
  /* a closing duplicate and consecutive duplicates are removed; fewer than three points is nothing */
  {
    bsp__ctx c = { 0 };
    bsp__face *f = bsp__face_alloc(&c, 5);
    f->points[0] = g_v3_make(0, 0, 0);
    f->points[1] = g_v3_make(1, 0, 0);
    f->points[2] = g_v3_make(1, 0, 0);
    f->points[3] = g_v3_make(0, 1, 0);
    f->points[4] = g_v3_make(0, 0, 0);
    f = bsp__face_clean_up(&c, f);
    CHECK(f && f->count == 3 && g_v3_equal(f->points[2], g_v3_make(0, 1, 0)));
    bsp__face_release(f);
    f = bsp__face_alloc(&c, 3);
    f->points[0] = f->points[1] = f->points[2] = g_v3_make(1, 2, 3);
    CHECK(bsp__face_clean_up(&c, f) == NULL);
  }

  /* a polygon that crosses the plane more often than the original's buffer of four allows: a roundoff error, not an overrun */
  {
    bsp__ctx c = { 0 };
    bsp__face *f = NULL, *fr = NULL, *bk = NULL;
    for (int phase = 0; phase < 2; phase++) { /* the fifth crossing goes either way: each of the two guards is reached */
      f = bsp__face_alloc(&c, 6);
      for (int i = 0; i < 6; i++) f->points[i] = g_v3_make(((i + phase) & 1) ? 1.0f : -1.0f, (float)i, 0);
      f->plane = g_v4_make(0, 0, 1, 0);
      CHECK(bsp__face_split(&c, f, g_v4_make(1, 0, 0, 0), &fr, &bk, 1e-5f) == BSP_ERR_ROUNDOFF && fr == NULL && bk == NULL);
      bsp__face_release(f);
    }
    /* and a plain crossing splits a quad in two */
    f = bsp__face_alloc(&c, 4);
    f->points[0] = g_v3_make(-1, 0, 0);
    f->points[1] = g_v3_make(1, 0, 0);
    f->points[2] = g_v3_make(1, 1, 0);
    f->points[3] = g_v3_make(-1, 1, 0);
    f->plane = g_v4_make(0, 0, 1, 0);
    CHECK(bsp__face_split(&c, f, g_v4_make(1, 0, 0, 0), &fr, &bk, 1e-5f) == BSP_OK && fr && bk && fr->count == 4 && bk->count == 4);
    bsp__face_release(f);
    bsp__face_release(fr);
    bsp__face_release(bk);
  }
  /* SetMaterial of a cluster that is not there (one past the end) writes nothing, not even into the spare room of the array */
  {
    mesh *m = make_cube(1, 1, 1, 1, 1, 1);
    CHECK(m && m->n_clusters == 1 && m->cap_clusters > 1);
    if (m && m->cap_clusters > 1) {
      m->clusters[1].mtrl = &fake_mtrl[2];
      CHECK(mesh_op_set_material(m, 4, 1, &fake_mtrl[0]) == MESH_OK && m->clusters[1].mtrl == &fake_mtrl[2] && m->n_clusters == 1 &&
            m->clusters[0].mtrl == NULL);
      CHECK(mesh_op_set_material(m, 4, 0, &fake_mtrl[0]) == MESH_OK && m->clusters[0].mtrl == &fake_mtrl[0]);
    }
    mesh_free(m);
  }
  /* generation wants an empty mesh */
  {
    mesh *c = make_cube(1, 1, 1, 1, 1, 1), *o = make_cube(1, 1, 1, 1, 1, 1);
    bsp *b = NULL;
    CHECK(c && o && bsp_new(&b) == BSP_OK && bsp_from_mesh(b, c, 2e-5f) == BSP_OK);
    CHECK(bsp_generate_polyhedra(b, o, 0.0f) == BSP_ERR_ARGUMENT);
    bsp_free(b);
    mesh_free(c);
    mesh_free(o);
  }
  return failures;
}

/* clusters: different materials stay different, equal ones merge; a mirror negates the normals; the chunk split of several clusters */
static int check_clusters_and_mirror(void)
{
  int failures = 0;
  mesh *a = make_cube(1, 1, 1, 1, 1, 1), *b = make_cube(1, 1, 1, 1, 1, 1), *o = NULL;
  CHECK(a && b && mesh_new(&o) == MESH_OK);
  if (a && b && o) {
    CHECK(mesh_op_set_material(a, 0, 0, &fake_mtrl[0]) == MESH_OK && mesh_op_set_material(b, 0, 0, &fake_mtrl[1]) == MESH_OK);
    CHECK(mesh_add(o, a) == MESH_OK && mesh_add(o, b) == MESH_OK && o->n_clusters == 2 && o->clusters[0].mtrl == &fake_mtrl[0] &&
          o->clusters[1].mtrl == &fake_mtrl[1]);
    CHECK(mesh_add(o, a) == MESH_OK && o->n_clusters == 2 && o->faces[o->n_faces - 1].cluster == 0 && o->faces[o->n_faces - 7].cluster == 1);
  }
  mesh_free(o);
  mesh_free(a);
  mesh_free(b);

  /* Wz4Mesh::Transform of a mirror: the faces turn over and the normals are negated after the transformation */
  a = make_cube(1, 1, 1, 1, 1, 1);
  mesh *c = NULL;
  CHECK(a && mesh_clone(&c, a) == MESH_OK);
  if (a && c) {
    g_m34 m;
    g_m34_init(&m);
    m.i.x = -1;
    CHECK(mesh_transform(c, &m) == MESH_OK);
    int ok = 1;
    for (uint32_t i = 0; i < a->n_vertices; i++) {
      const g_v3 n = a->vertices[i].normal, q = c->vertices[i].normal;
      ok &= near_d(q.x, n.x, 1e-6) && near_d(q.y, -n.y, 1e-6) && near_d(q.z, -n.z, 1e-6) && near_d(c->vertices[i].pos.x, -a->vertices[i].pos.x, 1e-6);
    }
    CHECK(ok);
  }
  mesh_free(a);
  mesh_free(c);

  /* two clusters of 150 chunks each: 74 + 74 + 2 in each, the materials follow their clusters */
  {
    mesh *m = NULL;
    CHECK(mesh_new(&m) == MESH_OK && mesh_add_default_cluster(m) == MESH_OK && mesh_add_default_cluster(m) == MESH_OK);
    mesh_vertex *v;
    mesh_face *f = NULL;
    CHECK(mesh_append_vertices(m, 300 * 3, &v) == MESH_OK && mesh_append_faces(m, 300, 3, &f) == MESH_OK);
    for (uint32_t i = 0; i < 300; i++) {
      for (int k = 0; k < 3; k++) {
        v[i * 3 + k].chunk = (int32_t)i;
        f[i].vertex[k] = (int32_t)(i * 3 + (uint32_t)k);
      }
      f[i].cluster = i >= 150;
    }
    m->clusters[0].mtrl = &fake_mtrl[0];
    m->clusters[1].mtrl = &fake_mtrl[1];
    CHECK(mesh_split_clusters_chunked(m, 74) == MESH_OK && m->n_clusters == 6);
    uint32_t per[8] = { 0 };
    for (uint32_t i = 0; i < m->n_faces; i++) per[m->faces[i].cluster]++;
    CHECK(per[0] == 74 && per[1] == 74 && per[2] == 2 && per[3] == 74 && per[4] == 74 && per[5] == 2);
    CHECK(m->clusters[0].mtrl == &fake_mtrl[0] && m->clusters[2].mtrl == &fake_mtrl[0] && m->clusters[3].mtrl == &fake_mtrl[1] &&
          m->clusters[5].mtrl == &fake_mtrl[1]);
    mesh_free(m);
  }
  return failures;
}

/* ================================================================================================================================
   4. the operator layer on documents of our own: wiring, Store/Load/Nop, taking over an input, errors
   ================================================================================================================================ */

static uint32_t fb(float f)
{
  uint32_t u;
  memcpy(&u, &f, 4);
  return u;
}

static wz4_doc *load_spec(const sw_doc *s, wz4_result *r)
{
  wbuf b = { NULL, 0, 0 };
  sw_write(&b, s);
  uint8_t *exact = (uint8_t *)malloc(b.n);
  memcpy(exact, b.p, b.n);
  wz4_doc *d = NULL;
  wz4_error e;
  *r = wz4_load(&d, exact, b.n, &e);
  free(exact);
  free(b.p);
  return d;
}

static const wz4_op *named(const wz4_doc *d, const char *name)
{
  for (uint32_t i = 0; i < d->n_ops; i++)
    if (!strcmp(d->ops[i]->name, name)) return d->ops[i];
  return NULL;
}

typedef struct seen {
  const mesh *ptr[64];
  char text[64][512];
  int n;
} seen;
static void seen_observe(void *user, const wz4_op *op, const mop_obj *o)
{
  seen *s = (seen *)user;
  if (op->id >= 64) return;
  s->ptr[op->id] = o->mesh;
  if (o->type == MOP_MESH)
    describe_mesh(s->text[op->id], sizeof s->text[0], o->mesh, 0);
  else
    snprintf(s->text[op->id], sizeof s->text[0], "result=bsp");
  s->n++;
}

#define SPEC_LOADS(name)                                                                                            \
  {                                                                                                                 \
    0, 0, 1, 1, 0, 0, { .name = "", .cls = "Load", .type = "AnyType", .nlinks = 1, .links = { { name, 1, NULL } } } \
  }

/* the sources of the synthetic document, so that the expected results can be made by calling mesh.h and bsp.h directly */
static const uint32_t w_cube[6] = { 2, 2, 2, 0x40000000u, 0x40000000u, 0x40000000u };
static const uint32_t w_xf[10] = { 0x3f800000u, 0x3f800000u, 0x3f800000u, 0, 0, 0x3dcccccdu, 0x3f800000u, 0, 0, 0 };
static const uint32_t w_inv[1] = { 0 };
static const uint32_t w_sm[2] = { 0, 0 };
static const uint32_t w_c2[6] = { 1, 1, 1, 0x3f800000u, 0x3f800000u, 0x3f800000u };
static const uint32_t w_fm[1] = { 5 };
static const uint32_t w_sd[5] = { 0x3f000000u, 0x3ecccccdu, 0x3dcccccdu, 1, 200 }; /* MinSize 0.5 over MaxSize 0.4: the smaller of the two is the minimum */
static const uint32_t w_b2m[1] = { 0 };
static const uint32_t w_mul[11] = { 0x3f800000u, 0x3f800000u, 0x3f800000u, 0, 0, 0, 0x3f800000u, 0, 0, 2, 1 };

/* the expected results */
static mesh *ref_xf(void)
{
  mesh *m = make_cube(2, 2, 2, 2, 2, 2);
  if (m) mesh_op_transform(m, g_v3_make(1, 1, 1), g_v3_make(0, 0, bitsf(0x3dcccccdu)), g_v3_make(1, 0, 0), 0);
  return m;
}

static int same_mesh(const mesh *a, const mesh *b)
{
  return a && b && a->n_faces == b->n_faces && a->n_vertices == b->n_vertices && a->n_clusters == b->n_clusters && hash_vertices(a) == hash_vertices(b) &&
         hash_faces(a) == hash_faces(b);
}

#define LINK0 .nlinks = 1, .links = { { "", 0, NULL } }

/* a document of our own: a cube, a Transform, a Store read by three Loads (an Invert, a SetMaterial and an Add), a Nop, a material behind a Store, and a
   BSP chain (FromMesh, SliceAndDice, BSPToMesh) into a Multiply */
static wz4_doc *load_layer_doc(wz4_result *wr)
{
  const sw_placed ops[] = {
    { 0, 0, 1, 1, 0, 0, { .name = "cube", .cls = "Cube", .type = "Wz4Mesh", .nwords = 6, .words = w_cube } },
    { 0, 1, 1, 1, 0, 0, { .name = "xf", .cls = "Transform", .type = "Wz4Mesh", .nwords = 10, .words = w_xf, LINK0 } },
    { 0, 2, 1, 1, 0, 0, { .name = "t", .cls = "Store", .type = "AnyType", LINK0 } },
    { 3, 0, 1, 1, 0, 0, { .name = "lt1", .cls = "Load", .type = "AnyType", .nlinks = 1, .links = { { "t", 1, NULL } } } },
    { 3, 1, 1, 1, 0, 0, { .name = "inv", .cls = "Invert", .type = "Wz4Mesh", .nwords = 1, .words = w_inv, LINK0 } },
    { 3, 2, 1, 1, 0, 0, { .name = "nop", .cls = "Nop", .type = "AnyType", LINK0 } },
    { 3, 3, 1, 1, 0, 0, { .name = "u", .cls = "Store", .type = "AnyType", LINK0 } },
    { 6, 0, 1, 1, 0, 0, { .name = "lt2", .cls = "Load", .type = "AnyType", .nlinks = 1, .links = { { "t", 1, NULL } } } },
    { 6,
      1,
      1,
      1,
      0,
      0,
      { .name = "sm", .cls = "SetMaterial", .type = "Wz4Mesh", .nwords = 2, .words = w_sm, .nlinks = 2, .links = { { "", 0, NULL }, { "m", 1, NULL } } } },
    { 9, 0, 1, 1, 0, 0, { .name = "mtl", .cls = "NoSuchMaterial", .type = "Wz4Mtrl" } },
    { 9, 1, 1, 1, 0, 0, { .name = "m", .cls = "Store", .type = "AnyType", LINK0 } },
    { 12, 0, 1, 1, 0, 0, { .name = "lu", .cls = "Load", .type = "AnyType", .nlinks = 1, .links = { { "u", 1, NULL } } } },
    { 13, 0, 1, 1, 0, 0, { .name = "lt3", .cls = "Load", .type = "AnyType", .nlinks = 1, .links = { { "t", 1, NULL } } } },
    { 12, 1, 2, 1, 0, 0, { .name = "add", .cls = "Add", .type = "Wz4Mesh", .nlinks = 1, .links = { { "", 0, NULL } } } },
    { 16, 0, 1, 1, 0, 0, { .name = "c2", .cls = "Cube", .type = "Wz4Mesh", .nwords = 6, .words = w_c2 } },
    { 16, 1, 1, 1, 0, 0, { .name = "fm", .cls = "FromMesh", .type = "Wz4BSP", .nwords = 1, .words = w_fm, LINK0 } },
    { 16, 2, 1, 1, 0, 0, { .name = "sd", .cls = "SliceAndDice", .type = "Wz4BSP", .nwords = 5, .words = w_sd, LINK0 } },
    { 16, 3, 1, 1, 0, 0, { .name = "b2m", .cls = "BSPToMesh", .type = "Wz4Mesh", .nwords = 1, .words = w_b2m, LINK0 } },
    { 16, 4, 1, 1, 0, 0, { .name = "mul", .cls = "Multiply", .type = "Wz4Mesh", .nwords = 11, .words = w_mul, LINK0 } },
  };
  const sw_page pg = { "p", 0, (int)(sizeof ops / sizeof ops[0]), ops };
  const sw_doc spec = { 0, 0, 1, &pg, 0, 0, 0, 0, NULL, 0 };

  return load_spec(&spec, wr);
}

static int check_operator_layer(void)
{
  int failures = 0;
  wz4_result wr;
  wz4_doc *doc = load_layer_doc(&wr);
  CHECK(wr == WZ4_OK && doc);
  if (!doc) return failures + 1;

  /* on demand: every operator against a direct call of the library */
  mop_cache *c = mop_cache_new(doc, NULL);
  CHECK(c != NULL);
  const mop_obj *o = NULL, *o2 = NULL;
  mesh *ref = make_cube(2, 2, 2, 2, 2, 2);
  CHECK(mop_calc(c, named(doc, "cube"), &o) == MOP_OK && o->type == MOP_MESH && same_mesh(o->mesh, ref));
  mesh_free(ref);
  ref = ref_xf();
  CHECK(mop_calc(c, named(doc, "xf"), &o) == MOP_OK && same_mesh(o->mesh, ref));
  const mesh *xf_mesh = o->mesh;
  const uint32_t runs = mop_runs(c);
  CHECK(mop_calc(c, named(doc, "t"), &o) == MOP_OK && o->mesh == xf_mesh); /* a Store is what it stores: one object */
  CHECK(mop_calc(c, named(doc, "lt1"), &o2) == MOP_OK && o2->mesh == xf_mesh);
  CHECK(mop_runs(c) == runs + 2);                                          /* only the Store and the Load themselves ran */
  CHECK(mop_calc(c, named(doc, "cube"), &o) == MOP_OK && o->mesh != xf_mesh &&
        mop_runs(c) == runs + 2);                                          /* memoised, and Transform copied: nothing is released on demand */
  CHECK(mop_calc(c, named(doc, "inv"), &o) == MOP_OK);
  mesh *ref_inv = NULL;
  CHECK(mesh_clone(&ref_inv, ref) == MESH_OK && mesh_op_invert(ref_inv, 0) == MESH_OK && same_mesh(o->mesh, ref_inv));
  CHECK(same_mesh(xf_mesh, ref)); /* the input of the Invert is untouched: it has other consumers */
  const mesh *inv_mesh = o->mesh;
  CHECK(mop_calc(c, named(doc, "nop"), &o) == MOP_OK && o->mesh == inv_mesh && mop_calc(c, named(doc, "u"), &o) == MOP_OK && o->mesh == inv_mesh);
  CHECK(mop_calc(c, named(doc, "sm"), &o) == MOP_OK && o->mesh->n_clusters == 1 &&
        o->mesh->clusters[0].mtrl == named(doc, "mtl")); /* the material is the op behind the Store */
  mesh *ref_sm = NULL;
  CHECK(mesh_clone(&ref_sm, ref) == MESH_OK && mesh_op_set_material(ref_sm, 0, 0, named(doc, "mtl")) == MESH_OK && same_mesh(o->mesh, ref_sm));
  mesh *ref_add = NULL;
  CHECK(mesh_new(&ref_add) == MESH_OK && mesh_add(ref_add, ref_inv) == MESH_OK &&
        mesh_add(ref_add, ref) == MESH_OK); /* left to right: lu (the Invert) then lt3 */
  CHECK(mop_calc(c, named(doc, "add"), &o) == MOP_OK && same_mesh(o->mesh, ref_add));

  /* the BSP chain: FromMesh -> SliceAndDice -> BSPToMesh -> Multiply */
  mesh *c2 = make_cube(1, 1, 1, 1, 1, 1), *ref_b2m = NULL, *ref_mul = NULL;
  bsp *b1 = NULL, *b2 = NULL;
  CHECK(c2 && bsp_new(&b1) == BSP_OK && bsp_from_mesh(b1, c2, bsp_plane_thickness(5)) == BSP_OK && bsp_copy(&b2, b1) == BSP_OK);
  CHECK(bsp_make_random_splits(b2, 0.1f, bitsf(0x3ecccccdu), bitsf(0x3ecccccdu), 1, 200) == BSP_OK && mesh_new(&ref_b2m) == MESH_OK &&
        bsp_generate_polyhedra(b2, ref_b2m, 0.0f) == BSP_OK);
  CHECK(mesh_new(&ref_mul) == MESH_OK && mesh_op_multiply_old(ref_mul, ref_b2m, g_v3_make(1, 1, 1), g_v3_make(0, 0, 0), g_v3_make(1, 0, 0), 2, 1) == MESH_OK);
  CHECK(mop_calc(c, named(doc, "fm"), &o) == MOP_OK && o->type == MOP_BSP && o->bsp && !o->mesh);
  CHECK(mop_calc(c, named(doc, "b2m"), &o) == MOP_OK && same_mesh(o->mesh, ref_b2m) && o->mesh->n_chunks == ref_b2m->n_chunks);
  CHECK(mop_calc(c, named(doc, "mul"), &o) == MOP_OK && same_mesh(o->mesh, ref_mul) && o->mesh->n_chunks == 0); /* Multiply drops the chunks */
  mop_cache_free(c);

  /* all of them: the same results, an intermediate result is released or taken over when its last consumer has run */
  uint8_t marks[32];
  memset(marks, 1, sizeof marks);
  seen sn;
  memset(&sn, 0, sizeof sn);
  mop_env env = { seen_observe, &sn };
  c = mop_cache_new(doc, &env);
  mop_stats st;
  CHECK(mop_calc_all(c, marks, &st) == MOP_OK);
  char want[512];
  describe_mesh(want, sizeof want, ref, 0);
  CHECK(!strcmp(sn.text[named(doc, "xf")->id], want));
  describe_mesh(want, sizeof want, ref_add, 0);
  CHECK(!strcmp(sn.text[named(doc, "add")->id], want));
  describe_mesh(want, sizeof want, ref_mul, 0);
  CHECK(!strcmp(sn.text[named(doc, "mul")->id], want));
  CHECK(sn.ptr[named(doc, "cube")->id] == sn.ptr[named(doc, "xf")->id]);                /* Transform took over the cube: its only consumer */
  CHECK(sn.ptr[named(doc, "xf")->id] != sn.ptr[named(doc, "inv")->id]);                 /* the Invert copied it: the Store has three consumers */
  CHECK(sn.ptr[named(doc, "xf")->id] == sn.ptr[named(doc, "lt1")->id] && sn.ptr[named(doc, "t")->id] == sn.ptr[named(doc, "lt3")->id]);
  CHECK(mop_get(c, named(doc, "cube")) == NULL && mop_get(c, named(doc, "t")) == NULL); /* released */
  CHECK(mop_get(c, named(doc, "sm")) != NULL && mop_get(c, named(doc, "add")) != NULL && mop_get(c, named(doc, "mul")) != NULL);
  CHECK(mop_get(c, named(doc, "fm")) == NULL && mop_get(c, named(doc, "b2m")) == NULL); /* the tree and the pieces are consumed */
  CHECK(st.meshes == 3 && st.bsps == 0 && st.mesh_ops == 8 && st.bsp_ops == 2 && st.vertices > 0 && st.bytes > 0 && st.peak_bytes >= st.bytes);
  {
    const mop_obj *sm = mop_get(c, named(doc, "sm"));
    CHECK(sm && same_mesh(sm->mesh, ref_sm));
  }
  /* what is asked for after it was released is computed again */
  CHECK(mop_calc(c, named(doc, "cube"), &o) == MOP_OK && o->mesh->n_faces == 24);
  mop_release(c, named(doc, "cube"));
  CHECK(mop_get(c, named(doc, "cube")) == NULL);
  mop_cache_free(c);
  /* an operator that is not marked is not run, and what only it needs is not either */
  memset(marks, 0, sizeof marks);
  marks[named(doc, "cube")->id] = 1;
  marks[named(doc, "xf")->id] = 1;
  c = mop_cache_new(doc, NULL);
  CHECK(mop_calc_all(c, marks, &st) == MOP_OK && st.mesh_ops == 2 && st.meshes == 1 && mop_get(c, named(doc, "xf")) && !mop_get(c, named(doc, "inv")));
  mop_cache_free(c);

  mesh_free(ref);
  mesh_free(ref_inv);
  mesh_free(ref_sm);
  mesh_free(ref_add);
  mesh_free(ref_b2m);
  mesh_free(ref_mul);
  mesh_free(c2);
  bsp_free(b1);
  bsp_free(b2);
  wz4_free(doc);

  /* the failures say which op and why, and leave the cache usable */
  {
    static const uint32_t w_c1[6] = { 1, 1, 1, 0x3f800000u, 0x3f800000u, 0x3f800000u };
    const sw_placed bad[] = {
      { 0, 0, 1, 1, 0, 0, { .name = "c", .cls = "Cube", .type = "Wz4Mesh", .nwords = 6, .words = w_c1 } },
      { 0,
        1,
        1,
        1,
        0,
        0,
        { .name = "nomtl", .cls = "SetMaterial", .type = "Wz4Mesh", .nwords = 2, .words = w_sm, .nlinks = 2, .links = { { "", 0, NULL }, { "", 2, NULL } } } },
      { 3, 0, 1, 1, 0, 0, { .name = "disc", .cls = "Disc", .type = "Wz4Mesh", .nwords = 0 } },
      { 6, 0, 1, 1, 0, 0, { .name = "", .cls = "Load", .type = "AnyType", .nlinks = 1, .links = { { "loop", 1, NULL } } } },
      { 6, 1, 1, 1, 0, 0, { .name = "loop", .cls = "Store", .type = "AnyType", LINK0 } },
      { 9, 0, 1, 1, 0, 0, { .name = "c5", .cls = "Cube", .type = "Wz4Mesh", .nwords = 6, .words = w_c1 } },
      { 9, 1, 1, 1, 0, 0, { .name = "wrong", .cls = "BSPToMesh", .type = "Wz4Mesh", .nwords = 1, .words = w_b2m, LINK0 } },
      { 12, 0, 1, 1, 0, 0, { .name = "lonely", .cls = "Transform", .type = "Wz4Mesh", .nwords = 10, .words = w_xf, LINK0 } },
      { 15,
        0,
        1,
        1,
        0,
        0,
        { .name = "hugecube",
          .cls = "Cube",
          .type = "Wz4Mesh",
          .nwords = 6,
          .words = (const uint32_t[]){ 4096, 4096, 4096, 0x3f800000u, 0x3f800000u, 0x3f800000u } } },
      { 18,
        0,
        1,
        1,
        0,
        0,
        { .name = "mm",
          .cls = "Multiply",
          .type = "Wz4Mesh",
          .nwords = 11,
          .words = (const uint32_t[]){ 0x3f800000u, 0x3f800000u, 0x3f800000u, 0, 0, 0, 0, 0, 0, 0, 0 },
          LINK0 } },
    };
    const sw_page bpg = { "p", 0, (int)(sizeof bad / sizeof bad[0]), bad };
    const sw_doc bspec = { 0, 0, 1, &bpg, 0, 0, 0, 0, NULL, 0 };
    wz4_doc *bd = load_spec(&bspec, &wr);
    CHECK(wr == WZ4_OK && bd);
    if (bd) {
      c = mop_cache_new(bd, NULL);
      CHECK(mop_calc(c, named(bd, "nomtl"), &o) == MOP_ERR_FORMAT && o == NULL && strstr(mop_error(c), "SetMaterial") &&
            strstr(mop_error(c), "required input"));
      CHECK(mop_calc(c, named(bd, "disc"), &o) == MOP_ERR_UNSUPPORTED && strstr(mop_error(c), "Disc"));
      CHECK(mop_calc(c, bd->pages[0].ops[3], &o) == MOP_ERR_FORMAT && strstr(mop_error(c), "cyclic"));
      CHECK(mop_calc(c, named(bd, "wrong"), &o) == MOP_ERR_FORMAT && strstr(mop_error(c), "not a BSP tree"));
      CHECK(mop_calc(c, named(bd, "lonely"), &o) == MOP_ERR_FORMAT && strstr(mop_error(c), "required input"));
      CHECK(mop_calc(c, named(bd, "hugecube"), &o) == MOP_ERR_LIMIT);
      CHECK(mop_calc(c, named(bd, "mm"), &o) == MOP_ERR_FORMAT || mop_calc(c, named(bd, "mm"), &o) == MOP_ERR_LIMIT); /* nothing above it */
      CHECK(mop_calc(c, NULL, &o) == MOP_ERR_ARGUMENT && mop_calc(NULL, named(bd, "c"), &o) == MOP_ERR_ARGUMENT &&
            mop_calc(c, named(bd, "c"), NULL) == MOP_ERR_ARGUMENT);
      CHECK(mop_calc(c, named(bd, "c"), &o) == MOP_OK && o->mesh->n_faces == 6); /* still there */
      CHECK(!strcmp(mop_error(NULL), "") && mop_runs(NULL) == 0 && mop_get(NULL, NULL) == NULL);
      uint8_t all[32];
      memset(all, 1, sizeof all);
      CHECK(mop_calc_all(c, all, NULL) != MOP_OK && mop_calc_all(NULL, all, NULL) == MOP_ERR_ARGUMENT && mop_calc_all(c, NULL, NULL) == MOP_ERR_ARGUMENT);
      mop_release(NULL, NULL);
      mop_release(c, NULL);
      mop_cache_free(c);
      mop_cache_free(NULL);
      wz4_free(bd);
    }
    CHECK(mop_cache_new(NULL, NULL) == NULL);
  }
  return failures;
}

/* three pages of wiring that the first document does not have: a result a render operator also needs is kept and copied; a result two operators
   modify is made once; a producer that comes after its consumers in the file is not made again; an Add takes a declared and a vararg input and
   copes with none. (An input listed twice cannot be wired: a stored link choice is honoured only for "both" and "choose" inputs.) */
static wz4_doc *load_fan_doc(wz4_result *wr)
{
  static const uint32_t w_c[6] = { 1, 1, 1, 0x3f800000u, 0x3f800000u, 0x3f800000u };
  static const uint32_t w_one[1] = { 0 };
  static const uint32_t w_t[10] = { 0x3f800000u, 0x3f800000u, 0x3f800000u, 0, 0, 0, 0x3f800000u, 0, 0, 0 };
  /* page 0: x1 and x2 modify the cube, bk (not a mesh operator of this layer) only reads it, so the cube is kept; the cube comes last in the file */
  const sw_placed p0[] = {
    { 0, 1, 1, 1, 0, 0, { .name = "x1", .cls = "Transform", .type = "Wz4Mesh", .nwords = 10, .words = w_t, LINK0 } },
    { 1, 1, 1, 1, 0, 0, { .name = "x2", .cls = "Invert", .type = "Wz4Mesh", .nwords = 1, .words = w_one, LINK0 } },
    { 2, 1, 1, 1, 0, 0, { .name = "bk", .cls = "BakeAnim", .type = "Wz4Mesh", .nwords = 1, .words = w_one, LINK0 } },
    { 0, 0, 3, 1, 0, 0, { .name = "c", .cls = "Cube", .type = "Wz4Mesh", .nwords = 6, .words = w_c } },
  };
  /* page 1: the same without bk: nothing else needs the cube */
  const sw_placed p1[] = {
    { 0, 1, 1, 1, 0, 0, { .name = "y1", .cls = "Transform", .type = "Wz4Mesh", .nwords = 10, .words = w_t, LINK0 } },
    { 1, 1, 1, 1, 0, 0, { .name = "y2", .cls = "Invert", .type = "Wz4Mesh", .nwords = 1, .words = w_one, LINK0 } },
    { 0, 0, 2, 1, 0, 0, { .name = "c2", .cls = "Cube", .type = "Wz4Mesh", .nwords = 6, .words = w_c } },
  };
  /* page 2: an Add of two cubes side by side (the declared input and a vararg), and an Add with nothing connected (the optional input is empty) */
  const sw_placed p2[] = {
    { 0, 0, 1, 1, 0, 0, { .name = "c3", .cls = "Cube", .type = "Wz4Mesh", .nwords = 6, .words = w_c } },
    { 1, 0, 1, 1, 0, 0, { .name = "c4", .cls = "Cube", .type = "Wz4Mesh", .nwords = 6, .words = w_c } },
    { 0, 1, 2, 1, 0, 0, { .name = "ad", .cls = "Add", .type = "Wz4Mesh", .nlinks = 1, .links = { { "", 0, NULL } } } },
    { 9, 9, 1, 1, 0, 0, { .name = "ad2", .cls = "Add", .type = "Wz4Mesh", .nlinks = 1, .links = { { "", 0, NULL } } } },
  };
  const sw_page pgs[3] = { { "p0", 0, 4, p0 }, { "p1", 0, 3, p1 }, { "p2", 0, 4, p2 } };
  const sw_doc spec = { 0, 0, 3, pgs, 0, 0, 0, 0, NULL, 0 };
  return load_spec(&spec, wr);
}

static int check_fan_wiring(void)
{
  int failures = 0;
  wz4_result wr;
  wz4_doc *doc = load_fan_doc(&wr);
  CHECK(wr == WZ4_OK && doc);
  if (!doc) return failures + 1;
  uint8_t marks[32];
  memset(marks, 1, sizeof marks);
  seen sn;
  memset(&sn, 0, sizeof sn);
  mop_env env = { seen_observe, &sn };
  mop_cache *c = mop_cache_new(doc, &env);
  mop_stats st;
  CHECK(c && mop_calc_all(c, marks, &st) == MOP_OK);
  mesh *cube = make_cube(1, 1, 1, 1, 1, 1), *t1 = make_cube(1, 1, 1, 1, 1, 1), *t2 = make_cube(1, 1, 1, 1, 1, 1);
  CHECK(cube && t1 && t2);
  if (cube && t1 && t2) {
    mesh_op_transform(t1, g_v3_make(1, 1, 1), g_v3_make(0, 0, 0), g_v3_make(1, 0, 0), 0);
    mesh_op_invert(t2, 0);
    /* page 0: the cube is kept, untouched, and both modifiers worked on copies */
    const mop_obj *kept = mop_get(c, named(doc, "c"));
    CHECK(kept && same_mesh(kept->mesh, cube));
    CHECK(same_mesh(mop_get(c, named(doc, "x1"))->mesh, t1) && same_mesh(mop_get(c, named(doc, "x2"))->mesh, t2));
    /* page 1: not kept, made once although both consumers need it and it comes after them in the file */
    CHECK(mop_get(c, named(doc, "c2")) == NULL && same_mesh(mop_get(c, named(doc, "y1"))->mesh, t1) && same_mesh(mop_get(c, named(doc, "y2"))->mesh, t2));
    /* page 2: two cubes added, and an Add of nothing; the two cubes are used up */
    mesh *two = NULL, *one = NULL;
    CHECK(mesh_new(&two) == MESH_OK && mesh_add(two, cube) == MESH_OK && mesh_add(two, cube) == MESH_OK && mesh_new(&one) == MESH_OK);
    CHECK(same_mesh(mop_get(c, named(doc, "ad"))->mesh, two) && two->n_faces == 12);
    CHECK(same_mesh(mop_get(c, named(doc, "ad2"))->mesh, one) && one->n_faces == 0 && one->n_clusters == 0);
    CHECK(mop_get(c, named(doc, "c3")) == NULL && mop_get(c, named(doc, "c4")) == NULL);
    mesh_free(two);
    mesh_free(one);
    /* kept results are trimmed: no more than an eighth (and a small block) is unused */
    const mesh *kt = mop_get(c, named(doc, "ad"))->mesh;
    CHECK(kt->cap_vertices - kt->n_vertices <= kt->n_vertices / 8 + 16 && kt->cap_faces - kt->n_faces <= kt->n_faces / 8 + 16);
  }
  CHECK(st.mesh_ops == 10 && st.meshes == 7 && st.bsps == 0); /* run: c x1 x2 | c2 y1 y2 | c3 c4 ad ad2; kept: c x1 x2 y1 y2 ad ad2 */
  mesh_free(cube);
  mesh_free(t1);
  mesh_free(t2);
  mop_cache_free(c);
  wz4_free(doc);
  return failures;
}

/* ================================================================================================================================
   5. an allocation that fails at every point
   ================================================================================================================================ */

/* every library call in a row; returns 0 when everything worked, else the step that failed. Whatever it made is freed. */
static int pipeline(uint32_t seed)
{
  mesh *a = NULL, *b = NULL, *c = NULL;
  bsp *t = NULL, *u = NULL;
  int step = 0;
  if (mesh_new(&a) != MESH_OK) {
    step = 1;
    goto done;
  }
  if (mesh_op_cube(a, 2, 1, 2, g_v3_make(2, 1, 2)) != MESH_OK) {
    step = 2;
    goto done;
  }
  if (mesh_op_transform(a, g_v3_make(1, 1, 1), g_v3_make(0, 0, 0.1f), g_v3_make(1, 0, 0), 0) != MESH_OK) {
    step = 3;
    goto done;
  }
  if (mesh_new(&b) != MESH_OK) {
    step = 4;
    goto done;
  }
  if (mesh_op_multiply_old(b, a, g_v3_make(1, 1, 1), g_v3_make(0, 0, 0), g_v3_make(3, 0, 0), 3, 1) != MESH_OK) {
    step = 5;
    goto done;
  }
  if (mesh_add(b, a) != MESH_OK) {
    step = 6;
    goto done;
  }
  if (mesh_op_set_material(b, 0, 0, &fake_mtrl[0]) != MESH_OK) {
    step = 7;
    goto done;
  }
  for (uint32_t i = 0; i < b->n_faces; i++) b->faces[i].select = (uint8_t)(i & 1);
  if (mesh_op_set_material(b, 2, 0, &fake_mtrl[1]) != MESH_OK) {
    step = 8;
    goto done;
  }
  if (mesh_op_transform_ex(b, g_v3_make(1, 1, 1), g_v3_make(0, 0, 0), g_v3_make(0, 1, 0), 0x33, 0) != MESH_OK) {
    step = 9;
    goto done;
  }
  if (bsp_new(&t) != BSP_OK) {
    step = 10;
    goto done;
  }
  if (bsp_from_mesh(t, a, bsp_plane_thickness(3)) != BSP_OK) {
    step = 11;
    goto done;
  }
  if (bsp_copy(&u, t) != BSP_OK) {
    step = 12;
    goto done;
  }
  if (bsp_make_random_splits(u, 0.2f, 0.05f, 0.5f, (int32_t)seed, 40) != BSP_OK) {
    step = 13;
    goto done;
  }
  if (mesh_new(&c) != MESH_OK) {
    step = 14;
    goto done;
  }
  if (bsp_generate_polyhedra(u, c, 0.1f) != BSP_OK) {
    step = 15;
    goto done;
  }
  if (mesh_op_set_material(c, 0, 0, &fake_mtrl[2]) != MESH_OK) {
    step = 16;
    goto done;
  }
  if (!mesh_check(c)) step = 17;
done:
  mesh_free(a);
  mesh_free(b);
  mesh_free(c);
  bsp_free(t);
  bsp_free(u);
  return step;
}

static int check_allocation_failures(void)
{
  int failures = 0;
  /* the library: one run counts the allocations, then each one fails in turn */
  alloc_count = 0;
  alloc_fail_at = 0x7fffffffL;
  CHECK(pipeline(1) == 0);
  const long total = alloc_count;
  CHECK(alloc_live == 0 && total > 200);
  long failed = 0, survived = 0;
  for (long k = 0; k < total; k++) {
    alloc_count = 0;
    alloc_fail_at = k;
    const int step = pipeline(1);
    alloc_fail_at = -1;
    if (step)
      failed++;
    else
      survived++; /* only the best-effort allocations (mesh_trim) may fail unnoticed */
    if (alloc_live != 0) {
      printf("allocation %ld of %ld failed: %ld blocks left (step %d)\n", k, total, alloc_live, step);
      failures++;
      alloc_live = 0;
    }
  }
  printf("allocation failures in the library: %ld allocations, %ld runs failed cleanly, %ld unnoticed (trims)\n", total, failed, survived);
  CHECK(failed * 10 > total * 9);

  /* the operator layer on a document of our own: the cache, the results, the observer path */
  wz4_result wr;
  wz4_doc *doc = load_layer_doc(&wr);
  CHECK(wr == WZ4_OK && doc);
  if (!doc) return failures + 1;
  const long live0 = alloc_live;
  uint8_t marks[32];
  memset(marks, 1, sizeof marks);
  alloc_count = 0;
  alloc_fail_at = 0x7fffffffL;
  {
    mop_cache *c = mop_cache_new(doc, NULL);
    CHECK(c && mop_calc_all(c, marks, NULL) == MOP_OK);
    mop_cache_free(c);
  }
  const long total2 = alloc_count;
  alloc_fail_at = -1;
  CHECK(alloc_live == live0 && total2 > 100);
  long failed2 = 0;
  for (long k = 0; k < total2; k++) {
    alloc_count = 0;
    alloc_fail_at = k;
    mop_cache *c = mop_cache_new(doc, NULL);
    const mop_result r = c ? mop_calc_all(c, marks, NULL) : MOP_ERR_OUT_OF_MEMORY;
    mop_cache_free(c);
    alloc_fail_at = -1;
    if (r != MOP_OK) {
      failed2++;
      CHECK(r == MOP_ERR_OUT_OF_MEMORY);
    }
    if (alloc_live != live0) {
      printf("allocation %ld of %ld failed in the operator layer: %ld blocks left\n", k, total2, alloc_live - live0);
      failures++;
      alloc_live = live0;
    }
  }
  printf("allocation failures in the operator layer: %ld allocations, %ld runs failed cleanly\n", total2, failed2);
  CHECK(failed2 * 10 > total2 * 9);
  /* the same on demand: a result is either there or the failure is reported, and the cache is usable afterwards */
  {
    mop_cache *c = mop_cache_new(doc, NULL);
    const wz4_op *add = named(doc, "add");
    CHECK(c != NULL);
    for (long k = 0; c && k < 400; k++) {
      alloc_count = 0;
      alloc_fail_at = k;
      const mop_obj *o = NULL;
      const mop_result r = mop_calc(c, add, &o);
      alloc_fail_at = -1;
      CHECK((r == MOP_OK && o) || (r == MOP_ERR_OUT_OF_MEMORY && !o));
    }
    const mop_obj *o = NULL;
    CHECK(mop_calc(c, add, &o) == MOP_OK && o->mesh->n_faces > 0);
    mop_cache_free(c);
  }
  CHECK(alloc_live == live0);
  wz4_free(doc);
  alloc_count = 0;
  CHECK(alloc_live == 0);
  return failures;
}

/* ================================================================================================================================
   6. random programs: whatever the parameters, the meshes stay well formed and the result is a function of the seed
   ================================================================================================================================ */

static float fuzz_float(void)
{
  switch (rnd() % 12) {
  case 0: return 0.0f;
  case 1: return 1.0f;
  case 2: return -1.0f;
  case 3: return 1e-6f;
  case 4: return 1e6f;
  case 5: return -rnd_float(0.1f, 3);
  default: return rnd_float(-3, 3);
  }
}

static uint32_t fuzz_program(uint32_t seed, int *failures_out)
{
  int failures = 0;
  rng_state = seed * 2654435761u + 12345u;
  mesh *m = NULL;
  CHECK(mesh_new(&m) == MESH_OK);
  if (rnd() & 1)
    CHECK(mesh_op_cube(m, 1 + (int)(rnd() % 4), 1 + (int)(rnd() % 4), 1 + (int)(rnd() % 4), g_v3_make(fuzz_float(), fuzz_float(), fuzz_float())) == MESH_OK);
  else
    CHECK(mesh_op_grid(m, 1 + (int)(rnd() % 8), 1 + (int)(rnd() % 8), (int)(rnd() % 4), fuzz_float()) == MESH_OK);
  mesh *saved = NULL;
  const int steps = 1 + (int)(rnd() % 8);
  for (int i = 0; i < steps && m; i++) {
    const g_v3 sc = g_v3_make(fuzz_float(), fuzz_float(), fuzz_float()), ro = g_v3_make(fuzz_float(), fuzz_float(), fuzz_float()),
               tr = g_v3_make(fuzz_float(), fuzz_float(), fuzz_float());
    mesh_result r = MESH_OK;
    switch (rnd() % 8) {
    case 0: r = mesh_op_transform(m, sc, ro, tr, (int)(rnd() % 5)); break;
    case 1: r = mesh_op_transform_ex(m, sc, ro, tr, (int)((rnd() % 5) | ((rnd() % 5) << 4)), (int)(rnd() % 8)); break;
    case 2: r = mesh_op_invert(m, (int)(rnd() % 5)); break;
    case 3: r = mesh_op_set_material(m, (int)(rnd() % 6), (int)(rnd() % 4), &fake_mtrl[rnd() % 3]); break;
    case 4:
      for (uint32_t k = 0; k < m->n_vertices; k++) m->vertices[k].select = (float)(rnd() % 5) * 0.25f;
      for (uint32_t k = 0; k < m->n_faces; k++) m->faces[k].select = (uint8_t)(rnd() % 4 ? rnd() % 3 : 255);
      break;
    case 5: {
      mesh *o = NULL;
      r = mesh_new(&o);
      if (r == MESH_OK) r = mesh_op_multiply_old(o, m, sc, ro, tr, 1 + (int)(rnd() % 4), (int)(rnd() % 2));
      mesh_free(m);
      m = o;
      break;
    }
    case 6:
      mesh_free(saved);
      saved = NULL;
      r = mesh_clone(&saved, m);
      break;
    default:
      if (saved) r = mesh_add(m, saved);
      break;
    }
    CHECK(r == MESH_OK || r == MESH_ERR_LIMIT);
    CHECK(m && mesh_check(m));
    if (!m || (m->n_faces + 0u) > 400000u) break;
  }
  uint32_t h = 2166136261u;
  if (m) {
    h = fnv_bytes(h, &m->n_faces, 4);
    h ^= hash_vertices(m);
    h = h * 16777619u ^ hash_faces(m);
    /* a BSP of a small mesh: the tree, the slicing and the pieces never leave a mesh that is not well formed */
    if (m->n_faces && m->n_faces <= 64 && (rnd() % 3) == 0) {
      bsp *b = NULL;
      CHECK(bsp_new(&b) == BSP_OK);
      if (b && bsp_from_mesh(b, m, bsp_plane_thickness((int)(rnd() % 7))) == BSP_OK) {
        bsp *b2 = NULL;
        CHECK(bsp_copy(&b2, b) == BSP_OK);
        if (b2 && bsp_make_random_splits(b2, fuzz_float(), 0.0f, rnd_float(0.1f, 2), (int32_t)(rnd() % 16), 1 + (int32_t)(rnd() % 200)) == BSP_OK) {
          mesh *p = NULL;
          CHECK(mesh_new(&p) == MESH_OK);
          if (p && bsp_generate_polyhedra(b2, p, fuzz_float()) == BSP_OK) {
            CHECK(mesh_check(p));
            h = h * 16777619u ^ hash_vertices(p);
          }
          mesh_free(p);
        }
        bsp_free(b2);
      }
      bsp_free(b);
    }
  }
  mesh_free(saved);
  mesh_free(m);
  *failures_out += failures;
  return h;
}

static int check_fuzz(int iterations)
{
  int failures = 0;
  const long live = alloc_live;
  for (int i = 0; i < iterations; i++) {
    const uint32_t seed = (uint32_t)i + 1u;
    const uint32_t h1 = fuzz_program(seed, &failures);
    const uint32_t h2 = fuzz_program(seed, &failures);
    if (h1 != h2) {
      printf("seed %u: two runs differ (%08x, %08x)\n", seed, h1, h2);
      failures++;
    }
    if (alloc_live != live) {
      printf("seed %u: %ld blocks left\n", seed, alloc_live - live);
      failures++;
      alloc_live = live;
    }
    if (failures > 8) break;
  }
  printf("fuzz: %d random programs, each run twice\n", iterations);
  return failures;
}

int suite_mesh(int argc, char **argv)
{
  if (argc < 3) {
    printf("usage: mesh <assets dir> <data dir>\n");
    return 2;
  }
  int failures = 0;
  failures += check_cases(argv[2]);
  failures += check_document(argv[1], argv[2]);
  failures += check_geometry();
  failures += check_hostile();
  failures += check_bsp_properties();
  failures += check_bsp_helpers();
  failures += check_clusters_and_mirror();
  failures += check_operator_layer();
  failures += check_fan_wiring();
  failures += check_allocation_failures();
  {
    const char *env = getenv("CUBE_FUZZ_ITERATIONS");
    failures += check_fuzz(env && atoi(env) > 0 ? atoi(env) : 2000);
  }
  if (failures) printf("%d check(s) failed\n", failures);
  return failures ? 1 : 0;
}
