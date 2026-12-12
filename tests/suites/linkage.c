/* The single-header layout: the implementation is compiled into one translation unit (this one) and every other translation unit
 * includes the header without it, sees the whole public API and links against that implementation (linkage_b.c). The other
 * suites define *_STATIC to get a private copy of the libraries; this one needs the shared one. */

#undef CCA_STATIC
#undef WZ4_STATIC
#undef GFXMATH_STATIC
#undef SCRIPT_STATIC
#undef BITMAP_STATIC
#undef BITMAP_OPS_STATIC
#undef GEOM_STATIC
#undef MESH_STATIC
#undef BSP_STATIC
#undef MESH_OPS_STATIC
#undef FRAME_STATIC
#undef MATGEN_STATIC
#undef DRAW_STATIC
#undef PAK_STATIC
#undef GLR_STATIC
#undef PLAYER_ARGS_STATIC
#undef PLAYER_VIEW_STATIC
#undef PLAYER_CREDITS_STATIC

#define CCA_IMPLEMENTATION
#define PAK_IMPLEMENTATION
#include <cube/core/pak.h>
#define WZ4_IMPLEMENTATION
#include <cube/core/wz4.h>
#define GFXMATH_IMPLEMENTATION
#define SCRIPT_IMPLEMENTATION
#include <cube/core/script.h>
#include <cube/core/anim.h>
#define BITMAP_IMPLEMENTATION
#include <cube/core/bitmap.h>
#define BITMAP_OPS_IMPLEMENTATION
#include <cube/core/bitmap_ops.h>
#define GEOM_IMPLEMENTATION
#include <cube/core/geom.h>
#define MESH_IMPLEMENTATION
#include <cube/core/mesh.h>
#define BSP_IMPLEMENTATION
#include <cube/core/bsp.h>
#define MESH_OPS_IMPLEMENTATION
#include <cube/core/mesh_ops.h>
#define FRAME_IMPLEMENTATION
#include <cube/core/frame.h>
#define MATGEN_IMPLEMENTATION
#include <cube/core/matgen.h>
#define GLR_IMPLEMENTATION
#include <cube/render/glr.h>
#define FX_IMPLEMENTATION
#include <cube/render/fx.h>
#define DRAW_IMPLEMENTATION
#include <cube/render/draw.h>
#define PLAYER_ARGS_IMPLEMENTATION
#include <cube/player/player_args.h>
#define PLAYER_VIEW_IMPLEMENTATION
#include <cube/player/player_view.h>
#define PLAYER_CREDITS_IMPLEMENTATION
#include <cube/player/player_credits.h>

#include <stdio.h>

#include "support/suite.h"

int linkage_check(void); /* linkage_b.c: returns 0, or the number of the failing step */

int suite_linkage(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  const int step = linkage_check();
  if (step) {
    printf("the second translation unit fails at step %d\n", step);
    return 1;
  }
  return 0;
}
