/* wz4.h on the real document of the production (argv[1] = assets/, argv[2] = tests/data/).
 *
 * The expected values come from the ORIGINAL code: tools/oracle loads the same document with wz4lib/doc.cpp and dumps what it holds
 * (tests/data/oracle_doc.txt). This suite writes the same dump from wz4.h and compares line by line: every op's class, position, words
 * (after the class defaults were laid under them), strings, array, links, stack inputs and link targets, the default ops, the stores, the
 * options, the class table and the type and conversion tables. Then the reachability numbers (tests/data/document_reachability.txt), the layout drift
 * (ops stored with fewer words than their class has now), and the document as untrusted input: truncation at every length, hundreds of
 * thousands of mutations, an allocation that fails at every point. Run under ASan/UBSan. */

#define CCA_IMPLEMENTATION
#include <cube/core/cca.h>
#define PAK_IMPLEMENTATION
#include <cube/core/pak.h>
/* an allocator that can be told to fail: every allocation of a load is counted, the k-th one returns NULL */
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

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "support/suite.h"

/* ---- a growing text ---- */
typedef struct text {
  char *p;
  size_t n, cap;
} text;

static void tput(text *t, const char *s, size_t n)
{
  if (t->n + n + 1 > t->cap) {
    t->cap = (t->n + n + 1) * 2;
    t->p = (char *)realloc(t->p, t->cap);
  }
  memcpy(t->p + t->n, s, n);
  t->n += n;
  t->p[t->n] = 0;
}
static void ts(text *t, const char *s) { tput(t, s, strlen(s)); }
static void tf(text *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void tf(text *t, const char *fmt, ...)
{
  char buf[512];
  va_list ap;
  va_start(ap, fmt);
  const int n = vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  if (n >= (int)sizeof buf) {
    char *big = (char *)malloc((size_t)n + 1);
    va_start(ap, fmt);
    vsnprintf(big, (size_t)n + 1, fmt, ap);
    va_end(ap);
    tput(t, big, (size_t)n);
    free(big);
    return;
  }
  tput(t, buf, (size_t)n);
}

/* the oracle's esc(): everything but [A-Za-z0-9._-] as %XX of the UTF-8 bytes */
static void tesc(text *t, const char *s)
{
  for (; *s; s++) {
    const unsigned char b = (unsigned char)*s;
    if ((b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || (b >= '0' && b <= '9') || b == '.' || b == '_' || b == '-')
      tput(t, (const char *)&b, 1);
    else
      tf(t, "%%%02X", b);
  }
}

static uint32_t fnv_bytes(uint32_t h, const unsigned char *p, size_t n)
{
  for (size_t i = 0; i < n; i++) {
    h ^= p[i];
    h *= 16777619u;
  }
  return h;
}

static uint32_t fnv_words(uint32_t h, const uint32_t *w, size_t n)
{
  for (size_t i = 0; i < n; i++) {
    const unsigned char b[4] = { (unsigned char)w[i], (unsigned char)(w[i] >> 8), (unsigned char)(w[i] >> 16), (unsigned char)(w[i] >> 24) };
    h = fnv_bytes(h, b, 4);
  }
  return h;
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
  fclose(f);
  if (d) d[n] = 0;
  *size = (size_t)n;
  return d;
}

/* ---- the dump of the loaded document, in the format tools/oracle prints ---- */

static void ref(text *t, const wz4_op *op)
{
  if (!op || op->page < 0)
    ts(t, "-");
  else
    tf(t, "%d.%d", op->page, op->index);
}

static void body(text *t, const wz4_op *op)
{
  const wz4_class_info *c = op->cls;
  ts(t, " class=");
  tesc(t, op->class_name);
  ts(t, " type=");
  tesc(t, op->type_name);
  ts(t, " name=");
  tesc(t, op->name);
  tf(t, " pw=%u ps=%u ac=%u", op->n_words, op->n_strings, op->array_words);
  tf(t, " words=%08x", fnv_words(2166136261u, op->words, op->n_words));
  ts(t, " str=");
  for (uint32_t i = 0; i < op->n_strings; i++) {
    if (i) ts(t, "|");
    tesc(t, op->strings[i]);
  }
  tf(t, " array=%u afnv=%08x", op->n_array, fnv_words(2166136261u, op->array, (size_t)op->n_array * op->array_words));
  ts(t, " script=");
  tesc(t, op->script);
  tf(t, " sparas=%u", op->n_script_paras);
  ts(t, " links=");
  for (uint32_t i = 0; i < op->n_links; i++) {
    if (i) ts(t, ";");
    tesc(t, op->links[i].name);
    tf(t, "/%d/", op->links[i].select);
    if (op->links[i].def) {
      tesc(t, op->links[i].def->class_name);
      ts(t, ":");
      tesc(t, op->links[i].def->type_name);
    } else {
      ts(t, "-");
    }
  }
  (void)c;
}

static void dump_options(text *t, const wz4_options *o)
{
  ts(t, "options project=");
  tesc(t, o->project_path);
  ts(t, " name=");
  tesc(t, o->project_name);
  tf(t, " quality=%d lod=%d bps=%d music=", o->texture_quality, o->level_of_detail, o->beats_per_second);
  tesc(t, o->music_file);
  tf(t, " beatstart=%d beats=%d screen=%d,%d page=", o->beat_start, o->beats, o->screen_x, o->screen_y);
  tesc(t, o->page_name);
  ts(t, " packfiles=");
  tesc(t, o->packfiles);
  tf(t, " hidden=%u bpm=%u samplerate=%d varbpm=%d dialog=%d ids=%d,%d\n", o->n_hidden_parts, o->n_bpm_segments, o->sample_rate, o->variable_bpm,
     o->dialog_flags, o->project_id, o->site_id);
}

static void dump_doc(text *t, const wz4_doc *d)
{
  dump_options(t, &d->options);
  tf(t, "pages %u\n", d->n_pages);
  for (uint32_t p = 0; p < d->n_pages; p++) {
    const wz4_page *pg = &d->pages[p];
    tf(t, "page %u ", p);
    tesc(t, pg->name);
    tf(t, " tree=%d ops=%u treeops=0\n", pg->is_tree, pg->n_ops);
    for (uint32_t i = 0; i < pg->n_ops; i++) {
      const wz4_op *op = pg->ops[i];
      tf(t, "op %u.%u pos=%d,%d,%d,%d bypass=%d hide=%d", p, i, op->x, op->y, op->w, op->h, op->bypass, op->hide);
      body(t, op);
      ts(t, " in=");
      for (uint32_t k = 0; k < op->n_inputs; k++) {
        if (k) ts(t, ",");
        ref(t, op->inputs[k]);
      }
      ts(t, " targets=");
      for (uint32_t k = 0; k < op->n_links; k++) {
        if (k) ts(t, ",");
        ref(t, op->links[k].target);
      }
      ts(t, "\n");
      for (uint32_t k = 0; k < op->n_links; k++)
        if (op->links[k].def) {
          tf(t, "default %u.%u.%u", p, i, k);
          body(t, op->links[k].def);
          ts(t, "\n");
        }
    }
  }
  tf(t, "stores %u\n", d->n_stores);
  for (uint32_t i = 0; i < d->n_stores; i++) {
    ts(t, "store ");
    tesc(t, d->stores[i].name);
    ts(t, " ");
    ref(t, d->stores[i].op);
    ts(t, "\n");
  }
}

/* the class table, written like the oracle's class lines minus what the table does not keep (hw= and extract=) */
static void dump_class(text *t, const wz4_class_info *c)
{
  ts(t, "class ");
  tesc(t, c->name);
  ts(t, " ");
  tesc(t, wz4_type_name(c->type));
  tf(t, " flags=%x pw=%d ps=%d ac=%d in=", c->flags, c->para_words, c->para_strings, c->array_words);
  for (int k = 0; k < c->n_inputs; k++) {
    if (k) ts(t, ",");
    tesc(t, wz4_type_name(c->inputs[k].type));
    tf(t, "/%x/", c->inputs[k].flags);
    if (c->inputs[k].default_class >= 0) {
      const wz4_class_info *dc = wz4_class(c->inputs[k].default_class);
      tesc(t, dc->name);
      ts(t, ":");
      tesc(t, wz4_type_name(dc->type));
    } else {
      ts(t, "-");
    }
    ts(t, "/");
    tesc(t, c->inputs[k].name);
  }
  ts(t, " dw=");
  for (int k = 0; k < c->n_defaults; k++) tf(t, "%s%d:%x", k ? "," : "", c->defaults[k].index, c->defaults[k].value);
  ts(t, " ds=");
  for (int k = 0; k < c->n_str_defaults; k++) {
    tf(t, "%d:", c->str_defaults[k].index);
    tesc(t, c->str_defaults[k].text);
    ts(t, ",");
  }
  ts(t, " select=");
  for (int k = 0; k < c->n_inputs; k++) {
    switch (c->inputs[k].flags & WZ4_CIF_METHODMASK) {
    case WZ4_CIF_LINK:
    case WZ4_CIF_ANIM: ts(t, "1"); break;
    case WZ4_CIF_CHOOSE: ts(t, "2"); break;
    default: ts(t, "0"); break;
    }
  }
  ts(t, "\n");
}

/* a fixture line without " hw=N extract=X" (the table keeps neither) */
static void strip_hw(char *line)
{
  char *a = strstr(line, " hw=");
  char *b = a ? strstr(a, " in=") : NULL;
  if (a && b) memmove(a, b, strlen(b) + 1);
}

typedef struct lines {
  char **p;
  size_t n;
} lines;

static lines split(char *data)
{
  lines l = { NULL, 0 };
  size_t cap = 0;
  for (char *s = data; *s;) {
    char *e = strchr(s, '\n');
    if (e) *e = 0;
    if (l.n == cap) {
      cap = cap ? cap * 2 : 1024;
      l.p = (char **)realloc(l.p, cap * sizeof(char *));
    }
    l.p[l.n++] = s;
    if (!e) break;
    s = e + 1;
  }
  return l;
}

static int starts(const char *s, const char *prefix) { return !strncmp(s, prefix, strlen(prefix)); }

static void show_diff(const char *what, const char *a, const char *b)
{
  size_t i = 0;
  while (a[i] && a[i] == b[i]) i++;
  const size_t from = i > 60 ? i - 60 : 0;
  printf("%s differs at column %zu:\n  fixture: %.200s\n  loaded : %.200s\n", what, i, a + from, b + from);
}

/* compares two line lists; returns the number of differing lines (the first few are shown) */
static int compare_lines(const char *what, char **fixture, size_t nf, char **ours, size_t no)
{
  int bad = 0;
  if (nf != no) {
    printf("%s: %zu lines in the fixture, %zu loaded\n", what, nf, no);
    bad++;
  }
  for (size_t i = 0; i < nf && i < no; i++)
    if (strcmp(fixture[i], ours[i])) {
      if (bad < 4) show_diff(what, fixture[i], ours[i]);
      bad++;
    }
  return bad;
}

/* ---- the suite ---- */

static unsigned char *load_document(const char *assets, size_t *size, int *failures)
{
  char path[1024];
  snprintf(path, sizeof path, "%s/fr-062.pak", assets);
  size_t psize = 0;
  unsigned char *file = read_file(path, &psize);
  if (!file) {
    printf("cannot read %s\n", path);
    (*failures)++;
    return NULL;
  }
  pak p;
  unsigned char *out = NULL;
  if (pak_open(&p, file, psize) != PAK_OK) {
    printf("pak_open failed\n");
    (*failures)++;
  } else {
    const pak_entry *e = pak_find(&p, "fr-062_merged2.wz4");
    cca_result detail;
    if (!e || pak_load(&p, e, &out, size, &detail) != PAK_OK) {
      printf("the document cannot be unpacked\n");
      (*failures)++;
      out = NULL;
    }
    pak_close(&p);
  }
  free(file);
  return out;
}

static int check_dump(const wz4_doc *d, char **fl, size_t nfl)
{
  int failures = 0;

  /* what the loader dumps, in the oracle's order */
  text ours = { NULL, 0, 0 };
  dump_doc(&ours, d);
  lines ol = split(ours.p);

  /* what the fixture holds of the same kind: options, pages, ops, default ops, stores */
  char **want = (char **)malloc(nfl * sizeof(char *));
  size_t nw = 0;
  for (size_t i = 0; i < nfl; i++)
    if (starts(fl[i], "options ") || starts(fl[i], "pages ") || starts(fl[i], "page ") || starts(fl[i], "op ") || starts(fl[i], "default ") ||
        starts(fl[i], "treeop ") || starts(fl[i], "stores ") || starts(fl[i], "store "))
      want[nw++] = fl[i];
  failures += compare_lines("document", want, nw, ol.p, ol.n);
  printf("compared %zu lines of the document (options, %u pages, %u ops, %u default ops, %u stores)\n", nw, d->n_pages, d->n_ops, d->n_defaults, d->n_stores);
  CHECK(d->n_ops == 883 && d->n_defaults == 16 && d->n_stores == 51);
  CHECK(d->n_pages == 16 && d->n_unknown_ops == 0 && d->n_duplicate_stores == 0 && d->n_bad_store_names == 0);
  CHECK(d->n_unresolved_links == 0 && d->n_extraction_links == 0);
  CHECK(d->version == 11 && d->options.version == 10);
  CHECK(d->n_page_names == d->n_pages);
  for (uint32_t p = 0; p < d->n_pages && p < d->n_page_names; p++) CHECK(!strcmp(d->page_names[p], d->pages[p].name));
  free(want);
  free(ol.p);
  free(ours.p);

  /* the class table: every class of the table equals the fixture's line of that class */
  int classes_checked = 0;
  for (int c = 0; c < wz4_class_count(); c++) {
    text one = { NULL, 0, 0 };
    dump_class(&one, wz4_class(c));
    one.p[one.n - 1] = 0;
    char head[256];
    snprintf(head, sizeof head, "class %s %s ", wz4_class(c)->name, wz4_type_name(wz4_class(c)->type));
    int found = 0;
    for (size_t i = 0; i < nfl; i++)
      if (starts(fl[i], head)) {
        char copy[8192];
        snprintf(copy, sizeof copy, "%s", fl[i]);
        strip_hw(copy);
        if (strcmp(copy, one.p)) {
          show_diff("class", copy, one.p);
          failures++;
        }
        found = 1;
        break;
      }
    if (!found) {
      printf("class %s of the table is not in the fixture\n", head);
      failures++;
    }
    classes_checked++;
    free(one.p);
  }
  printf("compared %d classes of the table with the original's\n", classes_checked);

  /* types: names and parents; conversions: the list and what MakeConversionTo picks for every pair */
  size_t nt = 0, nconv = 0, npairs = 0;
  for (size_t i = 0; i < nfl; i++) {
    char a[64], b[64], c[64];
    if (starts(fl[i], "type ") && sscanf(fl[i], "type %63s parent=%63s", a, b) == 2) {
      const int t = wz4_find_type(a);
      if (t < 0 || (!strcmp(b, "-") ? wz4__types[t].parent != -1 : strcmp(wz4_type_name(wz4__types[t].parent), b))) {
        printf("type %s: not as in the original\n", a);
        failures++;
      }
      if ((int)nt != t) {
        printf("type %s is not at the registration index %zu\n", a, nt);
        failures++;
      }
      nt++;
    } else if (starts(fl[i], "conversion ") && sscanf(fl[i], "conversion %63s %63s %63s", a, b, c) == 3) {
      const int cl = wz4__conversions[nconv];
      if (strcmp(wz4_class(cl)->name, a) || strcmp(wz4_type_name(wz4_class(cl)->inputs[0].type), b) || strcmp(wz4_type_name(wz4_class(cl)->type), c)) {
        printf("conversion %zu is not %s %s %s\n", nconv, a, b, c);
        failures++;
      }
      nconv++;
    } else if (starts(fl[i], "convert ") && sscanf(fl[i], "convert %63s %63s %63s", a, b, c) == 3) {
      const int cl = wz4_find_conversion(wz4_find_type(a), wz4_find_type(b));
      if (cl < 0 || strcmp(wz4_class(cl)->name, c)) {
        printf("convert %s -> %s: the original picks %s, the loader %s\n", a, b, c, cl < 0 ? "nothing" : wz4_class(cl)->name);
        failures++;
      }
      npairs++;
    }
  }
  CHECK(nt == (size_t)WZ4T_COUNT && nconv == (size_t)WZ4__NUM_CONVERSIONS);
  /* and no pair converts that the original does not: count the loader's */
  size_t ours_pairs = 0;
  for (int a = 0; a < WZ4T_COUNT; a++)
    for (int b = 0; b < WZ4T_COUNT; b++) ours_pairs += wz4_find_conversion(a, b) >= 0;
  CHECK(ours_pairs == npairs);
  printf("compared %zu types, %zu conversions, %zu conversion pairs\n", nt, nconv, npairs);
  return failures;
}

typedef struct histo {
  char key[136];
  int n;
} histo;

static int check_reachability(const wz4_doc *d, char **rl, size_t nrl, char **fl, size_t nfl)
{
  int failures = 0;
  const wz4_op *root = wz4_find_store(d, "root");
  CHECK(root != NULL);
  if (!root) return failures;
  uint8_t *marks = (uint8_t *)malloc(d->n_ops);
  const uint32_t reached = wz4_reachable(d, root, marks);

  /* the reachability numbers of tests/data/document_reachability.txt (tools/reach.py, which is a separate implementation) */
  int want_reached = 0, want_real = 0, want_classes = 0, in_table = 0;
  histo want[128];
  int nwant = 0;
  for (size_t i = 0; i < nrl; i++) {
    if (sscanf(rl[i], "reachable from root: %d", &want_reached) == 1) continue;
    if (sscanf(rl[i], "reachable non Load/Store/Nop ops: %d classes %d", &want_real, &want_classes) == 2) {
      in_table = 1;
      continue;
    }
    if (starts(rl[i], "unreachable")) break;
    int n;
    char cls[64], typ[64];
    if (in_table && sscanf(rl[i], " %d %63s %63s", &n, cls, typ) == 3 && nwant < 128) {
      snprintf(want[nwant].key, sizeof want[nwant].key, "%s %s", cls, typ);
      want[nwant++].n = n;
    }
  }
  CHECK(reached == (uint32_t)want_reached);

  /* the original's own flag (ConnectedToRoot, set by wDocument::Connect): the very same set of ops, not only the same counts */
  {
    uint8_t *theirs = (uint8_t *)calloc(d->n_ops, 1);
    uint32_t n_theirs = 0, declared = 0;
    for (size_t i = 0; i < nfl; i++) {
      unsigned p, k;
      if (sscanf(fl[i], "reach %u.%u", &p, &k) == 2 && starts(fl[i], "reach ") && p < d->n_pages && k < d->pages[p].n_ops) {
        theirs[d->pages[p].ops[k]->id] = 1;
        n_theirs++;
      } else if (sscanf(fl[i], "reachcount %u", &declared) == 1) {
        continue;
      }
    }
    uint32_t differ = 0;
    for (uint32_t i = 0; i < d->n_ops; i++) differ += (theirs[i] != 0) != (marks[i] != 0);
    printf("the original's ConnectedToRoot: %u ops (declared %u); ops where we differ: %u\n", n_theirs, declared, differ);
    CHECK(n_theirs == declared && n_theirs == reached && differ == 0);
    free(theirs);
  }
  histo got[128];
  int ngot = 0, real = 0;
  for (uint32_t i = 0; i < d->n_ops; i++) {
    if (!marks[i]) continue;
    const wz4_op *op = d->ops[i];
    if (!strcmp(op->class_name, "Load") || !strcmp(op->class_name, "Store") || !strcmp(op->class_name, "Nop") || !strcmp(op->class_name, "Comment")) continue;
    real++;
    char key[96];
    snprintf(key, sizeof key, "%s %s", op->class_name, op->type_name);
    int k = 0;
    while (k < ngot && strcmp(got[k].key, key)) k++;
    if (k == ngot && ngot < 128) {
      memcpy(got[ngot].key, key, sizeof key);
      got[ngot++].n = 0;
    }
    got[k].n++;
  }
  CHECK(real == want_real && ngot == want_classes);
  for (int i = 0; i < nwant; i++) {
    int k = 0;
    while (k < ngot && strcmp(got[k].key, want[i].key)) k++;
    if (k == ngot || got[k].n != want[i].n) {
      printf("reachable %s: expected %d, got %d\n", want[i].key, want[i].n, k == ngot ? 0 : got[k].n);
      failures++;
    }
  }
  printf("reachable from root: %u ops, %d without Load/Store/Nop, %d classes (expected: %d, %d, %d)\n", reached, real, ngot, want_reached, want_real,
         want_classes);

  /* the layout drift reachable ops stored with fewer words than their class has now, the tail comes from the defaults */
  int shorter = 0, longer = 0, with_tail_default_changed = 0, fewer_strings = 0, either = 0;
  for (uint32_t i = 0; i < d->n_ops; i++) {
    const wz4_op *op = d->ops[i];
    if (!marks[i] || !op->cls) continue;
    if (!strcmp(op->class_name, "Load") || !strcmp(op->class_name, "Store") || !strcmp(op->class_name, "Nop")) continue;
    if (op->stored_words < op->n_words) {
      shorter++;
      for (uint32_t k = op->stored_words; k < op->n_words; k++) {
        uint32_t def = 0;
        for (int q = 0; q < op->cls->n_defaults; q++)
          if ((uint32_t)op->cls->defaults[q].index == k) def = op->cls->defaults[q].value;
        if (op->words[k] != def) with_tail_default_changed++;
      }
    }
    if (op->stored_words > op->n_words) longer++;
    if (op->stored_strings < op->n_strings) fewer_strings++;
    if (op->stored_words < op->n_words || op->stored_strings < op->n_strings) either++;
  }
  printf("layout drift: %d reachable ops store fewer words than their class and %d fewer strings (%d ops in all), %d more words\n", shorter, fewer_strings,
         either, longer);
  CHECK(shorter == 83 && fewer_strings == 18 && either == 101 && longer == 0); /* 83 with words (Clip, ModLight, ...) + the 18 Renders */
  CHECK(with_tail_default_changed == 0);                                       /* the tail is exactly the class defaults */
  free(marks);
  return failures;
}

/* ---- damaged input ---- */

static uint32_t rng_state = 0xc0ffee11u;
static uint32_t rnd(void)
{
  rng_state ^= rng_state << 13;
  rng_state ^= rng_state >> 17;
  rng_state ^= rng_state << 5;
  return rng_state;
}

/* an exact-size copy: a read past the end is an error the sanitizer sees */
static unsigned char *exact_copy(const unsigned char *p, size_t n)
{
  unsigned char *c = (unsigned char *)malloc(n ? n : 1);
  if (c && n) memcpy(c, p, n);
  return c;
}


/* the structure a loaded document must have, whatever the input was */
static int validate(const wz4_doc *d)
{
  int bad = 0;
  const uint32_t total = d->n_ops + d->n_defaults;
  if ((d->n_ops && !d->ops) || (d->n_pages && !d->pages) || (d->n_stores && !d->stores) || (d->n_defaults && !d->defaults)) return 1;
  uint32_t seen = 0;
  for (uint32_t p = 0; p < d->n_pages; p++) {
    if (!d->pages[p].name) bad++;
    for (uint32_t i = 0; i < d->pages[p].n_ops; i++) {
      const wz4_op *op = d->pages[p].ops[i];
      if (op != d->ops[seen] || op->id != seen || op->page != (int32_t)p || op->index != (int32_t)i) bad++;
      seen++;
    }
  }
  if (seen != d->n_ops) bad++;
  for (uint32_t i = 0; i < total; i++) {
    const wz4_op *op = i < d->n_ops ? d->ops[i] : d->defaults[i - d->n_ops];
    if (!op || op->id != i || !op->name || !op->class_name || !op->type_name || !op->script) {
      bad++;
      continue;
    }
    if ((op->n_words && !op->words) || (op->n_strings && !op->strings) || (op->n_links && !op->links) || (op->n_inputs && !op->inputs)) bad++;
    if (op->cls &&
        (op->n_words != (uint32_t)op->cls->para_words || op->n_strings != (uint32_t)op->cls->para_strings || op->n_links != (uint32_t)op->cls->n_inputs))
      bad++;
    if (op->n_array && op->array_words && !op->array) bad++;
    for (uint32_t k = 0; k < op->n_strings; k++)
      if (!op->strings[k]) bad++;
    for (uint32_t k = 0; k < op->n_inputs; k++)
      if (!op->inputs[k] || op->inputs[k]->id >= d->n_ops) bad++;
    for (uint32_t k = 0; k < op->n_links; k++) {
      const wz4_link *l = &op->links[k];
      if (!l->name) bad++;
      if (l->target && (l->target->id >= total || strcmp(l->target->name, l->name))) bad++;
      if (l->def && l->def->id < d->n_ops) bad++;
    }
  }
  for (uint32_t i = 0; i < d->n_stores; i++) {
    if (!d->stores[i].op || strcmp(d->stores[i].name, d->stores[i].op->name)) bad++;
    if (i && strcmp(d->stores[i - 1].name, d->stores[i].name) > 0) bad++;
  }
  return bad;
}

static int hostile_failures;
#define HCHECK(c)                                                  \
  do {                                                             \
    if (!(c)) {                                                    \
      printf("%s:%d: check failed: %s\n", __FILE__, __LINE__, #c); \
      hostile_failures++;                                          \
    }                                                              \
  } while (0)

/* one load of damaged data: it must say what is wrong, or be a document that holds together */
static wz4_result try_load(const unsigned char *bytes, size_t n, int *ok_count)
{
  unsigned char *copy = exact_copy(bytes, n);
  wz4_doc *d = (wz4_doc *)(uintptr_t)1;
  wz4_error err;
  const wz4_result r = wz4_load(&d, copy, n, &err);
  if (r == WZ4_OK) {
    HCHECK(d != NULL && validate(d) == 0 && d->size == n);
    uint8_t *marks = (uint8_t *)malloc(d->n_ops + 1);
    const wz4_op *root = wz4_find_store(d, "root");
    if (root) HCHECK(wz4_reachable(d, root, marks) <= d->n_ops);
    free(marks);
    wz4_free(d);
    (*ok_count)++;
  } else {
    HCHECK(d == NULL && err.code == r && err.what && err.offset <= n && (int)r > 0 && (int)r <= (int)WZ4_ERR_OUT_OF_MEMORY);
  }
  free(copy);
  return r;
}

int suite_wz4_hostile(const unsigned char *doc, size_t size)
{
  hostile_failures = 0;
  int ok = 0;

  /* truncated: at every length near the start and the end, and at random ones: never a document */
  int cuts = 0;
  for (size_t n = 0; n < 400; n++, cuts++) HCHECK(try_load(doc, n, &ok) != WZ4_OK);
  for (size_t n = size - 400; n < size; n++, cuts++) HCHECK(try_load(doc, n, &ok) != WZ4_OK);
  for (int i = 0; i < 300; i++, cuts++) HCHECK(try_load(doc, rnd() % size, &ok) != WZ4_OK);
  HCHECK(ok == 0);
  /* longer: bytes after the end are refused */
  {
    unsigned char *longer = (unsigned char *)malloc(size + 4);
    memcpy(longer, doc, size);
    memset(longer + size, 0, 4);
    HCHECK(try_load(longer, size + 4, &ok) == WZ4_ERR_TRAILING);
    free(longer);
  }
  HCHECK(try_load(doc, size, &ok) == WZ4_OK && ok == 1);
  printf("truncated %d times: never accepted, always an error with an offset inside the data\n", cuts);

  /* mutated: random bytes, and whole 32-bit words set to the values that break counts and lengths */
  const uint32_t nasty[] = { 0u, 1u, 0x7fffffffu, 0x80000000u, 0xffffffffu, 0x00ffffffu, 0x10000u, 0x3c3c3c3cu, 0x3e3e3e3eu, 0x40008u };
  /* CUBE_FUZZ_ITERATIONS=200000 ./cube_tests wz4 for a long run */
  const char *env = getenv("CUBE_FUZZ_ITERATIONS");
  const int iterations = env && atoi(env) > 0 ? atoi(env) : 3000;
  int accepted = 0, errors[10] = { 0 };
  for (int i = 0; i < iterations; i++) {
    unsigned char *m = exact_copy(doc, size);
    const int edits = 1 + (int)(rnd() % 4);
    for (int e = 0; e < edits; e++) {
      if (rnd() % 2) {
        m[rnd() % size] = (unsigned char)rnd();
      } else {
        const size_t at = (rnd() % (size - 4)) & ~(size_t)3;
        const uint32_t v = nasty[rnd() % (sizeof nasty / sizeof nasty[0])];
        for (int b = 0; b < 4; b++) m[at + (size_t)b] = (unsigned char)(v >> (8 * b));
      }
    }
    int before = ok;
    const wz4_result r = try_load(m, size, &ok);
    if (ok > before)
      accepted++;
    else
      errors[(int)r]++;
    free(m);
  }
  printf("%d mutations: %d still documents; errors: truncated %d, format %d, version %d, limit %d, unsupported %d, trailing %d\n", iterations, accepted,
         errors[WZ4_ERR_TRUNCATED], errors[WZ4_ERR_FORMAT], errors[WZ4_ERR_VERSION], errors[WZ4_ERR_LIMIT], errors[WZ4_ERR_UNSUPPORTED],
         errors[WZ4_ERR_TRAILING]);
  HCHECK(errors[WZ4_ERR_FORMAT] > 0 && errors[WZ4_ERR_TRUNCATED] > 0 && errors[WZ4_ERR_LIMIT] + errors[WZ4_ERR_UNSUPPORTED] + errors[WZ4_ERR_TRAILING] > 0);
  HCHECK(accepted > 0); /* parameter words and positions are free: many mutations are fine documents */

  /* allocation failure: the k-th allocation fails, for every k at the start and a spread of the rest: an error, no leak, no crash */
  wz4_doc *d = NULL;
  alloc_fail_at = 1L << 40; /* never reached: it only makes the allocator count */
  alloc_count = 0;
  HCHECK(wz4_load(&d, doc, size, NULL) == WZ4_OK);
  const long n_alloc = alloc_count;
  wz4_free(d);
  alloc_fail_at = -1;
  HCHECK(alloc_live == 0 && n_alloc > 1000);
  int fails = 0;
  for (long k = 0; k < n_alloc; k += (k < 200 || k + 200 > n_alloc) ? 1 : 211) {
    alloc_fail_at = k;
    alloc_count = 0;
    d = (wz4_doc *)(uintptr_t)1;
    wz4_error err;
    const wz4_result r = wz4_load(&d, doc, size, &err);
    alloc_fail_at = -1;
    if (r != WZ4_ERR_OUT_OF_MEMORY || d != NULL || alloc_live != 0) {
      if (fails++ < 5) printf("allocation %ld of %ld failing: result %s, doc %p, %ld blocks live\n", k, n_alloc, wz4_result_string(r), (void *)d, alloc_live);
      if (r == WZ4_OK) wz4_free(d);
      alloc_live = 0;
    }
  }
  HCHECK(fails == 0);
  printf("a load makes %ld allocations; each of the first and last 200 and a spread of the rest failed in turn: error, nothing leaked\n", n_alloc);
  return hostile_failures;
}

int suite_wz4(int argc, char **argv)
{
  int failures = 0;
  if (argc < 3) {
    printf("usage: wz4 <assets dir> <data dir>\n");
    return 2;
  }
  size_t size = 0;
  unsigned char *doc = load_document(argv[1], &size, &failures);
  if (!doc) return 1;
  CHECK(size == 222280);

  char path[1024];
  size_t fsize = 0, rsize = 0;
  snprintf(path, sizeof path, "%s/oracle_doc.txt", argv[2]);
  char *fixture = (char *)read_file(path, &fsize);
  snprintf(path, sizeof path, "%s/document_reachability.txt", argv[2]);
  char *reach = (char *)read_file(path, &rsize);
  if (!fixture || !reach) {
    printf("cannot read the fixtures in %s\n", argv[2]);
    return 1;
  }
  lines fl = split(fixture), rl = split(reach);

  wz4_doc *d = NULL;
  wz4_error err;
  const wz4_result r = wz4_load(&d, doc, size, &err);
  if (r != WZ4_OK) {
    printf("wz4_load: %s (%s at byte %zu)\n", wz4_result_string(r), err.what, err.offset);
    return 1;
  }
  failures += check_dump(d, fl.p, fl.n);
  failures += check_reachability(d, rl.p, rl.n, fl.p, fl.n);
  wz4_free(d);
  free(fl.p);
  free(rl.p);
  free(fixture);
  free(reach);

  failures += suite_wz4_hostile(doc, size);
  free(doc);
  return failures ? 1 : 0;
}
