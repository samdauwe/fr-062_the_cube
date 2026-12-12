/* Conventions shared by the test runner and its suites. */
#ifndef CUBE_TEST_SUITE_H
#define CUBE_TEST_SUITE_H

/* Return value of a suite that cannot run on this machine (no OpenGL driver, no player executable). The same code ctest
 * understands as "skipped". */
#define CUBE_TEST_SKIP 77

#ifndef CUBE_ASSETS_DIR
#error "CUBE_ASSETS_DIR must name the directory holding fr-062.pak"
#endif
#ifndef CUBE_TEST_DATA_DIR
#error "CUBE_TEST_DATA_DIR must name tests/data (the reference fixtures)"
#endif

#include <stdio.h>

/* one failed check: prints where and what, counts */
#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) {                                                    \
      printf("%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
      failures++;                                                     \
    }                                                                 \
  } while (0)

#endif
