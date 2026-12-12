/* draw.h, the plan without OpenGL (argv[1] = assets/, argv[2] = tests/data/).
 *
 * What is the truth and where it comes from:
 *  - tests/data/oracle_shaders.txt, the "mpass" lines: for every pass of the 394 frames the ORIGINAL (tools/oracle -shaders) hashed which clusters its
 *    Wz4Mesh::Render would send to the GPU (material, light environment, pass, cluster, mesh) after the frustum test and ModMtrl::SkipPhase, and how many.
 *    The suite runs the same frames through rd (plan only: no OpenGL) and compares every line;
 *  - properties that need no oracle: a mirror matrix flips the cull variant, a cluster without faces is not drawn, a material the port cannot make is
 *    counted and skipped, an allocation that fails at every point.
 * Run under ASan/UBSan. */

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
#define MG_MALLOC(n)     t_malloc(n)
#define MG_FREE(p)       t_free(p)
#define RD_MALLOC(n)     t_malloc(n)
#define RD_FREE(p)       t_free(p)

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
#define MATGEN_IMPLEMENTATION
#include <cube/core/matgen.h>
#define GLR_IMPLEMENTATION
#include <cube/render/glr.h>
#define FX_IMPLEMENTATION
#include <cube/render/fx.h>
#define DRAW_IMPLEMENTATION
#include <cube/render/draw.h>

#include "support/suite.h"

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

/* ---- the hashes of tools/oracle/oracle_frames.inc ---- */

static uint32_t fbits(float f)
{
  uint32_t u;
  memcpy(&u, &f, 4);
  return u;
}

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
/* mtrl_identity of oracle_shaders.inc: the page name's characters, then the position */
static uint32_t mtrl_identity(const mg_material *m)
{
  uint32_t h = 2166136261u;
  for (const char *n = mg_material_page_name(m); *n; n++) {
    h ^= (uint32_t)(unsigned char)*n;
    h *= 16777619u;
  }
  h ^= (uint32_t)mg_material_page_x(m);
  h *= 16777619u;
  h ^= (uint32_t)mg_material_page_y(m);
  h *= 16777619u;
  return h;
}

typedef struct source_state {
  mop_cache *meshes;
  bop_cache *bitmaps;
} source_state;
static const mesh *source_mesh(void *user, const wz4_op *op)
{
  const mop_obj *o = mop_get(((source_state *)user)->meshes, op);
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

/* a sink that lets rd plan and writes one "mpass" line per pass in the oracle's format */
typedef struct tlines {
  char *lines;
  size_t n, cap;
} tlines;

typedef struct tsink {
  rd *d;
  frame_sink inner;
  fh h;
  int frame;
  tlines pl;  /* the passes, in the format of the "mpass" lines of tests/data/oracle_shaders.txt */
  tlines fxl; /* the post effects, in the format of tests/data/oracle_ipp.txt */
  tlines cl;  /* the constants of the draws: "cpass" lines of tests/data/oracle_shaders.txt */
  fh ch;
  int const_fail;
  uint32_t mesh_v[64], mesh_f[64];
  const mesh *mesh_p[64];
  int n_mesh;
  int ctl;                   /* controls of the frame so far */
  g_viewport view;           /* the viewport of the last control that had one */
  int have_view;
  const frame_node *fx_node; /* the last effect of each kind */
} tsink;

static void line_add(tlines *t, const char *s)
{
  const size_t k = strlen(s);
  if (t->n + k + 1 > t->cap) {
    t->cap = (t->cap + k + 1) * 2;
    t->lines = (char *)realloc(t->lines, t->cap);
  }
  memcpy(t->lines + t->n, s, k + 1);
  t->n += k;
}

static void t_pass(void *u, int mode, int begin)
{
  tsink *t = (tsink *)u;
  t->inner.pass(t->inner.user, mode, begin);
  if (begin) {
    fh_reset(&t->h);
    fh_reset(&t->ch);
  } else {
    static const char *names[8] = { "?", "main", "zonly", "znormal", "wire", "dist", "?", "?" };
    char line[128];
    snprintf(line, sizeof line, "mpass %d %s %d %08x\n", t->frame, names[mode & 7], t->h.n, t->h.h);
    line_add(&t->pl, line);
    snprintf(line, sizeof line, "cpass %d %s %d %08x\n", t->frame, names[mode & 7], t->ch.n, t->ch.h);
    line_add(&t->cl, line);
  }
}

static void t_control(void *u, const frame_control *c)
{
  tsink *t = (tsink *)u;
  char line[96];
  if (c->view) {
    t->view = *c->view;
    t->have_view = 1;
  }
  snprintf(line, sizeof line, "ctl %d z=%d screen=1280x720\n", t->ctl++, c->zonly);
  line_add(&t->fxl, line);
  t->inner.control(t->inner.user, c);
}
static void fx_tex_text(char *b, const fx_texinfo *i)
{
  if (i->w == 0 && i->h == 0)
    strcpy(b, "-");
  else
    sprintf(b, "%dx%d:%d", (int)i->w, (int)i->h, (int)i->fmt);
}
static void t_control_end(void *u, const frame_control *c)
{
  tsink *t = (tsink *)u;
  fx_texinfo z = { 0, 0, 0, 0 }, zl = { 0, 0, 0, 0 };
  char a[48], b[48], line[128];
  fx_ztargets(rd_fx(t->d), &z, &zl);
  fx_tex_text(a, &z);
  fx_tex_text(b, &zl);
  snprintf(line, sizeof line, "z %s %s\n", a, b);
  line_add(&t->fxl, line);
  t->inner.control_end(t->inner.user, c);
}
static void t_instances(void *u, const frame_node *n, int mode)
{
  tsink *t = (tsink *)u;
  t->inner.draw_instances(t->inner.user, n, mode);
}
static void t_effect(void *u, const frame_node *n)
{
  tsink *t = (tsink *)u;
  char line[128];
  snprintf(line, sizeof line, "fx %u.%u:%s\n", n->id / 100000, n->id % 100000, n->cls->name);
  line_add(&t->fxl, line);
  if (n->kind == FRAME_BLOOM) t->fx_node = n;
  t->inner.effect(t->inner.user, n);
}
static void t_layer(void *u, const frame_node *n)
{
  tsink *t = (tsink *)u;
  t->inner.layer_draw(t->inner.user, n);
}
static void t_layer_quad(void *u, const frame_node *n, const float q[16])
{
  tsink *t = (tsink *)u;
  t->inner.layer_quad(t->inner.user, n, q);
}

static void t_draw(void *u, const frame_node *n, int mode, const g_m34 *mat, const uint8_t *tests, uint32_t nc)
{
  tsink *t = (tsink *)u;
  const uint32_t before = rd_plan_count(t->d);
  t->inner.draw_mesh(t->inner.user, n, mode, mat, tests, nc);
  const mesh *m = n->mesh;
  int mi = 0;
  while (mi < t->n_mesh && t->mesh_p[mi] != m) mi++;
  if (mi == t->n_mesh && mi < 64) {
    t->mesh_p[mi] = m;
    t->mesh_v[mi] = hash_vertices(m);
    t->mesh_f[mi] = hash_faces(m);
    t->n_mesh++;
  }
  for (uint32_t i = before; i < rd_plan_count(t->d); i++) {
    const rd_item *it = rd_plan_item(t->d, i);
    t->h.n++;
    fh_w(&t->h, mtrl_identity(it->mtrl));
    fh_w(&t->h, (uint32_t)it->env);
    fh_w(&t->h, (uint32_t)it->mode);
    fh_w(&t->h, (uint32_t)it->cluster);
    fh_w(&t->h, t->mesh_v[mi]);
    fh_w(&t->h, t->mesh_f[mi]);

    /* the constants: the floats the shader's copy loops write (the rest of a register is whatever the original left in the buffer), then the world matrix */
    float ps[MG_PS_PARA * 4], vs[MG_PS_PARA * 4], model[12];
    if (!rd_item_constants(t->d, it, ps, vs, model)) t->const_fail++;
    uint32_t hp = 2166136261u, hv = 2166136261u, hm = 2166136261u;
    for (int c = 0; c < it->shader->ps.n_copy; c++)
      for (int k = 0; k < it->shader->ps.copy[c].count; k++) hp = fnv_bytes(hp, &ps[it->shader->ps.copy[c].dst + k], 4);
    for (int c = 0; c < it->shader->vs.n_copy; c++)
      for (int k = 0; k < it->shader->vs.copy[c].count; k++) hv = fnv_bytes(hv, &vs[it->shader->vs.copy[c].dst + k], 4);
    hm = fnv_bytes(hm, model, sizeof model);
    t->ch.n++;
    fh_w(&t->ch, mtrl_identity(it->mtrl));
    fh_w(&t->ch, hp);
    fh_w(&t->ch, hv);
    fh_w(&t->ch, hm);
  }
}

/* every quad the effects draw, one line, as tools/oracle's -ipp writes it */
static void t_fx_rec(void *u, const fx_draw *dr)
{
  static const char *const names[FX_M_COUNT] = { "copy", "line9", "rect16", "coc", "dof2", "ssao", "ssaofin", "bloommask", "bloomcomp" };
  tsink *t = (tsink *)u;
  char line[512], tex[48];
  size_t k = 0;
  fx_tex_text(tex, &dr->target);
  k += (size_t)snprintf(line + k, sizeof line - k, "q %s %s/%d", tex, names[dr->mtrl], (int)dr->variant);
  for (int i = 0; i < dr->n_tex; i++) {
    fx_tex_text(tex, &dr->tex[i]);
    k += (size_t)snprintf(line + k, sizeof line - k, " %s", tex);
  }
  const uint32_t h = fnv_bytes(2166136261u, dr->ps, (size_t)dr->n_ps * sizeof(float));
  snprintf(line + k, sizeof line - k, " ps=%d:%08x\n", (int)dr->n_ps, h);
  line_add(&t->fxl, line);
}

static int check_oracle_passes(const char *assets, const char *dir)
{
  int failures = 0;
  pakfile pf;
  if (!open_pak(&pf, assets)) {
    printf("cannot open the package\n");
    close_pak(&pf);
    return 1;
  }
  wz4_doc *doc = load_document(&pf, &failures);
  char path[1024];
  snprintf(path, sizeof path, "%s/oracle_shaders.txt", dir);
  char *fixture = (char *)read_file(path, NULL);
  snprintf(path, sizeof path, "%s/frame_times.txt", dir);
  char *times = (char *)read_file(path, NULL);
  snprintf(path, sizeof path, "%s/oracle_ipp.txt", dir);
  char *ipp = (char *)read_file(path, NULL);
  if (!ipp) {
    printf("no oracle_ipp.txt\n");
    failures++;
  }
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
  CHECK(gr == FRAME_OK && g != NULL);
  mg_ctx *mg = NULL;
  rd *d = NULL;
  CHECK(mg_ctx_new(&mg, doc, bitmaps) == MG_OK);
  CHECK(rd_new(&d, NULL, mg, err, sizeof err) == RD_OK);
  CHECK(rd_set_target(d, 1280, 720) == RD_OK);
  tsink ts;
  memset(&ts, 0, sizeof ts);
  ts.d = d;
  fx_set_recorder(rd_fx(d), t_fx_rec, &ts);
  rd_get_sink(d, &ts.inner);
  frame_sink sink = ts.inner;
  sink.user = &ts;
  sink.pass = t_pass;
  sink.draw_mesh = t_draw;
  sink.control = t_control;
  sink.control_end = t_control_end;
  sink.draw_instances = t_instances;
  sink.effect = t_effect;
  sink.layer_draw = t_layer;
  sink.layer_quad = t_layer_quad;

  int frames = 0;
  char *tl = times;
  while (g && *tl) {
    char *eol = strchr(tl, '\n');
    if (eol) *eol = 0;
    if (tl[0] != '#' && tl[0] != 0) {
      ts.frame = frames;
      ts.ctl = 0;
      char fl[64];
      snprintf(fl, sizeof fl, "frame %d tb=%d\n", frames, atoi(tl));
      line_add(&ts.fxl, fl);
      CHECK(frame_run(g, (int32_t)atoi(tl), 1280, 720, &sink) == FRAME_OK);
      frames++;
    }
    if (!eol) break;
    tl = eol + 1;
  }
  CHECK(frames == 394);

  /* the fixture's mpass lines against ours, in order */
  char *fixture_c = strdup(fixture); /* the lines are cut out of the text below; the constants need the whole file again */
  int n_lines = 0, bad = 0;
  const char *a = ts.pl.lines ? ts.pl.lines : "";
  char *fxp = fixture;
  while (*fxp) {
    char *line = fxp;
    char *eol = strchr(fxp, '\n');
    if (eol) {
      *eol = 0;
      fxp = eol + 1;
    } else {
      fxp += strlen(fxp);
    }
    if (strncmp(line, "mpass ", 6) != 0) continue;
    n_lines++;
    const char *e = strchr(a, '\n');
    const size_t len = e ? (size_t)(e - a) : strlen(a);
    if (strlen(line) != len || strncmp(line, a, len) != 0) {
      if (bad < 6) printf("pass line %d: original \"%s\", here \"%.*s\"\n", n_lines, line, (int)len, a);
      bad++;
    }
    if (e)
      a = e + 1;
    else
      a += len;
  }
  CHECK(*a == 0);
  CHECK(bad == 0);
  CHECK(n_lines == 1115);

  /* the constants of every draw: the same passes, the hash over (material, pixel constants, vertex constants, world matrix) of every cluster drawn */
  {
    int n_c = 0, bad_c = 0;
    const char *c = ts.cl.lines ? ts.cl.lines : "";
    char *fx2 = fixture_c;
    while (*fx2) {
      char *line = fx2;
      char *eol = strchr(fx2, '\n');
      if (eol) {
        *eol = 0;
        fx2 = eol + 1;
      } else {
        fx2 += strlen(fx2);
      }
      if (strncmp(line, "cpass ", 6) != 0) continue;
      n_c++;
      const char *e = strchr(c, '\n');
      const size_t len = e ? (size_t)(e - c) : strlen(c);
      if (strlen(line) != len || strncmp(line, c, len) != 0) {
        if (bad_c < 6) printf("constants line %d: original \"%s\", here \"%.*s\"\n", n_c, line, (int)len, c);
        bad_c++;
      }
      if (e)
        c = e + 1;
      else
        c += len;
    }
    CHECK(*c == 0);
    CHECK(bad_c == 0 && ts.const_fail == 0);
    CHECK(n_c == 1115);
    printf("draw: the constants of %d passes equal the original's\n", n_c);
  }
  const rd_stats *s = rd_get_stats(d);
  printf("draw: %d frames, %d passes equal the original's; %u clusters planned, %u skipped (material), %u skipped (mode), %u skipped (phase)\n", frames,
         n_lines, s->draws, s->skipped_material, s->skipped_mode, s->skipped_phase);
  CHECK(s->skipped_material == 0 && s->skipped_phase == 0 && s->draws == 1276);

  /* the effects: every quad of every effect of the 394 frames against the ORIGINAL post effects (-ipp) */
  if (ipp) {
    int n_fx = 0, bad_fx = 0;
    const char *b = ts.fxl.lines ? ts.fxl.lines : "";
    char *p = ipp;
    while (*p) {
      char *line = p;
      char *eol = strchr(p, '\n');
      if (eol) {
        *eol = 0;
        p = eol + 1;
      } else {
        p += strlen(p);
      }
      if (line[0] == '#' || line[0] == 0) continue;
      n_fx++;
      const char *e = strchr(b, '\n');
      const size_t len = e ? (size_t)(e - b) : strlen(b);
      if (strlen(line) != len || strncmp(line, b, len) != 0) {
        if (bad_fx < 6) printf("effect line %d: original \"%s\", here \"%.*s\"\n", n_fx, line, (int)len, b);
        bad_fx++;
      }
      if (e)
        b = e + 1;
      else
        b += len;
    }
    CHECK(*b == 0);
    CHECK(bad_fx == 0);
    CHECK(n_fx > 7000);
    printf("fx: %d lines of effects equal the original's (%u of %u effects drawn)\n", n_fx, rd_get_stats(d)->effects_drawn, rd_get_stats(d)->effects);
    /* the effects work on the whole screen: the same bloom with a window of it is not made */
    CHECK(ts.fx_node && ts.have_view);
    if (ts.fx_node && ts.have_view) {
      fx *fxo = rd_fx(d);
      fx_control_begin(fxo);
      g_viewport vw = ts.view;
      vw.target[0] = 0;
      vw.target[1] = 0;
      vw.target[2] = 1280;
      vw.target[3] = 720;
      CHECK(fx_effect(fxo, ts.fx_node, &vw) == 1);
      for (int k = 0; k < 4; k++) {
        g_viewport win = vw;
        win.target[k] += k < 2 ? 1 : -1;
        CHECK(fx_effect(fxo, ts.fx_node, &win) == 0);
      }
      fx_control_end(fxo);
    }
  }
  free(ts.pl.lines);
  free(ts.fxl.lines);
  free(ts.cl.lines);
  free(fixture_c);
  free(ipp);
  rd_free(d);
  mg_ctx_free(mg);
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
   properties that need no oracle
   ================================================================================================================================ */

static const wz4_op *find_material(const wz4_doc *doc, const char *key)
{
  for (uint32_t i = 0; i < doc->n_ops; i++) {
    const wz4_op *op = doc->ops[i];
    if (op->class_index != WZ4C_ModMtrl_ModMaterial) continue;
    char k[160];
    const wz4_page *pg = &doc->pages[op->page];
    snprintf(k, sizeof k, "%s@%d,%d", pg->name ? pg->name : "", pg->is_tree ? 0 : op->x, pg->is_tree ? 0 : op->y);
    if (strcmp(k, key) == 0) return op;
  }
  return NULL;
}

typedef struct world {
  pakfile pf;
  wz4_doc *doc;
  bop_cache *bop;
  mg_ctx *mg;
  rd *d;
  mesh *m;
  g_viewport view;
  frame_lightenv envs[FRAME_LIGHTENVS];
  frame_control ctl;
  frame_sink sink;
} world;

static int world_open(world *w, const char *assets, int with_rd, int *failures)
{
  memset(w, 0, sizeof *w);
  if (!open_pak(&w->pf, assets)) {
    (*failures)++;
    return 0;
  }
  w->doc = load_document(&w->pf, failures);
  if (!w->doc) return 0;
  bop_env benv = { 0, pak_loader, &w->pf };
  w->bop = bop_cache_new(w->doc, &benv);
  if (!w->bop || mg_ctx_new(&w->mg, w->doc, w->bop) != MG_OK) {
    (*failures)++;
    return 0;
  }
  if (with_rd && rd_new(&w->d, NULL, w->mg, NULL, 0) != RD_OK) {
    (*failures)++;
    return 0;
  }
  g_viewport_init(&w->view);
  g_viewport_set_target(&w->view, 0, 0, 1280, 720, 1280, 720, 1280.0f / 720.0f);
  g_viewport_prepare(&w->view);
  memset(w->envs, 0, sizeof w->envs);
  for (int i = 0; i < FRAME_LIGHTENVS; i++) {
    w->envs[i].dir_light = 1;
    w->envs[i].lights[0].col_front = g_v3_make(1, 1, 1);
  }
  w->ctl.view = &w->view;
  w->ctl.envs = w->envs;
  w->ctl.window[2] = 1280;
  w->ctl.window[3] = 720;
  if (w->d) rd_get_sink(w->d, &w->sink);
  return 1;
}
static void world_close(world *w)
{
  if (w->m) mesh_free(w->m);
  rd_free(w->d);
  mg_ctx_free(w->mg);
  bop_cache_free(w->bop);
  wz4_free(w->doc);
  close_pak(&w->pf);
}

/* a cube of two clusters: 0 has the faces and the given material, 1 has none; the node a render node would be */
static int make_cube(world *w, const void *mtrl)
{
  if (w->m) mesh_free(w->m);
  w->m = NULL;
  if (mesh_new(&w->m) != MESH_OK || mesh_op_cube(w->m, 1, 1, 1, g_v3_make(1, 1, 1)) != MESH_OK) return 0;
  w->m->clusters[0].mtrl = mtrl;
  if (mesh_add_default_cluster(w->m) != MESH_OK) return 0;
  return w->m->n_clusters == 2;
}

static int run_pass(world *w, int mode, const g_m34 *mat, const uint8_t *tests, uint32_t n)
{
  frame_node node;
  memset(&node, 0, sizeof node);
  node.kind = FRAME_RENDERMESH;
  node.mesh = w->m;
  node.n_clusters = n;
  w->sink.control(w->sink.user, &w->ctl);
  w->sink.pass(w->sink.user, mode, 1);
  w->sink.draw_mesh(w->sink.user, &node, mode, mat, tests, n);
  const int planned = (int)rd_plan_count(w->d);
  w->sink.pass(w->sink.user, mode, 0);
  w->sink.control_end(w->sink.user, &w->ctl);
  return planned;
}

static int check_plan_rules(const char *assets)
{
  int failures = 0;
  world w;
  if (!world_open(&w, assets, 1, &failures)) {
    world_close(&w);
    return failures + 1;
  }
  const wz4_op *mop = find_material(w.doc, "intro_cube@13,5");
  CHECK(mop != NULL && make_cube(&w, mop));
  g_m34 id, mirror;
  g_m34_init(&id);
  mirror = id;
  mirror.i.x = -1.0f; /* a mirror: the determinant is negative */
  const uint8_t in[2] = { G_TEST_IN, G_TEST_IN }, clip[2] = { G_TEST_CLIP, G_TEST_IN }, out[2] = { G_TEST_OUT, G_TEST_OUT };
  /* cluster 1 has no faces and is never drawn; cluster 0 is drawn when the frustum keeps it */
  CHECK(run_pass(&w, FRAME_TARGET_MAIN, &id, in, 2) == 1);
  const rd_item *it = rd_plan_item(w.d, 0);
  CHECK(it && it->cluster == 0 && it->variant == 0 && it->mode == FRAME_TARGET_MAIN && it->shader != NULL && it->mtrl != NULL);
  CHECK(run_pass(&w, FRAME_TARGET_MAIN, &id, clip, 2) == 1); /* partly visible: drawn */
  CHECK(run_pass(&w, FRAME_TARGET_MAIN, &id, out, 2) == 0);  /* outside: not drawn */
  CHECK(run_pass(&w, FRAME_TARGET_MAIN, &mirror, in, 2) == 1);
  it = rd_plan_item(w.d, 0);
  CHECK(it && it->variant == 1); /* the mirror takes the other culling */
  CHECK(run_pass(&w, FRAME_TARGET_ZNORMAL, &id, in, 2) == 1);
  it = rd_plan_item(w.d, 0);
  CHECK(it && it->mode == FRAME_TARGET_ZNORMAL && it->shader->info.render_target == MG_TARGET_ZNORMAL);
  CHECK(rd_plan_item(w.d, 5) == NULL && rd_plan_count(NULL) == 0 && rd_plan_item(NULL, 0) == NULL);

  /* passes the port does not draw are counted, not drawn */
  const uint32_t skipped = rd_get_stats(w.d)->skipped_mode;
  CHECK(run_pass(&w, FRAME_TARGET_WIRE, &id, in, 2) == 0 && run_pass(&w, FRAME_TARGET_ZONLY, &id, in, 2) == 0);
  CHECK(rd_get_stats(w.d)->skipped_mode == skipped + 2);

  /* a cluster without a ModMaterial (the original draws its default material) or with an operator that is no material */
  const uint32_t before = rd_get_stats(w.d)->skipped_material;
  CHECK(make_cube(&w, NULL));
  CHECK(run_pass(&w, FRAME_TARGET_MAIN, &id, in, 2) == 0);
  CHECK(make_cube(&w, w.doc->ops[0]));
  CHECK(run_pass(&w, FRAME_TARGET_MAIN, &id, in, 2) == 0);
  CHECK(rd_get_stats(w.d)->skipped_material == before + 2);
  CHECK(rd_error(w.d)[0] != 0);

  /* a node without a mesh draws nothing; the light environment the node names indexes the environments */
  frame_node node;
  memset(&node, 0, sizeof node);
  w.sink.control(w.sink.user, &w.ctl);
  w.sink.pass(w.sink.user, FRAME_TARGET_MAIN, 1);
  w.sink.draw_mesh(w.sink.user, &node, FRAME_TARGET_MAIN, &id, in, 2);
  CHECK(rd_plan_count(w.d) == 0);
  w.sink.pass(w.sink.user, FRAME_TARGET_MAIN, 0);
  w.sink.control_end(w.sink.user, &w.ctl);
  /* no GL: the GL part says so instead of failing */
  CHECK(rd_set_target(w.d, 64, 64) == RD_OK && rd_target_fbo(w.d) == 0);
  CHECK(rd_set_target(w.d, 0, 64) == RD_ERR_ARGUMENT);
  CHECK(rd_read_target(w.d, NULL) == RD_ERR_ARGUMENT);
  CHECK(rd_compile_all(w.d, NULL) == -1 && rd_compile_shader(w.d, it ? it->shader : NULL) == -1);
  rd_present(w.d, 100, 100, 0, 0, 10, 10);
  rd_present(NULL, 0, 0, 0, 0, 0, 0);
  rd_free(NULL);
  CHECK(rd_new(NULL, NULL, w.mg, NULL, 0) == RD_ERR_ARGUMENT);
  rd *none = NULL;
  CHECK(rd_new(&none, NULL, NULL, NULL, 0) == RD_ERR_ARGUMENT && none == NULL);
  world_close(&w);
  return failures;
}

/* the GL state of every material the production uses, from the fixture's states, against the Direct3D 9 meanings written out here */
static int check_states(const char *assets, const char *dir)
{
  int failures = 0;
  world w;
  if (!world_open(&w, assets, 0, &failures)) {
    world_close(&w);
    return failures + 1;
  }
  char path[1024];
  snprintf(path, sizeof path, "%s/oracle_shaders.txt", dir);
  char *fixture = (char *)read_file(path, NULL);
  CHECK(fixture != NULL);
  int n = 0, kinds[4] = { 0, 0, 0, 0 };
  char *fxp = fixture ? fixture : (char *)"";
  char key[160] = "";
  while (*fxp) {
    char *line = fxp;
    char *eol = strchr(fxp, '\n');
    if (eol) {
      *eol = 0;
      fxp = eol + 1;
    } else {
      fxp += strlen(fxp);
    }
    if (strncmp(line, "variant ", 8) == 0) {
      const char *m = strstr(line, "mtrl="), *e = strstr(line, " target=");
      snprintf(key, sizeof key, "%.*s", (int)(e - (m + 5)), m + 5);
    } else if (strncmp(line, "state ", 6) == 0) {
      unsigned flags, bc, ba;
      sscanf(line, "state flags=%x blendc=%x blenda=%x", &flags, &bc, &ba);
      const wz4_op *op = find_material(w.doc, key);
      mg_material *mat = NULL;
      CHECK(op && mg_material_get(w.mg, op, &mat) == MG_OK);
      if (!mat) continue;
      rd_state s, sm;
      rd_material_state(mat, 0, &s);
      rd_material_state(mat, 1, &sm);
      n++;
      /* z: sMTRL_ZREAD 1, ZWRITE 2; the function is less-equal, always for write-only */
      CHECK(s.z_test == ((flags & 3) != 0) && s.z_write == (((flags & 3) == 2) || ((flags & 3) == 3)));
      if ((flags & 3) == 3) CHECK(s.z_func == GLR_LEQUAL);
      if ((flags & 3) == 1) CHECK(s.z_func == GLR_LEQUAL);
      /* cull: ON = D3DCULL_CCW culls the back face (the front is clockwise), a mirror swaps */
      CHECK(((flags & 0x30) == 0x10) == (s.cull && s.cull_face == GLR_BACK));
      CHECK(((flags & 0x30) == 0x10) == (sm.cull && sm.cull_face == GLR_FRONT));
      CHECK(s.mask[0] && s.mask[1] && s.mask[2] && s.mask[3]);
      if (bc == 0) {
        CHECK(!s.blend);
        kinds[0]++;
      } else {
        CHECK(s.blend && s.op_rgb == GLR_FUNC_ADD && s.op_a == GLR_FUNC_ADD && s.src_a == GLR_ONE && s.dst_a == GLR_ZERO);
        if (bc == 0x40102u) { /* sMB_ADDSMOOTH: source + dest * (1 - source colour) */
          CHECK(s.src_rgb == GLR_ONE && s.dst_rgb == GLR_ONE_MINUS_SRC_COLOR);
          kinds[1]++;
        } else if (bc == 0x60102u) { /* sMB_PMALPHA: source + dest * (1 - source alpha) */
          CHECK(s.src_rgb == GLR_ONE && s.dst_rgb == GLR_ONE_MINUS_SRC_ALPHA);
          kinds[2]++;
        } else {
          failures++;
        }
      }
      CHECK(ba == 0x10102u);
    }
  }
  CHECK(n == 41 && kinds[0] == 37 && kinds[1] == 3 && kinds[2] == 1);

  /* the codes the production does not use: set the operator's parameters as the editor would and make the material again */
  const wz4_op *op = find_material(w.doc, "intro_cube@13,5");
  CHECK(op != NULL);
  if (op) {
    wz4_op *wop = (wz4_op *)op;
    const int wf = wz4_field_word(wop->cls, "Flags"), wb = wz4_field_word(wop->cls, "Blend"), wr = wz4_field_word(wop->cls, "AlphaRef");
    CHECK(wf >= 0 && wb >= 0 && wr >= 0);
    const uint32_t keep_f = wop->words[wf], keep_b = wop->words[wb], keep_r = wop->words[wr];
    static const struct {
      uint32_t blend;
      unsigned src, dst, op;
      unsigned asrc, adst;
    } codes[] = {
      { 1, GLR_ONE, GLR_ONE_MINUS_SRC_ALPHA, GLR_FUNC_ADD, GLR_ONE, GLR_ZERO },
      { 2, GLR_ONE, GLR_ONE, GLR_FUNC_ADD, GLR_ONE, GLR_ZERO },
      { 3, GLR_ONE, GLR_ONE, GLR_FUNC_REVERSE_SUBTRACT, GLR_ONE, GLR_ZERO },
      { 4, GLR_DST_COLOR, GLR_ZERO, GLR_FUNC_ADD, GLR_ONE, GLR_ZERO },
      { 5, GLR_DST_COLOR, GLR_SRC_COLOR, GLR_FUNC_ADD, GLR_ONE, GLR_ZERO },
      { 6, GLR_ONE, GLR_ONE_MINUS_SRC_COLOR, GLR_FUNC_ADD, GLR_ONE, GLR_ZERO },
      { 7, GLR_SRC_ALPHA, GLR_ONE_MINUS_SRC_ALPHA, GLR_FUNC_ADD, GLR_ONE, GLR_ZERO },
      { 8, GLR_CONSTANT_COLOR, GLR_ONE_MINUS_CONSTANT_COLOR, GLR_FUNC_ADD, GLR_ONE, GLR_ZERO },
      { 0x12, GLR_ONE, GLR_ONE, GLR_FUNC_ADD, GLR_ZERO, GLR_ONE },                /* destination alpha unchanged */
      { 0x22, GLR_ONE, GLR_ONE, GLR_FUNC_ADD, GLR_ZERO, GLR_ZERO },               /* destination alpha = 0 */
      { 0x32, GLR_ONE, GLR_ONE, GLR_FUNC_ADD, GLR_ONE, GLR_ONE_MINUS_SRC_ALPHA }, /* destination alpha blended */
    };
    for (size_t i = 0; i < sizeof codes / sizeof codes[0]; i++) {
      wop->words[wb] = codes[i].blend;
      wop->words[wr] = 128;
      mg_ctx *x = NULL;
      mg_material *mat = NULL;
      CHECK(mg_ctx_new(&x, w.doc, w.bop) == MG_OK && mg_material_get(x, op, &mat) == MG_OK);
      if (mat) {
        rd_state s;
        rd_material_state(mat, 0, &s);
        CHECK(s.blend && s.src_rgb == codes[i].src && s.dst_rgb == codes[i].dst && s.op_rgb == codes[i].op);
        CHECK(s.src_a == codes[i].asrc && s.dst_a == codes[i].adst);
        CHECK(fabsf(s.blend_color - 128.0f / 255.0f) < 1e-6f);
      }
      mg_ctx_free(x);
    }
    wop->words[wb] = keep_b;
    wop->words[wr] = keep_r;
    /* z, cull and the colour mask: every combination of the flag bits */
    for (uint32_t zf = 0; zf < 4; zf++)
      for (uint32_t cf = 0; cf < 3; cf++)
        for (uint32_t mk = 0; mk < 16; mk++) {
          wop->words[wf] = zf | (cf << 4) | (mk << 8);
          mg_ctx *x = NULL;
          mg_material *mat = NULL;
          CHECK(mg_ctx_new(&x, w.doc, w.bop) == MG_OK && mg_material_get(x, op, &mat) == MG_OK);
          if (mat) {
            rd_state s, m1;
            rd_material_state(mat, 0, &s);
            rd_material_state(mat, 1, &m1);
            CHECK(s.z_test == (zf != 0) && s.z_write == (zf >= 2));
            CHECK(zf == 0 || s.z_func == (zf == 2 ? GLR_ALWAYS : GLR_LEQUAL));
            CHECK(s.cull == (cf != 0) && (cf == 0 || s.cull_face == (cf == 1 ? GLR_BACK : GLR_FRONT)));
            CHECK(m1.cull == (cf != 0) && (cf == 0 || m1.cull_face == (cf == 1 ? GLR_FRONT : GLR_BACK)));
            CHECK(s.mask[3] == !(mk & 1) && s.mask[0] == !(mk & 2) && s.mask[1] == !(mk & 4) && s.mask[2] == !(mk & 8));
            CHECK(!s.blend);
          }
          mg_ctx_free(x);
        }
    wop->words[wf] = keep_f;
    /* ModMtrl::SkipPhase: sMTRL_NOZRENDER keeps a material out of the Z passes, the feature flags decide who casts shadows */
    {
      const int wff = wz4_field_word(wop->cls, "FeatureFlags");
      CHECK(wff >= 0);
      const uint32_t keep_ff = wop->words[wff];
      static const struct {
        uint32_t flags, ff;
        int main, znormal, zonly_own, zonly_other;
      } sk[] = {
        { 0x13, 0x000, 0, 0, 0, 1 },               /* shadows only in its own light environment */
        { 0x13 | 0x01000000u, 0x000, 0, 1, 1, 1 }, /* no Z rendering at all */
        { 0x13, 0x002, 0, 0, 1, 1 },               /* casts no shadow */
        { 0x13, 0x200, 0, 0, 0, 0 },               /* casts shadows into every light environment */
        { 0x13, 0x202, 0, 0, 1, 1 },               /* off wins */
      };
      for (size_t i = 0; i < sizeof sk / sizeof sk[0]; i++) {
        wop->words[wf] = sk[i].flags;
        wop->words[wff] = sk[i].ff;
        mg_ctx *x = NULL;
        mg_material *mat = NULL;
        CHECK(mg_ctx_new(&x, w.doc, w.bop) == MG_OK && mg_material_get(x, op, &mat) == MG_OK);
        if (mat) {
          CHECK(mg_skip_phase(mat, MG_TARGET_MAIN, 2, 2) == sk[i].main);
          CHECK(mg_skip_phase(mat, MG_TARGET_ZNORMAL, 2, 2) == sk[i].znormal);
          CHECK(mg_skip_phase(mat, MG_TARGET_ZONLY, 2, 2) == sk[i].zonly_own);
          CHECK(mg_skip_phase(mat, MG_TARGET_ZONLY, 2, 3) == sk[i].zonly_other);
          CHECK(mg_skip_phase(mat, MG_TARGET_DIST, 2, 3) == sk[i].zonly_other);
        }
        mg_ctx_free(x);
      }
      wop->words[wf] = keep_f;
      wop->words[wff] = keep_ff;
    }
  }
  free(fixture);
  world_close(&w);
  return failures;
}

/* an allocation that fails at every point of making a plan: the frame goes on without the cluster, nothing leaks */
static int check_allocation_failures(const char *assets)
{
  int failures = 0;
  world w;
  if (!world_open(&w, assets, 0, &failures)) {
    world_close(&w);
    return failures + 1;
  }
  const wz4_op *mop = find_material(w.doc, "intro_cube@13,5");
  CHECK(mop != NULL && make_cube(&w, mop));
  g_m34 id;
  g_m34_init(&id);
  const uint8_t in[2] = { G_TEST_IN, G_TEST_IN };
  int clean_at = -1;
  for (long k = 0; k < 3000 && clean_at < 0; k++) {
    rd *d = NULL;
    alloc_count = 0;
    alloc_fail_at = k;
    const rd_result r = rd_new(&d, NULL, w.mg, NULL, 0);
    uint32_t planned = 0;
    if (r == RD_OK) {
      frame_sink s;
      rd_get_sink(d, &s);
      frame_node node;
      memset(&node, 0, sizeof node);
      node.kind = FRAME_RENDERMESH;
      node.mesh = w.m;
      node.n_clusters = 2;
      s.control(s.user, &w.ctl);
      s.pass(s.user, FRAME_TARGET_MAIN, 1);
      s.draw_mesh(s.user, &node, FRAME_TARGET_MAIN, &id, in, 2);
      planned = rd_plan_count(d);
      s.pass(s.user, FRAME_TARGET_MAIN, 0);
      s.control_end(s.user, &w.ctl);
    }
    const int failed_alloc = alloc_fail_at >= 0 && alloc_count > alloc_fail_at;
    alloc_fail_at = -1;
    if (r == RD_OK && planned == 1 && !failed_alloc)
      clean_at = (int)k;
    else if (r == RD_OK && !failed_alloc)
      failures++;
    rd_free(d);
  }
  CHECK(clean_at > 0);
  printf("draw: an allocation failure at each of the first %d points of a plan is survived\n", clean_at);
  world_close(&w);
  return failures;
}

/* the pieces the plan needs, one at a time: the node's light environment, SkipPhase, the blend tables */
static int check_pieces(const char *assets)
{
  int failures = 0;
  world w;
  if (!world_open(&w, assets, 1, &failures)) {
    world_close(&w);
    return failures + 1;
  }
  const wz4_op *mop = find_material(w.doc, "intro_cube@13,5");
  CHECK(mop != NULL && make_cube(&w, mop));
  g_m34 id;
  g_m34_init(&id);
  const uint8_t in[2] = { G_TEST_IN, G_TEST_IN };

  /* the node names its light environment in its "LightEnv" parameter: the shader is made for that environment's switches */
  {
    const wz4_class_info *cls = wz4_class(WZ4C_Wz4Render_RenderMesh);
    CHECK(cls != NULL);
    uint32_t para[16];
    memset(para, 0, sizeof para);
    const int wenv = wz4_field_word(cls, "LightEnv");
    CHECK(wenv >= 0 && (uint32_t)wenv < 16 && cls->para_words <= 16);
    w.envs[0].dir_light = 1;
    w.envs[0].point_light = 0;
    w.envs[3].dir_light = 2;
    w.envs[3].point_light = 1;
    w.envs[3].features = 1;
    frame_node node;
    memset(&node, 0, sizeof node);
    node.kind = FRAME_RENDERMESH;
    node.mesh = w.m;
    node.n_clusters = 2;
    node.cls = cls;
    node.para = para;
    node.n_words = (uint32_t)cls->para_words;
    for (int e = 0; e < 2; e++) {
      para[wenv] = e ? 3u : 0u;
      w.sink.control(w.sink.user, &w.ctl);
      w.sink.pass(w.sink.user, FRAME_TARGET_MAIN, 1);
      w.sink.draw_mesh(w.sink.user, &node, FRAME_TARGET_MAIN, &id, in, 2);
      const rd_item *it = rd_plan_item(w.d, 0);
      CHECK(rd_plan_count(w.d) == 1 && it);
      if (it) {
        CHECK(it->env == (e ? 3 : 0) && it->shader->info.light_env == (e ? 3 : 0));
        CHECK(it->shader->info.dir_light == (e ? 2 : 1) && it->shader->info.point_light == (e ? 1 : 0));
      }
      w.sink.pass(w.sink.user, FRAME_TARGET_MAIN, 0);
      w.sink.control_end(w.sink.user, &w.ctl);
    }
    /* an index outside 0..15 is clamped (the original writes outside its array) */
    para[wenv] = 99u;
    w.sink.control(w.sink.user, &w.ctl);
    w.sink.pass(w.sink.user, FRAME_TARGET_MAIN, 1);
    w.sink.draw_mesh(w.sink.user, &node, FRAME_TARGET_MAIN, &id, in, 2);
    CHECK(rd_plan_count(w.d) == 1 && rd_plan_item(w.d, 0)->env == 15);
    para[wenv] = 0xffffffffu;
    w.sink.draw_mesh(w.sink.user, &node, FRAME_TARGET_MAIN, &id, in, 2);
    CHECK(rd_plan_item(w.d, rd_plan_count(w.d) - 1)->env == 0);
    w.sink.pass(w.sink.user, FRAME_TARGET_MAIN, 0);
    w.sink.control_end(w.sink.user, &w.ctl);
  }

  /* SkipPhase: a material that does not render in the Z passes is not planned there (sMTRL_NOZRENDER) */
  {
    wz4_op *wop = (wz4_op *)mop;
    const int wf = wz4_field_word(wop->cls, "Flags");
    const uint32_t keep = wop->words[wf];
    wop->words[wf] = keep | 0x01000000u;
    mg_ctx *x2 = NULL;
    rd *d2 = NULL;
    CHECK(mg_ctx_new(&x2, w.doc, w.bop) == MG_OK && rd_new(&d2, NULL, x2, NULL, 0) == RD_OK);
    world w2 = w;
    w2.d = d2;
    w2.m = NULL;
    rd_get_sink(d2, &w2.sink);
    CHECK(make_cube(&w2, mop));
    CHECK(run_pass(&w2, FRAME_TARGET_MAIN, &id, in, 2) == 1);
    CHECK(run_pass(&w2, FRAME_TARGET_ZNORMAL, &id, in, 2) == 0);
    CHECK(rd_get_stats(d2)->skipped_phase == 1 && rd_get_stats(d2)->draws == 1);
    wop->words[wf] = keep; /* the material is made when it is first drawn, so the flag stayed until here */
    mesh_free(w2.m);
    rd_free(d2);
    mg_ctx_free(x2);
  }

  /* the blend tables: every Direct3D 9 code and the ones nothing produces */
  CHECK(rd__blend_op(1) == GLR_FUNC_ADD && rd__blend_op(2) == GLR_FUNC_SUBTRACT && rd__blend_op(3) == GLR_FUNC_REVERSE_SUBTRACT && rd__blend_op(4) == GLR_MIN &&
        rd__blend_op(5) == GLR_MAX && rd__blend_op(0) == GLR_FUNC_ADD && rd__blend_op(7) == GLR_FUNC_ADD);
  CHECK(rd__blend_factor(1) == GLR_ZERO && rd__blend_factor(2) == GLR_ONE && rd__blend_factor(3) == GLR_SRC_COLOR &&
        rd__blend_factor(4) == GLR_ONE_MINUS_SRC_COLOR && rd__blend_factor(5) == GLR_SRC_ALPHA && rd__blend_factor(6) == GLR_ONE_MINUS_SRC_ALPHA &&
        rd__blend_factor(7) == GLR_DST_ALPHA && rd__blend_factor(8) == GLR_ONE_MINUS_DST_ALPHA && rd__blend_factor(9) == GLR_DST_COLOR &&
        rd__blend_factor(10) == GLR_ONE_MINUS_DST_COLOR && rd__blend_factor(11) == GLR_SRC_ALPHA_SATURATE && rd__blend_factor(14) == GLR_CONSTANT_COLOR &&
        rd__blend_factor(15) == GLR_ONE_MINUS_CONSTANT_COLOR && rd__blend_factor(12) == GLR_ONE && rd__blend_factor(0) == GLR_ONE);

  world_close(&w);
  return failures;
}

int suite_draw(int argc, char **argv)
{
  if (argc < 3) {
    printf("usage: draw <assets> <data>\n");
    return 2;
  }
  int failures = 0;
  failures += check_oracle_passes(argv[1], argv[2]);
  failures += check_plan_rules(argv[1]);
  failures += check_states(argv[1], argv[2]);
  failures += check_pieces(argv[1]);
  failures += check_allocation_failures(argv[1]);
  CHECK(alloc_live == 0);
  if (failures) printf("%d check(s) failed\n", failures);
  return failures ? 1 : 0;
}
