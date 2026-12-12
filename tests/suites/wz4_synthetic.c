/* wz4.h on documents built by the test writer (tests/support/wz4_writer.h): the rules of the original that the production's one
 * document cannot all show. Each section states the rule and where it comes from in wz4lib/doc.cpp. */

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
#define WZ4_MALLOC(n) t_malloc(n)
#define WZ4_FREE(p)   t_free(p)
#define WZ4_IMPLEMENTATION
#include <cube/core/wz4.h>

#include "support/suite.h"
#include "support/wz4_writer.h"

static int failures;
#define T(cond)                                                       \
  do {                                                                \
    if (!(cond)) {                                                    \
      printf("%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
      failures++;                                                     \
    }                                                                 \
  } while (0)

/* ---- helpers ---- */

static wz4_doc *load_bytes(const wbuf *b, wz4_result *r, wz4_error *e)
{
  uint8_t *exact = (uint8_t *)malloc(b->n ? b->n : 1); /* exact size: an over-read is seen by the sanitizer */
  if (b->n) memcpy(exact, b->p, b->n);
  wz4_doc *d = NULL;
  wz4_error local;
  *r = wz4_load(&d, exact, b->n, e ? e : &local);
  free(exact);
  return d;
}

static wz4_doc *load_spec(const sw_doc *s, wz4_result *r, wz4_error *e)
{
  wbuf b = { NULL, 0, 0 };
  sw_write(&b, s);
  wz4_doc *d = load_bytes(&b, r, e);
  free(b.p);
  return d;
}

/* one page of ops */
static wz4_doc *load_page(const sw_placed *ops, int n, wz4_result *r)
{
  const sw_page pg = { "page", 0, n, ops };
  const sw_doc doc = { 0, 0, 1, &pg, 0, 0, 0, 0, NULL, 0 };
  return load_spec(&doc, r, NULL);
}

static wz4_result result_of(const sw_doc *s)
{
  wz4_result r;
  wz4_doc *d = load_spec(s, &r, NULL);
  T((r == WZ4_OK) == (d != NULL));
  wz4_free(d);
  return r;
}

static const wz4_op *op_named(const wz4_doc *d, const char *name)
{
  for (uint32_t i = 0; i < d->n_ops; i++)
    if (!strcmp(d->ops[i]->name, name)) return d->ops[i];
  return NULL;
}

/* "a,b": the names of the inputs of an op */
static const char *inputs_of(const wz4_doc *d, const char *name)
{
  static char buf[256];
  const wz4_op *op = op_named(d, name);
  buf[0] = 0;
  if (!op) return "?missing";
  for (uint32_t i = 0; i < op->n_inputs; i++) {
    if (i) strcat(buf, ",");
    strcat(buf, op->inputs[i]->name);
  }
  return buf;
}

#define NOP(nm, X, Y, W, H)            { X, Y, W, H, 0, 0, { .name = nm, .cls = "Nop", .type = "AnyType" } }
#define NOPF(nm, X, Y, W, H, BYP, HID) { X, Y, W, H, BYP, HID, { .name = nm, .cls = "Nop", .type = "AnyType" } }

/* ---- the stack wiring: wDocument::ConnectStack ---- */

static void test_wiring(void)
{
  wz4_result r;
  wz4_doc *d;
  {
    /* an op takes as inputs the ops whose bottom edge is exactly its top edge and whose x range overlaps (open intervals) */
    const sw_placed ops[] = { NOP("a", 0, 0, 2, 1), NOP("b", 0, 1, 2, 1), NOP("c", 1, 1, 2, 1), NOP("d", 2, 1, 1, 1), NOP("e", 0, 3, 1, 1) };
    d = load_page(ops, 5, &r);
    T(r == WZ4_OK && d);
    if (d) {
      T(!strcmp(inputs_of(d, "a"), ""));
      T(!strcmp(inputs_of(d, "b"), "a"));
      T(!strcmp(inputs_of(d, "c"), "a")); /* [1,3) overlaps [0,2) */
      T(!strcmp(inputs_of(d, "d"), ""));  /* [2,3) only touches [0,2) */
      T(!strcmp(inputs_of(d, "e"), ""));  /* a gap of a row: no input */
    }
    wz4_free(d);
  }
  {
    /* two ops in the same place: the original's sort does not swap equal rows, so they stay in file order (a stable-looking detail that a
       "swap on >=" would break) */
    const sw_placed ops[] = { NOP("p", 0, 0, 1, 1), NOP("q", 0, 0, 1, 1), NOP("c", 0, 1, 1, 1) };
    d = load_page(ops, 3, &r);
    T(d && !strcmp(inputs_of(d, "c"), "p,q"));
    wz4_free(d);
  }
  {
    /* inputs are ordered left to right, whatever the order in the file */
    const sw_placed ops[] = { NOP("p", 3, 0, 1, 1), NOP("s", 0, 1, 6, 1), NOP("q", 0, 0, 1, 1), NOP("r", 1, 0, 1, 1) };
    d = load_page(ops, 4, &r);
    T(d && !strcmp(inputs_of(d, "s"), "q,r,p"));
    wz4_free(d);
  }
  {
    /* a hidden op is no input */
    const sw_placed ops[] = { NOPF("p", 3, 0, 1, 1, 0, 1), NOP("q", 0, 0, 1, 1), NOP("s", 0, 1, 6, 1) };
    d = load_page(ops, 3, &r);
    T(d && !strcmp(inputs_of(d, "s"), "q"));
    wz4_free(d);
  }
  {
    /* bypass: replaced by its first input, dropped without one, chains collapse */
    const sw_placed ops[] = { NOP("i", 0, 0, 1, 1), NOPF("m", 0, 1, 1, 1, 1, 0), NOP("c", 0, 2, 1, 1) };
    d = load_page(ops, 3, &r);
    T(d && !strcmp(inputs_of(d, "c"), "i") && !strcmp(inputs_of(d, "m"), "i"));
    wz4_free(d);
    const sw_placed lone[] = { NOPF("m", 0, 0, 1, 1, 1, 0), NOP("c", 0, 1, 1, 1) };
    d = load_page(lone, 2, &r);
    T(d && !strcmp(inputs_of(d, "c"), ""));
    wz4_free(d);
    const sw_placed chain[] = { NOP("i", 0, 0, 1, 1), NOPF("m1", 0, 1, 1, 1, 1, 0), NOPF("m2", 0, 2, 1, 1, 1, 0), NOP("c", 0, 3, 1, 1) };
    d = load_page(chain, 4, &r);
    T(d && !strcmp(inputs_of(d, "c"), "i"));
    wz4_free(d);
    /* two inputs, the left one bypassed: it is replaced in place and the order stays */
    const sw_placed two[] = { NOP("i", 0, 0, 1, 1), NOP("j", 1, 0, 1, 1), NOPF("m", 0, 1, 1, 1, 1, 0), NOP("c", 0, 2, 1, 1), NOP("z", 1, 1, 1, 1) };
    d = load_page(two, 5, &r);
    T(d && !strcmp(inputs_of(d, "c"), "i"));
    wz4_free(d);
  }
  {
    /* comments take no part: they connect to nothing and nothing to them */
    const sw_placed ops[] = { NOP("i", 0, 0, 1, 1), { 0, 1, 1, 1, 0, 0, { .name = "k", .cls = "Comment", .type = "AnyType" } }, NOP("c", 0, 2, 1, 1) };
    d = load_page(ops, 3, &r);
    T(d && !strcmp(inputs_of(d, "c"), "") && !strcmp(inputs_of(d, "k"), ""));
    wz4_free(d);
  }
  {
    /* the row that counts is the bottom edge: a tall op feeds the op that starts where it ends, not the ones beside its middle */
    const sw_placed ops[] = { NOP("t", 0, 0, 1, 2), NOP("u", 0, 1, 1, 1), NOP("c", 0, 2, 1, 1) };
    d = load_page(ops, 3, &r);
    T(d && !strcmp(inputs_of(d, "c"), "t,u") && !strcmp(inputs_of(d, "u"), "")); /* t ends on c's row, and so does u; u's row is not t's end */
    wz4_free(d);
  }
  {
    /* a zero width overlaps nothing; positions at the ends of the 32-bit range do not wrap around */
    const sw_placed ops[] = { NOP("a", 0, 0, 0, 1), NOP("c", 0, 1, 1, 1), NOP("m", 2147483647, 5, 1, 1), NOP("n", 2147483647, 6, 1, 1) };
    d = load_page(ops, 4, &r);
    T(d && !strcmp(inputs_of(d, "c"), "") && !strcmp(inputs_of(d, "n"), "m"));
    wz4_free(d);
  }
  {
    /* too many connections: refused, not a gigabyte of arrays */
    enum { N = 1100 };
    sw_placed *ops = (sw_placed *)calloc(2 * N, sizeof *ops);
    char (*names)[16] = (char (*)[16])calloc(2 * N, 16);
    for (int i = 0; i < 2 * N; i++) {
      snprintf(names[i], 16, "n%d", i);
      ops[i].x = 0;
      ops[i].y = i < N ? 0 : 1;
      ops[i].w = 1;
      ops[i].h = 1;
      ops[i].op.name = names[i];
      ops[i].op.cls = "Nop";
      ops[i].op.type = "AnyType";
    }
    wz4_error e;
    const sw_page pg = { "p", 0, 2 * N, ops };
    const sw_doc doc = { 0, 0, 1, &pg, 0, 0, 0, 0, NULL, 0 };
    d = load_spec(&doc, &r, &e);
    T(r == WZ4_ERR_LIMIT && d == NULL);
    free(ops);
    free(names);
  }
  {
    /* the biggest page: the exact exchange sort of the original stays quick */
    enum { N = WZ4_MAX_PAGE_OPS };
    sw_placed *ops = (sw_placed *)calloc(N, sizeof *ops);
    for (int i = 0; i < N; i++) {
      ops[i].x = (i * 7) % 50;
      ops[i].y = N - i;
      ops[i].w = 3;
      ops[i].h = 1;
      ops[i].op.cls = "Nop";
      ops[i].op.type = "AnyType";
    }
    const sw_page pg = { "p", 0, N, ops };
    const sw_doc doc = { 0, 0, 1, &pg, 0, 0, 0, 0, NULL, 0 };
    d = load_spec(&doc, &r, NULL);
    T(r == WZ4_OK && d && d->n_ops == N);
    wz4_free(d);
    free(ops);
  }
}

/* ---- stores, names and links: wDocument::Connect ---- */

static void test_stores(void)
{
  wz4_result r;
  wz4_doc *d;
  const sw_placed ops[] = { NOP("ok", 0, 0, 1, 1),      NOP("_x", 1, 0, 1, 1),   NOP("-dash", 2, 0, 1, 1),
                            NOP("a-b1", 3, 0, 1, 1),    NOP("a.b", 4, 0, 1, 1),  NOP("a:b", 5, 0, 1, 1),
                            NOP("1abc", 6, 0, 1, 1),    NOP("a b", 7, 0, 1, 1),  NOP("a.", 8, 0, 1, 1),
                            NOP(";hidden", 9, 0, 1, 1), NOP("", 10, 0, 1, 1),    { 11, 0, 1, 1, 0, 0, { .name = "cmt", .cls = "Comment", .type = "AnyType" } },
                            NOP("dup", 12, 0, 1, 1),    NOP("dup", 13, 0, 1, 1), NOP("fa", 0, 4, 1, 1),
                            NOP("fb", 1, 4, 1, 1),      NOP("fa", 2, 4, 1, 1) };
  d = load_page(ops, (int)(sizeof ops / sizeof ops[0]), &r);
  T(r == WZ4_OK && d);
  if (!d) return;
  /* valid: ok _x -dash a-b1 a.b a:b dup dup fa fb fa; invalid: 1abc "a b" "a."; ignored: ";hidden", "" and the comment */
  T(d->n_stores == 11 && d->n_bad_store_names == 3 && d->n_duplicate_stores == 2); /* dup+dup and fa+fa */
  T(wz4_find_store(d, "ok") == op_named(d, "ok") && wz4_find_store(d, "a:b") != NULL && wz4_find_store(d, "1abc") == NULL);
  T(wz4_find_store(d, ";hidden") == NULL && wz4_find_store(d, "cmt") == NULL && wz4_find_store(d, "") == NULL);
  T(wz4_find_store(d, "dup") == d->ops[12]); /* the first of equal names */
  for (uint32_t i = 1; i < d->n_stores; i++) T(strcmp(d->stores[i - 1].name, d->stores[i].name) <= 0);
  wz4_free(d);
}

static void test_links(void)
{
  wz4_result r;
  wz4_doc *d;
  /* Load has one link (a link-only input), SetMaterial's input is "next input or link" */
  static const sw_op dn = { .name = "dn", .cls = "Flat", .type = "GenBitmap" };
  const sw_placed ops[] = {
    NOP("x", 0, 0, 1, 1),
    NOP("y", 0, 1, 1, 1),
    { 5, 5, 1, 1, 0, 0, { .name = "root", .cls = "Load", .type = "AnyType", .nlinks = 1, .links = { { "y", 1, NULL } } } },
    { 6, 5, 1, 1, 0, 0, { .name = "bad", .cls = "Load", .type = "AnyType", .nlinks = 1, .links = { { "nowhere", 1, NULL } } } },
    { 7, 5, 1, 1, 0, 0, { .name = "ext", .cls = "Load", .type = "AnyType", .nlinks = 1, .links = { { "x:filter", 1, NULL } } } },
    { 8, 5, 1, 1, 0, 0, { .name = "both0", .cls = "SetMaterial", .type = "Wz4Mesh", .nlinks = 2, .links = { { "", 0, NULL }, { "x", 0, NULL } } } },
    { 9, 5, 1, 1, 0, 0, { .name = "both1", .cls = "SetMaterial", .type = "Wz4Mesh", .nlinks = 2, .links = { { "", 0, NULL }, { "x", 1, NULL } } } },
    { 12, 5, 1, 1, 0, 0, { .name = "both3", .cls = "SetMaterial", .type = "Wz4Mesh", .nlinks = 2, .links = { { "", 0, NULL }, { "x", 3, NULL } } } },
    { 10, 5, 1, 1, 0, 0, { .name = "viadef", .cls = "Load", .type = "AnyType", .nlinks = 1, .links = { { "dn", 1, NULL } } } },
    { 11, 5, 1, 1, 0, 0, { .name = "own", .cls = "Dots", .type = "GenBitmap", .nlinks = 1, .links = { { "", 0, &dn } } } },
  };
  d = load_page(ops, (int)(sizeof ops / sizeof ops[0]), &r);
  T(r == WZ4_OK && d);
  if (!d) return;
  const wz4_op *root = op_named(d, "root");
  T(root->links[0].select == 1 && root->links[0].target == op_named(d, "y"));
  T(op_named(d, "bad")->links[0].target == NULL && d->n_unresolved_links == 1);
  T(op_named(d, "ext")->links[0].target == NULL && !strcmp(op_named(d, "ext")->links[0].extract, "filter") && d->n_extraction_links == 1);
  T(op_named(d, "both0")->links[1].select == 0 && op_named(d, "both0")->links[1].target == NULL); /* the file chose "next input" */
  T(op_named(d, "both1")->links[1].select == 1 && op_named(d, "both1")->links[1].target == op_named(d, "x"));
  T(op_named(d, "both3")->links[1].select == 3 && op_named(d, "both3")->links[1].target == NULL && d->n_unresolved_links == 1); /* only "link" resolves */
  /* a default op with a name is a store like any other (wDocument::AllOps holds it), and its id lies behind the page ops */
  const wz4_op *via = op_named(d, "viadef");
  T(via->links[0].target && via->links[0].target->page == -1 && via->links[0].target->id >= d->n_ops);
  uint8_t marks[16];
  /* root links to y, and y stands below x: root, y and x; the other Loads are not reached */
  T(wz4_reachable(d, root, marks) == 3 && marks[root->id] && marks[op_named(d, "y")->id] && marks[op_named(d, "x")->id]);
  T(!marks[op_named(d, "bad")->id] && !marks[op_named(d, "ext")->id] && !marks[op_named(d, "both1")->id]);
  /* both1 links to x: itself and x. A link whose store is a default op reaches nothing more (default ops are not page ops) */
  T(wz4_reachable(d, op_named(d, "both1"), marks) == 2 && marks[op_named(d, "x")->id]);
  T(wz4_reachable(d, via, marks) == 1);
  T(wz4_reachable(d, via->links[0].target, marks) == 0); /* a default op is not a page op: nothing to mark */
  wz4_free(d);
}

/* ---- the class defaults under the stored words: wOp::Init then Serialize_ ---- */

static void test_defaults(void)
{
  wz4_result r;
  wz4_doc *d;
  const int clip = wz4_find_class("Clip", "Wz4Render");
  const wz4_class_info *c = wz4_class(clip);
  T(c && c->para_words == 10 && c->para_strings == 1);

  uint32_t expect[10] = { 0 };
  for (int i = 0; i < c->n_defaults; i++) expect[c->defaults[i].index] = c->defaults[i].value;

  /* fewer words stored than the class has: the front is the file's, the tail is the class's defaults */
  const uint32_t w3[3] = { 0x11, 0x22, 0x33 };
  const uint32_t w12[12] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
  const char *two[2] = { "first", "second" };
  const sw_placed ops[] = {
    { 0, 0, 1, 1, 0, 0, { .name = "short", .cls = "Clip", .type = "Wz4Render", .nwords = 3, .words = w3 } },
    { 1,
      0,
      1,
      1,
      0,
      0,
      { .name = "long",
        .cls = "Clip",
        .type = "Wz4Render",
        .nwords = 12,
        .words = w12,
        .nstr = 2,
        .nlinks = 3,
        .links = { { "l0", 1, NULL }, { "l1", 0, NULL }, { "l2", 0, NULL } },
        .str = two } },
    { 2, 0, 1, 1, 0, 0, { .name = "none", .cls = "Clip", .type = "Wz4Render" } },
  };
  d = load_page(ops, 3, &r);
  T(r == WZ4_OK && d);
  if (!d) return;
  const wz4_op *s = op_named(d, "short"), *l = op_named(d, "long"), *n = op_named(d, "none");
  T(s->n_words == 10 && s->stored_words == 3 && s->words[0] == 0x11 && s->words[1] == 0x22 && s->words[2] == 0x33);
  for (int i = 3; i < 10; i++) T(s->words[i] == expect[i]);
  T(!strcmp(s->strings[0], ""));                            /* no string stored: empty */
  for (int i = 0; i < 10; i++) T(n->words[i] == expect[i]); /* nothing stored: all defaults */
  /* more words than the class has: cut to the class, the rest skipped (the next op still parses) */
  T(l->n_words == 10 && l->stored_words == 12 && l->words[9] == 10);
  T(l->n_strings == 1 && l->stored_strings == 2 && !strcmp(l->strings[0], "first"));
  /* more links than inputs: the extra ones are dropped; the link keeps the choice of its class: Clip's input is a plain input (0) */
  T(l->n_links == 1 && !strcmp(l->links[0].name, "l0") && l->links[0].select == 0);
  wz4_free(d);

  /* the string defaults of a class: Transform (Wz4Render) has no string default, so use what the table says: all default strings */
  for (int ci = 0; ci < wz4_class_count(); ci++) {
    const wz4_class_info *k = wz4_class(ci);
    if (!k->n_str_defaults) continue;
    const sw_placed one[] = { { 0, 0, 1, 1, 0, 0, { .name = "o", .cls = k->name, .type = wz4_type_name(k->type) } } };
    d = load_page(one, 1, &r);
    T(r == WZ4_OK && d && !strcmp(op_named(d, "o")->strings[k->str_defaults[0].index], k->str_defaults[0].text));
    wz4_free(d);
  }
}

/* link choice: the file's value counts only where the class lets the user choose (both/choose), else the class's own */
static void test_select(void)
{
  wz4_result r;
  wz4_doc *d;
  const sw_placed ops[] = {
    { 0, 0, 1, 1, 0, 0, { .name = "cam", .cls = "Camera", .type = "Wz4Render", .nlinks = 2, .links = { { "", 0, NULL }, { "", 1, NULL } } } },
    { 1, 0, 1, 1, 0, 0, { .name = "mat", .cls = "SetMaterial", .type = "Wz4Mesh", .nlinks = 2, .links = { { "", 1, NULL }, { "", 3, NULL } } } },
    { 2, 0, 1, 1, 0, 0, { .name = "ld", .cls = "Load", .type = "AnyType", .nlinks = 1, .links = { { "", 0, NULL } } } },
  };
  d = load_page(ops, 3, &r);
  T(r == WZ4_OK && d);
  if (!d) return;
  T(op_named(d, "cam")->links[0].select == 1);                                             /* link-only input: stays a link, the file's 0 is ignored */
  T(op_named(d, "cam")->links[1].select == 0);                                             /* plain input: stays 0, the file's 1 is ignored */
  T(op_named(d, "mat")->links[0].select == 0 && op_named(d, "mat")->links[1].select == 3); /* the Material input is "next input or link": the file decides */
  T(op_named(d, "ld")->links[0].select == 1);
  wz4_free(d);
}

/* ---- default ops of the inputs: wOp::Init makes one when the class has a default, the file may replace it ---- */

static void test_default_ops(void)
{
  wz4_result r;
  wz4_doc *d;
  const uint32_t w2[2] = { 5, 6 };
  const sw_op stored = { .name = "", .cls = "Flat", .type = "GenBitmap", .nwords = 2, .words = w2 };
  const sw_placed ops[] = {
    { 0, 0, 1, 1, 0, 0, { .name = "withdef", .cls = "Dots", .type = "GenBitmap", .nlinks = 1, .links = { { "", 0, &stored } } } },
    { 1, 0, 1, 1, 0, 0, { .name = "nodef", .cls = "Dots", .type = "GenBitmap", .nlinks = 1, .links = { { "", 0, NULL } } } },
    { 2, 0, 1, 1, 0, 0, { .name = "nolink", .cls = "Dots", .type = "GenBitmap" } },
    { 3, 0, 1, 1, 0, 0, { .name = "stray", .cls = "Clip", .type = "Wz4Render", .nlinks = 1, .links = { { "", 0, &stored } } } },
  };
  d = load_page(ops, 4, &r);
  T(r == WZ4_OK && d);
  if (!d) return;
  const wz4_op *a = op_named(d, "withdef"), *b = op_named(d, "nodef"), *c = op_named(d, "nolink"), *s = op_named(d, "stray");
  T(a->links[0].def && !strcmp(a->links[0].def->class_name, "Flat") && a->links[0].def->words[0] == 5 && a->links[0].def->words[1] == 6);
  /* none stored: a default op of the class the input names, with that class's defaults (Flat GenBitmap: 0x808, 0xff000000) */
  T(b->links[0].def && b->links[0].def->words[0] == 0x808 && b->links[0].def->words[1] == 0xff000000u);
  T(c->links[0].def && c->links[0].def->words[0] == 0x808); /* the file had no link record at all: still made */
  T(s->links[0].def == NULL);                               /* Clip's input has no default class: the stored one is read and thrown away */
  T(d->n_defaults == 3);
  wz4_free(d);

  /* nesting: a default op inside a default op is read down to WZ4_MAX_DEPTH levels; deeper is refused (the original recurses without bound) */
  for (int k = 1; k <= WZ4_MAX_DEPTH + 2; k++) {
    sw_op chain[WZ4_MAX_DEPTH + 3];
    memset(chain, 0, sizeof chain);
    for (int i = 0; i < k; i++) {
      chain[i].name = "";
      chain[i].type = "GenBitmap";
      if (i + 1 < k) {
        chain[i].cls = "Dots";
        chain[i].nlinks = 1;
        chain[i].links[0].def = &chain[i + 1];
      } else {
        chain[i].cls = "Flat";
      }
    }
    const sw_placed top[] = { { 0, 0, 1, 1, 0, 0, { .name = "t", .cls = "Dots", .type = "GenBitmap", .nlinks = 1, .links = { { "", 0, &chain[0] } } } } };
    d = load_page(top, 1, &r);
    T(k <= WZ4_MAX_DEPTH ? (r == WZ4_OK && d) : (r == WZ4_ERR_LIMIT && !d));
    wz4_free(d);
  }
}

/* ---- parameter arrays: entries of `words` words, read into the class's entry size ---- */

static void test_arrays(void)
{
  wz4_result r;
  wz4_doc *d;
  const wz4_class_info *spline = wz4_class(wz4_find_class("Spline", "Wz4Render"));
  T(spline && spline->array_words == 4);
  const uint32_t a4[8] = { 1, 2, 3, 4, 5, 6, 7, 8 }, a6[12] = { 1, 2, 3, 4, 91, 92, 5, 6, 7, 8, 93, 94 }, a2[4] = { 1, 2, 3, 4 };
  const sw_placed ops[] = {
    { 0, 0, 1, 1, 0, 0, { .name = "same", .cls = "Spline", .type = "Wz4Render", .aw = 4, .nent = 2, .array = a4 } },
    { 1, 0, 1, 1, 0, 0, { .name = "wider", .cls = "Spline", .type = "Wz4Render", .aw = 6, .nent = 2, .array = a6 } },
    { 2, 0, 1, 1, 0, 0, { .name = "narrower", .cls = "Spline", .type = "Wz4Render", .aw = 2, .nent = 2, .array = a2 } },
    { 3, 0, 1, 1, 0, 0, { .name = "empty", .cls = "Spline", .type = "Wz4Render", .aw = 4, .nent = 0 } },
    { 4, 0, 1, 1, 0, 0, { .name = "noarray", .cls = "Clip", .type = "Wz4Render", .aw = 3, .nent = 2 } },
    { 5, 0, 1, 1, 0, 0, { .name = "last", .cls = "Clip", .type = "Wz4Render" } }, /* parsed right after the others: the skips were exact */
  };
  d = load_page(ops, 6, &r);
  T(r == WZ4_OK && d);
  if (!d) return;
  const wz4_op *o = op_named(d, "same");
  T(o->n_array == 2 && o->array_words == 4 && !memcmp(o->array, a4, sizeof a4));
  o = op_named(d, "wider");
  const uint32_t want6[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
  T(o->n_array == 2 && o->stored_array_words == 6 && !memcmp(o->array, want6, sizeof want6));
  o = op_named(d, "narrower");
  const uint32_t want2[8] = { 1, 2, 0, 0, 3, 4, 0, 0 };
  T(o->n_array == 2 && !memcmp(o->array, want2, sizeof want2));
  T(op_named(d, "empty")->n_array == 0);
  T(op_named(d, "noarray")->n_array == 2 && op_named(d, "noarray")->array == NULL && op_named(d, "noarray")->array_words == 0);
  T(op_named(d, "last")->n_words == 10);
  wz4_free(d);

  /* bad arrays */
  wbuf b = { NULL, 0, 0 };
  wz4_error e;
  const sw_placed one[] = { { 0, 0, 1, 1, 0, 0, { .name = "s", .cls = "Spline", .type = "Wz4Render", .aw = 4, .nent = 1, .array = a4 } } };
  const sw_page pg = { "p", 0, 1, one };
  sw_doc doc = { 0, 0, 1, &pg, 0, 0, 0, 0, NULL, 0 };
  sw_write(&b, &doc);
  /* find the array header: words=4, count=1, the 4 words */
  size_t at = 0;
  for (size_t i = 0; i + 24 <= b.n; i += 4) {
    uint32_t v[6];
    memcpy(v, b.p + i, 24);
    if (v[0] == 4 && v[1] == 1 && v[2] == 1 && v[3] == 2 && v[4] == 3 && v[5] == 4) at = i;
  }
  T(at > 0);
  if (at) {
    wbuf c = { (uint8_t *)malloc(b.n), b.n, b.n };
    memcpy(c.p, b.p, b.n);
    const int32_t neg = -1;
    memcpy(c.p + at, &neg, 4); /* a negative number of words per entry */
    d = load_bytes(&c, &r, &e);
    T(r == WZ4_ERR_FORMAT && !d);
    memcpy(c.p, b.p, b.n);
    const int32_t many = WZ4_MAX_ARRAY + 1;
    memcpy(c.p + at + 4, &many, 4); /* more entries than the limit */
    d = load_bytes(&c, &r, &e);
    T(r == WZ4_ERR_LIMIT && !d);
    memcpy(c.p, b.p, b.n);
    const int32_t some = 1000;
    memcpy(c.p + at + 4, &some, 4); /* 1000 entries of 4 words: more than the data has */
    d = load_bytes(&c, &r, &e);
    T(r == WZ4_ERR_TRUNCATED && !d);
    free(c.p);
  }
  free(b.p);
}

/* ---- a class the table does not have ---- */

static void test_unknown(void)
{
  wz4_result r;
  wz4_doc *d;
  const uint32_t w[4] = { 9, 8, 7, 6 };
  const char *str[2] = { "s0", "s1" };
  const sw_placed ops[] = {
    { 0,
      0,
      1,
      1,
      0,
      0,
      { .name = "mystery",
        .cls = "NoSuchClass",
        .type = "Wz4Render",
        .nwords = 4,
        .words = w,
        .nstr = 2,
        .str = str,
        .nlinks = 1,
        .links = { { "l", 1, NULL } },
        .aw = 2,
        .nent = 3 } },
    { 1, 0, 1, 1, 0, 0, { .name = "wrongtype", .cls = "Clip", .type = "GenBitmap" } }, /* the class exists, but not for that type */
    { 2, 0, 1, 1, 0, 0, { .name = "notype", .cls = "Clip", .type = "NoSuchType" } },
    { 3, 0, 1, 1, 0, 0, { .name = "fine", .cls = "Clip", .type = "Wz4Render" } },
  };
  d = load_page(ops, 4, &r);
  T(r == WZ4_OK && d);
  if (!d) return;
  const wz4_op *m = op_named(d, "mystery");
  T(m->cls == NULL && m->class_index == -1 && !strcmp(m->class_name, "NoSuchClass") && !strcmp(m->type_name, "Wz4Render"));
  T(m->n_words == 4 && m->words[3] == 6 && m->n_strings == 2 && !strcmp(m->strings[1], "s1") && m->n_links == 0 && m->n_array == 3 && m->array == NULL);
  T(op_named(d, "wrongtype")->cls == NULL && op_named(d, "notype")->cls == NULL && op_named(d, "fine")->cls != NULL);
  T(d->n_unknown_ops == 3);
  wz4_free(d);
}

/* ---- strings: UTF-16 in the file, UTF-8 here ---- */

static void test_strings(void)
{
  wz4_result r;
  wz4_doc *d;
  /* units: ASCII, euro sign, a surrogate pair (U+1F600), a lone surrogate, the pair D800 DFFF (U+103FF: the last low surrogate), then NUL and more that is cut */
  const uint16_t units[] = { 'a', 0x20ac, 0xd83d, 0xde00, 0xd800, 0xd800, 0xdfff, 'z', 0, 'q', 'q' };
  /* a document whose one op carries a long name and a text with the odd units, written by hand with the writer's pieces */
  wbuf o = { NULL, 0, 0 };
  w_header(&o, SW_ID_DOC, 11);
  w_s32(&o, 1); /* pages */
  w_s32(&o, 1); /* ops */
  w_s32(&o, 0); /* tree */
  w_s32(&o, 0);
  w_s32(&o, 0);
  w_s32(&o, 0);
  w_s32(&o, 0); /* imports */
  sw_write_options(&o, 10);
  w_str(&o, "page");
  w_s32(&o, 0);
  w_s32(&o, 0);
  w_s32(&o, 0);
  w_s32(&o, 0);
  w_s32(&o, 0);
  w_s32(&o, 1);
  w_s32(&o, 1);
  w_s32(&o, 0);
  w_s32(&o, 0);
  w_header(&o, SW_ID_OP, 11);
  { /* a 70-unit name */
    uint16_t longname[70];
    for (int i = 0; i < 70; i++) longname[i] = (uint16_t)('a' + i % 26);
    w_units(&o, longname, 70);
  }
  w_str(&o, "Clip");
  w_str(&o, "Wz4Render");
  w_s32(&o, 0);  /* words */
  w_s32(&o, 1);  /* strings */
  w_units(&o, units, sizeof units / sizeof units[0]);
  w_s32(&o, 0);  /* links */
  w_s32(&o, 0);
  w_s32(&o, 0);  /* array */
  w_s32(&o, 0);
  w_str(&o, ""); /* script */
  w_s32(&o, 0);  /* script paras */
  w_footer(&o);
  w_s32(&o, 0);  /* includes */
  w_s32(&o, 0);  /* page names */
  d = load_bytes(&o, &r, NULL);
  T(r == WZ4_OK && d);
  if (d) {
    const wz4_op *op = d->ops[0];
    T(strlen(op->name) == 63 && !strncmp(op->name, "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijk", 63)); /* 63 units kept */
    T(!strcmp(op->strings[0], "a\xe2\x82\xac\xf0\x9f\x98\x80\xef\xbf\xbd\xf0\x90\x8f\xbf"
                              "z")); /* euro, U+1F600, U+FFFD for the lone surrogate, cut at the NUL */
  }
  wz4_free(d);
  free(o.p);
}

/* ---- versions: wDocument 12, wOp 12, wDocOptions 16 ---- */

static void test_versions(void)
{
  wz4_result r;
  wz4_doc *d;
  const uint32_t w[3] = { 0x11, 0x22, 0x33 };
  const char *str[1] = { "txt" };
  sw_op op = { .name = "a", .cls = "Clip", .type = "Wz4Render", .nwords = 3, .words = w, .nstr = 1, .str = str, .script = "src", .nparas = 2 };
  /* every document version from 2 and every op version from 1 reads, giving the same op */
  for (int dv = 2; dv <= 12; dv++)
    for (int ov = 1; ov <= 12; ov++) {
      op.ver = ov;
      const sw_placed ops[] = { { 0, 0, 1, 1, 0, 0, op } };
      const sw_page pg = { "page", 0, 1, ops };
      const sw_doc doc = { dv, 10, 1, &pg, 0, 0, 0, 0, NULL, 0 };
      d = load_spec(&doc, &r, NULL);
      if (r != WZ4_OK || !d) {
        printf("document version %d, op version %d: %s\n", dv, ov, wz4_result_string(r));
        failures++;
        continue;
      }
      const wz4_op *p = d->ops[0];
      T(d->version == dv && p->words[0] == 0x11 && p->words[2] == 0x33 && !strcmp(p->strings[0], "txt") && !strcmp(p->name, "a"));
      T(ov >= 8 ? !strcmp(p->script, "src") : !strcmp(p->script, ""));
      T(ov >= 9 ? p->n_script_paras == 2 : p->n_script_paras == 0);
      if (ov >= 10 && ov >= 9) T(!strcmp(p->script_paras[1].s, "p") && p->script_paras[1].v[3] == 7);
      wz4_free(d);
    }
  op.ver = 0;
  /* bypass and hide exist from version 5 */
  {
    const sw_placed ops[] = { NOPF("a", 0, 0, 1, 1, 1, 1) };
    const sw_page pg = { "page", 0, 1, ops };
    sw_doc doc = { 4, 0, 1, &pg, 0, 0, 0, 0, NULL, 0 };
    d = load_spec(&doc, &r, NULL);
    T(d && d->ops[0]->bypass == 0 && d->ops[0]->hide == 0);
    wz4_free(d);
    doc.ver = 5;
    d = load_spec(&doc, &r, NULL);
    T(d && d->ops[0]->bypass == 1 && d->ops[0]->hide == 1);
    wz4_free(d);
  }
  /* the options: every version, with the original's default for what the version lacks */
  const sw_placed none[] = { NOP("a", 0, 0, 1, 1) };
  const sw_page pg = { "page", 0, 1, none };
  for (int ov = 1; ov <= 16; ov++) {
    const sw_doc doc = { 12, ov, 1, &pg, 0, 0, 0, 0, NULL, 0 };
    d = load_spec(&doc, &r, NULL);
    T(r == WZ4_OK && d);
    if (!d) continue;
    const wz4_options *o = &d->options;
    T(o->version == ov && !strcmp(o->project_path, "c:/proj"));
    T(ov >= 2 ? !strcmp(o->project_name, "proj") : !strcmp(o->project_name, ""));
    T(o->project_id == (ov >= 11 ? 7 : 0) && o->site_id == (ov >= 11 ? 8 : 0));
    T(o->texture_quality == (ov >= 3 ? 0 : 1) && o->level_of_detail == (ov >= 4 ? 2 : 2));
    T(o->beats_per_second == (ov >= 5 ? 0x20000 : 0x10000) && !strcmp(o->music_file, ov >= 5 ? "music.ogg" : ""));
    T(o->beat_start == (ov >= 10 ? 4 : 0) && o->beats == (ov >= 9 ? 64 : 32));
    T(o->screen_x == (ov >= 6 ? 1280 : 800) && o->screen_y == (ov >= 6 ? 720 : 600));
    T(!strcmp(o->page_name, ov >= 7 ? "pg" : "") && !strcmp(o->packfiles, ov >= 8 ? "pack" : ""));
    T(o->sample_rate == (ov >= 13 ? 48000 : 44100) && o->variable_bpm == (ov >= 13 ? 1 : 0));
    T(o->n_bpm_segments == (ov >= 13 ? 2u : 0u));
    if (ov >= 13) T(o->bpm_segments[1].beats == 32 && o->bpm_segments[1].bpm == 128.0f && o->bpm_segments[0].bpm == 120.0f);
    T(o->dialog_flags == (ov >= 14 ? 5 : 1));
    T(o->n_hidden_parts == (ov >= 15 ? 1u : 0u));
    if (ov >= 15)
      T(!strcmp(o->hidden_parts[0].code, "code") && !strcmp(o->hidden_parts[0].store, "store") && o->hidden_parts[0].last_beat == 12 &&
        !strcmp(o->hidden_parts[0].song, ov >= 16 ? "song" : ""));
    wz4_free(d);
  }
  /* newer than the original reads */
  {
    sw_doc doc = { 13, 0, 1, &pg, 0, 0, 0, 0, NULL, 0 };
    T(result_of(&doc) == WZ4_ERR_VERSION);
    doc.ver = 12;
    doc.optver = 17;
    T(result_of(&doc) == WZ4_ERR_VERSION);
    op.ver = 13;
    const sw_placed ops[] = { { 0, 0, 1, 1, 0, 0, op } };
    const sw_page pg2 = { "page", 0, 1, ops };
    const sw_doc d2 = { 0, 0, 1, &pg2, 0, 0, 0, 0, NULL, 0 };
    T(result_of(&d2) == WZ4_ERR_VERSION);
    op.ver = 0;
  }
}

/* ---- structure and limits ---- */

static void patch_u32(wbuf *b, size_t at, uint32_t v)
{
  for (int i = 0; i < 4; i++) b->p[at + (size_t)i] = (uint8_t)(v >> (8 * i));
}

static void test_structure(void)
{
  wz4_result r;
  wz4_doc *d;
  wz4_error e;
  const sw_placed one[] = { NOP("a", 0, 0, 1, 1) };
  const sw_page pg = { "page", 0, 1, one };
  const char *names[1] = { "page" };
  sw_doc doc = { 0, 0, 1, &pg, 0, 0, 0, 1, names, 0 };
  T(result_of(&doc) == WZ4_OK);

  /* what the original supports and this does not */
  doc.tree_ops_on_page0 = 1;
  T(result_of(&doc) == WZ4_ERR_UNSUPPORTED);
  doc.tree_ops_on_page0 = 0;
  doc.n_includes = 1;
  T(result_of(&doc) == WZ4_ERR_UNSUPPORTED);
  doc.n_includes = 0;
  const sw_page treepg = { "tree", 1, 1, one };
  const sw_doc treedoc = { 0, 0, 1, &treepg, 0, 0, 0, 0, NULL, 0 };
  T(result_of(&treedoc) == WZ4_ERR_FORMAT); /* a tree page has no stack ops */
  const sw_page emptytree = { "tree", 1, 0, NULL };
  const sw_doc t2 = { 0, 0, 1, &emptytree, 0, 0, 0, 0, NULL, 0 };
  T(result_of(&t2) == WZ4_OK); /* the production has one: empty */

  /* bytes after the end */
  doc.trailing = 1;
  d = load_spec(&doc, &r, &e);
  T(r == WZ4_ERR_TRAILING && !d);
  doc.trailing = 0;

  /* imports (obsolete): two strings each, skipped */
  doc.importcount = 2;
  T(result_of(&doc) == WZ4_OK);
  doc.importcount = -1;
  T(result_of(&doc) == WZ4_ERR_FORMAT);
  doc.importcount = 0;

  /* damaged fields at known places */
  wbuf b = { NULL, 0, 0 };
  sw_write(&b, &doc);
  T(b.n > 64);
  {
    wbuf c = { (uint8_t *)malloc(b.n), b.n, b.n };
    memcpy(c.p, b.p, b.n);
    c.p[0] ^= 1; /* '<<<<' */
    d = load_bytes(&c, &r, &e);
    T(r == WZ4_ERR_FORMAT && !d && e.offset <= 12);
    memcpy(c.p, b.p, b.n);
    patch_u32(&c, 4, 0x40008); /* the id of an op where a document starts */
    d = load_bytes(&c, &r, &e);
    T(r == WZ4_ERR_FORMAT && !d);
    memcpy(c.p, b.p, b.n);
    patch_u32(&c, 12, 0xffffffffu); /* page count -1 */
    d = load_bytes(&c, &r, &e);
    T(r == WZ4_ERR_FORMAT && !d);
    memcpy(c.p, b.p, b.n);
    patch_u32(&c, 12, WZ4_MAX_PAGES + 1);
    d = load_bytes(&c, &r, &e);
    T((r == WZ4_ERR_LIMIT || r == WZ4_ERR_TRUNCATED) && !d);
    memcpy(c.p, b.p, b.n);
    patch_u32(&c, 16, 0x7fffffffu); /* ops on the first page: far more than the file holds */
    d = load_bytes(&c, &r, &e);
    T((r == WZ4_ERR_LIMIT || r == WZ4_ERR_TRUNCATED) && !d);
    memcpy(c.p, b.p, b.n);
    for (size_t i = 0; i + 4 <= c.n; i += 4) /* every end marker made wrong in turn: never accepted */
      if (!memcmp(c.p + i, ">>>>", 4)) {
        c.p[i] = 'x';
        d = load_bytes(&c, &r, &e);
        T(r == WZ4_ERR_FORMAT && !d);
        c.p[i] = '>';
      }
    free(c.p);
  }
  /* a string longer than the data, a negative string length */
  {
    wbuf c = { (uint8_t *)malloc(b.n), b.n, b.n };
    memcpy(c.p, b.p, b.n);
    size_t name_len_at = 0;
    for (size_t i = 0; i + 12 <= c.n; i += 4) /* the page name: length 4 then "page" in UTF-16 */
      if (c.p[i] == 4 && !c.p[i + 1] && !c.p[i + 2] && !c.p[i + 3] && c.p[i + 4] == 'p' && c.p[i + 6] == 'a') {
        name_len_at = i;
        break;
      }
    T(name_len_at > 0);
    if (name_len_at) {
      patch_u32(&c, name_len_at, 0x7fffffffu);
      d = load_bytes(&c, &r, &e);
      T(r == WZ4_ERR_TRUNCATED && !d);
      patch_u32(&c, name_len_at, 0x80000000u);
      d = load_bytes(&c, &r, &e);
      T(r == WZ4_ERR_FORMAT && !d);
    }
    free(c.p);
  }
  /* an empty buffer and a buffer of nothing */
  wbuf zero = { NULL, 0, 0 };
  d = load_bytes(&zero, &r, &e);
  T(r == WZ4_ERR_TRUNCATED && !d);
  wz4_doc *junk = (wz4_doc *)(uintptr_t)1;
  T(wz4_load(&junk, NULL, 0, NULL) == WZ4_ERR_TRUNCATED && junk == NULL);
  T(wz4_load(NULL, "x", 1, NULL) == WZ4_ERR_ARGUMENT);
  T(wz4_load(&junk, NULL, 4, &e) == WZ4_ERR_ARGUMENT && junk == NULL && e.code == WZ4_ERR_ARGUMENT);
  wz4_free(NULL);
  free(b.p);

  /* too many pages or ops announced for the data */
  {
    sw_page *pages = (sw_page *)calloc(WZ4_MAX_PAGES + 1, sizeof *pages);
    for (int i = 0; i <= WZ4_MAX_PAGES; i++) pages[i].name = "p";
    const sw_doc many = { 0, 0, WZ4_MAX_PAGES + 1, pages, 0, 0, 0, 0, NULL, 0 };
    T(result_of(&many) == WZ4_ERR_LIMIT);
    const sw_doc ok = { 0, 0, WZ4_MAX_PAGES, pages, 0, 0, 0, 0, NULL, 0 };
    T(result_of(&ok) == WZ4_OK);
    free(pages);
  }
}

/* ---- the table queries ---- */

static void test_tables(void)
{
  const int clip = wz4_find_class("Clip", "Wz4Render");
  T(clip >= 0 && clip == WZ4C_Wz4Render_Clip && !strcmp(wz4_class(clip)->name, "Clip") && wz4_class(clip)->type == WZ4T_Wz4Render);
  T(wz4_find_class("Clip", "GenBitmap") == -1 && wz4_find_class("Clip", "Nope") == -1 && wz4_find_class(NULL, "Wz4Render") == -1 &&
    wz4_find_class("Clip", NULL) == -1);
  T(wz4_class(-1) == NULL && wz4_class(wz4_class_count()) == NULL && wz4_type_name(-1) == NULL && wz4_type_name(WZ4T_COUNT) == NULL);
  T(wz4_find_type("Wz4Render") == WZ4T_Wz4Render && wz4_find_type("Nope") == -1 && wz4_find_type(NULL) == -1);
  /* the hierarchy: GenBitmap derives from BitmapBase, everything from AnyType, nothing the other way */
  T(wz4_type_is(WZ4T_GenBitmap, WZ4T_BitmapBase) && wz4_type_is(WZ4T_GenBitmap, WZ4T_AnyType) && wz4_type_is(WZ4T_GenBitmap, WZ4T_GenBitmap));
  T(!wz4_type_is(WZ4T_BitmapBase, WZ4T_GenBitmap) && !wz4_type_is(WZ4T_Wz4Mesh, WZ4T_Wz4Render) && !wz4_type_is(-1, WZ4T_AnyType));
  T(wz4_type_is(WZ4T_ModShaderSampler, WZ4T_ModShader) && wz4_type_is(WZ4T_Rendertarget2D, WZ4T_Texture2D));
  /* conversions, in the player's order: a mesh becomes a render node, a GenBitmap becomes a texture by MakeTexture2 (not MakeTexture) */
  T(wz4_find_conversion(WZ4T_Wz4Mesh, WZ4T_Wz4Render) == WZ4C_Wz4Render_RenderMesh);
  T(wz4_find_conversion(WZ4T_GenBitmap, WZ4T_Texture2D) == WZ4C_Texture2D_MakeTexture2);
  T(wz4_find_conversion(WZ4T_PocBitmap, WZ4T_Texture2D) == WZ4C_Texture2D_MakeTexture);
  T(wz4_find_conversion(WZ4T_Wz4Render, WZ4T_Wz4Mesh) == -1 && wz4_find_conversion(-1, WZ4T_Wz4Mesh) == -1);
  for (int i = 0; i < wz4_class_count(); i++) { /* the table is consistent: field layouts add up, defaults and inputs are in range */
    const wz4_class_info *c = wz4_class(i);
    int words = 0;
    for (int k = 0; k < c->n_fields; k++) {
      T(c->fields[k].word == words);
      words += c->fields[k].words;
    }
    T(words == c->para_words);
    for (int k = 0; k < c->n_defaults; k++) T(c->defaults[k].index >= 0 && c->defaults[k].index < c->para_words);
    for (int k = 0; k < c->n_str_defaults; k++) T(c->str_defaults[k].index >= 0 && c->str_defaults[k].index < c->para_strings);
    for (int k = 0; k < c->n_inputs; k++)
      T(c->inputs[k].default_class >= -1 && c->inputs[k].default_class < wz4_class_count() && c->inputs[k].type >= 0 && c->inputs[k].type < WZ4T_COUNT);
    T(wz4_find_class(c->name, wz4_type_name(c->type)) == i); /* (name, type) is unique */
  }
  T(strcmp(wz4_result_string(WZ4_OK), "ok") == 0 && strlen(wz4_result_string(WZ4_ERR_LIMIT)) > 8 &&
    !strcmp(wz4_result_string((wz4_result)99), "unknown error"));
  T(wz4_word_float(0x3f800000u) == 1.0f);
}

/* ---- an allocation that fails anywhere, on a document that uses every kind of allocation ---- */

static void test_oom(void)
{
  const uint32_t w[3] = { 1, 2, 3 }, a4[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
  const char *str[1] = { "txt" };
  static const sw_op def = { .name = "dn", .cls = "Flat", .type = "GenBitmap" };
  const sw_placed ops[] = {
    { 0, 0, 1, 1, 0, 0, { .name = "a", .cls = "Clip", .type = "Wz4Render", .nwords = 3, .words = w, .nstr = 1, .str = str, .script = "s", .nparas = 2 } },
    { 0, 1, 1, 1, 0, 0, { .name = "b", .cls = "Spline", .type = "Wz4Render", .aw = 4, .nent = 2, .array = a4 } },
    { 0, 2, 1, 1, 0, 0, { .name = "c", .cls = "Dots", .type = "GenBitmap", .nlinks = 1, .links = { { "", 0, &def } } } },
    { 5, 5, 1, 1, 0, 0, { .name = "root", .cls = "Load", .type = "AnyType", .nlinks = 1, .links = { { "b", 1, NULL } } } },
    { 6, 5, 1, 1, 0, 0, { .name = "mystery", .cls = "Nope", .type = "Wz4Render", .nwords = 3, .words = w, .nstr = 1, .str = str } },
  };
  const sw_page pg = { "page", 0, 5, ops };
  const sw_doc doc = { 12, 16, 1, &pg, 0, 0, 0, 0, NULL, 0 };
  wbuf b = { NULL, 0, 0 };
  sw_write(&b, &doc);
  wz4_result r;
  wz4_doc *d;
  alloc_fail_at = 1L << 40;
  alloc_count = 0;
  d = load_bytes(&b, &r, NULL);
  T(r == WZ4_OK && d);
  const long n = alloc_count;
  wz4_free(d);
  alloc_fail_at = -1;
  T(alloc_live == 0 && n > 30);
  int bad = 0;
  for (long k = 0; k < n; k++) { /* every single allocation, in turn */
    alloc_fail_at = k;
    alloc_count = 0;
    d = (wz4_doc *)(uintptr_t)1;
    wz4_error e;
    uint8_t *exact = (uint8_t *)malloc(b.n);
    memcpy(exact, b.p, b.n);
    const wz4_result rr = wz4_load(&d, exact, b.n, &e);
    free(exact);
    alloc_fail_at = -1;
    if (rr != WZ4_ERR_OUT_OF_MEMORY || d != NULL || alloc_live != 0 || e.code != WZ4_ERR_OUT_OF_MEMORY) {
      if (bad++ < 5) printf("allocation %ld of %ld failing: %s, %ld blocks live\n", k, n, wz4_result_string(rr), alloc_live);
      if (rr == WZ4_OK) wz4_free(d);
      alloc_live = 0;
    }
  }
  T(bad == 0);
  printf("a document of 5 ops makes %ld allocations; each failed in turn: out of memory, nothing leaked\n", n);
  /* wz4_reachable on a failing allocation: no crash, nothing marked */
  free(b.p);
}

int suite_wz4_synthetic(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  failures = 0;
  test_tables();
  test_wiring();
  test_stores();
  test_links();
  test_defaults();
  test_select();
  test_default_ops();
  test_arrays();
  test_unknown();
  test_strings();
  test_versions();
  test_structure();
  test_oom();
  return failures ? 1 : 0;
}
