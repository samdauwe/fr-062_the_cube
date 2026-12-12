/* cca.h - the "CCA" decompressor of the original data package (wz4frlib/packfile.cpp: DecodeChunk) - single-header C99 library (stb style)

   CCA is an LZ77 with a binary adaptive range coder (LZMA-like):
     * one 32-bit code word and range; 803 adaptive 11-bit probabilities (init 1024), updated with a shift of 4 or 5;
     * a flag bit (context: "last was a match") selects literal or match;
     * a literal is an 8-bit binary tree (context 35 + tree node);
     * a match is either "the previous offset again" (only straight after a literal) or an offset coded as an Elias-gamma number plus a
       4-bit low part, then a length coded as a gamma number; offsets >= 96 add one to the length, offsets >= 2048 another one.
   The decoder here is a transcription of the original's, with the checks the original does not have: it reads a stream that may be hostile.

     * every read of the source is bounds-checked; the original range coder legitimately looks a few bytes beyond the end of the packed
       data (it reads the next bytes of the file), so reading past the end yields zero bytes, but at most CCA_OVERREAD_MAX of them;
     * a match offset must point into output that already exists (the original asserts offs < 640 KiB and reads out of bounds otherwise);
     * gamma numbers are limited (the original keeps the context in a byte and the value in an int and would run on);
     * output never exceeds `dst_size`; a match that is longer than the space left is cut, exactly as the original does.

   USAGE
     In exactly one translation unit:

         #define CCA_IMPLEMENTATION
         #include <cube/core/cca.h>

   CONFIGURATION (before including the implementation)
     CCA_STATIC    make every API function static
*/
#ifndef CCA_H_INCLUDED
#define CCA_H_INCLUDED

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef CCA_API
#ifdef CCA_STATIC
#define CCA_API static
#else
#define CCA_API extern
#endif
#endif

#define CCA_OVERREAD_MAX 8 /* bytes the decoder may look at beyond the end of the packed data (the real streams need at most 4) */

typedef enum cca_result {
  CCA_OK = 0,
  CCA_ERR_ARGUMENT,
  CCA_ERR_TRUNCATED, /* the packed data ends (beyond the allowed over-read) before the output is complete */
  CCA_ERR_OFFSET,    /* a match points before the start of the output */
  CCA_ERR_NUMBER     /* a gamma number is impossibly large */
} cca_result;

/* Unpacks `src` (src_size bytes) into exactly `dst_size` bytes. On success, if `overread` is not NULL it receives the number of bytes
   the decoder looked at beyond the end of `src` (0 .. CCA_OVERREAD_MAX). On failure the content of `dst` is unspecified. */
CCA_API cca_result cca_unpack(const uint8_t *src, size_t src_size, uint8_t *dst, size_t dst_size, size_t *overread);
CCA_API const char *cca_result_string(cca_result r);

#ifdef __cplusplus
}
#endif

#ifdef CCA_IMPLEMENTATION

#include <string.h>

/* model layout of the original (DecodeChunk): flag 0..1, previous-match 2, match low bits 3..34, literal 35..290, gamma0 291..546, gamma1 547..802 */
#define CCA__CODE       0
#define CCA__PREV       2
#define CCA__MATCHLOW   3
#define CCA__LITERAL    35
#define CCA__GAMMA0     291
#define CCA__GAMMA1     547
#define CCA__MODELS     803
#define CCA__NUMBER_MAX (1u << 28) /* no valid offset or length of a package that fits in memory is larger */

typedef struct cca__state {
  const uint8_t *src;
  size_t size, pos;
  size_t over; /* bytes looked at beyond the end */
  uint32_t code, range;
  uint32_t model[CCA__MODELS];
  int failed; /* the source ran out: sticky, checked by the caller */
} cca__state;

static uint32_t cca__byte(cca__state *s)
{
  if (s->pos < s->size) return s->src[s->pos++];
  s->pos++;
  if (++s->over > CCA_OVERREAD_MAX) s->failed = 1;
  return 0;
}

static unsigned cca__bit(cca__state *s, int index, int move)
{
  const uint32_t bound = (s->range >> 11) * s->model[index];
  unsigned result;
  if (s->code < bound) {
    s->range = bound;
    s->model[index] += (2048u - s->model[index]) >> move;
    result = 0;
  } else {
    s->code -= bound;
    s->range -= bound;
    s->model[index] -= s->model[index] >> move;
    result = 1;
  }
  if (s->range < 0x01000000u) { /* no loop: every code takes less than 8 bits */
    s->code = (s->code << 8) | cca__byte(s);
    s->range <<= 8;
  }
  return result;
}

static uint32_t cca__tree(cca__state *s, int model, uint32_t maxb, int move)
{
  uint32_t ctx = 1;
  while (ctx < maxb) ctx = ctx * 2 + cca__bit(s, model + (int)ctx, move);
  return ctx - maxb;
}

/* returns 0 on an impossibly large number; the context lives in a byte, as in the original (it wraps; only bits 0 and 1 matter to the loop) */
static int cca__gamma(cca__state *s, int model, uint32_t *out)
{
  uint32_t value = 1;
  uint8_t ctx = 1;
  do {
    ctx = (uint8_t)(ctx * 2 + cca__bit(s, model + ctx, 5));
    value = value * 2 + cca__bit(s, model + ctx, 5);
    ctx = (uint8_t)(ctx * 2 + (value & 1));
    if (value >= CCA__NUMBER_MAX || s->failed) return 0;
  } while (ctx & 2);
  *out = value;
  return 1;
}

CCA_API const char *cca_result_string(cca_result r)
{
  switch (r) {
  case CCA_OK: return "ok";
  case CCA_ERR_ARGUMENT: return "bad argument";
  case CCA_ERR_TRUNCATED: return "the packed data ends too early";
  case CCA_ERR_OFFSET: return "a match points before the start of the output";
  case CCA_ERR_NUMBER: return "an impossibly large number in the stream";
  }
  return "unknown error";
}

CCA_API cca_result cca_unpack(const uint8_t *src, size_t src_size, uint8_t *dst, size_t dst_size, size_t *overread)
{
  cca__state st;
  size_t n = 0;
  int code, lwm = 0;
  uint32_t r0 = 0;
  if (overread) *overread = 0;
  if ((!src && src_size) || (!dst && dst_size)) return CCA_ERR_ARGUMENT;
  st.src = src;
  st.size = src_size;
  st.pos = st.over = 0;
  st.failed = 0;
  st.code = 0;
  for (int i = 0; i < 4; i++) st.code = (st.code << 8) | cca__byte(&st);
  st.range = 0xffffffffu;
  for (int i = 0; i < CCA__MODELS; i++) st.model[i] = 1024;
  if (dst_size == 0) {
    if (overread) *overread = st.over;
    return st.failed ? CCA_ERR_TRUNCATED : CCA_OK;
  }
  code = 0; /* the first token is a literal: the original starts with code 0 */
  while (n < dst_size) {
    if (code == 0) {
      dst[n++] = (uint8_t)cca__tree(&st, CCA__LITERAL, 256, 4);
      lwm = 0;
    } else {
      uint32_t offs, len = 0;
      if (!lwm && cca__bit(&st, CCA__PREV, 5)) {
        offs = r0; /* the previous offset again */
      } else {
        uint32_t g;
        if (!cca__gamma(&st, CCA__GAMMA0, &g)) return st.failed ? CCA_ERR_TRUNCATED : CCA_ERR_NUMBER;
        g -= 2; /* a gamma number is at least 2 (the loop runs once): the original's `if(!offs) return` after it is dead code, there is no end marker */
        offs = (g << 4) + cca__tree(&st, CCA__MATCHLOW + (g ? 16 : 0), 16, 5) + 1;
        if (offs >= 2048) len++;
        if (offs >= 96) len++;
      }
      r0 = offs;
      lwm = 1;
      {
        uint32_t g;
        if (!cca__gamma(&st, CCA__GAMMA1, &g)) return st.failed ? CCA_ERR_TRUNCATED : CCA_ERR_NUMBER;
        len += g;
      }
      if (offs == 0 || offs > n) return st.failed ? CCA_ERR_TRUNCATED : CCA_ERR_OFFSET;
      if (len > dst_size - n) len = (uint32_t)(dst_size - n); /* a match longer than the space left is cut, as the original does */
      for (uint32_t i = 0; i < len; i++) {                    /* byte by byte: the source and destination ranges overlap for offs < len */
        dst[n] = dst[n - offs];
        n++;
      }
    }
    if (st.failed) return CCA_ERR_TRUNCATED;
    if (n < dst_size) code = (int)cca__bit(&st, CCA__CODE + lwm, 5);
  }
  if (st.failed) return CCA_ERR_TRUNCATED;
  if (overread) *overread = st.over;
  return CCA_OK;
}

#endif /* CCA_IMPLEMENTATION */
#endif /* CCA_H_INCLUDED */
