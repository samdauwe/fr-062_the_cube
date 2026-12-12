/* cca.h on the real package of the production (argv[1] = assets/, argv[2] = tests/data/): every entry unpacks to the bytes the original
 * decoder produced (SHA-256 fixture from tools/pak_extract.py, which is a separate transcription), and the decoder survives damaged
 * input: truncation, every byte of an entry flipped, random streams. Run under ASan/UBSan: buffers are exact-size, so an overrun is caught. */

#define CCA_IMPLEMENTATION
#include <cube/core/cca.h>
#define PAK_IMPLEMENTATION
#include <cube/core/pak.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "support/cca_enc.h"
#include "support/sha256.h"
#include "support/suite.h"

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
  *size = (size_t)n;
  return d;
}

/* a copy of exactly n bytes: a read past the end is an error the sanitizer sees */
static unsigned char *exact_copy(const unsigned char *p, size_t n)
{
  unsigned char *c = (unsigned char *)malloc(n ? n : 1);
  if (c && n) memcpy(c, p, n);
  return c;
}

static uint32_t rng_state = 0x12345678u;
static uint32_t rnd(void)
{
  rng_state ^= rng_state << 13;
  rng_state ^= rng_state >> 17;
  rng_state ^= rng_state << 5;
  return rng_state;
}


/* ---- streams built by the test encoder ---- */

/* 20 literals, then one match of offset `offs` (needs offs <= 20) or a longer prefix, of length `len`; returns the decoder's verdict.
   `total` is the output size. */
static cca_result build_and_decode(size_t prefix, uint32_t offs, uint32_t len, size_t total, unsigned char *dst, const unsigned char *expect_prefix)
{
  cca_enc e;
  cca_enc_init(&e);
  for (size_t i = 0; i < prefix; i++) {
    if (i) cca_enc_flag(&e, 0);
    cca_enc_literal(&e, expect_prefix[i]);
  }
  cca_enc_flag(&e, 1);
  cca_enc_match(&e, offs, len);
  size_t n;
  uint8_t *s = cca_enc_finish(&e, &n);
  const cca_result r = cca_unpack(s, n, dst, total, NULL);
  free(s);
  return r;
}

static int suite_constructed(void)
{
  int failures = 0;
  unsigned char prefix[3000], dst[4000];
  for (size_t i = 0; i < sizeof prefix; i++) prefix[i] = (unsigned char)(i * 7 + (i >> 3));

  /* offset boundaries: the first byte of the output (offset == bytes so far) is legal, one further is not. Both sides of the thresholds
     that add to the length (96, 2048) and of the 4-bit low part (16, 17) are covered */
  const size_t sizes[] = { 1, 2, 15, 16, 17, 32, 95, 96, 97, 2047, 2048, 2049 };
  for (size_t k = 0; k < sizeof sizes / sizeof sizes[0]; k++) {
    const size_t n = sizes[k];
    const uint32_t len = 5;
    memset(dst, 0xcc, sizeof dst);
    CHECK(build_and_decode(n, (uint32_t)n, len, n + len, dst, prefix) == CCA_OK);
    CHECK(!memcmp(dst, prefix, n));
    for (uint32_t i = 0; i < len; i++) CHECK(dst[n + i] == dst[i]); /* offset == n: a copy from the very first byte (a run when len > n) */
    CHECK(build_and_decode(n, (uint32_t)n + 1, len, n + len, dst, prefix) == CCA_ERR_OFFSET);
    if (n > 1) {                                                    /* the nearest offset is 1; offset 1 repeats the last byte */
      CHECK(build_and_decode(n, 1, len, n + len, dst, prefix) == CCA_OK);
      for (uint32_t i = 0; i < len; i++) CHECK(dst[n + i] == prefix[n - 1]);
    }
  }

  /* an overlapping match (offset < length) is a run: the source is the output being written */
  CHECK(build_and_decode(3, 2, 40, 43, dst, prefix) == CCA_OK);
  for (size_t i = 0; i < 40; i++) CHECK(dst[3 + i] == dst[1 + i]);

  /* a match longer than the space left is cut to it (and not an error), as in the original */
  CHECK(build_and_decode(8, 4, 100, 20, dst, prefix) == CCA_OK);
  CHECK(!memcmp(dst, prefix, 8));
  for (size_t i = 8; i < 20; i++) CHECK(dst[i] == dst[i - 4]);

  /* the number cap: a length of 2^28-1 is the largest legal one, 2^28 is refused (the cut makes the first harmless) */
  CHECK(build_and_decode(4, 1, (1u << 28) - 1, 20, dst, prefix) == CCA_OK);
  CHECK(build_and_decode(4, 1, 1u << 28, 20, dst, prefix) == CCA_ERR_NUMBER);

  /* the repeat-offset code (only straight after a literal): "previous offset again" */
  {
    cca_enc e;
    cca_enc_init(&e);
    cca_enc_literal(&e, 'a');
    cca_enc_flag(&e, 0);
    cca_enc_literal(&e, 'b');
    cca_enc_flag(&e, 0);
    cca_enc_literal(&e, 'c');
    cca_enc_flag(&e, 1);
    cca_enc_match(&e, 3, 3); /* abc abc */
    cca_enc_flag(&e, 0);
    cca_enc_literal(&e, 'x');
    cca_enc_flag(&e, 1);
    cca_enc_repeat(&e, 4); /* offset 3 again: abcabcx then bcxb */
    size_t n;
    uint8_t *s = cca_enc_finish(&e, &n);
    unsigned char o[11];
    CHECK(cca_unpack(s, n, o, 11, NULL) == CCA_OK && !memcmp(o, "abcabcxbcxb", 11));
    free(s);
  }
  return failures;
}

/* random token sequences: whatever the encoder was told to produce, the decoder returns exactly that */
static int suite_roundtrip(void)
{
  int failures = 0;
  for (int round = 0; round < 300; round++) {
    cca_enc e;
    cca_enc_init(&e);
    const size_t target = 1 + rnd() % 5000;
    unsigned char *want = (unsigned char *)malloc(target), *got = (unsigned char *)malloc(target);
    size_t n = 0;
    while (n < target) {
      const unsigned kind = n ? rnd() % 10 : 0; /* 0-4 literal, 5-7 match, 8-9 repeat (only after a literal) */
      if (n) cca_enc_flag(&e, kind >= 5);
      if (kind < 5) {
        const unsigned char b = (unsigned char)(rnd() % 3 ? 'a' + rnd() % 4 : rnd() >> 9); /* skewed, like text */
        cca_enc_literal(&e, b);
        want[n++] = b;
        continue;
      }
      uint32_t offs, len;
      const int repeat = (kind >= 8 && !e.lwm && e.r0 && e.r0 <= n);
      offs = repeat ? e.r0 : 1 + rnd() % (n < 3000 ? (uint32_t)n : 3000u);
      len = 2 + (repeat ? 0 : (offs >= 96) + (offs >= 2048)) + rnd() % 60;
      if (repeat)
        cca_enc_repeat(&e, len);
      else
        cca_enc_match(&e, offs, len);
      for (uint32_t i = 0; i < len && n < target; i++, n++) want[n] = want[n - offs];
    }
    size_t sn;
    uint8_t *s = cca_enc_finish(&e, &sn);
    size_t over = 99;
    const cca_result rr = cca_unpack(s, sn, got, target, &over);
    CHECK(rr == CCA_OK && !memcmp(want, got, target) && over == 0);
    free(s);
    free(want);
    free(got);
  }
  return failures;
}

int suite_cca(int argc, char **argv)
{
  int failures = suite_constructed() + suite_roundtrip();
  if (argc < 3) {
    printf("usage: cca <assets dir> <data dir>\n");
    return 2;
  }
  char path[1024];
  snprintf(path, sizeof path, "%s/fr-062.pak", argv[1]);
  size_t size = 0;
  unsigned char *file = read_file(path, &size);
  if (!file) {
    printf("cannot read %s\n", path);
    return 1;
  }
  pak p;
  CHECK(pak_open(&p, file, size) == PAK_OK);

  /* ---- 1. every entry against the fixture ---- */
  snprintf(path, sizeof path, "%s/pak_entries.txt", argv[2]);
  FILE *fx = fopen(path, "r");
  if (!fx) {
    printf("cannot read %s\n", path);
    return 1;
  }
  char line[512];
  int checked = 0;
  size_t max_over = 0;
  const pak_entry *small = NULL;
  while (fgets(line, sizeof line, fx)) {
    if (line[0] == '#' || line[0] == '\n') continue;
    char name[512], hash[80];
    unsigned long packed, original;
    char *tab = strchr(line, '\t');
    if (!tab) continue;
    *tab = 0;
    snprintf(name, sizeof name, "%s", line);
    if (sscanf(tab + 1, "%lu\t%lu\t%64s", &packed, &original, hash) != 3) {
      printf("unreadable fixture line for %s\n", name);
      failures++;
      continue;
    }
    const pak_entry *e = pak_find(&p, name);
    if (!e || e->packed_size != packed || e->original_size != original) {
      printf("%s: directory says %u/%u, the fixture %lu/%lu\n", name, e ? e->packed_size : 0, e ? e->original_size : 0, packed, original);
      failures++;
      continue;
    }
    /* through the decoder directly, with exact-size buffers */
    unsigned char *src = exact_copy(pak_entry_data(&p, e), e->packed_size);
    unsigned char *dst = (unsigned char *)malloc(e->original_size ? e->original_size : 1);
    size_t over = 99;
    if (!e->stored) {
      const cca_result r = cca_unpack(src, e->packed_size, dst, e->original_size, &over);
      if (r != CCA_OK) {
        printf("%s: %s\n", name, cca_result_string(r));
        failures++;
      }
      if (over > max_over) max_over = over;
      /* the corruption sweep runs on the smallest entry of a useful size (in a 27-byte stream the last bytes do not change 18 bytes of output) */
      if (e->packed_size >= 1000 && (!small || e->packed_size < small->packed_size)) small = e;
    } else {
      memcpy(dst, src, e->original_size);
    }
    char hex[65];
    sha256_hex(dst, e->original_size, hex);
    if (strcmp(hex, hash)) {
      printf("%s: sha256 %s, expected %s\n", name, hex, hash);
      failures++;
    }
    free(src);
    free(dst);
    /* and through pak_load */
    uint8_t *out;
    size_t out_size;
    cca_result detail;
    if (pak_load(&p, e, &out, &out_size, &detail) != PAK_OK || out_size != original) {
      printf("%s: pak_load failed\n", name);
      failures++;
    } else {
      sha256_hex(out, out_size, hex);
      if (strcmp(hex, hash)) {
        printf("%s: pak_load sha256 differs\n", name);
        failures++;
      }
      free(out);
    }
    checked++;
  }
  fclose(fx);
  CHECK(checked == 11);
  printf("checked %d entries, the decoder looked at most %zu bytes past the end of a packed entry\n", checked, max_over);
  CHECK(max_over <= 4);
  CHECK(small != NULL);

  /* ---- 2. damaged input ---- */
  if (small) {
    const size_t pn = small->packed_size, on = small->original_size;
    const unsigned char *good = pak_entry_data(&p, small);
    unsigned char *dst = (unsigned char *)malloc(on);
    char want[65];
    {
      unsigned char *ref = (unsigned char *)malloc(on);
      CHECK(cca_unpack(good, pn, ref, on, NULL) == CCA_OK);
      sha256_hex(ref, on, want);
      free(ref);
    }
    /* CCA has no checksum and its last bytes are flush padding: cutting up to 6 bytes still decodes to the exact output, and a longer cut
       may decode to garbage by luck. What is guaranteed is bounded reading: whenever the decoder says OK it looked at most CCA_OVERREAD_MAX
       bytes past the end, and most deep cuts are refused */
    int accepted = 0, cuts = 0;
    for (size_t cut = 1; cut <= pn; cut += (cut < 64 ? 1 : 97)) {
      unsigned char *s = exact_copy(good, pn - cut);
      size_t over = 99;
      const cca_result r = cca_unpack(s, pn - cut, dst, on, &over);
      if (cut <= 6) {
        char hex[65];
        sha256_hex(dst, on, hex);
        CHECK(r == CCA_OK && over == 0 && !strcmp(hex, want));
      }
      if (r == CCA_OK) {
        CHECK(over <= CCA_OVERREAD_MAX);
        if (cut >= 16) accepted++;
      }
      if (cut >= 16) cuts++;
      free(s);
    }
    CHECK(accepted * 4 < cuts);
    /* every byte flipped (and a high bit): an error, or output that differs from the real one. The last 16 bytes are the coder's flush
       and may be altered without effect, so only the bytes before them must matter */
    int same = 0, errors = 0, differing = 0;
    for (size_t at = 0; at < pn; at++) {
      for (int v = 0; v < 2; v++) {
        unsigned char *s = exact_copy(good, pn);
        s[at] ^= v ? 0x80 : 0x01;
        const cca_result r = cca_unpack(s, pn, dst, on, NULL);
        if (r != CCA_OK) {
          errors++;
        } else {
          char hex[65];
          sha256_hex(dst, on, hex);
          if (!strcmp(hex, want)) {
            if (at + 16 < pn) same++;
          } else {
            differing++;
          }
        }
        free(s);
      }
    }
    printf("flipped %zu bytes x2: %d errors, %d different outputs, %d unexpectedly identical\n", pn, errors, differing, same);
    CHECK(same == 0);
    CHECK(errors > 0 && differing > 0);
    free(dst);
  }

  /* ---- 3. random streams: no crash, the result is always one of the documented ones, and every failure kind is reached ---- */
  int seen[5] = { 0 };
  for (int i = 0; i < 40000; i++) {
    const size_t n = rnd() % 80, on = rnd() % 400;
    unsigned char *s = (unsigned char *)malloc(n ? n : 1);
    unsigned char *d = (unsigned char *)malloc(on ? on : 1);
    for (size_t k = 0; k < n; k++) s[k] = (unsigned char)(rnd() >> 11);
    const cca_result r = cca_unpack(s, n, d, on, NULL);
    if ((int)r < 0 || (int)r > 4) {
      printf("a stream gave the result %d\n", (int)r);
      failures++;
    } else {
      seen[r]++;
    }
    free(s);
    free(d);
  }
  /* streams of 0xff bytes make every decoded bit a one: the gamma numbers never end, which is the impossibly-large-number path */
  for (size_t n = 8; n < 200; n += 3) {
    unsigned char *s = (unsigned char *)malloc(n);
    unsigned char *d = (unsigned char *)malloc(1000);
    memset(s, 0xff, n);
    seen[cca_unpack(s, n, d, 1000, NULL)]++;
    free(s);
    free(d);
  }
  printf("random and 0xff streams: ok %d, truncated %d, offset %d, number %d\n", seen[CCA_OK], seen[CCA_ERR_TRUNCATED], seen[CCA_ERR_OFFSET],
         seen[CCA_ERR_NUMBER]);
  CHECK(seen[CCA_OK] > 0 && seen[CCA_ERR_TRUNCATED] > 0 && seen[CCA_ERR_OFFSET] > 0 && seen[CCA_ERR_NUMBER] > 0);

  /* ---- 4. arguments and edge sizes ---- */
  unsigned char one[8] = { 0 };
  CHECK(cca_unpack(NULL, 4, one, 1, NULL) == CCA_ERR_ARGUMENT);
  CHECK(cca_unpack(one, 4, NULL, 1, NULL) == CCA_ERR_ARGUMENT);
  CHECK(cca_unpack(one, 4, one, 0, NULL) == CCA_OK); /* nothing to produce */
  CHECK(cca_unpack(one, 2, one, 0, NULL) == CCA_OK); /* the 4-byte header may be short: zero-filled, within the allowance */
  (void)cca_unpack(NULL, 0, NULL, 0, NULL);          /* must not crash */
  CHECK(strlen(cca_result_string(CCA_ERR_OFFSET)) > 10 && !strcmp(cca_result_string(CCA_OK), "ok"));

  /* ---- 5. pak_load ---- */
  uint8_t *out = NULL;
  size_t out_size = 0;
  cca_result detail = CCA_OK;
  CHECK(pak_load(&p, NULL, &out, &out_size, &detail) == PAK_ERR_ARGUMENT && out == NULL);
  pak_entry stranger = p.entries[0]; /* a copy is not an entry of this package */
  CHECK(pak_load(&p, &stranger, &out, &out_size, &detail) == PAK_ERR_ARGUMENT);
  {
    /* a package whose one entry claims 128 MiB: refused before anything is allocated */
    unsigned char h[42];
    const uint32_t fields[] = { 0xdeadbeefu, 1, 40, 0, /* header */ 36, 40, 2, 0x08000000u, 0 /* entry: name, data, packed, original, 0 */ };
    memset(h, 0, sizeof h);
    for (size_t k = 0; k < sizeof fields / sizeof fields[0]; k++)
      for (int b = 0; b < 4; b++) h[4 * k + (size_t)b] = (unsigned char)(fields[k] >> (8 * b));
    h[36] = 'a'; /* the name "a" in UTF-16, terminated */
    pak q;
    CHECK(pak_open(&q, h, sizeof h) == PAK_OK && q.count == 1);
    out = NULL;
    CHECK(pak_load(&q, &q.entries[0], &out, &out_size, &detail) == PAK_ERR_TOO_LARGE && out == NULL);
    pak_close(&q);
  }
  /* a packed entry whose data is garbage */
  {
    pak q;
    unsigned char *damaged = exact_copy(file, size);
    const pak_entry *doc = pak_find(&p, "fr-062_merged2.wz4");
    if (damaged && doc && pak_open(&q, damaged, size) == PAK_OK) {
      const pak_entry *e = pak_find(&q, "fr-062_merged2.wz4");
      for (uint32_t k = 0; k < e->packed_size; k += 7) damaged[e->offset + k] ^= 0xa5;
      out = NULL;
      const pak_result r = pak_load(&q, e, &out, &out_size, &detail);
      CHECK(r == PAK_ERR_UNPACK && out == NULL && detail != CCA_OK);
      pak_close(&q);
    }
    free(damaged);
  }
  pak_close(&p);
  free(file);
  return failures ? 1 : 0;
}
