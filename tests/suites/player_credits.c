/* player_credits.h: the production credits come first, then every licence with its title, in order. */

#define PLAYER_CREDITS_IMPLEMENTATION
#include <cube/player/player_credits.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "support/suite.h"

int suite_player_credits(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  int failures = 0;
  static const plicense licences[] = { { "First licence", "text one\nsecond line" }, { "Second licence", "text two" } };
  FILE *f = tmpfile();
  if (!f) {
    printf("no temporary file\n");
    return CUBE_TEST_SKIP;
  }
  CHECK(pcredits_print(f, licences, 2));
  const long n = ftell(f);
  rewind(f);
  char *text = (char *)calloc((size_t)n + 1, 1);
  CHECK(text && fread(text, 1, (size_t)n, f) == (size_t)n);
  fclose(f);
  if (text) {
    static const char *const in_order[] = {
      "fr-062: the cube", "chaos did code",        "paniq wrote the music", "fiver2",   "ryg", "kb also coded", "BSD licensed", "CC-BY-SA 3.0",
      "First licence",    "text one\nsecond line", "Second licence",        "text two", NULL
    };
    const char *at = text;
    for (int i = 0; in_order[i]; i++) {
      const char *p = strstr(at, in_order[i]);
      if (!p) {
        printf("missing or out of order: \"%s\"\n", in_order[i]);
        failures++;
        break;
      }
      at = p;
    }
    free(text);
  }
  /* no licences at all: the credits still print */
  f = tmpfile();
  if (f) {
    CHECK(pcredits_print(f, NULL, 0) && ftell(f) > 200);
    fclose(f);
  }
  return failures ? 1 : 0;
}
