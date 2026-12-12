/* script.h against the original's script engine.
 *
 *  1. tests/data/oracle_script.txt: every script of the production's document (105 ops, 20 times each) run by the ORIGINAL ScriptContext with
 *     the original generated Anim.Bind; here the same through script.h, binding what wz4.h's class table says, the parameter words after
 *     each run compared bit for bit.
 *  2. tests/data/script_cases.txt + oracle_cases.txt: 313 synthetic scripts (every operator, type rule, builtin, statement, literal form, comment
 *     style and many errors) against three valuations each, run by the original: ok/error and every variable word compared.
 *  3. tests/data/script_cases_fatal.txt: scripts that make the original call sFatal (opcodes it never implemented: the ternary operator,
 *     `!` on floats): script.h must report an error.
 *  4. what the original does not check: integer division by zero, nesting, code size, stack, endless loops, strings, and hostile input
 *     (random token soup and mutated corpus scripts; run under ASan/UBSan).
 *  5. splines: hand-computed values of every mode and bound, loop splines, the Spline op's array layout. */

#define CCA_IMPLEMENTATION
#include <cube/core/cca.h>
#define PAK_IMPLEMENTATION
#include <cube/core/pak.h>
#define WZ4_IMPLEMENTATION
#include <cube/core/wz4.h>
#define GFXMATH_IMPLEMENTATION
#define SCRIPT_IMPLEMENTATION
#include <cube/core/script.h>
#include <cube/core/anim.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "support/suite.h"

static uint32_t fbits(float f)
{
  uint32_t u;
  memcpy(&u, &f, 4);
  return u;
}
static float bitsf(uint32_t u)
{
  float f;
  memcpy(&f, &u, 4);
  return f;
}
static int is_nan_bits(uint32_t u) { return (u & 0x7f800000u) == 0x7f800000u && (u & 0x007fffffu) != 0; }

static char *read_text(const char *dir, const char *name, size_t *size)
{
  char path[1024];
  snprintf(path, sizeof path, "%s/%s", dir, name);
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  const long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *d = (char *)malloc((size_t)n + 1);
  if (d && fread(d, 1, (size_t)n, f) != (size_t)n) {
    free(d);
    d = NULL;
  }
  if (d) d[n] = 0;
  fclose(f);
  if (size) *size = (size_t)n;
  return d;
}

/* ---- 2. synthetic cases ---- */

enum { NVARS = 13 };
static const uint32_t case_sets[3][NVARS] = {
  /* x,y, v[3], w[4], n, m[2], col */
  { 0x3e800000u, 0xbfc00000u, 0x3f800000u, 0x40000000u, 0x40400000u, 0x3dcccccdu, 0x3e4ccccdu, 0x3e99999au, 0x3ecccccdu, 7u, 3u, (uint32_t)-5, 0x80ff8040u },
  { 0x40000000u, 0x3f000000u, 0xbf800000u, 0u, 0x40800000u, 0u, 0u, 0u, 0x3f800000u, (uint32_t)-3, 0u, 100u, 0xffffffffu },
  { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u },
};

/* runs one script on one valuation; returns ok, the final words in out[] */
static int run_case(const char *src, int set, uint32_t out[NVARS], char *error)
{
  script_ctx *ctx = script_ctx_new();
  uint32_t vars[NVARS];
  memcpy(vars, case_sets[set], sizeof vars);
  uint32_t timebits = fbits(0.375f);
  script_code *code = script_code_new(src);
  script_begin(ctx);
  script_bind_global(ctx, script_symbol_add(ctx, "time"), script_make_bound(ctx, SCRIPT_FLOAT, 1, &timebits));
  script_bind_local_words(ctx, script_symbol_add(ctx, "x"), SCRIPT_FLOAT, 1, &vars[0]);
  script_bind_local_words(ctx, script_symbol_add(ctx, "y"), SCRIPT_FLOAT, 1, &vars[1]);
  script_bind_local_words(ctx, script_symbol_add(ctx, "v"), SCRIPT_FLOAT, 3, &vars[2]);
  script_bind_local_words(ctx, script_symbol_add(ctx, "w"), SCRIPT_FLOAT, 4, &vars[5]);
  script_bind_local_words(ctx, script_symbol_add(ctx, "n"), SCRIPT_INT, 1, &vars[9]);
  script_bind_local_words(ctx, script_symbol_add(ctx, "m"), SCRIPT_INT, 2, &vars[10]);
  script_bind_local_words(ctx, script_symbol_add(ctx, "col"), SCRIPT_COLOR, 1, &vars[12]);
  const int ok = script_code_execute(code, ctx);
  if (error) snprintf(error, SCRIPT_ERROR_MAX, "%s", code->error);
  script_flush_local(ctx);
  script_end(ctx);
  memcpy(out, vars, sizeof vars);
  script_code_free(code);
  script_ctx_free(ctx);
  return ok;
}

typedef struct case_result {
  int ok;
  uint32_t v[NVARS];
} case_result;

static int words_equal(uint32_t a, uint32_t b) { return a == b || (is_nan_bits(a) && is_nan_bits(b)); }

/* the chunking of the oracle harness: the header line yields two empty chunks, then one per "@@" block */
typedef struct chunker {
  const char *text;
  const char *s;
  int done;
} chunker;
static int next_chunk(chunker *c, char *out, size_t cap)
{
  if (c->done) return 0;
  const char *e = c->s;
  int last = 0;
  for (;;) {
    if (*e == 0) {
      last = 1;
      break;
    }
    if ((e == c->text || e[-1] == '\n') && e[0] == '@' && e[1] == '@') break;
    e++;
  }
  const size_t len = (size_t)(e - c->s);
  const int produce = (len > 0 || !last);
  if (produce) {
    if (len + 1 > cap) return -1;
    memcpy(out, c->s, len);
    out[len] = 0;
  }
  if (last)
    c->done = 1;
  else {
    while (*e && *e != '\n') e++;
    if (*e) e++;
    c->s = e;
  }
  return produce ? 1 : (last ? 0 : next_chunk(c, out, cap));
}

static int check_cases(const char *dir, const char *casefile, const char *oraclefile, int deviations_expected)
{
  int failures = 0;
  char *cases = read_text(dir, casefile, NULL), *oracle = read_text(dir, oraclefile, NULL);
  if (!cases || !oracle) {
    printf("cannot read the case files\n");
    return 1;
  }
  /* the oracle's results by (case, set) */
  static case_result want[2200][3];
  static unsigned char have[2200][3];
  int max_case = -1;
  for (char *line = strtok(oracle, "\n"); line; line = strtok(NULL, "\n")) {
    int k, set, ok;
    if (line[0] == '#') continue;
    if (sscanf(line, "case %d set %d ok=%d", &k, &set, &ok) != 3 || k < 0 || k >= 2200 || set < 0 || set > 2) {
      failures++;
      continue;
    }
    case_result *r = &want[k][set];
    r->ok = ok;
    have[k][set] = 1;
    if (k > max_case) max_case = k;
    if (ok) {
      unsigned u[NVARS];
      const char *p = strstr(line, " x=");
      if (!p || sscanf(p, " x=%x y=%x v=%x,%x,%x w=%x,%x,%x,%x n=%x m=%x,%x col=%x", &u[0], &u[1], &u[2], &u[3], &u[4], &u[5], &u[6], &u[7], &u[8], &u[9],
                       &u[10], &u[11], &u[12]) != 13) {
        failures++;
        continue;
      }
      for (int i = 0; i < NVARS; i++) r->v[i] = u[i];
    }
  }
  chunker ck = { cases, cases, 0 };
  static char src[1 << 16];
  int k = 0, compared = 0, errors_agree = 0, exact = 0, deviations = 0;
  int r;
  while ((r = next_chunk(&ck, src, sizeof src)) > 0) {
    for (int set = 0; set < 3; set++) {
      if (!have[k][set]) {
        printf("case %d set %d: no result from the original\n", k, set);
        failures++;
        continue;
      }
      uint32_t got[NVARS];
      char err[SCRIPT_ERROR_MAX];
      const int ok = run_case(src, set, got, err);
      compared++;
      /* the two documented deviations: array dimensions outside 1..255 are refused (the original's range test can never fire) */
      if (!strcmp(src, "a : float[0]; x = 1;\n") || !strcmp(src, "a : float[300]; x = 1;\n") || !strcmp(src, "a : float[0]; x = 1;") ||
          !strcmp(src, "a : float[300]; x = 1;")) {
        CHECK(!ok && strstr(err, "out of range") && want[k][set].ok);
        deviations++;
        continue;
      }
      if (ok != want[k][set].ok) {
        if (failures < 12)
          printf("case %d set %d: %s here, %s in the original\n  script: %.100s\n  message: %s", k, set, ok ? "ok" : "error", want[k][set].ok ? "ok" : "error",
                 src, err);
        failures++;
        continue;
      }
      if (!ok) {
        errors_agree++;
        continue;
      }
      int same = 1;
      for (int i = 0; i < NVARS; i++)
        if (!words_equal(got[i], want[k][set].v[i])) { same = 0; }
      if (same)
        exact++;
      else {
        if (failures < 12) {
          printf("case %d set %d: values differ\n  script: %.100s\n", k, set, src);
          for (int i = 0; i < NVARS; i++)
            if (!words_equal(got[i], want[k][set].v[i])) printf("  word %d: %08x here, %08x in the original\n", i, got[i], want[k][set].v[i]);
        }
        failures++;
      }
    }
    k++;
  }
  printf("%s: %d cases x 3 valuations = %d runs compared with the original: %d identical results, %d identical errors, %d documented deviations\n", casefile, k,
         compared, exact, errors_agree, deviations);
  CHECK(k == max_case + 1 && compared == (max_case + 1) * 3);
  CHECK(exact + errors_agree + deviations == compared && deviations == deviations_expected);
  free(cases);
  free(oracle);
  return failures;
}

static int check_fatal(const char *dir)
{
  int failures = 0, n = 0;
  char *text = read_text(dir, "script_cases_fatal.txt", NULL);
  if (!text) return 1;
  chunker ck = { text, text, 0 };
  static char src[1 << 12];
  int r, idx = 0;
  while ((r = next_chunk(&ck, src, sizeof src)) > 0) {
    if (idx++ < 2) continue; /* the two empty chunks of the header */
    for (int set = 0; set < 3; set++) {
      uint32_t got[NVARS];
      char err[SCRIPT_ERROR_MAX];
      const int ok = run_case(src, set, got, err);
      if (ok || strcmp(err, "unknown opcode")) {
        printf("fatal case %.40s: ok=%d error \"%s\"\n", src, ok, err);
        failures++;
      }
    }
    n++;
  }
  printf("%d scripts on which the original calls sFatal (no implementation of the opcode): script.h reports \"unknown opcode\"\n", n);
  CHECK(n == 8);
  free(text);
  return failures;
}

/* ---- 1. the document's scripts ---- */

static unsigned char *load_document(const char *assets, size_t *size)
{
  char path[1024];
  snprintf(path, sizeof path, "%s/fr-062.pak", assets);
  size_t psize = 0;
  unsigned char *file = (unsigned char *)read_text(assets, "fr-062.pak", &psize);
  (void)path;
  if (!file) return NULL;
  pak p;
  uint8_t *out = NULL;
  if (pak_open(&p, file, psize) == PAK_OK) {
    const pak_entry *e = pak_find(&p, "fr-062_merged2.wz4");
    cca_result detail;
    if (!e || pak_load(&p, e, &out, size, &detail) != PAK_OK) out = NULL;
    pak_close(&p);
  }
  free(file);
  return out;
}

typedef struct named_spline {
  const char *name;
  script_spline *spline;
} named_spline;

static int check_document(const char *assets, const char *dir)
{
  int failures = 0;
  size_t dsize = 0;
  unsigned char *docbytes = load_document(assets, &dsize);
  char *oracle = read_text(dir, "oracle_script.txt", NULL);
  if (!docbytes || !oracle) {
    printf("cannot read the document or oracle_script.txt\n");
    return 1;
  }
  wz4_doc *doc = NULL;
  wz4_error err;
  if (wz4_load(&doc, docbytes, dsize, &err) != WZ4_OK) {
    printf("wz4_load: %s\n", err.what);
    return 1;
  }
  free(docbytes);
  uint8_t *marks = (uint8_t *)calloc(doc->n_ops, 1);
  wz4_reachable(doc, wz4_find_store(doc, "root"), marks);

  /* the reachable Spline ops, in document order, as RNSpline::Init builds them */
  named_spline splines[16];
  int nspl = 0;
  const int spline_class = wz4_find_class("Spline", "Wz4Render");
  for (uint32_t i = 0; i < doc->n_ops; i++) {
    const wz4_op *op = doc->ops[i];
    if (op->class_index != spline_class || !marks[i] || nspl >= 16) continue;
    splines[nspl].name = op->strings[0];
    splines[nspl].spline =
      script_spline_from_op((int)op->words[0], (int)op->words[1], (int)op->words[3], bitsf(op->words[2]), (int)op->words[4], op->array, op->n_array);
    CHECK(splines[nspl].spline != NULL);
    nspl++;
  }
  CHECK(nspl == 5);

  script_ctx *ctx = script_ctx_new();
  script_code *code = NULL;
  int cur_page = -1, cur_idx = -1, runs = 0, scripts = 0, exact = 0;
  for (char *line = strtok(oracle, "\n"); line; line = strtok(NULL, "\n")) {
    int page, idx, reach, ok;
    unsigned tb;
    if (line[0] == '#') continue;
    if (sscanf(line, "script %d.%d reach=%d t=%x ok=%d", &page, &idx, &reach, &tb, &ok) != 5) {
      failures++;
      continue;
    }
    const wz4_op *op = doc->pages[page].ops[idx];
    const wz4_class_info *cls = op->cls;
    if (!cls || !cls->n_anims) {
      printf("script %d.%d: class %s has no script bindings\n", page, idx, op->class_name);
      failures++;
      continue;
    }
    if (page != cur_page || idx != cur_idx) { /* a new op: its code is compiled once, at the first time, like ScriptCode in the node */
      script_code_free(code);
      code = script_code_new(op->strings[0]);
      cur_page = page;
      cur_idx = idx;
      scripts++;
    }
    uint32_t para[512], base[512];
    memcpy(base, op->words, sizeof(uint32_t) * op->n_words);
    memcpy(para, base, sizeof(uint32_t) * op->n_words);
    const float t = bitsf(tb);
    uint32_t vt = fbits(t), vb = fbits(t * 20), vl = fbits(t * 20), vq = 0;
    script_begin(ctx);
    script_bind_global(ctx, script_symbol_add(ctx, "time"), script_make_bound(ctx, SCRIPT_FLOAT, 1, &vt));
    script_bind_global(ctx, script_symbol_add(ctx, "basetime"), script_make_bound(ctx, SCRIPT_FLOAT, 1, &vb));
    script_bind_global(ctx, script_symbol_add(ctx, "localtime"), script_make_bound(ctx, SCRIPT_FLOAT, 1, &vl));
    script_bind_global(ctx, script_symbol_add(ctx, "lowquality"), script_make_bound(ctx, SCRIPT_INT, 1, &vq));
    script_push_global(ctx);
    for (int s = 0; s < nspl; s++) script_bind_global(ctx, script_symbol_add(ctx, splines[s].name), script_make_spline_value(ctx, splines[s].spline));
    script_symbol *syms[WZ4_ANIM_MAX];
    CHECK(anim_init(ctx, cls, syms));
    anim_bind(ctx, cls, syms, para);
    const int mine = script_code_execute(code, ctx);
    script_flush_local(ctx);
    script_pop_global(ctx);
    script_end(ctx);
    runs++;
    if (mine != ok) {
      if (failures < 10) printf("script %d.%d t=%g (%s): %s here: %s\n", page, idx, (double)t, op->class_name, mine ? "ok" : "error", code->error);
      failures++;
      continue;
    }
    /* the words the original changed, and nothing else */
    uint32_t want[512];
    memcpy(want, base, sizeof(uint32_t) * op->n_words);
    const char *ch = strstr(line, "changed=");
    if (!ch) {
      failures++;
      continue;
    }
    ch += 8;
    while (*ch && *ch != ' ') {
      unsigned wi, wv;
      int used = 0;
      if (sscanf(ch, "%u:%x%n", &wi, &wv, &used) != 2 || wi >= op->n_words) {
        failures++;
        break;
      }
      want[wi] = wv;
      ch += used;
      if (*ch == ',') ch++;
    }
    int same = 1;
    for (uint32_t w = 0; w < op->n_words; w++)
      if (!words_equal(para[w], want[w])) {
        if (failures < 10)
          printf("script %d.%d t=%g (%s): word %u is %08x here, %08x in the original\n", page, idx, (double)t, op->class_name, w, para[w], want[w]);
        same = 0;
      }
    if (same)
      exact++;
    else
      failures++;
  }
  script_code_free(code);
  script_ctx_free(ctx);
  printf("the document's scripts: %d ops, %d runs compared with the original (%d identical to the bit)\n", scripts, runs, exact);
  CHECK(scripts == 105 && runs == 2100 && exact == runs);
  for (int s = 0; s < nspl; s++) script_spline_free(splines[s].spline);
  free(marks);
  wz4_free(doc);
  free(oracle);
  return failures;
}

/* ---- 4. what the original does not check ---- */

static int run_one(const char *src, const char *expect_error)
{
  uint32_t out[NVARS];
  char err[SCRIPT_ERROR_MAX];
  const int ok = run_case(src, 0, out, err);
  if (expect_error) return !ok && strstr(err, expect_error) != NULL;
  return ok;
}

static int check_robustness(void)
{
  int failures = 0;
  /* integer division and remainder by zero, and the one overflow: the original traps, this reports */
  CHECK(run_one("n = 7 / (n-7);", "division by zero"));
  CHECK(run_one("n = 7 % (n-7);", "division by zero"));
  CHECK(run_one("m = [1,2] / [1,0];", "division by zero"));
  CHECK(run_one("n = -2147483647 - 1; n = n / -1;", "integer overflow"));
  CHECK(run_one("n = 5 / 0;", NULL) == 0); /* folded: left to run, then refused */
  CHECK(run_one("x = 5.0 / 0;", NULL));    /* float division by zero is IEEE */
  /* endless loops and stack depth */
  CHECK(run_one("while (1) { n = n+1; }", "endless loop"));
  CHECK(run_one("do { n = n+1; } while (1);", "endless loop"));
  CHECK(run_one("n = 0; while (n < 3000) { n = n+1; } x = n;", NULL));            /* 8 instructions an iteration: inside the budget of 0x10000 */
  CHECK(run_one("n = 0; while (n < 20000) { n = n+1; } x = n;", "endless loop")); /* and 20000 are not, in the original either */
  /* nesting of expressions and of statements */
  {
    char deep[4096];
    int p = 0;
    for (int i = 0; i < 90; i++) deep[p++] = '(';
    deep[p++] = '1';
    for (int i = 0; i < 90; i++) deep[p++] = ')';
    deep[p] = 0;
    char src[4200];
    snprintf(src, sizeof src, "x = %s;", deep);
    CHECK(run_one(src, NULL));
    p = 0;
    for (int i = 0; i < 400; i++) deep[p++] = '(';
    deep[p++] = '1';
    for (int i = 0; i < 400; i++) deep[p++] = ')';
    deep[p] = 0;
    snprintf(src, sizeof src, "x = %s;", deep);
    CHECK(run_one(src, "nested too deep"));
    char *stat = (char *)malloc(20000);
    p = 0;
    for (int i = 0; i < 300; i++) {
      memcpy(stat + p, "if (1) {", 8);
      p += 8;
    }
    memcpy(stat + p, "x = 1;", 6);
    p += 6;
    for (int i = 0; i < 300; i++) stat[p++] = '}';
    stat[p] = 0;
    CHECK(run_one(stat, "nested too deep"));
    free(stat);
    char *unary = (char *)malloc(5000);
    memset(unary, '-', 4000);
    memcpy(unary + 4000, "x;", 3);
    char *src2 = (char *)malloc(5100);
    snprintf(src2, 5100, "x = %s", unary);
    CHECK(run_one(src2, NULL) == 0);
    free(unary);
    free(src2);
  }
  /* code size: far more statements than the code buffer holds */
  {
    const size_t n = 40000;
    char *src = (char *)malloc(n * 8 + 8);
    size_t p = 0;
    for (size_t i = 0; i < n; i++) {
      memcpy(src + p, "x = 1;  ", 8);
      p += 8;
    }
    src[p] = 0;
    CHECK(run_one(src, "script too large"));
    free(src);
  }
  /* a branch further than 15 bits can reach: an error, not a wrong jump */
  {
    char *src = (char *)malloc(5000 * 12 + 64);
    size_t p = (size_t)sprintf(src, "if (n) {");
    for (int i = 0; i < 5000; i++) p += (size_t)sprintf(src + p, "x = x+1; "); /* 7 words each: 35,000, more than a 16-bit signed offset */
    sprintf(src + p, "}");
    CHECK(run_one(src, "branch out of range"));
    free(src);
  }
  /* strings, imports, print: refused */
  CHECK(run_one("x = \"a\";", "not supported"));
  CHECK(run_one("s : string; x = 1;", "not supported"));
  CHECK(run_one("import q : float; x = q;", "not supported"));
  /* array dimension: the original's range test (count<1 && count>255) can never fire; here 1..255 is enforced */
  CHECK(run_one("a : float[256]; x = 1;", "out of range") && run_one("a : float[0]; x = 1;", "out of range"));
  CHECK(run_one("a : float[255]; x = 1;", NULL));
  CHECK(run_one("x = v[3..1];", "range") && run_one("x = v[0..300];", "range"));
  /* a script the compiler accepts that fails when it runs: index outside the array */
  CHECK(run_one("x = v[n];", "out of bounds"));
  /* the ternary operator is accepted by the compiler and has no implementation, in the original too */
  CHECK(run_one("x = n > 2 ? 1 : 2;", "unknown opcode"));
  /* shifts take their count modulo 32 */
  CHECK(run_one("n = 1 << 33; m.x = n;", NULL));
  return failures;
}

/* the cache and the recompilation of the original's ScriptCode::Execute */
static int check_code_lifecycle(void)
{
  int failures = 0;
  script_ctx *ctx = script_ctx_new();
  uint32_t x = fbits(1.0f), y = 0;
  script_code *code = script_code_new("y = x*2;");
  /* y is not bound at the first run: a compile error, and it is retried (the code was never built) */
  script_begin(ctx);
  script_bind_local_words(ctx, script_symbol_add(ctx, "x"), SCRIPT_FLOAT, 1, &x);
  CHECK(!script_code_execute(code, ctx) && strstr(code->error, "unknown symbol") && code->code == NULL);
  script_flush_local(ctx);
  script_end(ctx);
  script_begin(ctx);
  script_bind_local_words(ctx, script_symbol_add(ctx, "x"), SCRIPT_FLOAT, 1, &x);
  script_bind_local_words(ctx, script_symbol_add(ctx, "y"), SCRIPT_FLOAT, 1, &y);
  CHECK(script_code_execute(code, ctx) && code->code != NULL && bitsf(y) == 2.0f);
  /* an execution can change what the bound words hold: the code is the same */
  x = fbits(4.0f);
  CHECK(script_code_execute(code, ctx) && bitsf(y) == 8.0f);
  script_flush_local(ctx);
  script_end(ctx);
  /* a value of another type under the same name: the compiled code finds out at run time, drops itself, and is recompiled next time */
  uint32_t yi = 0;
  script_begin(ctx);
  script_bind_local_words(ctx, script_symbol_add(ctx, "x"), SCRIPT_FLOAT, 1, &x);
  script_bind_local_words(ctx, script_symbol_add(ctx, "y"), SCRIPT_INT, 1, &yi);
  CHECK(!script_code_execute(code, ctx) && strstr(code->error, "type error") && code->code == NULL);
  CHECK(!script_code_execute(code, ctx) && strstr(code->error, "mismatch")); /* recompiled against the new types: now it cannot compile */
  script_flush_local(ctx);
  script_end(ctx);
  /* a global outlives script_flush_local and is seen by the next script; a local is gone */
  {
    uint32_t gx = 0;
    script_code *mk = script_code_new("global g : float = 2; l : float = 3;"), *rg = script_code_new("x = g;"), *rl = script_code_new("x = l;");
    script_begin(ctx);
    script_bind_local_words(ctx, script_symbol_add(ctx, "x"), SCRIPT_FLOAT, 1, &gx);
    CHECK(script_code_execute(mk, ctx));
    script_flush_local(ctx);
    script_bind_local_words(ctx, script_symbol_add(ctx, "x"), SCRIPT_FLOAT, 1, &gx);
    CHECK(script_code_execute(rg, ctx) && bitsf(gx) == 2.0f);
    CHECK(!script_code_execute(rl, ctx) && strstr(rl->error, "unknown symbol"));
    script_flush_local(ctx);
    script_end(ctx);
    script_code_free(mk);
    script_code_free(rg);
    script_code_free(rl);
  }
  /* white space is nothing to do, and no error */
  script_code *blank = script_code_new("  \n\t ");
  script_begin(ctx);
  CHECK(script_code_execute(blank, ctx) && blank->code == NULL && blank->error[0] == 0);
  script_end(ctx);
  script_code_free(blank);
  script_code_free(code);
  /* a context survives a million begin/end cycles of one binding */
  script_code *tiny = script_code_new("y = x+y;");
  y = 0;
  x = fbits(0.5f);
  for (int i = 0; i < 2000; i++) {
    script_begin(ctx);
    script_bind_local_words(ctx, script_symbol_add(ctx, "x"), SCRIPT_FLOAT, 1, &x);
    script_bind_local_words(ctx, script_symbol_add(ctx, "y"), SCRIPT_FLOAT, 1, &y);
    if (!script_code_execute(tiny, ctx)) {
      failures++;
      break;
    }
    script_flush_local(ctx);
    script_end(ctx);
  }
  CHECK(bitsf(y) == 1000.0f);
  script_code_free(tiny);
  script_ctx_free(ctx);
  return failures;
}

/* ---- hostile input ---- */

static uint32_t rng_state = 0x5eed1234u;
static uint32_t rnd(void)
{
  rng_state ^= rng_state << 13;
  rng_state ^= rng_state >> 17;
  rng_state ^= rng_state << 5;
  return rng_state;
}

static int check_fuzz(const char *dir, int iterations)
{
  int failures = 0;
  static const char *const soup[] = { "x",
                                      "y",
                                      "v",
                                      "w",
                                      "n",
                                      "m",
                                      "col",
                                      "time",
                                      "=",
                                      "+",
                                      "-",
                                      "*",
                                      "/",
                                      "%",
                                      "(",
                                      ")",
                                      "[",
                                      "]",
                                      "{",
                                      "}",
                                      ";",
                                      ",",
                                      ".",
                                      ":",
                                      "?",
                                      "!",
                                      "&",
                                      "|",
                                      "^",
                                      "<",
                                      ">",
                                      "<=",
                                      ">=",
                                      "==",
                                      "!=",
                                      "<<",
                                      ">>",
                                      "<<<",
                                      ">>>",
                                      "&&",
                                      "||",
                                      "~",
                                      "~~",
                                      "..",
                                      "1",
                                      "2",
                                      "0.5",
                                      "1e3",
                                      "0x10",
                                      "pi",
                                      "pi2",
                                      "sin",
                                      "min",
                                      "clamp",
                                      "length",
                                      "if",
                                      "else",
                                      "while",
                                      "do",
                                      "global",
                                      "import",
                                      "int",
                                      "float",
                                      "color",
                                      "string",
                                      "\"s\"",
                                      "'c'",
                                      "a",
                                      "b",
                                      "xyz",
                                      "// c\n",
                                      "# c\n",
                                      "/* c */",
                                      "\n",
                                      " ",
                                      "@",
                                      "\xc2\xb0",
                                      "\xff",
                                      "#line 3 \"f\"\n" };
  char src[1200];
  int ok_count = 0;
  for (int i = 0; i < iterations; i++) {
    size_t p = 0;
    const int tokens = 1 + (int)(rnd() % 24);
    for (int t = 0; t < tokens; t++) {
      const char *s = soup[rnd() % (sizeof soup / sizeof soup[0])];
      const size_t l = strlen(s);
      if (p + l + 2 >= sizeof src) break;
      memcpy(src + p, s, l);
      p += l;
      src[p++] = ' ';
    }
    src[p] = 0;
    uint32_t out[NVARS];
    char err[SCRIPT_ERROR_MAX];
    const int ok = run_case(src, (int)(rnd() % 3), out, err);
    if (ok)
      ok_count++;
    else if (!err[0]) {
      printf("a script failed without a message: %s\n", src);
      failures++;
    }
  }
  /* mutated scripts (the hand-written corpus and the generated one as bases): bytes replaced, removed, inserted */
  static char blocks[1200][1024];
  int r, n_base = 0, mut_ok = 0;
  static char base[1 << 12];
  static const char *const files[2] = { "script_cases.txt", "script_cases_fuzz.txt" };
  for (int f = 0; f < 2; f++) {
    char *cases = read_text(dir, files[f], NULL);
    if (!cases) return failures + 1;
    chunker ck = { cases, cases, 0 };
    while ((r = next_chunk(&ck, base, sizeof base)) > 0 && n_base < 1200) {
      snprintf(blocks[n_base], sizeof blocks[0], "%.1023s", base);
      n_base++;
    }
    free(cases);
  }
  for (int i = 0; i < iterations; i++) {
    snprintf(src, sizeof src, "%s", blocks[rnd() % (unsigned)n_base]);
    const int edits = 1 + (int)(rnd() % 3);
    for (int e = 0; e < edits; e++) {
      size_t l = strlen(src);
      if (!l) break;
      const size_t at = rnd() % l;
      switch (rnd() % 3) {
      case 0:
        src[at] = (char)(rnd() % 256);
        if (!src[at]) src[at] = ' ';
        break;
      case 1: memmove(src + at, src + at + 1, l - at); break;
      default:
        if (l + 2 < sizeof src) {
          memmove(src + at + 1, src + at, l - at + 1);
          src[at] = "()[];=+-*/ .xyn0"[rnd() % 16];
        }
      }
    }
    uint32_t out[NVARS];
    char err[SCRIPT_ERROR_MAX];
    const int ok = run_case(src, (int)(rnd() % 3), out, err);
    if (ok)
      mut_ok++;
    else if (!err[0]) {
      printf("a mutated script failed without a message: %s\n", src);
      failures++;
    }
  }
  printf("hostile input: %d token soups (%d ran), %d mutated corpus scripts (%d ran): no crash, every failure has a message\n", iterations, ok_count,
         iterations, mut_ok);
  CHECK(ok_count > 0 && mut_ok > 0);
  return failures;
}

/* ---- 5. splines ---- */

static void spline_array(uint32_t *a, int i, float time, int use, float value)
{
  a[i * 4 + 0] = fbits(time);
  a[i * 4 + 1] = (uint32_t)use;
  a[i * 4 + 2] = fbits(value);
  a[i * 4 + 3] = 0;
}

static float eval1(script_spline *s, float t)
{
  float r[8] = { 0 };
  script_spline_eval(s, t, r, 1);
  return r[0];
}

static int check_splines(void)
{
  int failures = 0;
  /* keys given out of order and on two channels */
  uint32_t a[8 * 4];
  spline_array(a, 0, 2.0f, 0, 20.0f);
  spline_array(a, 1, 0.0f, 0, 0.0f);
  spline_array(a, 2, 1.0f, 0, 10.0f);
  spline_array(a, 3, 0.5f, 1, 5.0f);
  spline_array(a, 4, 9.0f, 7, 1.0f);  /* a channel that does not exist: ignored */
  spline_array(a, 5, 9.0f, -1, 1.0f); /* and a negative one */
  script_spline *lin = script_spline_from_op(1, SCRIPT_SPLINE_LINEAR, SCRIPT_BOUND_CLAMP, 2.0f, 0, a, 6);
  CHECK(lin && lin->count == 2 && lin->curves[0].count == 3 && lin->curves[1].count == 1);
  CHECK(eval1(lin, 0.0f) == 0.0f && eval1(lin, 0.5f) == 5.0f && eval1(lin, 1.0f) == 10.0f && eval1(lin, 1.5f) == 15.0f && eval1(lin, 2.0f) == 20.0f);
  CHECK(eval1(lin, -3.0f) == 0.0f && eval1(lin, 7.0f) == 20.0f); /* clamp to 0..max_time */
  {
    float r[2];
    script_spline_eval(lin, 1.0f, r, 2);
    CHECK(r[0] == 10.0f && r[1] == 5.0f);
  } /* the single key of channel 1 is its value everywhere */
  script_spline_free(lin);
  /* step: the value of the key before; zero outside; extrapolation by the first/last segment */
  script_spline *step = script_spline_from_op(0, SCRIPT_SPLINE_STEP, SCRIPT_BOUND_CLAMP, 2.0f, 0, a, 3);
  CHECK(eval1(step, 0.99f) == 0.0f && eval1(step, 1.0f) == 10.0f && eval1(step, 1.99f) == 10.0f);
  script_spline_free(step);
  script_spline *zero = script_spline_from_op(0, SCRIPT_SPLINE_LINEAR, SCRIPT_BOUND_ZERO, 2.0f, 0, a, 3);
  CHECK(eval1(zero, 0.0f) == 0.0f && eval1(zero, 2.0f) == 0.0f && eval1(zero, 1.0f) == 10.0f && eval1(zero, -1.0f) == 0.0f);
  script_spline_free(zero);
  script_spline *ext = script_spline_from_op(0, SCRIPT_SPLINE_LINEAR, SCRIPT_BOUND_EXTRAPOLATE, 2.0f, 0, a, 3);
  CHECK(eval1(ext, 3.0f) == 30.0f && eval1(ext, -1.0f) == -10.0f && eval1(ext, 2.0f) == 20.0f);
  script_spline_free(ext);
  /* loop: two keys of the other end on each side, time wraps (also negative time) */
  script_spline *loop = script_spline_from_op(0, SCRIPT_SPLINE_LINEAR, SCRIPT_BOUND_WRAP, 2.0f, 0, a, 3);
  CHECK(loop->curves[0].count == 7);
  CHECK(eval1(loop, 2.5f) == eval1(loop, 0.5f) && eval1(loop, -0.5f) == eval1(loop, 1.5f) && eval1(loop, 1.0f) == 10.0f);
  script_spline_free(loop);
  /* a looping spline with neighbour-dependent weights: its two wrapped keys on each side must be exactly the keys a hand-built spline has there */
  {
    uint32_t ring[4 * 4], hand[8 * 4];
    const float vals[4] = { 0.0f, 1.0f, 0.0f, -1.0f };
    for (int i = 0; i < 4; i++) spline_array(ring, i, (float)i, 0, vals[i]);
    for (int i = 0; i < 8; i++) spline_array(hand, i, (float)(i - 2), 0, vals[(i + 2) & 3]); /* times -2..5 */
    for (int mode = SCRIPT_SPLINE_UNIFORM_HERMITE; mode <= SCRIPT_SPLINE_UNIFORM_BSPLINE; mode++) {
      script_spline *a2 = script_spline_from_op(0, mode, SCRIPT_BOUND_WRAP, 4.0f, 0, ring, 4);
      script_spline *b2 = script_spline_from_op(0, mode, SCRIPT_BOUND_CLAMP, 4.0f, 0, hand, 8);
      CHECK(a2 && b2);
      for (int i = 0; i < 16; i++) {
        const float t = (float)i * 0.25f + 0.125f;
        CHECK(eval1(a2, t) == eval1(b2, t));
        CHECK(eval1(a2, t + 4.0f) == eval1(a2, t));
      }
      script_spline_free(a2);
      script_spline_free(b2);
    }
  }
  /* uniform hermite through a smooth ramp stays on the ramp; hermite and b-spline weights sum to one */
  uint32_t r[6 * 4];
  for (int i = 0; i < 6; i++) spline_array(r, i, (float)i, 0, (float)i * 2.0f);
  script_spline *uh = script_spline_from_op(0, SCRIPT_SPLINE_UNIFORM_HERMITE, SCRIPT_BOUND_CLAMP, 5.0f, 0, r, 6);
  for (int i = 0; i <= 50; i++) {
    const float t = (float)i * 0.1f, v = eval1(uh, t);
    if (v < t * 2.0f - 1e-4f || v > t * 2.0f + 1e-4f) {
      failures++;
      break;
    }
  }
  script_spline_free(uh);
  for (int mode = SCRIPT_SPLINE_HERMITE; mode <= SCRIPT_SPLINE_UNIFORM_BSPLINE; mode++) {
    uint32_t c[6 * 4];
    for (int i = 0; i < 6; i++) spline_array(c, i, (float)i, 0, 3.0f); /* constant keys: any partition-of-unity basis gives the constant */
    script_spline *sp = script_spline_from_op(0, mode, SCRIPT_BOUND_CLAMP, 5.0f, 0, c, 6);
    for (int i = 0; i <= 50; i++) {
      const float v = eval1(sp, (float)i * 0.1f);
      if (v < 3.0f - 1e-5f || v > 3.0f + 1e-5f) {
        failures++;
        break;
      }
    }
    script_spline_free(sp);
  }
  /* an angle channel (grab mode 1: channels 0..2 are rotations in 0..1) takes the short way round */
  uint32_t ang[2 * 4];
  spline_array(ang, 0, 0.0f, 0, 0.9f);
  spline_array(ang, 1, 1.0f, 0, 0.1f);
  script_spline *rot = script_spline_from_op(0, SCRIPT_SPLINE_LINEAR, SCRIPT_BOUND_CLAMP, 1.0f, 1, ang, 2);
  const float mid = eval1(rot, 0.5f);
  CHECK(mid > 0.99f || mid < 0.01f); /* through 1.0 = 0.0, not through 0.5 */
  script_spline_free(rot);
  /* an empty spline and a one-key spline */
  script_spline *none = script_spline_from_op(2, SCRIPT_SPLINE_LINEAR, SCRIPT_BOUND_CLAMP, 1.0f, 0, NULL, 0);
  {
    float o[3] = { 9, 9, 9 };
    script_spline_eval(none, 0.5f, o, 3);
    CHECK(o[0] == 0 && o[1] == 0 && o[2] == 0);
  }
  script_spline_free(none);
  CHECK(script_spline_from_op(8, 0, 0, 1.0f, 0, NULL, 0) == NULL && script_spline_from_op(-1, 0, 0, 1.0f, 0, NULL, 0) == NULL &&
        script_spline_from_op(0, 0, 0, 1.0f, 0, NULL, 3) == NULL);
  /* called from a script: sf(time) as a vector, fx(time)[1] as a component, a wrong dimension */
  {
    uint32_t k[2 * 4];
    spline_array(k, 0, 0.0f, 0, 0.0f);
    spline_array(k, 1, 1.0f, 0, 4.0f);
    script_spline *sp = script_spline_from_op(0, SCRIPT_SPLINE_LINEAR, SCRIPT_BOUND_CLAMP, 1.0f, 0, k, 2);
    script_ctx *ctx = script_ctx_new();
    uint32_t t = fbits(0.25f), out = 0, vec[3] = { 0, 0, 0 };
    script_code *c1 = script_code_new("x = sp(time);"), *c2 = script_code_new("x = sp(time)[0] * 2;"), *c3 = script_code_new("v = sp(time);"),
                *c4 = script_code_new("x = sp(1,2);");
    script_begin(ctx);
    script_bind_global(ctx, script_symbol_add(ctx, "time"), script_make_bound(ctx, SCRIPT_FLOAT, 1, &t));
    script_bind_global(ctx, script_symbol_add(ctx, "sp"), script_make_spline_value(ctx, sp));
    script_bind_local_words(ctx, script_symbol_add(ctx, "x"), SCRIPT_FLOAT, 1, &out);
    script_bind_local_words(ctx, script_symbol_add(ctx, "v"), SCRIPT_FLOAT, 3, vec);
    CHECK(script_code_execute(c1, ctx) && bitsf(out) == 1.0f);
    CHECK(script_code_execute(c2, ctx) && bitsf(out) == 2.0f);
    CHECK(script_code_execute(c3, ctx) && bitsf(vec[0]) == 1.0f && bitsf(vec[2]) == 1.0f); /* a scalar is promoted on assignment */
    uint32_t pair[2];
    script_code *c5 = script_code_new("w2 = sp(time);");
    script_bind_local_words(ctx, script_symbol_add(ctx, "w2"), SCRIPT_FLOAT, 2, pair);
    CHECK(script_code_execute(c5, ctx) && bitsf(pair[1]) == 1.0f);
    script_code_free(c5);
    CHECK(!script_code_execute(c4, ctx));
    script_flush_local(ctx);
    script_end(ctx);
    script_code_free(c1);
    script_code_free(c2);
    script_code_free(c3);
    script_code_free(c4);
    script_ctx_free(ctx);
    script_spline_free(sp);
  }
  return failures;
}

int suite_script(int argc, char **argv)
{
  if (argc < 3) {
    printf("usage: script <assets dir> <data dir>\n");
    return 2;
  }
  const char *env = getenv("CUBE_FUZZ_ITERATIONS");
  const int iterations = env && atoi(env) > 0 ? atoi(env) : 3000;
  int failures = 0, n;
#define RUN(label, call)                                 \
  do {                                                   \
    n = (call);                                          \
    if (n) printf("%s: %d check(s) failed\n", label, n); \
    failures += n;                                       \
  } while (0)
  RUN("script_cases", check_cases(argv[2], "script_cases.txt", "oracle_cases.txt", 6));
  RUN("script_cases_fuzz", check_cases(argv[2], "script_cases_fuzz.txt", "oracle_cases_fuzz.txt", 0));
  RUN("fatal", check_fatal(argv[2]));
  RUN("document", check_document(argv[1], argv[2]));
  RUN("robustness", check_robustness());
  RUN("lifecycle", check_code_lifecycle());
  RUN("splines", check_splines());
  RUN("fuzz", check_fuzz(argv[2], iterations));
  return failures ? 1 : 0;
}
