/* pak.h - reader of the data package of the original player (sDemoPackFile, wz4frlib/packfile.cpp) - single-header C99 library (stb style)

   The package is one file: a 16-byte header, a directory of 20-byte entries, the UTF-16 names, then the data of every file.

       header   u32 magic 0xdeadbeef, u32 count, u32 header_size (= offset of the first file's data), u32 0
       entry    i32 name_offset, i32 file_offset, i32 packed_size, i32 original_size, i32 0      (little endian, `count` of them)
       name     zero-terminated UTF-16LE at name_offset

   packed_size == original_size means the data is stored; otherwise it is compressed with the original's range coder ("CCA").
   pak_open validates the directory and hands out the (possibly packed) bytes; pak_load returns the unpacked bytes of an entry
   (cca.h is the decompressor: define CCA_IMPLEMENTATION in a translation unit).

   The reader treats the file as untrusted structure: every offset and size is checked against the buffer before it is used, names must
   terminate inside the directory, and nothing is allocated before count is known to fit.

   USAGE
     In exactly one translation unit:

         #define CCA_IMPLEMENTATION
         #define PAK_IMPLEMENTATION
         #include <cube/core/pak.h>

   CONFIGURATION (before including the implementation)
     PAK_STATIC            make every API function static
     PAK_MALLOC/PAK_FREE   replace the allocator
*/
#ifndef PAK_H_INCLUDED
#define PAK_H_INCLUDED

#include <stddef.h>
#include <stdint.h>

#ifndef CCA_H_INCLUDED
#include <cube/core/cca.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#ifndef PAK_API
#ifdef PAK_STATIC
#define PAK_API static
#else
#define PAK_API extern
#endif
#endif

#define PAK_MAGIC        0xdeadbeefu
#define PAK_NAME_MAX     64          /* longest accepted name, terminator included */
#define PAK_MAX_ENTRIES  65536       /* the original's packs have a dozen; anything above this is not a package */
#define PAK_MAX_UNPACKED (64u << 20) /* largest entry pak_load unpacks (the real ones are at most 5.5 MB) */

typedef enum pak_result {
  PAK_OK = 0,
  PAK_ERR_ARGUMENT,
  PAK_ERR_TRUNCATED, /* shorter than its own header or directory */
  PAK_ERR_MAGIC,
  PAK_ERR_DIRECTORY, /* count or header size impossible */
  PAK_ERR_ENTRY,     /* a name, offset or size points outside the file */
  PAK_ERR_TOO_LARGE, /* the unpacked size is above PAK_MAX_UNPACKED */
  PAK_ERR_UNPACK,    /* the packed data is damaged (the cca_result says how) */
  PAK_ERR_OUT_OF_MEMORY
} pak_result;

typedef struct pak_entry {
  char name[PAK_NAME_MAX]; /* ASCII; characters above 127 are replaced by '?' */
  uint32_t offset;         /* of the data, from the start of the file */
  uint32_t packed_size;    /* bytes in the file */
  uint32_t original_size;  /* bytes after unpacking */
  int stored;              /* packed_size == original_size: the data is the file */
} pak_entry;

typedef struct pak {
  const uint8_t *data; /* the whole package; not owned, must outlive the pak */
  size_t size;
  uint32_t count;
  pak_entry *entries;
} pak;

/* Opens the package in memory. On failure *p is left empty (pak_close is then a no-op). */
PAK_API pak_result pak_open(pak *p, const void *data, size_t size);
PAK_API void pak_close(pak *p);
/* The entry called `name`: compared like the original does, without any directory part and ignoring case. NULL when absent. */
PAK_API const pak_entry *pak_find(const pak *p, const char *name);
/* The bytes of the entry as stored in the file (packed_size of them). */
PAK_API const uint8_t *pak_entry_data(const pak *p, const pak_entry *e);
/* The unpacked bytes of the entry in a new buffer of original_size bytes (free with PAK_FREE / free). Stored entries are copied.
   On failure *out is NULL; for PAK_ERR_UNPACK `detail` (may be NULL) receives the decompressor's reason. */
PAK_API pak_result pak_load(const pak *p, const pak_entry *e, uint8_t **out, size_t *out_size, cca_result *detail);
PAK_API const char *pak_result_string(pak_result r);

#ifdef __cplusplus
}
#endif

#ifdef PAK_IMPLEMENTATION

#include <stdlib.h>
#include <string.h>

#ifndef PAK_MALLOC
#define PAK_MALLOC(n) malloc(n)
#define PAK_FREE(p)   free(p)
#endif

static uint32_t pak__u32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static int pak__lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

PAK_API const char *pak_result_string(pak_result r)
{
  switch (r) {
  case PAK_OK: return "ok";
  case PAK_ERR_ARGUMENT: return "bad argument";
  case PAK_ERR_TRUNCATED: return "the file is shorter than its header or directory";
  case PAK_ERR_MAGIC: return "not a data package (wrong magic)";
  case PAK_ERR_DIRECTORY: return "impossible entry count or header size";
  case PAK_ERR_ENTRY: return "a directory entry points outside the file";
  case PAK_ERR_TOO_LARGE: return "an entry is larger than the reader accepts";
  case PAK_ERR_UNPACK: return "an entry cannot be unpacked";
  case PAK_ERR_OUT_OF_MEMORY: return "out of memory";
  }
  return "unknown error";
}

PAK_API pak_result pak_open(pak *p, const void *data, size_t size)
{
  if (!p) return PAK_ERR_ARGUMENT;
  memset(p, 0, sizeof *p);
  if (!data) return PAK_ERR_ARGUMENT;
  const uint8_t *b = (const uint8_t *)data;
  if (size < 16) return PAK_ERR_TRUNCATED;
  if (pak__u32(b) != PAK_MAGIC) return PAK_ERR_MAGIC;
  const uint32_t count = pak__u32(b + 4), header_size = pak__u32(b + 8);
  if (count > PAK_MAX_ENTRIES) return PAK_ERR_DIRECTORY;
  const uint64_t dir_end = 16u + (uint64_t)count * 20u;
  if (header_size < dir_end || header_size > size) return size < dir_end ? PAK_ERR_TRUNCATED : PAK_ERR_DIRECTORY;
  pak_entry *entries = count ? (pak_entry *)PAK_MALLOC(sizeof *entries * count) : NULL;
  if (count && !entries) return PAK_ERR_OUT_OF_MEMORY;
  for (uint32_t i = 0; i < count; i++) {
    const uint8_t *e = b + 16 + (size_t)i * 20;
    const uint32_t name_off = pak__u32(e), file_off = pak__u32(e + 4), packed = pak__u32(e + 8), orig = pak__u32(e + 12);
    pak_entry *out = &entries[i];
    /* the original keeps offsets and sizes in a signed int: anything above 2 GiB is not a file of this format */
    if (name_off < dir_end || name_off >= header_size || (name_off & 1u) || file_off < header_size || packed > 0x7fffffffu || orig > 0x7fffffffu ||
        (uint64_t)file_off + packed > size) {
      PAK_FREE(entries);
      return PAK_ERR_ENTRY;
    }
    size_t n = 0;
    int terminated = 0;
    for (uint64_t q = name_off; q + 2 <= header_size; q += 2) {
      const unsigned c = (unsigned)b[q] | (unsigned)b[q + 1] << 8;
      if (c == 0) {
        terminated = 1;
        break;
      }
      if (n + 1 >= PAK_NAME_MAX) break;
      out->name[n++] = c < 128 ? (char)c : '?';
    }
    if (!terminated) {
      PAK_FREE(entries);
      return PAK_ERR_ENTRY;
    }
    out->name[n] = 0;
    out->offset = file_off;
    out->packed_size = packed;
    out->original_size = orig;
    out->stored = packed == orig;
  }
  p->data = b;
  p->size = size;
  p->count = count;
  p->entries = entries;
  return PAK_OK;
}

PAK_API void pak_close(pak *p)
{
  if (!p) return;
  PAK_FREE(p->entries);
  memset(p, 0, sizeof *p);
}

PAK_API const pak_entry *pak_find(const pak *p, const char *name)
{
  if (!p || !name) return NULL;
  const char *base = name;
  for (const char *s = name; *s; s++)
    if (*s == '/' || *s == '\\') base = s + 1;
  for (uint32_t i = 0; i < p->count; i++) {
    const char *a = p->entries[i].name, *b = base;
    while (*a && pak__lower((unsigned char)*a) == pak__lower((unsigned char)*b)) a++, b++;
    if (!*a && !*b) return &p->entries[i];
  }
  return NULL;
}

PAK_API const uint8_t *pak_entry_data(const pak *p, const pak_entry *e) { return p && e ? p->data + e->offset : NULL; }

PAK_API pak_result pak_load(const pak *p, const pak_entry *e, uint8_t **out, size_t *out_size, cca_result *detail)
{
  if (out) *out = NULL;
  if (out_size) *out_size = 0;
  if (detail) *detail = CCA_OK;
  if (!p || !e || !out || !out_size) return PAK_ERR_ARGUMENT;
  /* the entry must be one of this package's (a pointer into its table) */
  if (e < p->entries || e >= p->entries + p->count) return PAK_ERR_ARGUMENT;
  if (e->original_size > PAK_MAX_UNPACKED) return PAK_ERR_TOO_LARGE;
  uint8_t *buf = (uint8_t *)PAK_MALLOC(e->original_size ? e->original_size : 1);
  if (!buf) return PAK_ERR_OUT_OF_MEMORY;
  if (e->stored) {
    memcpy(buf, p->data + e->offset, e->original_size);
  } else {
    const cca_result r = cca_unpack(p->data + e->offset, e->packed_size, buf, e->original_size, NULL);
    if (r != CCA_OK) {
      PAK_FREE(buf);
      if (detail) *detail = r;
      return PAK_ERR_UNPACK;
    }
  }
  *out = buf;
  *out_size = e->original_size;
  return PAK_OK;
}

#endif /* PAK_IMPLEMENTATION */
#endif /* PAK_H_INCLUDED */
