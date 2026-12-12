/* matgen.h: the modular materials (argv[1] = assets/, argv[2] = tests/data/).
 *
 * What is the truth and where it comes from:
 *  - tests/data/oracle_shaders.txt: the ORIGINAL ModMtrl/ShaderCreator (tools/oracle -shaders) wrote the shaders of every material and light-environment
 *    setup the production's 394 sampled frames reach (41 "variant" blocks: the HLSL text, the parameter, input, bind and texture lists and the vertex
 *    format), the passes of those frames ("mpass" lines) and a grid of 1512 shaders (every material x target x features x light masks) as hashes. The
 *    suite makes the same shaders from the pak's document and compares the text character by character;
 *  - properties that need no oracle: the Altona float format, the GLSL of every shader (structure, no int/float mixing), a vertex format that does
 *    not depend on the light environment, hostile documents, an allocation that fails at every point.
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

/* ---- the fixture ---- */

#define MAX_REPORT 12
static int reported;
#define REPORT(...)                                   \
  do {                                                \
    if (reported++ < MAX_REPORT) printf(__VA_ARGS__); \
  } while (0)

static uint32_t fnv_text(const char *t)
{
  uint32_t h = 2166136261u;
  for (size_t i = 0; t[i]; i++) {
    h ^= (uint32_t)(unsigned char)t[i];
    h *= 16777619u;
  }
  return h;
}

/* the first line where two texts differ, for the report */
static void report_diff(const char *what, const char *got, const char *want)
{
  int line = 1;
  const char *a = got, *b = want;
  while (*a && *b && *a == *b) {
    if (*a == '\n') line++;
    a++;
    b++;
  }
  const char *la = a, *lb = b;
  while (la > got && la[-1] != '\n') la--;
  while (lb > want && lb[-1] != '\n') lb--;
  char x[200], y[200];
  size_t i = 0;
  while (la[i] && la[i] != '\n' && i < sizeof x - 1) {
    x[i] = la[i];
    i++;
  }
  x[i] = 0;
  i = 0;
  while (lb[i] && lb[i] != '\n' && i < sizeof y - 1) {
    y[i] = lb[i];
    i++;
  }
  y[i] = 0;
  REPORT("%s differs at line %d:\n  got:  %s\n  want: %s\n", what, line, x, y);
}

typedef struct fx_reg {
  char name[64];
  int type, bind, index;
} fx_reg;
typedef struct fx_tex {
  int slot, flags, w, h, fmt;
} fx_tex;
typedef struct fx_stage {
  char *text;
  size_t text_n, text_cap;
  uint32_t hash;
  int len;
  fx_reg paras[64], binds[32], inputs[32];
  int n_paras, n_binds, n_inputs;
  fx_tex texs[16];
  int n_texs;
} fx_stage;

typedef struct fx_variant {
  char mtrl[128];
  int target, matrix, env;
  unsigned feat, ff, dir, point, spot, shadow;
  unsigned flags, blendc, blenda, atest, killl, kills, killf;
  int aref;
  unsigned format[16];
  int n_format;
  fx_stage st[2]; /* ps, vs */
} fx_variant;

static void stage_free(fx_stage *s) { free(s->text); }

static int starts(const char *s, const char *p) { return strncmp(s, p, strlen(p)) == 0; }

/* the next line of a buffer (modified in place); NULL at the end */
static char *next_line(char **cursor)
{
  char *c = *cursor;
  if (!*c) return NULL;
  char *e = strchr(c, '\n');
  if (e) {
    *e = 0;
    *cursor = e + 1;
  } else {
    *cursor = c + strlen(c);
  }
  return c;
}

static void stage_text_add(fx_stage *s, const char *line)
{
  const size_t n = strlen(line);
  if (s->text_n + n + 2 > s->text_cap) {
    s->text_cap = (s->text_cap + n + 2) * 2;
    s->text = (char *)realloc(s->text, s->text_cap);
  }
  memcpy(s->text + s->text_n, line, n);
  s->text_n += n;
  s->text[s->text_n++] = '\n';
  s->text[s->text_n] = 0;
}

/* reads one "variant" block (after its header line); returns 0 at the end of the block */
static int read_variant(char **cursor, const char *header, fx_variant *v)
{
  memset(v, 0, sizeof *v);
  const char *m = strstr(header, "mtrl=");
  const char *e = strstr(header, " target=");
  if (!m || !e || e - (m + 5) >= (long)sizeof v->mtrl) return 0;
  memcpy(v->mtrl, m + 5, (size_t)(e - (m + 5)));
  v->mtrl[e - (m + 5)] = 0;
  unsigned spot = 0, shadow = 0, ord, rnd, si, sf;
  sscanf(strstr(header, " target="), " target=%d matrix=%d env=%d feat=%x ff=%x dir=%x point=%x spot=%x shadow=%x ord=%x rand=%x sinner=%x sfall=%x",
         &v->target, &v->matrix, &v->env, &v->feat, &v->ff, &v->dir, &v->point, &spot, &shadow, &ord, &rnd, &si, &sf);
  v->spot = spot;
  v->shadow = shadow;
  int stage = -1;
  char *line;
  while ((line = next_line(cursor)) != NULL) {
    if (starts(line, "end")) return 1;
    if (starts(line, "state ")) {
      sscanf(line, "state flags=%x blendc=%x blenda=%x atest=%x aref=%d killl=%x kills=%x killf=%x", &v->flags, &v->blendc, &v->blenda, &v->atest, &v->aref,
             &v->killl, &v->kills, &v->killf);
    } else if (starts(line, "format")) {
      const char *p = line + 6;
      while (*p) {
        char *endp;
        unsigned long x = strtoul(p, &endp, 16);
        if (endp == p) break;
        if (v->n_format < 16) v->format[v->n_format++] = (unsigned)x;
        p = endp;
      }
    } else if (starts(line, "ps hash=") || starts(line, "vs hash=")) {
      stage = line[0] == 'p' ? 0 : 1;
      sscanf(line + 8, "%x len=%d", &v->st[stage].hash, &v->st[stage].len);
    } else if (starts(line, "> ") || (line[0] == '>' && !line[1])) {
      if (stage >= 0) stage_text_add(&v->st[stage], line[1] ? line + 2 : "");
    } else if (starts(line, "para ") && stage >= 0) {
      fx_stage *s = &v->st[stage];
      fx_reg *r = &s->paras[s->n_paras++];
      sscanf(line, "para %63s %d %d", r->name, &r->type, &r->index);
    } else if (starts(line, "bind ") && stage >= 0) {
      fx_stage *s = &v->st[stage];
      fx_reg *r = &s->binds[s->n_binds++];
      sscanf(line, "bind %63s %d %d %d", r->name, &r->type, &r->bind, &r->index);
    } else if (starts(line, "input ") && stage >= 0) {
      fx_stage *s = &v->st[stage];
      fx_reg *r = &s->inputs[s->n_inputs++];
      sscanf(line, "input %63s %d %d", r->name, &r->type, &r->index);
    } else if (starts(line, "tex ") && stage >= 0) {
      fx_stage *s = &v->st[stage];
      fx_tex *t = &s->texs[s->n_texs++];
      sscanf(line, "tex %d flags=%x %dx%d fmt=%x", &t->slot, &t->flags, &t->w, &t->h, &t->fmt);
    }
  }
  return 0;
}

/* ---- the context of a test: the document, the bitmaps, the materials ---- */

typedef struct tctx {
  pakfile pf;
  wz4_doc *doc;
  bop_cache *bop;
  mg_ctx *mg;
} tctx;

static int tctx_open(tctx *t, const char *assets, int *failures)
{
  memset(t, 0, sizeof *t);
  if (!open_pak(&t->pf, assets)) {
    printf("cannot open the package\n");
    (*failures)++;
    return 0;
  }
  t->doc = load_document(&t->pf, failures);
  if (!t->doc) return 0;
  bop_env benv = { 0, pak_loader, &t->pf };
  t->bop = bop_cache_new(t->doc, &benv);
  if (!t->bop || mg_ctx_new(&t->mg, t->doc, t->bop) != MG_OK) {
    printf("no caches\n");
    (*failures)++;
    return 0;
  }
  return 1;
}
static void tctx_close(tctx *t)
{
  mg_ctx_free(t->mg);
  bop_cache_free(t->bop);
  wz4_free(t->doc);
  close_pak(&t->pf);
}

/* the ModMaterial operator that the fixture names ("page@x,y") */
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

static int type_matches(const mg_reg *a, const fx_reg *b, int with_bind)
{ return strcmp(a->name, b->name) == 0 && a->type == b->type && a->index == b->index && (!with_bind || a->bind == b->bind); }

static int compare_stage(const char *tag, const mg_stage *got, const fx_stage *want, int is_vs)
{
  int failures = 0;
  if (strcmp(got->hlsl, want->text ? want->text : "") != 0) {
    report_diff(tag, got->hlsl, want->text ? want->text : "");
    failures++;
  } else if (fnv_text(got->hlsl) != want->hash || (int)strlen(got->hlsl) != want->len) {
    REPORT("%s: the oracle's hash or length of the same text differs\n", tag);
    failures++;
  }
  if (got->n_paras != want->n_paras) {
    REPORT("%s: %d paras, want %d\n", tag, got->n_paras, want->n_paras);
    failures++;
  } else {
    for (int i = 0; i < got->n_paras; i++)
      if (!type_matches(&got->paras[i], &want->paras[i], 0)) {
        REPORT("%s: para %d is %s %d %d, want %s %d %d\n", tag, i, got->paras[i].name, got->paras[i].type, got->paras[i].index, want->paras[i].name,
               want->paras[i].type, want->paras[i].index);
        failures++;
      }
  }
  if (got->n_binds != want->n_binds) {
    REPORT("%s: %d binds, want %d\n", tag, got->n_binds, want->n_binds);
    failures++;
  } else {
    for (int i = 0; i < got->n_binds; i++)
      if (!type_matches(&got->binds[i], &want->binds[i], 1)) {
        REPORT("%s: bind %d is %s, want %s\n", tag, i, got->binds[i].name, want->binds[i].name);
        failures++;
      }
  }
  if (got->n_inputs != want->n_inputs) {
    REPORT("%s: %d inputs, want %d\n", tag, got->n_inputs, want->n_inputs);
    failures++;
  } else {
    for (int i = 0; i < got->n_inputs; i++)
      if (!type_matches(&got->inputs[i], &want->inputs[i], 0)) {
        REPORT("%s: input %d is %s %d, want %s %d\n", tag, i, got->inputs[i].name, got->inputs[i].index, want->inputs[i].name, want->inputs[i].index);
        failures++;
      }
  }
  if (got->n_texs != want->n_texs) {
    REPORT("%s: %d textures, want %d\n", tag, got->n_texs, want->n_texs);
    failures++;
  } else {
    for (int i = 0; i < got->n_texs; i++) {
      const mg_texref *t = &got->texs[i];
      if (t->slot != want->texs[i].slot || t->flags != want->texs[i].flags || t->tex->xsize != want->texs[i].w || t->tex->ysize != want->texs[i].h ||
          (t->tex->format & BMP_TEX_FORMAT) != want->texs[i].fmt) {
        REPORT("%s: texture %d is slot %d flags %x %dx%d fmt %x, want slot %d flags %x %dx%d fmt %x\n", tag, i, t->slot, t->flags, t->tex->xsize, t->tex->ysize,
               t->tex->format & BMP_TEX_FORMAT, want->texs[i].slot, want->texs[i].flags, want->texs[i].w, want->texs[i].h, want->texs[i].fmt);
        failures++;
      }
    }
  }
  (void)is_vs;
  return failures;
}

static mg_info info_of(const fx_variant *v)
{
  mg_info info;
  memset(&info, 0, sizeof info);
  info.features = (int32_t)v->feat;
  info.feature_flags = (int32_t)v->ff;
  info.light_env = (uint8_t)v->env;
  info.matrix_mode = (uint8_t)v->matrix;
  info.render_target = (uint8_t)v->target;
  info.dir_light = (uint8_t)v->dir;
  info.point_light = (uint8_t)v->point;
  info.spot_light = (uint8_t)v->spot;
  info.shadow = (uint8_t)v->shadow;
  return info;
}

/* CUBE_DUMP_GLSL=<dir>: writes the GLSL of every shader the checks make, for tools/check_glsl.sh (a validator outside the process) */
static void dump_glsl(const mg_shader *sh, const char *key, int serial)
{
  const char *dir = getenv("CUBE_DUMP_GLSL");
  if (!dir) return;
  /* a Tex2D with an aux mode in the vertex shader (Displace) reads col_aux, which only the pixel shader declares: the original's HLSL
     is as invalid as this GLSL, a combination the production does not use, so it is not a shader to validate */
  if (strstr(sh->vs.glsl, "col_aux") && !strstr(sh->vs.glsl, "float3 col_aux")) return;
  for (int stage = 0; stage < 2; stage++) {
    char path[1200];
    snprintf(path, sizeof path, "%s/s%04d_%s.%s", dir, serial, stage ? "vs" : "ps", stage ? "vert" : "frag");
    FILE *f = fopen(path, "wb");
    if (!f) continue;
    (void)key;
    fputs(stage ? sh->vs.glsl : sh->ps.glsl, f);
    fclose(f);
  }
}

/* Properties of the GLSL that need no reference: it is the same program as the HLSL (the same fragments, so the same lists), self-contained, and
   free of what only HLSL knows. glslang (tools/check_glsl.sh) and the real drivers (the player's --compile-all) judge the rest. */
static int count_str(const char *hay, const char *needle)
{
  int n = 0;
  for (const char *p = hay; (p = strstr(p, needle)) != NULL; p += strlen(needle)) n++;
  return n;
}

static int check_glsl_equiv(const mg_shader *sh, const char *tag);

static int check_glsl(const mg_shader *sh, const char *tag)
{
  int failures = 0;
  const mg_stage *st[2] = { &sh->ps, &sh->vs };
  for (int k = 0; k < 2; k++) {
    const char *g = st[k]->glsl, *pfx = k ? "vs" : "ps";
    char want[64];
    int bad = 0;
    bad |= strncmp(g, "#version 300 es\n", 16) != 0;
    bad |= strstr(g, "void main()\n{") == NULL;
    bad |= strstr(g, "tex2D(") || strstr(g, "tex2Dlod(") || strstr(g, "mul(") || strstr(g, "float3x4") || strstr(g, "row_major") || strstr(g, "register(");
    bad |= strstr(g, k ? "gl_Position = vec4(o_ss_pos.xy,2.0*o_ss_pos.z-o_ss_pos.w,o_ss_pos.w);\n}\n" : "layout(location=0) out float4 o_color;") == NULL;
    snprintf(want, sizeof want, "uniform float4 %s_para[%d];", pfx, st[k]->para_size);
    bad |= strstr(g, want) == NULL;
    bad |= count_str(g, "uniform sampler2D ") != st[k]->n_texs;
    for (int i = 0; i < st[k]->n_texs; i++) {
      snprintf(want, sizeof want, "uniform sampler2D %s_tex%d;", pfx, i);
      bad |= strstr(g, want) == NULL;
    }
    /* an integer constant where GLSL ES 3.00 wants a float: these lines only exist in the HLSL text */
    bad |= strstr(g, "float3 col_light = 0;") != NULL || strstr(g, "lighti[0] = 1;") != NULL || strstr(g, "dist = 1/(") != NULL ||
           strstr(g, "(1-fogfactor)") != NULL;
    /* the stages are two views of one program: every varying the vertex shader writes, the pixel shader declares */
    if (k) {
      for (int i = 0; i < sh->n_varyings; i++) {
        snprintf(want, sizeof want, "out float4 t%d;", i);
        bad |= strstr(g, want) == NULL;
      }
      bad |= count_str(g, "\nout float4 t") != sh->n_varyings;
    } else {
      for (int i = 0; i < sh->n_varyings; i++) {
        snprintf(want, sizeof want, "in float4 t%d;", i);
        bad |= strstr(g, want) == NULL;
      }
      bad |= count_str(g, "\nin float4 t") != sh->n_varyings;
    }
    if (bad) {
      REPORT("%s: the %s GLSL breaks an invariant\n", tag, pfx);
      failures++;
    }
  }
  return failures;
}

static int check_oracle_variants(tctx *t, char *fixture, int *n_variants, int *n_grid)
{
  int failures = 0;
  char *cursor = fixture;
  char *line;
  while ((line = next_line(&cursor)) != NULL) {
    if (starts(line, "variant ")) {
      fx_variant *v = (fx_variant *)calloc(1, sizeof *v);
      if (!read_variant(&cursor, line, v)) {
        printf("the fixture's variant block is cut\n");
        failures++;
        stage_free(&v->st[0]);
        stage_free(&v->st[1]);
        free(v);
        break;
      }
      (*n_variants)++;
      const wz4_op *op = find_material(t->doc, v->mtrl);
      mg_material *mat = NULL;
      char tag[200];
      snprintf(tag, sizeof tag, "%s target %d feat %x dir %x point %x", v->mtrl, v->target, v->feat, v->dir, v->point);
      if (!op || mg_material_get(t->mg, op, &mat) != MG_OK) {
        REPORT("%s: the material cannot be built: %s\n", tag, op ? mg_error(t->mg) : "no such operator");
        failures++;
      } else {
        if (mg_material_flags(mat) != v->flags || mg_material_blend_color(mat) != v->blendc || mg_material_blend_alpha(mat) != v->blenda) {
          REPORT("%s: state flags %x blend %x/%x, want %x %x/%x\n", tag, mg_material_flags(mat), mg_material_blend_color(mat), mg_material_blend_alpha(mat),
                 v->flags, v->blendc, v->blenda);
          failures++;
        }
        int aref = 0;
        if ((unsigned)mg_material_alpha_test(mat, &aref) != v->atest || aref != v->aref) {
          REPORT("%s: alpha test differs\n", tag);
          failures++;
        }
        const mg_info info = info_of(v);
        const mg_shader *sh = NULL;
        const mg_result r = mg_shader_get(t->mg, mat, &info, &sh);
        if (r != MG_OK) {
          REPORT("%s: the shader cannot be made: %s (%s)\n", tag, mg_result_string(r), mg_error(t->mg));
          failures++;
        } else {
          dump_glsl(sh, tag, 5000 + *n_variants);
          failures += check_glsl(sh, tag) + check_glsl_equiv(sh, tag);
          failures += compare_stage(tag, &sh->ps, &v->st[0], 0);
          char vt[220];
          snprintf(vt, sizeof vt, "%s (vs)", tag);
          failures += compare_stage(vt, &sh->vs, &v->st[1], 1);
          int nf = 0;
          while (sh->format[nf]) nf++;
          int same = nf == v->n_format;
          for (int i = 0; same && i < nf; i++) same = sh->format[i] == v->format[i];
          if (!same) {
            REPORT("%s: the vertex format differs (%d descriptors, want %d)\n", tag, nf, v->n_format);
            failures++;
          }
        }
      }
      stage_free(&v->st[0]);
      stage_free(&v->st[1]);
      free(v);
    }
  }
  (void)n_grid;
  return failures;
}

/* the grid lines: hashes of every shader over material x target x features x light masks */
static int check_oracle_grid(tctx *t, char *fixture, int *n_grid)
{
  int failures = 0;
  char *cursor = fixture;
  char *line;
  while ((line = next_line(&cursor)) != NULL) {
    if (!starts(line, "grid ")) continue;
    (*n_grid)++;
    char key[128];
    unsigned feat, dir, point, psh, vsh;
    const char *kend = strstr(line, " target=");
    if (!kend || kend - (line + 5) >= (long)sizeof key) continue;
    memcpy(key, line + 5, (size_t)(kend - (line + 5)));
    key[kend - (line + 5)] = 0;
    int target, pl, pp, pi, pt, vl, vp, vb, vt, err;
    const char *q = strstr(line, " target=");
    const int cached =
      strstr(line, " cached") != NULL; /* the original made this info before (a frame's shader, or masked to the same bits): only the format is listed */
    psh = vsh = 0;
    pl = pp = pi = pt = vl = vp = vb = vt = 0;
    if (cached)
      sscanf(q, " target=%d feat=%x dir=%x point=%x", &target, &feat, &dir, &point);
    else
      sscanf(q, " target=%d feat=%x dir=%x point=%x ps=%x:%d:%d:%d:%d vs=%x:%d:%d:%d:%d", &target, &feat, &dir, &point, &psh, &pl, &pp, &pi, &pt, &vsh, &vl,
             &vp, &vb, &vt);
    const char *f = strstr(line, " format");
    unsigned format[16];
    int nf = 0;
    if (f) {
      f += 7;
      while (*f && !(f[0] == ' ' && f[1] == 'e' && f[2] == 'r')) {
        char *e;
        unsigned long x = strtoul(f, &e, 16);
        if (e == f) break;
        if (nf < 16) format[nf++] = (unsigned)x;
        f = e;
      }
    }
    err = strstr(line, "err=1") != NULL;
    const wz4_op *op = find_material(t->doc, key);
    mg_material *mat = NULL;
    if (!op || mg_material_get(t->mg, op, &mat) != MG_OK) {
      REPORT("grid %s: the material cannot be built: %s\n", key, op ? mg_error(t->mg) : "no such operator");
      failures++;
      continue;
    }
    mg_info info;
    memset(&info, 0, sizeof info);
    info.matrix_mode = MG_MATRIX_ONE;
    info.render_target = (uint8_t)target;
    info.feature_flags = mg_material_feature_flags(mat);
    info.features = (int32_t)feat;
    info.dir_light = (uint8_t)dir;
    info.point_light = (uint8_t)point;
    const mg_shader *sh = NULL;
    const mg_result r = mg_shader_get(t->mg, mat, &info, &sh);
    if (r != MG_OK) {
      REPORT("grid %s target %d feat %x dir %x point %x: %s (%s)\n", key, target, feat, dir, point, mg_result_string(r), mg_error(t->mg));
      failures++;
      continue;
    }
    dump_glsl(sh, key, 10000 + *n_grid);
    failures += check_glsl(sh, key) + check_glsl_equiv(sh, key);
    {
      /* the vertex format must not depend on the light environment (the original's comment: the geometry is made once per material and target) */
      static char keys[64][160];
      static unsigned fmts[64][8];
      static int fmt_n[64], n_keys;
      char k[160];
      snprintf(k, sizeof k, "%s/%d", key, target);
      int idx = 0;
      while (idx < n_keys && strcmp(keys[idx], k) != 0) idx++;
      int ng = 0;
      while (sh->format[ng] && ng < 8) ng++;
      if (idx == n_keys && n_keys < 64) {
        snprintf(keys[idx], sizeof keys[idx], "%s", k);
        for (int i = 0; i < ng; i++) fmts[idx][i] = sh->format[i];
        fmt_n[idx] = ng;
        n_keys++;
      } else if (idx < n_keys) {
        int same = fmt_n[idx] == ng;
        for (int i = 0; same && i < ng; i++) same = fmts[idx][i] == sh->format[i];
        if (!same) {
          REPORT("%s: the vertex format depends on the light environment\n", k);
          failures++;
        }
      }
    }
    int bad = err;
    if (!cached) bad |= fnv_text(sh->ps.hlsl) != psh || (int)strlen(sh->ps.hlsl) != pl || sh->ps.n_paras != pp || sh->ps.n_inputs != pi || sh->ps.n_texs != pt;
    if (!cached) bad |= fnv_text(sh->vs.hlsl) != vsh || (int)strlen(sh->vs.hlsl) != vl || sh->vs.n_paras != vp || sh->vs.n_binds != vb || sh->vs.n_texs != vt;
    int ng = 0;
    while (sh->format[ng]) ng++;
    bad |= ng != nf;
    for (int i = 0; !bad && i < ng; i++) bad |= sh->format[i] != format[i];
    if (bad) {
      REPORT("grid %s target %d feat %x dir %x point %x differs: ps %08x:%d:%d:%d:%d want %08x:%d:%d:%d:%d; vs %08x:%d:%d:%d:%d want %08x:%d:%d:%d:%d\n", key,
             target, feat, dir, point, fnv_text(sh->ps.hlsl), (int)strlen(sh->ps.hlsl), sh->ps.n_paras, sh->ps.n_inputs, sh->ps.n_texs, psh, pl, pp, pi, pt,
             fnv_text(sh->vs.hlsl), (int)strlen(sh->vs.hlsl), sh->vs.n_paras, sh->vs.n_binds, sh->vs.n_texs, vsh, vl, vp, vb, vt);
      failures++;
    }
  }
  return failures;
}

/* Altona's %f: the digits of the production's constants and the corners of sFormatString */
static int check_float_format(void)
{
  int failures = 0;
  static const struct {
    float v;
    const char *want;
  } c[] = {
    { 0.0f, "0.00000" },       { 1.0f, "1.00000" },       { -0.5f, "-0.50000" },    { 0.2f, "0.20000" },
    { 32.0f, "32.0000" },      { 128.0f, "128.000" },     { 1024.0f, "1024.00" },   { 100000.0f, "100000" },
    { 1000000.0f, "1000000" }, { 0.001f, "0.00100" },     { -1.0f, "-1.0000" },     { 6.2831855f, "6.28319" },
    { 0.5f, "0.50000" },       { 0.99999f, "0.99999" },   { 0.999999f, "1.00000" }, { 255.0f / 255.0f, "1.00000" },
    { 3.0f, "3.00000" },       { 12345.678f, "12345.7" },
  };
  for (size_t i = 0; i < sizeof c / sizeof c[0]; i++) {
    char b[64];
    mg_format_float(b, sizeof b, c[i].v);
    if (strcmp(b, c[i].want) != 0) {
      printf("%%f of %.9g is \"%s\", want \"%s\"\n", (double)c[i].v, b, c[i].want);
      failures++;
    }
  }
  return failures;
}

/* ================================================================================================================================
   properties that need no oracle
   ================================================================================================================================ */

static uint32_t rng_state = 1;
static uint32_t rnd(void)
{
  rng_state = rng_state * 1664525u + 1013904223u;
  return rng_state >> 8;
}
static float rnd_float(float lo, float hi) { return lo + (hi - lo) * ((float)(rnd() & 0xffff) / 65535.0f); }

/* the first ModMaterial of the document that a fixture variant names (any will do for the structural tests) */
static const wz4_op *first_material(const wz4_doc *doc, const char *key)
{
  const wz4_op *op = find_material(doc, key);
  return op;
}

static float pow10i(int e)
{
  float r = 1.0f;
  for (; e > 0; e--) r *= 10.0f;
  for (; e < 0; e++) r /= 10.0f;
  return r;
}

static int check_float_format_fuzz(void)
{
  int failures = 0;
  char b[64];
  for (int i = 0; i < 20000; i++) {
    const float v = (rnd_float(-1.0f, 1.0f) < 0 ? -1.0f : 1.0f) * rnd_float(1.0f, 9.99f) * pow10i((int)rnd_float(-4.0f, 5.99f));
    mg_format_float(b, sizeof b, v);
    const double back = atof(b);
    /* 7 digits at most, one less for a negative number, none after the point from 100000 on: the error is half a unit of the last digit */
    const double av = fabs((double)v);
    int e10 = 0;
    for (double x = av; x >= 10.0; x /= 10.0) e10++;
    for (double x = av; x < 1.0; x *= 10.0) e10--;
    int frac = 5 - e10 - (v < 0 ? 1 : 0);
    frac = frac < 0 ? 0 : (frac > 5 ? 5 : frac);
    const double tol = (frac == 0 ? 1.0 : 0.5 * (double)pow10i(-frac) * 1.01) + av * 1e-7; /* without a fraction the original truncates */
    if (fabs(back - (double)v) > tol) {
      printf("%%f of %.9g is \"%s\"\n", (double)v, b);
      failures++;
      break;
    }
  }
  /* the corners: no crash, always text, never beyond the buffer */
  const uint32_t specials[] = {
    0x7f800000u, 0xff800000u, 0x7fc00000u, 0x00000001u, 0x007fffffu, 0x80000000u, 0x7f7fffffu, 0xff7fffffu, 0x3f800000u, 0x4b800000u
  };
  for (size_t i = 0; i < sizeof specials / sizeof specials[0]; i++) {
    float v;
    memcpy(&v, &specials[i], 4);
    char small[10];
    memset(small, 'x', sizeof small);
    mg_format_float(small, sizeof small, v);
    CHECK(memchr(small, 0, sizeof small) != NULL);
    mg_format_float(b, sizeof b, v);
    CHECK(b[0] != 0);
  }
  return failures;
}

static int check_state_and_info(tctx *t)
{
  int failures = 0;
  const wz4_op *op = first_material(t->doc, "intro_cube@13,5");
  mg_material *m = NULL;
  CHECK(op && mg_material_get(t->mg, op, &m) == MG_OK && m);
  if (!m) return failures + 1;
  /* the same operator gives the same material */
  mg_material *again = NULL;
  CHECK(mg_material_get(t->mg, op, &again) == MG_OK && again == m);
  CHECK(mg_material_op(m) == op && mg_material_module_count(m) > 0);

  /* CachedModInfo: the light environment masked by what the material allows */
  frame_lightenv le;
  memset(&le, 0, sizeof le);
  le.features = 7;
  le.dir_light = 0xff;
  le.point_light = 0x0f;
  le.spot_light = 0x03;
  le.shadow = 0xff;
  le.shadow_ord = 0x55;
  mg_info info;
  mg_info_make(m, &le, 5, MG_TARGET_ZNORMAL | MG_MATRIX_ONE, &info);
  CHECK(info.light_env == 5 && info.render_target == MG_TARGET_ZNORMAL && info.matrix_mode == MG_MATRIX_ONE);
  CHECK(info.features == (7 & 1) && info.dir_light == 0xff && info.point_light == 0x0f && info.spot_light == 0x03); /* AllowFeatures = fog only */
  CHECK(info.shadow == 0xff && info.shadow_ord == 0x55);
  /* a light environment that asks for what the port does not have is refused when the shader is made, not drawn wrongly */
  const mg_shader *sh = NULL;
  CHECK(mg_shader_get(t->mg, m, &info, &sh) == MG_ERR_UNSUPPORTED && sh == NULL);
  info.spot_light = 0;
  info.shadow = 0;
  info.shadow_ord = 0;
  CHECK(mg_shader_get(t->mg, m, &info, &sh) == MG_OK && sh != NULL);
  const mg_shader *same = NULL;
  CHECK(mg_shader_get(t->mg, m, &info, &same) == MG_OK && same == sh); /* cached */
  mg_info other = info;
  other.matrix_mode = 0x10;                                            /* skinning */
  CHECK(mg_shader_get(t->mg, m, &other, &same) == MG_ERR_UNSUPPORTED);
  other = info;
  other.render_target = MG_TARGET_WIRE;
  CHECK(mg_shader_get(t->mg, m, &other, &same) == MG_ERR_UNSUPPORTED);

  /* ModMtrl::SkipPhase */
  CHECK(mg_skip_phase(m, MG_TARGET_MAIN, 0, -1) == 0);
  CHECK(mg_skip_phase(m, MG_TARGET_ZNORMAL, 0, -1) == 0); /* the production's materials all render in the Z pass */
  CHECK(mg_skip_phase(m, MG_TARGET_ZONLY, 0, -1) == 1);   /* shadow pass of a light environment that renders no shadows */
  CHECK(mg_skip_phase(m, MG_TARGET_ZONLY, 3, 3) == mg_material_feature_flags(m) % 2);
  return failures;
}

/* the constants of a viewport: Calc(view) */
static int check_env(void)
{
  int failures = 0;
  g_viewport v;
  g_viewport_init(&v);
  g_viewport_set_target(&v, 0, 0, 1280, 720, 1280, 720, 1280.0f / 720.0f);
  g_viewport_set_zoom(&v, 1.2f);
  g_m34 cam;
  g_m34_init(&cam);
  g_m34_euler_xyz(&cam, 0.3f, -0.7f, 0.1f);
  cam.l = g_v3_make(1.5f, -2.0f, 4.0f);
  v.camera = cam;
  g_m34 view = cam;
  CHECK(g_m34_invert34(&view));
  v.view = view;
  v.model = (g_m34){ { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 } };
  g_viewport_prepare(&v);
  v.camera = cam;
  v.view = view;

  frame_lightenv le;
  memset(&le, 0, sizeof le);
  le.ws_ground_fog_plane = g_v4_make(0.0f, 1.0f, 0.0f, 2.0f);
  le.clip[0] = g_v4_make(1.0f, 0.0f, 0.0f, 3.0f);
  le.lights[2].mode = 0x80;
  le.lights[2].ws_dir_ = g_v3_make(0, 0, 1);
  le.lights[2].ws_pos_ = g_v3_make(0, 0, 0);
  le.lights[2].sm_base_bias = 4.0f;
  mg_env e;
  mg_env_from_lightenv(&e, &le);
  mg_env_calc(&e, &v);
  CHECK(fabsf(e.clip_far_r - 1.0f / v.clip_far) < 1e-9f);
  CHECK(e.z_proj_a == v.proj.k.z && e.z_proj_b == v.proj.l.z / v.clip_far);
  CHECK(memcmp(e.ws_ss, &v.model_screen, sizeof e.ws_ss) == 0);
  CHECK(e.ws_campos[0] == 1.5f && e.ws_campos[1] == -2.0f && e.ws_campos[2] == 4.0f && e.ws_campos[3] == 1.0f);
  CHECK(fabsf(e.lights[2].sm_base_bias_over_clip_far - 4.0f * e.clip_far_r) < 1e-9f);
  /* a headlight follows the camera: its direction is the camera's z axis, its position the camera's */
  CHECK(fabsf(e.lights[2].ws_dir[0] - cam.k.x) < 1e-6f && fabsf(e.lights[2].ws_dir[1] - cam.k.y) < 1e-6f && fabsf(e.lights[2].ws_dir[2] - cam.k.z) < 1e-6f);
  CHECK(fabsf(e.lights[2].ws_pos[0] - cam.l.x) < 1e-6f && fabsf(e.lights[2].ws_pos[2] - cam.l.z) < 1e-6f);
  /* ws_cs is the world-to-camera matrix as three rows of four: a point of the world maps to what the camera sees */
  const g_v3 p = g_v3_make(0.5f, 1.0f, -2.0f);
  const g_v3 pc = g_v3_pos_mul(p, &view);
  const float cx = e.ws_cs[0] * p.x + e.ws_cs[1] * p.y + e.ws_cs[2] * p.z + e.ws_cs[3];
  const float cy = e.ws_cs[4] * p.x + e.ws_cs[5] * p.y + e.ws_cs[6] * p.z + e.ws_cs[7];
  const float cz = e.ws_cs[8] * p.x + e.ws_cs[9] * p.y + e.ws_cs[10] * p.z + e.ws_cs[11];
  CHECK(fabsf(cx - pc.x) < 1e-5f && fabsf(cy - pc.y) < 1e-5f && fabsf(cz - pc.z) < 1e-5f);
  /* a plane given in the world and the same plane in camera space agree on the distance of a point */
  const float dw = e.ws_ground_fog_plane[0] * p.x + e.ws_ground_fog_plane[1] * p.y + e.ws_ground_fog_plane[2] * p.z + e.ws_ground_fog_plane[3];
  const float dc = e.cs_ground_fog_plane[0] * pc.x + e.cs_ground_fog_plane[1] * pc.y + e.cs_ground_fog_plane[2] * pc.z + e.cs_ground_fog_plane[3];
  CHECK(fabsf(dw - dc) < 1e-4f);
  const float cw = e.clip[0][0] * p.x + e.clip[0][3];
  const float cc = e.cs_clip[0][0] * pc.x + e.cs_clip[0][1] * pc.y + e.cs_clip[0][2] * pc.z + e.cs_clip[0][3];
  CHECK(fabsf(cw - cc) < 1e-4f);
  return failures;
}

/* the constant array of a stage: every parameter lands where the shader reads it */
static int check_fill(tctx *t)
{
  int failures = 0;
  const wz4_op *op = find_material(t->doc, "wabergrid@17,8");
  mg_material *m = NULL;
  CHECK(op && mg_material_get(t->mg, op, &m) == MG_OK);
  if (!m) return failures + 1;
  frame_lightenv le;
  memset(&le, 0, sizeof le);
  le.features = 1;
  le.dir_light = 2;
  le.point_light = 1;
  le.fog_add = -8.0f;
  le.fog_mul = 0.03125f;
  le.fog_density = 0.75f;
  le.fog_color = g_v3_make(0.1f, 0.2f, 0.3f);
  le.ambient = g_v3_make(0.4f, 0.5f, 0.6f);
  le.lights[0].ws_pos = g_v3_make(1, 2, 3);
  le.lights[0].range = 9.0f;
  le.lights[0].col_front = g_v3_make(7, 8, 9);
  le.lights[1].ws_dir = g_v3_make(0.1f, 0.2f, 0.3f);
  le.vector[4] = g_v4_make(11, 12, 13, 14);
  le.color[0] = g_v3_make(0.5f, 0.25f, 0.125f);
  mg_info info;
  mg_info_make(m, &le, 0, MG_TARGET_MAIN | MG_MATRIX_ONE, &info);
  const mg_shader *sh = NULL;
  CHECK(mg_shader_get(t->mg, m, &info, &sh) == MG_OK && sh);
  if (!sh) return failures + 1;
  mg_env e;
  mg_env_from_lightenv(&e, &le);
  float ps[MG_PS_PARA * 4];
  mg_stage_fill(&sh->ps, &e, ps);
  for (int i = 0; i < sh->ps.n_paras; i++) {
    const mg_reg *r = &sh->ps.paras[i];
    const float *v = &ps[r->index];
    if (!strcmp(r->name, "FogAdd"))
      CHECK(v[0] == -8.0f);
    else if (!strcmp(r->name, "FogMul"))
      CHECK(v[0] == 0.03125f);
    else if (!strcmp(r->name, "FogDensity"))
      CHECK(v[0] == 0.75f);
    else if (!strcmp(r->name, "FogColor"))
      CHECK(v[0] == 0.1f && v[1] == 0.2f && v[2] == 0.3f);
    else if (!strcmp(r->name, "Ambient"))
      CHECK(v[0] == 0.4f && v[1] == 0.5f && v[2] == 0.6f);
    else if (!strcmp(r->name, "ws_LightPos0"))
      CHECK(v[0] == 1 && v[1] == 2 && v[2] == 3);
    else if (!strcmp(r->name, "LightRange0"))
      CHECK(v[0] == 9.0f);
    else if (!strcmp(r->name, "LightColFront0"))
      CHECK(v[0] == 7 && v[1] == 8 && v[2] == 9);
    else if (!strcmp(r->name, "ws_LightDir1"))
      CHECK(v[0] == 0.1f && v[1] == 0.2f && v[2] == 0.3f);
    else if (!strcmp(r->name, "Vector4"))
      CHECK(v[0] == 11 && v[1] == 12 && v[2] == 13 && v[3] == 14);
    else if (!strcmp(r->name, "Color0"))
      CHECK(v[0] == 0.5f && v[1] == 0.25f && v[2] == 0.125f);
  }
  /* the registers the copy loops write never overlap, and stay inside the array */
  for (int s = 0; s < 2; s++) {
    const mg_stage *st = s ? &sh->vs : &sh->ps;
    uint8_t used[256];
    memset(used, 0, sizeof used);
    for (int i = 0; i < st->n_copy; i++) {
      for (int k = 0; k < st->copy[i].count; k++) {
        const int at = st->copy[i].dst + k;
        CHECK(at >= 0 && at < st->para_size * 4 && at < 256);
        if (at >= 0 && at < 256) {
          CHECK(!used[at]);
          used[at] = 1;
        }
      }
    }
  }
  return failures;
}

/* the document is untrusted: an operator that is not a module, a loop, an unknown addressing mode */
static int check_hostile(tctx *t)
{
  int failures = 0;
  const wz4_op *mop = find_material(t->doc, "wabergrid@17,8");
  CHECK(mop != NULL);
  if (!mop) return 1;
  const uint32_t n_in = mop->n_inputs;
  /* find the Tex2D, Diffuse and Phong-like operators this material wires */
  wz4_op *tex = NULL, *diffuse = NULL;
  for (uint32_t i = 0; i < t->doc->n_ops; i++) {
    wz4_op *o = t->doc->ops[i];
    if (!tex && o->class_index == WZ4C_ModShaderSampler_Tex2D) tex = o;
    if (!diffuse && o->class_index == WZ4C_ModShader_Diffuse) diffuse = o;
  }
  CHECK(tex && diffuse && n_in > 0);
  if (!tex || !diffuse) return failures + 1;
  mg_ctx *x = NULL;
  CHECK(mg_ctx_new(&x, t->doc, t->bop) == MG_OK);
  mg_material *m = NULL;

  /* an unknown addressing mode in a texture's flags */
  {
    const int w = wz4_field_word(tex->cls, "Flags");
    const uint32_t keep = tex->words[w];
    tex->words[w] = 0x70;
    const wz4_op *consumer = NULL;
    for (uint32_t i = 0; i < t->doc->n_ops && !consumer; i++) {
      const wz4_op *o = t->doc->ops[i];
      if (o->class_index != WZ4C_ModMtrl_ModMaterial) continue;
      mg_ctx *probe = NULL;
      mg_ctx_new(&probe, t->doc, t->bop);
      if (mg_material_get(probe, o, &m) != MG_OK) consumer = o;
      mg_ctx_free(probe);
    }
    CHECK(consumer != NULL); /* some material uses that Tex2D, and is refused with an error, not a crash */
    tex->words[w] = keep;
  }
  /* a module graph that loops: some Diffuse operator is wired into a material, and making that material stops at the depth limit */
  {
    int refused = 0;
    for (uint32_t d = 0; d < t->doc->n_ops && !refused; d++) {
      wz4_op *dop = t->doc->ops[d];
      if (dop->class_index != WZ4C_ModShader_Diffuse || dop->n_inputs == 0) continue;
      wz4_op *saved = dop->inputs[0];
      dop->inputs[0] = dop;
      for (uint32_t i = 0; i < t->doc->n_ops && !refused; i++) {
        const wz4_op *o = t->doc->ops[i];
        if (o->class_index != WZ4C_ModMtrl_ModMaterial) continue;
        mg_ctx *probe = NULL;
        mg_ctx_new(&probe, t->doc, t->bop);
        if (mg_material_get(probe, o, &m) == MG_ERR_LIMIT) refused = 1;
        mg_ctx_free(probe);
      }
      dop->inputs[0] = saved;
    }
    CHECK(refused);
  }
  /* an operator of another class */
  {
    const int ci = tex->class_index;
    const wz4_class_info *cls = tex->cls;
    const int other = 0; /* a class of the table that is no module */
    CHECK(wz4_class(other) != NULL && other != WZ4C_ModShaderSampler_Tex2D);
    if (wz4_class(other)) {
      tex->class_index = other;
      tex->cls = wz4_class(other);
      int unsupported = 0;
      for (uint32_t i = 0; i < t->doc->n_ops; i++) {
        const wz4_op *o = t->doc->ops[i];
        if (o->class_index != WZ4C_ModMtrl_ModMaterial) continue;
        mg_ctx *probe = NULL;
        mg_ctx_new(&probe, t->doc, t->bop);
        if (mg_material_get(probe, o, &m) == MG_ERR_UNSUPPORTED) unsupported++;
        mg_ctx_free(probe);
      }
      CHECK(unsupported > 0 && strstr(mg_error(x), "") != NULL);
      tex->class_index = ci;
      tex->cls = cls;
    }
  }
  /* arguments */
  CHECK(mg_material_get(NULL, mop, &m) == MG_ERR_ARGUMENT && mg_material_get(x, NULL, &m) == MG_ERR_ARGUMENT);
  CHECK(mg_material_get(x, tex, &m) == MG_ERR_FORMAT); /* not a ModMaterial */
  CHECK(mg_ctx_new(NULL, t->doc, t->bop) == MG_ERR_ARGUMENT);
  mg_ctx *none = NULL;
  CHECK(mg_ctx_new(&none, NULL, NULL) == MG_ERR_ARGUMENT && none == NULL);
  mg_ctx_free(NULL);
  mg_ctx_free(x);
  return failures;
}

/* an allocation that fails at every point: an error, no leak, and the same result once it succeeds */
static int check_allocation_failures(tctx *t)
{
  int failures = 0;
  const wz4_op *op = find_material(t->doc, "krams@16,10");
  CHECK(op != NULL);
  if (!op) return 1;
  uint32_t want_hash = 0;
  int succeeded_at = -1;
  for (long k = 0; k < 4000 && succeeded_at < 0; k++) {
    mg_ctx *x = NULL;
    alloc_count = 0;
    alloc_fail_at = k;
    const long live = alloc_live;
    mg_result r = mg_ctx_new(&x, t->doc, t->bop);
    mg_material *m = NULL;
    const mg_shader *sh = NULL;
    if (r == MG_OK) r = mg_material_get(x, op, &m);
    if (r == MG_OK) {
      mg_info info;
      memset(&info, 0, sizeof info);
      info.matrix_mode = MG_MATRIX_ONE;
      info.render_target = MG_TARGET_MAIN;
      info.features = 1;
      info.feature_flags = mg_material_feature_flags(m);
      info.dir_light = 0;
      info.point_light = 3;
      r = mg_shader_get(x, m, &info, &sh);
    }
    alloc_fail_at = -1;
    if (r == MG_OK) {
      succeeded_at = (int)k;
      want_hash = fnv_text(sh->ps.hlsl) ^ fnv_text(sh->vs.glsl);
    } else if (r != MG_ERR_OUT_OF_MEMORY && r != MG_ERR_TEXTURE) {
      printf("allocation %ld failed: %s (%s)\n", k, mg_result_string(r), x ? mg_error(x) : "");
      failures++;
    }
    mg_ctx_free(x);
    if (alloc_live != live) {
      /* the bitmap cache made textures for the module on the way: those stay in its cache, not a leak of ours */
      if (r == MG_OK || r == MG_ERR_TEXTURE || r == MG_ERR_OUT_OF_MEMORY) { /* checked at the end of the suite (alloc_live == 0 after the cache is freed) */
      }
    }
  }
  CHECK(succeeded_at > 0);
  mg_ctx *x = NULL;
  mg_material *m = NULL;
  const mg_shader *sh = NULL;
  CHECK(mg_ctx_new(&x, t->doc, t->bop) == MG_OK && mg_material_get(x, op, &m) == MG_OK);
  mg_info info;
  memset(&info, 0, sizeof info);
  info.matrix_mode = MG_MATRIX_ONE;
  info.render_target = MG_TARGET_MAIN;
  info.features = 1;
  info.feature_flags = mg_material_feature_flags(m);
  info.point_light = 3;
  CHECK(mg_shader_get(x, m, &info, &sh) == MG_OK && sh && (fnv_text(sh->ps.hlsl) ^ fnv_text(sh->vs.glsl)) == want_hash);
  mg_ctx_free(x);
  printf("matgen: an allocation failure at each of the first %d points reports an error and frees what it made\n", succeeded_at);
  return failures;
}

/* the texture parameters the production does not use: the addressing and filter flags of Tex2D (sConvertOldUvFlags), a rotation in turns, and the transforms of
   the texture coordinates. There is no oracle for them (no material of the production uses them); the expectations are written from graphics.hpp and
   wz4_modmtrlmod.cpp. All Tex2D operators of the document are given the parameters at once and the document is restored. */
static int check_tex_parameters(tctx *t)
{
  int failures = 0;
  wz4_op *tex = NULL;
  for (uint32_t i = 0; i < t->doc->n_ops && !tex; i++)
    if (t->doc->ops[i]->class_index == WZ4C_ModShaderSampler_Tex2D) tex = t->doc->ops[i];
  CHECK(tex != NULL);
  if (!tex) return 1;
  const int wflags = wz4_field_word(tex->cls, "Flags"), wuv = wz4_field_word(tex->cls, "UV"), wtr = wz4_field_word(tex->cls, "Transform");
  const int wscale = wz4_field_word(tex->cls, "Scale"), wrot = wz4_field_word(tex->cls, "Rot"), wtrans = wz4_field_word(tex->cls, "Trans"),
            wss = wz4_field_word(tex->cls, "SimpleScale");
  CHECK(wflags >= 0 && wuv >= 0 && wtr >= 0 && wscale >= 0 && wrot >= 0 && wtrans >= 0 && wss >= 0);
  /* every Tex2D of the document, with its parameters saved */
  uint32_t n_tex = 0;
  static uint32_t save[256][16];
  static wz4_op *ops[256];
  for (uint32_t i = 0; i < t->doc->n_ops && n_tex < 256; i++)
    if (t->doc->ops[i]->class_index == WZ4C_ModShaderSampler_Tex2D) {
      ops[n_tex] = t->doc->ops[i];
      memcpy(save[n_tex], ops[n_tex]->words, 14 * sizeof(uint32_t));
      n_tex++;
    }
  static const struct {
    uint32_t old;
    uint32_t gl;
  } addr[] = {
    { 0x00, 0x00000000u }, { 0x10, 0x11000010u }, { 0x20, 0x22000020u }, { 0x30, 0x330000b0u & ~0x80u }, { 0x40, 0x330000b0u }, { 0x50, 0x01000000u },
  };
  const wz4_op *mop = find_material(t->doc, "wabergrid@17,8");
  for (size_t a = 0; a < sizeof addr / sizeof addr[0]; a++)
    for (uint32_t level = 0; level < 4; level++) {
      for (uint32_t i = 0; i < n_tex; i++) ops[i]->words[wflags] = addr[a].old | level;
      mg_ctx *x = NULL;
      mg_material *m = NULL;
      CHECK(mg_ctx_new(&x, t->doc, t->bop) == MG_OK && mop && mg_material_get(x, mop, &m) == MG_OK);
      if (m) {
        mg_info info;
        memset(&info, 0, sizeof info);
        info.matrix_mode = MG_MATRIX_ONE;
        info.render_target = MG_TARGET_MAIN;
        info.features = 1;
        info.feature_flags = mg_material_feature_flags(m);
        info.dir_light = 2;
        info.point_light = 1;
        const mg_shader *sh = NULL;
        CHECK(mg_shader_get(x, m, &info, &sh) == MG_OK && sh && sh->ps.n_texs >= 1);
        if (sh && sh->ps.n_texs >= 1) CHECK((uint32_t)sh->ps.texs[0].flags == (addr[a].gl | level));
      }
      mg_ctx_free(x);
    }
  /* the old flag 0x40000000: the rotation is in turns and becomes radians' reciprocal; Transform 2 makes the texture matrix of the vertex shader */
  {
    for (uint32_t i = 0; i < n_tex; i++) {
      ops[i]->words[wflags] = 0x40000000u;
      ops[i]->words[wuv] = 0; /* uv0 */
      ops[i]->words[wtr] = 2; /* matrix: scale, rotate, translate */
      const float sc[3] = { 2.0f, 0.5f, 1.0f }, rot[3] = { 0.25f, 0.0f, 0.5f }, tr[3] = { 0.125f, 0.0f, -1.0f };
      for (int k = 0; k < 3; k++) {
        float f = sc[k];
        memcpy(&ops[i]->words[wscale + k], &f, 4);
        f = rot[k];
        memcpy(&ops[i]->words[wrot + k], &f, 4);
        f = tr[k];
        memcpy(&ops[i]->words[wtrans + k], &f, 4);
      }
    }
    mg_ctx *x = NULL;
    mg_material *m = NULL;
    CHECK(mg_ctx_new(&x, t->doc, t->bop) == MG_OK && mop && mg_material_get(x, mop, &m) == MG_OK);
    if (m) {
      mg_info info;
      memset(&info, 0, sizeof info);
      info.matrix_mode = MG_MATRIX_ONE;
      info.render_target = MG_TARGET_MAIN;
      info.features = 1;
      info.feature_flags = mg_material_feature_flags(m);
      info.dir_light = 2;
      info.point_light = 1;
      const mg_shader *sh = NULL;
      const mg_result r = mg_shader_get(x, m, &info, &sh);
      if (r != MG_OK) printf("transform 2: %s (%s)\n", mg_result_string(r), mg_error(x));
      CHECK(r == MG_OK && sh);
      if (sh) {
        const float k = 1.0f / 6.28318530717958647692528676655901f;
        const g_m34 mat = g_srt_matrix(g_v3_make(2.0f, 0.5f, 1.0f), g_v3_make(0.25f * k, 0.0f, 0.5f * k), g_v3_make(0.125f, 0.0f, -1.0f));
        char want[256], a[4][32], b[4][32];
        const float rx[4] = { mat.i.x, mat.j.x, mat.k.x, mat.l.x }, ry[4] = { mat.i.y, mat.j.y, mat.k.y, mat.l.y };
        for (int q = 0; q < 4; q++) {
          mg_format_float(a[q], sizeof a[q], rx[q]);
          mg_format_float(b[q], sizeof b[q], ry[q]);
        }
        /* the two rows of the texture matrix, x first: (i.x j.x k.x l.x), then (i.y j.y k.y l.y) */
        snprintf(want, sizeof want, "float4(%s,%s,%s,%s)),\n                     dot(", a[0], a[1], a[2], a[3]);
        CHECK(strstr(sh->vs.hlsl, want) != NULL);
        snprintf(want, sizeof want, ".xyzw,float4(%s,%s,%s,%s)));\n", b[0], b[1], b[2], b[3]);
        CHECK(strstr(sh->vs.hlsl, want) != NULL);
      }
    }
    mg_ctx_free(x);
  }
  for (uint32_t i = 0; i < n_tex; i++) memcpy(ops[i]->words, save[i], 14 * sizeof(uint32_t));
  return failures;
}

/* the original's "%f" for 10,000 floats (tests/data/oracle_floatfmt.txt): the constants a material prints, random numbers over ten decades, powers of two and their
   neighbours, and 3,000 values on a rounding boundary of Altona's digit loop (the ones a different half-digit bias or scaling gets wrong) */
static int check_float_format_oracle(const char *dir)
{
  int failures = 0, n = 0;
  char path[1024];
  snprintf(path, sizeof path, "%s/oracle_floatfmt.txt", dir);
  char *text = (char *)read_file(path, NULL);
  CHECK(text != NULL);
  if (!text) return failures + 1;
  char *cur = text, *line;
  while ((line = next_line(&cur)) != NULL) {
    unsigned u;
    char want[64];
    if (sscanf(line, "%8x %63s", &u, want) != 2 || line[0] == '#') continue;
    float v;
    memcpy(&v, &u, 4);
    char got[64];
    mg_format_float(got, sizeof got, v);
    n++;
    if (strcmp(got, want) != 0) {
      REPORT("%%f of %08x: original \"%s\", here \"%s\"\n", u, want, got);
      failures++;
    }
  }
  CHECK(n >= 10000);
  free(text);
  return failures;
}

/* ================================================================================================================================
   the generator's own rules, with the internals in reach (this file includes the implementation)
   ================================================================================================================================ */

static void sc_open(mg__sc *sc, mg__arena *res, mg__assign *a, mg__assign *ai)
{
  memset(sc, 0, sizeof *sc);
  res->head = NULL;
  sc->res = res;
  mg__rl_init(sc, &sc->para_reg, MG__REGS);
  mg__rl_init(sc, &sc->outputs, 16);
  mg__rl_init(sc, &sc->inputs, 64);
  mg__rl_init(sc, &sc->binds, 32);
  mg__rl_init(sc, &sc->paras, 160);
  mg__rl_init(sc, &sc->uniforms, 8);
  mg__rl_init(sc, &sc->reqs, 96);
  sc->texs.t = (mg_texref *)mg__alloc(sc, 32 * sizeof(mg_texref));
  sc->texs.cap = 32;
  mg__assign_init(a, MG_PS_PARA);
  mg__assign_init(ai, MG_MAX_T);
  mg__sc_init(sc, a, ai, MG_SCS_PS);
}
static void sc_close(mg__sc *sc, mg__arena *res)
{
  mg__arena_free(&sc->arena);
  mg__arena_free(res);
  MG_FREE(sc->th.p);
  MG_FREE(sc->tg.p);
}

static int check_internals(void)
{
  int failures = 0;

  /* ModMtrlParaAssign: a value goes where it fills a register exactly, else into the first one with room, else into a new one */
  {
    mg__sc sc;
    mg__arena res;
    mg__assign a, ai;
    sc_open(&sc, &res, &a, &ai);
    mg__assign_init(&a, 6);
    CHECK(mg__assign_add(&sc, &a, 2, 100) == 0);                                           /* reg 0: 2 of 4 used */
    CHECK(mg__assign_add(&sc, &a, 3, 101) == 4);                                           /* does not fit: reg 1: 3 used */
    CHECK(mg__assign_add(&sc, &a, 1, 102) == 7);                                           /* the perfect fit (reg 1), not the first with room (reg 0) */
    CHECK(mg__assign_add(&sc, &a, 1, 103) == 2);                                           /* now the first with room */
    CHECK(mg__assign_add(&sc, &a, 1, 104) == 3);                                           /* and fills reg 0 */
    CHECK(mg__assign_add(&sc, &a, 12, 105) == 8);                                          /* a float3x4: three registers, from a fresh one (rows 2..4) */
    CHECK(a.map_end == 5 && a.loop[5].src == 105 && a.loop[5].dst == 8 && a.loop[5].count == 12);
    CHECK(mg__assign_add(&sc, &a, 4, 106) == 20);                                          /* 5 of 6 registers */
    CHECK(a.error == 0 && sc.err == MG_OK);
    CHECK(mg__assign_add(&sc, &a, 4, 107) == 0 && a.error == 1 && sc.err == MG_ERR_LIMIT); /* the 7th does not exist */
    sc_close(&sc, &res);
  }
  /* SortBinds: by semantic, then by index (uv1 asked first still comes after uv0) */
  {
    mg__sc sc;
    mg__arena res;
    mg__assign a, ai;
    sc_open(&sc, &res, &a, &ai);
    const int want[4][2] = { { MG_SCB_POSVERT, 0 }, { MG_SCB_COLOR, 0 }, { MG_SCB_UV, 0 }, { MG_SCB_UV, 1 } };
    const int give[4] = { 3, 2, 1, 0 };
    for (int i = 0; i < 4; i++) {
      mg__reg *r = mg__rl_add(&sc, &sc.binds);
      CHECK(r != NULL);
      if (!r) break;
      r->bind = want[give[i]][0];
      r->index = want[give[i]][1];
    }
    mg__sort_binds(&sc);
    for (int i = 0; i < 4; i++) CHECK(sc.binds.r[i].bind == want[i][0] && sc.binds.r[i].index == want[i][1]);
    sc_close(&sc, &res);
  }
  /* the arrays of the arena grow by doubling up to their limit, and no further */
  {
    mg__sc sc;
    mg__arena res;
    mg__assign a, ai;
    sc_open(&sc, &res, &a, &ai);
    int *arr = NULL, cap = 0, n = 0, ok = 1;
    for (; n < 20 && ok; n++) {
      ok = mg__grow(&sc, (void **)&arr, n, &cap, sizeof(int), 20);
      if (ok) arr[n] = n;
    }
    CHECK(ok && n == 20 && cap == 20 && sc.err == MG_OK);
    CHECK(mg__grow(&sc, (void **)&arr, 20, &cap, sizeof(int), 20) == 0 && sc.err == MG_ERR_LIMIT && cap == 20);
    for (int i = 0; i < 20; i++) CHECK(arr[i] == i);
    sc_close(&sc, &res);
  }
  /* mg_stage_fill copies what lies inside the environment and nothing past its last float */
  {
    struct {
      mg_env e;
      float guard[8];
    } box;
    memset(&box, 0, sizeof box);
    const int ef = (int)(sizeof(mg_env) / sizeof(float));
    float *f = (float *)&box.e;
    f[ef - 2] = 2.0f;
    f[ef - 1] = 3.0f;
    for (int i = 0; i < 8; i++) box.guard[i] = 7.0f;
    mg_copy cp[2] = { { ef - 2, 0, 4 }, { -1, 6, 2 } };
    mg_stage st;
    memset(&st, 0, sizeof st);
    st.copy = cp;
    st.n_copy = 2;
    st.para_size = 2;
    float out[8];
    for (int i = 0; i < 8; i++) out[i] = 9.0f;
    mg_stage_fill(&st, &box.e, out);
    CHECK(out[0] == 2.0f && out[1] == 3.0f && out[2] == 0.0f && out[3] == 0.0f);
    CHECK(out[4] == 0.0f && out[5] == 0.0f && out[6] == 0.0f && out[7] == f[0]); /* src -1 is outside: only the second float is taken */
    st.para_size = 1;                                                            /* the destination is bounded too */
    mg_copy cp2 = { 0, 2, 5 };
    st.copy = &cp2;
    st.n_copy = 1;
    mg_stage_fill(&st, &box.e, out);
    CHECK(out[2] == f[0] && out[3] == f[1]);
  }
  /* the registers of a stage: 32 for the pixel shader, 28 for the vertex shader (the vertex shader of any supported
     environment needs at most 11, so that limit is only checked as a constant) */
  CHECK(MG_PS_PARA == 32 && MG_VS_PARA == 28);

  /* the fragment linker: a fragment that modifies a value waits for the previous modifier, one that reads waits for the last */
  {
    mg__sc sc;
    mg__arena res;
    mg__assign a, ai;
    sc_open(&sc, &res, &a, &ai);
    mg__frag_begin(&sc, "t");
    mg__H(&sc, "A");
    mg__G(&sc, "a");
    mg__frag_read(&sc, "Y");
    mg__frag_modify(&sc, "X");
    mg__frag_end(&sc);
    mg__frag_begin(&sc, "t");
    mg__H(&sc, "B");
    mg__G(&sc, "b");
    mg__frag_modify(&sc, "X");
    mg__frag_end(&sc);
    mg__frag_begin(&sc, "t");
    mg__H(&sc, "C");
    mg__G(&sc, "c");
    mg__frag_first(&sc, "Y");
    mg__frag_end(&sc);
    mg__frag_begin(&sc, "u");
    mg__H(&sc, "D");
    mg__G(&sc, "d");
    mg__frag_read(&sc, "X");
    mg__frag_end(&sc);
    mg__make_depend(&sc);
    mg__buf h = { NULL, 0, 0 }, g = { NULL, 0, 0 };
    CHECK(mg__resolve_depend(&sc, &h, &g));
    /* pass 1 writes C (A waits for Y, B for A); pass 2 writes A, then B (A is gone), then D (a reader of X waits for the last modifier B) */
    CHECK(h.p && strcmp(h.p, "\n// t\n\nC"
                             "AB"
                             "\n// u\n\nD") == 0);
    CHECK(g.p && strcmp(g.p, "\n// t\n\nc"
                             "ab"
                             "\n// u\n\nd") == 0);
    MG_FREE(h.p);
    MG_FREE(g.p);
    sc_close(&sc, &res);
  }
  /* a circular dependency is refused, not looped on */
  {
    mg__sc sc;
    mg__arena res;
    mg__assign a, ai;
    sc_open(&sc, &res, &a, &ai);
    mg__frag_begin(&sc, "t");
    mg__H(&sc, "A");
    mg__frag_first(&sc, "X");
    mg__frag_read(&sc, "Y");
    mg__frag_end(&sc);
    mg__frag_begin(&sc, "t");
    mg__H(&sc, "B");
    mg__frag_first(&sc, "Y");
    mg__frag_read(&sc, "X");
    mg__frag_end(&sc);
    mg__make_depend(&sc);
    mg__buf h = { NULL, 0, 0 }, g = { NULL, 0, 0 };
    CHECK(!mg__resolve_depend(&sc, &h, &g));
    MG_FREE(h.p);
    MG_FREE(g.p);
    sc_close(&sc, &res);
  }
  /* a texture is shared by texture and flags */
  {
    mg__sc sc;
    mg__arena res;
    mg__assign a, ai;
    sc_open(&sc, &res, &a, &ai);
    const bmp_texture *t1 = (const bmp_texture *)(uintptr_t)16, *t2 = (const bmp_texture *)(uintptr_t)32;
    CHECK(mg__texture(&sc, t1, 0) == 0 && mg__texture(&sc, t1, 3) == 1 && mg__texture(&sc, t1, 0) == 0 && mg__texture(&sc, t2, 0) == 2 &&
          mg__texture(&sc, t2, 3) == 3);
    CHECK(sc.texs.n == 4);
    sc_close(&sc, &res);
  }
  /* the vertex inputs are sorted by semantic, then index (an exchange sort: equal keys keep their order) */
  {
    mg__sc sc;
    mg__arena res;
    mg__assign a, ai;
    sc_open(&sc, &res, &a, &ai);
    mg__bind(&sc, "uv1", MG_SCT_FLOAT2, MG_SCB_UV, 1);
    mg__bind(&sc, "ms_normalvert_pre", MG_SCT_FLOAT3, MG_SCB_NORMAL, 0);
    mg__bind(&sc, "uv0", MG_SCT_FLOAT2, MG_SCB_UV, 0);
    mg__bind(&sc, "ms_posvert", MG_SCT_FLOAT3, MG_SCB_POSVERT, 0);
    mg__sort_binds(&sc);
    CHECK(sc.binds.n == 4 && !strcmp(sc.binds.r[0].name, "ms_posvert") && !strcmp(sc.binds.r[1].name, "ms_normalvert_pre") &&
          !strcmp(sc.binds.r[2].name, "uv0") && !strcmp(sc.binds.r[3].name, "uv1"));
    /* a name bound twice with another meaning is refused */
    mg__bind(&sc, "uv0", MG_SCT_FLOAT3, MG_SCB_UV, 0);
    CHECK(sc.err == MG_ERR_FORMAT);
    sc_close(&sc, &res);
  }
  /* fragments that name an unknown constant fail instead of printing nothing */
  {
    mg__sc sc;
    mg__arena res;
    mg__assign a, ai;
    sc_open(&sc, &res, &a, &ai);
    mg__reg_all_paras(&sc);
    mg__para(&sc, "NoSuchConstant");
    CHECK(sc.err == MG_ERR_FORMAT);
    sc_close(&sc, &res);
  }
  return failures;
}

/* what GLSL has to be, written as a rule: the same program as the HLSL. After the mechanical rewrites below (the helper functions, the sampler calls, the integer
   literals GLSL ES wants as floats, the constructors that widen a scalar) the body of the GLSL equals the body of the HLSL, which the oracle checked. */
static void str_replace_all(char *s, size_t cap, const char *from, const char *to)
{
  const size_t lf = strlen(from), lt = strlen(to);
  char *p = s;
  while ((p = strstr(p, from)) != NULL) {
    if (strlen(s) - lf + lt + 1 > cap) return;
    memmove(p + lt, p + lf, strlen(p + lf) + 1);
    memcpy(p, to, lt);
    p += lt;
  }
}

/* "D.0" with D whole digits becomes "D" (not 127.0: the original has it written so) */
static void drop_float_suffix(char *s)
{
  char *w = s;
  for (const char *r = s; *r;) {
    if (r[0] >= '0' && r[0] <= '9' &&
        (r == s || !((r[-1] >= 'a' && r[-1] <= 'z') || (r[-1] >= 'A' && r[-1] <= 'Z') || (r[-1] >= '0' && r[-1] <= '9') || r[-1] == '_' || r[-1] == '.'))) {
      const char *q = r;
      while (*q >= '0' && *q <= '9') q++;
      if (q[0] == '.' && q[1] == '0' && !(q[2] >= '0' && q[2] <= '9') && !((q - r) == 3 && !strncmp(r, "127", 3))) {
        while (r < q) *w++ = *r++;
        r += 2;
        continue;
      }
      while (r < q) *w++ = *r++;
      continue;
    }
    *w++ = *r++;
  }
  *w = 0;
}

/* "name = float4(x);" and "name = float3(x);" with one argument and no comma: the HLSL assigns a scalar */
static void unwrap_single(char *line)
{
  static const char *const heads[] = { "= float4(", "= float3(" };
  for (int k = 0; k < 2; k++) {
    char *p = strstr(line, heads[k]);
    if (!p) continue;
    char *arg = p + strlen(heads[k]);
    const size_t n = strlen(arg);
    if (n < 3 || arg[n - 1] != ';' || arg[n - 2] != ')') continue;
    int depth = 0, comma = 0;
    for (size_t i = 0; i + 2 < n; i++) {
      if (arg[i] == '(')
        depth++;
      else if (arg[i] == ')')
        depth--;
      else if (arg[i] == ',' && depth == 0)
        comma = 1;
    }
    if (comma || depth != 0) continue;
    memmove(p + 2, arg, n - 2);
    p[2 + n - 2] = ';';
    p[2 + n - 1] = 0;
    p[0] = '=';
    p[1] = ' ';
  }
}

static char *glsl_body_normalized(const char *glsl, int is_vs)
{
  const char *b = strstr(glsl, "void main()\n{\n");
  if (!b) return NULL;
  b += strlen("void main()\n{\n");
  const size_t cap = strlen(b) * 2 + 4096;
  char *s = (char *)malloc(cap);
  strcpy(s, b);
  if (is_vs) {
    char *g = strstr(s, "  gl_Position = ");
    if (g) strcpy(g, "}\n");
    if (!strncmp(s, "  float4 o_ss_pos;\n", 19)) memmove(s, s + 19, strlen(s + 19) + 1);
  } else {
    char *f = strstr(s, "  float faceflag = gl_FrontFacing ? 1.0 : -1.0;\n");
    if (f) memmove(f, f + 48, strlen(f + 48) + 1);
  }
  str_replace_all(s, cap, "/127.0-1.0)", "/127.0-1)");
  drop_float_suffix(s);
  str_replace_all(s, cap, "mulv44(", "mul(");
  str_replace_all(s, cap, "mul34(", "mul(");
  /* line by line */
  char *out = (char *)malloc(cap);
  out[0] = 0;
  char *cur = s, *line;
  while ((line = next_line(&cur)) != NULL) {
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", line);
    unwrap_single(buf);
    if (strstr(buf, "  float4 ") == buf && strstr(buf, "[3] = float4[3](")) {
      char name[64];
      if (sscanf(buf, "  float4 %63[^[][3]", name) == 1) {
        char args[512];
        snprintf(args, sizeof args, "%s", strstr(buf, "float4[3](") + strlen("float4[3]("));
        snprintf(buf, sizeof buf, "  row_major float3x4 %s = float3x4(%s", name, args);
      }
    } else if (strstr(buf, "  float4 ") == buf && strstr(buf, "[4] = float4[4](")) {
      char name[64];
      if (sscanf(buf, "  float4 %63[^[][4]", name) == 1) {
        char args[512];
        snprintf(args, sizeof args, "%s", strstr(buf, "float4[4](") + strlen("float4[4]("));
        if (!strcmp(name, "RandomDisc")) {
          char inner[512];
          snprintf(inner, sizeof inner, "%s", args);
          inner[strlen(inner) - 2] = 0; /* ");" */
          snprintf(buf, sizeof buf, "  float4 RandomDisc[4] = { %s };", inner);
        } else {
          snprintf(buf, sizeof buf, "  row_major float4x4 %s = float4x4(%s", name, args);
        }
      }
    }
    if (strstr(buf, "float lightshadow[8] = float[8](1,1,1,1,1,1,1,1);")) snprintf(buf, sizeof buf, "  float lightshadow[8] = { 1,1,1,1 ,1,1,1,1 };");
    if (strstr(buf, "if(any(lessThan(clipdot,float4(0)))) discard;")) snprintf(buf, sizeof buf, "    clip(clipdot);");
    if (strstr(buf, "    float amp=") == buf) {
      char *c = strstr(buf, ", bias=");
      if (c) memcpy(c, "; bias=", 7);
      c = strstr(buf, ", tamp=");
      if (c) memcpy(c, "; tamp=", 7);
    }
    if (strstr(buf, "instplus=float4(1);")) snprintf(buf, sizeof buf, "  float4 instplus=1;");
    /* mul34 returns the float3 the HLSL's mul(...).xyz takes out of a float4 */
    if (strstr(buf, "    pos = mul(Matrix") == buf && buf[strlen(buf) - 1] == ';' && buf[strlen(buf) - 2] == ')') strcpy(buf + strlen(buf) - 1, ".xyz;");
    strcat(out, buf);
    strcat(out, "\n");
  }
  free(s);
  str_replace_all(out, cap, "texture(ps_tex", "tex2D(tex");
  /* textureLod(vs_texN,(uv).xy,0.0) -> tex2Dlod(texN,float4((uv).xy,0,0)) (the ".0" was taken off above) */
  for (char *p; (p = strstr(out, "textureLod(vs_tex")) != NULL;) {
    int n;
    char uv[64];
    if (sscanf(p, "textureLod(vs_tex%d,(%63[^)]).xy,0)", &n, uv) != 2) break;
    char rep[160], old[160];
    snprintf(old, sizeof old, "textureLod(vs_tex%d,(%s).xy,0)", n, uv);
    snprintf(rep, sizeof rep, "tex2Dlod(tex%d,float4((%s).xy,0,0))", n, uv);
    str_replace_all(out, cap, old, rep);
  }
  return out;
}

static int check_glsl_equiv(const mg_shader *sh, const char *tag)
{
  int failures = 0;
  const mg_stage *st[2] = { &sh->ps, &sh->vs };
  for (int k = 0; k < 2; k++) {
    char *g = glsl_body_normalized(st[k]->glsl, k);
    const char *h = strstr(st[k]->hlsl, ")\n{\n");
    if (!g || !h) {
      REPORT("%s: no body\n", tag);
      failures++;
      free(g);
      continue;
    }
    h += 4;
    if (strcmp(g, h) != 0) {
      char what[160];
      snprintf(what, sizeof what, "%s (%s): the GLSL is not the HLSL's program", tag, k ? "vs" : "ps");
      report_diff(what, g, h);
      failures++;
    }
    free(g);
  }
  return failures;
}

/* sweeps one or two parameters of every operator of a class over their values, makes every material's shaders and checks the GLSL against the HLSL and the invariants;
   there is no oracle for these combinations (the production does not use them): what is checked is that the generator neither crashes nor writes a GLSL that
   is another program than its HLSL, and that a combination it cannot make is refused */
typedef struct sweep_totals {
  int shaders, refused;
} sweep_totals;

static int sweep_class(tctx *t, int cls, const char *f1, const uint32_t *v1, int n1, const char *f2, const uint32_t *v2, int n2, int feat, int dir, int point,
                       sweep_totals *tot, int dump_serial)
{
  int failures = 0;
  wz4_op *ops[256];
  uint32_t save1[256], save2[256];
  int n = 0, w1 = -1, w2 = -1;
  for (uint32_t i = 0; i < t->doc->n_ops && n < 256; i++)
    if (t->doc->ops[i]->class_index == cls) {
      if (w1 < 0) {
        w1 = wz4_field_word(t->doc->ops[i]->cls, f1);
        if (f2) w2 = wz4_field_word(t->doc->ops[i]->cls, f2);
      }
      ops[n++] = t->doc->ops[i];
    }
  CHECK(n > 0 && w1 >= 0 && (!f2 || w2 >= 0));
  if (n == 0 || w1 < 0) return failures + 1;
  for (int i = 0; i < n; i++) {
    save1[i] = ops[i]->words[w1];
    save2[i] = f2 ? ops[i]->words[w2] : 0;
  }
  /* the materials themselves: every feature allowed, so that the fogs and the clip planes are made */
  wz4_op *mats[64];
  uint32_t save_allow[64], save_light[64];
  int nm = 0;
  for (uint32_t i = 0; i < t->doc->n_ops && nm < 64; i++)
    if (t->doc->ops[i]->class_index == WZ4C_ModMtrl_ModMaterial) mats[nm++] = t->doc->ops[i];
  if (nm == 0) return failures + 1;
  const int wallow = wz4_field_word(mats[0]->cls, "AllowFeatures"), wlight = wz4_field_word(mats[0]->cls, "AllowLight");
  for (int i = 0; i < nm; i++) {
    save_allow[i] = mats[i]->words[wallow];
    save_light[i] = mats[i]->words[wlight];
    mats[i]->words[wallow] = 0xffffffffu;
    mats[i]->words[wlight] = 0xffu;
  }
  for (int a = 0; a < n1; a++)
    for (int b = 0; b < (f2 ? n2 : 1); b++) {
      for (int i = 0; i < n; i++) {
        ops[i]->words[w1] = v1[a];
        if (f2) ops[i]->words[w2] = v2[b];
      }
      mg_ctx *x = NULL;
      CHECK(mg_ctx_new(&x, t->doc, t->bop) == MG_OK);
      for (int m = 0; m < nm && x; m++) {
        mg_material *mat = NULL;
        if (mg_material_get(x, mats[m], &mat) != MG_OK) {
          tot->refused++;
          continue;
        }
        for (int target = 0; target < 2; target++) {
          mg_info info;
          memset(&info, 0, sizeof info);
          info.matrix_mode = MG_MATRIX_ONE;
          info.render_target = target ? MG_TARGET_ZNORMAL : MG_TARGET_MAIN;
          info.feature_flags = mg_material_feature_flags(mat);
          info.features = feat;
          info.dir_light = (uint8_t)dir;
          info.point_light = (uint8_t)point;
          const mg_shader *sh = NULL;
          const mg_result r = mg_shader_get(x, mat, &info, &sh);
          if (r != MG_OK) {
            if (r != MG_ERR_FORMAT && r != MG_ERR_LIMIT && r != MG_ERR_UNSUPPORTED) {
              REPORT("sweep %s: %s\n", f1, mg_result_string(r));
              failures++;
            }
            tot->refused++;
            continue;
          }
          tot->shaders++;
          char tag[96];
          snprintf(tag, sizeof tag, "%s=%u %s=%u", f1, v1[a], f2 ? f2 : "-", f2 ? v2[b] : 0);
          failures += check_glsl(sh, tag) + check_glsl_equiv(sh, tag);
          if (dump_serial >= 0 && (tot->shaders % 25) == 0) dump_glsl(sh, tag, dump_serial + tot->shaders);
        }
      }
      mg_ctx_free(x);
    }
  for (int i = 0; i < n; i++) {
    ops[i]->words[w1] = save1[i];
    if (f2) ops[i]->words[w2] = save2[i];
  }
  for (int i = 0; i < nm; i++) {
    mats[i]->words[wallow] = save_allow[i];
    mats[i]->words[wlight] = save_light[i];
  }
  return failures;
}

static int check_param_sweeps(tctx *t)
{
  int failures = 0;
  sweep_totals tot = { 0, 0 };
  static const uint32_t ops7[] = { 0, 1, 2, 3, 4, 5, 6, 16, 17, 18, 19, 20, 21, 22 }, aux5[] = { 0, 1, 2, 3, 4 }, ch4[] = { 0, 1, 2, 3 },
                        op7[] = { 0, 1, 2, 3, 4, 5, 6 };
  static const uint32_t uv9[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8 }, tr7[] = { 0, 1, 2, 3, 4, 5, 6 }, light8[] = { 0, 1, 2, 3, 4, 5, 6, 7 };
  static const uint32_t phong_light[] = { 0, 1, 2, 4, 8, 9, 15 }, use_tex[] = { 0, 1, 2, 3, 4, 5, 6, 7 };
  static const uint32_t source14[] = { 0, 1, 2, 8, 9, 10, 11, 12, 13 }, slicer_flags[] = { 0, 1, 2, 3, 4, 8, 12, 16, 20, 32, 52, 63 };
  static const uint32_t surround_cs[] = { 0, 1, 2, 16, 18 }, addr[] = { 0, 0x10, 0x20, 0x30, 0x40, 0x50 };
  failures += sweep_class(t, WZ4C_ModShader_Diffuse, "Op", ops7, 14, "Aux", aux5, 5, 1, 3, 3, &tot, 30000);
  failures += sweep_class(t, WZ4C_ModShader_Alpha, "Op", op7, 7, "Channel", ch4, 4, 1, 3, 3, &tot, 31000);
  failures += sweep_class(t, WZ4C_ModShaderSampler_Tex2D, "UV", uv9, 9, "Transform", tr7, 7, 1, 3, 3, &tot, 32000);
  failures += sweep_class(t, WZ4C_ModShaderSampler_Tex2D, "Aux", aux5, 5, NULL, NULL, 0, 7, 3, 3, &tot, 33000);
  failures += sweep_class(t, WZ4C_ModShaderSampler_Tex2DSurround, "Transform", tr7, 7, "Aux", aux5, 5, 1, 3, 3, &tot, 34000);
  failures += sweep_class(t, WZ4C_ModShaderSampler_Tex2DSurround, "CoordinateSystem", surround_cs, 5, "Flags", addr, 6, 1, 3, 3, &tot, 35000);
  failures += sweep_class(t, WZ4C_ModShader_Lambert, "Light", light8, 8, NULL, NULL, 0, 7, 0xff, 0xff, &tot, 36000);
  failures += sweep_class(t, WZ4C_ModShader_Phong, "Light", phong_light, 7, "UseTexture", use_tex, 8, 1, 3, 3, &tot, 37000);
  failures += sweep_class(t, WZ4C_ModShaderSampler_Const, "Source", source14, 9, NULL, NULL, 0, 1, 3, 3, &tot, 38000);
  failures += sweep_class(t, WZ4C_ModShader_SphereSlicer, "Flags", slicer_flags, 12, NULL, NULL, 0, 1, 3, 3, &tot, 39000);
  failures +=
    sweep_class(t, WZ4C_ModShader_Displace, "Channel", (const uint32_t[]){ 0, 1, 16, 17, 0x100, 0x110, 0x300, 0x810 }, 8, NULL, NULL, 0, 1, 3, 3, &tot, 40000);
  /* the feature flags of the material: fog black/alpha, emissive modes, ambient off, normals, double sided light, the order of the fogs */
  failures +=
    sweep_class(t, WZ4C_ModMtrl_ModMaterial, "FeatureFlags",
                (const uint32_t[]){ 0, 1, 4, 8, 0x10, 0x40, 0x80, 0x100, 0x400, 0x800, 0x8 | 1, 0x10 | 0x100, 0xdd5 }, 13, NULL, NULL, 0, 7, 3, 3, &tot, 41000);
  printf("matgen: %d shaders of parameter combinations the production does not use made and checked (GLSL = HLSL after the mechanical rewrites), %d refused\n",
         tot.shaders, tot.refused);
  CHECK(tot.shaders > 20000);
  return failures;
}

/* the vertex format follows what the vertex shader asks for; the Z passes ask for the normal so that every pass of a material can share one vertex buffer */
static int format_has(const mg_shader *sh, unsigned d)
{
  for (int i = 0; sh->format[i]; i++)
    if (sh->format[i] == d) return 1;
  return 0;
}

static const mg_shader *make_shader(mg_ctx *x, const wz4_op *mop, int target, int feat, int dir, int point, int allow, mg_result *res)
{
  mg_material *m = NULL;
  const mg_shader *sh = NULL;
  *res = mg_material_get(x, mop, &m);
  if (*res != MG_OK) return NULL;
  (void)allow;
  mg_info info;
  memset(&info, 0, sizeof info);
  info.matrix_mode = MG_MATRIX_ONE;
  info.render_target = (uint8_t)target;
  info.feature_flags = mg_material_feature_flags(m);
  info.features = feat;
  info.dir_light = (uint8_t)dir;
  info.point_light = (uint8_t)point;
  *res = mg_shader_get(x, m, &info, &sh);
  return sh;
}

static int check_formats_and_features(tctx *t)
{
  int failures = 0;
  /* all passes of a material: the same vertex buffer (position + normal + what its textures need) */
  int n = 0;
  for (uint32_t i = 0; i < t->doc->n_ops; i++) {
    const wz4_op *mop = t->doc->ops[i];
    if (mop->class_index != WZ4C_ModMtrl_ModMaterial) continue;
    mg_ctx *x = NULL;
    CHECK(mg_ctx_new(&x, t->doc, t->bop) == MG_OK);
    mg_result r1, r2, r3, r4;
    const mg_shader *zn = make_shader(x, mop, MG_TARGET_ZNORMAL, 0, 0, 0, 0, &r1), *zo = make_shader(x, mop, MG_TARGET_ZONLY, 0, 0, 0, 0, &r2),
                    *di = make_shader(x, mop, 5, 0, 0, 0, 0, &r3), *mn = make_shader(x, mop, MG_TARGET_MAIN, 0, 2, 1, 0, &r4);
    if (r1 == MG_OK && r2 == MG_OK && r3 == MG_OK && r4 == MG_OK) {
      n++;
      int same = 1;
      for (int k = 0; k < 8; k++) same &= zn->format[k] == zo->format[k] && zn->format[k] == di->format[k];
      CHECK(same && format_has(zn, 0x202) && format_has(zo, 0x202) && format_has(di, 0x202));
      CHECK(strstr(zo->vs.hlsl, "ws_normal") != NULL && strstr(di->vs.hlsl, "ws_normal") != NULL);
      CHECK(format_has(mn, 0x201) && format_has(zn, 0x201) && mn->format[0] == 0x201);
    }
    mg_ctx_free(x);
  }
  CHECK(n >= 15);

  /* the fogs: ground fog before fog when the material swaps them, after it otherwise */
  const wz4_op *mop = find_material(t->doc, "wabergrid@17,8");
  CHECK(mop != NULL);
  if (!mop) return failures + 1;
  wz4_op *wm = (wz4_op *)mop;
  const int wallow = wz4_field_word(wm->cls, "AllowFeatures"), wff = wz4_field_word(wm->cls, "FeatureFlags"), wshadow = wz4_field_word(wm->cls, "AllowShadow"),
            wlight = wz4_field_word(wm->cls, "AllowLight");
  const uint32_t keep_allow = wm->words[wallow], keep_ff = wm->words[wff], keep_sh = wm->words[wshadow], keep_light = wm->words[wlight];
  wm->words[wallow] = 7;
  for (int swap = 0; swap < 2; swap++) {
    wm->words[wff] = swap ? 8u : 0u;
    mg_ctx *x = NULL;
    CHECK(mg_ctx_new(&x, t->doc, t->bop) == MG_OK);
    mg_result r;
    const mg_shader *sh = make_shader(x, mop, MG_TARGET_MAIN, 3, 2, 1, 0, &r);
    CHECK(r == MG_OK && sh != NULL);
    if (sh) {
      const char *fog = strstr(sh->ps.hlsl, "// fog\n"), *ground = strstr(sh->ps.hlsl, "// GroundFog\n");
      CHECK(fog && ground && (swap ? ground < fog : fog < ground));
      CHECK(strstr(sh->ps.hlsl, "// clip planes") == NULL);
    }
    /* the clip planes come with feature 4 */
    sh = make_shader(x, mop, MG_TARGET_MAIN, 7, 2, 1, 0, &r);
    CHECK(r == MG_OK && sh && strstr(sh->ps.hlsl, "clip(clipdot);") != NULL && strstr(sh->ps.glsl, "if(any(lessThan(clipdot,float4(0.0)))) discard;") != NULL);
    mg_ctx_free(x);
  }
  /* the vertex format: uv1 when a texture reads the second set, compact normals when the material asks for them */
  {
    wz4_op *tex = NULL;
    for (uint32_t i = 0; i < t->doc->n_ops && !tex; i++)
      if (t->doc->ops[i]->class_index == WZ4C_ModShaderSampler_Tex2D) tex = t->doc->ops[i];
    const int wuv = wz4_field_word(tex->cls, "UV");
    uint32_t save_uv[256];
    wz4_op *texs[256];
    int nt = 0;
    for (uint32_t i = 0; i < t->doc->n_ops && nt < 256; i++)
      if (t->doc->ops[i]->class_index == WZ4C_ModShaderSampler_Tex2D) {
        texs[nt] = t->doc->ops[i];
        save_uv[nt] = texs[nt]->words[wuv];
        nt++;
      }
    for (int uv = 0; uv < 2; uv++) {
      for (int i = 0; i < nt; i++) texs[i]->words[wuv] = (uint32_t)uv;
      mg_ctx *x = NULL;
      CHECK(mg_ctx_new(&x, t->doc, t->bop) == MG_OK);
      mg_result r;
      const mg_shader *sh = make_shader(x, mop, MG_TARGET_MAIN, 1, 2, 1, 0, &r);
      CHECK(r == MG_OK && sh && format_has(sh, 0x10c) == (uv == 0) && format_has(sh, 0x10d) == (uv == 1));
      mg_ctx_free(x);
    }
    for (int i = 0; i < nt; i++) texs[i]->words[wuv] = save_uv[i];
    wm->words[wff] = 0x400;
    mg_ctx *x = NULL;
    CHECK(mg_ctx_new(&x, t->doc, t->bop) == MG_OK);
    mg_result r;
    const mg_shader *sh = make_shader(x, mop, MG_TARGET_MAIN, 1, 2, 1, 0, &r);
    CHECK(r == MG_OK && sh && format_has(sh, 0x502) && !format_has(sh, 0x202));
    CHECK(sh && strstr(sh->vs.hlsl, "normalize(ms_normalvert/127.0-1)") != NULL && strstr(sh->vs.glsl, "normalize(ms_normalvert/127.0-1.0)") != NULL);
    mg_ctx_free(x);
  }
  /* AllowLight and AllowShadow mask what the light environment switches on */
  {
    wm->words[wff] = keep_ff;
    wm->words[wlight] = 0x0f;
    wm->words[wshadow] = 0x03;
    mg_ctx *x = NULL;
    CHECK(mg_ctx_new(&x, t->doc, t->bop) == MG_OK);
    mg_material *m = NULL;
    CHECK(mg_material_get(x, mop, &m) == MG_OK);
    frame_lightenv le;
    memset(&le, 0, sizeof le);
    le.dir_light = 0xff;
    le.point_light = 0xf3;
    le.spot_light = 0x3c;
    le.shadow = 0xff;
    le.shadow_ord = 0xaa;
    le.shadow_rand = 0x55;
    le.spot_inner = 0x1e;
    le.spot_falloff = 0x7e;
    mg_info info;
    mg_info_make(m, &le, 1, MG_TARGET_MAIN | MG_MATRIX_ONE, &info);
    CHECK(info.dir_light == 0x0f && info.point_light == 0x03 && info.spot_light == 0x0c && info.spot_inner == 0x0e && info.spot_falloff == 0x0e);
    CHECK(info.shadow == 0x03 && info.shadow_ord == (0xaa & 0x03) && info.shadow_rand == (0x55 & 0x03));
    mg_ctx_free(x);
  }
  wm->words[wallow] = keep_allow;
  wm->words[wff] = keep_ff;
  wm->words[wshadow] = keep_sh;
  wm->words[wlight] = keep_light;

  /* the registers: the pixel shader has 32, the vertex shader 28; a light environment that needs more is refused, never written past the array */
  {
    mg_ctx *x = NULL;
    CHECK(mg_ctx_new(&x, t->doc, t->bop) == MG_OK);
    int limit_seen = 0, max_ps = 0, max_vs = 0;
    for (int lights = 1; lights <= 8; lights++) {
      mg_result r;
      const mg_shader *sh = make_shader(x, mop, MG_TARGET_MAIN, 1, (1 << lights) - 1, (1 << lights) - 1, 0, &r);
      if (r == MG_ERR_LIMIT)
        limit_seen = 1;
      else if (r == MG_OK && sh) {
        if (sh->ps.para_size > max_ps) max_ps = sh->ps.para_size;
        if (sh->vs.para_size > max_vs) max_vs = sh->vs.para_size;
      }
    }
    CHECK(limit_seen && max_ps <= MG_PS_PARA && max_vs <= MG_VS_PARA && max_ps > 20);
    mg_ctx_free(x);
  }
  return failures;
}

/* a module is used once however many inputs bring it (ModMtrl::Prepare) */
static int check_dedupe(tctx *t)
{
  int failures = 0;
  const wz4_op *mop = find_material(t->doc, "wabergrid@17,8");
  CHECK(mop != NULL && mop->n_inputs >= 2);
  if (!mop || mop->n_inputs < 2) return failures + 1;
  wz4_op *wm = (wz4_op *)mop;
  wz4_op *keep = wm->inputs[1];
  const uint32_t keep_n = wm->n_inputs;
  mg_ctx *x = NULL;
  mg_material *m = NULL;
  CHECK(mg_ctx_new(&x, t->doc, t->bop) == MG_OK && mg_material_get(x, mop, &m) == MG_OK);
  const int before = mg_material_module_count(m);
  mg_ctx_free(x);
  wm->inputs[1] = wm->inputs[0];
  wm->n_inputs = 2;
  CHECK(mg_ctx_new(&x, t->doc, t->bop) == MG_OK && mg_material_get(x, mop, &m) == MG_OK);
  const int dup = mg_material_module_count(m);
  mg_ctx_free(x);
  wm->n_inputs = 1;
  CHECK(mg_ctx_new(&x, t->doc, t->bop) == MG_OK && mg_material_get(x, mop, &m) == MG_OK);
  const int single = mg_material_module_count(m);
  mg_ctx_free(x);
  wm->inputs[1] = keep;
  wm->n_inputs = keep_n;
  CHECK(dup == single && before >= single && single > 0);
  return failures;
}

int suite_matgen(int argc, char **argv)
{
  if (argc < 3) {
    printf("usage: matgen <assets> <data>\n");
    return 2;
  }
  int failures = 0;
  failures += check_float_format();
  failures += check_float_format_oracle(argv[2]);
  char path[1024];
  snprintf(path, sizeof path, "%s/oracle_shaders.txt", argv[2]);
  char *fixture = (char *)read_file(path, NULL);
  char *copy = NULL;
  if (!fixture) {
    printf("no fixture %s\n", path);
    return failures + 1;
  }
  copy = strdup(fixture);
  tctx t;
  int n_variants = 0, n_grid = 0;
  if (tctx_open(&t, argv[1], &failures)) {
    failures += check_oracle_variants(&t, fixture, &n_variants, &n_grid);
    failures += check_oracle_grid(&t, copy, &n_grid);
    printf("matgen: %d variants, %d grid shaders compared with the oracle\n", n_variants, n_grid);
    CHECK(n_variants == 41 && n_grid == 1512);
    failures += check_state_and_info(&t);
    failures += check_fill(&t);
    failures += check_hostile(&t);
    failures += check_allocation_failures(&t);
    failures += check_tex_parameters(&t);
    failures += check_param_sweeps(&t);
    failures += check_formats_and_features(&t);
    failures += check_dedupe(&t);
  }
  failures += check_internals();
  failures += check_env();
  failures += check_float_format_fuzz();
  tctx_close(&t);
  free(fixture);
  free(copy);
  CHECK(alloc_live == 0);
  if (failures) printf("%d check(s) failed\n", failures);
  return failures ? 1 : 0;
}
