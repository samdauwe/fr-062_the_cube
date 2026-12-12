/* pak.h on the real package of the production (argv[1] = assets/): the directory is exactly what the original player's packer wrote,
 * and the reader survives damaged input: truncation at every length, and every byte of the directory flipped. */

#define CCA_IMPLEMENTATION
#define PAK_IMPLEMENTATION
#include <cube/core/pak.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "support/suite.h"

typedef struct expect {
  const char *name;
  uint32_t offset, packed, original;
} expect;

/* from the original packer's directory (tools/pak_extract.py): name, data offset, packed size, unpacked size */
static const expect EXPECT[] = {
  { "fr-062_merged2.wz4", 588, 14249, 222280 },      { "txt_fr.wz4tex", 14844, 7904, 349616 },   { "txt_062.wz4tex", 22748, 11712, 699140 },
  { "txt_cr_0.wz4tex", 34460, 5344, 174856 },        { "txt_cr_1.wz4tex", 39804, 3787, 87476 },  { "txt_cr_2.wz4tex", 43596, 3610, 174856 },
  { "txt_cr_3.wz4tex", 47212, 2207, 87476 },         { "txt_cr_4.wz4tex", 49420, 5199, 174856 }, { "txt_cr_5.wz4tex", 54620, 10000, 174852 },
  { "sopho (edited).ogg", 64620, 5476351, 5476351 }, { "wz4file.txt", 5540972, 27, 18 },
};
#define N_EXPECT (sizeof EXPECT / sizeof EXPECT[0])

static unsigned char *read_file(const char *path, size_t *size)
{
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  const long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  unsigned char *d = (unsigned char *)malloc((size_t)n);
  if (d && fread(d, 1, (size_t)n, f) != (size_t)n) {
    free(d);
    d = NULL;
  }
  fclose(f);
  *size = (size_t)n;
  return d;
}

/* whatever pak_open accepts must be safe to use: every entry inside the buffer */
static int consistent(const pak *p)
{
  for (uint32_t i = 0; i < p->count; i++) {
    const pak_entry *e = &p->entries[i];
    if ((uint64_t)e->offset + e->packed_size > p->size) return 0;
    if (strlen(e->name) >= PAK_NAME_MAX) return 0;
  }
  return 1;
}

int suite_pak(int argc, char **argv)
{
  int failures = 0;
  if (argc < 2) {
    printf("usage: pak <assets dir>\n");
    return 2;
  }
  char path[1024];
  snprintf(path, sizeof path, "%s/fr-062.pak", argv[1]);
  size_t size = 0;
  unsigned char *data = read_file(path, &size);
  if (!data) {
    printf("cannot read %s\n", path);
    return 1;
  }

  /* the real package */
  pak p;
  CHECK(size == 5541004);
  CHECK(pak_open(&p, data, size) == PAK_OK);
  CHECK(p.count == N_EXPECT);
  for (size_t i = 0; i < N_EXPECT && i < p.count; i++) {
    const pak_entry *e = &p.entries[i];
    if (strcmp(e->name, EXPECT[i].name) || e->offset != EXPECT[i].offset || e->packed_size != EXPECT[i].packed || e->original_size != EXPECT[i].original ||
        e->stored != (EXPECT[i].packed == EXPECT[i].original)) {
      printf("entry %zu: got %s @%u %u/%u stored %d\n", i, e->name, e->offset, e->packed_size, e->original_size, e->stored);
      failures++;
    }
  }
  CHECK(consistent(&p));
  /* the music is stored: the data is an Ogg stream */
  const pak_entry *ogg = pak_find(&p, "sopho (edited).ogg");
  CHECK(ogg && ogg->stored && !memcmp(pak_entry_data(&p, ogg), "OggS", 4));
  /* the document is packed (the CCA range coder) and its name is as the original player looks it up */
  const pak_entry *doc = pak_find(&p, "fr-062_merged2.wz4");
  CHECK(doc && !doc->stored && doc->packed_size < doc->original_size);

  /* lookups: the original strips the directory and ignores the case */
  CHECK(pak_find(&p, "C:/svn/farbrausch/fr-062/txt_fr.wz4tex") == pak_find(&p, "txt_fr.wz4tex"));
  CHECK(pak_find(&p, "..\\x\\TXT_CR_0.WZ4TEX") == pak_find(&p, "txt_cr_0.wz4tex") && pak_find(&p, "txt_cr_0.wz4tex") != NULL);
  CHECK(pak_find(&p, "txt_cr_9.wz4tex") == NULL && pak_find(&p, "") == NULL && pak_find(&p, NULL) == NULL);
  CHECK(pak_find(&p, "txt_cr_0.wz4tex ") == NULL); /* no trimming */

  /* truncated at every length that matters: never OK before the directory is complete, never a crash */
  unsigned char *copy = (unsigned char *)malloc(size);
  CHECK(copy != NULL);
  if (copy) {
    /* truncated at every length that matters: the buffer is exactly that long, so a read past the end is caught by a sanitizer */
    int accepted_short = 0;
    for (size_t n = 0; n < 600; n++) {
      unsigned char *exact = (unsigned char *)malloc(n ? n : 1);
      if (!exact) continue;
      memcpy(exact, data, n);
      pak q;
      if (pak_open(&q, exact, n) == PAK_OK) {
        if (!consistent(&q)) accepted_short = 1;
        pak_close(&q);
      }
      free(exact);
    }
    CHECK(!accepted_short);
    { /* a file that ends inside the last entry's data */
      pak q;
      CHECK(pak_open(&q, data, size - 20) == PAK_ERR_ENTRY);
    }
    /* every byte of the header and directory set to a few hostile values: the result is an error or a consistent package */
    memcpy(copy, data, size);
    static const unsigned char values[] = { 0x00, 0x01, 0x7f, 0x80, 0xff };
    int inconsistent = 0;
    for (size_t at = 0; at < 600; at++) {
      const unsigned char original = copy[at];
      for (size_t v = 0; v < sizeof values; v++) {
        copy[at] = values[v];
        pak q;
        if (pak_open(&q, copy, size) == PAK_OK) {
          if (!consistent(&q)) inconsistent++;
          pak_close(&q);
        }
      }
      copy[at] = original;
    }
    CHECK(inconsistent == 0);
    free(copy);
  }

  /* named failures */
  unsigned char h[64];
  memset(h, 0, sizeof h);
  pak q;
  CHECK(pak_open(&q, h, 15) == PAK_ERR_TRUNCATED);
  CHECK(pak_open(&q, NULL, 16) == PAK_ERR_ARGUMENT && pak_open(NULL, h, 16) == PAK_ERR_ARGUMENT);
  CHECK(pak_open(&q, h, 16) == PAK_ERR_MAGIC);
  h[0] = 0xef, h[1] = 0xbe, h[2] = 0xad, h[3] = 0xde;
  h[4] = 0xff, h[5] = 0xff, h[6] = 0xff, h[7] = 0x7f; /* 2^31-1 entries */
  h[8] = 16;
  CHECK(pak_open(&q, h, 64) == PAK_ERR_DIRECTORY);
  h[4] = 2, h[5] = h[6] = h[7] = 0; /* two entries announced, but the file ends in the directory */
  h[8] = 56;
  CHECK(pak_open(&q, h, 40) == PAK_ERR_TRUNCATED);
  CHECK(q.entries == NULL && q.count == 0); /* a failed open leaves nothing to close */
  pak_close(&q);
  CHECK(strcmp(pak_result_string(PAK_OK), "ok") == 0 && strlen(pak_result_string(PAK_ERR_ENTRY)) > 10);

  free(data);
  return failures ? 1 : 0;
}
