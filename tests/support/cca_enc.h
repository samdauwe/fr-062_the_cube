/* A test-only CCA encoder, the mirror of cca.h's decoder (same models, same bit order). The production never encodes; the tests use it to
 * build streams the real package does not contain: exact boundary offsets and lengths, impossible numbers, random token sequences. */
#ifndef CCA_ENC_H_INCLUDED
#define CCA_ENC_H_INCLUDED

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct cca_enc {
  uint8_t *out;
  size_t size, cap;
  uint64_t low;
  uint32_t range;
  uint8_t cache;
  uint64_t cache_size;
  uint32_t model[803];
  int lwm;     /* the last token was a match */
  uint32_t r0; /* the last offset */
  size_t produced;
} cca_enc;

static void cca_enc__put(cca_enc *e, uint8_t b)
{
  if (e->size == e->cap) {
    e->cap = e->cap ? e->cap * 2 : 256;
    e->out = (uint8_t *)realloc(e->out, e->cap);
  }
  e->out[e->size++] = b;
}

static void cca_enc__shift(cca_enc *e)
{
  if ((uint32_t)e->low < 0xff000000u || (e->low >> 32) != 0) {
    const uint8_t carry = (uint8_t)(e->low >> 32);
    uint8_t temp = e->cache;
    do {
      cca_enc__put(e, (uint8_t)(temp + carry));
      temp = 0xff;
    } while (--e->cache_size != 0);
    e->cache = (uint8_t)(e->low >> 24);
  }
  e->cache_size++;
  e->low = (e->low & 0x00ffffffu) << 8;
}

static void cca_enc_init(cca_enc *e)
{
  memset(e, 0, sizeof *e);
  e->range = 0xffffffffu;
  e->cache_size = 1;
  for (int i = 0; i < 803; i++) e->model[i] = 1024;
}

static void cca_enc__bit(cca_enc *e, int index, int move, unsigned bit)
{
  const uint32_t bound = (e->range >> 11) * e->model[index];
  if (!bit) {
    e->range = bound;
    e->model[index] += (2048u - e->model[index]) >> move;
  } else {
    e->low += bound;
    e->range -= bound;
    e->model[index] -= e->model[index] >> move;
  }
  if (e->range < 0x01000000u) {
    e->range <<= 8;
    cca_enc__shift(e);
  }
}

static void cca_enc__tree(cca_enc *e, int model, uint32_t maxb, int move, uint32_t value)
{
  uint32_t ctx = 1;
  for (uint32_t m = maxb >> 1; m; m >>= 1) {
    const unsigned bit = (value & m) ? 1 : 0;
    cca_enc__bit(e, model + (int)ctx, move, bit);
    ctx = ctx * 2 + bit;
  }
}

/* an Elias-gamma number (value >= 2) the way the decoder reads it: pairs of (continue, data) bits */
static void cca_enc__gamma(cca_enc *e, int model, uint32_t value)
{
  int bits = 0;
  for (uint32_t v = value; v > 1; v >>= 1) bits++;
  uint8_t ctx = 1;
  for (int i = bits - 1; i >= 0; i--) {
    const unsigned more = i > 0, data = (value >> i) & 1;
    cca_enc__bit(e, model + ctx, 5, more);
    ctx = (uint8_t)(ctx * 2 + more);
    cca_enc__bit(e, model + ctx, 5, data);
    ctx = (uint8_t)(ctx * 2 + data);
  }
}

/* the flag that says what the next token is: not coded for the first token, nor after the output is complete (the caller knows) */
static void cca_enc_flag(cca_enc *e, unsigned is_match) { cca_enc__bit(e, e->lwm, 5, is_match); }

static void cca_enc_literal(cca_enc *e, uint8_t b)
{
  cca_enc__tree(e, 35, 256, 4, b);
  e->lwm = 0;
  e->produced++;
}

/* a match with an explicit offset; `len` >= 2 plus the bonus the offset implies (1 from 96, 2 from 2048) */
static void cca_enc_match(cca_enc *e, uint32_t offs, uint32_t len)
{
  if (!e->lwm) cca_enc__bit(e, 2, 5, 0);
  const uint32_t g = (offs - 1) >> 4;
  cca_enc__gamma(e, 291, g + 2);
  cca_enc__tree(e, 3 + (g ? 16 : 0), 16, 5, (offs - 1) & 15);
  uint32_t bonus = 0;
  if (offs >= 2048) bonus++;
  if (offs >= 96) bonus++;
  cca_enc__gamma(e, 547, len - bonus);
  e->lwm = 1;
  e->r0 = offs;
  e->produced += len;
}

/* the previous offset again (legal only straight after a literal) */
static void cca_enc_repeat(cca_enc *e, uint32_t len)
{
  cca_enc__bit(e, 2, 5, 1);
  cca_enc__gamma(e, 547, len); /* the length bonus belongs to a freshly coded offset only */
  e->lwm = 1;
  e->produced += len;
}

/* flush: the decoder reads four bytes up front, so the encoder's leading zero byte is dropped */
static uint8_t *cca_enc_finish(cca_enc *e, size_t *size)
{
  for (int i = 0; i < 5; i++) cca_enc__shift(e);
  *size = e->size - 1;
  memmove(e->out, e->out + 1, *size);
  return e->out;
}

#endif
