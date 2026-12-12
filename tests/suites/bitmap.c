/* bitmap.h and bitmap_ops.h (argv[1] = assets/, argv[2] = tests/data/).
 *
 * What is the truth and where it comes from:
 *  - tests/data/oracle_bitmaps.txt: the ORIGINAL code (tools/oracle -bitmaps) ran every bitmap and texture operator that is reachable from the
 *    root of the production, with the .wz4tex files unpacked from the pak. The suite loads the document from the pak and runs the same
 *    operators through bitmap_ops.h and compares the hash of every pixel and every mip level, plus the four conversions the builder inserts;
 *  - tests/data/bmp_cases.txt / oracle_bmpcases.txt: ~1,580 steps with synthetic parameters (all modes, odd sizes, extreme values), run
 *    by the original and by bitmap.h: generators, Rotate, MakeTexture and MakeTexture2 in every format bitmap.h supports;
 *  - the pak is the product: the textures are read from it, and equal what the original reads;
 *  - properties that need no oracle: the colour lanes against an independent formula, interpolation, the identity rotation, the layout of the
 *    mip chain, hostile parameters, hostile .wz4tex files (truncation, mutation, an allocation that fails at every point).
 * Run under ASan/UBSan. */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
#define BMP_MALLOC(n) t_malloc(n)
#define BMP_FREE(p)   t_free(p)
#define BOP_MALLOC(n) t_malloc(n)
#define BOP_FREE(p)   t_free(p)
#define WZ4_MALLOC(n) t_malloc(n)
#define WZ4_FREE(p)   t_free(p)

#define CCA_IMPLEMENTATION
#include <cube/core/cca.h>
#define PAK_IMPLEMENTATION
#include <cube/core/pak.h>
#define GFXMATH_IMPLEMENTATION
#include <cube/core/gfxmath.h>
#define BITMAP_IMPLEMENTATION
#include <cube/core/bitmap.h>
#define WZ4_IMPLEMENTATION
#include <cube/core/wz4.h>
#define BITMAP_OPS_IMPLEMENTATION
#include <cube/core/bitmap_ops.h>

#include "support/suite.h"
#include "support/wz4_writer.h"

/* ---- helpers ---- */

static uint32_t fnv_words(const uint32_t *p, size_t n)
{
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) {
    h ^= p[i];
    h *= 16777619u;
  }
  return h;
}
static uint32_t fnv_bytes(const uint8_t *p, size_t n)
{
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) {
    h ^= p[i];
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
  unsigned char *d = (unsigned char *)malloc((size_t)n + 1);
  if (d && fread(d, 1, (size_t)n, f) != (size_t)n) {
    free(d);
    d = NULL;
  }
  if (d) {
    d[n] = 0;
    if (size) *size = (size_t)n;
  }
  fclose(f);
  return d;
}

static char *read_data_file(const char *dir, const char *name)
{
  char path[1024];
  snprintf(path, sizeof path, "%s/%s", dir, name);
  return (char *)read_file(path, NULL);
}

/* "result=..." exactly as the oracle prints it (what follows the parameters of a line) */
static void describe_gen(char *out, size_t cap, const bmp_gen *g)
{
  const uint32_t *w = (const uint32_t *)(const void *)g->data;
  uint32_t h = 2166136261u;
  const size_t n = (size_t)g->xsize * (size_t)g->ysize * 2;
  uint32_t *tmp = (uint32_t *)malloc(n * 4 + 4);
  memcpy(tmp, w, n * 4);
  h = fnv_words(tmp, n);
  free(tmp);
  snprintf(out, cap, "result=bitmap size=%dx%d fnv=%08x first=%016llx last=%016llx", g->xsize, g->ysize, h, (unsigned long long)g->data[0],
           (unsigned long long)g->data[(size_t)g->xsize * (size_t)g->ysize - 1]);
}

static void describe_tex(char *out, size_t cap, const bmp_texture *t)
{
  char mips[1024];
  mips[0] = 0;
  size_t used = 0;
  for (int32_t m = 0; m < t->mipmaps; m++) {
    size_t off, bytes;
    int32_t x, y;
    if (!bmp_texture_level(t, m, &off, &x, &y, &bytes)) break;
    used += (size_t)snprintf(mips + used, sizeof mips - used, "%s%08x", m ? "," : "", fnv_bytes(t->data + off, bytes));
  }
  snprintf(out, cap, "result=texture format=%x size=%dx%d mips=%d bytes=%d fnv=%08x mipfnv=%s atlas=%u", t->format, t->xsize, t->ysize, t->mipmaps,
           (int)t->data_size, fnv_bytes(t->data, t->data_size), mips, t->n_atlas);
}

static const char *after(const char *line, const char *key)
{
  const char *p = strstr(line, key);
  return p ? p : "";
}

/* the text after " result=" up to the end of the line, without a trailing newline */
static void result_of(const char *line, char *out, size_t cap)
{
  const char *p = after(line, "result=");
  size_t n = 0;
  while (p[n] && p[n] != '\n' && p[n] != '\r' && n + 1 < cap) {
    out[n] = p[n];
    n++;
  }
  out[n] = 0;
}

/* ================================================================================================================================
   1. the document: every reachable bitmap and texture operator, against the original
   ================================================================================================================================ */

typedef struct pakfile {
  unsigned char *file;
  size_t size;
  pak p;
  int open;
  uint8_t *held; /* the unpacked entry of the last load */
  int loads;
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
  pf->loads++;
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
  if (pf->open) pak_close(&pf->p);
  free(pf->held);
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

static const wz4_op *op_at(const wz4_doc *d, int page, int index)
{
  if (page < 0 || (uint32_t)page >= d->n_pages || index < 0 || (uint32_t)index >= d->pages[page].n_ops) return NULL;
  return d->pages[page].ops[index];
}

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
  char *fixture = read_data_file(dir, "oracle_bitmaps.txt");
  if (!doc || !fixture) {
    printf("no document or no fixture\n");
    free(fixture);
    wz4_free(doc);
    close_pak(&pf);
    return failures + 1;
  }
  bop_env env = { 0, pak_loader, &pf };
  bop_cache *cache = bop_cache_new(doc, &env);
  CHECK(cache != NULL);
  int ops = 0, conv = 0, gens = 0, texs = 0, imports = 0, bad = 0;
  for (char *line = strtok(fixture, "\n"); line && cache; line = strtok(NULL, "\n")) {
    if (line[0] == '#' || !strncmp(line, "conversion", 10)) continue;
    int page, index;
    char expect[2048], got[2048];
    result_of(line, expect, sizeof expect);
    got[0] = 0;
    if (!strncmp(line, "bitmapop ", 9) && sscanf(line + 9, "%d.%d", &page, &index) == 2) {
      const wz4_op *op = op_at(doc, page, index);
      const char *cn = after(line, "class=");
      CHECK(op && !strncmp(cn + 6, op->class_name, strlen(op->class_name)));
      const bop_obj *o = NULL;
      const bmp_result r = op ? bop_calc(cache, op, &o) : BMP_ERR_ARGUMENT;
      if (r != BMP_OK || !o) {
        printf("%d.%d: %s (%s)\n", page, index, bmp_result_string(r), bop_error(cache));
        bad++;
        continue;
      }
      if (o->type == BOP_GEN) {
        describe_gen(got, sizeof got, o->gen);
        gens++;
      } else if (o->type == BOP_TEXTURE) {
        describe_tex(got, sizeof got, o->tex);
        texs++;
        if (!strncmp(cn + 6, "Import", 6)) imports++;
      }
      ops++;
    } else if (!strncmp(line, "convresult ", 11) && sscanf(line + 11, "src=%d.%d", &page, &index) == 2) {
      const wz4_op *op = op_at(doc, page, index);
      const bmp_texture *t = NULL;
      const bmp_result r = op ? bop_calc_texture(cache, op, &t) : BMP_ERR_ARGUMENT;
      if (r != BMP_OK || !t) {
        printf("%d.%d: conversion: %s (%s)\n", page, index, bmp_result_string(r), bop_error(cache));
        bad++;
        continue;
      }
      describe_tex(got, sizeof got, t);
      conv++;
    } else {
      continue;
    }
    if (strcmp(expect, got)) {
      if (bad < 6) printf("%s\n  original: %s\n  here:     %s\n", line, expect, got);
      bad++;
    }
  }
  CHECK(bad == 0);
  CHECK(ops == 24 && gens == 10 && texs == 14 && imports == 8 && conv == 4);
  printf("document: %d operators (%d bitmaps, %d textures, %d imports) and %d conversions equal the original's\n", ops, gens, texs, imports, conv);

  /* the stores of the document: the hashes of the oracle (oracle_stores.txt) */
  {
    const wz4_op *cell1bmp = wz4_find_store(doc, "cell1bmp"), *cell1small = wz4_find_store(doc, "cell1smallbmp");
    const bop_obj *o = NULL;
    char d[256];
    CHECK(cell1bmp && bop_calc(cache, cell1bmp, &o) == BMP_OK && o->type == BOP_GEN);
    if (o && o->gen) {
      describe_gen(d, sizeof d, o->gen);
      CHECK(strstr(d, "size=1024x1024 fnv=d9252b41"));
    }
    CHECK(cell1small && bop_calc(cache, cell1small, &o) == BMP_OK && o->type == BOP_GEN);
    if (o && o->gen) {
      describe_gen(d, sizeof d, o->gen);
      CHECK(strstr(d, "size=256x256 fnv=b9adcb9d"));
    }
  }

  /* a Store is its input: the same data, not a copy; releasing it computes it again */
  {
    const wz4_op *st = wz4_find_store(doc, "cell1bmp");
    const bop_obj *a = NULL, *b = NULL;
    const uint32_t before = bop_runs(cache);
    CHECK(bop_calc(cache, st, &a) == BMP_OK && bop_calc(cache, st, &b) == BMP_OK && a == b);
    CHECK(bop_runs(cache) == before);
    bop_release(cache, st);
    CHECK(bop_calc(cache, st, &a) == BMP_OK && bop_runs(cache) > before);
  }

  /* the text textures are what the pak holds: header, the image data, footers, nothing else */
  {
    const pak_entry *e = pak_find(&pf.p, "txt_cr_5.wz4tex");
    uint8_t *raw = NULL;
    size_t n = 0;
    cca_result detail;
    CHECK(e && pak_load(&pf.p, e, &raw, &n, &detail) == PAK_OK);
    if (raw) {
      bmp_texture *t = NULL;
      CHECK(bmp_texture_read(raw, n, &t, NULL) == BMP_OK && t);
      if (t) {
        CHECK(t->format == (BMP_TEX_I8 | BMP_TEX_2D) && t->xsize == 1024 && t->ysize == 128 && t->mipmaps == 8 && t->data_size == 174760);
        CHECK(!memcmp(t->data, raw + 64, t->data_size)); /* 3 words of the wrapper + 3 of the image data header + 10 fields */
        CHECK(n == 64 + t->data_size + 4 + 20 + 4);      /* footer, atlas (3 words of header, count, footer), footer of the texture */
      }
      bmp_texture_free(t);
    }
    free(raw);
  }

  bop_cache_free(cache);

  /* the whole reachable set at once, as the player does: the counts, and the same pixels as asking one by one */
  {
    const wz4_op *root = wz4_find_store(doc, "root");
    uint8_t *marks = (uint8_t *)calloc(doc->n_ops, 1);
    bop_stats st;
    bop_cache *c2 = bop_cache_new(doc, &env);
    CHECK(root && marks && c2 && wz4_reachable(doc, root, marks) == 395);
    CHECK(bop_calc_all(c2, marks, &st) == BMP_OK);
    CHECK(st.bitmap_ops == 10 && st.texture_ops == 14 && st.bitmaps == 10 && st.textures == 14 && st.imports == 8);
    /* 7.0 1024x1024, 7.2 256x256, 8.44 and 8.79 and the six Perlins 256x256, textures: I8 1024 chain + I8 256 chain, 4 R32F, 8 imports */
    CHECK(st.bytes == (uint64_t)(1024 * 1024 + 256 * 256 * 9) * 8 + 1398101 + 87381 + 4 * 262144 + 349524 + 174762 * 3 + 699048 + 87381 * 2 + 174760);
    CHECK(bop_calc_all(c2, marks, NULL) == BMP_OK); /* a second time answers from the cache */
    CHECK(bop_calc_all(NULL, marks, &st) == BMP_ERR_ARGUMENT && bop_calc_all(c2, NULL, &st) == BMP_ERR_ARGUMENT);
    /* an operator that cannot run stops it, and the error says which */
    bop_cache *c3 = bop_cache_new(doc, NULL); /* no file loader: the first Import fails */
    CHECK(bop_calc_all(c3, marks, &st) == BMP_ERR_UNSUPPORTED && strstr(bop_error(c3), "no file loader") && strstr(bop_error(c3), "Import"));
    bop_cache_free(c3);
    /* the whole document, unreachable operators too: some of them use generators and filters that are not ported (Bricks, Text, ...) */
    uint8_t *all = (uint8_t *)malloc(doc->n_ops);
    memset(all, 1, doc->n_ops);
    c3 = bop_cache_new(doc, &env);
    CHECK(bop_calc_all(c3, all, &st) != BMP_OK && bop_error(c3)[0]);
    bop_cache_free(c3);
    free(all);
    bop_cache_free(c2);
    free(marks);
  }
  wz4_free(doc);
  free(fixture);
  close_pak(&pf);
  return failures;
}

/* ================================================================================================================================
   2. synthetic steps against the original
   ================================================================================================================================ */

typedef struct stepper {
  bmp_gen *cur;
  int64_t identical, steps, mismatch;
} stepper;

static int run_case_line(stepper *s, const char *kind, const char *a, char *got, size_t cap, int *skip_expected_check)
{
  (void)skip_expected_check;
  got[0] = 0;
  unsigned u[16];
  int i[16];
  if (!strcmp(kind, "perlin")) {
    unsigned fo, amp, gam, c0, c1;
    if (sscanf(a, "%d %d %d %d %x %d %d %x %x %x %x", &i[0], &i[1], &i[2], &i[3], &fo, &i[4], &i[5], &amp, &gam, &c0, &c1) != 11) return 0;
    bmp_gen_free(s->cur);
    s->cur = NULL;
    if (bmp_gen_new(&s->cur, i[0], i[1]) != BMP_OK) return 0;
    if (bmp_gen_perlin(s->cur, i[2], i[3], bitsf(fo), i[4], i[5], bitsf(amp), bitsf(gam), c0, c1) != BMP_OK) return 0;
    describe_gen(got, cap, s->cur);
    return 1;
  }
  if (!strcmp(kind, "cell")) {
    unsigned c0, c1, c2, amp, gam, md, asp;
    if (sscanf(a, "%d %d %x %x %x %d %d %x %x %d %x %d %x", &i[0], &i[1], &c0, &c1, &c2, &i[2], &i[3], &amp, &gam, &i[4], &md, &i[5], &asp) != 13) return 0;
    bmp_gen_free(s->cur);
    s->cur = NULL;
    if (bmp_gen_new(&s->cur, i[0], i[1]) != BMP_OK) return 0;
    if (bmp_gen_cell(s->cur, c0, c1, c2, i[2], i[3], bitsf(amp), bitsf(gam), i[4], bitsf(md), i[5], bitsf(asp)) != BMP_OK) return 0;
    describe_gen(got, cap, s->cur);
    return 1;
  }
  if (!strcmp(kind, "flat")) {
    unsigned c;
    if (sscanf(a, "%d %d %x", &i[0], &i[1], &c) != 3) return 0;
    bmp_gen_free(s->cur);
    s->cur = NULL;
    if (bmp_gen_new(&s->cur, i[0], i[1]) != BMP_OK) return 0;
    bmp_gen_flat(s->cur, c);
    describe_gen(got, cap, s->cur);
    return 1;
  }
  if (!strcmp(kind, "rotate") && s->cur) {
    if (sscanf(a, "%d %d %x %x %x %x %x %x %x %d", &i[0], &i[1], &u[0], &u[1], &u[2], &u[3], &u[4], &u[5], &u[6], &i[2]) != 10) return 0;
    bmp_gen *o = NULL;
    if (bmp_gen_new(&o, i[0], i[1]) != BMP_OK) return 0;
    if (bmp_gen_rotate(o, s->cur, bitsf(u[0]), bitsf(u[1]), bitsf(u[2]), bitsf(u[3]), bitsf(u[4]), bitsf(u[5]), bitsf(u[6]), i[2]) != BMP_OK) {
      bmp_gen_free(o);
      return 0;
    }
    bmp_gen_free(s->cur);
    s->cur = o;
    describe_gen(got, cap, s->cur);
    return 1;
  }
  if (!strcmp(kind, "maketex") && s->cur) {
    if (sscanf(a, "%d %d", &i[0], &i[1]) != 2) return 0;
    bmp_texture *t = NULL;
    if (bmp_make_texture(s->cur, i[0], i[1], &t) != BMP_OK) return 0;
    describe_tex(got, cap, t);
    bmp_texture_free(t);
    return 1;
  }
  if (!strcmp(kind, "maketex2") && s->cur) {
    if (sscanf(a, "%d %d", &i[0], &i[1]) != 2) return 0;
    bmp_texture *t = NULL;
    if (bmp_make_texture2(s->cur, i[0], i[1], &t) != BMP_OK) return 0;
    describe_tex(got, cap, t);
    bmp_texture_free(t);
    return 1;
  }
  return 0;
}

static int check_cases(const char *dir)
{
  int failures = 0;
  char *cases = read_data_file(dir, "bmp_cases.txt");
  char *oracle = read_data_file(dir, "oracle_bmpcases.txt");
  if (!cases || !oracle) {
    printf("cannot read the case files\n");
    free(cases);
    free(oracle);
    return 1;
  }
  /* the expected lines by number */
  size_t n_exp = 0;
  char **exp = (char **)calloc(8192, sizeof(char *));
  for (char *l = strtok(oracle, "\n"); l && n_exp < 8192; l = strtok(NULL, "\n"))
    if (!strncmp(l, "case ", 5)) exp[n_exp++] = l;

  stepper st = { NULL, 0, 0, 0 };
  int kinds[8] = { 0 };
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
    char got[2048], want[2048];
    result_of(exp[k], want, sizeof want);
    const int ok = run_case_line(&st, kind, l + n, got, sizeof got, NULL);
    st.steps++;
    if (!ok || strcmp(got, want)) {
      st.mismatch++;
      if (st.mismatch <= 8) printf("step %zu (%s): %s\n  original: %s\n  here:     %s\n", k, kind, l, want, ok ? got : "(refused)");
    } else {
      st.identical++;
    }
    if (!strcmp(kind, "perlin"))
      kinds[0]++;
    else if (!strcmp(kind, "cell"))
      kinds[1]++;
    else if (!strcmp(kind, "flat"))
      kinds[2]++;
    else if (!strcmp(kind, "rotate"))
      kinds[3]++;
    else if (!strcmp(kind, "maketex"))
      kinds[4]++;
    else if (!strcmp(kind, "maketex2"))
      kinds[5]++;
    k++;
  }
  printf("synthetic steps: %lld, identical to the original: %lld (perlin %d, cell %d, flat %d, rotate %d, maketex %d, maketex2 %d)\n", (long long)st.steps,
         (long long)st.identical, kinds[0], kinds[1], kinds[2], kinds[3], kinds[4], kinds[5]);
  CHECK(st.mismatch == 0);
  CHECK(k == n_exp && k > 1500);
  bmp_gen_free(st.cur);
  free(exp);
  free(cases);
  free(oracle);
  return failures;
}

/* ================================================================================================================================
   3. properties that need no oracle
   ================================================================================================================================ */

static uint32_t rng_state = 0x62b17a3du;
static uint32_t rnd(void)
{
  rng_state ^= rng_state << 13;
  rng_state ^= rng_state >> 17;
  rng_state ^= rng_state << 5;
  return rng_state;
}

static int check_colors(void)
{
  int failures = 0;
  /* GetColor64 against the formula it is meant to compute: each 8 bit channel v becomes (v*257)>>1 in its 16 bit lane */
  for (int v = 0; v < 256; v++) {
    const int lane = (v * 257) >> 1;
    const uint64_t a = bmp_color64((uint32_t)v << 24), r = bmp_color64((uint32_t)v << 16), g = bmp_color64((uint32_t)v << 8), b = bmp_color64((uint32_t)v);
    CHECK(a == (uint64_t)lane << 48 && r == (uint64_t)lane << 32 && g == (uint64_t)lane << 16 && b == (uint64_t)lane);
  }
  CHECK(bmp_color64(0xffffffffu) == 0x7fff7fff7fff7fffull && bmp_color64(0) == 0);
  CHECK(bmp_color64(0x80ff8040u) == ((uint64_t)0x4040 << 48 | (uint64_t)0x7fff << 32 | (uint64_t)0x4040 << 16 | (uint64_t)0x2020));

  /* FadeCol: c0 + (c1-c0)*fade/65536 per lane, within the rounding of the 16 bit multiplier */
  for (int n = 0; n < 20000; n++) {
    uint16_t l0[4], l1[4];
    for (int k = 0; k < 4; k++) {
      l0[k] = (uint16_t)(rnd() & 0x7fff);
      l1[k] = (uint16_t)(rnd() & 0x7fff);
    }
    const uint64_t c0 = (uint64_t)l0[0] | (uint64_t)l0[1] << 16 | (uint64_t)l0[2] << 32 | (uint64_t)l0[3] << 48;
    const uint64_t c1 = (uint64_t)l1[0] | (uint64_t)l1[1] << 16 | (uint64_t)l1[2] << 32 | (uint64_t)l1[3] << 48;
    const int32_t fade = (int32_t)(rnd() % 0x10001u);
    const uint64_t r = bmp__fade(c0, c1, fade);
    for (int k = 0; k < 4; k++) {
      const double want = l0[k] + (double)((int)l1[k] - (int)l0[k]) * fade / 65536.0;
      const double got = (double)(uint16_t)(r >> (16 * k));
      CHECK(got - want < 3.0 && want - got < 3.0);
      CHECK((r >> (16 * k) & 0xffff) <= 0x7fff);
    }
  }
  CHECK(bmp__fade(0x1111222233334444ull, 0x7fff7fff7fff7fffull, 0) == 0x1111222233334444ull);

  /* sRange7fff, sInt(float) */
  CHECK(bmp__range7fff(-5) == 0 && bmp__range7fff(0) == 0 && bmp__range7fff(0x7ffe) == 0x7ffe && bmp__range7fff(0x7fff) == 0x7fff &&
        bmp__range7fff(0x8000) == 0x7fff && bmp__range7fff(INT32_MAX) == 0x7fff && bmp__range7fff(INT32_MIN) == 0);
  CHECK(bmp__ftoi(1.9f) == 1 && bmp__ftoi(-1.9f) == -1 && bmp__ftoi(3e9f) == INT32_MIN && bmp__ftoi(-3e9f) == INT32_MIN &&
        bmp__ftoi(bitsf(0x7fc00000u)) == INT32_MIN && bmp__ftoi(2147483520.0f) == 2147483520);
  CHECK(bmp__mulshift(0x10000, 0x10000) == 0x10000 && bmp__mulshift(-0x10000, 0x8000) == -0x8000 && bmp__mulshift(3, 1) == 0 && bmp__mulshift(-3, 1) == -1);
  CHECK(bmp__find_lower_power(1) == 0 && bmp__find_lower_power(2) == 1 && bmp__find_lower_power(255) == 7 && bmp__find_lower_power(256) == 8 &&
        bmp__find_lower_power(257) == 8);
  return failures;
}

static bmp_gen *noise(int w, int h, int seed)
{
  bmp_gen *g = NULL;
  if (bmp_gen_new(&g, w, h) != BMP_OK) return NULL;
  if (bmp_gen_perlin(g, 1, 3, 0.7f, seed, 0, 1.0f, 1.0f, 0xff102030u, 0xfff0e0d0u) != BMP_OK) {
    bmp_gen_free(g);
    return NULL;
  }
  return g;
}

static int lanes_ok(const bmp_gen *g);

static int check_generators(void)
{
  int failures = 0;
  bmp_gen *g = noise(64, 32, 5);
  CHECK(g != NULL);
  if (!g) return 1;

  /* Flat fills with GetColor64; the generators write every pixel and no lane above 15 bits */
  {
    bmp_gen *f = NULL;
    CHECK(bmp_gen_new(&f, 16, 8) == BMP_OK);
    bmp_gen_flat(f, 0x80ff8040u);
    int ok = 1;
    for (int i = 0; i < 128; i++) ok &= f->data[i] == bmp_color64(0x80ff8040u);
    CHECK(ok);
    bmp_gen_free(f);
  }
  for (size_t i = 0; i < 64 * 32; i++) CHECK((g->data[i] & ~0x7fff7fff7fff7fffull) == 0);

  /* Rotate with the identity transform copies the bitmap, whatever the border mode and the filter */
  for (int border = 0; border < 8; border++) {
    bmp_gen *r = NULL;
    CHECK(bmp_gen_new(&r, 64, 32) == BMP_OK);
    CHECK(bmp_gen_rotate(r, g, 0.5f, 0.5f, 0.0f, 1.0f, 1.0f, 0.5f, 0.5f, border) == BMP_OK);
    CHECK(!memcmp(r->data, g->data, 64 * 32 * 8));
    bmp_gen_free(r);
  }
  /* a quarter turn of a square, nearest filter: a permutation of the pixels */
  {
    bmp_gen *sq = noise(32, 32, 9), *r = NULL;
    CHECK(sq && bmp_gen_new(&r, 32, 32) == BMP_OK);
    if (sq && r) {
      CHECK(bmp_gen_rotate(r, sq, 0.5f, 0.5f, 0.25f, 1.0f, 1.0f, 0.5f, 0.5f, 4) == BMP_OK);
      uint64_t xa = 0, xb = 0;
      for (int i = 0; i < 32 * 32; i++) {
        xa += sq->data[i] * 0x9e3779b97f4a7c15ull;
        xb += r->data[i] * 0x9e3779b97f4a7c15ull;
      }
      CHECK(xa == xb);
    }
    bmp_gen_free(sq);
    bmp_gen_free(r);
  }
  /* a repeat: scale 0.5 in wrap mode shows the bitmap twice... and a clamp mode shows the edge colour outside */
  {
    bmp_gen *r = NULL;
    CHECK(bmp_gen_new(&r, 64, 32) == BMP_OK);
    CHECK(bmp_gen_rotate(r, g, 0.5f, 0.5f, 0.0f, 1.0f, 1.0f, 2.5f, 0.5f, 3) == BMP_OK); /* moved out of the picture: all clamped to one column */
    int same = 1;
    for (int y = 0; y < 32; y++)
      for (int x = 1; x < 64; x++) same &= r->data[y * 64 + x] == r->data[y * 64];
    CHECK(same);
    bmp_gen_free(r);
  }

  /* Cell: at a pixel of the bitmap whose nearest cell is the same everywhere the colour is a blend of the two */
  {
    bmp_gen *c = NULL;
    CHECK(bmp_gen_new(&c, 32, 32) == BMP_OK);
    CHECK(bmp_gen_cell(c, 0xffffffffu, 0xff000000u, 0xff000000u, 1, 3, 1.0f, 1.0f, 0, 0.0f, 0, 0.0f) == BMP_OK); /* one cell: distance to it, in mode "inner" */
    uint64_t lo = ~0ull, hi = 0;
    for (int i = 0; i < 32 * 32; i++) {
      const uint64_t v = c->data[i] & 0x7fff;
      if (v < lo) lo = v;
      if (v > hi) hi = v;
    }
    CHECK(hi > lo);
    bmp_gen_free(c);
  }
  /* A Cell smaller than a tile is computed clipped to the bitmap (the original writes its 16x16 tiles past the end of such a bitmap). The oracle's
     copy of the original is patched the same way, and the synthetic steps above include such bitmaps against it; here: defined, deterministic,
     inside the buffer (ASan) and 15 bit. */
  {
    for (int it = 0; it < 200; it++) {
      const int w = 1 << (rnd() % 5), h = 1 << (rnd() % 5);
      bmp_gen *a = NULL, *b = NULL;
      CHECK(bmp_gen_new(&a, w, h) == BMP_OK && bmp_gen_new(&b, w, h) == BMP_OK);
      const int32_t mx = (int32_t)(rnd() % 255) + 1, seed = (int32_t)(rnd() & 255), mode = (int32_t)(rnd() & 7);
      CHECK(bmp_gen_cell(a, 0xffffffffu, 0xff112233u, 0xff000000u, mx, seed, 1.0f, 0.5f, mode, 0.01f, 128, 0.5f) == BMP_OK);
      CHECK(bmp_gen_cell(b, 0xffffffffu, 0xff112233u, 0xff000000u, mx, seed, 1.0f, 0.5f, mode, 0.01f, 128, 0.5f) == BMP_OK);
      CHECK(lanes_ok(a) && !memcmp(a->data, b->data, (size_t)w * (size_t)h * 8));
      bmp_gen_free(a);
      bmp_gen_free(b);
    }
  }

  /* hostile parameters */
  {
    bmp_gen *x = NULL, *y = NULL;
    CHECK(bmp_gen_new(&x, 0, 4) == BMP_ERR_LIMIT && x == NULL);
    CHECK(bmp_gen_new(&x, 4, -1) == BMP_ERR_LIMIT);
    CHECK(bmp_gen_new(&x, 4097, 1) == BMP_ERR_LIMIT);
    CHECK(bmp_gen_new(&x, 4096, 4096) == BMP_OK && x);
    bmp_gen_free(x);
    CHECK(bmp_gen_new(NULL, 4, 4) == BMP_ERR_ARGUMENT);
    CHECK(bmp_gen_new(&x, 6, 4) == BMP_OK);
    CHECK(bmp_gen_perlin(x, 1, 1, 1.0f, 0, 0, 1.0f, 1.0f, 0, 0) == BMP_ERR_ARGUMENT); /* 6 is not a power of two */
    CHECK(bmp_gen_cell(x, 0, 0, 0, 5, 0, 1.0f, 1.0f, 0, 0.1f, 0, 0.0f) == BMP_ERR_ARGUMENT);
    bmp_gen_free(x);
    CHECK(bmp_gen_new(&x, 16, 16) == BMP_OK && bmp_gen_new(&y, 16, 16) == BMP_OK);
    CHECK(bmp_gen_perlin(x, -1, 1, 1.0f, 0, 0, 1.0f, 1.0f, 0, 0) == BMP_ERR_ARGUMENT);
    CHECK(bmp_gen_perlin(x, 0, 17, 1.0f, 0, 0, 1.0f, 1.0f, 0, 0) == BMP_ERR_ARGUMENT);
    CHECK(bmp_gen_perlin(x, 17, 0, 1.0f, 0, 0, 1.0f, 1.0f, 0, 0) == BMP_ERR_ARGUMENT);
    CHECK(bmp_gen_cell(x, 0, 0, 0, 0, 0, 1.0f, 1.0f, 0, 0.1f, 0, 0.0f) == BMP_ERR_ARGUMENT);
    CHECK(bmp_gen_cell(x, 0, 0, 0, 256, 0, 1.0f, 1.0f, 0, 0.1f, 0, 0.0f) == BMP_ERR_ARGUMENT);
    CHECK(bmp_gen_rotate(x, x, 0, 0, 0, 1, 1, 0, 0, 0) == BMP_ERR_ARGUMENT);
    CHECK(bmp_gen_rotate(x, NULL, 0, 0, 0, 1, 1, 0, 0, 0) == BMP_ERR_ARGUMENT);
    CHECK(bmp_gen_perlin(NULL, 0, 1, 1.0f, 0, 0, 1.0f, 1.0f, 0, 0) == BMP_ERR_ARGUMENT);
    /* a perlin whose frequency is above the width has no table to read: the contribution is zero, and it must not read or write out of bounds */
    CHECK(bmp_gen_perlin(x, 16, 16, 1.0f, 3, 3, 4.0f, 0.0f, 0xff000000u, 0xffffffffu) == BMP_OK);
    /* NaN and infinite parameters are values like any other: no crash, the arithmetic of the original */
    CHECK(bmp_gen_perlin(x, 2, 3, bitsf(0x7fc00000u), 1, 1, bitsf(0x7f800000u), bitsf(0x7fc00000u), 0, 0xffffffffu) == BMP_OK);
    CHECK(bmp_gen_cell(x, 1, 2, 3, 255, 1, bitsf(0x7fc00000u), bitsf(0xff800000u), 7, bitsf(0x7f800000u), 255, bitsf(0x7fc00000u)) == BMP_OK);
    CHECK(bmp_gen_rotate(y, x, bitsf(0x7fc00000u), 1e30f, bitsf(0x7f800000u), 0.0f, -0.0f, 1e30f, -1e30f, 3) == BMP_OK);
    bmp_gen_free(x);
    bmp_gen_free(y);
  }
  bmp_gen_free(g);
  return failures;
}

static int check_images_and_textures(void)
{
  int failures = 0;
  bmp_gen *g = noise(16, 8, 11);
  bmp_image *img = NULL, *half = NULL;
  CHECK(g && bmp_image_from_gen(&img, g) == BMP_OK && img);
  if (!g || !img) return failures + 1;

  /* CopyTo(sImage): the top 8 of the 15 bits of each lane, in ARGB order */
  for (int i = 0; i < 16 * 8; i++) {
    const uint64_t p = g->data[i];
    const uint32_t want = (uint32_t)((p >> 7) & 0xff) | (uint32_t)(((p >> 16) >> 7) & 0xff) << 8 | (uint32_t)(((p >> 32) >> 7) & 0xff) << 16 |
                          (uint32_t)(((p >> 48) >> 7) & 0xff) << 24;
    CHECK(img->data[i] == want);
  }
  /* Half: the rounded average of four, per channel */
  CHECK(bmp_image_half(&half, img) == BMP_OK && half && half->xsize == 8 && half->ysize == 4);
  if (half)
    for (int y = 0; y < 4; y++)
      for (int x = 0; x < 8; x++) {
        const uint32_t q[4] = { img->data[(y * 2) * 16 + x * 2], img->data[(y * 2) * 16 + x * 2 + 1], img->data[(y * 2 + 1) * 16 + x * 2],
                                img->data[(y * 2 + 1) * 16 + x * 2 + 1] };
        for (int c = 0; c < 4; c++) {
          const uint32_t sum = ((q[0] >> (8 * c)) & 255) + ((q[1] >> (8 * c)) & 255) + ((q[2] >> (8 * c)) & 255) + ((q[3] >> (8 * c)) & 255);
          CHECK(((half->data[y * 8 + x] >> (8 * c)) & 255) == (sum + 2) / 4);
        }
      }
  bmp_image_free(half);
  {
    bmp_image *one = NULL;
    CHECK(bmp_image_new(&one, 1, 1) == BMP_OK);
    one->data[0] = 0xffffffffu;
    CHECK(!bmp_image_has_alpha(one) && bmp_image_half(&half, one) == BMP_ERR_ARGUMENT && half == NULL);
    one->data[0] = 0xfeffffffu;
    CHECK(bmp_image_has_alpha(one));
    bmp_image_free(one);
  }
  bmp_image_free(img);

  /* the mip chain layout: Init2's loop, written out independently */
  static const struct {
    int w, h, fmt;
    int mips;
    size_t bytes;
  } lay[] = {
    { 256, 256, BMP_TEX_I8, 9, 87381 },
    { 1024, 1024, BMP_TEX_ARGB8888, 11, 5592404 },
    { 1, 1, BMP_TEX_ARGB8888, 1, 4 },
    { 4, 1, BMP_TEX_I8, 1, 4 },
    { 2, 2, BMP_TEX_A8, 2, 5 },
    { 128, 512, BMP_TEX_I8, 8, 87380 },
    { 16, 16, BMP_TEX_R32F | BMP_TEX_NOMIPMAPS, 1, 1024 },
  };
  for (size_t k = 0; k < sizeof lay / sizeof lay[0]; k++) {
    int32_t levels, bpp;
    size_t bytes = 0;
    CHECK(bmp__layout(lay[k].fmt | BMP_TEX_2D, 0, lay[k].w, lay[k].h, &levels, &bytes, &bpp));
    CHECK(levels == lay[k].mips && bytes == lay[k].bytes);
  }
  /* bmp_texture_level walks the chain: levels are contiguous and add up */
  {
    bmp_texture *t = NULL;
    CHECK(bmp_make_texture(g, 0, 0, &t) == BMP_OK && t);
    if (t) {
      size_t expect = 0;
      for (int m = 0; m < t->mipmaps; m++) {
        size_t off, bytes;
        int32_t x, y;
        CHECK(bmp_texture_level(t, m, &off, &x, &y, &bytes) && off == expect && x == (16 >> m) && y == (8 >> m) && bytes == (size_t)x * y * 4);
        expect += bytes;
      }
      CHECK(expect == t->data_size && t->mipmaps == 4 && !bmp_texture_level(t, 4, NULL, NULL, NULL, NULL) && !bmp_texture_level(t, -1, NULL, NULL, NULL, NULL));
      /* level 0 is the image, byte for byte */
      bmp_image *i0 = NULL;
      CHECK(bmp_image_from_gen(&i0, g) == BMP_OK);
      CHECK(i0 && !memcmp(t->data, i0->data, 16 * 8 * 4));
      bmp_image_free(i0);
    }
    bmp_texture_free(t);
  }
  /* flags and formats */
  {
    bmp_texture *t = NULL;
    CHECK(bmp_make_texture(g, 2, 1, &t) == BMP_OK && t && t->mipmaps == 1 && t->format == (BMP_TEX_I8 | BMP_TEX_2D | BMP_TEX_NOMIPMAPS) && t->data_size == 128);
    bmp_texture_free(t);
    CHECK(bmp_make_texture(g, 7, 0, &t) == BMP_ERR_ARGUMENT);
    CHECK(bmp_make_texture(g, -1, 0, &t) == BMP_ERR_ARGUMENT);
    /* DXT is never made (the production does not use it; the original's packer is the platform's): the same picture uncompressed, and what was asked for */
    for (int fmt = 3; fmt <= 6; fmt++) {
      CHECK(bmp_make_texture(g, fmt, 0, &t) == BMP_OK && t && t->format == (BMP_TEX_ARGB8888 | BMP_TEX_2D) && t->requested_format == BMP_TEX_DXT1 + (fmt - 3) &&
            t->mipmaps == 4);
      bmp_texture_free(t);
    }
    CHECK(bmp_make_texture(g, 6, 1, &t) == BMP_OK && t && t->format == (BMP_TEX_ARGB8888 | BMP_TEX_2D | BMP_TEX_NOMIPMAPS) && t->mipmaps == 1 &&
          t->requested_format == BMP_TEX_DXT5);
    bmp_texture_free(t);
    CHECK(bmp_make_texture(g, 0, 0, &t) == BMP_OK && t && t->requested_format == 0);
    bmp_texture_free(t);
    for (int fmt = 4; fmt <= 7; fmt++) {
      CHECK(bmp_make_texture2(g, fmt, 0, &t) == BMP_OK && t && t->format == (BMP_TEX_ARGB8888 | BMP_TEX_2D) && t->requested_format == BMP_TEX_DXT1 + (fmt - 4));
      bmp_texture_free(t);
    }
    /* "default" at quality 0 is ARGB8888; at 1 DXT1, or DXT5 when a pixel is not opaque; at 2 also half the size (the original halves the bitmap) */
    {
      bmp_gen *clear = NULL;
      CHECK(bmp_gen_new(&clear, 16, 8) == BMP_OK);
      bmp_gen_flat(clear, 0x80ffffffu);
      CHECK(bmp_make_texture2(g, 0, 0, &t) == BMP_OK && t && t->requested_format == 0 && t->xsize == 16 && t->mipmaps == 4);
      bmp_texture_free(t);
      CHECK(bmp_make_texture2(g, 0, 1, &t) == BMP_OK && t && t->requested_format == BMP_TEX_DXT1 && t->format == (BMP_TEX_ARGB8888 | BMP_TEX_2D) &&
            t->xsize == 16 && t->mipmaps == 4);
      bmp_texture_free(t);
      CHECK(bmp_make_texture2(clear, 0, 1, &t) == BMP_OK && t && t->requested_format == BMP_TEX_DXT5 && t->xsize == 16);
      bmp_texture_free(t);
      CHECK(bmp_make_texture2(g, 0, 2, &t) == BMP_OK && t && t->requested_format == BMP_TEX_DXT1 && t->xsize == 8 && t->ysize == 4 && t->mipmaps == 3);
      bmp_texture_free(t);
      CHECK(bmp_make_texture2(clear, 0, 2, &t) == BMP_OK && t && t->requested_format == BMP_TEX_DXT5 && t->xsize == 8);
      bmp_texture_free(t);
      /* an explicit format is not halved, whatever the quality */
      CHECK(bmp_make_texture2(g, 1, 2, &t) == BMP_OK && t && t->xsize == 16 && t->requested_format == 0);
      bmp_texture_free(t);
      /* a bitmap that cannot be halved stays as it is */
      bmp_gen_free(clear);
      CHECK(bmp_gen_new(&clear, 1, 1) == BMP_OK);
      bmp_gen_flat(clear, 0xffffffffu);
      CHECK(bmp_make_texture2(clear, 0, 2, &t) == BMP_OK && t && t->xsize == 1 && t->requested_format == BMP_TEX_DXT1);
      bmp_texture_free(t);
      bmp_gen_free(clear);
    }
    CHECK(bmp_make_texture2(g, 12, 0, &t) == BMP_ERR_ARGUMENT);
    CHECK(bmp_make_texture2(g, 1, 2, &t) == BMP_OK && t && t->format == (BMP_TEX_ARGB8888 | BMP_TEX_2D) && t->mipmaps == 4);
    bmp_texture_free(t);
    /* R32F: the red channel (bits 32..46) over 0x7fff, as the float the original computes */
    CHECK(bmp_make_texture2(g, 9, 0, &t) == BMP_OK && t && t->format == (BMP_TEX_R32F | BMP_TEX_2D) && t->mipmaps == 1 && t->data_size == 16 * 8 * 4);
    if (t)
      for (int i = 0; i < 16 * 8; i++) {
        float f;
        memcpy(&f, t->data + i * 4, 4);
        CHECK(f == (float)((g->data[i] >> 32) & 0x7fff) / (float)0x7fff && f >= 0.0f && f <= 1.0f);
      }
    bmp_texture_free(t);
    /* the half and float formats: sizes, and the original's choice of bit ranges (green is taken from bit 8, not 16) */
    CHECK(bmp_make_texture2(g, 8, 0, &t) == BMP_OK && t && t->data_size == 16 * 8 * 2);
    bmp_texture_free(t);
    CHECK(bmp_make_texture2(g, 10, 0, &t) == BMP_OK && t && t->data_size == 16 * 8 * 8);
    bmp_texture_free(t);
    CHECK(bmp_make_texture2(g, 11, 0, &t) == BMP_OK && t && t->data_size == 16 * 8 * 16);
    if (t) {
      float f[4];
      memcpy(f, t->data, 16);
      const uint64_t v = g->data[0];
      CHECK(f[0] == (float)((v >> 32) & 0x7fff) / (float)0x7fff && f[1] == (float)((v >> 8) & 0x7fff) / (float)0x7fff &&
            f[2] == (float)(v & 0x7fff) / (float)0x7fff && f[3] == (float)((v >> 48) & 0x7fff) / (float)0x7fff);
    }
    bmp_texture_free(t);
  }
  /* sFloatToHalf "does not care about special cases": the normal values are right, 0 is not (0x4000, the exponent bias gone wrong), as in the original */
  CHECK(bmp__float_to_half(1.0f) == 0x3c00 && bmp__float_to_half(0.5f) == 0x3800 && bmp__float_to_half(-2.0f) == 0xc000 && bmp__float_to_half(0.0f) == 0x4000);
  bmp_gen_free(g);
  return failures;
}

/* ================================================================================================================================
   4. .wz4tex as untrusted input
   ================================================================================================================================ */

typedef struct texspec {
  int old_format; /* no wrapper, no atlas */
  int wrap_version, img_version, atlas_version;
  int32_t format, sx, sy, sz, mips, pal, data_size, codec;
  int n_atlas;     /* entries to write */
  int claim_atlas; /* write atlas_count_claimed instead of n_atlas */
  int atlas_count_claimed;
  int trailing;
  int data_bytes; /* data written (-1: data_size) */
  int skip_footer;
} texspec;

static texspec tex_default(void)
{
  texspec s;
  memset(&s, 0, sizeof s);
  s.wrap_version = 1;
  s.img_version = 3;
  s.atlas_version = 2;
  s.format = BMP_TEX_I8 | BMP_TEX_2D;
  s.sx = 8;
  s.sy = 4;
  s.sz = 1;
  s.mips = 4;
  s.data_size = 8 * 4 + 4 * 2 + 2 * 1 + 1 * 1; /* 8x4, 4x2, 2x1, 1x0? : level 3 is 1x0 -> a level must be at least 1x1: see the callers */
  s.data_bytes = -1;
  return s;
}

static void tex_write(wbuf *b, const texspec *s)
{
  if (!s->old_format) w_header(b, 0x5002d, s->wrap_version);
  w_header(b, 0x10004, s->img_version);
  w_s32(b, s->format);
  w_s32(b, s->sx);
  w_s32(b, s->sy);
  w_s32(b, s->sz);
  w_s32(b, s->mips);
  w_s32(b, s->pal);
  w_s32(b, s->data_size);
  w_s32(b, 0);
  if (s->img_version >= 3) {
    w_s32(b, 1);
    w_s32(b, s->codec);
  }
  const int n = s->data_bytes >= 0 ? s->data_bytes : (s->data_size > 0 ? s->data_size : 0);
  for (int i = 0; i < n; i++) {
    const uint8_t v = (uint8_t)(i * 7 + 3);
    w_put(b, &v, 1);
  }
  w_align(b);
  if (!s->skip_footer) w_footer(b);
  if (!s->old_format) {
    w_header(b, 0x5002b, s->atlas_version);
    w_s32(b, s->claim_atlas ? s->atlas_count_claimed : s->n_atlas);
    for (int i = 0; i < s->n_atlas; i++) {
      for (int k = 0; k < 4; k++) w_s32(b, i * 10 + k);
      if (s->atlas_version >= 2)
        for (int k = 0; k < 4; k++) {
          const float f = (float)i + (float)k * 0.25f;
          uint32_t u;
          memcpy(&u, &f, 4);
          w_u32(b, u);
        }
    }
    w_footer(b);
    w_footer(b);
  }
  for (int i = 0; i < s->trailing; i++) w_u32(b, 0);
}

static bmp_result tex_parse(const wbuf *b, bmp_texture **t, size_t *where)
{
  uint8_t *exact = (uint8_t *)malloc(b->n ? b->n : 1); /* exact size: an over-read is seen by the sanitizer */
  if (b->n) memcpy(exact, b->p, b->n);
  const bmp_result r = bmp_texture_read(exact, b->n, t, where);
  free(exact);
  return r;
}

static bmp_result tex_result(const texspec *s)
{
  wbuf b = { NULL, 0, 0 };
  tex_write(&b, s);
  bmp_texture *t = NULL;
  const bmp_result r = tex_parse(&b, &t, NULL);
  if ((r == BMP_OK) != (t != NULL)) printf("a result and an object that do not agree\n");
  bmp_texture_free(t);
  free(b.p);
  return r;
}

static int check_texture_reader(const char *assets)
{
  int failures = 0;
  texspec s = tex_default();
  s.sx = 8;
  s.sy = 4;
  s.mips = 3;
  s.data_size = 32 + 8 + 2; /* I8: 8x4 + 4x2 + 2x1 */
  CHECK(tex_result(&s) == BMP_OK);
  {
    wbuf b = { NULL, 0, 0 };
    tex_write(&b, &s);
    bmp_texture *t = NULL;
    CHECK(tex_parse(&b, &t, NULL) == BMP_OK && t);
    if (t) {
      CHECK(t->format == (BMP_TEX_I8 | BMP_TEX_2D) && t->xsize == 8 && t->ysize == 4 && t->mipmaps == 3 && t->bits_per_pixel == 8 && t->data_size == 42 &&
            t->n_atlas == 0);
      CHECK(t->data[0] == 3 && t->data[41] == (uint8_t)(41 * 7 + 3));
    }
    bmp_texture_free(t);
    free(b.p);
  }
  /* the atlas, in both versions */
  for (int av = 1; av <= 2; av++) {
    texspec a = s;
    a.atlas_version = av;
    a.n_atlas = 3;
    wbuf b = { NULL, 0, 0 };
    tex_write(&b, &a);
    bmp_texture *t = NULL;
    CHECK(tex_parse(&b, &t, NULL) == BMP_OK && t && t->n_atlas == 3);
    if (t && t->n_atlas == 3) {
      CHECK(t->atlas[2].pixels[0] == 20 && t->atlas[2].pixels[3] == 23);
      if (av >= 2)
        CHECK(t->atlas[2].uvs[0] == 2.0f && t->atlas[2].uvs[3] == 2.75f);
      else
        CHECK(t->atlas[2].uvs[0] == 0.0f);
    }
    bmp_texture_free(t);
    free(b.p);
  }
  /* the old format: the image data alone */
  {
    texspec o = s;
    o.old_format = 1;
    CHECK(tex_result(&o) == BMP_OK);
  }
  /* refused */
  struct {
    const char *what;
    texspec t;
    bmp_result want;
  } bad[32];
  int nb = 0;
#define BAD(label, mod, res)   \
  do {                         \
    bad[nb].what = label;      \
    bad[nb].t = s;             \
    {                          \
      texspec *x = &bad[nb].t; \
      mod;                     \
    }                          \
    bad[nb].want = res;        \
    nb++;                      \
  } while (0)
  BAD("newer wrapper", x->wrap_version = 2, BMP_ERR_VERSION);
  BAD("newer image data", x->img_version = 4, BMP_ERR_VERSION);
  BAD("newer atlas", x->atlas_version = 3, BMP_ERR_VERSION);
  BAD("image data version 0", x->img_version = 0, BMP_ERR_FORMAT);
  BAD("cube", x->format = BMP_TEX_I8 | 0x2000, BMP_ERR_UNSUPPORTED);
  BAD("3d", x->format = BMP_TEX_I8 | 0x3000, BMP_ERR_UNSUPPORTED);
  BAD("no type", x->format = BMP_TEX_I8, BMP_ERR_UNSUPPORTED);
  BAD("dxt1", x->format = BMP_TEX_DXT1 | BMP_TEX_2D, BMP_ERR_UNSUPPORTED);
  BAD("unknown format", x->format = 99 | BMP_TEX_2D, BMP_ERR_UNSUPPORTED);
  BAD("a palette", x->pal = 256, BMP_ERR_UNSUPPORTED);
  BAD("a codec", x->codec = 1, BMP_ERR_UNSUPPORTED);
  BAD("zero width", x->sx = 0, BMP_ERR_LIMIT);
  BAD("negative height", x->sy = -4, BMP_ERR_LIMIT);
  BAD("huge width", x->sx = 1 << 20, BMP_ERR_LIMIT);
  BAD("a volume", x->sz = 4, BMP_ERR_LIMIT);
  BAD("zero mips", x->mips = 0, BMP_ERR_FORMAT);
  BAD("too many mips", x->mips = 33, BMP_ERR_FORMAT);
  BAD("more mips than the size has", x->mips = 5, BMP_ERR_FORMAT);
  BAD("data shorter than the levels", x->data_size = 41, BMP_ERR_FORMAT);
  BAD("negative data size", x->data_size = -1, BMP_ERR_FORMAT);
  BAD("data that is not there", (x->data_size = 1 << 20, x->data_bytes = 10), BMP_ERR_TRUNCATED);
  BAD("no footer", x->skip_footer = 1, BMP_ERR_FORMAT);
  BAD("atlas count too big", (x->claim_atlas = 1, x->atlas_count_claimed = 1 << 20), BMP_ERR_LIMIT);
  BAD("atlas count negative", (x->claim_atlas = 1, x->atlas_count_claimed = -2), BMP_ERR_LIMIT);
  BAD("atlas count beyond the data", (x->claim_atlas = 1, x->atlas_count_claimed = 1000), BMP_ERR_TRUNCATED);
  BAD("trailing bytes", x->trailing = 1, BMP_ERR_TRAILING);
#undef BAD
  for (int k = 0; k < nb; k++) {
    const bmp_result r = tex_result(&bad[k].t);
    if (r != bad[k].want) printf("%s: %s, expected %s\n", bad[k].what, bmp_result_string(r), bmp_result_string(bad[k].want));
    CHECK(r == bad[k].want);
  }
  /* a data size that is more than the levels need is fine (Init2 can round up for odd sizes) */
  {
    texspec e = s;
    e.data_size = 48;
    CHECK(tex_result(&e) == BMP_OK);
  }
  /* the right error offsets: the wrapper id is the first thing read, the data size field comes after 10 words */
  {
    wbuf b = { NULL, 0, 0 };
    tex_write(&b, &s);
    b.p[4] ^= 1; /* the wrapper id */
    bmp_texture *t = NULL;
    size_t where = 99;
    CHECK(tex_parse(&b, &t, &where) == BMP_ERR_FORMAT && t == NULL && where <= 12);
    free(b.p);
    b.p = NULL;
    b.n = b.cap = 0;
    CHECK(tex_parse(&b, &t, &where) == BMP_ERR_TRUNCATED && where == 0);
    CHECK(bmp_texture_read(NULL, 0, &t, NULL) == BMP_ERR_TRUNCATED);
    CHECK(bmp_texture_read(NULL, 5, &t, NULL) == BMP_ERR_ARGUMENT && bmp_texture_read("abcd", 4, NULL, NULL) == BMP_ERR_ARGUMENT);
  }

  /* truncated at every length: never accepted, never read past the end */
  {
    texspec a = s;
    a.n_atlas = 2;
    wbuf b = { NULL, 0, 0 };
    tex_write(&b, &a);
    for (size_t n = 0; n < b.n; n++) {
      wbuf cut = { b.p, n, n };
      bmp_texture *t = NULL;
      const bmp_result r = tex_parse(&cut, &t, NULL);
      CHECK(r != BMP_OK && t == NULL);
    }
    /* every byte set to hostile values: a result, never a crash; when accepted, the object is consistent */
    static const uint8_t vals[] = { 0x00, 0x01, 0x7f, 0x80, 0xff };
    for (size_t i = 0; i < b.n; i++)
      for (size_t v = 0; v < sizeof vals; v++) {
        wbuf m = { (uint8_t *)malloc(b.n), b.n, b.n };
        memcpy(m.p, b.p, b.n);
        m.p[i] = vals[v];
        bmp_texture *t = NULL;
        const bmp_result r = tex_parse(&m, &t, NULL);
        if (r == BMP_OK) {
          size_t last_off = 0, last_bytes = 0;
          CHECK(t && t->mipmaps >= 1 && bmp_texture_level(t, t->mipmaps - 1, &last_off, NULL, NULL, &last_bytes) && last_off + last_bytes <= t->data_size);
        } else {
          CHECK(t == NULL);
        }
        bmp_texture_free(t);
        free(m.p);
      }
    free(b.p);
  }

  /* the real files of the package: every one reads, and a re-read after cutting each at several lengths never succeeds */
  {
    pakfile pf;
    if (open_pak(&pf, assets)) {
      static const char *names[] = { "txt_fr.wz4tex",   "txt_cr_0.wz4tex", "txt_cr_1.wz4tex", "txt_cr_2.wz4tex",
                                     "txt_cr_3.wz4tex", "txt_cr_4.wz4tex", "txt_cr_5.wz4tex", "txt_062.wz4tex" };
      for (size_t k = 0; k < sizeof names / sizeof names[0]; k++) {
        const uint8_t *data = NULL;
        size_t n = 0;
        CHECK(pak_loader(&pf, names[k], &data, &n) == 0 && data);
        if (!data) continue;
        bmp_texture *t = NULL;
        CHECK(bmp_texture_read(data, n, &t, NULL) == BMP_OK && t && t->format == (BMP_TEX_I8 | BMP_TEX_2D));
        bmp_texture_free(t);
        for (size_t cut = 0; cut < 120 && cut < n; cut++) {
          t = NULL;
          CHECK(bmp_texture_read(data, cut, &t, NULL) != BMP_OK && !t);
        }
        for (size_t cut = n - 40; cut < n; cut++) {
          t = NULL;
          CHECK(bmp_texture_read(data, cut, &t, NULL) != BMP_OK && !t);
        }
        t = NULL;
        CHECK(bmp_texture_read(data, n - 1, &t, NULL) != BMP_OK && !t);
      }
    } else {
      printf("cannot open the package\n");
      failures++;
    }
    close_pak(&pf);
  }
  return failures;
}

/* ================================================================================================================================
   5. the operator layer on synthetic documents
   ================================================================================================================================ */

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

static uint32_t fb(float f)
{
  uint32_t u;
  memcpy(&u, &f, 4);
  return u;
}

typedef struct imp_state {
  int mode;
  const uint8_t *data;
  size_t size;
} imp_state;
static int imp_calls;
static int imp_loader(void *user, const char *name, const uint8_t **data, size_t *size)
{
  imp_state *st = (imp_state *)user;
  (void)name;
  imp_calls++;
  if (st->mode == 1) return 1;
  *data = st->data;
  *size = st->size;
  return 0;
}

/* bop__inputs is wBuilder::ParseR's mapping of stack inputs, links and default ops to the inputs of the class */
static int check_input_mapping(void)
{
  int failures = 0;
  wz4_op a, b, c, d, def, t, self;
  memset(&a, 0, sizeof a);
  b = c = d = def = t = a;
  a.name = "a";
  b.name = "b";
  c.name = "c";
  d.name = "d";
  def.name = "def";
  t.name = "target";
  wz4_op *stack[3] = { &a, &b, &c };
  const wz4_op *in[8];
  wz4_link l[4];
  memset(&self, 0, sizeof self);
  self.inputs = stack;
  self.links = l;

  /* three inputs, every one the next stack input */
  memset(l, 0, sizeof l);
  self.n_links = 3;
  self.n_inputs = 3;
  CHECK(bop__inputs(&self, in, 8) && in[0] == &a && in[1] == &b && in[2] == &c);
  /* a link takes the store it names and leaves the stack alone; a "nothing" does too; a specific input is counted from 3 */
  memset(l, 0, sizeof l);
  l[0].select = 1;
  l[0].target = &t;
  l[1].select = 0;
  l[2].select = 2;
  l[3].select = 3 + 2;
  self.n_links = 4;
  CHECK(bop__inputs(&self, in, 8) && in[0] == &t && in[1] == &a && in[2] == NULL && in[3] == &c);
  /* a specific input that is not there is nothing; a stack that is used up is nothing */
  memset(l, 0, sizeof l);
  l[0].select = 3 + 3;
  l[1].select = 0;
  l[2].select = 0;
  l[3].select = 0;
  self.n_inputs = 2;
  CHECK(bop__inputs(&self, in, 8) && in[0] == NULL && in[1] == &a && in[2] == &b && in[3] == NULL);
  CHECK(bop__inputs(&self, in, 3) == 0); /* more links than the caller has room for */
  /* a default op fills an input that stays empty and never replaces one that is connected */
  memset(l, 0, sizeof l);
  l[0].def = &def;
  l[1].def = &def;
  l[2].select = 1;
  l[2].target = &t;
  l[2].def = &def;
  l[3].select = 1;
  l[3].def = &def;
  self.n_inputs = 1;
  self.n_links = 4;
  CHECK(bop__inputs(&self, in, 8) && in[0] == &a && in[1] == &def && in[2] == &t && in[3] == &def);
  /* no links: nothing to map */
  self.n_links = 0;
  CHECK(bop__inputs(&self, in, 8));
  return failures;
}

static int check_ops(void)
{
  int failures = 0;
  /* a page: a 16x16 Perlin that is stored, loaded elsewhere, converted to R32F; a Flat to I8; a Rotate of the loaded one */
  static const uint32_t perlin_w[10] = { 0x0404, 2, 2, 0x3f800000u, 7, 0, 0x3f800000u, 0x3f800000u, 0xff000000u, 0xffffffffu };
  static const uint32_t flat_w[2] = { 0x0303, 0xff336699u };
  static const uint32_t mk2_w[1] = { 9 };
  static const uint32_t mk_w[2] = { 2, 0 };
  static const uint32_t rot_w[9] = { 0x0303, 0x3f000000u, 0x3f000000u, 0, 0x3f800000u, 0x3f800000u, 0x3f000000u, 0x3f000000u, 0 };
  static const uint32_t mk_nomip_w[2] = { 2, 1 };
  static const uint32_t big_w[10] = { 0x0d0d, 1, 1, 0x3f800000u, 0, 0, 0x3f800000u, 0x3f800000u, 0, 0 };
  const sw_placed ops[] = {
    { 0, 0, 1, 1, 0, 0, { .name = "", .cls = "Perlin", .type = "GenBitmap", .nwords = 10, .words = perlin_w } },
    { 0, 1, 1, 1, 0, 0, { .name = "gen", .cls = "Store", .type = "AnyType", .nlinks = 1, .links = { { "", 0, NULL } } } },
    { 3, 0, 1, 1, 0, 0, { .name = "", .cls = "Load", .type = "AnyType", .nlinks = 1, .links = { { "gen", 1, NULL } } } },
    { 3, 1, 1, 1, 0, 0, { .name = "tex", .cls = "MakeTexture2", .type = "Texture2D", .nwords = 1, .words = mk2_w, .nlinks = 1, .links = { { "", 0, NULL } } } },
    { 6, 0, 1, 1, 0, 0, { .name = "flat", .cls = "Flat", .type = "GenBitmap", .nwords = 2, .words = flat_w } },
    { 6,
      1,
      1,
      1,
      0,
      0,
      { .name = "flati8", .cls = "MakeTexture", .type = "Texture2D", .nwords = 2, .words = mk_w, .nlinks = 1, .links = { { "", 0, NULL } } } },
    { 9, 0, 1, 1, 0, 0, { .name = "", .cls = "Load", .type = "AnyType", .nlinks = 1, .links = { { "gen", 1, NULL } } } },
    { 9, 1, 1, 1, 0, 0, { .name = "rot", .cls = "Rotate", .type = "GenBitmap", .nwords = 9, .words = rot_w, .nlinks = 1, .links = { { "", 0, NULL } } } },
    { 12, 0, 1, 1, 0, 0, { .name = "cube", .cls = "Cube", .type = "Wz4Mesh" } },
    { 14, 0, 1, 1, 0, 0, { .name = "big", .cls = "Perlin", .type = "GenBitmap", .nwords = 10, .words = big_w } },
    { 16,
      0,
      1,
      1,
      0,
      0,
      { .name = "empty", .cls = "MakeTexture2", .type = "Texture2D", .nwords = 1, .words = mk2_w, .nlinks = 1, .links = { { "", 0, NULL } } } },
    { 18, 0, 1, 1, 0, 0, { .name = "imp", .cls = "Import", .type = "Texture2D", .nstr = 1, .str = (const char *const[]){ "C:\\svn\\x\\missing.wz4tex" } } },
    { 20, 0, 1, 1, 0, 0, { .name = "", .cls = "Load", .type = "AnyType", .nlinks = 1, .links = { { "loop", 1, NULL } } } },
    { 20, 1, 1, 1, 0, 0, { .name = "loop", .cls = "Store", .type = "AnyType", .nlinks = 1, .links = { { "", 0, NULL } } } },
    { 29, 0, 1, 1, 0, 0, { .name = "src_flat2", .cls = "Flat", .type = "GenBitmap", .nwords = 2, .words = flat_w } },
    { 29,
      1,
      1,
      1,
      0,
      0,
      { .name = "i8nomip", .cls = "MakeTexture", .type = "Texture2D", .nwords = 2, .words = mk_nomip_w, .nlinks = 1, .links = { { "", 0, NULL } } } },
  };
  const sw_page pg = { "p", 0, (int)(sizeof ops / sizeof ops[0]), ops };
  const sw_doc spec = { 0, 0, 1, &pg, 0, 0, 0, 0, NULL, 0 };
  wz4_result wr;
  wz4_doc *doc = load_spec(&spec, &wr);
  CHECK(wr == WZ4_OK && doc);
  if (!doc) return failures + 1;

  bop_cache *c = bop_cache_new(doc, NULL);
  CHECK(c != NULL);
  const bop_obj *o = NULL;

  /* the Perlin through Store and Load: what bmp_gen_perlin makes */
  bmp_gen *ref = NULL;
  CHECK(bmp_gen_new(&ref, 16, 16) == BMP_OK && bmp_gen_perlin(ref, 2, 2, 1.0f, 7, 0, 1.0f, 1.0f, 0xff000000u, 0xffffffffu) == BMP_OK);
  CHECK(bop_calc(c, named(doc, "gen"), &o) == BMP_OK && o->type == BOP_GEN && !memcmp(o->gen->data, ref->data, 16 * 16 * 8));
  const uint32_t runs = bop_runs(c);
  const bop_obj *o2 = NULL;
  CHECK(bop_calc(c, doc->pages[0].ops[2], &o2) == BMP_OK && o2 == o); /* the Load is the Store is the Perlin: one object */
  CHECK(bop_runs(c) == runs + 1);                                     /* only the Load itself ran */

  /* MakeTexture2 R32F of the loaded bitmap */
  bmp_texture *rt = NULL;
  CHECK(bmp_make_texture2(ref, 9, 0, &rt) == BMP_OK);
  CHECK(bop_calc(c, named(doc, "tex"), &o) == BMP_OK && o->type == BOP_TEXTURE && o->tex->data_size == rt->data_size &&
        !memcmp(o->tex->data, rt->data, rt->data_size));
  bmp_texture_free(rt);

  /* Flat -> MakeTexture I8: (11*b+59*g+30*r)/100 of 0x336699 */
  CHECK(bop_calc(c, named(doc, "flati8"), &o) == BMP_OK && o->type == BOP_TEXTURE && o->tex->xsize == 8 && o->tex->mipmaps == 4);
  {
    /* the colour goes through 15 bits and back: 0x99 -> 0x4cc8 -> 0x99, so the grey is exact */
    const uint8_t want = (uint8_t)((11 * 0x99 + 59 * 0x66 + 30 * 0x33) / 100);
    CHECK(o->tex->data[0] == want && o->tex->data[63] == want);
    CHECK(o->tex->data[64] == want);
  }

  /* the implicit conversion: a bitmap where a texture is wanted is MakeTexture2 with the defaults (ARGB8888, full chain) */
  {
    const bmp_texture *t = NULL;
    bmp_texture *want = NULL;
    CHECK(bop_calc_texture(c, named(doc, "gen"), &t) == BMP_OK && t);
    CHECK(bmp_make_texture2(ref, 0, 0, &want) == BMP_OK && want);
    CHECK(t && want && t->format == want->format && t->data_size == want->data_size && !memcmp(t->data, want->data, want->data_size));
    const uint32_t r0 = bop_runs(c);
    const bmp_texture *again = NULL;
    CHECK(bop_calc_texture(c, named(doc, "gen"), &again) == BMP_OK && again == t && bop_runs(c) == r0); /* made once */
    bmp_texture_free(want);
    /* a texture is a texture already */
    CHECK(bop_calc_texture(c, named(doc, "tex"), &t) == BMP_OK && t->format == (BMP_TEX_R32F | BMP_TEX_2D));
  }

  /* Rotate through a Load, identity transform of a 8x8 from a 16x16 input: sizes follow the Size word */
  CHECK(bop_calc(c, named(doc, "rot"), &o) == BMP_OK && o->type == BOP_GEN && o->gen->xsize == 4 && o->gen->ysize == 4);

  {
    /* the Flags word of MakeTexture: bit 0 asks for no mipmaps */
    CHECK(bop_calc(c, named(doc, "i8nomip"), &o) == BMP_OK && o->tex->mipmaps == 1 && (o->tex->format & BMP_TEX_NOMIPMAPS));
  }
  /* releasing a Store releases what it stands for: the generator behind it runs again when asked for */
  {
    const wz4_op *gen_op = doc->pages[0].ops[0], *store_op = named(doc, "gen");
    const uint32_t r0 = bop_runs(c);
    bop_release(c, store_op);
    CHECK(bop_calc(c, gen_op, &o) == BMP_OK && bop_runs(c) == r0 + 1);
    CHECK(bop_calc(c, store_op, &o) == BMP_OK && bop_runs(c) == r0 + 1); /* the store follows what it stands for: nothing more to run */
  }

  /* the failures say which op and why, and leave the cache usable */
  CHECK(bop_calc(c, named(doc, "cube"), &o) == BMP_ERR_UNSUPPORTED && o == NULL && strstr(bop_error(c), "Cube"));
  CHECK(bop_calc(c, named(doc, "big"), &o) == BMP_ERR_LIMIT && strstr(bop_error(c), "size"));
  CHECK(bop_calc(c, named(doc, "empty"), &o) == BMP_ERR_ARGUMENT && strstr(bop_error(c), "required input"));
  CHECK(bop_calc(c, named(doc, "imp"), &o) == BMP_ERR_UNSUPPORTED && strstr(bop_error(c), "no file loader"));
  CHECK(bop_calc(c, doc->pages[0].ops[12], &o) == BMP_ERR_FORMAT && strstr(bop_error(c), "cyclic"));
  CHECK(bop_calc(c, NULL, &o) == BMP_ERR_ARGUMENT && bop_calc(NULL, named(doc, "gen"), &o) == BMP_ERR_ARGUMENT &&
        bop_calc(c, named(doc, "gen"), NULL) == BMP_ERR_ARGUMENT);
  CHECK(bop_calc(c, named(doc, "gen"), &o) == BMP_OK && o->type == BOP_GEN); /* still there */
  CHECK(!strcmp(bop_error(NULL), ""));
  bop_release(NULL, NULL);
  bop_release(c, NULL);
  bop_cache_free(c);
  bop_cache_free(NULL);
  CHECK(bop_cache_new(NULL, NULL) == NULL);

  /* Import: a loader that finds nothing, one that gives garbage (the message names the file and the byte), one that gives a real file */
  {
    wbuf good = { NULL, 0, 0 };
    texspec ts = tex_default();
    ts.sx = 8;
    ts.sy = 4;
    ts.mips = 3;
    ts.data_size = 42;
    tex_write(&good, &ts);
    imp_state state = { 0, good.p, good.n };
    bop_env env = { 0, imp_loader, &state };
    bop_cache *c2 = bop_cache_new(doc, &env);
    const wz4_op *op = named(doc, "imp");
    state.mode = 1; /* not found */
    CHECK(bop_calc(c2, op, &o) == BMP_ERR_ARGUMENT && strstr(bop_error(c2), "missing.wz4tex"));
    state.mode = 2; /* garbage */
    uint8_t junk[64];
    memset(junk, 0x5a, sizeof junk);
    state.data = junk;
    state.size = sizeof junk;
    CHECK(bop_calc(c2, op, &o) == BMP_ERR_FORMAT && strstr(bop_error(c2), "missing.wz4tex") && strstr(bop_error(c2), "at byte"));
    state.mode = 0; /* the real thing */
    state.data = good.p;
    state.size = good.n;
    CHECK(bop_calc(c2, op, &o) == BMP_OK && o->type == BOP_TEXTURE && o->tex->xsize == 8 && o->tex->mipmaps == 3);
    CHECK(state.mode == 0 && imp_calls == 3);
    bop_cache_free(c2);
    free(good.p);
  }
  bmp_gen_free(ref);
  wz4_free(doc);
  return failures;
}

/* ================================================================================================================================
   6. an allocation that fails at every point
   ================================================================================================================================ */

static int check_allocation_failures(void)
{
  int failures = 0;
  bmp_gen *g = noise(32, 32, 3);
  CHECK(g != NULL);
  if (!g) return 1;
  texspec ts = tex_default();
  ts.sx = 8;
  ts.sy = 4;
  ts.mips = 3;
  ts.data_size = 42;
  ts.n_atlas = 2;
  wbuf file = { NULL, 0, 0 };
  tex_write(&file, &ts);

  for (int what = 0; what < 7; what++) {
    long n_alloc;
    {
      alloc_count = 0;
      alloc_fail_at = 1L << 40; /* never reached: it only makes the allocator count */
      alloc_live = 0;
      bmp_gen *x = NULL;
      bmp_texture *t = NULL;
      switch (what) {
      case 0:
        bmp_gen_new(&x, 16, 16);
        bmp_gen_perlin(x, 1, 3, 0.5f, 1, 3, 1.0f, 1.0f, 0, ~0u);
        break;
      case 1:
        bmp_gen_new(&x, 16, 16);
        bmp_gen_cell(x, 1, 2, 3, 20, 1, 1.0f, 1.0f, 7, 0.1f, 0, 0.0f);
        break;
      case 2: {
        bmp_gen_new(&x, 16, 16);
        bmp_gen *y = NULL;
        bmp_gen_new(&y, 16, 16);
        bmp_gen_rotate(y, x, 0.5f, 0.5f, 0.1f, 1, 1, 0.5f, 0.5f, 0);
        bmp_gen_free(y);
      } break;
      case 3: bmp_make_texture(g, 2, 0, &t); break;
      case 4: bmp_make_texture2(g, 0, 0, &t); break;
      case 5: bmp_make_texture2(g, 11, 0, &t); break;
      case 6: bmp_texture_read(file.p, file.n, &t, NULL); break;
      }
      n_alloc = alloc_count;
      bmp_gen_free(x);
      bmp_texture_free(t);
      CHECK(alloc_live == 0);
    }
    CHECK(n_alloc >= 2);
    for (long k = 0; k < n_alloc; k++) {
      alloc_count = 0;
      alloc_live = 0;
      alloc_fail_at = k;
      bmp_gen *x = NULL, *y = NULL;
      bmp_texture *t = NULL;
      bmp_result r = BMP_OK;
      switch (what) {
      case 0:
        r = bmp_gen_new(&x, 16, 16);
        if (r == BMP_OK) r = bmp_gen_perlin(x, 1, 3, 0.5f, 1, 3, 1.0f, 1.0f, 0, ~0u);
        break;
      case 1:
        r = bmp_gen_new(&x, 16, 16);
        if (r == BMP_OK) r = bmp_gen_cell(x, 1, 2, 3, 20, 1, 1.0f, 1.0f, 7, 0.1f, 0, 0.0f);
        break;
      case 2:
        r = bmp_gen_new(&x, 16, 16);
        if (r == BMP_OK) r = bmp_gen_new(&y, 16, 16);
        if (r == BMP_OK) r = bmp_gen_rotate(y, x, 0.5f, 0.5f, 0.1f, 1, 1, 0.5f, 0.5f, 0);
        break;
      case 3: r = bmp_make_texture(g, 2, 0, &t); break;
      case 4: r = bmp_make_texture2(g, 0, 0, &t); break;
      case 5: r = bmp_make_texture2(g, 11, 0, &t); break;
      case 6: r = bmp_texture_read(file.p, file.n, &t, NULL); break;
      }
      alloc_fail_at = -1;
      /* the k-th allocation fails: always an error, never a leak */
      CHECK(r == BMP_ERR_OUT_OF_MEMORY);
      bmp_gen_free(x);
      bmp_gen_free(y);
      bmp_texture_free(t);
      CHECK(alloc_live == 0);
    }
  }
  alloc_fail_at = -1;

  /* the operator layer: every allocation of a whole evaluation */
  {
    static const uint32_t perlin_w[10] = { 0x0404, 2, 2, 0x3f800000u, 7, 0, 0x3f800000u, 0x3f800000u, 0xff000000u, 0xffffffffu };
    static const uint32_t mk_w[2] = { 2, 0 };
    const sw_placed ops[] = {
      { 0, 0, 1, 1, 0, 0, { .name = "", .cls = "Perlin", .type = "GenBitmap", .nwords = 10, .words = perlin_w } },
      { 0, 1, 1, 1, 0, 0, { .name = "gen", .cls = "Store", .type = "AnyType", .nlinks = 1, .links = { { "", 0, NULL } } } },
      { 3, 0, 1, 1, 0, 0, { .name = "", .cls = "Load", .type = "AnyType", .nlinks = 1, .links = { { "gen", 1, NULL } } } },
      { 3, 1, 1, 1, 0, 0, { .name = "tex", .cls = "MakeTexture", .type = "Texture2D", .nwords = 2, .words = mk_w, .nlinks = 1, .links = { { "", 0, NULL } } } },
    };
    const sw_page pg = { "p", 0, 4, ops };
    const sw_doc spec = { 0, 0, 1, &pg, 0, 0, 0, 0, NULL, 0 };
    wz4_result wr;
    wz4_doc *doc = load_spec(&spec, &wr);
    CHECK(wr == WZ4_OK && doc);
    if (doc) {
      const long live_doc = alloc_live; /* the document is alive: what a failing run must leave behind is exactly this */
      CHECK(live_doc > 0);
      alloc_count = 0;
      alloc_fail_at = 1L << 40; /* never reached: it only makes the allocator count */
      long baseline = 0;
      {
        bop_cache *c = bop_cache_new(doc, NULL);
        const bop_obj *o;
        CHECK(c && bop_calc(c, named(doc, "tex"), &o) == BMP_OK);
        const bmp_texture *t;
        CHECK(bop_calc_texture(c, named(doc, "gen"), &t) == BMP_OK);
        baseline = alloc_count;
        bop_cache_free(c);
      }
      alloc_fail_at = -1;
      CHECK(alloc_live == live_doc);
      long fails = 0;
      for (long k = 0; k < baseline; k++) {
        alloc_count = 0;
        alloc_fail_at = k;
        bop_cache *c = bop_cache_new(doc, NULL);
        const bop_obj *o = NULL;
        const bmp_texture *t = NULL;
        bmp_result r = BMP_OK;
        if (c) {
          r = bop_calc(c, named(doc, "tex"), &o);
          if (r == BMP_OK) r = bop_calc_texture(c, named(doc, "gen"), &t);
        }
        alloc_fail_at = -1;
        CHECK(!c || r == BMP_ERR_OUT_OF_MEMORY);
        if (!c || r != BMP_OK) fails++;
        bop_cache_free(c);
        CHECK(alloc_live == live_doc);
      }
      CHECK(fails == baseline);
      wz4_free(doc);
      CHECK(alloc_live == 0);
    }
  }
  alloc_fail_at = -1;
  free(file.p);
  bmp_gen_free(g);
  return failures;
}

/* ================================================================================================================================
   7. random parameters, random bytes
   ================================================================================================================================ */

static float rnd_float(void)
{
  switch (rnd() % 12) {
  case 0: return bitsf(rnd()); /* any bit pattern, NaN and infinity included */
  case 1: return 0.0f;
  case 2: return -0.0f;
  case 3: return 1e30f;
  case 4: return -1e30f;
  case 5: return 1.0f;
  default: return (float)((double)(int32_t)rnd() / 2147483648.0 * 8.0);
  }
}

static int lanes_ok(const bmp_gen *g)
{
  const size_t n = (size_t)g->xsize * (size_t)g->ysize;
  for (size_t i = 0; i < n; i++)
    if (g->data[i] & ~0x7fff7fff7fff7fffull) return 0;
  return 1;
}

static int check_fuzz(int iterations)
{
  int failures = 0;
  int ran = 0, refused = 0, textures = 0;
  for (int it = 0; it < iterations; it++) {
    const int w = 1 << (rnd() % 7), h = 1 << (rnd() % 7);
    bmp_gen *g = NULL, *o = NULL;
    if (bmp_gen_new(&g, w, h) != BMP_OK) {
      failures++;
      break;
    }
    bmp_result r = BMP_OK;
    switch (rnd() % 4) {
    case 0:
      r = bmp_gen_perlin(g, (int32_t)(rnd() % 20) - 2, (int32_t)(rnd() % 20) - 2, rnd_float(), (int32_t)rnd(), (int32_t)rnd(), rnd_float(), rnd_float(),
                         rnd() & 0x80ff80ffu ? rnd() : 0, rnd());
      break;
    case 1:
      r = bmp_gen_cell(g, rnd(), rnd(), rnd(), (int32_t)(rnd() % 300) - 20, (int32_t)rnd(), rnd_float(), rnd_float(), (int32_t)rnd(), rnd_float(),
                       (int32_t)rnd(), rnd_float());
      break;
    case 2: bmp_gen_flat(g, rnd()); break;
    default: {
      bmp_gen *src = noise(1 << (rnd() % 6), 1 << (rnd() % 6), (int)(rnd() & 255));
      r = (src && bmp_gen_new(&o, 1 << (rnd() % 6), 1 << (rnd() % 6)) == BMP_OK)
            ? bmp_gen_rotate(o, src, rnd_float(), rnd_float(), rnd_float(), rnd_float(), rnd_float(), rnd_float(), rnd_float(), (int32_t)rnd())
            : BMP_ERR_ARGUMENT;
      bmp_gen_free(src);
      break;
    }
    }
    if (r == BMP_OK) {
      ran++;
      const bmp_gen *res = o ? o : g;
      CHECK(lanes_ok(res)); /* the colours are 8-bit values, the generators clamp and the fades saturate: no lane leaves 15 bits */
      bmp_texture *t = NULL;
      const int f1 = (int)(rnd() % 7), f2 = (int)(rnd() % 12);
      if (bmp_make_texture(res, f1, (int)(rnd() & 1), &t) == BMP_OK) {
        textures++;
        CHECK(t->data_size > 0 && t->mipmaps >= 1);
        bmp_texture_free(t);
      }
      t = NULL;
      if (bmp_make_texture2(res, f2, 0, &t) == BMP_OK) {
        textures++;
        bmp_texture_free(t);
      }
    } else {
      refused++;
    }
    bmp_gen_free(g);
    bmp_gen_free(o);
  }
  /* mutated .wz4tex files: accepted ones must be consistent, the others refused without a crash */
  {
    texspec ts = tex_default();
    ts.sx = 16;
    ts.sy = 8;
    ts.mips = 4;
    ts.data_size = 128 + 32 + 8 + 2;
    ts.n_atlas = 3;
    wbuf good = { NULL, 0, 0 };
    tex_write(&good, &ts);
    int accepted = 0;
    for (int it = 0; it < iterations; it++) {
      wbuf m = { (uint8_t *)malloc(good.n), good.n, good.n };
      memcpy(m.p, good.p, good.n);
      for (int k = (int)(rnd() % 4) + 1; k > 0; k--) m.p[rnd() % m.n] = (uint8_t)rnd();
      if (rnd() % 8 == 0) m.n -= rnd() % m.n;
      bmp_texture *t = NULL;
      const bmp_result r = tex_parse(&m, &t, NULL);
      if (r == BMP_OK) {
        accepted++;
        CHECK(t && t->data_size >= 1 && t->mipmaps >= 1 && t->mipmaps <= 32);
        size_t off, bytes;
        CHECK(bmp_texture_level(t, t->mipmaps - 1, &off, NULL, NULL, &bytes) && off + bytes <= t->data_size);
      } else {
        CHECK(!t);
      }
      bmp_texture_free(t);
      free(m.p);
    }
    free(good.p);
    CHECK(accepted > 0);
  }
  printf("fuzz: %d generator runs (%d refused), %d textures, %d mutated files\n", ran, refused, textures, iterations);
  CHECK(ran > iterations / 4);
  return failures;
}

/* ================================================================================================================================ */

int suite_bitmap(int argc, char **argv)
{
  if (argc < 3) {
    printf("usage: bitmap <assets dir> <data dir>\n");
    return 2;
  }
  int failures = 0;
  failures += check_colors();
  failures += check_generators();
  failures += check_images_and_textures();
  failures += check_texture_reader(argv[1]);
  failures += check_input_mapping();
  failures += check_ops();
  failures += check_cases(argv[2]);
  failures += check_document(argv[1], argv[2]);
  failures += check_allocation_failures();
  const char *env = getenv("CUBE_FUZZ_ITERATIONS");
  failures += check_fuzz(env && atoi(env) > 0 ? atoi(env) : 3000);
  if (failures) printf("%d check(s) failed\n", failures);
  return failures ? 1 : 0;
}
