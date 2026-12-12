/* frame.h with geom.h's viewport, frustum and matrix additions, mesh_cluster_bounds, script_protect_global and the spline builders
 * (argv[1] = assets/, argv[2] = tests/data/).
 *
 * What is the truth and where it comes from:
 *  - tests/data/oracle_frames.txt: the ORIGINAL render nodes (tools/oracle -frames) ran the 394 times of frame_times.txt the way wz4player shows a
 *    frame, with recording hooks instead of drawing. The suite builds the graph from the pak, runs the same times, records the same events with the
 *    same hashes and compares every line: the order of the scripts, their parameters, every camera, the light environments, the model matrices,
 *    the meshes (and which of their clusters the frustum keeps), the 2D layers and the effects;
 *  - properties that need no oracle: the projection of a known cube, the frustum, the clip logic, wiring, hostile documents, an allocation that
 *    fails at every point, random documents.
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
#define MESH_MALLOC(n)   t_malloc(n)
#define MESH_FREE(p)     t_free(p)
#define BSP_MALLOC(n)    t_malloc(n)
#define BSP_FREE(p)      t_free(p)
#define MOP_MALLOC(n)    t_malloc(n)
#define MOP_FREE(p)      t_free(p)
#define BMP_MALLOC(n)    t_malloc(n)
#define BMP_FREE(p)      t_free(p)
#define BOP_MALLOC(n)    t_malloc(n)
#define BOP_FREE(p)      t_free(p)
#define WZ4_MALLOC(n)    t_malloc(n)
#define WZ4_FREE(p)      t_free(p)
#define SCRIPT_MALLOC(n) t_malloc(n)
#define SCRIPT_FREE(p)   t_free(p)
#define FRAME_MALLOC(n)  t_malloc(n)
#define FRAME_FREE(p)    t_free(p)

#define CCA_IMPLEMENTATION
#include <cube/core/cca.h>
#define PAK_IMPLEMENTATION
#include <cube/core/pak.h>
#define GFXMATH_IMPLEMENTATION
#include <cube/core/gfxmath.h>
#define GEOM_IMPLEMENTATION
#include <cube/core/geom.h>
#define SCRIPT_IMPLEMENTATION
#include <cube/core/script.h>
#define MESH_IMPLEMENTATION
#include <cube/core/mesh.h>
#define BSP_IMPLEMENTATION
#include <cube/core/bsp.h>
#define BITMAP_IMPLEMENTATION
#include <cube/core/bitmap.h>
#define WZ4_IMPLEMENTATION
#include <cube/core/wz4.h>
#define MESH_OPS_IMPLEMENTATION
#include <cube/core/mesh_ops.h>
#define BITMAP_OPS_IMPLEMENTATION
#include <cube/core/bitmap_ops.h>
#define FRAME_IMPLEMENTATION
#include <cube/core/frame.h>

#include "support/suite.h"
#include "support/wz4_writer.h"

/* ---- helpers ---- */

static float bitsf(uint32_t u)
{
  float f;
  memcpy(&f, &u, 4);
  return f;
}
static uint32_t fbits(float f)
{
  uint32_t u;
  memcpy(&u, &f, 4);
  return u;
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

/* FNV-1a over 32-bit words, as tools/oracle/oracle_frames.inc does it */
typedef struct fh {
  uint32_t h;
  int n;
} fh;
static void fh_reset(fh *x)
{
  x->h = 2166136261u;
  x->n = 0;
}
static void fh_w(fh *x, uint32_t w)
{
  for (int i = 0; i < 4; i++) {
    x->h ^= (w >> (8 * i)) & 255;
    x->h *= 16777619u;
  }
}
static void fh_f(fh *x, float f) { fh_w(x, fbits(f)); }
static uint32_t hash_words(const uint32_t *w, int n)
{
  fh x;
  fh_reset(&x);
  for (int i = 0; i < n; i++) fh_w(&x, w[i]);
  return x.h;
}

static uint32_t fnv_bytes(uint32_t h, const void *p, size_t n)
{
  const unsigned char *c = (const unsigned char *)p;
  for (size_t i = 0; i < n; i++) {
    h ^= c[i];
    h *= 16777619u;
  }
  return h;
}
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

/* sMatrix34CM as the original keeps it: the rows x y z of (i.x j.x k.x l.x) ... */
static void cm_words(const g_m34 *m, uint32_t *w)
{
  const float f[12] = { m->i.x, m->j.x, m->k.x, m->l.x, m->i.y, m->j.y, m->k.y, m->l.y, m->i.z, m->j.z, m->k.z, m->l.z };
  for (int i = 0; i < 12; i++) w[i] = fbits(f[i]);
}

/* ---- the pak and the document ---- */

typedef struct pakfile {
  uint8_t *file;
  size_t size;
  pak p;
  int open;
  uint8_t *held;
} pakfile;

static int pak_loader(void *user, const char *name, const uint8_t **data, size_t *size)
{
  pakfile *pf = (pakfile *)user;
  const char *base = name;
  for (const char *c = name; *c; c++)
    if (*c == '/' || *c == '\\') base = c + 1;
  const pak_entry *e = pak_find(&pf->p, base);
  if (!e) return 1;
  free(pf->held);
  pf->held = NULL;
  size_t n = 0;
  cca_result detail;
  if (pak_load(&pf->p, e, &pf->held, &n, &detail) != PAK_OK) return 2;
  *data = pf->held;
  *size = n;
  return 0;
}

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
  free(pf->held);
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

/* what the graph asks of the layers below: the meshes the mesh operators kept, the sizes of the textures the bitmap operators made */
typedef struct source_state {
  mop_cache *meshes;
  bop_cache *bitmaps;
} source_state;

static const mesh *source_mesh(void *user, const wz4_op *op)
{
  const mop_obj *o = mop_get(((source_state *)user)->meshes, op);
  if (!o && getenv("FRAME_DEBUG")) printf("no mesh for %d.%d %s (%s) id=%u\n", op->page, op->index, op->class_name, op->type_name, op->id);
  return o ? o->mesh : NULL;
}
static int source_texture(void *user, const wz4_op *op, int32_t *w, int32_t *h)
{
  const bmp_texture *t = NULL;
  if (bop_calc_texture(((source_state *)user)->bitmaps, op, &t) != BMP_OK || !t) return 1;
  *w = t->xsize;
  *h = t->ysize;
  return 0;
}

/* ================================================================================================================================
   1. the original's fixture
   ================================================================================================================================ */

typedef struct mesh_id {
  const mesh *m;
  uint32_t v, f;
} mesh_id;

typedef struct recorder {
  char *text;
  size_t n, cap;
  fh sim, par, mat, prep, pass;
  int ctl;
  const char *pass_name;
  mesh_id ids[64];
  int n_ids;
} recorder;

static void rec_printf(recorder *r, const char *fmt, ...)
{
  char line[512];
  va_list ap;
  va_start(ap, fmt);
  const int n = vsnprintf(line, sizeof line, fmt, ap);
  va_end(ap);
  if (n < 0) return;
  if (r->n + (size_t)n + 1 > r->cap) {
    r->cap = (r->n + (size_t)n + 1) * 2 + 4096;
    r->text = (char *)realloc(r->text, r->cap);
  }
  memcpy(r->text + r->n, line, (size_t)n);
  r->n += (size_t)n;
  r->text[r->n] = 0;
}

static mesh_id *rec_mesh(recorder *r, const mesh *m)
{
  for (int i = 0; i < r->n_ids; i++)
    if (r->ids[i].m == m) return &r->ids[i];
  if (r->n_ids == 64) return &r->ids[63];
  mesh_id *id = &r->ids[r->n_ids++];
  id->m = m;
  id->v = hash_vertices(m);
  id->f = hash_faces(m);
  return id;
}

static int node_has_para(const frame_node *n) { return n->para != NULL && n->n_words > 0; }

static void rec_sim_calc(void *u, const frame_node *n)
{
  recorder *r = (recorder *)u;
  fh_w(&r->sim, n->id);
  r->sim.n++;
}
static void rec_sim_childs(void *u, const frame_node *n)
{
  recorder *r = (recorder *)u;
  fh_w(&r->par, n->id);
  r->par.n++;
  if (node_has_para(n)) {
    fh_w(&r->par, hash_words(n->para, (int)n->n_words));
    fh_w(&r->par, n->n_words);
  } else {
    fh_w(&r->par, 0);
  }
}

static void env_words(const frame_lightenv *e, uint32_t *out, int *count)
{
  int n = 0;
#define F(x) out[n++] = fbits(x)
#define V3(v) \
  {           \
    F((v).x); \
    F((v).y); \
    F((v).z); \
  }
#define V4(v) \
  {           \
    F((v).x); \
    F((v).y); \
    F((v).z); \
    F((v).w); \
  }
#define I(x) out[n++] = (uint32_t)(x)
  F(e->fog_add);
  F(e->fog_mul);
  F(e->fog_density);
  V3(e->fog_color);
  F(e->ground_fog_add);
  F(e->ground_fog_mul);
  F(e->ground_fog_density);
  V3(e->ground_fog_color);
  V4(e->ws_ground_fog_plane);
  for (int i = 0; i < 4; i++) V4(e->clip[i]);
  V3(e->ambient);
  for (int i = 0; i < FRAME_LIGHTS; i++) {
    const frame_light *l = &e->lights[i];
    V3(l->col_front);
    V3(l->col_middle);
    V3(l->col_back);
    V3(l->ws_pos);
    V3(l->ws_dir);
    F(l->range);
    F(l->inner);
    F(l->outer);
    F(l->falloff);
    I(l->sm_size);
    F(l->sm_base_bias);
    F(l->sm_filter);
    F(l->sm_slope_bias);
    I(l->mode);
    V3(l->ws_pos_);
    V3(l->ws_dir_);
  }
  V3(e->limit_shadow_center);
  V3(e->limit_shadow_radius);
  I(e->features);
  I(e->dir_light);
  I(e->point_light);
  I(e->spot_light);
  I(e->shadow);
  I(e->shadow_ord);
  I(e->shadow_rand);
  I(e->spot_inner);
  I(e->spot_falloff);
  I(e->limit_shadow);
  I(e->limit_shadow_flags);
  for (int i = 0; i < 8; i++) V3(e->color[i]);
  for (int i = 0; i < 8; i++) V4(e->vector[i]);
  for (int i = 0; i < 4; i++) {
    cm_words(&e->matrix[i], out + n);
    n += 12;
  }
#undef F
#undef V3
#undef V4
#undef I
  *count = n;
}

static uint32_t envs_hash(const frame_lightenv *envs)
{
  uint32_t w[FRAME_LIGHTENVS];
  for (int i = 0; i < FRAME_LIGHTENVS; i++) {
    uint32_t tmp[800];
    int c;
    env_words(&envs[i], tmp, &c);
    w[i] = hash_words(tmp, c);
  }
  return hash_words(w, FRAME_LIGHTENVS);
}

static int view_words(const g_viewport *v, uint32_t *w)
{
  int n = 0;
  const float cam[12] = { v->camera.i.x, v->camera.i.y, v->camera.i.z, v->camera.j.x, v->camera.j.y, v->camera.j.z,
                          v->camera.k.x, v->camera.k.y, v->camera.k.z, v->camera.l.x, v->camera.l.y, v->camera.l.z };
  for (int i = 0; i < 12; i++) w[n++] = fbits(cam[i]);
  const float f[8] = { v->clip_near, v->clip_far, v->zoom_x, v->zoom_y, 0.5f, 0.5f, v->target_aspect, v->depth_offset };
  for (int i = 0; i < 8; i++) w[n++] = fbits(f[i]);
  w[n++] = (uint32_t)v->orthogonal;
  w[n++] = (uint32_t)v->target_size_x;
  w[n++] = (uint32_t)v->target_size_y;
  for (int i = 0; i < 4; i++) w[n++] = (uint32_t)v->target[i];
  const g_v4 *rows[4] = { &v->model_screen.i, &v->model_screen.j, &v->model_screen.k, &v->model_screen.l };
  for (int i = 0; i < 4; i++) {
    w[n++] = fbits(rows[i]->x);
    w[n++] = fbits(rows[i]->y);
    w[n++] = fbits(rows[i]->z);
    w[n++] = fbits(rows[i]->w);
  }
  return n;
}

/* the matrices every node got, in tree order (a node reached twice once) */
static void mat_walk(const frame_node *n, const frame_node **seen, int *n_seen, fh *h, int *count)
{
  for (int i = 0; i < *n_seen; i++)
    if (seen[i] == n) return;
  if (*n_seen < 4096) seen[(*n_seen)++] = n;
  if (n->n_matrices) {
    uint32_t *w = (uint32_t *)malloc(sizeof(uint32_t) * 12 * (size_t)n->n_matrices);
    for (int i = 0; i < n->n_matrices; i++) cm_words(&n->matrices[i], w + 12 * i);
    fh_w(h, n->id);
    fh_w(h, (uint32_t)n->n_matrices);
    fh_w(h, hash_words(w, 12 * n->n_matrices));
    (*count)++;
    free(w);
  }
  for (int i = 0; i < n->n_childs; i++) mat_walk(n->childs[i], seen, n_seen, h, count);
}

static void rec_control(void *u, const frame_control *c)
{
  recorder *r = (recorder *)u;
  uint32_t w[64];
  const int nw = view_words(c->view, w);
  rec_printf(r, "ctl %d z=%d clr=%x col=%08x rf=%x view=%08x env=%08x\n", r->ctl, c->zonly, c->clear_flags, c->clear_color, c->render_flags, hash_words(w, nw),
             envs_hash(c->envs));
  const frame_node *seen[4096];
  int n_seen = 0, count = 0;
  fh h;
  fh_reset(&h);
  mat_walk(c->root, seen, &n_seen, &h, &count);
  rec_printf(r, "mat %d %08x\n", count, h.h);
  fh_reset(&r->prep);
  r->pass_name = NULL;
}

static void rec_prepare_mesh(void *u, const frame_node *n)
{
  recorder *r = (recorder *)u;
  mesh_id *id = rec_mesh(r, n->mesh);
  uint32_t *w = (uint32_t *)malloc(sizeof(uint32_t) * 12 * (size_t)(n->n_matrices ? n->n_matrices : 1));
  for (int i = 0; i < n->n_matrices; i++) cm_words(&n->matrices[i], w + 12 * i);
  fh_w(&r->prep, 6);
  fh_w(&r->prep, id->v);
  fh_w(&r->prep, id->f);
  fh_w(&r->prep, (uint32_t)FRAME_INT(n, RM_LIGHTENV));
  fh_w(&r->prep, (uint32_t)n->n_matrices);
  fh_w(&r->prep, hash_words(w, 12 * n->n_matrices));
  r->prep.n++;
  free(w);
}

static void rec_layer_quad(void *u, const frame_node *n, const float q[16])
{
  recorder *r = (recorder *)u;
  uint32_t w[16];
  for (int i = 0; i < 16; i++) w[i] = fbits(q[i]);
  fh_w(&r->prep, 3);
  fh_w(&r->prep, n->id);
  fh_w(&r->prep, hash_words(w, 16));
  r->prep.n++;
}

static void rec_pass(void *u, int mode, int begin)
{
  recorder *r = (recorder *)u;
  if (begin) {
    if (r->pass_name == NULL) rec_printf(r, "prep %d %08x\n", r->prep.n, r->prep.h); /* Prepare is over when the first pass starts */
    r->pass_name = mode == FRAME_TARGET_MAIN ? "main" : mode == FRAME_TARGET_ZNORMAL ? "znormal" : mode == FRAME_TARGET_ZONLY ? "zonly" : "wire";
    fh_reset(&r->pass);
  } else {
    rec_printf(r, "pass %s %d %08x\n", r->pass_name, r->pass.n, r->pass.h);
  }
}

static void rec_draw_mesh(void *u, const frame_node *n, int mode, const g_m34 *mat, const uint8_t *tests, uint32_t ncl)
{
  recorder *r = (recorder *)u;
  mesh_id *id = rec_mesh(r, n->mesh);
  uint32_t w[12];
  cm_words(mat, w);
  r->pass.n++;
  fh_w(&r->pass, 1);
  fh_w(&r->pass, (uint32_t)(mode & FRAME_TARGET_MASK));
  fh_w(&r->pass, (uint32_t)FRAME_INT(n, RM_LIGHTENV));
  fh_w(&r->pass, id->v);
  fh_w(&r->pass, id->f);
  fh_w(&r->pass, hash_words(w, 12));
  fh_w(&r->pass, ncl);
  for (uint32_t i = 0; i < ncl; i++) fh_w(&r->pass, tests[i]);
}

static void rec_draw_instances(void *u, const frame_node *n, int mode)
{
  recorder *r = (recorder *)u;
  mesh_id *id = rec_mesh(r, n->mesh);
  uint32_t *w = (uint32_t *)malloc(sizeof(uint32_t) * 12 * (size_t)(n->n_matrices ? n->n_matrices : 1));
  for (int i = 0; i < n->n_matrices; i++) cm_words(&n->matrices[i], w + 12 * i);
  r->pass.n++;
  fh_w(&r->pass, 2);
  fh_w(&r->pass, (uint32_t)(mode & FRAME_TARGET_MASK));
  fh_w(&r->pass, (uint32_t)FRAME_INT(n, RM_LIGHTENV));
  fh_w(&r->pass, id->v);
  fh_w(&r->pass, id->f);
  fh_w(&r->pass, (uint32_t)n->n_matrices);
  fh_w(&r->pass, hash_words(w, 12 * n->n_matrices));
  free(w);
}

static void rec_layer_draw(void *u, const frame_node *n)
{
  recorder *r = (recorder *)u;
  r->pass.n++;
  fh_w(&r->pass, 4);
  fh_w(&r->pass, n->id);
}

static void rec_effect(void *u, const frame_node *n)
{
  recorder *r = (recorder *)u;
  r->pass.n++;
  fh_w(&r->pass, 5);
  fh_w(&r->pass, n->id);
  if (node_has_para(n)) fh_w(&r->pass, hash_words(n->para, (int)n->n_words));
}

static void rec_control_end(void *u, const frame_control *c)
{
  recorder *r = (recorder *)u;
  (void)c;
  rec_printf(r, "end %d\n", r->ctl);
  r->ctl++;
  r->pass_name = NULL;
}

static frame_sink recorder_sink(recorder *r)
{
  frame_sink s;
  memset(&s, 0, sizeof s);
  s.user = r;
  s.sim_calc = rec_sim_calc;
  s.sim_childs = rec_sim_childs;
  s.control = rec_control;
  s.prepare_mesh = rec_prepare_mesh;
  s.layer_quad = rec_layer_quad;
  s.pass = rec_pass;
  s.draw_mesh = rec_draw_mesh;
  s.draw_instances = rec_draw_instances;
  s.layer_draw = rec_layer_draw;
  s.effect = rec_effect;
  s.control_end = rec_control_end;
  return s;
}

/* one frame as the oracle prints it (from "frame <i>" to the line before the next one) */
static void record_frame(frame_graph *g, recorder *r, int index, int32_t tb, frame_result *res)
{
  r->n = 0;
  if (r->text) r->text[0] = 0;
  rec_printf(r, "frame %d tb=%d\n", index, tb);
  fh_reset(&r->sim);
  fh_reset(&r->par);
  fh_reset(&r->prep);
  r->ctl = 0;
  r->pass_name = NULL;
  frame_sink sink = recorder_sink(r);
  *res = frame_run(g, tb, 1280, 720, &sink);
  rec_printf(r, "sim %d %08x\n", r->sim.n, r->sim.h);
  rec_printf(r, "par %d %08x\n", r->par.n, r->par.h);
  int camera = 0, set = 0;
  frame_graph_camera(g, &camera, &set);
  rec_printf(r, "camflag %d setcam %d\n", camera, set);
}

static int check_oracle_frames(const char *assets, const char *dir)
{
  int failures = 0;
  pakfile pf;
  if (!open_pak(&pf, assets)) {
    printf("cannot open the package\n");
    close_pak(&pf);
    return 1;
  }
  wz4_doc *doc = load_document(&pf, &failures);
  char *fixture = read_data_file(dir, "oracle_frames.txt");
  char *times = read_data_file(dir, "frame_times.txt");
  if (!doc || !fixture || !times) {
    printf("no document or no fixture\n");
    free(fixture);
    free(times);
    wz4_free(doc);
    close_pak(&pf);
    return failures + 1;
  }
  uint8_t *marks = (uint8_t *)calloc(doc->n_ops ? doc->n_ops : 1, 1);
  const wz4_op *root = wz4_find_store(doc, "root");
  CHECK(root != NULL);
  if (root) wz4_reachable(doc, root, marks);
  source_state ss;
  mop_cache *meshes = mop_cache_new(doc, NULL);
  bop_env benv = { 0, pak_loader, &pf };
  bop_cache *bitmaps = bop_cache_new(doc, &benv);
  ss.meshes = meshes;
  ss.bitmaps = bitmaps;
  mop_stats st;
  memset(&st, 0, sizeof st);
  CHECK(meshes && bitmaps && mop_calc_all(meshes, marks, &st) == MOP_OK);
  frame_source src = { source_mesh, source_texture, &ss };
  frame_graph *g = NULL;
  char err[256];
  const frame_result gr = root ? frame_graph_new(&g, doc, root, &src, err, sizeof err) : FRAME_ERR_ARGUMENT;
  if (gr != FRAME_OK) printf("frame_graph_new: %s (%s)\n", frame_result_string(gr), err);
  CHECK(gr == FRAME_OK && g != NULL);

  /* the fixture, frame by frame */
  int frames = 0, bad = 0, lines_total = 0;
  recorder rec;
  memset(&rec, 0, sizeof rec);
  const char *fx = fixture;
  char *tl = times;
  while (g && *tl) {
    char *eol = strchr(tl, '\n');
    if (eol) *eol = 0;
    if (tl[0] != '#' && tl[0] != 0) {
      const int32_t tb = (int32_t)atoi(tl);
      frame_result res;
      record_frame(g, &rec, frames, tb, &res);
      CHECK(res == FRAME_OK);
      /* find this frame's block in the fixture */
      char key[64];
      snprintf(key, sizeof key, "frame %d tb=%d\n", frames, tb);
      const char *start = strstr(fx, key);
      CHECK(start != NULL);
      if (start) {
        const char *next = strstr(start + strlen(key), "\nframe ");
        const size_t len = next ? (size_t)(next - start) + 1 : strlen(start);
        if (len != rec.n || memcmp(start, rec.text, len) != 0) {
          if (bad < 3) {
            /* the first line that differs */
            const char *a = start, *b = rec.text;
            while (a < start + len && *b && *a == *b) {
              a++;
              b++;
            }
            const char *as = a, *bs = b;
            while (as > start && as[-1] != '\n') as--;
            while (bs > rec.text && bs[-1] != '\n') bs--;
            const char *ae = memchr(as, '\n', (size_t)(start + len - as)), *be = strchr(bs, '\n');
            printf("frame %d tb=%d differs:\n  original: %.*s\n  here:     %.*s\n", frames, tb, (int)((ae ? ae : start + len) - as), as,
                   (int)((be ? be : bs + strlen(bs)) - bs), bs);
          }
          bad++;
        }
        for (const char *c = start; c < start + len; c++) lines_total += *c == '\n';
      }
      frames++;
    }
    if (!eol) break;
    tl = eol + 1;
  }
  CHECK(bad == 0);
  CHECK(frames == 394);
  printf("frames: %d times, %d lines (scripts, cameras, light environments, matrices, meshes, layers, effects) equal the original's; the graph has %u nodes\n",
         frames, lines_total, frame_graph_node_count(g));

  free(rec.text);
  frame_graph_free(g);
  bop_cache_free(bitmaps);
  mop_cache_free(meshes);
  free(marks);
  free(fixture);
  free(times);
  wz4_free(doc);
  close_pak(&pf);
  return failures;
}


/* ================================================================================================================================
   2. properties that need no oracle: the maths
   ================================================================================================================================ */

static uint32_t rng_state = 1;
static uint32_t rnd(void)
{
  rng_state = rng_state * 1664525u + 1013904223u;
  return rng_state >> 8;
}
static float rnd_float(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffff) / 65535.0f); }
static int near_f(float a, float b, float tol) { return fabsf(a - b) <= tol; }

static g_v3 rnd_v3(float lo, float hi) { return g_v3_make(rnd_float(lo, hi), rnd_float(lo, hi), rnd_float(lo, hi)); }

static g_viewport make_view(g_v3 pos, g_v3 target, float zoom, int w, int h)
{
  g_viewport v;
  g_viewport_init(&v);
  g_m34_look_at(&v.camera, target, pos);
  g_viewport_set_target(&v, 0, 0, w, h, w, h, (float)w / (float)h);
  g_viewport_set_zoom(&v, zoom);
  g_viewport_prepare(&v);
  return v;
}

static int check_matrices(void)
{
  int failures = 0;
  /* look-at: orthonormal axes, k towards the target, and the view matrix is its inverse */
  for (int i = 0; i < 200; i++) {
    const g_v3 pos = rnd_v3(-5, 5), target = rnd_v3(-5, 5);
    if (g_v3_length(g_v3_sub(target, pos)) < 0.1f || fabsf(g_v3_unit(g_v3_sub(target, pos)).y) > 0.99f) continue;
    g_m34 m;
    g_m34_look_at(&m, target, pos);
    CHECK(near_f(g_v3_length(m.i), 1, 1e-5f) && near_f(g_v3_length(m.j), 1, 1e-5f) && near_f(g_v3_length(m.k), 1, 1e-5f));
    CHECK(near_f(g_v3_dot(m.i, m.j), 0, 1e-5f) && near_f(g_v3_dot(m.j, m.k), 0, 1e-5f) && near_f(g_v3_dot(m.i, m.k), 0, 1e-5f));
    const g_v3 d = g_v3_unit(g_v3_sub(target, pos));
    CHECK(near_f(m.k.x, d.x, 1e-5f) && near_f(m.k.y, d.y, 1e-5f) && near_f(m.k.z, d.z, 1e-5f));
    CHECK(g_v3_equal(m.l, pos));
    g_m34 inv = m;
    CHECK(g_m34_invert34(&inv));
    const g_m34 id = g_m34_mul(&m, &inv);
    CHECK(near_f(id.i.x, 1, 1e-4f) && near_f(id.j.y, 1, 1e-4f) && near_f(id.k.z, 1, 1e-4f) && near_f(id.l.x, 0, 1e-4f) && near_f(id.l.y, 0, 1e-4f) &&
          near_f(id.l.z, 0, 1e-4f) && near_f(id.i.y, 0, 1e-4f) && near_f(id.k.x, 0, 1e-4f));
  }
  /* a direction of length 0 gives the unit x axis (sVector30::Unit); looking straight up leaves the axes unit length */
  {
    g_m34 m;
    g_m34_look_at(&m, g_v3_make(1, 2, 3), g_v3_make(1, 2, 3));
    CHECK(m.k.x == 1 && m.k.y == 0 && m.k.z == 0 && g_v3_equal(m.l, g_v3_make(1, 2, 3)));
    g_m34 sing = { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 1, 2, 3 } };
    CHECK(!g_m34_invert34(&sing) && sing.l.x == 1); /* a singular matrix is kept */
  }
  /* m44: the product with the identity, the transpose twice, the product of two affine matrices equals the m34 product */
  for (int i = 0; i < 50; i++) {
    const g_m34 a = g_srt_matrix(rnd_v3(0.5f, 2), rnd_v3(-1, 1), rnd_v3(-3, 3)), b = g_srt_matrix(rnd_v3(0.5f, 2), rnd_v3(-1, 1), rnd_v3(-3, 3));
    g_m34 idm;
    g_m34_init(&idm);
    const g_m44 ma = g_m44_from_m34(&a), mb = g_m44_from_m34(&b), mi = g_m44_from_m34(&idm);
    const g_m44 p = g_m44_mul(&ma, &mb), q = g_m44_mul(&ma, &mi);
    const g_m34 r = g_m34_mul(&a, &b);
    CHECK(p.i.x == r.i.x && p.j.y == r.j.y && p.k.z == r.k.z && p.l.x == r.l.x && p.l.y == r.l.y && p.l.z == r.l.z && p.l.w == 1 && p.i.w == 0);
    CHECK(memcmp(&q, &ma, sizeof q) == 0 || (q.i.x == ma.i.x && q.l.z == ma.l.z));
    g_m44 t = ma;
    g_m44_transpose(&t);
    g_m44_transpose(&t);
    CHECK(memcmp(&t, &ma, sizeof t) == 0);
  }
  /* the projection of a known setup (the camera at the origin looks down +z, zoom 1, 1280x720: the aspect divides x) */
  {
    const g_viewport v = make_view(g_v3_make(0, 0, 0), g_v3_make(0, 0, 1), 1.0f, 1280, 720);
    CHECK(v.zoom_y == 1.0f && near_f(v.zoom_x, 720.0f / 1280.0f, 1e-6f));                    /* aspect >= 1 divides the x zoom */
    const g_v4 near_pt = g_v4_mul_m44(g_v4_make(0, 0, 0.125f, 1), &v.model_screen), far_pt = g_v4_mul_m44(g_v4_make(0, 0, 2048.0f, 1), &v.model_screen);
    CHECK(near_f(near_pt.z / near_pt.w, 0, 1e-4f) && near_f(far_pt.z / far_pt.w, 1, 1e-4f)); /* depth 0..1 (Direct3D) */
    const g_v4 side = g_v4_mul_m44(g_v4_make(1, 0, 1, 1), &v.model_screen);
    CHECK(near_f(side.x / side.w, 720.0f / 1280.0f, 2e-3f));                                 /* x at distance 1 is the zoom (plus the half-pixel shift) */
    {
      /* TargetSizeX/2 is an integer division in the original: 320, not 320.5 */
      const g_viewport odd = make_view(g_v3_make(0, 0, 0), g_v3_make(0, 0, 1), 1.0f, 641, 361);
      CHECK(near_f(odd.proj.k.x, ((float)(641 / 2) - 0.5f) / 641 * 2 - 1.0f, 1e-7f));
      CHECK(near_f(odd.proj.k.y, -(((float)(361 / 2) - 0.5f) / 361 * 2 - 1.0f), 1e-7f));
    }
    const g_viewport vt = make_view(g_v3_make(0, 0, 0), g_v3_make(0, 0, 1), 1.0f, 720, 1280); /* aspect < 1 multiplies the y zoom */
    CHECK(vt.zoom_x == 1.0f && near_f(vt.zoom_y, 720.0f / 1280.0f, 1e-6f));
    g_viewport o = v;
    o.orthogonal = G_VO_ORTHOGONAL;
    o.clip_near = 1;
    o.clip_far = 3;
    g_viewport_prepare(&o);
    const g_v4 a = g_v4_mul_m44(g_v4_make(0, 0, 1, 1), &o.model_screen), b = g_v4_mul_m44(g_v4_make(0, 0, 3, 1), &o.model_screen);
    CHECK(near_f(a.z, 0, 1e-6f) && near_f(b.z, 1, 1e-6f) && a.w == 1 && b.w == 1);
  }
  /* the frustum: a box is IN exactly when all its corners are inside the six planes, OUT when all are outside one, CLIP otherwise; transforming
     the frustum by M tests the box as M maps it */
  for (int i = 0; i < 400; i++) {
    const g_viewport v = make_view(rnd_v3(-4, 4), rnd_v3(-1, 1), rnd_float(0.5f, 3), 640, 360);
    g_frustum f;
    g_frustum_init(&f, &v.model_screen);
    const g_aabbc box = { rnd_v3(-12, 12), rnd_v3(0.1f, 3) };
    const g_m34 m = g_srt_matrix(rnd_v3(0.5f, 2), rnd_v3(-1, 1), rnd_v3(-4, 4));
    g_frustum ft;
    g_frustum_transform(&ft, &f, &m);
    int inside_all = 1, outside_one = 0, unsure = 0, inside_all_t = 1, outside_one_t = 0;
    for (int pl = 0; pl < 6; pl++) {
      int out_n = 0, out_t = 0;
      for (int c = 0; c < 8; c++) {
        const g_v3 corner = g_v3_make(box.center.x + ((c & 1) ? box.radius.x : -box.radius.x), box.center.y + ((c & 2) ? box.radius.y : -box.radius.y),
                                      box.center.z + ((c & 4) ? box.radius.z : -box.radius.z));
        const float d = g_v3_plane(corner, f.planes[pl]);
        const float dt = g_v3_plane(g_v3_pos_mul(corner, &m), f.planes[pl]);
        const g_v3 pt = g_v3_make(corner.x, corner.y, corner.z);
        const float dtr = g_v3_plane(pt, ft.planes[pl]); /* the same plane seen from the model */
        if (fabsf(d) < 1e-2f || fabsf(dtr) < 1e-2f) unsure = 1;
        if (d < 0) inside_all = 0;
        if (d < 0) out_n++;
        if (dtr < 0) inside_all_t = 0;
        if (dtr < 0) out_t++;
        CHECK(fabsf(dt - dtr) <= 1e-2f * (1 + fabsf(dt))); /* transform(frustum, M) at p == frustum at M(p) */
      }
      if (out_n == 8) outside_one = 1;
      if (out_t == 8) outside_one_t = 1;
    }
    if (!unsure) {
      const int expect = outside_one ? G_TEST_OUT : inside_all ? G_TEST_IN : G_TEST_CLIP;
      const int expect_t = outside_one_t ? G_TEST_OUT : inside_all_t ? G_TEST_IN : G_TEST_CLIP;
      CHECK(g_frustum_is_inside(&f, &box) == expect);
      CHECK(g_frustum_is_inside(&ft, &box) == expect_t);
    }
  }
  /* the centre of a view is inside it; a box behind the camera is out; one that straddles the near plane clips */
  {
    const g_viewport v = make_view(g_v3_make(0, 0, 0), g_v3_make(0, 0, 1), 1.0f, 1280, 720);
    g_frustum f;
    g_frustum_init(&f, &v.model_screen);
    const g_aabbc ahead = { { 0, 0, 10 }, { 1, 1, 1 } }, behind = { { 0, 0, -10 }, { 1, 1, 1 } }, straddle = { { 0, 0, 0.125f }, { 1, 1, 1 } },
                  far = { { 0, 0, 5000 }, { 1, 1, 1 } };
    CHECK(g_frustum_is_inside(&f, &ahead) == G_TEST_IN && g_frustum_is_inside(&f, &behind) == G_TEST_OUT);
    CHECK(g_frustum_is_inside(&f, &straddle) == G_TEST_CLIP && g_frustum_is_inside(&f, &far) == G_TEST_OUT);
  }
  /* the bounds of a cluster: the box of the vertices of its faces */
  {
    mesh *m = NULL;
    CHECK(mesh_new(&m) == MESH_OK && mesh_op_cube(m, 1, 1, 1, g_v3_make(2, 3, 4)) == MESH_OK);
    g_aabbc b[2];
    CHECK(m && mesh_cluster_bounds(m, b) == MESH_OK);
    if (m) { /* the box of all the vertices (one cluster) */
      g_box box;
      g_box_clear(&box);
      for (uint32_t i = 0; i < m->n_vertices; i++) g_box_add(&box, m->vertices[i].pos);
      CHECK(near_f(b[0].center.x, 0.5f * (box.max.x + box.min.x), 0) && near_f(b[0].radius.y, 0.5f * (box.max.y - box.min.y), 0) && b[0].radius.z > 0);
    }
    CHECK(m && mesh_add_default_cluster(m) == MESH_OK && mesh_cluster_bounds(m, b) == MESH_OK && m->n_clusters == 2);
    CHECK(b[1].center.x == 0 && b[1].radius.x == -1e30f); /* a cluster without faces: the empty box's, as the original computes it */
    if (m) m->faces[0].cluster = 7;
    CHECK(m && mesh_cluster_bounds(m, b) == MESH_ERR_BAD_MESH && mesh_cluster_bounds(NULL, b) == MESH_ERR_ARGUMENT);
    mesh_free(m);
  }
  /* a quad whose last corner alone is extreme: every corner of every face counts */
  {
    mesh *m = NULL;
    mesh_vertex *v = NULL;
    mesh_face *f = NULL;
    CHECK(mesh_new(&m) == MESH_OK && mesh_add_default_cluster(m) == MESH_OK && mesh_append_vertices(m, 4, &v) == MESH_OK);
    if (m && v) {
      v[0].pos = g_v3_make(0, 0, 0);
      v[1].pos = g_v3_make(1, 0, 0);
      v[2].pos = g_v3_make(1, 1, 0);
      v[3].pos = g_v3_make(-9, 11, 3);
      CHECK(mesh_append_faces(m, 1, 4, &f) == MESH_OK);
      if (f) {
        f->cluster = 0;
        f->vertex[0] = 0;
        f->vertex[1] = 1;
        f->vertex[2] = 2;
        f->vertex[3] = 3;
        g_aabbc b;
        CHECK(mesh_cluster_bounds(m, &b) == MESH_OK && b.center.x == -4 && b.radius.x == 5 && b.center.y == 5.5f && b.radius.y == 5.5f && b.radius.z == 1.5f);
      }
    }
    mesh_free(m);
  }
  return failures;
}

/* ================================================================================================================================
   3. properties that need no oracle: the script additions
   ================================================================================================================================ */

static int check_script_additions(void)
{
  int failures = 0;
  script_ctx *c = script_ctx_new();
  CHECK(c != NULL);
  if (!c) return 1;
  script_symbol *sx = script_symbol_add(c, "x"), *sy = script_symbol_add(c, "y"), *ss = script_symbol_add(c, "s"), *sv = script_symbol_add(c, "v");
  script_begin(c);
  script_value *vx = script_make_value(c, SCRIPT_FLOAT, 1), *vy = script_make_value(c, SCRIPT_INT, 1), *vv = script_make_value(c, SCRIPT_FLOAT, 3);
  const float one = 1.0f;
  memcpy(script_value_words(vx), &one, 4);
  script_value_words(vy)[0] = 7;
  script_bind_global(c, sx, vx);
  script_bind_global(c, sy, vy);
  script_bind_global(c, sv, vv);
  float f = 0;
  CHECK(script_symbol_get_float(sx, &f) && f == 1.0f);
  CHECK(!script_symbol_get_float(sy, &f) && !script_symbol_get_float(sv, &f) && !script_symbol_get_float(ss, &f) &&
        !script_symbol_get_float(NULL, &f)); /* int, 3 floats, unbound */
  CHECK(script_symbol_set_float(sx, 2.5f) && script_symbol_get_float(sx, &f) && f == 2.5f && !script_symbol_set_float(sy, 1.0f) &&
        !script_symbol_set_float(NULL, 1));

  CHECK(!script_symbol_set_float(sv, 1.0f)); /* three floats are not a float */
  /* ProtectGlobal: what a script writes to a variable of an outer scope is undone when its own scope is popped */
  script_code *code = script_code_new("x = 9; y = 3;");
  script_push_global(c);
  CHECK(script_protect_global(c));
  CHECK(script_code_execute(code, c));
  CHECK(script_symbol_get_float(sx, &f) && f == 9.0f);
  script_pop_global(c);
  CHECK(script_symbol_get_float(sx, &f) && f == 2.5f); /* the outer value is back */
  /* without protecting, the write goes through to the outer variable */
  script_push_global(c);
  CHECK(script_code_execute(code, c));
  script_pop_global(c);
  CHECK(script_symbol_get_float(sx, &f) && f == 9.0f);
  /* a spline value is not copied: it stays bound inside */
  {
    const script_key keys[2] = { { 0, 0 }, { 1, 1 } };
    script_spline *sp = script_spline_from_keys(SCRIPT_SPLINE_LINEAR, 0, 1.0f, keys, 2);
    CHECK(sp != NULL);
    if (sp) {
      script_bind_global(c, ss, script_make_spline_value(c, sp));
      script_push_global(c);
      CHECK(script_protect_global(c) && script_symbol_spline(ss) == sp);
      script_pop_global(c);
      float r = -1;
      script_spline_eval(sp, 0.25f, &r, 1);
      CHECK(near_f(r, 0.25f, 1e-6f));
      script_spline_eval(sp, 5.0f, &r, 1); /* clamped to MaxTime */
      CHECK(near_f(r, 1.0f, 1e-6f));
      CHECK(script_spline_from_keys(0, 0, 1, NULL, 1) == NULL && script_spline_from_keys(0, 0, 1, NULL, -1) == NULL);
      script_symbol_spline(NULL);
      script_end(c);
      script_spline_free(sp);
    }
  }
  script_code_free(code);
  script_ctx_free(c);
  return failures;
}

/* ================================================================================================================================
   4. synthetic documents: wiring, refusals, behaviour
   ================================================================================================================================ */

typedef struct dop { /* one operator of a synthetic page */
  const char *name, *cls, *type;
  int x, y, w;
  const char *link;      /* the store the first input names (select 1), or NULL: the stack */
  uint32_t nothing;      /* the inputs that are left empty (select 2) */
  const char *script;
  uint32_t *words;       /* NULL: all defaults */
  uint32_t n_words;
  const uint32_t *array; /* the array of Spline and Beat: 4 words per entry */
  int n_ent;
} dop;

static wz4_doc *load_spec_doc(const sw_doc *s, wz4_result *r)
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

/* the words of a class: its defaults, then the named fields set (floats given as float values, ints as ints) */
#define NSET(a) ((int)(sizeof(a) / sizeof((a)[0])))
typedef struct setting {
  const char *field;
  float f;
  int32_t i;
  int is_float;
  int sub;
} setting;
static uint32_t *class_words(const char *cls, const char *type, const setting *set, int n_set, uint32_t *n_words)
{
  const int ci = wz4_find_class(cls, type);
  if (ci < 0) return NULL;
  const wz4_class_info *c = wz4_class(ci);
  uint32_t *w = (uint32_t *)calloc((size_t)c->para_words + 1, 4);
  for (int i = 0; i < c->n_defaults; i++) w[c->defaults[i].index] = c->defaults[i].value;
  for (int i = 0; i < n_set; i++) {
    const int at = wz4_field_word(c, set[i].field);
    if (at < 0) {
      free(w);
      return NULL;
    }
    w[at + set[i].sub] = set[i].is_float ? fbits(set[i].f) : (uint32_t)set[i].i;
  }
  *n_words = (uint32_t)c->para_words;
  return w;
}

typedef struct built_doc {
  wz4_doc *doc;
  sw_placed *placed;
  const char *(*str)[2];
  uint32_t **words;
  int n;
  wz4_result result;
} built_doc;

static void build_free(built_doc *b)
{
  wz4_free(b->doc);
  for (int i = 0; i < b->n; i++) {
    free(b->words[i]);
    free((void *)b->str[i][0]);
  }
  free(b->words);
  free(b->str);
  free(b->placed);
  memset(b, 0, sizeof *b);
}

/* the document owns nothing of what it is given: build_free frees the words */
static void build_doc(built_doc *b, const dop *ops, int n)
{
  memset(b, 0, sizeof *b);
  b->n = n;
  b->placed = (sw_placed *)calloc((size_t)n, sizeof(sw_placed));
  b->words = (uint32_t **)calloc((size_t)n, sizeof(uint32_t *));
  b->str = (const char *(*)[2])calloc((size_t)n, sizeof(const char *[2]));
  for (int i = 0; i < n; i++) {
    const dop *d = &ops[i];
    sw_placed *p = &b->placed[i];
    p->x = d->x;
    p->y = d->y;
    p->w = d->w ? d->w : 1;
    p->h = 1;
    p->op.name = d->name;
    p->op.cls = d->cls;
    p->op.type = d->type;
    const int ci = wz4_find_class(d->cls, d->type);
    const wz4_class_info *c = ci >= 0 ? wz4_class(ci) : NULL;
    if (!c) continue;
    b->words[i] = d->words;
    p->op.nwords = d->words ? d->n_words : 0;
    p->op.words = d->words;
    p->op.aw = d->n_ent ? 4 : (c->array_words ? c->array_words : 0);
    p->op.nent = d->n_ent;
    p->op.array = d->array;
    if (c->para_strings > 0) {
      char *dup = (char *)malloc(d->script ? strlen(d->script) + 1 : 1);
      strcpy(dup, d->script ? d->script : "");
      char *sep = strchr(dup, '\x01'); /* a second string (the spline name of a camera) follows the script */
      if (sep) *sep = 0;
      b->str[i][0] = dup;
      b->str[i][1] = sep ? sep + 1 : "";
      p->op.nstr = c->para_strings > 1 ? 2 : 1;
      p->op.str = b->str[i];
    }
    p->op.nlinks = c->n_inputs > 4 ? 4 : c->n_inputs;
    for (int k = 0; k < p->op.nlinks; k++) {
      p->op.links[k].name = (k == 0 && d->link) ? d->link : "";
      p->op.links[k].select = (k == 0 && d->link) ? 1 : (d->nothing >> k & 1) ? 2 : 0;
    }
  }
  const sw_page pg = { "p", 0, n, b->placed };
  const sw_doc spec = { 0, 0, 1, &pg, 0, 0, 0, 0, NULL, 0 };
  b->doc = load_spec_doc(&spec, &b->result);
}

/* what the synthetic documents get below them */
static mesh *shared_cube;
static int g_tex_fail;
static const mesh *syn_mesh(void *user, const wz4_op *op)
{
  (void)user;
  (void)op;
  return shared_cube;
}
static int syn_texture(void *user, const wz4_op *op, int32_t *w, int32_t *h)
{
  (void)user;
  (void)op;
  if (g_tex_fail) return 1;
  *w = 64;
  *h = 32;
  return 0;
}

typedef struct counts {
  int controls, zonly_controls, passes, draws, instances, effects, layers, quads, preps, sim_calcs;
  uint32_t last_clear_color, last_render_flags;
  int last_clear_flags;
  int main_passes, z_passes, zonly_passes;
  float quad[16];
  g_viewport view;
} counts;

static void c_control(void *u, const frame_control *c)
{
  counts *k = (counts *)u;
  k->controls++;
  k->zonly_controls += c->zonly;
  k->last_clear_color = c->clear_color;
  k->last_clear_flags = c->clear_flags;
  k->last_render_flags = c->render_flags;
  k->view = *c->view;
}
static void c_pass(void *u, int mode, int begin)
{
  counts *k = (counts *)u;
  if (!begin) return;
  k->passes++;
  k->main_passes += mode == FRAME_TARGET_MAIN;
  k->z_passes += mode == FRAME_TARGET_ZNORMAL;
  k->zonly_passes += mode == FRAME_TARGET_ZONLY;
}
static void c_draw(void *u, const frame_node *n, int mode, const g_m34 *m, const uint8_t *t, uint32_t nc)
{
  (void)n;
  (void)mode;
  (void)m;
  (void)t;
  (void)nc;
  ((counts *)u)->draws++;
}
static void c_effect(void *u, const frame_node *n)
{
  (void)n;
  ((counts *)u)->effects++;
}
static void c_layer(void *u, const frame_node *n)
{
  (void)n;
  ((counts *)u)->layers++;
}
static void c_quad(void *u, const frame_node *n, const float q[16])
{
  (void)n;
  ((counts *)u)->quads++;
  memcpy(((counts *)u)->quad, q, sizeof(float) * 16);
}
static void c_prep(void *u, const frame_node *n)
{
  (void)n;
  ((counts *)u)->preps++;
}
static void c_calc(void *u, const frame_node *n)
{
  (void)n;
  ((counts *)u)->sim_calcs++;
}

static frame_sink counting_sink(counts *k)
{
  frame_sink s;
  memset(&s, 0, sizeof s);
  memset(k, 0, sizeof *k);
  s.user = k;
  s.control = c_control;
  s.pass = c_pass;
  s.draw_mesh = c_draw;
  s.effect = c_effect;
  s.layer_draw = c_layer;
  s.layer_quad = c_quad;
  s.prepare_mesh = c_prep;
  s.sim_calc = c_calc;
  return s;
}

typedef struct views {
  int n;
  g_viewport v[4];
} views;
static void v_control(void *u, const frame_control *c)
{
  views *v = (views *)u;
  if (v->n < 4) v->v[v->n++] = *c->view;
}

static frame_result make_graph(const built_doc *b, const char *root, frame_graph **g, char *err, size_t n)
{
  frame_source src = { syn_mesh, syn_texture, NULL };
  const wz4_op *r = b->doc ? wz4_find_store(b->doc, root) : NULL;
  return r ? frame_graph_new(g, b->doc, r, &src, err, n) : FRAME_ERR_ARGUMENT;
}

static int count_kind(const frame_graph *g, frame_kind k)
{
  int n = 0;
  for (uint32_t i = 0; i < frame_graph_node_count(g); i++) n += frame_graph_node(g, i)->kind == k;
  return n;
}

#define ONE_MESH { "m", "Cube", "Wz4Mesh", 9, 0, 1, NULL, 0, NULL, NULL, 0, NULL, 0 }
/* a mesh reaches a render node through a Load: the Load is the producer the builder converts */
#define LOAD(name, x, y) { name, "Load", "AnyType", x, y, 1, "m", 0, NULL, NULL, 0, NULL, 0 }

/* Wz4Render::AddChilds: a plain Add collapses into its parent, the children are sorted by renderpass*256 + their number */
static int check_wiring(void)
{
  int failures = 0;
  uint32_t nw1 = 0, nw2 = 0, nw3 = 0;
  const setting r2[] = { { "Renderpass", 0, 2, 0, 0 } }, r1[] = { { "Renderpass", 0, 1, 0, 0 } };
  const dop ops[] = {
    { "t1", "Transform", "Wz4Render", 0, 0, 1, NULL, 0, NULL, class_words("Transform", "Wz4Render", r2, 1, &nw1), nw1, NULL, 0 },
    { "t2", "Transform", "Wz4Render", 1, 0, 1, NULL, 0, NULL, class_words("Transform", "Wz4Render", r1, 1, &nw2), nw2, NULL, 0 },
    { "t3", "Transform", "Wz4Render", 2, 0, 1, NULL, 0, NULL, class_words("Transform", "Wz4Render", r1, 1, &nw3), nw3, NULL, 0 },
    { "add1", "Render", "Wz4Render", 0, 1, 3, NULL, 0, NULL, NULL, 0, NULL, 0 },
    { "root", "Render", "Wz4Render", 0, 2, 3, NULL, 0, NULL, NULL, 0, NULL, 0 },
  };
  built_doc b;
  build_doc(&b, ops, 5);
  CHECK(b.doc != NULL);
  frame_graph *g = NULL;
  char err[256];
  CHECK(make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
  if (g) {
    const frame_node *root = frame_graph_root(g);
    CHECK(root->kind == FRAME_PLAIN && root->may_collapse && root->n_childs == 3);
    /* t2 and t3 (renderpass 1) come before t1 (renderpass 2), in the order they were connected: add1 collapsed away */
    CHECK(root->childs[0]->op == wz4_find_store(b.doc, "t2") && root->childs[1]->op == wz4_find_store(b.doc, "t3") &&
          root->childs[2]->op == wz4_find_store(b.doc, "t1"));
    CHECK(root->childs[0]->renderpass == 1 && root->childs[2]->renderpass == 2);
    CHECK(frame_graph_node_count(g) == 5 && count_kind(g, FRAME_PLAIN) == 2 && count_kind(g, FRAME_TRANSFORM) == 3);
  }
  frame_graph_free(g);
  build_free(&b);
  return failures;
}

/* the conversion of a mesh: one RenderMesh per producing operator (here every Load is one) */
static int check_conversions(void)
{
  int failures = 0;
  const dop ops[] = {
    ONE_MESH,
    LOAD("la", 0, 0),
    LOAD("lb", 1, 0),
    { "ta", "Transform", "Wz4Render", 0, 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
    { "tb", "Transform", "Wz4Render", 1, 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
    { "root", "Render", "Wz4Render", 0, 2, 2, NULL, 0, NULL, NULL, 0, NULL, 0 },
  };
  built_doc b;
  build_doc(&b, ops, 6);
  CHECK(b.doc != NULL);
  frame_graph *g = NULL;
  char err[256];
  const frame_result r = make_graph(&b, "root", &g, err, sizeof err);
  if (r != FRAME_OK) printf("%s: %s\n", frame_result_string(r), err);
  CHECK(r == FRAME_OK && g);
  if (g) {
    CHECK(count_kind(g, FRAME_RENDERMESH) == 2); /* the same mesh behind two Loads: two producers, two conversions */
    const frame_node *root = frame_graph_root(g);
    CHECK(root->n_childs == 2);
    if (root->n_childs == 2) {
      const frame_node *ta = root->childs[0], *tb = root->childs[1];
      CHECK(ta->n_childs == 1 && tb->n_childs == 1);
      CHECK(ta->childs[0] != tb->childs[0] && ta->childs[0]->mesh == shared_cube && tb->childs[0]->mesh == shared_cube);
      CHECK(ta->childs[0]->op == NULL && ta->childs[0]->id == FRAME_ID_CONVERSION && ta->childs[0]->kind == FRAME_RENDERMESH);
    }
    /* each path to a mesh node gives it a matrix: it is drawn once for each */
    counts k;
    frame_sink s = counting_sink(&k);
    CHECK(frame_run(g, 0, 640, 360, &s) == FRAME_OK);
    CHECK(k.controls == 1 && k.draws == 2 && k.preps == 2 && k.main_passes == 1);
    CHECK(k.last_clear_flags == FRAME_CLEAR_ALL && k.last_clear_color == 0xff000000u); /* no camera: the player's default one */
    CHECK(k.view.clip_near == 0.125f && k.view.clip_far == 2048.0f && k.view.zoom_x == 1.0f && k.view.zoom_y == 1.0f && k.view.orthogonal == G_VO_PROJECTIVE);
    CHECK(g_v3_equal(k.view.camera.l, g_v3_make(0, 0, 0)) && k.view.camera.i.x == 1 && k.view.camera.j.y == 1 && k.view.camera.k.z == 1);
    CHECK(k.view.target_size_x == 640 && k.view.target_size_y == 360 && near_f(k.view.target_aspect, 640.0f / 360.0f, 1e-6f));
    int camera = -1, set = -1;
    frame_graph_camera(g, &camera, &set);
    CHECK(camera == 0 && set == 0);
  }
  frame_graph_free(g);
  build_free(&b);
  return failures;
}

/* Clip: active only inside [StartTime, StartTime+Length) of the base time; Transform, Prepare and Render stop at an inactive one */
static int check_clip(void)
{
  int failures = 0;
  uint32_t nc = 0;
  const setting clip[] = { { "StartTime", 4, 0, 1, 0 }, { "Length", 8, 0, 1, 0 } };
  const dop ops[] = {
    ONE_MESH,
    LOAD("ld", 0, 0),
    { "tr", "Transform", "Wz4Render", 0, 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
    { "cl", "Clip", "Wz4Render", 0, 2, 1, NULL, 0, NULL, class_words("Clip", "Wz4Render", clip, 2, &nc), nc, NULL, 0 },
    { "root", "Render", "Wz4Render", 0, 3, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
  };
  built_doc b;
  build_doc(&b, ops, 5);
  frame_graph *g = NULL;
  char err[256];
  CHECK(make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
  if (g) {
    const struct {
      double beat;
      int draws;
    } t[] = { { 0, 0 }, { 3.99, 0 }, { 4, 1 }, { 7, 1 }, { 11.99, 1 }, { 12, 0 }, { 100, 0 } };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
      counts k;
      frame_sink s = counting_sink(&k);
      CHECK(frame_run(g, (int32_t)(t[i].beat * 65536.0), 1280, 720, &s) == FRAME_OK);
      CHECK(k.draws == t[i].draws && k.preps == t[i].draws && k.controls == 1);
    }
  }
  frame_graph_free(g);
  build_free(&b);
  return failures;
}

/* cameras: the viewport a camera builds; one over a post effect that needs a z pass; one that is rendered for its depth only */
static int check_cameras(void)
{
  int failures = 0;
  uint32_t ncam = 0;
  const setting cam[] = { { "Mode", 0, 1, 0, 0 },    { "Position", 1, 0, 1, 0 }, { "Position", 2, 0, 1, 1 }, { "Position", 3, 0, 1, 2 },
                          { "Rot", 0.25f, 0, 1, 1 }, { "Zoom", 2, 0, 1, 0 },     { "Tilt", 0, 0, 1, 0 } };
  /* a camera over a mesh */
  {
    const dop ops[] = {
      ONE_MESH,
      LOAD("ld", 0, 0),
      { "tr", "Transform", "Wz4Render", 0, 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
      { "cam", "Camera", "Wz4Render", 0, 2, 1, NULL, 1, NULL, class_words("Camera", "Wz4Render", cam, 7, &ncam), ncam, NULL, 0 },
      { "root", "Render", "Wz4Render", 0, 3, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
    };
    built_doc b;
    build_doc(&b, ops, 5);
    frame_graph *g = NULL;
    char err[256];
    const frame_result r = make_graph(&b, "root", &g, err, sizeof err);
    if (r != FRAME_OK) printf("%s: %s\n", frame_result_string(r), err);
    CHECK(r == FRAME_OK && g);
    if (g) {
      counts k;
      frame_sink s = counting_sink(&k);
      CHECK(frame_run(g, 0, 1280, 720, &s) == FRAME_OK);
      CHECK(k.controls == 1 && k.draws == 1 && k.main_passes == 1 && k.z_passes == 0);
      CHECK(k.last_clear_flags == (FRAME_CLEAR_ALL | FRAME_CLEAR_SCISSOR) && k.last_clear_color == 0xff000000u);
      CHECK(g_v3_equal(k.view.camera.l, g_v3_make(1, 2, 3)));
      CHECK(k.view.zoom_y == 2.0f && near_f(k.view.zoom_x, 2.0f * 720.0f / 1280.0f, 1e-6f));
      CHECK(k.view.target_size_x == 1280 && k.view.target_size_y == 720 && k.view.target[2] == 1280 && k.view.target[3] == 720);
      /* the quarter turn about y: the camera's k axis is +x */
      CHECK(near_f(k.view.camera.k.x, 1, 1e-5f) && near_f(k.view.camera.k.z, 0, 1e-5f));
      int camera = 0, set = 0;
      frame_graph_camera(g, &camera, &set);
      CHECK(camera == 1 && set == 1);
      /* another target size: the aspect and the target follow */
      CHECK(frame_run(g, 0, 100, 400, &s) == FRAME_OK && k.view.zoom_x == 2.0f && near_f(k.view.zoom_y, 2.0f * 100.0f / 400.0f, 1e-6f));
    }
    frame_graph_free(g);
    build_free(&b);
  }
  /* the other camera modes: look-at with a tilt (a roll about the look axis), and a target at a distance behind a turn */
  {
    uint32_t n0 = 0, n2 = 0;
    const setting m0[] = { { "Mode", 0, 0, 0, 0 },        { "Target", 1, 0, 1, 0 },   { "Target", 0, 0, 1, 1 },   { "Target", 0, 0, 1, 2 },
                           { "Position", 0, 0, 1, 0 },    { "Position", 0, 0, 1, 1 }, { "Position", 0, 0, 1, 2 }, { "Tilt", 0.25f, 0, 1, 0 },
                           { "ClipNear", 0.5f, 0, 1, 0 }, { "ClipFar", 100, 0, 1, 0 } };
    const setting m2[] = { { "Mode", 0, 2, 0, 0 },   { "Target", 4, 0, 1, 0 },   { "Target", 5, 0, 1, 1 },
                           { "Target", 6, 0, 1, 2 }, { "Distance", 3, 0, 1, 0 }, { "Tilt", 0, 0, 1, 0 } };
    const dop ops[] = {
      { "cam0", "Camera", "Wz4Render", 0, 0, 1, NULL, 1, NULL, class_words("Camera", "Wz4Render", m0, 10, &n0), n0, NULL, 0 },
      { "cam2", "Camera", "Wz4Render", 1, 0, 1, NULL, 1, NULL, class_words("Camera", "Wz4Render", m2, 6, &n2), n2, NULL, 0 },
      { "root", "Render", "Wz4Render", 0, 1, 2, NULL, 0, NULL, NULL, 0, NULL, 0 },
    };
    built_doc b;
    build_doc(&b, ops, 3);
    frame_graph *g = NULL;
    char err[256];
    CHECK(make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
    if (g) {
      views seen;
      memset(&seen, 0, sizeof seen);
      frame_sink s;
      memset(&s, 0, sizeof s);
      s.user = &seen;
      s.control = v_control;
      CHECK(frame_run(g, 0, 1280, 720, &s) == FRAME_OK && seen.n == 2);
      if (seen.n == 2) {
        const g_viewport *v0 = &seen.v[0], *v2 = &seen.v[1];
        /* look-at from the origin to +x: k is +x, the tilt of a quarter turn rolls i and j about it, and k stays (a roll in camera space) */
        CHECK(near_f(v0->camera.k.x, 1, 1e-6f) && near_f(v0->camera.k.y, 0, 1e-6f) && near_f(v0->camera.k.z, 0, 1e-6f));
        CHECK(near_f(g_v3_dot(v0->camera.i, v0->camera.k), 0, 1e-6f) && near_f(g_v3_length(v0->camera.i), 1, 1e-6f) && near_f(fabsf(v0->camera.i.y), 1, 1e-5f));
        CHECK(v0->clip_near == 0.5f && v0->clip_far == 100.0f);
        /* Mode 2: no rotation, so the camera is Distance behind the target along z */
        CHECK(near_f(v2->camera.l.x, 4, 1e-6f) && near_f(v2->camera.l.y, 5, 1e-6f) && near_f(v2->camera.l.z, 3, 1e-6f) && near_f(v2->camera.k.z, 1, 1e-6f));
      }
    }
    frame_graph_free(g);
    build_free(&b);
  }
  /* an SSAO inside a camera: the camera renders a z pass first, then the main pass, and the effect runs in the main pass only */
  {
    const dop ops[] = {
      ONE_MESH,
      LOAD("ld", 0, 0),
      { "tr", "Transform", "Wz4Render", 0, 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
      { "ssao", "SSAO", "Wz4Render", 0, 2, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
      { "cam", "Camera", "Wz4Render", 0, 3, 1, NULL, 1, NULL, NULL, 0, NULL, 0 },
      { "root", "Render", "Wz4Render", 0, 4, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
    };
    built_doc b;
    build_doc(&b, ops, 6);
    frame_graph *g = NULL;
    char err[256];
    CHECK(make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
    if (g) {
      counts k;
      frame_sink s = counting_sink(&k);
      CHECK(frame_run(g, 0, 1280, 720, &s) == FRAME_OK);
      CHECK(k.controls == 1 && k.zonly_controls == 0 && k.z_passes == 1 && k.main_passes == 1 && k.effects == 1 && k.draws == 2);
      CHECK(k.last_render_flags == (FRAME_RF_MAIN | FRAME_RF_Z | FRAME_RF_ZLOWRES));
    }
    frame_graph_free(g);
    build_free(&b);
  }
  /* an SSAO that is simulated before a camera: the camera sees the z flag and renders for depth only (RenderControlZ) */
  {
    const dop ops[] = {
      ONE_MESH,
      LOAD("la", 0, 0),
      LOAD("lb", 1, 0),
      { "ta", "Transform", "Wz4Render", 0, 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
      { "tb", "Transform", "Wz4Render", 1, 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
      { "ssao", "SSAO", "Wz4Render", 0, 2, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
      { "cam", "Camera", "Wz4Render", 1, 2, 1, NULL, 1, NULL, NULL, 0, NULL, 0 },
      { "root", "Render", "Wz4Render", 0, 3, 2, NULL, 0, NULL, NULL, 0, NULL, 0 },
    };
    built_doc b;
    build_doc(&b, ops, 8);
    frame_graph *g = NULL;
    char err[256];
    CHECK(make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
    if (g) {
      counts k;
      frame_sink s = counting_sink(&k);
      CHECK(frame_run(g, 0, 1280, 720, &s) == FRAME_OK);
      CHECK(k.controls == 1 && k.zonly_controls == 1 && k.zonly_passes == 1 && k.main_passes == 0 && k.z_passes == 0 && k.draws == 1 && k.effects == 0);
      CHECK(k.last_clear_flags == 0);
    }
    frame_graph_free(g);
    build_free(&b);
  }
  return failures;
}

/* Layer2D: the quad on the screen from the parameters, the texture and the target */
static int check_layer(void)
{
  int failures = 0;
  const dop ops[] = {
    { "bmp", "Flat", "GenBitmap", 0, 0, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
    { "l", "Layer2D", "Wz4Render", 0, 1, 1, NULL, 2, NULL, NULL, 0, NULL, 0 },
    { "root", "Render", "Wz4Render", 0, 2, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
  };
  built_doc b;
  build_doc(&b, ops, 3);
  frame_graph *g = NULL;
  char err[256];
  const frame_result r = make_graph(&b, "root", &g, err, sizeof err);
  if (r != FRAME_OK) printf("%s: %s\n", frame_result_string(r), err);
  CHECK(r == FRAME_OK && g);
  if (g) {
    counts k;
    frame_sink s = counting_sink(&k);
    CHECK(frame_run(g, 0, 640, 360, &s) == FRAME_OK);
    CHECK(k.quads == 1 && k.layers == 1 && k.controls == 1);
    /* a square of the screen's height, centred: 180..500 x 0..360 (the defaults: square, centre 0.5, align centre/centre, size 1) */
    CHECK(near_f(k.quad[0], 140, 1e-3f) && near_f(k.quad[2], 500, 1e-3f) && near_f(k.quad[1], 0, 1e-3f) && near_f(k.quad[3], 360, 1e-3f));
    CHECK(k.quad[4] == 0 && k.quad[6] == 1 && k.quad[5] == 0 && k.quad[7] == 1); /* the whole texture */
    CHECK(frame_run(g, 0, 360, 640, &s) == FRAME_OK);                            /* a portrait target: the square is as wide as the screen */
    CHECK(near_f(k.quad[2] - k.quad[0], 360, 1e-3f) && near_f(k.quad[3] - k.quad[1], 360, 1e-3f));
  }
  frame_graph_free(g);
  g_tex_fail = 1;
  CHECK(make_graph(&b, "root", &g, err, sizeof err) == FRAME_ERR_FORMAT && g == NULL && strstr(err, "texture"));
  g_tex_fail = 0;
  build_free(&b);
  return failures;
}

/* more wiring: a single child hands its renderpass on, an Add with a script does not collapse, 257 children saturate the number, a DAG that is
   deeper through a second path than through the first, a type that cannot be converted */
static int check_wiring_more(void)
{
  int failures = 0;
  char err[256];
  frame_graph *g = NULL;
  built_doc b;
  {
    uint32_t n3 = 0;
    const setting r3[] = { { "Renderpass", 0, 3, 0, 0 } };
    const dop ops[] = {
      { "t1", "Transform", "Wz4Render", 0, 0, 1, NULL, 0, NULL, class_words("Transform", "Wz4Render", r3, 1, &n3), n3, NULL, 0 },
      { "t2", "Transform", "Wz4Render", 0, 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
      { "add", "Render", "Wz4Render", 0, 2, 1, NULL, 0, "x = 1;", NULL, 0, NULL, 0 },
      { "root", "Render", "Wz4Render", 0, 3, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
    };
    build_doc(&b, ops, 4);
    CHECK(make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
    if (g) {
      const frame_node *root = frame_graph_root(g);
      CHECK(root->n_childs == 1 && root->childs[0]->kind == FRAME_ADD && !root->childs[0]->may_collapse && root->childs[0]->n_childs == 1);
      const frame_node *t2 = root->childs[0]->childs[0];
      CHECK(t2->kind == FRAME_TRANSFORM && t2->n_childs == 1 && t2->renderpass == 3 &&
            root->childs[0]->renderpass == 3); /* an only child hands its renderpass up */
    }
    frame_graph_free(g);
    g = NULL;
    build_free(&b);
  }
  /* 300 children of the root (five Adds of sixty collapse into it) and one of renderpass 1 first of all: the number saturates at 255, so that child
     (key 256) comes after them all */
  {
    enum { N = 300, G = 60 };
    uint32_t n1 = 0;
    const setting r1[] = { { "Renderpass", 0, 1, 0, 0 } };
    dop *ops = (dop *)calloc(N + N / G + 2, sizeof(dop));
    char (*nm)[12] = (char (*)[12])calloc(N + N / G + 2, 12);
    int n = 0;
    snprintf(nm[n], 12, "t0");
    const dop first = { nm[n], "Transform", "Wz4Render", 0, 1, 1, NULL, 0, NULL, class_words("Transform", "Wz4Render", r1, 1, &n1), n1, NULL, 0 };
    ops[n++] = first;
    for (int i = 1; i <= N; i++) {
      snprintf(nm[n], 12, "t%d", i);
      const dop d = { nm[n], "Transform", "Wz4Render", i, 0, 1, NULL, 0, NULL, NULL, 0, NULL, 0 };
      ops[n++] = d;
    }
    for (int g2 = 0; g2 < N / G; g2++) {
      snprintf(nm[n], 12, "a%d", g2);
      const dop d = { nm[n], "Render", "Wz4Render", 1 + g2 * G, 1, G, NULL, 0, NULL, NULL, 0, NULL, 0 };
      ops[n++] = d;
    }
    const dop root = { "root", "Render", "Wz4Render", 0, 2, N + 1, NULL, 0, NULL, NULL, 0, NULL, 0 };
    ops[n++] = root;
    build_doc(&b, ops, n);
    CHECK(b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
    if (g) {
      const frame_node *r = frame_graph_root(g);
      CHECK(r->n_childs == N + 1 && r->childs[N]->op == wz4_find_store(b.doc, "t0"));
      CHECK(r->childs[0]->op == wz4_find_store(b.doc, "t1") && r->childs[N - 1]->op == wz4_find_store(b.doc, "t300") &&
            r->childs[254]->op == wz4_find_store(b.doc, "t255"));
    }
    frame_graph_free(g);
    g = NULL;
    build_free(&b);
    free(ops);
    free(nm);
  }
  /* a node that is shallow along the first path and deep along the second: 255 transforms over a Load of x, and x beside them */
  {
    enum { CHAIN = 255 };
    dop *ops = (dop *)calloc(CHAIN + 3, sizeof(dop));
    char (*nm)[12] = (char (*)[12])calloc(CHAIN + 3, 12);
    int n = 0;
    const dop x = { "x", "Transform", "Wz4Render", 0, CHAIN, 1, NULL, 0, NULL, NULL, 0, NULL, 0 };
    ops[n++] = x;
    const dop lx = { "lx", "Load", "AnyType", 5, 0, 1, "x", 0, NULL, NULL, 0, NULL, 0 };
    ops[n++] = lx;
    for (int i = 1; i <= CHAIN; i++) {
      snprintf(nm[i], 12, "c%d", i);
      const dop d = { nm[i], "Transform", "Wz4Render", 5, i, 1, NULL, 0, NULL, NULL, 0, NULL, 0 };
      ops[n++] = d;
    }
    const dop root = { "root", "Render", "Wz4Render", 0, CHAIN + 1, 6, NULL, 0, NULL, NULL, 0, NULL, 0 };
    ops[n++] = root;
    build_doc(&b, ops, n);
    CHECK(b.doc != NULL);
    const frame_result r = make_graph(&b, "root", &g, err, sizeof err);
    CHECK(r == FRAME_ERR_LIMIT && g == NULL && strstr(err, "deep")); /* 257 levels along the second path */
    build_free(&b);
    free(ops);
    free(nm);
  }
  /* an input of a type nothing converts to a render node */
  {
    const dop ops[] = {
      { "bmp", "Flat", "GenBitmap", 0, 0, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
      { "root", "Transform", "Wz4Render", 0, 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
    };
    build_doc(&b, ops, 2);
    CHECK(b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_ERR_FORMAT && g == NULL && strstr(err, "type"));
    build_free(&b);
  }
  return failures;
}

/* the animation scripts inside a frame: `time`, the siblings' protected scopes, nested clips (offset time, local time) */
static int check_frame_scripts(void)
{
  int failures = 0;
  char err[256];
  frame_graph *g = NULL;
  built_doc b;
  /* two children of the root: A writes `time`, B is a clip that enables itself when time > 0.5 (the writes are undone after A) */
  {
    const dop ops[] = {
      ONE_MESH,
      LOAD("ld", 1, 0),
      { "tb", "Transform", "Wz4Render", 1, 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
      { "ta", "Transform", "Wz4Render", 0, 2, 1, NULL, 0, "time = 0.9;", NULL, 0, NULL, 0 },
      { "cb", "Clip", "Wz4Render", 1, 2, 1, NULL, 0, "enable = time > 0.5;", NULL, 0, NULL, 0 },
      { "root", "Render", "Wz4Render", 0, 3, 2, NULL, 0, NULL, NULL, 0, NULL, 0 },
    };
    build_doc(&b, ops, 6);
    CHECK(b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
    if (g) {
      counts k;
      frame_sink s = counting_sink(&k);
      const struct {
        int32_t tb;
        int draws;
      } t[] = { { 0, 0 },               /* time is 0: the clip disables itself; A's write did not leak */
                { 10 * 65536, 1 },      /* time is 10/16 */
                { 4 * 65536, 0 },       /* 4/16 */
                { 8 * 65536, 0 },       /* exactly 0.5 */
                { 8 * 65536 + 1, 1 } }; /* just above */
      for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        memset(&k, 0, sizeof k);
        CHECK(frame_run(g, t[i].tb, 640, 360, &s) == FRAME_OK && k.draws == t[i].draws);
      }
    }
    frame_graph_free(g);
    g = NULL;
    build_free(&b);
  }
  /* a clip that offsets the time (global, flag 1) around a clip in local time (flag 4) */
  {
    uint32_t n1 = 0, n2 = 0;
    const setting outer[] = { { "StartTime", 4, 0, 1, 0 }, { "Length", 8, 0, 1, 0 }, { "Flags", 0, 1, 0, 0 } };
    const setting inner[] = { { "StartTime", 0, 0, 1, 0 }, { "Length", 3, 0, 1, 0 }, { "Flags", 0, 4, 0, 0 }, { "LocalOffset", 0, 0, 1, 0 } };
    const dop ops[] = {
      ONE_MESH,
      LOAD("ld", 0, 0),
      { "tr", "Transform", "Wz4Render", 0, 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
      { "c2", "Clip", "Wz4Render", 0, 2, 1, NULL, 0, NULL, class_words("Clip", "Wz4Render", inner, 4, &n2), n2, NULL, 0 },
      { "c1", "Clip", "Wz4Render", 0, 3, 1, NULL, 0, NULL, class_words("Clip", "Wz4Render", outer, 3, &n1), n1, NULL, 0 },
      { "root", "Render", "Wz4Render", 0, 4, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
    };
    build_doc(&b, ops, 6);
    CHECK(b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
    if (g) {
      /* the inner clip sees local time = base - 4 (the outer clip's start): active from beat 4 up to, not including, beat 7 */
      const struct {
        double beat;
        int draws;
      } t[] = { { 3.9, 0 }, { 4, 1 }, { 5, 1 }, { 6.9, 1 }, { 7, 0 }, { 8, 0 }, { 13, 0 } };
      for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        counts k;
        frame_sink s = counting_sink(&k);
        CHECK(frame_run(g, (int32_t)(t[i].beat * 65536.0), 640, 360, &s) == FRAME_OK && k.draws == t[i].draws);
      }
    }
    frame_graph_free(g);
    g = NULL;
    build_free(&b);
  }
  return failures;
}

/* camera flags: what is handed to the player, orthogonal, and Layer2D sized from the image */
static int check_camera_flags_and_layers(void)
{
  int failures = 0;
  char err[256];
  frame_graph *g = NULL;
  built_doc b;
  const struct {
    int32_t clear;
    int set;
    int ortho;
  } cases[] = { { 3, 1, 0 }, { 0x23, 0, 0 }, { 0x43, 0, 0 }, { 0x13, 1, 1 }, { 0x93, 1, 1 } };
  for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
    uint32_t n = 0;
    const setting st[] = { { "Clear", 0, cases[i].clear, 0, 0 } };
    const dop ops[] = {
      { "cam", "Camera", "Wz4Render", 0, 0, 1, NULL, 1, NULL, class_words("Camera", "Wz4Render", st, 1, &n), n, NULL, 0 },
      { "root", "Render", "Wz4Render", 0, 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
    };
    build_doc(&b, ops, 2);
    CHECK(b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
    if (g) {
      views v;
      memset(&v, 0, sizeof v);
      frame_sink s;
      memset(&s, 0, sizeof s);
      s.user = &v;
      s.control = v_control;
      CHECK(frame_run(g, 0, 640, 360, &s) == FRAME_OK && v.n == 1);
      int camera = 0, set = 0;
      frame_graph_camera(g, &camera, &set);
      CHECK(camera == 1 && set == cases[i].set);
      CHECK((v.v[0].orthogonal == G_VO_ORTHOGONAL) == cases[i].ortho);
    }
    frame_graph_free(g);
    g = NULL;
    build_free(&b);
  }
  /* Layer2D from the image: the size reference is the image (aspect 2|4): 64x32 against a document screen of 720 high */
  {
    uint32_t n = 0;
    const setting st[] = { { "Aspect", 0, 6, 0, 0 } };
    const dop ops[] = {
      { "bmp", "Flat", "GenBitmap", 0, 0, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
      { "l", "Layer2D", "Wz4Render", 0, 1, 1, NULL, 2, NULL, class_words("Layer2D", "Wz4Render", st, 1, &n), n, NULL, 0 },
      { "root", "Render", "Wz4Render", 0, 2, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
    };
    build_doc(&b, ops, 3);
    CHECK(b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
    if (g) {
      counts k;
      frame_sink s = counting_sink(&k);
      CHECK(frame_run(g, 0, 640, 360, &s) == FRAME_OK && k.quads == 1);
      /* sizeY = 360 * 32 / 720 = 16, sizeX = 16 * (64/32) = 32 */
      CHECK(near_f(k.quad[2] - k.quad[0], 32, 1e-3f) && near_f(k.quad[3] - k.quad[1], 16, 1e-3f));
    }
    frame_graph_free(g);
    g = NULL;
    build_free(&b);
  }
  return failures;
}

/* the nodes' passes: the light nodes render no children, a layer draws once (not in the z pass), Bloom with UseZBuf asks for z only */
static int check_passes(void)
{
  int failures = 0;
  char err[256];
  frame_graph *g = NULL;
  built_doc b;
  {
    const dop ops[] = {
      ONE_MESH,
      LOAD("ld", 0, 0),
      { "tr", "Transform", "Wz4Render", 0, 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
      { "ml", "ModLight", "Wz4Render", 0, 2, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
      { "root", "Render", "Wz4Render", 0, 3, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
    };
    build_doc(&b, ops, 5);
    CHECK(b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
    if (g) {
      counts k;
      frame_sink s = counting_sink(&k);
      CHECK(frame_run(g, 0, 640, 360, &s) == FRAME_OK && k.preps == 1 && k.draws == 0); /* prepared (Prepare goes through) but not rendered */
    }
    frame_graph_free(g);
    g = NULL;
    build_free(&b);
  }
  {
    const dop ops[] = {
      { "bmp", "Flat", "GenBitmap", 0, 0, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },    { "l", "Layer2D", "Wz4Render", 0, 1, 1, NULL, 2, NULL, NULL, 0, NULL, 0 },
      { "ssao", "SSAO", "Wz4Render", 0, 2, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },   { "cam", "Camera", "Wz4Render", 0, 3, 1, NULL, 1, NULL, NULL, 0, NULL, 0 },
      { "root", "Render", "Wz4Render", 0, 4, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
    };
    build_doc(&b, ops, 5);
    CHECK(b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
    if (g) {
      counts k;
      frame_sink s = counting_sink(&k);
      CHECK(frame_run(g, 0, 640, 360, &s) == FRAME_OK && k.z_passes == 1 && k.main_passes == 1 && k.layers == 1 && k.effects == 1);
    }
    frame_graph_free(g);
    g = NULL;
    build_free(&b);
  }
  {
    uint32_t n = 0;
    const setting st[] = { { "UseZBuf", 0, 1, 0, 0 } };
    const dop ops[] = {
      ONE_MESH,
      LOAD("ld", 0, 0),
      { "tr", "Transform", "Wz4Render", 0, 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
      { "bl", "Bloom", "Wz4Render", 0, 2, 1, NULL, 0, NULL, class_words("Bloom", "Wz4Render", st, 1, &n), n, NULL, 0 },
      { "cam", "Camera", "Wz4Render", 0, 3, 1, NULL, 1, NULL, NULL, 0, NULL, 0 },
      { "root", "Render", "Wz4Render", 0, 4, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
    };
    build_doc(&b, ops, 6);
    CHECK(b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
    if (g) {
      counts k;
      frame_sink s = counting_sink(&k);
      CHECK(frame_run(g, 0, 640, 360, &s) == FRAME_OK && k.z_passes == 1 && k.main_passes == 1 && k.last_render_flags == (FRAME_RF_MAIN | FRAME_RF_Z));
    }
    frame_graph_free(g);
    g = NULL;
    build_free(&b);
  }
  return failures;
}

/* what the four light nodes write into their environments, from parameters the production does not use (the formulas of the original, by hand) */
static int check_light_environments(void)
{
  int failures = 0;
  char err[256];
  frame_graph *g = NULL;
  built_doc b;
  uint32_t nl = 0, ne = 0, nm = 0, ns = 0;
  const setting light[] = {
    { "Index", 0, 1, 0, 0 },
    { "Ambient", 0, (int32_t)0xff204060u, 0, 0 },
    { "TransformEnable", 0, 1, 0, 0 },
    { "Trans", 1, 0, 1, 0 },
    { "Trans", 2, 0, 1, 1 },
    { "Trans", 3, 0, 1, 2 },
    { "Mode0", 0, 18, 0, 0 },
    { "Pos0", 0, 0, 1, 0 },
    { "Pos0", 0, 0, 1, 1 },
    { "Pos0", 0, 0, 1, 2 },
    { "Inner0", 0.2f, 0, 1, 0 },
    { "Outer0", 0.5f, 0, 1, 0 },
    { "ShadowSize0", 0, 10 | 0x10000, 0, 0 },
    { "ShadowFilter0", 8, 0, 1, 0 },
    { "Mode1", 0, 16, 0, 0 }, /* a shadow bit without a light type: no shadow */
    { "Mode2", 0, 1 | 128, 0, 0 },
    { "Dir2", 0, 0, 1, 0 },
    { "Dir2", -1, 0, 1, 1 },
    { "Dir2", 0, 0, 1, 2 }, /* a headlight: not transformed */
    { "LimitShadows", 0, 0x0305, 0, 0 },
  };
  const setting fog[] = {
    { "Index", 0, 2, 0, 0 },          { "Features", 0, 9, 0, 0 },       { "FogNear", 1, 0, 1, 0 },        { "FogFar", 0, 0, 1, 0 },
    { "GroundFogNear", 2, 0, 1, 0 },  { "GroundFogFar", 2, 0, 1, 0 },   { "GroundFogPlane", 0, 0, 1, 0 }, { "GroundFogPlane", 0, 0, 1, 1 },
    { "GroundFogPlane", 5, 0, 1, 2 }, { "GroundFogPlane", 2, 0, 1, 3 }, { "ClipEnable", 0, 5, 0, 0 },     { "Clip0", 0, 0, 1, 0 },
    { "Clip0", 2, 0, 1, 1 },          { "Clip0", 0, 0, 1, 2 },          { "Clip0", 7, 0, 1, 3 },          { "Clip1", 1, 0, 1, 0 },
    { "Clip2", 3, 0, 1, 0 },          { "Clip2", 0, 0, 1, 1 },          { "Clip2", 4, 0, 1, 2 },          { "Clip2", 1, 0, 1, 3 },
  };
  const setting misc[] = { { "Index", 0, 3, 0, 0 },   { "Color0", 0, (int32_t)0xff804020u, 0, 0 },
                           { "Amp0", 2, 0, 1, 0 },    { "Vector1", 1, 0, 1, 0 },
                           { "Vector1", 2, 0, 1, 1 }, { "Vector1", 3, 0, 1, 2 } };
  const setting slice[] = {
    { "Index", 0, 4, 0, 0 },
    { "Pos2", 1, 0, 1, 0 },
    { "Pos2", 2, 0, 1, 1 },
    { "Pos2", 3, 0, 1, 2 },
    { "Size2", 4, 0, 1, 0 },
    { "ClipPhase", 1, 0, 1, 0 },
    { "ClipSize", 2, 0, 1, 0 },
    { "ColPhase", 3, 0, 1, 0 },
    { "ColSize", 4, 0, 1, 0 },
    { "Amp", 5, 0, 1, 0 },
    { "Bias", 6, 0, 1, 0 },
    { "TexAmp", 7, 0, 1, 0 },
    { "Color", 0, (int32_t)0xff0000ffu, 0, 0 },
  };
  const dop ops[] = {
    { "ml", "ModLight", "Wz4Render", 0, 0, 1, NULL, 0, NULL, class_words("ModLight", "Wz4Render", light, NSET(light), &nl), nl, NULL, 0 },
    { "me", "ModLightEnv", "Wz4Render", 1, 0, 1, NULL, 0, NULL, class_words("ModLightEnv", "Wz4Render", fog, NSET(fog), &ne), ne, NULL, 0 },
    { "mm", "ModMisc", "Wz4Render", 2, 0, 1, NULL, 0, NULL, class_words("ModMisc", "Wz4Render", misc, NSET(misc), &nm), nm, NULL, 0 },
    { "ms", "ModSlice", "Wz4Render", 3, 0, 1, NULL, 0, NULL, class_words("ModSlice", "Wz4Render", slice, NSET(slice), &ns), ns, NULL, 0 },
    { "root", "Render", "Wz4Render", 0, 1, 4, NULL, 0, NULL, NULL, 0, NULL, 0 },
  };
  build_doc(&b, ops, 5);
  CHECK(b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
  if (g) {
    CHECK(frame_run(g, 0, 640, 360, NULL) == FRAME_OK);
    const frame_lightenv *e = frame_graph_lightenvs(g);
    /* light environment 1: ModLight */
    const frame_lightenv *l = &e[1];
    CHECK(l->ambient.x == (float)0x20 / 255.0f && l->ambient.y == (float)0x40 / 255.0f && l->ambient.z == (float)0x60 / 255.0f);
    CHECK(l->lights[0].mode == 18 && l->point_light == 1 && l->dir_light == 4 && l->spot_light == 0);
    CHECK(l->shadow == 1 && l->shadow_ord == 1 && l->shadow_rand == 0); /* light 1 asked for a shadow without being a light */
    CHECK(g_v3_equal(l->lights[0].ws_pos, g_v3_make(1, 2, 3)) && g_v3_equal(l->lights[0].ws_pos_, l->lights[0].ws_pos)); /* moved by the transform */
    CHECK(l->lights[2].ws_dir.x == 0 && l->lights[2].ws_dir.y == 1 && l->lights[2].ws_dir.z == 0); /* the headlight keeps its direction (negated and unit) */
    CHECK(l->lights[0].inner == 0.5f && l->lights[0].outer == 0.5f);
    CHECK(l->lights[0].sm_filter == 8.0f / 1024.0f && l->lights[0].sm_size == (10 | 0x10000));
    CHECK(l->limit_shadow == 5 && l->limit_shadow_flags == 3);
    /* environment 2: ModLightEnv */
    const frame_lightenv *f = &e[2];
    CHECK(f->features == 9 && f->fog_add == -1.0f && f->fog_mul == 1.0f / 0.001f && f->ground_fog_add == -2.0f && f->ground_fog_mul == 1.0f / 0.001f);
    CHECK(f->ws_ground_fog_plane.z == 1.0f && f->ws_ground_fog_plane.w == 2.0f);
    CHECK(f->clip[0].x == 0 && f->clip[0].y == 1 && f->clip[0].w == 7);
    CHECK(f->clip[1].x == 0 && f->clip[1].w == 1); /* disabled: the default plane */
    CHECK(near_f(f->clip[2].x, 0.6f, 1e-6f) && near_f(f->clip[2].z, 0.8f, 1e-6f) && f->clip[2].w == 1 && f->clip[3].w == 1 && f->clip[3].x == 0);
    /* environment 3: ModMisc */
    const frame_lightenv *m = &e[3];
    CHECK(m->color[0].x == (float)0x80 / 255.0f * 2.0f && m->color[0].y == (float)0x40 / 255.0f * 2.0f && m->color[0].z == (float)0x20 / 255.0f * 2.0f);
    CHECK(m->vector[1].x == 1 && m->vector[1].y == 2 && m->vector[1].z == 3 && m->vector[1].w == 0);
    /* environment 4: ModSlice */
    const frame_lightenv *sl = &e[4];
    CHECK(sl->vector[2].x == 1 && sl->vector[2].y == 2 && sl->vector[2].z == 3 && sl->vector[2].w == 4);
    CHECK(sl->vector[4].x == 1 && sl->vector[4].y == 2 && sl->vector[4].z == 3 && sl->vector[4].w == 4);
    CHECK(sl->vector[5].x == 5 && sl->vector[5].y == 6 && sl->vector[5].z == 7 && sl->color[0].z == 1.0f && sl->color[0].x == 0);
    /* an environment nothing wrote is the reset one, aimed against the default camera (BeginShow) */
    CHECK(e[7].lights[0].col_front.x == 1 && e[7].dir_light == 1 && e[7].lights[0].mode == 1 && e[7].lights[0].ws_dir.z == -1);
  }
  frame_graph_free(g);
  g = NULL;
  build_free(&b);
  return failures;
}

/* Beat: the byte pattern of the array becomes a spline (RNBeat::Init), checked against keys worked out by hand from the original's code. The production's own
   Beat has an empty pattern; these are the branches it does not reach. Also the camera that follows a spline of five channels. */
typedef struct beat_case {
  int32_t mode;
  float attack, release, att1, rel1;
  uint8_t bytes[16];
  int n_keys;
  script_key keys[32];
  int spline_mode;
} beat_case;

static const script_spline *beat_spline(const frame_graph *g)
{
  for (uint32_t i = 0; i < frame_graph_node_count(g); i++)
    if (frame_graph_node(g, i)->kind == FRAME_BEAT) return frame_graph_node(g, i)->spline;
  return NULL;
}

static int check_beat_and_spline(void)
{
  int failures = 0;
  char err[256];
  const beat_case cases[] = {
    /* the production's: nothing in the pattern */
    { 0, 0, 1, 1, 1, { 0 }, 0, { { 0, 0 } }, SCRIPT_SPLINE_LINEAR },
    /* preattack: a level at beat 0 and beat 3 */
    { 0, 0, 1, 1, 1, { 1, 0, 0, 2 }, 7, { { -1000, 0 }, { 0, 0 }, { 0, 0.5f }, { 0.5f, 0 }, { 3, 0 }, { 3, 1 }, { 4, 0 } }, SCRIPT_SPLINE_LINEAR },
    /* normal attack mode (16) with an attack of 0.5 */
    { 16, 0.5f, 1, 1, 1, { 1 }, 5, { { -1000, 0 }, { 0, 0 }, { 0.25f, 0.5f }, { 0.25f, 0.5f }, { 0.75f, 0 } }, SCRIPT_SPLINE_LINEAR },
    /* an attack that is still running when the next level comes (t1 == t0): the second one is ignored */
    { 16, 2, 1, 1, 1, { 1, 2 }, 5, { { -1000, 0 }, { 0, 0 }, { 1, 0.5f }, { 1, 0.5f }, { 1.5f, 0 } }, SCRIPT_SPLINE_LINEAR },
    /* a lower level while the last one is still dying away: the attack time is never negative */
    { 16, 1, 4, 1, 1, { 2, 0, 1 }, 8, { { -1000, 0 }, { 0, 0 }, { 1, 1 }, { 1, 1 }, { 2, 0.75f }, { 2, 0.5f }, { 2, 0.5f }, { 4, 0 } }, SCRIPT_SPLINE_LINEAR },
    /* individual attacks and releases (32) */
    { 48, 0.5f, 1, 2, 2, { 1 }, 5, { { -1000, 0 }, { 0, 0 }, { 0.5f, 0.5f }, { 0.5f, 0.5f }, { 1.5f, 0 } }, SCRIPT_SPLINE_LINEAR },
    /* a loop: 0x41 starts it, 0x80 ends it, so level 1 repeats every second beat to the end of the 16 */
    { 1, 0, 1, 1, 1, { 0x41, 0x80 }, 25, { { -1000, 0 }, { 0, 0 }, { 0, 0.5f }, { 0.5f, 0 }, { 2, 0 }, { 2, 0.5f } }, SCRIPT_SPLINE_HERMITE },
  };
  for (size_t ci = 0; ci < sizeof cases / sizeof cases[0]; ci++) {
    const beat_case *bc = &cases[ci];
    uint32_t nb = 0;
    const setting st[] = { { "Tempo", 0, 0, 0, 0 },       { "Mode", 0, bc->mode, 0, 0 }, { "Attack", bc->attack, 0, 1, 0 }, { "Release", bc->release, 0, 1, 0 },
                           { "Att1", bc->att1, 0, 1, 0 }, { "Rel1", bc->rel1, 0, 1, 0 }, { "Levels", 0, 2, 0, 0 } };
    uint32_t arr[4];
    for (int w = 0; w < 4; w++)
      arr[w] =
        (uint32_t)bc->bytes[4 * w] | ((uint32_t)bc->bytes[4 * w + 1] << 8) | ((uint32_t)bc->bytes[4 * w + 2] << 16) | ((uint32_t)bc->bytes[4 * w + 3] << 24);
    const dop ops[] = {
      { "tr", "Transform", "Wz4Render", 0, 0, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
      { "bt", "Beat", "Wz4Render", 0, 1, 1, NULL, 0, "beat", class_words("Beat", "Wz4Render", st, NSET(st), &nb), nb, arr, 1 },
      { "root", "Render", "Wz4Render", 0, 2, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
    };
    built_doc b;
    build_doc(&b, ops, 3);
    frame_graph *g = NULL;
    CHECK(b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
    const script_spline *sp = g ? beat_spline(g) : NULL;
    CHECK(sp != NULL);
    if (sp) {
      CHECK(sp->count == 1 && sp->mode == bc->spline_mode && sp->curves[0].count == bc->n_keys);
      int same = sp->curves[0].count == bc->n_keys;
      for (int k = 0; same && k < bc->n_keys && k < 32 && bc->keys[k].time != 0 + 99999; k++) {
        if (ci == 6 && k >= 6) break; /* the loop: only the start and the last key are pinned below */
        same = sp->curves[0].keys[k].time == bc->keys[k].time && sp->curves[0].keys[k].value == bc->keys[k].value;
      }
      CHECK(same);
      if (ci == 6 && sp->curves[0].count == 25) CHECK(sp->curves[0].keys[24].time == 14.5f && sp->curves[0].keys[24].value == 0);
      CHECK(sp->max_time == 16.0f);
    }
    frame_graph_free(g);
    build_free(&b);
  }
  /* a camera that follows a spline of five channels: position and no zoom (the zoom is the 7th channel), so the camera's own Zoom stays */
  {
    uint32_t nc = 0, ns = 0;
    const setting cam[] = { { "Mode", 0, 3, 0, 0 }, { "Zoom", 2, 0, 1, 0 } };
    const setting spl[] = { { "Dimensions", 0, 4, 0, 0 }, { "Spline", 0, 1, 0, 0 }, { "MaxTime", 1, 0, 1, 0 }, { "GrabCamMode", 0, 2, 0, 0 } };
    uint32_t keys[5 * 4];
    const float val[5] = { 1, 2, 3, 0, 0 };
    for (int c = 0; c < 5; c++) {
      keys[c * 4 + 0] = fbits(0);
      keys[c * 4 + 1] = (uint32_t)c;
      keys[c * 4 + 2] = fbits(val[c]);
      keys[c * 4 + 3] = 0;
    }
    const dop ops[] = {
      { "cam", "Camera", "Wz4Render", 0, 0, 1, NULL, 1, "\x01path", class_words("Camera", "Wz4Render", cam, NSET(cam), &nc), nc, NULL, 0 },
      { "sp", "Spline", "Wz4Render", 0, 1, 1, NULL, 0, "path", class_words("Spline", "Wz4Render", spl, NSET(spl), &ns), ns, keys, 5 },
      { "root", "Render", "Wz4Render", 0, 2, 1, NULL, 0, NULL, NULL, 0, NULL, 0 },
    };
    built_doc b;
    build_doc(&b, ops, 3);
    frame_graph *g = NULL;
    const frame_result r = make_graph(&b, "root", &g, err, sizeof err);
    if (r != FRAME_OK) printf("%s: %s\n", frame_result_string(r), err);
    CHECK(r == FRAME_OK && g);
    if (g) {
      views v;
      memset(&v, 0, sizeof v);
      frame_sink s;
      memset(&s, 0, sizeof s);
      s.user = &v;
      s.control = v_control;
      CHECK(frame_run(g, 0, 1280, 720, &s) == FRAME_OK && v.n == 1);
      CHECK(v.n == 1 && g_v3_equal(v.v[0].camera.l, g_v3_make(1, 2, 3)) && v.v[0].zoom_y == 2.0f);
    }
    frame_graph_free(g);
    build_free(&b);
  }
  return failures;
}

/* the document does not fit: refusals with a message, never a crash */
static int check_refusals(void)
{
  int failures = 0;
  char err[256];
  frame_graph *g = NULL;
  built_doc b;
  /* a class the production does not use */
  {
    const dop ops[] = { { "root", "SimpleMtrlEnv", "Wz4Render", 0, 0, 1, NULL, 0, NULL, NULL, 0, NULL, 0 } };
    build_doc(&b, ops, 1);
    CHECK(b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_ERR_UNSUPPORTED && g == NULL && err[0]);
    build_free(&b);
  }
  /* a root that is not a render tree */
  {
    const dop ops[] = { { "root", "Cube", "Wz4Mesh", 0, 0, 1, NULL, 0, NULL, NULL, 0, NULL, 0 } };
    build_doc(&b, ops, 1);
    CHECK(b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_ERR_FORMAT && g == NULL);
    build_free(&b);
  }
  /* a cycle: an operator that names itself */
  {
    const dop ops[] = { { "ld", "Load", "AnyType", 0, 0, 1, "root", 0, NULL, NULL, 0, NULL, 0 },
                        { "root", "Transform", "Wz4Render", 0, 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 } };
    build_doc(&b, ops, 2);
    CHECK(b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_ERR_FORMAT && g == NULL && strstr(err, "cycle"));
    build_free(&b);
  }
  /* a mesh that is not there */
  {
    const dop ops[] = { ONE_MESH, LOAD("ld", 0, 0), { "root", "Transform", "Wz4Render", 0, 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 } };
    build_doc(&b, ops, 3);
    mesh *saved = shared_cube;
    shared_cube = NULL;
    CHECK(b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_ERR_FORMAT && g == NULL && strstr(err, "mesh"));
    shared_cube = saved;
    build_free(&b);
  }
  /* a chain of 300: deeper than the graph allows */
  {
    enum { N = 300 };
    dop *ops = (dop *)calloc(N + 1, sizeof(dop));
    char (*names)[16] = (char (*)[16])calloc(N + 1, 16);
    for (int i = 0; i < N; i++) {
      snprintf(names[i], 16, "t%d", i);
      dop d = { names[i], "Transform", "Wz4Render", 0, i, 1, NULL, 0, NULL, NULL, 0, NULL, 0 };
      ops[i] = d;
    }
    dop root = { "root", "Render", "Wz4Render", 0, N, 1, NULL, 0, NULL, NULL, 0, NULL, 0 };
    ops[N] = root;
    build_doc(&b, ops, N + 1);
    CHECK(b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_ERR_LIMIT && g == NULL && strstr(err, "deep"));
    build_free(&b);
    free(ops);
    free(names);
  }
  /* a node reached by 2^24 paths: Transform gives every path a matrix, and the limit stops it */
  {
    enum { LEVELS = 24 };
    dop *ops = (dop *)calloc(LEVELS * 5 + 1, sizeof(dop));
    char (*nm)[5][16] = (char (*)[5][16])calloc(LEVELS + 1, 5 * 16);
    int n = 0;
    snprintf(nm[0][0], 16, "d0");
    const dop first = { nm[0][0], "Render", "Wz4Render", 5, 0, 1, NULL, 0, NULL, NULL, 0, NULL, 0 };
    ops[n++] = first;
    for (int i = 1; i <= LEVELS; i++) {
      const int r = 3 * i - 2;
      snprintf(nm[i][0], 16, "d%d", i); /* the join */
      snprintf(nm[i][1], 16, "p%d", i);
      snprintf(nm[i][2], 16, "q%d", i);
      snprintf(nm[i][3], 16, "lp%d", i);
      snprintf(nm[i][4], 16, "lq%d", i);
      const dop lp = { nm[i][3], "Load", "AnyType", 0, r, 1, nm[i - 1][0], 0, NULL, NULL, 0, NULL, 0 };
      const dop lq = { nm[i][4], "Load", "AnyType", 1, r, 1, nm[i - 1][0], 0, NULL, NULL, 0, NULL, 0 };
      const dop pa = { nm[i][1], "Transform", "Wz4Render", 0, r + 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 };
      const dop qa = { nm[i][2], "Transform", "Wz4Render", 1, r + 1, 1, NULL, 0, NULL, NULL, 0, NULL, 0 };
      const dop da = { nm[i][0], "Render", "Wz4Render", 0, r + 2, 2, NULL, 0, NULL, NULL, 0, NULL, 0 };
      ops[n++] = lp;
      ops[n++] = lq;
      ops[n++] = pa;
      ops[n++] = qa;
      ops[n++] = da;
    }
    build_doc(&b, ops, n);
    CHECK(b.doc != NULL);
    const frame_result r = make_graph(&b, nm[LEVELS][0], &g, err, sizeof err);
    if (r != FRAME_OK) printf("%s: %s\n", frame_result_string(r), err);
    CHECK(r == FRAME_OK && g);
    if (g) {
      counts k;
      frame_sink s = counting_sink(&k);
      CHECK(frame_run(g, 0, 640, 360, &s) == FRAME_ERR_LIMIT);
      CHECK(frame_run(g, 0, 640, 360, NULL) == FRAME_ERR_LIMIT); /* and again: the graph is still usable */
      frame_graph_free(g);
      g = NULL;
    }
    build_free(&b);
    free(ops);
    free(nm);
  }
  /* arguments */
  CHECK(frame_run(NULL, 0, 10, 10, NULL) == FRAME_ERR_ARGUMENT);
  {
    const dop ops[] = { { "root", "Render", "Wz4Render", 0, 0, 1, NULL, 0, NULL, NULL, 0, NULL, 0 } };
    build_doc(&b, ops, 1);
    CHECK(make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g);
    CHECK(frame_run(g, 0, 0, 10, NULL) == FRAME_ERR_ARGUMENT && frame_run(g, 0, 10, -1, NULL) == FRAME_ERR_ARGUMENT && frame_run(g, 0, 1, 1, NULL) == FRAME_OK);
    CHECK(frame_graph_node_count(g) == 1 && frame_graph_node(g, 1) == NULL && frame_graph_node(NULL, 0) == NULL && frame_graph_root(NULL) == NULL);
    frame_graph_free(g);
    g = NULL;
    frame_graph_free(NULL);
    build_free(&b);
  }
  CHECK(frame_graph_new(NULL, NULL, NULL, NULL, NULL, 0) == FRAME_ERR_ARGUMENT);
  return failures;
}

/* ================================================================================================================================
   5. an allocation that fails at every point, and random documents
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
  case 6: return NAN;
  case 7: return INFINITY;
  default: return rnd_float(-3, 3);
  }
}

static uint32_t fuzz_word(void)
{
  switch (rnd() % 8) {
  case 0: return 0;
  case 1: return 1;
  case 2: return 0xffffffffu;
  case 3: return rnd() | (rnd() << 16);
  case 4: return rnd() % 20;
  default: return fbits(fuzz_float());
  }
}

typedef struct fuzz_doc {
  dop *ops;
  char (*names)[12];
  int n;
  uint32_t *array;
} fuzz_doc;

static void fuzz_doc_free(fuzz_doc *f)
{
  free(f->ops);
  free(f->names);
  free(f->array);
  memset(f, 0, sizeof *f);
}

/* a random document of render classes: random wiring (the stack, links to earlier operators, the mesh), random parameters, random scripts */
static void make_fuzz_doc(fuzz_doc *f, built_doc *b, uint32_t seed)
{
  static const struct {
    const char *cls;
  } classes[] = { { "Render" },  { "Transform" }, { "Clip" }, { "Camera" },        { "ModLight" }, { "ModLightEnv" }, { "ModSlice" },
                  { "ModMisc" }, { "Bloom" },     { "SSAO" }, { "DepthOfField2" }, { "Spline" },   { "Beat" },        { "Layer2D" } };
  static const char *const scripts[] = {
    "", "", "x = 1;", "scale = time; trans = basetime;", "((", "zoom = sin(time) * 2; tilt = 0.1;", "enable = time > 0.5;", "while(1) {}"
  };
  rng_state = seed * 2654435761u + 977u;
  memset(f, 0, sizeof *f);
  const int n = 4 + (int)(rnd() % 12);
  f->n = n + 6;
  f->ops = (dop *)calloc((size_t)f->n, sizeof(dop));
  f->names = (char (*)[12])calloc((size_t)f->n, 12);
  f->array = (uint32_t *)calloc(4 * 40, 4);
  for (int i = 0; i < 4 * 40; i++) f->array[i] = rnd() % 3 ? (uint32_t)(rnd() % 256) | ((rnd() % 3) << 6) : fuzz_word();
  /* row 0: the mesh and the bitmap, and what a render node can take from the stack: three Loads of the mesh and the bitmap */
  snprintf(f->names[0], 12, "m");
  snprintf(f->names[1], 12, "bmp");
  f->ops[0] = (dop){ f->names[0], "Cube", "Wz4Mesh", 9, 0, 1, NULL, 0, NULL, NULL, 0, NULL, 0 };
  f->ops[1] = (dop){ f->names[1], "Flat", "GenBitmap", 3, 0, 1, NULL, 0, NULL, NULL, 0, NULL, 0 };
  for (int i = 0; i < 3; i++) {
    snprintf(f->names[2 + i], 12, "ld%d", i);
    f->ops[2 + i] = (dop){ f->names[2 + i], "Load", "AnyType", i, 0, 1, "m", 0, NULL, NULL, 0, NULL, 0 };
  }
  for (int i = 0; i < n; i++) {
    dop *d = &f->ops[5 + i];
    snprintf(f->names[5 + i], 12, "o%d", i);
    d->name = f->names[5 + i];
    const char *cls = classes[rnd() % (sizeof classes / sizeof classes[0])].cls;
    d->cls = cls;
    d->type = "Wz4Render";
    d->x = (int)(rnd() % 4);
    d->y = 1 + i / 2;
    d->w = 1 + (int)(rnd() % 2);
    d->script = scripts[rnd() % (sizeof scripts / sizeof scripts[0])];
    if (!strcmp(cls, "Camera")) d->nothing = 1;
    if (!strcmp(cls, "Layer2D")) d->nothing = 2;
    uint32_t nw = 0;
    d->words = class_words(cls, "Wz4Render", NULL, 0, &nw);
    d->n_words = nw;
    if (d->words) {
      for (uint32_t k = 0; k < nw; k++)
        if (rnd() % 7 == 0) d->words[k] = fuzz_word();
    }
    if (!strcmp(cls, "Spline") || !strcmp(cls, "Beat")) {
      d->array = f->array + 4 * (rnd() % 8);
      d->n_ent = 1 + (int)(rnd() % 30);
    }
  }
  f->ops[5 + n] = (dop){ "root", "Render", "Wz4Render", 0, 2 + (n - 1) / 2, 4, NULL, 0, NULL, NULL, 0, NULL, 0 };
  f->n = n + 6;
  build_doc(b, f->ops, f->n);
  /* build_free frees the words of the operators it was given */
}

static int check_fuzz(int iterations)
{
  int failures = 0, built = 0, ran = 0;
  for (int i = 0; i < iterations; i++) {
    fuzz_doc f;
    built_doc b;
    make_fuzz_doc(&f, &b, (uint32_t)i + 1u);
    if (!b.doc) {
      build_free(&b);
      fuzz_doc_free(&f);
      continue;
    }
    frame_graph *g = NULL;
    char err[256];
    const frame_result r = make_graph(&b, "root", &g, err, sizeof err);
    CHECK(r == FRAME_OK || r == FRAME_ERR_FORMAT || r == FRAME_ERR_UNSUPPORTED || r == FRAME_ERR_LIMIT);
    CHECK((r == FRAME_OK) == (g != NULL));
    if (g) {
      built++;
      for (int k = 0; k < 4; k++) {
        const int32_t tb = k == 0 ? 0 : k == 1 ? -123456 : (int32_t)(rnd() * 97u);
        const int w = k == 3 ? 1 + (int)(rnd() % 4000) : 1280, h = k == 3 ? 1 + (int)(rnd() % 4000) : 720;
        recorder rec1, rec2;
        memset(&rec1, 0, sizeof rec1);
        memset(&rec2, 0, sizeof rec2);
        frame_sink s1 = recorder_sink(&rec1), s2 = recorder_sink(&rec2);
        s1.control = s2.control = NULL; /* the recorder's control hook needs the light environments of the original's tests; here the counts are enough */
        frame_result r1 = frame_run(g, tb, w, h, &s1), r2 = frame_run(g, tb, w, h, &s2);
        CHECK(r1 == FRAME_OK || r1 == FRAME_ERR_LIMIT);
        CHECK(r1 == r2); /* a frame stands on its own: the same time gives the same events */
        CHECK(rec1.sim.h == rec2.sim.h && rec1.par.h == rec2.par.h && rec1.pass.h == rec2.pass.h && rec1.prep.h == rec2.prep.h);
        ran += r1 == FRAME_OK;
        free(rec1.text);
        free(rec2.text);
      }
    }
    frame_graph_free(g);
    build_free(&b);
    fuzz_doc_free(&f);
  }
  printf("fuzz: %d random documents, %d built, %d frames\n", iterations, built, ran);
  CHECK(built > iterations / 8 && ran > 0);
  return failures;
}

static int check_allocation_failures(void)
{
  int failures = 0;
  /* a document that builds and runs (the first of the random ones that does) */
  for (uint32_t seed = 1; seed < 200; seed++) {
    fuzz_doc f;
    built_doc b;
    make_fuzz_doc(&f, &b, seed);
    frame_graph *g = NULL;
    char err[256];
    int usable = 0;
    if (b.doc && make_graph(&b, "root", &g, err, sizeof err) == FRAME_OK && g) {
      counts k;
      frame_sink s = counting_sink(&k);
      usable = frame_run(g, 5 * 65536, 640, 360, &s) == FRAME_OK && k.sim_calcs > 3 && count_kind(g, FRAME_RENDERMESH) > 0;
      if (getenv("FRAME_DEBUG")) printf("seed %u: sims %d meshes %d draws %d\n", seed, k.sim_calcs, count_kind(g, FRAME_RENDERMESH), k.draws);
    }
    frame_graph_free(g);
    g = NULL;
    if (!usable) {
      build_free(&b);
      fuzz_doc_free(&f);
      continue;
    }
    const long live0 = alloc_live;
    int points = 0, failed_builds = 0, failed_runs = 0;
    for (long at = 0; at < 100000; at++) {
      alloc_count = 0;
      alloc_fail_at = at;
      const frame_result r = make_graph(&b, "root", &g, err, sizeof err);
      CHECK(r == FRAME_OK || r == FRAME_ERR_OUT_OF_MEMORY);
      CHECK((r == FRAME_OK) == (g != NULL));
      int hit = alloc_count > at;
      if (r != FRAME_OK) {
        failed_builds++;
      } else {
        counts k;
        frame_sink s = counting_sink(&k);
        const frame_result rr = frame_run(g, 5 * 65536, 640, 360, &s);
        CHECK(rr == FRAME_OK || rr == FRAME_ERR_OUT_OF_MEMORY);
        hit = alloc_count > at;
        failed_runs += rr != FRAME_OK;
        alloc_fail_at = -1;
        if (rr != FRAME_OK) { /* the graph survives the failure: the next frame works */
          CHECK(frame_run(g, 5 * 65536, 640, 360, &s) == FRAME_OK);
        }
      }
      alloc_fail_at = -1;
      frame_graph_free(g);
      g = NULL;
      CHECK(alloc_live == live0); /* nothing is left behind */
      points++;
      if (!hit) break;            /* the failure point is beyond the last allocation: everything has been covered */
    }
    printf("allocation failures: %d points (%d in the build, %d in the frame), nothing leaked\n", points, failed_builds, failed_runs);
    CHECK(failed_builds > 10 && points > 20);
    build_free(&b);
    fuzz_doc_free(&f);
    return failures;
  }
  CHECK(0 && "no usable random document");
  return failures + 1;
}

int suite_frames(int argc, char **argv)
{
  if (argc < 3) {
    printf("usage: frames <assets> <data>\n");
    return 2;
  }
  int failures = 0;
  failures += check_oracle_frames(argv[1], argv[2]);
  failures += check_matrices();
  failures += check_script_additions();
  CHECK(mesh_new((mesh **)&shared_cube) == MESH_OK && mesh_op_cube(shared_cube, 1, 1, 1, g_v3_make(1, 1, 1)) == MESH_OK);
  failures += check_wiring();
  failures += check_conversions();
  failures += check_clip();
  failures += check_cameras();
  failures += check_layer();
  failures += check_wiring_more();
  failures += check_frame_scripts();
  failures += check_camera_flags_and_layers();
  failures += check_passes();
  failures += check_light_environments();
  failures += check_beat_and_spline();
  failures += check_refusals();
  failures += check_allocation_failures();
  failures += check_fuzz(300);
  mesh_free(shared_cube);
  shared_cube = NULL;
  CHECK(alloc_live == 0);
  if (failures) printf("%d check(s) failed\n", failures);
  return failures ? 1 : 0;
}
