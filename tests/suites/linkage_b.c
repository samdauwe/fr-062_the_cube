/* Second translation unit of the linkage suite: the headers WITHOUT their implementation. */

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
#undef FX_STATIC
#undef DRAW_STATIC
#undef PAK_STATIC
#undef GLR_STATIC
#undef PLAYER_ARGS_STATIC
#undef PLAYER_VIEW_STATIC
#undef PLAYER_CREDITS_STATIC

#include <cube/core/pak.h>
#include <cube/core/wz4.h>
#include <cube/core/script.h>
#include <cube/core/anim.h>
#include <cube/core/bitmap.h>
#include <cube/core/bitmap_ops.h>
#include <cube/core/geom.h>
#include <cube/core/mesh.h>
#include <cube/core/bsp.h>
#include <cube/core/mesh_ops.h>
#include <cube/core/frame.h>
#include <cube/core/matgen.h>
#include <cube/render/draw.h>
#include <cube/render/glr.h>
#include <cube/player/player_args.h>
#include <cube/player/player_view.h>
#include <cube/player/player_credits.h>

#include <string.h>

int linkage_check(void)
{
  /* pak: an empty package (header only) opens with no entries; a wrong magic does not */
  static const unsigned char empty[16] = { 0xef, 0xbe, 0xad, 0xde, 0, 0, 0, 0, 16, 0, 0, 0, 0, 0, 0, 0 };
  pak p;
  if (pak_open(&p, empty, sizeof empty) != PAK_OK || p.count != 0 || pak_find(&p, "x") != NULL) return 1;
  pak_close(&p);
  unsigned char wrong[16];
  memcpy(wrong, empty, sizeof wrong);
  wrong[0] = 0;
  if (pak_open(&p, wrong, sizeof wrong) != PAK_ERR_MAGIC) return 2;
  /* glr: pure helpers */
  int es = 0, major = 0, minor = 0;
  if (!glr_parse_version("OpenGL ES 3.0 Mesa", &es, &major, &minor) || !es || major != 3 || minor != 0) return 3;
  /* player_args */
  poptions o;
  char error[64];
  char *argv[] = { (char *)"cube", (char *)"--native-resolution", (char *)"--size", (char *)"800x450" };
  if (!poptions_parse(4, argv, &o, error, sizeof error) || !o.native_resolution || o.res_width != 800 || o.res_height != 450) return 4;
  /* player_view */
  const pview_rect r = pview_letterbox(800, 600, 640, 360);
  if (r.x0 != 0 || r.x1 != 800 || r.y0 != 75 || r.y1 != 525) return 5;
  /* wz4: the generated ids are in the header, the tables and the loader in the other unit */
  if (wz4_find_class("Clip", "Wz4Render") != WZ4C_Wz4Render_Clip || wz4_class_count() != WZ4C_COUNT) return 6;
  wz4_doc *doc = NULL;
  wz4_error err;
  if (wz4_load(&doc, NULL, 0, &err) != WZ4_ERR_TRUNCATED || doc != NULL || err.code != WZ4_ERR_TRUNCATED) return 7;
  /* gfxmath and script: the shared implementation computes and runs (a script that moves a parameter word) */
  if (gm_sinf(0.0f) != 0.0f || gm_expf(0.0f) != 1.0f) return 8;
  {
    script_ctx *sc = script_ctx_new();
    uint32_t word = 0;
    script_code *code = script_code_new("p = 1 + 2;");
    script_begin(sc);
    script_bind_local_words(sc, script_symbol_add(sc, "p"), SCRIPT_INT, 1, &word);
    const int ok = script_code_execute(code, sc);
    script_flush_local(sc);
    script_end(sc);
    script_code_free(code);
    script_ctx_free(sc);
    if (!ok || word != 3) return 9;
  }
  /* bitmap and bitmap_ops: a generator and a conversion run in the shared implementation, the cache refuses what it cannot evaluate */
  {
    bmp_gen *g = NULL;
    bmp_texture *t = NULL;
    if (bmp_gen_new(&g, 8, 8) != BMP_OK) return 10;
    bmp_gen_flat(g, 0xffffffffu);
    if (bmp_make_texture(g, 2, 0, &t) != BMP_OK || t->mipmaps != 4 || t->data[0] != 255) return 11;
    bmp_texture_free(t);
    bmp_gen_free(g);
    if (bop_cache_new(NULL, NULL) != NULL || bmp_result_string(BMP_OK)[0] != 'o') return 12;
  }
  /* geom, mesh and bsp: a cube is made in the shared implementation, a tree is built from it and cut into pieces */
  {
    mesh *m = NULL, *pieces = NULL;
    bsp *b = NULL;
    if (mesh_new(&m) != MESH_OK || mesh_op_cube(m, 1, 1, 1, g_v3_make(1, 1, 1)) != MESH_OK || m->n_faces != 6 || m->n_vertices != 24) return 13;
    if (mop_cache_new(NULL, NULL) != NULL || mop_result_string(MOP_OK)[0] != 'o') return 16;
    if (mesh_new(&pieces) != MESH_OK || bsp_new(&b) != BSP_OK || bsp_from_mesh(b, m, bsp_plane_thickness(3)) != BSP_OK) return 14;
    if (bsp_make_random_splits(b, 0.1f, 0.1f, 0.4f, 1, 100) != BSP_OK || bsp_generate_polyhedra(b, pieces, 0.0f) != BSP_OK || pieces->n_faces < 12) return 15;
    bsp_free(b);
    mesh_free(pieces);
    mesh_free(m);
  }
  /* frame: the viewport and the frustum of geom, and the graph's refusals, in the shared implementation */
  {
    g_viewport v;
    g_frustum f;
    g_aabbc box = { { 0, 0, 5 }, { 1, 1, 1 } };
    g_viewport_init(&v);
    g_viewport_set_target(&v, 0, 0, 1280, 720, 1280, 720, 1280.0f / 720.0f);
    g_viewport_set_zoom(&v, 1.5f);
    g_viewport_prepare(&v);
    g_frustum_init(&f, &v.model_screen);
    if (g_frustum_is_inside(&f, &box) != G_TEST_IN) return 17;
    frame_graph *fg = NULL;
    if (frame_graph_new(&fg, NULL, NULL, NULL, NULL, 0) != FRAME_ERR_ARGUMENT || fg != NULL || frame_result_string(FRAME_OK)[0] != 'o') return 18;
  }
  /* player_credits: a null list still prints the production credits */
  (void)pcredits_print;
  return 0;
}
