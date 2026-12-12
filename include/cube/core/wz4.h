/* wz4.h - loader of the werkkzeug4 document (.wz4) - single-header C99 library (stb style)

   The production is one document: pages of operators ("ops") laid out on a grid, wired by position (a stack page connects an op to the ops
   that end on the row above it, wz4lib/doc.cpp wDocument::ConnectStack) and by name (Store ops publish a result, Load ops and links use it).
   This header reads the file the way the original does (wDocument/wPage/wOp/wDocOptions::Serialize_ over sReader, base/serialize.cpp) and
   rebuilds what the original's wDocument::Connect rebuilds: the stack inputs and the resolved links. It does not run anything.

   FIDELITY. Every rule below is the original's, checked against a dump of the original code (tests/data/oracle_doc.txt, made by tools/oracle):
     * an op is created from its class (generated table, classes.inc) with the class's defaults, and the stored words are then written over
       the front of it. A document written by an older editor stores fewer words than the class has now: the tail keeps the defaults
       (101 of the 336 ops the production uses). A longer record is cut. The same holds for strings and array entries (zero tail).
     * names (op, class, type, link, page) are 64 units at most (wDocName = sString<64>): the rest is skipped. Strings are UTF-16 in the
       file and UTF-8 here, cut at the first NUL like the original's text buffers.
     * comments take no part in the wiring; a hidden op is no input; a bypassed op is replaced by its first input (and dropped without one).
     * a Store is any op with a name that is not empty, does not start with ';', and is not a Comment, whose name is a C-style name
       (letters, digits, '_' and '-', with ':' and '.' as separators). A link resolves when its method selected "link".
     * the conversion between two types is the first registered class whose input accepts the type (MakeTexture2 is moved to the front,
       as wz4player/main.cpp does), with the type hierarchy of the original.

   DELIBERATE DIFFERENCES. The input is untrusted: every count and offset is checked against the buffer before anything is allocated (the
   original asserts or reads out of bounds), sizes are capped (WZ4_MAX_*), a document that does not end exactly where its last field ends
   is refused. Not supported, and reported as such instead of being guessed: tree pages with ops (the production has none), included
   documents, extraction links ("store:filter", kept in wz4_link.extract), class not in the table (the op is kept raw, cls == NULL).
   Shell switches are all off.

   USAGE
     In exactly one translation unit:

         #define WZ4_IMPLEMENTATION
         #include <cube/core/wz4.h>

     wz4_doc *doc;
     wz4_error err;
     if (wz4_load(&doc, bytes, size, &err) != WZ4_OK) { ... err.what at byte err.offset ... }
     ... doc->pages[i].ops[j] ... wz4_find_store(doc, "root") ...
     wz4_free(doc);

   CONFIGURATION (before including the implementation)
     WZ4_STATIC            make every API function static
     WZ4_MALLOC/WZ4_FREE   replace the allocator
*/
#ifndef WZ4_H_INCLUDED
#define WZ4_H_INCLUDED

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef WZ4_API
#ifdef WZ4_STATIC
#define WZ4_API static
#else
#define WZ4_API extern
#endif
#endif

/* limits: the production has 16 pages, 203 ops on the biggest, 883 in all, nesting of 1 */
#define WZ4_NAME_UNITS   64 /* a wDocName; 63 units are kept */
#define WZ4_MAX_PAGES    1024
#define WZ4_MAX_PAGE_OPS 16384
#define WZ4_MAX_OPS      131072  /* all page ops of a document */
#define WZ4_MAX_DEPTH    4       /* default ops inside default ops */
#define WZ4_MAX_EDGES    1048576 /* stack connections of a document */
#define WZ4_MAX_ARRAY    1048576 /* entries of an op's parameter array */
#define WZ4_MAX_MEMORY   (256u << 20)

typedef enum wz4_result {
  WZ4_OK = 0,
  WZ4_ERR_ARGUMENT,
  WZ4_ERR_TRUNCATED,   /* the data ends inside a field */
  WZ4_ERR_FORMAT,      /* a marker, id, count or string length is wrong */
  WZ4_ERR_VERSION,     /* newer than the original reads (document 12, op 12, options 16) */
  WZ4_ERR_LIMIT,       /* a WZ4_MAX_* limit */
  WZ4_ERR_UNSUPPORTED, /* valid, but uses something this loader does not implement (see above) */
  WZ4_ERR_TRAILING,    /* bytes remain after the last field */
  WZ4_ERR_OUT_OF_MEMORY
} wz4_result;

typedef struct wz4_error {
  wz4_result code;
  size_t offset;    /* where in the data it went wrong */
  const char *what; /* a static string */
} wz4_error;

/* ---- the classes (generated: tools/gen_classes.py, from the original) ---- */

/* wClass::Flags */
enum {
  WZ4_CF_VARARGS = 0x1,
  WZ4_CF_LOAD = 0x4,
  WZ4_CF_STORE = 0x8,
  WZ4_CF_HIDE = 0x40,
  WZ4_CF_CONVERSION = 0x80,
  WZ4_CF_COMMENT = 0x20000,
  WZ4_CF_CALL = 0x40000,
  WZ4_CF_INPUT = 0x80000,
  WZ4_CF_LOOP = 0x100000,
  WZ4_CF_SHELLSWITCH = 0x400000,
  WZ4_CF_TYPEFROMINPUT = 0x800000
};

/* wClassInputInfo::Flags */
enum {
  WZ4_CIF_METHODMASK = 0x7,
  WZ4_CIF_INPUT = 0,  /* always an input */
  WZ4_CIF_LINK = 1,   /* always a link */
  WZ4_CIF_BOTH = 2,   /* the next input, or a link */
  WZ4_CIF_CHOOSE = 3, /* a specific input, or a link */
  WZ4_CIF_ANIM = 4,
  WZ4_CIF_OPTIONAL = 0x10,
  WZ4_CIF_WEAK = 0x20
};

enum { WZ4_FIELD_INT, WZ4_FIELD_UINT, WZ4_FIELD_FLOAT };
enum { WZ4_ANIM_INT, WZ4_ANIM_FLOAT, WZ4_ANIM_COLOR };

typedef struct wz4_type_info {
  const char *name;
  int parent; /* index of the parent type, -1 for none (everything derives from AnyType) */
} wz4_type_info;

typedef struct wz4_defword {
  int index;
  uint32_t value;
} wz4_defword; /* a parameter word SetDefaults() makes non-zero */
typedef struct wz4_defstr {
  int index;
  const char *text;
} wz4_defstr; /* a string parameter that is not empty by default */

typedef struct wz4_input_info {
  int type;
  uint32_t flags;    /* WZ4_CIF_* */
  int default_class; /* index of the class of the default op, -1 for none */
  const char *name;
} wz4_input_info;

typedef struct wz4_field_info { /* the layout of the parameter words, from the struct wz4ops generated */
  const char *name;
  int kind;                     /* WZ4_FIELD_* */
  int word;                     /* first word */
  int words;                    /* a vector or array has several */
} wz4_field_info;

/* what a node binds for its script (the generated Anim<Class>::Bind): the lower-cased symbol, its type, element count and first parameter word */
typedef struct wz4_anim_info {
  const char *symbol;
  int kind; /* WZ4_ANIM_* */
  int count;
  int word;
} wz4_anim_info;

typedef struct wz4_class_info {
  const char *name;
  int type;       /* output type */
  uint32_t flags; /* WZ4_CF_* */
  int para_words, para_strings, array_words;
  int n_inputs;
  const wz4_input_info *inputs;
  int n_defaults;
  const wz4_defword *defaults;
  int n_str_defaults;
  const wz4_defstr *str_defaults;
  int n_fields;
  const wz4_field_info *fields;
  int n_anims;
  const wz4_anim_info *anims; /* the parameters its script can read and write (empty for classes without animation) */
} wz4_class_info;

#include <cube/core/wz4/class_ids.inc> /* WZ4T_<type> and WZ4C_<type>_<class>: indices into the tables */

WZ4_API int wz4_class_count(void);
WZ4_API const wz4_class_info *wz4_class(int index);             /* NULL when out of range */
WZ4_API int wz4_find_class(const char *name, const char *type); /* the index, or -1: the pair must exist */
WZ4_API const char *wz4_type_name(int type);
WZ4_API int wz4_find_type(const char *name);
WZ4_API int wz4_type_is(int type, int ancestor); /* type == ancestor, or derives from it */
/* wOp::MakeConversionTo: the class that converts `from` to `to`, or -1 */
WZ4_API int wz4_find_conversion(int from_type, int to_type);

/* ---- the document ---- */

typedef struct wz4_op wz4_op;

typedef struct wz4_link {
  const char *name;    /* the store it names ("" for none) */
  int32_t select;      /* 0 the next input, 1 the link, 2 empty, 3.. a specific input */
  wz4_op *def;         /* the default op, used when nothing is connected (owned by the document), or NULL */
  wz4_op *target;      /* the store of `name` when select == 1; NULL otherwise or when there is none */
  const char *extract; /* the part after ':' of a name like "store:filter" (an extraction: not supported), else NULL */
} wz4_link;

struct wz4_op {
  const char *name;       /* the store name, "" for none */
  const char *class_name; /* as stored in the file */
  const char *type_name;
  int class_index;        /* into the table, or -1: the class is not known (cls == NULL, the stored words are kept as they are) */
  const wz4_class_info *cls;
  int32_t x, y, w, h;     /* position on the page grid */
  int32_t bypass, hide;
  int32_t page;           /* -1 for a default op */
  int32_t index;          /* in the page; for a default op the index of the op that owns it */
  uint32_t id;            /* page ops 0..n_ops-1 in file order, then the default ops: dense, for marking */
  uint32_t n_words;       /* cls->para_words (the stored count for an unknown class) */
  uint32_t *words;
  uint32_t stored_words;  /* how many the file had: fewer means the tail holds defaults, more means it was cut */
  uint32_t n_strings;
  const char **strings;
  uint32_t stored_strings;
  uint32_t n_links;     /* the class's inputs */
  wz4_link *links;
  uint32_t array_words; /* words per entry: cls->array_words */
  uint32_t n_array;
  uint32_t *array;      /* n_array * array_words, row by row */
  uint32_t stored_array_words;
  const char *script;   /* the op's script source (a different thing from the animation script in a string parameter) */
  uint32_t n_script_paras;
  const struct wz4_script_para *script_paras;
  uint32_t n_inputs; /* the stack wiring: after bypass and hide, ordered left to right */
  wz4_op **inputs;
};

typedef struct wz4_script_para {
  int32_t v[4];
  const char *s;
} wz4_script_para;

typedef struct wz4_page {
  const char *name;
  int32_t is_tree;
  uint32_t n_ops;
  wz4_op **ops;
} wz4_page;

typedef struct wz4_bpm_segment {
  int32_t beats;
  float bpm;
} wz4_bpm_segment;
typedef struct wz4_hidden_part {
  const char *code, *store;
  float bpm;
  int32_t last_beat, flags;
  const char *song;
} wz4_hidden_part;

typedef struct wz4_options { /* wDocOptions; what an older version does not store has the original's default */
  int32_t version;
  const char *project_path, *project_name, *music_file, *page_name, *packfiles;
  int32_t project_id, site_id, texture_quality, level_of_detail;
  int32_t beats_per_second; /* 16.16 fixed point */
  int32_t beat_start, beats, screen_x, screen_y, sample_rate, variable_bpm, dialog_flags;
  uint32_t n_bpm_segments;
  wz4_bpm_segment *bpm_segments;
  uint32_t n_hidden_parts;
  wz4_hidden_part *hidden_parts;
} wz4_options;

typedef struct wz4_store {
  const char *name;
  wz4_op *op;
} wz4_store;

typedef struct wz4_doc {
  int32_t version;
  wz4_options options;
  uint32_t n_pages;
  wz4_page *pages;
  uint32_t n_ops;      /* page ops */
  wz4_op **ops;        /* all of them, in file order */
  uint32_t n_defaults; /* default ops of the links of the page ops (what the original's wDocument::AllOps adds) */
  wz4_op **defaults;
  uint32_t n_stores;   /* sorted by name */
  wz4_store *stores;
  uint32_t n_duplicate_stores, n_bad_store_names, n_unresolved_links, n_extraction_links, n_unknown_ops;
  uint32_t n_page_names; /* the page order list at the end of the file (version 11) */
  const char **page_names;
  size_t size;           /* bytes of the document: the whole input */
  void *priv_blocks;     /* the arena: everything above is owned by it */
  size_t priv_bytes;
} wz4_doc;

WZ4_API const char *wz4_result_string(wz4_result r);
/* err may be NULL. On failure *out is NULL. */
WZ4_API wz4_result wz4_load(wz4_doc **out, const void *data, size_t size, wz4_error *err);
WZ4_API void wz4_free(wz4_doc *doc);

WZ4_API wz4_op *wz4_find_store(const wz4_doc *doc, const char *name); /* the op of a store name ("name:filter" is not resolved) or NULL */
/* The page ops that `root` needs: its inputs and the targets of its links, transitively (default ops are not followed). marks[] has
   doc->n_ops entries, which are set to 1 for the ops reached; returns how many. */
WZ4_API uint32_t wz4_reachable(const wz4_doc *doc, const wz4_op *root, uint8_t *marks);

static inline float wz4_word_float(uint32_t w)
{
  union {
    uint32_t u;
    float f;
  } c;
  c.u = w;
  return c.f;
}

#ifdef __cplusplus
}
#endif
#endif /* WZ4_H_INCLUDED */

#ifdef WZ4_IMPLEMENTATION
#ifndef WZ4_IMPLEMENTATION_DONE
#define WZ4_IMPLEMENTATION_DONE

#include <stdlib.h>
#include <string.h>

#ifndef WZ4_MALLOC
#define WZ4_MALLOC(n) malloc(n)
#define WZ4_FREE(p)   free(p)
#endif

#include <cube/core/wz4/classes.inc>

/* ---- the tables ---- */

WZ4_API int wz4_class_count(void) { return WZ4C_COUNT; }
WZ4_API const wz4_class_info *wz4_class(int index) { return index >= 0 && index < WZ4C_COUNT ? &wz4__classes[index] : NULL; }
WZ4_API const char *wz4_type_name(int type) { return type >= 0 && type < WZ4T_COUNT ? wz4__types[type].name : NULL; }

WZ4_API int wz4_find_type(const char *name)
{
  for (int i = 0; name && i < WZ4T_COUNT; i++)
    if (!strcmp(wz4__types[i].name, name)) return i;
  return -1;
}

WZ4_API int wz4_find_class(const char *name, const char *type)
{
  const int t = wz4_find_type(type);
  if (t < 0 || !name) return -1;
  for (int i = 0; i < WZ4C_COUNT; i++)
    if (wz4__classes[i].type == t && !strcmp(wz4__classes[i].name, name)) return i;
  return -1;
}

WZ4_API int wz4_type_is(int type, int ancestor)
{
  for (int guard = 0; type >= 0 && type < WZ4T_COUNT && guard <= WZ4T_COUNT; guard++) {
    if (type == ancestor) return 1;
    type = wz4__types[type].parent;
  }
  return 0;
}

WZ4_API int wz4_find_conversion(int from_type, int to_type)
{
  for (int i = 0; i < WZ4__NUM_CONVERSIONS; i++) {
    const wz4_class_info *c = &wz4__classes[wz4__conversions[i]];
    if (wz4_type_is(c->type, to_type) && wz4_type_is(from_type, c->inputs[0].type)) return wz4__conversions[i];
  }
  return -1;
}

WZ4_API const char *wz4_result_string(wz4_result r)
{
  switch (r) {
  case WZ4_OK: return "ok";
  case WZ4_ERR_ARGUMENT: return "bad argument";
  case WZ4_ERR_TRUNCATED: return "the document ends inside a field";
  case WZ4_ERR_FORMAT: return "not a valid document";
  case WZ4_ERR_VERSION: return "a newer version than this loader reads";
  case WZ4_ERR_LIMIT: return "a size limit of the loader is exceeded";
  case WZ4_ERR_UNSUPPORTED: return "uses a feature this loader does not implement";
  case WZ4_ERR_TRAILING: return "bytes remain after the end of the document";
  case WZ4_ERR_OUT_OF_MEMORY: return "out of memory";
  }
  return "unknown error";
}

/* ---- the arena: one block per allocation, all freed with the document ---- */

typedef struct wz4__block {
  struct wz4__block *next;
  uint64_t pad;
} wz4__block;

static const uint32_t wz4__nothing[2]; /* what an allocation of no bytes returns: it is never written */

static void *wz4__alloc(wz4_doc *d, size_t n)
{
  if (!n) return (void *)wz4__nothing;
  if (n > WZ4_MAX_MEMORY || d->priv_bytes + n > WZ4_MAX_MEMORY) return NULL;
  wz4__block *b = (wz4__block *)WZ4_MALLOC(sizeof *b + n);
  if (!b) return NULL;
  b->next = (wz4__block *)d->priv_blocks;
  d->priv_blocks = b;
  d->priv_bytes += n + sizeof *b;
  memset(b + 1, 0, n);
  return b + 1;
}

static void *wz4__alloc_array(wz4_doc *d, size_t count, size_t size)
{
  if (size && count > WZ4_MAX_MEMORY / size) return NULL;
  return wz4__alloc(d, count * size);
}

WZ4_API void wz4_free(wz4_doc *doc)
{
  if (!doc) return;
  wz4__block *b = (wz4__block *)doc->priv_blocks;
  while (b) {
    wz4__block *next = b->next;
    WZ4_FREE(b);
    b = next;
  }
  WZ4_FREE(doc);
}

/* ---- UTF-16 to UTF-8 ---- */

static uint32_t wz4__unit(const uint8_t *p, size_t i) { return (uint32_t)p[2 * i] | (uint32_t)p[2 * i + 1] << 8; }

/* encodes units until the first NUL; writes when out is not NULL; returns the length in bytes */
static size_t wz4__utf8(const uint8_t *p, size_t units, char *out)
{
  size_t n = 0;
  for (size_t i = 0; i < units; i++) {
    uint32_t c = wz4__unit(p, i);
    if (!c) break;
    if (c >= 0xd800 && c < 0xdc00 && i + 1 < units && wz4__unit(p, i + 1) >= 0xdc00 && wz4__unit(p, i + 1) < 0xe000) {
      c = 0x10000u + ((c - 0xd800u) << 10) + (wz4__unit(p, i + 1) - 0xdc00u);
      i++;
    } else if (c >= 0xd800 && c < 0xe000) {
      c = 0xfffd; /* a lone surrogate */
    }
    unsigned char b[4];
    size_t k;
    if (c < 0x80) {
      b[0] = (unsigned char)c;
      k = 1;
    } else if (c < 0x800) {
      b[0] = (unsigned char)(0xc0 | (c >> 6));
      b[1] = (unsigned char)(0x80 | (c & 63));
      k = 2;
    } else if (c < 0x10000) {
      b[0] = (unsigned char)(0xe0 | (c >> 12));
      b[1] = (unsigned char)(0x80 | ((c >> 6) & 63));
      b[2] = (unsigned char)(0x80 | (c & 63));
      k = 3;
    } else {
      b[0] = (unsigned char)(0xf0 | (c >> 18));
      b[1] = (unsigned char)(0x80 | ((c >> 12) & 63));
      b[2] = (unsigned char)(0x80 | ((c >> 6) & 63));
      b[3] = (unsigned char)(0x80 | (c & 63));
      k = 4;
    }
    if (out) memcpy(out + n, b, k);
    n += k;
  }
  return n;
}

/* ---- the reader: sticky error, every read checked ---- */

typedef struct wz4__reader {
  const uint8_t *d;
  size_t size, pos;
  wz4_doc *doc;
  wz4_result err;
  size_t err_pos;
  const char *what;
} wz4__reader;

static void wz4__fail(wz4__reader *r, wz4_result e, const char *what)
{
  if (r->err == WZ4_OK) {
    r->err = e;
    r->err_pos = r->pos;
    r->what = what;
  }
}

/* record the error and leave the (void) reader function */
#define WZ4__BAIL(r, e, what)    \
  do {                           \
    wz4__fail((r), (e), (what)); \
    return;                      \
  } while (0)

static uint32_t wz4__u32(wz4__reader *r)
{
  if (r->err) return 0;
  if (r->size - r->pos < 4) {
    wz4__fail(r, WZ4_ERR_TRUNCATED, "the data ends inside a 32-bit value");
    return 0;
  }
  const uint8_t *p = r->d + r->pos;
  r->pos += 4;
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int32_t wz4__s32(wz4__reader *r) { return (int32_t)wz4__u32(r); }

static void wz4__align(wz4__reader *r)
{
  if (r->err) return;
  const size_t to = (r->pos + 3) & ~(size_t)3;
  if (to > r->size) {
    r->pos = r->size;
    wz4__fail(r, WZ4_ERR_TRUNCATED, "the data ends in the padding");
    return;
  }
  r->pos = to;
}

static size_t wz4__remaining(const wz4__reader *r) { return r->size - r->pos; }

/* a count of items that take at least `min_bytes` each (0: they may take none), not above `limit` */
static uint32_t wz4__count(wz4__reader *r, size_t min_bytes, uint32_t limit, const char *what)
{
  const int32_t n = wz4__s32(r);
  if (r->err) return 0;
  if (n < 0) {
    wz4__fail(r, WZ4_ERR_FORMAT, what);
    return 0;
  }
  if ((uint32_t)n > limit) {
    wz4__fail(r, WZ4_ERR_LIMIT, what);
    return 0;
  }
  if (min_bytes && (size_t)n > wz4__remaining(r) / min_bytes) {
    wz4__fail(r, WZ4_ERR_TRUNCATED, what);
    return 0;
  }
  return (uint32_t)n;
}

/* a string: i32 length in units, the units, padding. Only the first `keep` units are used (0: all). Returns "" on failure. */
static const char *wz4__string(wz4__reader *r, uint32_t keep)
{
  const int32_t n = wz4__s32(r);
  if (r->err) return "";
  if (n < 0) {
    wz4__fail(r, WZ4_ERR_FORMAT, "a string has a negative length");
    return "";
  }
  if ((size_t)n > wz4__remaining(r) / 2) {
    wz4__fail(r, WZ4_ERR_TRUNCATED, "a string is longer than the data");
    return "";
  }
  const uint8_t *p = r->d + r->pos;
  const size_t used = keep && (uint32_t)n > keep ? keep : (size_t)n;
  r->pos += (size_t)n * 2;
  wz4__align(r);
  if (r->err) return "";
  const size_t len = wz4__utf8(p, used, NULL);
  if (!len) return "";
  char *s = (char *)wz4__alloc(r->doc, len + 1);
  if (!s) {
    wz4__fail(r, WZ4_ERR_OUT_OF_MEMORY, "out of memory");
    return "";
  }
  wz4__utf8(p, used, s);
  return s;
}

static const char *wz4__name(wz4__reader *r) { return wz4__string(r, WZ4_NAME_UNITS - 1); }

/* '<<<<', id, version: returns the version; the original refuses a newer one */
static int32_t wz4__header(wz4__reader *r, uint32_t id, int32_t max_version, const char *what)
{
  wz4__align(r);
  const uint32_t open = wz4__u32(r), got = wz4__u32(r);
  const int32_t version = wz4__s32(r);
  if (r->err) return 0;
  if (open != 0x3c3c3c3cu || got != id) {
    wz4__fail(r, WZ4_ERR_FORMAT, what);
    return 0;
  }
  if (version > max_version) {
    wz4__fail(r, WZ4_ERR_VERSION, what);
    return 0;
  }
  return version;
}

static void wz4__footer(wz4__reader *r, const char *what)
{
  if (wz4__u32(r) != 0x3e3e3e3eu && !r->err) wz4__fail(r, WZ4_ERR_FORMAT, what);
}

enum { WZ4__ID_DOC = 0x40007, WZ4__ID_OP = 0x40008, WZ4__ID_DOCOPTIONS = 0x2001f };

/* ---- an op ---- */

static wz4_op *wz4__new_op(wz4__reader *r)
{
  wz4_op *op = (wz4_op *)wz4__alloc(r->doc, sizeof *op);
  if (!op) wz4__fail(r, WZ4_ERR_OUT_OF_MEMORY, "out of memory");
  return op;
}

/* wOp::Init: the class's defaults. Default ops of the inputs are made later (wz4__default_ops), when the file had none. */
static void wz4__init_op(wz4__reader *r, wz4_op *op, int class_index)
{
  const wz4_class_info *c = &wz4__classes[class_index];
  op->class_index = class_index;
  op->cls = c;
  op->name = "";
  op->class_name = c->name;
  op->type_name = wz4__types[c->type].name;
  op->page = -1;
  op->n_words = (uint32_t)c->para_words;
  op->n_strings = (uint32_t)c->para_strings;
  op->n_links = (uint32_t)c->n_inputs;
  op->array_words = (uint32_t)c->array_words;
  op->script = "";
  if (c->para_words) {
    op->words = (uint32_t *)wz4__alloc_array(r->doc, (size_t)c->para_words, 4);
    if (!op->words) WZ4__BAIL(r, WZ4_ERR_OUT_OF_MEMORY, "out of memory");
    for (int i = 0; i < c->n_defaults; i++) op->words[c->defaults[i].index] = c->defaults[i].value;
  }
  if (c->para_strings) {
    op->strings = (const char **)wz4__alloc_array(r->doc, (size_t)c->para_strings, sizeof(char *));
    if (!op->strings) WZ4__BAIL(r, WZ4_ERR_OUT_OF_MEMORY, "out of memory");
    for (int i = 0; i < c->para_strings; i++) op->strings[i] = "";
    for (int i = 0; i < c->n_str_defaults; i++) op->strings[c->str_defaults[i].index] = c->str_defaults[i].text;
  }
  if (c->n_inputs) {
    op->links = (wz4_link *)wz4__alloc_array(r->doc, (size_t)c->n_inputs, sizeof(wz4_link));
    if (!op->links) WZ4__BAIL(r, WZ4_ERR_OUT_OF_MEMORY, "out of memory");
    for (int i = 0; i < c->n_inputs; i++) {
      op->links[i].name = "";
      switch (c->inputs[i].flags & WZ4_CIF_METHODMASK) {
      case WZ4_CIF_LINK: op->links[i].select = 1; break;
      case WZ4_CIF_CHOOSE: op->links[i].select = 2; break;
      case WZ4_CIF_ANIM: op->links[i].select = 1; break;
      default: op->links[i].select = 0; break; /* input, both */
      }
    }
  }
}

static void wz4__read_op_into(wz4__reader *r, wz4_op *op, int depth);

/* the default op of an input that the file did not carry: a fresh op of the class the input names */
static void wz4__default_ops(wz4__reader *r, wz4_op *op, int depth)
{
  if (!op->cls) return;
  for (int i = 0; i < op->cls->n_inputs && !r->err; i++) {
    const int dc = op->cls->inputs[i].default_class;
    if (dc < 0 || op->links[i].def) continue;
    if (depth >= WZ4_MAX_DEPTH) WZ4__BAIL(r, WZ4_ERR_LIMIT, "default ops are nested too deep");
    wz4_op *def = wz4__new_op(r);
    if (!def) return;
    wz4__init_op(r, def, dc);
    wz4__default_ops(r, def, depth + 1);
    op->links[i].def = def;
  }
}

/* wOp::Serialize_ */
static void wz4__read_op_into(wz4__reader *r, wz4_op *op, int depth)
{
  if (depth > WZ4_MAX_DEPTH) WZ4__BAIL(r, WZ4_ERR_LIMIT, "default ops are nested too deep");
  const int32_t version = wz4__header(r, WZ4__ID_OP, 12, "an op has no valid header");
  if (r->err) return;
  if (version == 0) WZ4__BAIL(r, WZ4_ERR_FORMAT, "an op of version 0 has no class");

  const char *name = wz4__name(r), *class_name = wz4__name(r), *type_name = wz4__name(r);
  if (r->err) return;
  const int ci = wz4_find_class(class_name, type_name);
  if (ci >= 0) {
    wz4__init_op(r, op, ci);
  } else {
    op->class_index = -1;
    op->page = -1;
    op->class_name = class_name;
    op->type_name = type_name;
    op->script = "";
    r->doc->n_unknown_ops++;
  }
  if (r->err) return;
  op->name = name;
  op->class_name = class_name;
  op->type_name = type_name;

  if (version >= 12) (void)wz4__u32(r);

  /* the parameter words: the stored ones over the front, the rest of the class's words keep their defaults */
  const uint32_t stored = wz4__count(r, 4, 0x7fffffffu, "a parameter word count is impossible");
  if (r->err) return;
  op->stored_words = stored;
  if (!op->cls) {
    op->n_words = stored;
    op->words = (uint32_t *)wz4__alloc_array(r->doc, stored, 4);
    if (stored && !op->words) WZ4__BAIL(r, WZ4_ERR_OUT_OF_MEMORY, "out of memory");
  }
  const uint32_t take = stored < op->n_words ? stored : op->n_words;
  for (uint32_t i = 0; i < take; i++) op->words[i] = wz4__u32(r);
  if (stored > take) {
    if ((size_t)(stored - take) > wz4__remaining(r) / 4) WZ4__BAIL(r, WZ4_ERR_TRUNCATED, "the data ends in the parameter words");
    r->pos += (size_t)(stored - take) * 4;
  }

  /* the strings */
  const uint32_t nstr = wz4__count(r, 4, 0x7fffffffu, "a string count is impossible");
  if (r->err) return;
  op->stored_strings = nstr;
  if (!op->cls) {
    op->n_strings = nstr;
    op->strings = (const char **)wz4__alloc_array(r->doc, nstr, sizeof(char *));
    if (nstr && !op->strings) WZ4__BAIL(r, WZ4_ERR_OUT_OF_MEMORY, "out of memory");
  }
  for (uint32_t i = 0; i < nstr && !r->err; i++) {
    const char *s = wz4__string(r, 0);
    if (i < op->n_strings) op->strings[i] = s;
  }

  /* the links (version 3): the name always, the choice only where the class lets the user choose; then the default op (version 4) */
  if (version >= 3) {
    const uint32_t nlinks = wz4__count(r, 8, 0x7fffffffu, "a link count is impossible");
    for (uint32_t i = 0; i < nlinks && !r->err; i++) {
      const char *lname = wz4__name(r);
      const int32_t select = wz4__s32(r);
      const int mine = i < op->n_links;
      if (mine) {
        op->links[i].name = lname;
        const uint32_t method = op->cls->inputs[i].flags & WZ4_CIF_METHODMASK;
        if (method == WZ4_CIF_BOTH || method == WZ4_CIF_CHOOSE) op->links[i].select = select;
      }
      if (version >= 4 && wz4__s32(r) != 0) {
        wz4_op *def = wz4__new_op(r);
        if (!def) return;
        wz4__read_op_into(r, def, depth + 1);
        /* the original reads into the op the class made for the input; an input without a default class has none: a throw-away op */
        if (mine && op->cls->inputs[i].default_class >= 0) op->links[i].def = def;
      }
    }
  }
  if (r->err) return;
  if (op->cls) wz4__default_ops(r, op, depth);

  /* the parameter array (version 5): entries of `words` words each, zero-filled where the class has more */
  if (version >= 5) {
    const int32_t aw = wz4__s32(r);
    const uint32_t entries = wz4__count(r, 0, WZ4_MAX_ARRAY, "an array has too many entries");
    if (r->err) return;
    if (aw < 0) WZ4__BAIL(r, WZ4_ERR_FORMAT, "an array entry has a negative word count");
    op->stored_array_words = (uint32_t)aw;
    if (aw > 0 && (size_t)entries > wz4__remaining(r) / ((size_t)aw * 4)) WZ4__BAIL(r, WZ4_ERR_TRUNCATED, "the data ends in an array");
    const uint32_t mine = op->cls ? op->array_words : 0;
    const uint32_t keep = (uint32_t)aw < mine ? (uint32_t)aw : mine;
    op->n_array = entries;
    if (mine && entries) {
      op->array = (uint32_t *)wz4__alloc_array(r->doc, (size_t)entries * mine, 4);
      if (!op->array) WZ4__BAIL(r, WZ4_ERR_OUT_OF_MEMORY, "out of memory");
    }
    for (uint32_t e = 0; e < entries && !r->err; e++) {
      for (uint32_t k = 0; k < keep; k++) op->array[(size_t)e * mine + k] = wz4__u32(r);
      if ((uint32_t)aw > keep) r->pos += (size_t)((uint32_t)aw - keep) * 4; /* checked above: entries * aw * 4 fits */
    }
  }

  if (version == 6) { /* an obsolete list of animation ids: the original asserts that they are all 0 */
    const uint32_t n = wz4__count(r, 4, 0x7fffffffu, "an animation count is impossible");
    for (uint32_t i = 0; i < n && !r->err; i++)
      if (wz4__u32(r) != 0) wz4__fail(r, WZ4_ERR_FORMAT, "an obsolete animation id is not 0");
  }

  if (version >= 8) {
    (void)wz4__s32(r); /* ScriptShow: the editor's button */
    op->script = wz4__string(r, 0);
  }
  if (version >= 9) {
    const uint32_t n = wz4__count(r, 16, 0x7fffffffu, "a script parameter count is impossible");
    if (r->err) return;
    wz4_script_para *paras = (wz4_script_para *)wz4__alloc_array(r->doc, n, sizeof *paras);
    if (n && !paras) WZ4__BAIL(r, WZ4_ERR_OUT_OF_MEMORY, "out of memory");
    for (uint32_t i = 0; i < n; i++) {
      for (int k = 0; k < 4; k++) paras[i].v[k] = wz4__s32(r);
      paras[i].s = "";
    }
    if (version >= 10)
      for (uint32_t i = 0; i < n && !r->err; i++) paras[i].s = wz4__string(r, 0);
    op->n_script_paras = n;
    op->script_paras = paras;
  }
  if (version >= 11) wz4__footer(r, "an op has no end marker");
}

static wz4_op *wz4__read_op(wz4__reader *r)
{
  wz4_op *op = wz4__new_op(r);
  if (op) wz4__read_op_into(r, op, 0);
  return op;
}

/* ---- the document options (wDocOptions::Serialize_) ---- */

static void wz4__read_options(wz4__reader *r, wz4_options *o)
{
  o->project_path = o->project_name = o->music_file = o->page_name = o->packfiles = "";
  o->texture_quality = 1;
  o->level_of_detail = 2;
  o->beats_per_second = 0x10000;
  o->beats = 32;
  o->screen_x = 800;
  o->screen_y = 600;
  o->sample_rate = 44100;
  o->dialog_flags = 1;
  const int32_t v = wz4__header(r, WZ4__ID_DOCOPTIONS, 16, "the document options have no valid header");
  if (r->err) return;
  o->version = v;
  if (v == 0) return; /* nothing stored (the original then still reads no footer) */
  o->project_path = wz4__string(r, 0);
  if (v >= 2) o->project_name = wz4__string(r, 0);
  if (v >= 11) {
    o->project_id = wz4__s32(r);
    o->site_id = wz4__s32(r);
  }
  if (v >= 3) o->texture_quality = wz4__s32(r);
  if (v >= 4) o->level_of_detail = wz4__s32(r);
  if (v >= 5) {
    o->beats_per_second = wz4__s32(r);
    o->music_file = wz4__string(r, 0);
  }
  if (v >= 10) o->beat_start = wz4__s32(r);
  if (v >= 9) o->beats = wz4__s32(r);
  if (v >= 6) {
    o->screen_x = wz4__s32(r);
    o->screen_y = wz4__s32(r);
  }
  if (v >= 7) o->page_name = wz4__string(r, 0);
  if (v >= 8) o->packfiles = wz4__string(r, 0);
  if (v >= 12) { /* the editor's colour picker palette: 32 colours of 4 floats */
    if (wz4__remaining(r) / 4 < 128) WZ4__BAIL(r, WZ4_ERR_TRUNCATED, "the data ends in the palette");
    r->pos += 128 * 4;
  }
  if (v >= 13) {
    o->sample_rate = wz4__s32(r);
    o->variable_bpm = wz4__s32(r);
    const uint32_t n = wz4__count(r, 8, 0x7fffffffu, "a tempo segment count is impossible");
    if (r->err) return;
    o->bpm_segments = (wz4_bpm_segment *)wz4__alloc_array(r->doc, n, sizeof(wz4_bpm_segment));
    if (n && !o->bpm_segments) WZ4__BAIL(r, WZ4_ERR_OUT_OF_MEMORY, "out of memory");
    for (uint32_t i = 0; i < n; i++) {
      o->bpm_segments[i].beats = wz4__s32(r);
      o->bpm_segments[i].bpm = wz4_word_float(wz4__u32(r));
    }
    o->n_bpm_segments = n;
  }
  if (v >= 14) o->dialog_flags = wz4__s32(r);
  if (v >= 15) {
    const uint32_t n = wz4__count(r, 24, 0x7fffffffu, "a hidden part count is impossible");
    if (r->err) return;
    o->hidden_parts = (wz4_hidden_part *)wz4__alloc_array(r->doc, n, sizeof(wz4_hidden_part));
    if (n && !o->hidden_parts) WZ4__BAIL(r, WZ4_ERR_OUT_OF_MEMORY, "out of memory");
    for (uint32_t i = 0; i < n && !r->err; i++) {
      wz4_hidden_part *h = &o->hidden_parts[i];
      h->code = wz4__string(r, 0);
      h->store = wz4__string(r, 0);
      h->bpm = wz4_word_float(wz4__u32(r));
      h->last_beat = wz4__s32(r);
      h->flags = wz4__s32(r);
      h->song = v >= 16 ? wz4__string(r, 0) : "";
    }
    o->n_hidden_parts = n;
  }
  wz4__footer(r, "the document options have no end marker");
}

/* ---- the connection (wDocument::Connect) ---- */

static int wz4__is_comment(const wz4_op *op) { return op->cls && (op->cls->flags & WZ4_CF_COMMENT); }

/* wOp::CheckShellSwitch with every shell switch off */
static int wz4__shell_switch_on(const wz4_op *op)
{
  if (!op->cls || !(op->cls->flags & WZ4_CF_SHELLSWITCH)) return 1;
  const uint32_t f = op->n_words ? op->words[0] : 0;
  return (f & 0x100) ? 1 : 0;
}

/* the exact "sort up on a member" of the original (types.hpp): an exchange sort, not stable, and the order it leaves ties in matters */
static void wz4__sort_by_y(wz4_op **ops, uint32_t n)
{
  for (uint32_t i = 0; i + 1 < n; i++)
    for (uint32_t j = i + 1; j < n; j++)
      if (ops[i]->y > ops[j]->y) {
        wz4_op *t = ops[i];
        ops[i] = ops[j];
        ops[j] = t;
      }
}

/* wDocument::ConnectStack. The edges are counted first (n_inputs), the arrays sized, then filled by the same loop. */
static wz4_result wz4__connect_stack(wz4_doc *d, wz4_page *pg, uint32_t *edges, const char **what)
{
  uint32_t max = pg->n_ops;
  wz4_op **ops = (wz4_op **)WZ4_MALLOC((max ? max : 1) * sizeof(wz4_op *));
  if (!ops) return WZ4_ERR_OUT_OF_MEMORY;
  if (max) memcpy(ops, pg->ops, max * sizeof(wz4_op *));
  for (uint32_t i = 0; i < max;) { /* remove comments and disabled shell switches: the last takes the place (order is not kept) */
    if (wz4__is_comment(ops[i]) || !wz4__shell_switch_on(ops[i]))
      ops[i] = ops[--max];
    else
      i++;
  }
  wz4__sort_by_y(ops, max);

  for (int pass = 0; pass < 2; pass++) {
    for (uint32_t i = 0; i < max; i++) {
      wz4_op *a = ops[i];
      const int64_t bottom = (int64_t)a->y + a->h;
      uint32_t j = i + 1;
      while (j < max && (int64_t)ops[j]->y < bottom) j++;
      while (j < max && (int64_t)ops[j]->y == bottom) {
        wz4_op *b = ops[j];
        if ((int64_t)a->x < (int64_t)b->x + b->w && (int64_t)b->x < (int64_t)a->x + a->w) {
          if (pass == 0) {
            if (++*edges > WZ4_MAX_EDGES) {
              *what = "the stack connections exceed the limit";
              WZ4_FREE(ops);
              return WZ4_ERR_LIMIT;
            }
            b->n_inputs++;
          } else {
            b->inputs[b->n_inputs++] = a;
          }
        }
        j++;
      }
    }
    if (pass == 0) {
      for (uint32_t i = 0; i < max; i++) {
        wz4_op *b = ops[i];
        if (b->n_inputs) {
          b->inputs = (wz4_op **)wz4__alloc_array(d, b->n_inputs, sizeof(wz4_op *));
          if (!b->inputs) {
            WZ4_FREE(ops);
            return WZ4_ERR_OUT_OF_MEMORY;
          }
        }
        b->n_inputs = 0;
      }
    }
  }

  for (uint32_t i = 0; i < max; i++) { /* hide: an input that is hidden is dropped; the last input takes its place */
    wz4_op *a = ops[i];
    for (uint32_t k = 0; k < a->n_inputs;) {
      if (a->inputs[k]->hide)
        a->inputs[k] = a->inputs[--a->n_inputs];
      else
        k++;
    }
  }
  for (uint32_t i = 0; i < max; i++) { /* left to right: an exchange sort on x, like the original */
    wz4_op *a = ops[i];
    for (uint32_t p = 0; p + 1 < a->n_inputs; p++)
      for (uint32_t q = p + 1; q < a->n_inputs; q++)
        if (a->inputs[p]->x > a->inputs[q]->x) {
          wz4_op *t = a->inputs[p];
          a->inputs[p] = a->inputs[q];
          a->inputs[q] = t;
        }
  }
  for (uint32_t i = 0; i < max; i++) { /* bypass: replaced by its first input, dropped if it has none */
    wz4_op *a = ops[i];
    for (uint32_t k = 0; k < a->n_inputs; k++) {
      wz4_op *b = a->inputs[k];
      if (!b->bypass) continue;
      if (b->n_inputs >= 1) {
        a->inputs[k] = b->inputs[0];
      } else {
        for (uint32_t m = k; m + 1 < a->n_inputs; m++) a->inputs[m] = a->inputs[m + 1];
        a->n_inputs--;
        k--; /* wraps for k == 0 and is incremented back by the loop */
      }
    }
  }
  WZ4_FREE(ops);
  return WZ4_OK;
}

/* the original's isname(): a letter or '-', then letters, digits and '-'; ':' or '.' may separate such groups */
static int wz4__is_store_name(const char *s)
{
#define WZ4__LETTER(c) (((c) >= 'a' && (c) <= 'z') || ((c) >= 'A' && (c) <= 'Z') || (c) == '_')
#define WZ4__DIGIT(c)  ((c) >= '0' && (c) <= '9')
  for (;;) {
    if (*s != '-') {
      if (!WZ4__LETTER(*s)) return 0;
      s++;
    }
    while (*s == '-' || WZ4__LETTER(*s) || WZ4__DIGIT(*s)) s++;
    if (*s == 0) return 1;
    if (*s != ':' && *s != '.') return 0;
    s++;
  }
#undef WZ4__LETTER
#undef WZ4__DIGIT
}

static int wz4__store_cmp(const void *pa, const void *pb)
{
  const wz4_store *a = (const wz4_store *)pa, *b = (const wz4_store *)pb;
  const int c = strcmp(a->name, b->name);
  if (c) return c;
  return a->op->id < b->op->id ? -1 : a->op->id > b->op->id; /* duplicates keep the order of the file */
}

WZ4_API wz4_op *wz4_find_store(const wz4_doc *doc, const char *name)
{
  if (!doc || !name) return NULL;
  size_t lo = 0, hi = doc->n_stores;
  while (lo < hi) { /* the first of the equal names */
    const size_t mid = lo + (hi - lo) / 2;
    if (strcmp(doc->stores[mid].name, name) < 0)
      lo = mid + 1;
    else
      hi = mid;
  }
  return lo < doc->n_stores && !strcmp(doc->stores[lo].name, name) ? doc->stores[lo].op : NULL;
}

/* wDocument::Connect, after the file is read: stores, links */
static wz4_result wz4__connect(wz4_doc *d, const char **what)
{
  uint32_t edges = 0;
  for (uint32_t p = 0; p < d->n_pages; p++) {
    if (d->pages[p].is_tree) continue; /* no ops: refused when read */
    const wz4_result r = wz4__connect_stack(d, &d->pages[p], &edges, what);
    if (r) {
      if (!*what) *what = "out of memory";
      return r;
    }
  }

  const uint32_t total = d->n_ops + d->n_defaults;
  wz4_op **all = (wz4_op **)WZ4_MALLOC((total ? total : 1) * sizeof(wz4_op *));
  if (!all) return WZ4_ERR_OUT_OF_MEMORY;
  if (d->n_ops) memcpy(all, d->ops, d->n_ops * sizeof(wz4_op *));
  if (d->n_defaults) memcpy(all + d->n_ops, d->defaults, d->n_defaults * sizeof(wz4_op *));

  d->stores = (wz4_store *)wz4__alloc_array(d, total, sizeof(wz4_store));
  if (total && !d->stores) {
    WZ4_FREE(all);
    return WZ4_ERR_OUT_OF_MEMORY;
  }
  for (uint32_t i = 0; i < total; i++) {
    wz4_op *op = all[i];
    if (op->name[0] && op->name[0] != ';' && !wz4__is_comment(op)) {
      if (wz4__is_store_name(op->name)) {
        d->stores[d->n_stores].name = op->name;
        d->stores[d->n_stores].op = op;
        d->n_stores++;
      } else {
        d->n_bad_store_names++;
      }
    }
  }
  if (d->n_stores > 1) qsort(d->stores, d->n_stores, sizeof(wz4_store), wz4__store_cmp);
  for (uint32_t i = 0; i + 1 < d->n_stores; i++)
    if (!strcmp(d->stores[i].name, d->stores[i + 1].name)) d->n_duplicate_stores++;

  for (uint32_t i = 0; i < total; i++) {
    wz4_op *op = all[i];
    for (uint32_t k = 0; k < op->n_links; k++) {
      wz4_link *l = &op->links[k];
      if (l->select != 1 || !l->name[0]) continue;
      const char *colon = strchr(l->name, ':');
      if (colon) { /* "store:filter": an extraction */
        l->extract = colon + 1;
        d->n_extraction_links++;
        continue;
      }
      l->target = wz4_find_store(d, l->name);
      if (!l->target) d->n_unresolved_links++;
    }
  }
  WZ4_FREE(all);
  return WZ4_OK;
}

/* ---- the document (wDocument::Serialize_) ---- */

static void wz4__read_document(wz4__reader *r, wz4_doc *d)
{
  const int32_t version = wz4__header(r, WZ4__ID_DOC, 12, "not a werkkzeug4 document (no document header)");
  if (r->err) return;
  d->version = version;
  if (version >= 12) wz4__read_options(r, &d->options);
  if (r->err) return;
  if (version == 0) WZ4__BAIL(r, WZ4_ERR_FORMAT, "a document of version 0 is empty");

  /* the page directory: how many ops each page has */
  const uint32_t npages = wz4__count(r, 4, WZ4_MAX_PAGES, "the page count is out of range");
  if (r->err) return;
  d->n_pages = npages;
  d->pages = (wz4_page *)wz4__alloc_array(d, npages, sizeof(wz4_page));
  if (npages && !d->pages) WZ4__BAIL(r, WZ4_ERR_OUT_OF_MEMORY, "out of memory");
  uint32_t total_ops = 0;
  for (uint32_t p = 0; p < npages && !r->err; p++) {
    const uint32_t nops = wz4__count(r, 0, WZ4_MAX_PAGE_OPS, "a page has too many ops");
    const uint32_t ntree = version >= 6 ? wz4__count(r, 0, WZ4_MAX_PAGE_OPS, "a page has too many tree ops") : 0;
    if (version >= 8) {
      (void)wz4__s32(r);
      (void)wz4__s32(r);
    } /* tree level and flags of the page */
    if (version >= 10) (void)wz4__s32(r); /* write protection */
    if (r->err) return;
    if (ntree) WZ4__BAIL(r, WZ4_ERR_UNSUPPORTED, "tree pages with ops are not supported");
    total_ops += nops;
    if (total_ops > WZ4_MAX_OPS) WZ4__BAIL(r, WZ4_ERR_LIMIT, "the document has too many ops");
    d->pages[p].n_ops = nops;
    /* an op takes at least a header and its counts: bound the claim by the data */
    if ((size_t)total_ops > wz4__remaining(r) / 16) WZ4__BAIL(r, WZ4_ERR_TRUNCATED, "the pages claim more ops than the data holds");
  }
  const int32_t importcount = wz4__s32(r); /* obsolete */
  if (r->err) return;
  if (importcount < 0) WZ4__BAIL(r, WZ4_ERR_FORMAT, "the import count is negative");
  if (version >= 4 && version < 12) wz4__read_options(r, &d->options);
  if (r->err) return;

  d->n_ops = total_ops;
  d->ops = (wz4_op **)wz4__alloc_array(d, total_ops, sizeof(wz4_op *));
  if (total_ops && !d->ops) WZ4__BAIL(r, WZ4_ERR_OUT_OF_MEMORY, "out of memory");
  uint32_t id = 0;
  for (uint32_t p = 0; p < npages && !r->err; p++) {
    wz4_page *pg = &d->pages[p];
    pg->name = wz4__name(r);
    pg->is_tree = version >= 6 ? wz4__s32(r) : 0;
    if (version >= 7) {
      (void)wz4__s32(r);
      (void)wz4__s32(r);
    } /* scrolling */
    pg->ops = total_ops ? &d->ops[id] : NULL;
    if (pg->is_tree && pg->n_ops) WZ4__BAIL(r, WZ4_ERR_FORMAT, "a tree page has stack ops");
    for (uint32_t i = 0; i < pg->n_ops && !r->err; i++) {
      const int32_t x = wz4__s32(r), y = wz4__s32(r), w = wz4__s32(r), h = wz4__s32(r);
      int32_t bypass = 0, hide = 0;
      if (version >= 5) {
        bypass = wz4__s32(r);
        hide = wz4__s32(r);
      }
      wz4_op *op = wz4__read_op(r);
      if (r->err) return;
      op->x = x;
      op->y = y;
      op->w = w;
      op->h = h;
      op->bypass = bypass;
      op->hide = hide;
      op->page = (int32_t)p;
      op->index = (int32_t)i;
      op->id = id;
      d->ops[id++] = op;
    }
  }
  if (r->err) return;
  if (version >= 2 && importcount > 0) { /* each import: two strings, and a flag from version 3 */
    for (int32_t i = 0; i < importcount && !r->err; i++) {
      (void)wz4__string(r, 0);
      (void)wz4__string(r, 0);
      if (version >= 3) (void)wz4__s32(r);
    }
  }
  if (r->err) return;
  if (version >= 9) {
    const uint32_t nincludes = wz4__count(r, 4, 0x7fffffffu, "an include count is impossible");
    if (r->err) return;
    if (nincludes) WZ4__BAIL(r, WZ4_ERR_UNSUPPORTED, "included documents are not supported");
  }
  if (version >= 11) {
    const uint32_t n = wz4__count(r, 4, WZ4_MAX_PAGES * 4u, "the page order list is out of range");
    if (r->err) return;
    d->page_names = (const char **)wz4__alloc_array(d, n, sizeof(char *));
    if (n && !d->page_names) WZ4__BAIL(r, WZ4_ERR_OUT_OF_MEMORY, "out of memory");
    for (uint32_t i = 0; i < n && !r->err; i++) d->page_names[i] = wz4__string(r, 0);
    d->n_page_names = n;
  }
  if (r->err) return;
  if (r->pos != r->size) WZ4__BAIL(r, WZ4_ERR_TRAILING, "bytes remain after the last field of the document");

  /* the default ops of the links: what wDocument::Connect adds to AllOps */
  uint32_t ndef = 0;
  for (uint32_t i = 0; i < d->n_ops; i++)
    for (uint32_t k = 0; k < d->ops[i]->n_links; k++) ndef += d->ops[i]->links[k].def != NULL;
  d->n_defaults = ndef;
  d->defaults = (wz4_op **)wz4__alloc_array(d, ndef, sizeof(wz4_op *));
  if (ndef && !d->defaults) WZ4__BAIL(r, WZ4_ERR_OUT_OF_MEMORY, "out of memory");
  ndef = 0;
  for (uint32_t i = 0; i < d->n_ops; i++)
    for (uint32_t k = 0; k < d->ops[i]->n_links; k++) {
      wz4_op *def = d->ops[i]->links[k].def;
      if (!def) continue;
      def->id = d->n_ops + ndef;
      def->index = (int32_t)i;
      d->defaults[ndef++] = def;
    }
}

WZ4_API wz4_result wz4_load(wz4_doc **out, const void *data, size_t size, wz4_error *err)
{
  wz4_error local;
  if (!err) err = &local;
  err->code = WZ4_OK;
  err->offset = 0;
  err->what = "ok";
  if (out) *out = NULL;
  if (!out || (!data && size)) {
    err->code = WZ4_ERR_ARGUMENT;
    err->what = "bad argument";
    return WZ4_ERR_ARGUMENT;
  }
  wz4_doc *d = (wz4_doc *)WZ4_MALLOC(sizeof *d);
  if (!d) {
    err->code = WZ4_ERR_OUT_OF_MEMORY;
    err->what = "out of memory";
    return WZ4_ERR_OUT_OF_MEMORY;
  }
  memset(d, 0, sizeof *d);
  d->size = size;
  wz4__reader r;
  memset(&r, 0, sizeof r);
  r.d = (const uint8_t *)data;
  r.size = size;
  r.doc = d;
  wz4__read_document(&r, d);
  if (!r.err) {
    const char *what = NULL;
    const wz4_result c = wz4__connect(d, &what);
    if (c) wz4__fail(&r, c, what ? what : "out of memory");
  }
  if (r.err) {
    err->code = r.err;
    err->offset = r.err_pos;
    err->what = r.what;
    wz4_free(d);
    return r.err;
  }
  *out = d;
  return WZ4_OK;
}

/* ---- reachability ---- */

WZ4_API uint32_t wz4_reachable(const wz4_doc *doc, const wz4_op *root, uint8_t *marks)
{
  if (!doc || !root || !marks) return 0;
  memset(marks, 0, doc->n_ops);
  if (root->id >= doc->n_ops) return 0;
  wz4_op **stack = (wz4_op **)WZ4_MALLOC((size_t)(doc->n_ops + 1) * sizeof(wz4_op *));
  if (!stack) return 0;
  uint32_t top = 0, count = 1;
  marks[root->id] = 1;
  stack[top++] = doc->ops[root->id];
  while (top) { /* a mark is set when an op is pushed: at most n_ops pushes */
    const wz4_op *op = stack[--top];
    for (uint32_t i = 0; i < op->n_inputs; i++) {
      wz4_op *n = op->inputs[i];
      if (n->id < doc->n_ops && !marks[n->id]) {
        marks[n->id] = 1;
        stack[top++] = n;
        count++;
      }
    }
    for (uint32_t k = 0; k < op->n_links; k++) {
      wz4_op *n = op->links[k].target;
      if (n && n->id < doc->n_ops && !marks[n->id]) {
        marks[n->id] = 1;
        stack[top++] = n;
        count++;
      }
    }
  }
  WZ4_FREE(stack);
  return count;
}

#endif /* WZ4_IMPLEMENTATION_DONE */
#endif /* WZ4_IMPLEMENTATION */
