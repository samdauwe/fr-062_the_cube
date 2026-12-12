/* bitmap.h - the procedural bitmaps and the textures made of them - single-header C99 library (stb style)

   What werkkzeug4 computes for the production's textures, with the same integer arithmetic and the same order of float operations:

     bmp_gen       wz4frlib/wz3_bitmap_code.cpp  GenBitmap: 4 channels of 15 bits in one uint64 (a<<48 | r<<32 | g<<16 | b), and its
                   generators Flat, Perlin, Cell and the sampler Rotate (the SSE2 colour arithmetic written out lane by lane)
     bmp_image     util/image.cpp  sImage (ARGB8888, one uint32 per pixel): GenBitmap::CopyTo(sImage), sImage::Half (the box filter of
                   the mip chain)
     bmp_texture   util/image.cpp  sImageData: the converted texture as the driver receives it (format, size, mip chain, data), made by
                   MakeTexture (basic_ops.ops) and MakeTexture2 (wz3_bitmap_ops.ops), and read from a .wz4tex (Texture2D::Serialize_)

   FIDELITY. Everything is checked against the original compiled as a Linux program (tools/oracle, `-bitmaps` and `-bmpcases`; the fixtures
   are tests/data/oracle_bitmaps.txt, oracle_bmpcases.txt): the 15-bit pixels and the texture bytes are equal, not similar. Two places depend
   on the C library of the original and are modelled on the Windows CRT like gfxmath.h does (sFPow = powf and sFSin/sFCos are calls of the
   double functions there): the gamma tables of Perlin and Cell, and the rotation matrix. Rare 1-ulp differences of the library functions can
   move a pixel by one step; the differential test counts them (tests/suites/bitmap.c).

   DELIBERATE DIFFERENCES. The parameters come from a document (untrusted), so everything the original leaves undefined is refused or
   made defined, and nothing is ever read or written out of bounds:
     * sizes: 1 .. BMP_MAX_DIM, at most BMP_MAX_PIXELS pixels; the generators and Rotate need powers of two (the original's shifts assume it
       and the editor only offers powers of two); Cell needs at least 1 and at most 255 cells; negative or huge Perlin octave ranges are
       refused where a shift would leave 0..31.
     * Cell writes its 16x16 tiles clipped to the bitmap (the original writes past the end of a bitmap smaller than 16 pixels; the oracle's
       copy is patched the same way, so even those bitmaps have a reference: tools/oracle/patches/wz3_bitmap_code.cpp.diff).
     * Perlin with a frequency above the size (the original reads one value from an empty table) uses 0 for it.
     * integer arithmetic that overflows in the original (a signed overflow: undefined in C++, wrapping on the machines it ran on) wraps.
     * DXT: the production never makes a DXT texture (its texture quality is 0; measured: tests/data/oracle_bitmaps.txt uses I8, R32F and
       ARGB8888 only). The original's compressor depends on the platform (D3DX on Windows, a software codec elsewhere), so there is no
       reference to port against; a request for a DXT format (explicit, or "default" at texture quality 1 or 2) is answered with the same
       picture uncompressed: ARGB8888, full mip chain, the size halved at quality 2 as the original does. bmp_texture.requested_format
       tells what was asked for. A .wz4tex that holds DXT data (none exists in the package) and the palette/compressed .wz4tex variants
       are refused as unsupported.

   USAGE
     In exactly one translation unit:   #define BITMAP_IMPLEMENTATION   (and GFXMATH_IMPLEMENTATION, or link gfxmath's)
                                        #include <cube/core/bitmap.h>

     bmp_gen *g;  bmp_gen_new(&g, 256, 256);  bmp_gen_perlin(g, 1, 2, 1.0f, 1, 0, 1.0f, 1.0f, 0xff000000u, 0xffffffffu);
     bmp_texture *t;  bmp_make_texture2(g, 9 (R32F), 0, &t);   ... t->data, t->mip[i] ...   bmp_texture_free(t);  bmp_gen_free(g);

   CONFIGURATION (before including the implementation)
     BITMAP_STATIC            make every API function static
     BMP_MALLOC/BMP_FREE      replace the allocator (BMP_MALLOC returns NULL on failure)

   LICENSE: BSD (the original code).
*/
#ifndef BITMAP_H_INCLUDED
#define BITMAP_H_INCLUDED

#include <cube/core/gfxmath.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef BMP_API
#ifdef BITMAP_STATIC
#define BMP_API static
#else
#define BMP_API extern
#endif
#endif

#define BMP_MAX_DIM    4096
#define BMP_MAX_PIXELS (4096u * 4096u)
#define BMP_MAX_ATLAS  65536

typedef enum bmp_result {
  BMP_OK = 0,
  BMP_ERR_ARGUMENT,    /* NULL, a size that is not a power of two where it must be, a parameter out of its range */
  BMP_ERR_LIMIT,       /* BMP_MAX_* */
  BMP_ERR_OUT_OF_MEMORY,
  BMP_ERR_UNSUPPORTED, /* valid in the original, not implemented here (DXT or palette data in a .wz4tex, compressed codecs) */
  BMP_ERR_TRUNCATED,   /* a .wz4tex that ends inside a field */
  BMP_ERR_FORMAT,      /* a marker, an id, a count or a size that is wrong */
  BMP_ERR_VERSION,     /* newer than the original reads */
  BMP_ERR_TRAILING     /* bytes after the end of the .wz4tex */
} bmp_result;

BMP_API const char *bmp_result_string(bmp_result r);

/* ---- GenBitmap ---- */

typedef struct bmp_gen {
  int32_t xsize, ysize;
  uint64_t *data; /* xsize*ysize pixels; lane 0 (bits 0..15) blue, 1 green, 2 red, 3 alpha, each 0..0x7fff */
} bmp_gen;

BMP_API bmp_result bmp_gen_new(bmp_gen **out, int32_t xsize, int32_t ysize); /* pixels zero */
BMP_API void bmp_gen_free(bmp_gen *g);
BMP_API uint64_t bmp_color64(uint32_t argb);                                 /* GenBitmap::GetColor64(sU32) */

/* the generators write into a bitmap of the final size (GenBitmap::Init(x,y) first, here bmp_gen_new) */
BMP_API void bmp_gen_flat(bmp_gen *g, uint32_t color);
BMP_API bmp_result bmp_gen_perlin(bmp_gen *g, int32_t freq, int32_t oct, float fadeoff, int32_t seed, int32_t mode, float amp, float gamma, uint32_t col0,
                                  uint32_t col1);
BMP_API bmp_result bmp_gen_cell(bmp_gen *g, uint32_t col0, uint32_t col1, uint32_t col2, int32_t max, int32_t seed, float amp, float gamma, int32_t mode,
                                float mindist, int32_t percent, float aspect);
/* dst = in transformed; border: bit 0/1 = clamp (instead of wrap) in x/y, bit 2 = nearest instead of bilinear. dst may not be `in` */
BMP_API bmp_result bmp_gen_rotate(bmp_gen *dst, const bmp_gen *in, float cx, float cy, float angle, float sx, float sy, float tx, float ty, int32_t border);

/* ---- sImage ---- */

typedef struct bmp_image {
  int32_t xsize, ysize;
  uint32_t *data; /* 0xAARRGGBB */
} bmp_image;

BMP_API bmp_result bmp_image_new(bmp_image **out, int32_t xsize, int32_t ysize);
BMP_API void bmp_image_free(bmp_image *img);
BMP_API bmp_result bmp_image_from_gen(bmp_image **out, const bmp_gen *g); /* GenBitmap::CopyTo(sImage) */
BMP_API bmp_result bmp_image_half(bmp_image **out, const bmp_image *img); /* sImage::Half(): (a+b+c+d+2)/4 per channel */
BMP_API int bmp_image_has_alpha(const bmp_image *img);                    /* some pixel has alpha != 255 */

/* ---- sImageData ---- */

/* the values of sTextureFlags the production uses (util/image.cpp, base/graphics.hpp) */
enum {
  BMP_TEX_ARGB8888 = 1,
  BMP_TEX_R32F = 5,
  BMP_TEX_ARGB32F = 7,
  BMP_TEX_R16F = 8,
  BMP_TEX_ARGB16F = 10,
  BMP_TEX_A8 = 11,
  BMP_TEX_I8 = 12,
  BMP_TEX_DXT1 = 13,
  BMP_TEX_DXT1A = 14,
  BMP_TEX_DXT3 = 15,
  BMP_TEX_DXT5 = 16,
  BMP_TEX_FORMAT = 0xff,
  BMP_TEX_NOMIPMAPS = 0x400,
  BMP_TEX_2D = 0x1000,
  BMP_TEX_TYPE_MASK = 0xf000
};

typedef struct bmp_atlas_entry {
  int32_t pixels[4];
  float uvs[4];
} bmp_atlas_entry;

typedef struct bmp_texture {
  int32_t format;           /* BMP_TEX_<format> | BMP_TEX_2D (| BMP_TEX_NOMIPMAPS if it was asked for) */
  int32_t requested_format; /* a DXT format that was asked for and is delivered uncompressed (format is then ARGB8888); 0 otherwise */
  int32_t xsize, ysize;
  int32_t mipmaps;          /* levels, the first is the full size */
  int32_t bits_per_pixel;
  size_t data_size;         /* bytes of data: all levels, tightly packed, largest first */
  uint8_t *data;
  uint32_t n_atlas;
  bmp_atlas_entry *atlas;
} bmp_texture;

BMP_API void bmp_texture_free(bmp_texture *t);
/* where level m is: its byte offset in data, size in pixels and in bytes */
BMP_API int bmp_texture_level(const bmp_texture *t, int32_t m, size_t *offset, int32_t *xsize, int32_t *ysize, size_t *bytes);

/* MakeTexture (class Texture2D, input BitmapBase): format 0 argb8888, 1 a8, 2 i8, 3 DXT1, 4 DXT1A, 5 DXT3, 6 DXT5 (the DXT ones come back as ARGB8888); flags bit 0: no mipmaps */
static int bmp__is_dxt(int32_t format)
{
  const int32_t f = format & BMP_TEX_FORMAT;
  return f >= BMP_TEX_DXT1 && f <= BMP_TEX_DXT5;
}

BMP_API bmp_result bmp_make_texture(const bmp_gen *in, int32_t format, int32_t flags, bmp_texture **out);
/* MakeTexture2 (input GenBitmap): format 0 default, 1 argb8888, 2 a8, 3 i8, 4 DXT1, 5 DXT1A, 6 DXT3, 7 DXT5, 8 R16F, 9 R32F, 10 ARGB16F, 11 ARGB32F;
   texture_quality is the document's: with format 0, 0 gives argb8888, 1 and 2 give DXT1 (DXT5 if some pixel is not opaque), which comes back as
   ARGB8888, and 2 halves the bitmap first */
BMP_API bmp_result bmp_make_texture2(const bmp_gen *in, int32_t format, int32_t texture_quality, bmp_texture **out);

/* Texture2D::Serialize_ reading a .wz4tex. On failure *out is NULL and *where (if not NULL) is the byte offset of the problem */
BMP_API bmp_result bmp_texture_read(const void *data, size_t size, bmp_texture **out, size_t *where);

#ifdef __cplusplus
}
#endif
#endif /* BITMAP_H_INCLUDED */

#ifdef BITMAP_IMPLEMENTATION
#ifndef BITMAP_IMPLEMENTATION_DONE
#define BITMAP_IMPLEMENTATION_DONE

#include <stdlib.h>
#include <string.h>

#ifndef BMP_MALLOC
#define BMP_MALLOC(n) malloc(n)
#define BMP_FREE(p)   free(p)
#endif

/* a*b+c must round twice, as in the original */
#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#elif defined(__GNUC__)
#pragma GCC push_options
#pragma GCC optimize("fp-contract=off")
#endif

BMP_API const char *bmp_result_string(bmp_result r)
{
  switch (r) {
  case BMP_OK: return "ok";
  case BMP_ERR_ARGUMENT: return "bad argument";
  case BMP_ERR_LIMIT: return "over a limit";
  case BMP_ERR_OUT_OF_MEMORY: return "out of memory";
  case BMP_ERR_UNSUPPORTED: return "not supported";
  case BMP_ERR_TRUNCATED: return "truncated";
  case BMP_ERR_FORMAT: return "bad format";
  case BMP_ERR_VERSION: return "newer version";
  case BMP_ERR_TRAILING: return "bytes after the end";
  }
  return "?";
}

/* ---- small helpers of the original's base library ---- */

/* sInt(float): cvttss2si, which gives INT_MIN for everything it cannot represent (also NaN) */
static int32_t bmp__ftoi(float f)
{
  if (f >= -2147483648.0f && f < 2147483648.0f) return (int32_t)f;
  return INT32_MIN;
}
static int32_t bmp__wrap(uint32_t u) { return (int32_t)u; }
static int32_t bmp__addw(int32_t a, int32_t b) { return bmp__wrap((uint32_t)a + (uint32_t)b); }
static int32_t bmp__subw(int32_t a, int32_t b) { return bmp__wrap((uint32_t)a - (uint32_t)b); }
static int32_t bmp__mulw(int32_t a, int32_t b) { return bmp__wrap((uint32_t)a * (uint32_t)b); }
static int32_t bmp__sar(int32_t a, int n) { return a >= 0 ? (int32_t)((uint32_t)a >> n) : ~(int32_t)((~(uint32_t)a) >> n); }
static int32_t bmp__mulshift(int32_t a, int32_t b)
{ return (int32_t)(uint32_t)((uint64_t)((int64_t)a * b) >> 16); } /* sMulShift: the low 32 bits of (a*b)>>16, arithmetic */
static int32_t bmp__abs(int32_t a) { return a < 0 ? bmp__wrap(0u - (uint32_t)a) : a; }
static int32_t bmp__find_lower_power(int32_t x)
{
  int32_t y = 0;
  while ((2 << y) <= x && y < 30) y++;
  return y;
} /* sFindLowerPower */
static int bmp__pow2(int32_t x) { return x > 0 && (x & (x - 1)) == 0; }

static int32_t bmp__range7fff(int32_t a) { return (uint32_t)a < 0x7fffu ? a : (a < 0 ? 0 : 0x7fff); } /* sRange7fff */

/* ---- the 4x16 bit lanes: what the SSE2 code of the original does, one lane at a time ---- */

static int16_t bmp__lane(uint64_t v, int i) { return (int16_t)(uint16_t)(v >> (16 * i)); }
static int16_t bmp__sat16(int32_t v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
/* _mm_mulhi_epi16 */
static int16_t bmp__mulhi(int16_t a, int16_t b) { return (int16_t)((int32_t)a * (int32_t)b >> 16); }
static uint64_t bmp__pack(const uint16_t l[4]) { return (uint64_t)l[0] | (uint64_t)l[1] << 16 | (uint64_t)l[2] << 32 | (uint64_t)l[3] << 48; }

/* FadeCol: col0 + (col1-col0)*fade/65536 with fade 0..0x10000, in 15 bit lanes */
static uint64_t bmp__fade(uint64_t col0, uint64_t col1, int32_t fade)
{
  const int16_t f = (int16_t)(uint16_t)(uint32_t)(-(bmp__sar(fade, 1)));
  uint16_t r[4];
  for (int i = 0; i < 4; i++) {
    const int16_t c0 = bmp__lane(col0, i), c1 = bmp__lane(col1, i);
    const int16_t diff = (int16_t)(uint16_t)((uint16_t)c1 - (uint16_t)c0);
    const int16_t m = bmp__mulhi(diff, f);
    const int16_t ms = (int16_t)(uint16_t)((uint16_t)m << 1);
    r[i] = (uint16_t)bmp__sat16((int32_t)c0 - (int32_t)ms);
  }
  return bmp__pack(r);
}

BMP_API uint64_t bmp_color64(uint32_t c)
{
  uint64_t col = c;
  col = ((col & 0xff000000u) << 24) | ((col & 0x00ff0000u) << 16) | ((col & 0x0000ff00u) << 8) | (col & 0x000000ffu);
  return ((col | (col << 8)) >> 1) & 0x7fff7fff7fff7fffull;
}

/* ---- allocation ---- */

static int bmp__size_ok(int32_t x, int32_t y)
{ return x >= 1 && y >= 1 && x <= BMP_MAX_DIM && y <= BMP_MAX_DIM && (uint64_t)x * (uint64_t)y <= BMP_MAX_PIXELS; }

BMP_API bmp_result bmp_gen_new(bmp_gen **out, int32_t xsize, int32_t ysize)
{
  if (!out) return BMP_ERR_ARGUMENT;
  *out = NULL;
  if (!bmp__size_ok(xsize, ysize)) return BMP_ERR_LIMIT;
  bmp_gen *g = (bmp_gen *)BMP_MALLOC(sizeof *g);
  if (!g) return BMP_ERR_OUT_OF_MEMORY;
  g->xsize = xsize;
  g->ysize = ysize;
  g->data = (uint64_t *)BMP_MALLOC((size_t)xsize * (size_t)ysize * 8);
  if (!g->data) {
    BMP_FREE(g);
    return BMP_ERR_OUT_OF_MEMORY;
  }
  memset(g->data, 0, (size_t)xsize * (size_t)ysize * 8);
  *out = g;
  return BMP_OK;
}

BMP_API void bmp_gen_free(bmp_gen *g)
{
  if (!g) return;
  BMP_FREE(g->data);
  BMP_FREE(g);
}

BMP_API void bmp_gen_flat(bmp_gen *g, uint32_t color)
{
  const uint64_t col = bmp_color64(color);
  const size_t n = (size_t)g->xsize * (size_t)g->ysize;
  for (size_t i = 0; i < n; i++) g->data[i] = col;
}

/* ---- Perlin ---- */

/* xInitPerlin: the permutation and the gradient table the bitmap generators use (not the one of the script builtin) */
typedef struct bmp__perlin_tables {
  uint8_t permute[512];
  float random[256][2];
} bmp__perlin_tables;

static void bmp__perlin_init(bmp__perlin_tables *t)
{
  gm_random rnd;
  int32_t key[256];
  gm_random_seed(&rnd, 0);
  for (int i = 0; i < 256; i++) {
    key[i] = gm_random_int16(&rnd);
    t->permute[i] = (uint8_t)i;
  }
  for (int i = 0; i < 255; i++) /* the original's exchange sort: equal keys keep their order */
    for (int j = i + 1; j < 256; j++)
      if (key[i] > key[j]) {
        const int32_t k = key[i];
        key[i] = key[j];
        key[j] = k;
        const uint8_t p = t->permute[i];
        t->permute[i] = t->permute[j];
        t->permute[j] = p;
      }
  memcpy(t->permute + 256, t->permute, 256);
  for (int i = 0; i < 256;) {
    const int32_t x = gm_random_int16(&rnd) - 0x8000;
    const int32_t y = gm_random_int16(&rnd) - 0x8000;
    if (x * x + y * y < 0x8000 * 0x8000) { /* 0x8000*0x8000 is 2^30: no overflow */
      t->random[i][0] = (float)x / 32768.0f;
      t->random[i][1] = (float)y / 32768.0f;
      i++;
    }
  }
}

BMP_API bmp_result bmp_gen_perlin(bmp_gen *g, int32_t freq, int32_t oct, float fadeoff, int32_t seed, int32_t mode, float amp, float gamma, uint32_t col0,
                                  uint32_t col1)
{
  if (!g || !g->data) return BMP_ERR_ARGUMENT;
  if (!bmp__pow2(g->xsize) || !bmp__pow2(g->ysize)) return BMP_ERR_ARGUMENT;
  /* the original shifts by up to freq+oct+16 (undefined beyond 31) and indexes with 1<<i; the editor allows 0..16 for each */
  if (freq < 0 || oct < 0 || freq > 16 || oct > 16) return BMP_ERR_ARGUMENT;

  bmp__perlin_tables *tab = (bmp__perlin_tables *)BMP_MALLOC(sizeof *tab);
  int32_t *nrow = (int32_t *)BMP_MALLOC(sizeof(int32_t) * (size_t)g->xsize);
  const int32_t polyn = g->xsize >> freq;
  int32_t *poly = (int32_t *)BMP_MALLOC(sizeof(int32_t) * (size_t)(polyn > 0 ? polyn : 1));
  if (!tab || !nrow || !poly) {
    BMP_FREE(tab);
    BMP_FREE(nrow);
    BMP_FREE(poly);
    return BMP_ERR_OUT_OF_MEMORY;
  }
  bmp__perlin_init(tab);

  const uint64_t c0 = bmp_color64(col0), c1 = bmp_color64(col1);
  const int32_t shiftx = 16 - bmp__find_lower_power(g->xsize);
  const int32_t shifty = 16 - bmp__find_lower_power(g->ysize);
  uint64_t *tile = g->data;
  seed &= 255;
  mode &= 3;

  int32_t gamma_table[1025];
  for (int i = 0; i < 1025; i++) gamma_table[i] = bmp__mulw(bmp__range7fff(bmp__ftoi(gm_powf((float)i / 1024.0f, gamma) * 0x8000)), 2);

  int32_t noffs;
  if (mode & 1) {
    amp *= 0x8000;
    noffs = 0;
  } else {
    amp *= 0x4000;
    noffs = 0x4000;
  }
  const int32_t ampi = bmp__ftoi(amp);

  int32_t sin_tab[257];
  if (mode & 2)
    for (int x = 0; x < 257; x++) sin_tab[x] = bmp__ftoi(gm_sinf(6.28318530717958647692528676655901f * (float)x / 256.0f) * 0.5f * 65536.0f);
  else
    memset(sin_tab, 0, sizeof sin_tab);

  for (int32_t x = 0; x < polyn; x++) {
    const float f = 1.0f * (float)x / (float)polyn;
    poly[x] = bmp__ftoi(f * f * f * (10 + f * (6 * f - 15)) * 16384.0f);
  }
  if (polyn <= 0) poly[0] = 0;

  for (int32_t y = 0; y < g->ysize; y++) {
    memset(nrow, 0, sizeof(int32_t) * (size_t)g->xsize);
    float s = 1.0f;

    for (int32_t i = freq; i < freq + oct; i++) {
      const int32_t sx = shiftx + i;
      const int32_t xgrp_size = (sx < 16) ? (g->xsize < (1 << (16 - sx)) ? g->xsize : (1 << (16 - sx))) : 1;
      const int32_t groups = (sx < 16) ? g->xsize >> (16 - sx) : g->xsize;
      const int32_t mask = (int32_t)(((1u << i) - 1u) & 255u);
      const int32_t py = (int32_t)((uint32_t)y << ((shifty + i) & 31));

      const int32_t vy = (py >> 16) & mask;
      const int32_t dtx = (int32_t)(1u << (sx & 31));
      const float ty = (float)(py & 0xffff) / 65536.0f;
      const float tyf = ty * ty * ty * (10 + ty * (6 * ty - 15));
      const float ty0f = ty * (1 - tyf);
      const float ty1f = (ty - 1) * tyf;
      const int32_t vy0 = tab->permute[(vy + 0) ^ seed];
      const int32_t vy1 = tab->permute[((vy + 1) & mask) ^ seed];
      const int32_t shf = i - freq;
      const int32_t si = bmp__ftoi(s * 65536.0f);

      if (sx < 16 || (py & 0xffff)) { /* otherwise the contribution is always zero */
        int32_t *rowp = nrow;
        for (int32_t vx = 0; vx < groups; vx++) {
          const int32_t v00 = tab->permute[((vx + 0) & mask) + vy0];
          const int32_t v01 = tab->permute[((vx + 1) & mask) + vy0];
          const int32_t v10 = tab->permute[((vx + 0) & mask) + vy1];
          const int32_t v11 = tab->permute[((vx + 1) & mask) + vy1];

          const float f_0h = tab->random[v00][0] + (tab->random[v10][0] - tab->random[v00][0]) * tyf;
          const float f_1h = tab->random[v01][0] + (tab->random[v11][0] - tab->random[v01][0]) * tyf;
          const float f_0v = tab->random[v00][1] * ty0f + tab->random[v10][1] * ty1f;
          const float f_1v = tab->random[v01][1] * ty0f + tab->random[v11][1] * ty1f;

          int32_t fa = bmp__ftoi(f_0v * 65536.0f);
          int32_t fb = bmp__ftoi((f_1v - f_1h) * 65536.0f);
          const int32_t fad = bmp__ftoi(f_0h * (float)dtx);
          const int32_t fbd = bmp__ftoi(f_1h * (float)dtx);

          for (int32_t xg = 0; xg < xgrp_size; xg++) {
            const int32_t pi = (int32_t)((uint32_t)xg << (shf & 31));
            int32_t nni = bmp__addw(fa, bmp__sar(bmp__mulw(bmp__subw(fb, fa), pi < polyn ? poly[pi] : 0), 14));
            switch (mode) {
            case 0: break;
            case 1: nni = bmp__abs(nni); break;
            case 3: nni &= 0x7fff; /* fall through */
            case 2: {
              const int32_t ind = (bmp__sar(nni, 8)) & 0xff;
              nni = bmp__addw(sin_tab[ind], bmp__sar(bmp__mulw(bmp__subw(sin_tab[ind + 1], sin_tab[ind]), nni & 0xff), 8));
              break;
            }
            }
            *rowp = bmp__addw(*rowp, bmp__mulshift(nni, si));
            rowp++;
            fa = bmp__addw(fa, fad);
            fb = bmp__addw(fb, fbd);
          }
        }
      }
      s *= fadeoff;
    }

    for (int32_t x = 0; x < g->xsize; x++) {
      const int32_t value = bmp__range7fff(bmp__addw(bmp__mulshift(nrow[x], ampi), noffs));
      const int32_t vi = value >> 5;
      const int32_t fade = bmp__addw(gamma_table[vi], bmp__sar(bmp__mulw(bmp__subw(gamma_table[vi + 1], gamma_table[vi]), value & 31), 5));
      *tile++ = bmp__fade(c0, c1, fade);
    }
  }

  BMP_FREE(tab);
  BMP_FREE(nrow);
  BMP_FREE(poly);
  return BMP_OK;
}

/* ---- Cell ---- */

BMP_API bmp_result bmp_gen_cell(bmp_gen *g, uint32_t col0, uint32_t col1, uint32_t col2, int32_t max, int32_t seed, float amp, float gamma, int32_t mode,
                                float mindistf, int32_t percent, float aspect)
{
  if (!g || !g->data) return BMP_ERR_ARGUMENT;
  if (!bmp__pow2(g->xsize) || !bmp__pow2(g->ysize)) return BMP_ERR_ARGUMENT;
  if (max < 1 || max > 255) return BMP_ERR_ARGUMENT;

  int32_t cells[256][4];
  int32_t dx, dy, px, py, dist;
  gm_random_mt rnd;
  gm_random_mt_seed(&rnd, (uint32_t)seed);
  for (int32_t i = 0; i < max; i++) {
    cells[i][0] = gm_random_mt_int(&rnd, 0x4000);
    cells[i][1] = gm_random_mt_int(&rnd, 0x4000);
    cells[i][2] = gm_random_mt_int(&rnd, 0x4000);
    cells[i][3] = 0;
  }

  int32_t mdist = bmp__ftoi(mindistf * 0x4000);
  mdist = bmp__mulw(mdist, mdist);
  for (int32_t i = 1; i < max;) {
    if ((mode & 2) && (int32_t)gm_random_mt_int(&rnd, 255) < percent) cells[i][2] = 0xffff;
    px = ((cells[i][0]) & 0x3fff) - 0x2000;
    py = ((cells[i][1]) & 0x3fff) - 0x2000;
    int cut = 0;
    for (int32_t j = 0; j < i && !cut; j++) {
      dx = ((cells[j][0] - px) & 0x3fff) - 0x2000;
      dy = ((cells[j][1] - py) & 0x3fff) - 0x2000;
      dist = dx * dx + dy * dy;
      if (dist < mdist) cut = 1;
    }
    if (cut) {
      max--;
      cells[i][0] = cells[max][0];
      cells[i][1] = cells[max][1];
      cells[i][2] = cells[max][2];
    } else {
      i++;
    }
  }

  const int32_t shiftx = 14 - bmp__find_lower_power(g->xsize);
  const int32_t shifty = 14 - bmp__find_lower_power(g->ysize);
  const uint64_t c0 = bmp_color64(col1);
  const uint64_t c1 = bmp_color64(col0);
  const uint64_t cb = bmp_color64(col2);
  aspect = gm_powf(2, aspect);

  float aspdiv;
  int32_t aspf;
  int flipxy;
  if (aspect >= 1.0f) {
    aspf = bmp__ftoi(65536 / (aspect * aspect));
    aspdiv = aspect / 16384.0f;
    flipxy = 0;
  } else {
    aspf = bmp__ftoi(aspect * aspect * 65536);
    aspdiv = 1.0f / (16384.0f * aspect);
    flipxy = 1;
  }

  if (flipxy)
    for (int32_t i = 0; i < max; i++) {
      const int32_t t = cells[i][0];
      cells[i][0] = cells[i][1];
      cells[i][1] = t;
    }

  const int32_t tile_size = 16;
  for (int32_t by = 0; by < g->ysize; by += tile_size) {
    for (int32_t bx = 0; bx < g->xsize; bx += tile_size) {
      /* for all cells, a lower bound of the distance to the tile */
      int32_t px0 = bmp__wrap((uint32_t)bx << shiftx), px1 = bmp__wrap((uint32_t)(bx + tile_size - 1) << shiftx);
      int32_t py0 = bmp__wrap((uint32_t)by << shifty), py1 = bmp__wrap((uint32_t)(by + tile_size - 1) << shifty);
      if (flipxy) {
        int32_t t = px0;
        px0 = py0;
        py0 = t;
        t = px1;
        px1 = py1;
        py1 = t;
      }

      for (int32_t i = 0; i < max; i++) {
        dx = ((cells[i][0] - px0) & 0x3fff) - 0x2000;
        dy = ((cells[i][0] - px1) & 0x3fff) - 0x2000;
        if ((dx ^ dy) <= 0) {
          cells[i][3] = 0;
        } else {
          const int32_t a = bmp__abs(dx), b = bmp__abs(dy);
          dx = a < b ? a : b;
          cells[i][3] = bmp__mulshift(dx * dx, aspf);
        }

        dx = ((cells[i][1] - py0) & 0x3fff) - 0x2000;
        dy = ((cells[i][1] - py1) & 0x3fff) - 0x2000;
        if ((dx ^ dy) > 0) {
          const int32_t a = bmp__abs(dx), b = bmp__abs(dy);
          dy = a < b ? a : b;
          cells[i][3] = bmp__addw(cells[i][3], dy * dy);
        }
      }

      /* insertion sort by it (stable: the order of equal bounds is what the previous tile left) */
      for (int32_t i = 1; i < max; i++) {
        const int32_t x = cells[i][0], y = cells[i][1], c = cells[i][2];
        const int32_t d = cells[i][3];
        int32_t j = i;
        while (j && cells[j - 1][3] > d) {
          cells[j][0] = cells[j - 1][0];
          cells[j][1] = cells[j - 1][1];
          cells[j][2] = cells[j - 1][2];
          cells[j][3] = cells[j - 1][3];
          j--;
        }
        cells[j][0] = x;
        cells[j][1] = y;
        cells[j][2] = c;
        cells[j][3] = d;
      }

      /* render the tile (clipped to the bitmap) */
      const int32_t tw = g->xsize - bx < tile_size ? g->xsize - bx : tile_size;
      const int32_t th = g->ysize - by < tile_size ? g->ysize - by : tile_size;
      for (int32_t ty = 0; ty < th; ty++) {
        uint64_t *tile = g->data + (size_t)(by + ty) * (size_t)g->xsize + (size_t)bx;
        py = bmp__wrap((uint32_t)(by + ty) << shifty);

        for (int32_t tx = 0; tx < tw; tx++) {
          int32_t x, y;
          px = bmp__wrap((uint32_t)(bx + tx) << shiftx);
          if (flipxy) {
            x = py;
            y = px;
          } else {
            x = px;
            y = py;
          }

          int32_t best = 0x8000 * 0x8000, best2 = 0x8000 * 0x8000, besti = -1;

          for (int32_t i = 0; i < max && best2 > cells[i][3]; i++) {
            dx = ((cells[i][0] - x) & 0x3fff) - 0x2000;
            dy = ((cells[i][1] - y) & 0x3fff) - 0x2000;
            dist = bmp__addw(bmp__mulshift(dx * dx, aspf), dy * dy);
            if (dist < best) {
              best2 = best;
              best = dist;
              besti = i;
            } else if (dist > best && dist < best2) {
              best2 = dist;
            }
          }

          float v0 = gm_sqrtf((float)best) * aspdiv;
          if (mode & 1) {
            const float v1 = gm_sqrtf((float)best2) * aspdiv;
            if (v0 + v1 > 0.00001f)
              v0 = (v1 - v0) / (v1 + v0);
            else
              v0 = 0;
          }
          int32_t val = bmp__mulw(bmp__range7fff(bmp__ftoi(gm_powf(v0 * amp, gamma) * 0x8000)), 2);
          if (mode & 4) val = bmp__subw(0x10000, val);

          if (mode & 2) {
            const int32_t cc_value = besti >= 0 ? cells[besti][2] : 0;
            uint64_t cc = bmp__fade(c0, c1, bmp__mulw(cc_value, 4));
            if (cc_value == 0xffff) cc = cb;
            *tile = bmp__fade(cc, cb, val);
          } else {
            *tile = bmp__fade(c0, c1, val);
          }
          tile++;
        }
      }
    }
  }
  return BMP_OK;
}

/* ---- Rotate ---- */

typedef struct bmp__bilinear {
  const uint64_t *src;
  int32_t xshift;
  int32_t xsize1, ysize1;
  uint32_t xmax1, ymax1;
  uint32_t xam, yam;
} bmp__bilinear;

static void bmp__bilinear_setup(bmp__bilinear *c, const uint64_t *src, int32_t w, int32_t h, int32_t b)
{
  c->src = src;
  c->xshift = bmp__find_lower_power(w);
  c->xsize1 = w - 1;
  c->ysize1 = h - 1;
  c->xmax1 = ((uint32_t)w << 16) - 1;
  c->ymax1 = ((uint32_t)h << 16) - 1;
  c->xam = (b & 1) ? ~0u : c->xmax1;
  c->yam = (b & 2) ? ~0u : c->ymax1;
}

static uint32_t bmp__clamp_coord(uint32_t wrap, uint32_t max1) { return (wrap <= max1) ? wrap : (~(uint32_t)bmp__sar((int32_t)wrap, 31) & max1); }

static uint64_t bmp__point_filter(const bmp__bilinear *c, int32_t u, int32_t v)
{
  u = bmp__addw(u, 0x8000);
  v = bmp__addw(v, 0x8000);
  const uint32_t u_clamp = bmp__clamp_coord((uint32_t)u & c->xam, c->xmax1);
  const uint32_t v_clamp = bmp__clamp_coord((uint32_t)v & c->yam, c->ymax1);
  return c->src[((size_t)(v_clamp >> 16) << c->xshift) + (u_clamp >> 16)];
}

static uint64_t bmp__bilinear_filter(const bmp__bilinear *c, int32_t u, int32_t v)
{
  const uint32_t u_clamp = bmp__clamp_coord((uint32_t)u & c->xam, c->xmax1);
  const uint32_t v_clamp = bmp__clamp_coord((uint32_t)v & c->yam, c->ymax1);
  const uint16_t fadeu = (uint16_t)((uint16_t)u_clamp >> 1), fadev = (uint16_t)((uint16_t)v_clamp >> 1);
  const int32_t u0 = (int32_t)(u_clamp >> 16), v0 = (int32_t)(v_clamp >> 16);
  const size_t s0 = (size_t)v0 << c->xshift;
  const int32_t u1 = (u0 + 1) & c->xsize1, v1 = (v0 + 1) & c->ysize1;
  const size_t s1 = (size_t)v1 << c->xshift;
  const uint64_t pix00 = c->src[s0 + (size_t)u0], pix01 = c->src[s0 + (size_t)u1];
  const uint64_t pix10 = c->src[s1 + (size_t)u0], pix11 = c->src[s1 + (size_t)u1];
  uint16_t out[4];
  for (int i = 0; i < 4; i++) {
    const uint16_t p00 = (uint16_t)bmp__lane(pix00, i), p01 = (uint16_t)bmp__lane(pix01, i);
    const uint16_t p10 = (uint16_t)bmp__lane(pix10, i), p11 = (uint16_t)bmp__lane(pix11, i);
    /* horizontal lerp */
    const int16_t dhor0 = (int16_t)(uint16_t)(p01 - p00), dhor1 = (int16_t)(uint16_t)(p11 - p10);
    const uint16_t dfs0 = (uint16_t)((uint16_t)bmp__mulhi(dhor0, (int16_t)fadeu) << 1);
    const uint16_t dfs1 = (uint16_t)((uint16_t)bmp__mulhi(dhor1, (int16_t)fadeu) << 1);
    const uint16_t row0 = (uint16_t)(p00 + dfs0), row1 = (uint16_t)(p10 + dfs1);
    /* vertical lerp, biased by 0x8000 so that the unsigned saturation below clamps at both ends */
    const uint16_t row0a = (uint16_t)(row0 + 0x8000u);
    const int16_t dvert = (int16_t)(uint16_t)(row1 - row0);
    const uint16_t dfverts = (uint16_t)((uint16_t)bmp__mulhi(dvert, (int16_t)fadev) << 1);
    const uint16_t fin = (uint16_t)(row0a + dfverts);
    out[i] = fin > 0x8000u ? (uint16_t)(fin - 0x8000u) : 0;
  }
  return bmp__pack(out);
}

BMP_API bmp_result bmp_gen_rotate(bmp_gen *dst, const bmp_gen *in, float cx, float cy, float angle, float sx, float sy, float tx, float ty, int32_t border)
{
  if (!dst || !dst->data || !in || !in->data || dst == in) return BMP_ERR_ARGUMENT;
  if (!bmp__pow2(in->xsize) || !bmp__pow2(in->ysize)) return BMP_ERR_ARGUMENT;
  const int32_t xs = in->xsize, ys = in->ysize, txs = dst->xsize, tys = dst->ysize;
  const float rotangle = angle * 6.28318530717958647692528676655901f;

  const int32_t m00 = bmp__ftoi(gm_cosf(rotangle) * 0x10000 * (float)xs / (sx * (float)txs));
  const int32_t m01 = bmp__ftoi(gm_sinf(rotangle) * 0x10000 * (float)ys / (sx * (float)txs));
  const int32_t m10 = bmp__ftoi(-gm_sinf(rotangle) * 0x10000 * (float)xs / (sy * (float)tys));
  const int32_t m11 = bmp__ftoi(gm_cosf(rotangle) * 0x10000 * (float)ys / (sy * (float)tys));
  const int32_t m20 = bmp__ftoi(tx * (float)xs * 0x10000 - ((float)bmp__mulw(txs, m00) * cx + (float)bmp__mulw(tys, m10) * cy));
  const int32_t m21 = bmp__ftoi(ty * (float)ys * 0x10000 - ((float)bmp__mulw(txs, m01) * cx + (float)bmp__mulw(tys, m11) * cy));

  bmp__bilinear ctx;
  bmp__bilinear_setup(&ctx, in->data, xs, ys, border);
  uint64_t *d = dst->data;
  for (int32_t y = 0; y < tys; y++) {
    int32_t u = bmp__addw(bmp__mulw(y, m10), m20);
    int32_t v = bmp__addw(bmp__mulw(y, m11), m21);
    for (int32_t x = 0; x < txs; x++) {
      *d++ = (border & 4) ? bmp__point_filter(&ctx, u, v) : bmp__bilinear_filter(&ctx, u, v);
      u = bmp__addw(u, m00);
      v = bmp__addw(v, m01);
    }
  }
  return BMP_OK;
}

/* ---- sImage ---- */

BMP_API bmp_result bmp_image_new(bmp_image **out, int32_t xsize, int32_t ysize)
{
  if (!out) return BMP_ERR_ARGUMENT;
  *out = NULL;
  if (!bmp__size_ok(xsize, ysize)) return BMP_ERR_LIMIT;
  bmp_image *img = (bmp_image *)BMP_MALLOC(sizeof *img);
  if (!img) return BMP_ERR_OUT_OF_MEMORY;
  img->xsize = xsize;
  img->ysize = ysize;
  img->data = (uint32_t *)BMP_MALLOC((size_t)xsize * (size_t)ysize * 4);
  if (!img->data) {
    BMP_FREE(img);
    return BMP_ERR_OUT_OF_MEMORY;
  }
  *out = img;
  return BMP_OK;
}

BMP_API void bmp_image_free(bmp_image *img)
{
  if (!img) return;
  BMP_FREE(img->data);
  BMP_FREE(img);
}

BMP_API bmp_result bmp_image_from_gen(bmp_image **out, const bmp_gen *g)
{
  if (!out) return BMP_ERR_ARGUMENT;
  *out = NULL;
  if (!g || !g->data) return BMP_ERR_ARGUMENT;
  bmp_image *img;
  const bmp_result r = bmp_image_new(&img, g->xsize, g->ysize);
  if (r != BMP_OK) return r;
  const size_t n = (size_t)g->xsize * (size_t)g->ysize;
  for (size_t i = 0; i < n; i++) {
    const uint64_t p = g->data[i];
    uint32_t px = 0;
    for (int k = 0; k < 4; k++) px |= (uint32_t)((uint8_t)(((uint32_t)(uint16_t)(p >> (16 * k)) >> 7) & 0x7fff)) << (8 * k);
    img->data[i] = px;
  }
  *out = img;
  return BMP_OK;
}

BMP_API bmp_result bmp_image_half(bmp_image **out, const bmp_image *img)
{
  if (!out) return BMP_ERR_ARGUMENT;
  *out = NULL;
  if (!img || img->xsize <= 1 || img->ysize <= 1) return BMP_ERR_ARGUMENT;
  bmp_image *h;
  const bmp_result r = bmp_image_new(&h, img->xsize / 2, img->ysize / 2);
  if (r != BMP_OK) return r;
  for (int32_t y = 0; y < h->ysize; y++)
    for (int32_t x = 0; x < h->xsize; x++) {
      const uint32_t p0 = img->data[(size_t)(x * 2 + 0) + (size_t)(y * 2 + 0) * (size_t)img->xsize];
      const uint32_t p1 = img->data[(size_t)(x * 2 + 1) + (size_t)(y * 2 + 0) * (size_t)img->xsize];
      const uint32_t p2 = img->data[(size_t)(x * 2 + 0) + (size_t)(y * 2 + 1) * (size_t)img->xsize];
      const uint32_t p3 = img->data[(size_t)(x * 2 + 1) + (size_t)(y * 2 + 1) * (size_t)img->xsize];
      uint32_t px = 0;
      for (int k = 0; k < 4; k++) {
        const uint32_t sh = 8u * (uint32_t)k;
        px |= ((((p0 >> sh) & 255) + ((p1 >> sh) & 255) + ((p2 >> sh) & 255) + ((p3 >> sh) & 255) + 2) / 4) << sh;
      }
      h->data[(size_t)y * (size_t)h->xsize + (size_t)x] = px;
    }
  *out = h;
  return BMP_OK;
}

BMP_API int bmp_image_has_alpha(const bmp_image *img)
{
  const size_t n = (size_t)img->xsize * (size_t)img->ysize;
  for (size_t i = 0; i < n; i++)
    if ((img->data[i] >> 24) != 255) return 1;
  return 0;
}

/* ---- sImageData ---- */

BMP_API void bmp_texture_free(bmp_texture *t)
{
  if (!t) return;
  BMP_FREE(t->data);
  BMP_FREE(t->atlas);
  BMP_FREE(t);
}

/* sGetPixelFormatInfo for the formats this library knows; 0 for the others */
static int32_t bmp__bits_per_pixel(int32_t format)
{
  switch (format & BMP_TEX_FORMAT) {
  case BMP_TEX_ARGB8888:
  case BMP_TEX_R32F: return 32;
  case BMP_TEX_A8:
  case BMP_TEX_I8: return 8;
  case BMP_TEX_R16F: return 16;
  case BMP_TEX_ARGB16F: return 64;
  case BMP_TEX_ARGB32F: return 128;
  default: return 0;
  }
}

BMP_API int bmp_texture_level(const bmp_texture *t, int32_t m, size_t *offset, int32_t *xsize, int32_t *ysize, size_t *bytes)
{
  if (!t || m < 0 || m >= t->mipmaps) return 0;
  size_t off = 0;
  int32_t x = t->xsize, y = t->ysize;
  for (int32_t i = 0; i < m; i++) {
    off += (size_t)x * (size_t)y * (size_t)t->bits_per_pixel / 8;
    x >>= 1;
    y >>= 1;
  }
  if (offset) *offset = off;
  if (xsize) *xsize = x;
  if (ysize) *ysize = y;
  if (bytes) *bytes = (size_t)x * (size_t)y * (size_t)t->bits_per_pixel / 8;
  return 1;
}

/* sImageData::Init2 for a 2D texture: how many levels and bytes. mipmaps 0 asks for as many as there are */
static int bmp__layout(int32_t format, int32_t mipmaps, int32_t xs, int32_t ys, int32_t *levels, size_t *bytes, int32_t *bpp)
{
  *bpp = bmp__bits_per_pixel(format);
  if (!*bpp) return 0;
  if (mipmaps == 0) mipmaps = 32;
  if (format & BMP_TEX_NOMIPMAPS) mipmaps = 1;
  int64_t mipsize = (int64_t)xs * ys * *bpp / 8;
  int64_t total = 0;
  int32_t n = 0;
  while (n < mipmaps && xs >= 1 && ys >= 1) {
    total += mipsize;
    xs /= 2;
    ys /= 2;
    mipsize /= 4;
    n++;
  }
  *levels = n;
  *bytes = (size_t)total;
  return n >= 1;
}

static bmp_result bmp__texture_new(bmp_texture **out, int32_t format, int32_t mipmaps, int32_t xs, int32_t ys)
{
  *out = NULL;
  if (!bmp__size_ok(xs, ys)) return BMP_ERR_LIMIT;
  int32_t levels, bpp;
  size_t bytes;
  if (!bmp__layout(format, mipmaps, xs, ys, &levels, &bytes, &bpp)) return BMP_ERR_UNSUPPORTED;
  bmp_texture *t = (bmp_texture *)BMP_MALLOC(sizeof *t);
  if (!t) return BMP_ERR_OUT_OF_MEMORY;
  memset(t, 0, sizeof *t);
  t->format = format;
  t->xsize = xs;
  t->ysize = ys;
  t->mipmaps = levels;
  t->bits_per_pixel = bpp;
  t->data_size = bytes;
  t->data = (uint8_t *)BMP_MALLOC(bytes ? bytes : 1);
  if (!t->data) {
    BMP_FREE(t);
    return BMP_ERR_OUT_OF_MEMORY;
  }
  memset(t->data, 0, bytes);
  *out = t;
  return BMP_OK;
}

/* sImageData::ConvertFrom(sImage): the level 0 converted, then each level from the halved image of the one before */
static bmp_result bmp__convert_from_image(bmp_texture *t, const bmp_image *orig)
{
  const bmp_image *img = orig;
  bmp_image *own = NULL;
  uint8_t *d = t->data;
  for (int32_t m = 0;;) {
    const size_t pc = (size_t)(orig->xsize >> m) * (size_t)(orig->ysize >> m);
    switch (t->format & BMP_TEX_FORMAT) {
    case BMP_TEX_ARGB8888:
      for (size_t i = 0; i < pc; i++) {
        const uint32_t p = img->data[i];
        d[i * 4 + 0] = (uint8_t)p;
        d[i * 4 + 1] = (uint8_t)(p >> 8);
        d[i * 4 + 2] = (uint8_t)(p >> 16);
        d[i * 4 + 3] = (uint8_t)(p >> 24);
      }
      d += pc * 4;
      break;
    case BMP_TEX_A8:
      for (size_t i = 0; i < pc; i++) *d++ = (uint8_t)(img->data[i] >> 24);
      break;
    case BMP_TEX_I8:
      for (size_t i = 0; i < pc; i++) {
        const uint32_t p = img->data[i];
        *d++ = (uint8_t)((11 * (p & 255) + 59 * ((p >> 8) & 255) + 30 * ((p >> 16) & 255)) / 100);
      }
      break;
    default: bmp_image_free(own); return BMP_ERR_UNSUPPORTED;
    }
    m++;
    if (m >= t->mipmaps) break;
    bmp_image *half;
    const bmp_result r = bmp_image_half(&half, img);
    if (r != BMP_OK) {
      bmp_image_free(own);
      return r;
    }
    bmp_image_free(own);
    own = half;
    img = half;
  }
  bmp_image_free(own);
  return BMP_OK;
}

static bmp_result bmp__texture_from_image(const bmp_image *img, int32_t format, bmp_texture **out)
{
  bmp_texture *t;
  bmp_result r = bmp__texture_new(&t, format, 0, img->xsize, img->ysize);
  if (r != BMP_OK) {
    *out = NULL;
    return r;
  }
  r = bmp__convert_from_image(t, img);
  if (r != BMP_OK) {
    bmp_texture_free(t);
    *out = NULL;
    return r;
  }
  *out = t;
  return BMP_OK;
}

BMP_API bmp_result bmp_make_texture(const bmp_gen *in, int32_t format, int32_t flags, bmp_texture **out)
{
  static const int32_t modes[] = { BMP_TEX_ARGB8888, BMP_TEX_A8, BMP_TEX_I8, BMP_TEX_DXT1, BMP_TEX_DXT1A, BMP_TEX_DXT3, BMP_TEX_DXT5 };
  if (!out) return BMP_ERR_ARGUMENT;
  *out = NULL;
  if (!in || !in->data || format < 0 || format > 6) return BMP_ERR_ARGUMENT;
  int32_t f = modes[format] | BMP_TEX_2D;
  if (flags & 1) f |= BMP_TEX_NOMIPMAPS;
  bmp_image *img;
  bmp_result r = bmp_image_from_gen(&img, in);
  if (r != BMP_OK) return r;
  const int32_t asked = bmp__is_dxt(f) ? f & BMP_TEX_FORMAT : 0;
  if (asked) f = (f & ~BMP_TEX_FORMAT) | BMP_TEX_ARGB8888;
  r = bmp__texture_from_image(img, f, out);
  bmp_image_free(img);
  if (r == BMP_OK) (*out)->requested_format = asked;
  return r;
}

/* the 4 channels of a pixel as 0..1 floats, in the order the float formats store them: r g b a */
static float bmp__chan(uint64_t v, int shift) { return (float)((v >> shift) & 0x7fff) / (float)0x7fff; }

static uint16_t bmp__float_to_half(float f)
{
  uint32_t i;
  memcpy(&i, &f, 4);
  return (uint16_t)(((i & 0x80000000u) >> 16) | (((i & 0x7f800000u) >> 13) - (127u << 10) + (15u << 10)) | ((i & 0x007fe000u) >> 13));
}

BMP_API bmp_result bmp_make_texture2(const bmp_gen *in, int32_t format, int32_t texture_quality, bmp_texture **out)
{
  static const int32_t modes[] = { 0,
                                   BMP_TEX_ARGB8888,
                                   BMP_TEX_A8,
                                   BMP_TEX_I8,
                                   BMP_TEX_DXT1,
                                   BMP_TEX_DXT1A,
                                   BMP_TEX_DXT3,
                                   BMP_TEX_DXT5,
                                   BMP_TEX_R16F,
                                   BMP_TEX_R32F,
                                   BMP_TEX_ARGB16F,
                                   BMP_TEX_ARGB32F };
  if (!out) return BMP_ERR_ARGUMENT;
  *out = NULL;
  if (!in || !in->data || format < 0 || format > 11) return BMP_ERR_ARGUMENT;
  int32_t f = modes[format];
  const size_t n = (size_t)in->xsize * (size_t)in->ysize;
  if (f == BMP_TEX_R16F || f == BMP_TEX_R32F || f == BMP_TEX_ARGB16F || f == BMP_TEX_ARGB32F) {
    bmp_texture *t;
    const bmp_result r = bmp__texture_new(&t, f | BMP_TEX_2D, 1, in->xsize, in->ysize);
    if (r != BMP_OK) return r;
    for (size_t i = 0; i < n; i++) {
      const uint64_t v = in->data[i];
      if (f == BMP_TEX_R16F) {
        const uint16_t h = bmp__float_to_half(bmp__chan(v, 32));
        memcpy(t->data + i * 2, &h, 2);
      } else if (f == BMP_TEX_R32F) {
        const float x = bmp__chan(v, 32);
        memcpy(t->data + i * 4, &x, 4);
      } else if (f == BMP_TEX_ARGB16F) {
        const uint16_t h[4] = { bmp__float_to_half(bmp__chan(v, 32)), bmp__float_to_half(bmp__chan(v, 8)), bmp__float_to_half(bmp__chan(v, 0)),
                                bmp__float_to_half(bmp__chan(v, 48)) };
        memcpy(t->data + i * 8, h, 8);
      } else {
        const float x[4] = { bmp__chan(v, 32), bmp__chan(v, 8), bmp__chan(v, 0), bmp__chan(v, 48) };
        memcpy(t->data + i * 16, x, 16);
      }
    }
    *out = t;
    return BMP_OK;
  }
  bmp_image *img;
  bmp_result r = bmp_image_from_gen(&img, in);
  if (r != BMP_OK) return r;
  int32_t asked = 0;
  if (f == 0) {
    if (texture_quality > 0) asked = bmp_image_has_alpha(img) ? BMP_TEX_DXT5 : BMP_TEX_DXT1;
    if (texture_quality > 1 && img->xsize > 1 && img->ysize > 1) { /* the original halves the bitmap at quality 2 (and asserts that it can) */
      bmp_image *h;
      r = bmp_image_half(&h, img);
      bmp_image_free(img);
      if (r != BMP_OK) return r;
      img = h;
    }
    f = BMP_TEX_ARGB8888;
  } else if (bmp__is_dxt(f)) {
    asked = f;
    f = BMP_TEX_ARGB8888;
  }
  r = bmp__texture_from_image(img, f | BMP_TEX_2D, out);
  bmp_image_free(img);
  if (r == BMP_OK) (*out)->requested_format = asked;
  return r;
}

/* ---- .wz4tex: Texture2D::Serialize_ over sReader ---- */

typedef struct bmp__reader {
  const uint8_t *d;
  size_t size, pos;
  bmp_result err;
  size_t err_pos;
} bmp__reader;

static void bmp__fail(bmp__reader *r, bmp_result e)
{
  if (r->err == BMP_OK) {
    r->err = e;
    r->err_pos = r->pos;
  }
}

static uint32_t bmp__u32(bmp__reader *r)
{
  if (r->err != BMP_OK) return 0;
  if (r->size - r->pos < 4) {
    bmp__fail(r, BMP_ERR_TRUNCATED);
    return 0;
  }
  const uint8_t *p = r->d + r->pos;
  r->pos += 4;
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void bmp__align(bmp__reader *r)
{
  r->pos = (r->pos + 3) & ~(size_t)3;
  if (r->pos > r->size) { /* the padding is not there */
    bmp__fail(r, BMP_ERR_TRUNCATED);
    r->pos = r->size;
  }
}

static int32_t bmp__header(bmp__reader *r, uint32_t id, int32_t current)
{
  bmp__align(r);
  if (bmp__u32(r) != 0x3c3c3c3cu) bmp__fail(r, BMP_ERR_FORMAT);
  if (bmp__u32(r) != id) bmp__fail(r, BMP_ERR_FORMAT);
  const int32_t version = (int32_t)bmp__u32(r);
  if (r->err == BMP_OK && version > current) bmp__fail(r, BMP_ERR_VERSION);
  return version;
}

static void bmp__footer(bmp__reader *r)
{
  if (bmp__u32(r) != 0x3e3e3e3eu) bmp__fail(r, BMP_ERR_FORMAT);
}

BMP_API bmp_result bmp_texture_read(const void *data, size_t size, bmp_texture **out, size_t *where)
{
  enum { ID_IMAGEDATA = 0x00010004, ID_ATLAS = 0x0005002b, ID_TEXTURE2D = 0x0005002d };
  if (where) *where = 0;
  if (!out) return BMP_ERR_ARGUMENT;
  *out = NULL;
  if (!data && size) return BMP_ERR_ARGUMENT;
  bmp__reader rd = { (const uint8_t *)data, size, 0, BMP_OK, 0 };
  bmp__reader *r = &rd;
  bmp_texture *t = NULL;

  /* a file that starts with the image data itself is the old format, without the wrapper and the atlas */
  int old_format = 0;
  if (size >= 8) {
    const size_t at = 0;
    uint32_t a = (uint32_t)rd.d[at + 4] | (uint32_t)rd.d[at + 5] << 8 | (uint32_t)rd.d[at + 6] << 16 | (uint32_t)rd.d[at + 7] << 24;
    old_format = a == (uint32_t)ID_IMAGEDATA;
  }
  if (!old_format) bmp__header(r, ID_TEXTURE2D, 1);

  const int32_t version = bmp__header(r, ID_IMAGEDATA, 3);
  if (r->err == BMP_OK && version == 0) bmp__fail(r, BMP_ERR_FORMAT); /* a header without data: the original then fails its own check */
  const int32_t format = (int32_t)bmp__u32(r);
  const int32_t sx = (int32_t)bmp__u32(r), sy = (int32_t)bmp__u32(r), sz = (int32_t)bmp__u32(r);
  const int32_t mips = (int32_t)bmp__u32(r);
  const int32_t pal = (int32_t)bmp__u32(r);
  const int32_t data_size = (int32_t)bmp__u32(r);
  (void)bmp__u32(r); /* NameId */
  int32_t codec = 0;
  if (r->err == BMP_OK && version >= 3) {
    (void)bmp__u32(r); /* Quality */
    codec = (int32_t)bmp__u32(r);
  }
  if (r->err != BMP_OK) goto fail;

  if ((format & BMP_TEX_TYPE_MASK) != BMP_TEX_2D) {
    bmp__fail(r, BMP_ERR_UNSUPPORTED);
    goto fail;
  } /* cube, volume: not in the production */
  if (codec != 0 || pal != 0) {
    bmp__fail(r, BMP_ERR_UNSUPPORTED);
    goto fail;
  }
  const int32_t bpp = bmp__bits_per_pixel(format);
  if (!bpp) {
    bmp__fail(r, BMP_ERR_UNSUPPORTED);
    goto fail;
  }
  if (!bmp__size_ok(sx, sy) || sz > 1 || sz < 0) {
    bmp__fail(r, BMP_ERR_LIMIT);
    goto fail;
  }
  if (mips < 1 || mips > 32) {
    bmp__fail(r, BMP_ERR_FORMAT);
    goto fail;
  }
  {
    /* the levels the header claims must exist, and the data must hold them (sImageData::Serialize_ computes UnpackedSize the same way) */
    size_t unpacked = 0;
    for (int32_t m = 0; m < mips; m++) {
      const int32_t x = sx >> m, y = sy >> m;
      if (x < 1 || y < 1) {
        bmp__fail(r, BMP_ERR_FORMAT);
        goto fail;
      }
      unpacked += (size_t)x * (size_t)y * (size_t)bpp / 8;
    }
    if (data_size < 0 || (size_t)data_size < unpacked || (size_t)data_size > (size_t)BMP_MAX_PIXELS * 16u * 2u) {
      bmp__fail(r, BMP_ERR_FORMAT);
      goto fail;
    }
    /* ArrayU32 / ArrayU8 of the data, then Align and Footer */
    if (rd.size - rd.pos < (size_t)data_size) {
      bmp__fail(r, BMP_ERR_TRUNCATED);
      goto fail;
    }
    t = (bmp_texture *)BMP_MALLOC(sizeof *t);
    if (!t) {
      bmp__fail(r, BMP_ERR_OUT_OF_MEMORY);
      goto fail;
    }
    memset(t, 0, sizeof *t);
    t->format = format;
    t->xsize = sx;
    t->ysize = sy;
    t->mipmaps = mips;
    t->bits_per_pixel = bpp;
    t->data_size = (size_t)data_size;
    t->data = (uint8_t *)BMP_MALLOC((size_t)data_size ? (size_t)data_size : 1);
    if (!t->data) {
      bmp__fail(r, BMP_ERR_OUT_OF_MEMORY);
      goto fail;
    }
    memcpy(t->data, rd.d + rd.pos, (size_t)data_size);
    rd.pos += (size_t)data_size;
  }
  bmp__align(r);
  bmp__footer(r);

  if (!old_format) {
    const int32_t av = bmp__header(r, ID_ATLAS, 2);
    const int32_t n = (int32_t)bmp__u32(r);
    if (r->err == BMP_OK && (n < 0 || n > BMP_MAX_ATLAS)) bmp__fail(r, BMP_ERR_LIMIT);
    if (r->err == BMP_OK && n > 0) {
      const size_t entry = av >= 2 ? 32 : 16;
      if ((rd.size - rd.pos) / entry < (size_t)n) bmp__fail(r, BMP_ERR_TRUNCATED);
    }
    if (r->err != BMP_OK) goto fail;
    if (n > 0) {
      t->atlas = (bmp_atlas_entry *)BMP_MALLOC(sizeof(bmp_atlas_entry) * (size_t)n);
      if (!t->atlas) {
        bmp__fail(r, BMP_ERR_OUT_OF_MEMORY);
        goto fail;
      }
      memset(t->atlas, 0, sizeof(bmp_atlas_entry) * (size_t)n);
      t->n_atlas = (uint32_t)n;
      for (int32_t i = 0; i < n; i++) {
        for (int k = 0; k < 4; k++) t->atlas[i].pixels[k] = (int32_t)bmp__u32(r);
        if (av >= 2)
          for (int k = 0; k < 4; k++) {
            const uint32_t u = bmp__u32(r);
            memcpy(&t->atlas[i].uvs[k], &u, 4);
          }
      }
    }
    bmp__footer(r);
    bmp__footer(r);
  }
  if (r->err == BMP_OK && rd.pos != rd.size) bmp__fail(r, BMP_ERR_TRAILING);
  if (r->err != BMP_OK) goto fail;
  *out = t;
  return BMP_OK;

fail:
  if (where) *where = rd.err_pos;
  bmp_texture_free(t);
  return rd.err;
}

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif

#endif /* BITMAP_IMPLEMENTATION_DONE */
#endif /* BITMAP_IMPLEMENTATION */
