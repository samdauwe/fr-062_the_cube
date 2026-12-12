/* wz4_inventory: what is in a werkkzeug4 document, as the port's loader sees it (no SDL, no GL).
 *
 *   wz4_inventory <fr-062.pak | document.wz4> [--root NAME]
 *
 * Prints the options, the pages, the stores, the classes (all, and those the store `root` needs), the layout drift (ops stored with a
 * shorter layout than their class) and the loader's findings. Exit status: 0, 1 when the file cannot be loaded, 2 on a usage error.
 * The numbers are the ones the tests pin (tests/suites/wz4.c); this is the same data for the human. */
#define CCA_IMPLEMENTATION
#include <cube/core/cca.h>
#define PAK_IMPLEMENTATION
#include <cube/core/pak.h>
#define WZ4_IMPLEMENTATION
#include <cube/core/wz4.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char *read_file(const char *path, size_t *size)
{
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  unsigned char *d = NULL;
  long n = -1;
  if (fseek(f, 0, SEEK_END) == 0) n = ftell(f);
  if (n >= 0 && fseek(f, 0, SEEK_SET) == 0 && (d = (unsigned char *)malloc((size_t)n + 1)) != NULL) {
    if (fread(d, 1, (size_t)n, f) != (size_t)n) {
      free(d);
      d = NULL;
    } else {
      *size = (size_t)n;
    }
  }
  fclose(f);
  return d;
}

typedef struct histo {
  const char *cls, *type;
  unsigned all, reached, short_words, short_strings;
} histo;

static histo *bump(histo *h, size_t *n, const wz4_op *op)
{
  for (size_t i = 0; i < *n; i++)
    if (!strcmp(h[i].cls, op->class_name) && !strcmp(h[i].type, op->type_name)) return &h[i];
  h[*n].cls = op->class_name;
  h[*n].type = op->type_name;
  return &h[(*n)++];
}

static int by_count(const void *a, const void *b)
{
  const histo *x = (const histo *)a, *y = (const histo *)b;
  if (x->all != y->all) return x->all < y->all ? 1 : -1;
  return strcmp(x->cls, y->cls);
}

int main(int argc, char **argv)
{
  const char *file = NULL, *root_name = "root";
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--root") && i + 1 < argc)
      root_name = argv[++i];
    else if (argv[i][0] != '-' && !file)
      file = argv[i];
    else {
      fprintf(stderr, "usage: wz4_inventory <fr-062.pak | document.wz4> [--root NAME]\n");
      return 2;
    }
  }
  if (!file) {
    fprintf(stderr, "usage: wz4_inventory <fr-062.pak | document.wz4> [--root NAME]\n");
    return 2;
  }
  size_t size = 0;
  unsigned char *bytes = read_file(file, &size);
  if (!bytes) {
    fprintf(stderr, "wz4_inventory: cannot read %s\n", file);
    return 1;
  }
  pak p;
  uint8_t *doc_bytes = NULL;
  size_t doc_size = 0;
  int is_pak = 0;
  if (pak_open(&p, bytes, size) == PAK_OK) { /* a package: take its document */
    cca_result detail;
    const pak_entry *e = pak_find(&p, "fr-062_merged2.wz4");
    if (!e || pak_load(&p, e, &doc_bytes, &doc_size, &detail) != PAK_OK) {
      fprintf(stderr, "wz4_inventory: %s has no loadable document\n", file);
      pak_close(&p);
      free(bytes);
      return 1;
    }
    is_pak = 1;
  } else {
    doc_bytes = bytes;
    doc_size = size;
  }
  wz4_doc *d;
  wz4_error err;
  if (wz4_load(&d, doc_bytes, doc_size, &err) != WZ4_OK) {
    fprintf(stderr, "wz4_inventory: %s: %s (%s at byte %zu)\n", file, wz4_result_string(err.code), err.what, err.offset);
    if (is_pak) {
      pak_close(&p);
      free(doc_bytes);
    }
    free(bytes);
    return 1;
  }

  const wz4_options *o = &d->options;
  printf("document: %zu bytes, version %d, options version %d\n", doc_size, d->version, o->version);
  printf("options: project \"%s\", %dx%d, texture quality %d, lod %d, %d beats at %.4f beats/s, music \"%s\", start page \"%s\"\n", o->project_name,
         o->screen_x, o->screen_y, o->texture_quality, o->level_of_detail, o->beats, (double)o->beats_per_second / 65536.0, o->music_file, o->page_name);
  printf("ops: %u on %u pages, %u default ops, %u stores (%u bad names, %u duplicates), %u unknown classes\n", d->n_ops, d->n_pages, d->n_defaults, d->n_stores,
         d->n_bad_store_names, d->n_duplicate_stores, d->n_unknown_ops);
  printf("links: %u unresolved, %u extractions (not supported)\n", d->n_unresolved_links, d->n_extraction_links);

  const wz4_op *root = wz4_find_store(d, root_name);
  uint8_t *marks = (uint8_t *)calloc(d->n_ops ? d->n_ops : 1, 1);
  uint32_t reached = 0;
  if (root)
    reached = wz4_reachable(d, root, marks);
  else
    printf("no store called \"%s\": nothing is reachable\n", root_name);
  printf("reachable from \"%s\": %u ops\n", root_name, reached);

  printf("\npages (ops, reachable):\n");
  for (uint32_t pg = 0; pg < d->n_pages; pg++) {
    unsigned r = 0;
    for (uint32_t i = 0; i < d->pages[pg].n_ops; i++) r += marks[d->pages[pg].ops[i]->id];
    printf("  %-26s %4u %4u%s\n", d->pages[pg].name, d->pages[pg].n_ops, r, d->pages[pg].is_tree ? "  (tree)" : "");
  }

  histo *h = (histo *)calloc(d->n_ops ? d->n_ops : 1, sizeof *h);
  size_t nh = 0;
  unsigned drift_words = 0, drift_strings = 0;
  for (uint32_t i = 0; i < d->n_ops; i++) {
    const wz4_op *op = d->ops[i];
    histo *e = bump(h, &nh, op);
    e->all++;
    if (marks[i]) e->reached++;
    if (op->cls && op->stored_words < op->n_words) {
      e->short_words++;
      if (marks[i]) drift_words++;
    }
    if (op->cls && op->stored_strings < op->n_strings) {
      e->short_strings++;
      if (marks[i]) drift_strings++;
    }
  }
  qsort(h, nh, sizeof *h, by_count);
  printf("\nclasses (%zu): all, reachable, stored with fewer words, with fewer strings\n", nh);
  for (size_t i = 0; i < nh; i++) printf("  %5u %5u %5u %5u  %-24s %s\n", h[i].all, h[i].reached, h[i].short_words, h[i].short_strings, h[i].cls, h[i].type);
  printf("\nlayout drift among the reachable ops: %u with fewer words, %u with fewer strings (their tails hold the class defaults)\n", drift_words,
         drift_strings);

  free(h);
  free(marks);
  wz4_free(d);
  if (is_pak) {
    pak_close(&p);
    free(doc_bytes);
  }
  free(bytes);
  return 0;
}
