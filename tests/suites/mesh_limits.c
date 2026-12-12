/* bsp.h with its depth limit lowered to 4 (BSP_MAX_DEPTH is a build setting): a mesh that is only a few planes deep reaches the limit, which at the
 * default of 4096 no realistic mesh does. The tree of a convex mesh is a chain with one level per distinct plane, so a cube is 6 deep. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static long alloc_live;
static void *t_malloc(size_t n)
{
  alloc_live++;
  return malloc(n);
}
static void t_free(void *p)
{
  if (p) alloc_live--;
  free(p);
}
#define MESH_MALLOC(n) t_malloc(n)
#define MESH_FREE(p)   t_free(p)
#define BSP_MALLOC(n)  t_malloc(n)
#define BSP_FREE(p)    t_free(p)
#define BSP_MAX_DEPTH  4

#define GFXMATH_IMPLEMENTATION
#include <cube/core/gfxmath.h>
#define GEOM_IMPLEMENTATION
#include <cube/core/geom.h>
#define MESH_IMPLEMENTATION
#include <cube/core/mesh.h>
#define BSP_IMPLEMENTATION
#include <cube/core/bsp.h>

#include "support/suite.h"

int suite_mesh_limits(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  int failures = 0;
  mesh *cube = NULL, *quad = NULL;
  bsp *b = NULL;
  CHECK(mesh_new(&cube) == MESH_OK && mesh_op_cube(cube, 1, 1, 1, g_v3_make(1, 1, 1)) == MESH_OK);
  CHECK(mesh_new(&quad) == MESH_OK && mesh_op_grid(quad, 1, 1, 0, 1) == MESH_OK);
  CHECK(bsp_new(&b) == BSP_OK);
  const long empty = alloc_live; /* with the two meshes and the bare tree object */
  /* a quad is a tree of depth 1; the cube is 6 deep and must be refused, with nothing left behind */
  CHECK(bsp_from_mesh(b, quad, 2e-5f) == BSP_OK);
  CHECK(bsp_from_mesh(b, cube, 2e-5f) == BSP_ERR_LIMIT);
  CHECK(alloc_live == empty);                                                    /* the failed build left no node behind (and took the old tree with it) */
  CHECK(bsp_make_random_splits(b, 0.1f, 0.0f, 0.5f, 1, 10) == BSP_ERR_ARGUMENT); /* no tree after the failure */
  bsp_free(b);
  mesh_free(cube);
  mesh_free(quad);
  CHECK(alloc_live == 0);
  if (failures) printf("%d check(s) failed\n", failures);
  return failures ? 1 : 0;
}
