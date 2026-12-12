/* player_credits.h - the credits of the production and the notices of everything the player is built from (cube --licenses).
 *
 *   #define PLAYER_CREDITS_IMPLEMENTATION in exactly one source file.
 *
 * The licence texts themselves are embedded at build time (cmake/EmbedLicenses.cmake generates `player_licenses[]` of plicense).
 */
#ifndef PLAYER_CREDITS_H
#define PLAYER_CREDITS_H

#include <stddef.h>
#include <stdio.h>

#ifndef PLAYER_CREDITS_API
#ifdef PLAYER_CREDITS_STATIC
#define PLAYER_CREDITS_API static
#else
#define PLAYER_CREDITS_API extern
#endif
#endif

typedef struct plicense {
  const char *title;
  const char *text;
} plicense;

/* Writes the production credits and every licence to `out`. Returns 1 on success, 0 if writing failed. */
PLAYER_CREDITS_API int pcredits_print(FILE *out, const plicense *licenses, size_t n_licenses);

#ifdef PLAYER_CREDITS_IMPLEMENTATION

#include "../cube.h"

PLAYER_CREDITS_API int pcredits_print(FILE *out, const plicense *licenses, size_t n_licenses)
{
  if (fprintf(out, CUBE_TITLE "\n"
                              "farbrausch at the ultimate meeting 2009.\n\n"
                              "  chaos did code, had the idea and built most of the scenes.\n"
                              "  paniq wrote the music (\"sopho\", from an old album).\n"
                              "  fiver2 made everything a lot prettier.\n"
                              "  ryg wrote code and tweaked a bit.\n"
                              "  kb also coded and prepared the text overlays.\n\n"
                              "This is a port of the released production (werkkzeug4 / Altona, github.com/farbrausch/fr_public) to C99,\n"
                              "OpenGL ES 3 and WebAssembly. Version " CUBE_VERSION_STRING ".\n"
                              "The code is BSD licensed like the original; the data and music are CC-BY-SA 3.0.\n") < 0)
    return 0;
  for (size_t i = 0; i < n_licenses; i++) {
    if (fprintf(out,
                "\n================================================================================\n%s\n"
                "================================================================================\n%s\n",
                licenses[i].title, licenses[i].text) < 0)
      return 0;
  }
  return fflush(out) == 0;
}

#endif /* PLAYER_CREDITS_IMPLEMENTATION */
#endif /* PLAYER_CREDITS_H */
