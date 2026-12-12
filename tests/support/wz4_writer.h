/* A test-only writer of werkkzeug4 documents: the mirror of what wz4.h reads, written from the original's Serialize_ functions
 * (wDocument, wPage, wOp, wDocOptions in wz4lib/doc.cpp; strings and headers of base/serialize.cpp). The tests build documents the real one
 * does not contain: other versions, odd wirings, hostile counts. */
#ifndef WZ4_WRITER_H_INCLUDED
#define WZ4_WRITER_H_INCLUDED

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct wbuf {
  uint8_t *p;
  size_t n, cap;
} wbuf;

static void w_put(wbuf *b, const void *src, size_t n)
{
  if (b->n + n > b->cap) {
    b->cap = (b->n + n) * 2 + 64;
    b->p = (uint8_t *)realloc(b->p, b->cap);
  }
  memcpy(b->p + b->n, src, n);
  b->n += n;
}
static void w_u32(wbuf *b, uint32_t v)
{
  const uint8_t x[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
  w_put(b, x, 4);
}
static void w_s32(wbuf *b, int32_t v) { w_u32(b, (uint32_t)v); }
static void w_align(wbuf *b)
{
  while (b->n & 3) {
    const uint8_t z = 0;
    w_put(b, &z, 1);
  }
}
/* a string of 16-bit units given as UTF-16 (the unit array), or plain ASCII with w_str */
static void w_units(wbuf *b, const uint16_t *u, size_t n)
{
  w_s32(b, (int32_t)n);
  for (size_t i = 0; i < n; i++) {
    const uint8_t x[2] = { (uint8_t)u[i], (uint8_t)(u[i] >> 8) };
    w_put(b, x, 2);
  }
  w_align(b);
}
static void w_str(wbuf *b, const char *s)
{
  const size_t n = strlen(s);
  uint16_t *u = (uint16_t *)malloc((n + 1) * sizeof(uint16_t));
  for (size_t i = 0; i < n; i++) u[i] = (uint8_t)s[i];
  w_units(b, u, n);
  free(u);
}
static void w_header(wbuf *b, uint32_t id, int32_t version)
{
  w_align(b);
  w_u32(b, 0x3c3c3c3cu);
  w_u32(b, id);
  w_s32(b, version);
}
static void w_footer(wbuf *b) { w_u32(b, 0x3e3e3e3eu); }

enum { SW_ID_DOC = 0x40007, SW_ID_OP = 0x40008, SW_ID_OPTIONS = 0x2001f };

struct sw_op;
typedef struct sw_link {
  const char *name;
  int select;
  const struct sw_op *def;
} sw_link;

typedef struct sw_op {
  const char *name, *cls, *type;
  int ver; /* 0: the default, 11 */
  uint32_t nwords;
  const uint32_t *words;
  int nstr;
  const char *const *str;
  int nlinks;
  sw_link links[4];
  int aw, nent; /* array: words per entry (as stored), entries */
  const uint32_t *array;
  const char *script;
  int nparas;
} sw_op;

typedef struct sw_placed {
  int x, y, w, h, bypass, hide;
  sw_op op;
} sw_placed;

typedef struct sw_page {
  const char *name;
  int is_tree;
  int n;
  const sw_placed *ops;
} sw_page;

typedef struct sw_doc {
  int ver;    /* 0: 11 */
  int optver; /* 0: 10 */
  int n_pages;
  const sw_page *pages;
  int n_includes;
  int tree_ops_on_page0; /* claim tree ops (unsupported) */
  int importcount;
  int n_page_names;
  const char *const *page_names;
  int trailing; /* extra zero bytes after the end */
} sw_doc;

static void sw_write_op(wbuf *b, const sw_op *o)
{
  const int ver = o->ver ? o->ver : 11;
  w_header(b, SW_ID_OP, ver);
  if (ver) {
    w_str(b, o->name ? o->name : "");
    w_str(b, o->cls);
    w_str(b, o->type);
    if (ver >= 12) w_u32(b, 0);
    w_s32(b, (int32_t)o->nwords);
    for (uint32_t i = 0; i < o->nwords; i++) w_u32(b, o->words[i]);
    w_s32(b, o->nstr);
    for (int i = 0; i < o->nstr; i++) w_str(b, o->str[i]);
    if (ver >= 3) {
      w_s32(b, o->nlinks);
      for (int i = 0; i < o->nlinks; i++) {
        w_str(b, o->links[i].name ? o->links[i].name : "");
        w_s32(b, o->links[i].select);
        if (ver >= 4) {
          w_s32(b, o->links[i].def != NULL);
          if (o->links[i].def) sw_write_op(b, o->links[i].def);
        }
      }
    }
    if (ver >= 5) {
      w_s32(b, o->aw);
      w_s32(b, o->nent);
      for (int i = 0; i < o->nent * o->aw; i++) w_u32(b, o->array ? o->array[i] : 0);
    }
    if (ver == 6) w_s32(b, 0);
    if (ver >= 8) {
      w_s32(b, 0);
      w_str(b, o->script ? o->script : "");
    }
    if (ver >= 9) {
      w_s32(b, o->nparas);
      for (int i = 0; i < o->nparas; i++)
        for (int k = 0; k < 4; k++) w_s32(b, i * 4 + k);
      if (ver >= 10)
        for (int i = 0; i < o->nparas; i++) w_str(b, "p");
    }
  }
  if (ver >= 11) w_footer(b);
}

static void sw_write_options(wbuf *b, int v)
{
  w_header(b, SW_ID_OPTIONS, v);
  if (v) {
    w_str(b, "c:/proj");
    if (v >= 2) w_str(b, "proj");
    if (v >= 11) {
      w_s32(b, 7);
      w_s32(b, 8);
    }
    if (v >= 3) w_s32(b, 0);
    if (v >= 4) w_s32(b, 2);
    if (v >= 5) {
      w_s32(b, 0x20000);
      w_str(b, "music.ogg");
    }
    if (v >= 10) w_s32(b, 4);
    if (v >= 9) w_s32(b, 64);
    if (v >= 6) {
      w_s32(b, 1280);
      w_s32(b, 720);
    }
    if (v >= 7) w_str(b, "pg");
    if (v >= 8) w_str(b, "pack");
    if (v >= 12)
      for (int i = 0; i < 128; i++) w_u32(b, 0x3f800000u);
    if (v >= 13) {
      w_s32(b, 48000);
      w_s32(b, 1);
      w_s32(b, 2);
      w_s32(b, 16);
      w_u32(b, 0x42f00000u);
      w_s32(b, 32);
      w_u32(b, 0x43000000u);
    }
    if (v >= 14) w_s32(b, 5);
    if (v >= 15) {
      w_s32(b, 1);
      w_str(b, "code");
      w_str(b, "store");
      w_u32(b, 0x42f00000u);
      w_s32(b, 12);
      w_s32(b, 3);
      if (v >= 16) w_str(b, "song");
    }
    w_footer(b);
  }
}

/* wDocument::Serialize_ */
static void sw_write(wbuf *b, const sw_doc *d)
{
  const int ver = d->ver ? d->ver : 11, optver = d->optver ? d->optver : 10;
  w_header(b, SW_ID_DOC, ver);
  if (ver >= 12) sw_write_options(b, optver);
  w_s32(b, d->n_pages);
  for (int p = 0; p < d->n_pages; p++) {
    w_s32(b, d->pages[p].n);
    if (ver >= 6) w_s32(b, p == 0 ? d->tree_ops_on_page0 : 0);
    if (ver >= 8) {
      w_s32(b, 0);
      w_s32(b, 0);
    }
    if (ver >= 10) w_s32(b, 0);
  }
  w_s32(b, d->importcount);
  if (ver >= 4 && ver < 12) sw_write_options(b, optver);
  for (int p = 0; p < d->n_pages; p++) {
    const sw_page *pg = &d->pages[p];
    w_str(b, pg->name);
    if (ver >= 6) w_s32(b, pg->is_tree);
    if (ver >= 7) {
      w_s32(b, 0);
      w_s32(b, 0);
    }
    for (int i = 0; i < pg->n; i++) {
      const sw_placed *o = &pg->ops[i];
      w_s32(b, o->x);
      w_s32(b, o->y);
      w_s32(b, o->w);
      w_s32(b, o->h);
      if (ver >= 5) {
        w_s32(b, o->bypass);
        w_s32(b, o->hide);
      }
      sw_write_op(b, &o->op);
    }
  }
  if (ver >= 2)
    for (int i = 0; i < d->importcount; i++) {
      w_str(b, "a");
      w_str(b, "b");
      if (ver >= 3) w_s32(b, 1);
    }
  if (ver >= 9) {
    w_s32(b, d->n_includes);
    for (int i = 0; i < d->n_includes; i++) w_str(b, "inc.wz4");
  }
  if (ver >= 11) {
    w_s32(b, d->n_page_names);
    for (int i = 0; i < d->n_page_names; i++) w_str(b, d->page_names[i]);
  }
  for (int i = 0; i < d->trailing; i++) {
    const uint8_t z = 0;
    w_put(b, &z, 1);
  }
}

#endif
