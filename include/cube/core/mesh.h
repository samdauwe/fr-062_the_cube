/* mesh.h - the meshes of the document - single-header C99 library (stb style)

   What werkkzeug4's Wz4Mesh does for the operators the production uses (wz4frlib/wz4_mesh.cpp and wz4_mesh_ops.ops): the generators Grid and
   Cube, Add, Transform, TransformEx, Invert, Multiply (the old one), SetMaterial, and the normals and tangents they recompute, with the same
   arithmetic in the same order: the vertices and faces equal the original's bit for bit (tools/oracle -meshes and -meshcases).

   LAYOUT. A vertex is what the renderer reads (the original's WZ4MESH_LOWMEM layout, 15 floats: position, normal, tangent, the sign of the
   bitangent, two uv sets, and the selection value); the original's skinning slots (4 bone indices and weights, 24 bytes) and its `Temp` are left
   out because no operator of the production uses them: the only producer of bone indices is BSPToMesh, whose chunks are dropped by Multiply
   (`out->Add(in0)` does not copy them) before anything is drawn. A face has 3 or 4 vertices (a triangle keeps vertex[3] = 0, as the original
   does, and the original's tangent code reads it by accident), a cluster is a material: the material is an opaque pointer here, and two
   clusters are the same material when the pointers are equal (null is a material too: the default one).

   DELIBERATE DIFFERENCES. Everything the original leaves undefined is refused or made defined: tessellation 1..4096 with the sizes capped
   (MESH_MAX_VERTICES, MESH_MAX_FACES); a face that names a vertex or cluster that is not there makes the operator fail instead of reading out
   of bounds; the tangent code's accidental use of the first four entries of the vertex map (its `map[i0]` indexes by corner, not by vertex)
   is kept and bounded by the vertex count; an inverse that does not exist (|det| < 1e-9) leaves the matrix as it was (the original ignores the
   result too). Not ported: skeletons, chunks (physics), stored selections, geometry caches (Flush has nothing to flush), the other operators.

   USAGE
     #define MESH_IMPLEMENTATION  (in one translation unit; GEOM_IMPLEMENTATION and GFXMATH_IMPLEMENTATION too)
     #include <cube/core/mesh.h>

     mesh *m;  mesh_new(&m);  mesh_op_cube(m, 1, 1, 1, g_v3_make(2, 2, 2));  ...  mesh_free(m);

   CONFIGURATION: MESH_STATIC, MESH_MALLOC/MESH_FREE (MESH_MALLOC returns NULL on failure).

   LICENSE: BSD (the original code).
*/
#ifndef MESH_H_INCLUDED
#define MESH_H_INCLUDED

#include <cube/core/geom.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef MESH_API
#ifdef MESH_STATIC
#define MESH_API static
#else
#define MESH_API extern
#endif
#endif

#define MESH_MAX_VERTICES (4u << 20)
#define MESH_MAX_FACES    (4u << 20)
#define MESH_MAX_CLUSTERS (1u << 16)

typedef enum mesh_result {
  MESH_OK = 0,
  MESH_ERR_ARGUMENT,
  MESH_ERR_LIMIT,   /* MESH_MAX_*, or a tessellation outside 1..4096 */
  MESH_ERR_OUT_OF_MEMORY,
  MESH_ERR_BAD_MESH /* a face names a vertex or a cluster that does not exist */
} mesh_result;

typedef struct mesh_vertex {
  g_v3 pos, normal, tangent;
  float bisign;
  float u0, v0, u1, v1;
  float select;
  int32_t chunk; /* the original's skin index 0 (the piece a vertex belongs to, made by BSPToMesh); not part of any comparison */
} mesh_vertex;

typedef struct mesh_face {
  int32_t cluster;
  uint8_t count;  /* 3 or 4 */
  uint8_t select; /* 0..255, compared as a float by the selection logic */
  uint8_t selected;
  int32_t vertex[4];
} mesh_face;

typedef struct mesh_cluster {
  const void *mtrl;
} mesh_cluster;

typedef struct mesh {
  uint32_t n_vertices, cap_vertices;
  mesh_vertex *vertices;
  uint32_t n_faces, cap_faces;
  mesh_face *faces;
  uint32_t n_clusters, cap_clusters;
  mesh_cluster *clusters;
  uint32_t n_chunks; /* the pieces of BSPToMesh: while there are any, SetMaterial splits the clusters again (74 pieces at most per cluster) */
} mesh;

MESH_API const char *mesh_result_string(mesh_result r);
MESH_API mesh_result mesh_new(mesh **out);
MESH_API void mesh_free(mesh *m);
MESH_API mesh_result mesh_clone(mesh **out, const mesh *src); /* CopyFrom */
MESH_API int mesh_is_empty(const mesh *m);
/* Frees the vertices and the faces and keeps the clusters (the materials, the count): what a player does with a mesh whose geometry is on the GPU.
   The mesh can no longer be drawn from, transformed or checked against its faces. */
MESH_API void mesh_drop_geometry(mesh *m);
/* a mesh the operators can work on: every face names vertices and a cluster that exist */
MESH_API int mesh_check(const mesh *m);
/* Wz4Mesh::ChargeBBox: the bounds of every cluster (of its faces' vertices) into out[m->n_clusters]; a cluster without faces gets the empty box's
   centre and radius, as the original does. MESH_ERR_BAD_MESH when a face names what is not there. */
MESH_API mesh_result mesh_cluster_bounds(const mesh *m, g_aabbc *out);

MESH_API mesh_result mesh_add_default_cluster(mesh *m);
MESH_API mesh_result mesh_add(mesh *m, const mesh *add);              /* Wz4Mesh::Add: appends, merges the clusters of equal material */
MESH_API mesh_result mesh_merge_clusters(mesh *m);
MESH_API mesh_result mesh_make_grid(mesh *m, int32_t tx, int32_t ty); /* m must be empty */
MESH_API mesh_result mesh_make_cube(mesh *m, int32_t tx, int32_t ty, int32_t tz);
MESH_API mesh_result mesh_transform(mesh *m, const g_m34 *mat);       /* Wz4Mesh::Transform: also flips the faces of a mirror */
MESH_API void mesh_transform_uv(mesh *m, const g_m34 *mat);
/* CalcNormalAndTangents(): vertices that share position and normal share the smoothed normal and tangent */
MESH_API mesh_result mesh_calc_normal_and_tangents(mesh *m);
MESH_API void mesh_face_invert(mesh_face *f);
/* gives back what the growth by doubling left unused (best effort: when the smaller blocks cannot be allocated the mesh stays as it is) */
MESH_API void mesh_trim(mesh *m);
/* appends n default vertices / n default faces with `count` corners (3 or 4, cluster 0) and returns them; the pointers are valid until the next growth */
MESH_API mesh_result mesh_append_vertices(mesh *m, uint32_t n, mesh_vertex **first);
MESH_API mesh_result mesh_append_faces(mesh *m, uint32_t n, int count, mesh_face **first);
/* SplitClustersChunked: no cluster takes faces of more than max_mats consecutive chunks (a vertex shader has that many bone matrices) */
MESH_API mesh_result mesh_split_clusters_chunked(mesh *m, int32_t max_mats);

/* ---- the operators (wz4_mesh_ops.ops), each with the parameters the document stores ---- */

/* selection modes of Transform, Invert, SetMaterial: 0 all, 1 none, 2 selected (select >= 0.5), 3 unselected (select <= 0.5), 4 (SetMaterial) cluster */
MESH_API mesh_result mesh_op_grid(mesh *out, int32_t tess_x, int32_t tess_z, int32_t sides, float size);
MESH_API mesh_result mesh_op_cube(mesh *out, int32_t tx, int32_t ty, int32_t tz, g_v3 scale);
MESH_API mesh_result mesh_op_transform(mesh *m, g_v3 scale, g_v3 rot, g_v3 trans, int32_t selection);
MESH_API mesh_result mesh_op_transform_ex(mesh *m, g_v3 scale, g_v3 rot, g_v3 trans, int32_t flags, int32_t selection);
MESH_API mesh_result mesh_op_invert(mesh *m, int32_t selection);
MESH_API mesh_result mesh_op_multiply_old(mesh *out, const mesh *in, g_v3 scale, g_v3 rot, g_v3 trans, int32_t count, int32_t flags);
MESH_API mesh_result mesh_op_set_material(mesh *m, int32_t selection, int32_t cluster, const void *mtrl);

#ifdef __cplusplus
}
#endif
#endif /* MESH_H_INCLUDED */

#ifdef MESH_IMPLEMENTATION
#ifndef MESH_IMPLEMENTATION_DONE
#define MESH_IMPLEMENTATION_DONE

#include <stdlib.h>
#include <string.h>

#ifndef MESH_MALLOC
#define MESH_MALLOC(n) malloc(n)
#define MESH_FREE(p)   free(p)
#endif

#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#elif defined(__GNUC__)
#pragma GCC push_options
#pragma GCC optimize("fp-contract=off")
#endif

MESH_API const char *mesh_result_string(mesh_result r)
{
  switch (r) {
  case MESH_OK: return "ok";
  case MESH_ERR_ARGUMENT: return "bad argument";
  case MESH_ERR_LIMIT: return "over a limit";
  case MESH_ERR_OUT_OF_MEMORY: return "out of memory";
  case MESH_ERR_BAD_MESH: return "a face names a vertex or a cluster that does not exist";
  }
  return "?";
}

MESH_API mesh_result mesh_new(mesh **out)
{
  if (!out) return MESH_ERR_ARGUMENT;
  *out = NULL;
  mesh *m = (mesh *)MESH_MALLOC(sizeof *m);
  if (!m) return MESH_ERR_OUT_OF_MEMORY;
  memset(m, 0, sizeof *m);
  *out = m;
  return MESH_OK;
}

MESH_API void mesh_free(mesh *m)
{
  if (!m) return;
  MESH_FREE(m->vertices);
  MESH_FREE(m->faces);
  MESH_FREE(m->clusters);
  MESH_FREE(m);
}

MESH_API void mesh_drop_geometry(mesh *m)
{
  if (!m) return;
  MESH_FREE(m->vertices);
  MESH_FREE(m->faces);
  m->vertices = NULL;
  m->faces = NULL;
  m->n_vertices = m->cap_vertices = m->n_faces = m->cap_faces = 0;
}

MESH_API int mesh_is_empty(const mesh *m) { return m->n_clusters == 0 && m->n_vertices == 0 && m->n_faces == 0; }

/* growing arrays: the capacity doubles, a new block replaces the old one (no realloc: the allocator of the tests can fail any allocation) */
static mesh_result mesh__reserve_vertices(mesh *m, uint64_t n)
{
  if (n > MESH_MAX_VERTICES) return MESH_ERR_LIMIT;
  if (n <= m->cap_vertices) return MESH_OK;
  uint64_t cap = m->cap_vertices ? m->cap_vertices : 64;
  while (cap < n) cap *= 2;
  if (cap > MESH_MAX_VERTICES) cap = MESH_MAX_VERTICES;
  mesh_vertex *v = (mesh_vertex *)MESH_MALLOC((size_t)cap * sizeof *v);
  if (!v) return MESH_ERR_OUT_OF_MEMORY;
  if (m->n_vertices) memcpy(v, m->vertices, (size_t)m->n_vertices * sizeof *v);
  MESH_FREE(m->vertices);
  m->vertices = v;
  m->cap_vertices = (uint32_t)cap;
  return MESH_OK;
}

static mesh_result mesh__reserve_faces(mesh *m, uint64_t n)
{
  if (n > MESH_MAX_FACES) return MESH_ERR_LIMIT;
  if (n <= m->cap_faces) return MESH_OK;
  uint64_t cap = m->cap_faces ? m->cap_faces : 64;
  while (cap < n) cap *= 2;
  if (cap > MESH_MAX_FACES) cap = MESH_MAX_FACES;
  mesh_face *f = (mesh_face *)MESH_MALLOC((size_t)cap * sizeof *f);
  if (!f) return MESH_ERR_OUT_OF_MEMORY;
  if (m->n_faces) memcpy(f, m->faces, (size_t)m->n_faces * sizeof *f);
  MESH_FREE(m->faces);
  m->faces = f;
  m->cap_faces = (uint32_t)cap;
  return MESH_OK;
}

static mesh_result mesh__reserve_clusters(mesh *m, uint64_t n)
{
  if (n > MESH_MAX_CLUSTERS) return MESH_ERR_LIMIT;
  if (n <= m->cap_clusters) return MESH_OK;
  uint64_t cap = m->cap_clusters ? m->cap_clusters : 4;
  while (cap < n) cap *= 2;
  if (cap > MESH_MAX_CLUSTERS) cap = MESH_MAX_CLUSTERS;
  mesh_cluster *c = (mesh_cluster *)MESH_MALLOC((size_t)cap * sizeof *c);
  if (!c) return MESH_ERR_OUT_OF_MEMORY;
  if (m->n_clusters) memcpy(c, m->clusters, (size_t)m->n_clusters * sizeof *c);
  MESH_FREE(m->clusters);
  m->clusters = c;
  m->cap_clusters = (uint32_t)cap;
  return MESH_OK;
}

MESH_API mesh_result mesh_clone(mesh **out, const mesh *src)
{
  if (!out || !src) return MESH_ERR_ARGUMENT;
  mesh_result r = mesh_new(out);
  if (r != MESH_OK) return r;
  mesh *m = *out;
  if ((r = mesh__reserve_vertices(m, src->n_vertices)) != MESH_OK || (r = mesh__reserve_faces(m, src->n_faces)) != MESH_OK ||
      (r = mesh__reserve_clusters(m, src->n_clusters)) != MESH_OK) {
    mesh_free(m);
    *out = NULL;
    return r;
  }
  if (src->n_vertices) memcpy(m->vertices, src->vertices, (size_t)src->n_vertices * sizeof(mesh_vertex));
  if (src->n_faces) memcpy(m->faces, src->faces, (size_t)src->n_faces * sizeof(mesh_face));
  if (src->n_clusters) memcpy(m->clusters, src->clusters, (size_t)src->n_clusters * sizeof(mesh_cluster));
  m->n_vertices = src->n_vertices;
  m->n_faces = src->n_faces;
  m->n_clusters = src->n_clusters;
  m->n_chunks = src->n_chunks;
  return MESH_OK;
}

MESH_API int mesh_check(const mesh *m)
{
  for (uint32_t i = 0; i < m->n_faces; i++) {
    const mesh_face *f = &m->faces[i];
    if (f->count != 3 && f->count != 4) return 0;
    if (f->cluster < 0 || (uint32_t)f->cluster >= m->n_clusters) return 0;
    for (int k = 0; k < f->count; k++)
      if (f->vertex[k] < 0 || (uint32_t)f->vertex[k] >= m->n_vertices) return 0;
  }
  return 1;
}

MESH_API mesh_result mesh_cluster_bounds(const mesh *m, g_aabbc *out)
{
  if (!m || (!out && m->n_clusters) || !mesh_check(m)) return m ? MESH_ERR_BAD_MESH : MESH_ERR_ARGUMENT;
  g_box *box = (g_box *)MESH_MALLOC(sizeof(g_box) * (size_t)(m->n_clusters ? m->n_clusters : 1));
  if (!box) return MESH_ERR_OUT_OF_MEMORY;
  for (uint32_t c = 0; c < m->n_clusters; c++) g_box_clear(&box[c]);
  for (uint32_t i = 0; i < m->n_faces; i++) {
    const mesh_face *f = &m->faces[i];
    for (int k = 0; k < f->count; k++) g_box_add(&box[f->cluster], m->vertices[f->vertex[k]].pos);
  }
  for (uint32_t c = 0; c < m->n_clusters; c++) g_aabbc_init(&out[c], &box[c]);
  MESH_FREE(box);
  return MESH_OK;
}

MESH_API mesh_result mesh_add_default_cluster(mesh *m)
{
  mesh_result r = mesh__reserve_clusters(m, (uint64_t)m->n_clusters + 1);
  if (r != MESH_OK) return r;
  m->clusters[m->n_clusters++].mtrl = NULL;
  return MESH_OK;
}

static void mesh__vertex_init(mesh_vertex *v)
{
  v->pos = g_v3_make(0, 0, 0);
  v->normal = g_v3_make(0, 0, 1);
  v->tangent = g_v3_make(0, 1, 0);
  v->bisign = 1;
  v->u0 = v->v0 = 0;
  v->u1 = v->v1 = 0;
  v->select = 0.0f;
  v->chunk = 0;
}

static void mesh__face_init(mesh_face *f, int count)
{
  f->cluster = 0;
  f->count = (uint8_t)count;
  f->select = 0;
  f->selected = 0;
  f->vertex[0] = f->vertex[1] = f->vertex[2] = f->vertex[3] = 0;
}

MESH_API void mesh_face_invert(mesh_face *f)
{
  int32_t t;
  if (f->count == 3) {
    t = f->vertex[0];
    f->vertex[0] = f->vertex[2];
    f->vertex[2] = t;
  } else {
    t = f->vertex[0];
    f->vertex[0] = f->vertex[3];
    f->vertex[3] = t;
    t = f->vertex[1];
    f->vertex[1] = f->vertex[2];
    f->vertex[2] = t;
  }
}

MESH_API mesh_result mesh_merge_clusters(mesh *m)
{
  const uint32_t nc = m->n_clusters;
  if (!mesh_check(m)) return MESH_ERR_BAD_MESH;
  int32_t *map = (int32_t *)MESH_MALLOC(sizeof(int32_t) * (nc ? nc : 1));
  mesh_cluster *kept = (mesh_cluster *)MESH_MALLOC(sizeof(mesh_cluster) * (nc ? nc : 1));
  if (!map || !kept) {
    MESH_FREE(map);
    MESH_FREE(kept);
    return MESH_ERR_OUT_OF_MEMORY;
  }
  for (uint32_t i = 0; i < nc; i++) map[i] = -1;
  uint32_t n_kept = 0;
  for (uint32_t i = 0; i < m->n_faces; i++) {
    mesh_face *f = &m->faces[i];
    int32_t mapped = map[f->cluster];
    if (mapped == -1) { /* a cluster not seen yet: the first kept cluster of the same material, or a new one */
      const void *mtrl = m->clusters[f->cluster].mtrl;
      for (uint32_t k = 0; k < n_kept; k++)
        if (kept[k].mtrl == mtrl) {
          mapped = (int32_t)k;
          break;
        }
      if (mapped == -1) {
        mapped = (int32_t)n_kept;
        kept[n_kept++].mtrl = mtrl;
      }
      map[f->cluster] = mapped;
    }
    f->cluster = mapped;
  }
  memcpy(m->clusters, kept, sizeof(mesh_cluster) * n_kept); /* the clusters no face uses are gone */
  m->n_clusters = n_kept;
  MESH_FREE(map);
  MESH_FREE(kept);
  return MESH_OK;
}

MESH_API mesh_result mesh_add(mesh *m, const mesh *add)
{
  if (!m || !add) return MESH_ERR_ARGUMENT;
  if (!mesh_check(add)) return MESH_ERR_BAD_MESH;
  const uint32_t v0 = m->n_vertices, f0 = m->n_faces, c0 = m->n_clusters;
  mesh_result r;
  if ((r = mesh__reserve_vertices(m, (uint64_t)v0 + add->n_vertices)) != MESH_OK || (r = mesh__reserve_faces(m, (uint64_t)f0 + add->n_faces)) != MESH_OK ||
      (r = mesh__reserve_clusters(m, (uint64_t)c0 + add->n_clusters)) != MESH_OK)
    return r;
  if (add->n_vertices) memcpy(m->vertices + v0, add->vertices, (size_t)add->n_vertices * sizeof(mesh_vertex));
  if (add->n_faces) memcpy(m->faces + f0, add->faces, (size_t)add->n_faces * sizeof(mesh_face));
  for (uint32_t i = 0; i < add->n_clusters; i++) m->clusters[c0 + i].mtrl = add->clusters[i].mtrl;
  m->n_vertices += add->n_vertices;
  m->n_faces += add->n_faces;
  m->n_clusters += add->n_clusters;
  for (uint32_t i = f0; i < m->n_faces; i++) {
    mesh_face *f = &m->faces[i];
    f->cluster += (int32_t)c0;
    for (int k = 0; k < f->count; k++) f->vertex[k] += (int32_t)v0;
  }
  return mesh_merge_clusters(m);
}

MESH_API mesh_result mesh_make_grid(mesh *m, int32_t tx, int32_t ty)
{
  if (!m || !mesh_is_empty(m)) return MESH_ERR_ARGUMENT;
  if (tx < 1 || ty < 1 || tx > 4096 || ty > 4096) return MESH_ERR_LIMIT;
  const uint64_t nv = (uint64_t)(tx + 1) * (uint64_t)(ty + 1), nf = (uint64_t)tx * (uint64_t)ty;
  mesh_result r = mesh_add_default_cluster(m);
  if (r != MESH_OK) return r;
  if ((r = mesh__reserve_vertices(m, nv)) != MESH_OK || (r = mesh__reserve_faces(m, nf)) != MESH_OK) {
    m->n_clusters = 0;
    return r;
  }
  mesh_vertex *mv = m->vertices;
  for (int32_t y = 0; y <= ty; y++)
    for (int32_t x = 0; x <= tx; x++) {
      mesh__vertex_init(mv);
      mv->pos.x = (float)x;
      mv->pos.z = (float)y;
      mv->normal = g_v3_make(0, 1, 0);
      mv->tangent = g_v3_make(1, 0, 0);
      mv->u0 = (float)x / (float)tx;
      mv->v0 = (float)y / (float)ty;
      mv++;
    }
  mesh_face *mf = m->faces;
  for (int32_t y = 0; y < ty; y++)
    for (int32_t x = 0; x < tx; x++) {
      mesh__face_init(mf, 4);
      mf->vertex[0] = (x + 0) + (y + 0) * (tx + 1);
      mf->vertex[1] = (x + 0) + (y + 1) * (tx + 1);
      mf->vertex[2] = (x + 1) + (y + 1) * (tx + 1);
      mf->vertex[3] = (x + 1) + (y + 0) * (tx + 1);
      mf++;
    }
  m->n_vertices = (uint32_t)nv;
  m->n_faces = (uint32_t)nf;
  return MESH_OK;
}

static g_m34 mesh__m34(g_v3 i, g_v3 j, g_v3 k, g_v3 l)
{
  g_m34 m;
  m.i = i;
  m.j = j;
  m.k = k;
  m.l = l;
  return m;
}

MESH_API void mesh_transform_uv(mesh *m, const g_m34 *mat)
{
  for (uint32_t i = 0; i < m->n_vertices; i++) {
    mesh_vertex *v = &m->vertices[i];
    const g_v3 uv = g_v3_pos_mul(g_v3_make(v->u0, v->v0, 0), mat);
    v->u0 = uv.x;
    v->v0 = uv.y;
  }
}

static void mesh__vertex_transform(mesh_vertex *v, const g_m34 *mat, const g_m34 *mat_inv_t)
{
  v->pos = g_v3_pos_mul(v->pos, mat);
  v->normal = g_v3_unit(g_v3_dir_mul(v->normal, mat_inv_t));
  v->tangent = g_v3_unit(g_v3_dir_mul(v->tangent, mat));
}

MESH_API mesh_result mesh_transform(mesh *m, const g_m34 *mat)
{
  if (!m || !mat) return MESH_ERR_ARGUMENT;
  g_m34 inv_t = *mat;
  g_m34_invert3(&inv_t);
  g_m34_trans3(&inv_t);
  for (uint32_t i = 0; i < m->n_vertices; i++) mesh__vertex_transform(&m->vertices[i], mat, &inv_t);
  if (g_m34_det3(mat) < 0.0f) { /* a mirror flips the orientation */
    for (uint32_t i = 0; i < m->n_faces; i++) mesh_face_invert(&m->faces[i]);
    for (uint32_t i = 0; i < m->n_vertices; i++) m->vertices[i].normal = g_v3_neg(m->vertices[i].normal);
  }
  return MESH_OK;
}

MESH_API mesh_result mesh_make_cube(mesh *m, int32_t tx, int32_t ty, int32_t tz)
{
  if (!m || !mesh_is_empty(m)) return MESH_ERR_ARGUMENT;
  if (tx < 1 || ty < 1 || tz < 1 || tx > 4096 || ty > 4096 || tz > 4096) return MESH_ERR_LIMIT;
  const uint64_t faces = 2ull * ((uint64_t)tx * tz + (uint64_t)tx * ty + (uint64_t)ty * tz);
  if (faces > MESH_MAX_FACES || faces * 4 > MESH_MAX_VERTICES) return MESH_ERR_LIMIT;
  const float ftx = (float)tx, fty = (float)ty, ftz = (float)tz;
  const g_v3 ex = g_v3_make(1, 0, 0), ey = g_v3_make(0, 1, 0), ez = g_v3_make(0, 0, 1), zero = g_v3_make(0, 0, 0);
  g_m34 mat[6], muv[6];
  int gx[6] = { tx, tx, tx, tx, ty, ty }, gz[6] = { tz, tz, ty, ty, tz, tz };
  mat[0] = mesh__m34(g_v3_make(-1, 0, 0), g_v3_make(0, -1, 0), g_v3_make(0, 0, 1), g_v3_make(ftx, 0, 0));
  muv[0] = mesh__m34(g_v3_make(-1, 0, 0), g_v3_make(0, 1, 0), ez, g_v3_make(1, 0, 0));
  mat[1] = mesh__m34(g_v3_make(-1, 0, 0), g_v3_make(0, 1, 0), g_v3_make(0, 0, -1), g_v3_make(ftx, fty, ftz));
  muv[1] = mesh__m34(g_v3_make(-1, 0, 0), g_v3_make(0, 1, 0), ez, g_v3_make(1, 0, 0));
  mat[2] = mesh__m34(g_v3_make(1, 0, 0), g_v3_make(0, 0, -1), g_v3_make(0, 1, 0), zero);
  muv[2] = mesh__m34(g_v3_make(1, 0, 0), g_v3_make(0, -1, 0), ez, g_v3_make(0, 1, 0));
  mat[3] = mesh__m34(g_v3_make(-1, 0, 0), g_v3_make(0, 0, 1), g_v3_make(0, 1, 0), g_v3_make(ftx, 0, ftz));
  muv[3] = mesh__m34(g_v3_make(1, 0, 0), g_v3_make(0, -1, 0), ez, g_v3_make(2, 1, 0));
  mat[4] = mesh__m34(g_v3_make(0, 1, 0), g_v3_make(-1, 0, 0), g_v3_make(0, 0, 1), zero);
  muv[4] = mesh__m34(g_v3_make(0, -1, 0), g_v3_make(-1, 0, 0), ez, g_v3_make(4, 1, 0));
  mat[5] = mesh__m34(g_v3_make(0, -1, 0), g_v3_make(1, 0, 0), g_v3_make(0, 0, 1), g_v3_make(ftx, fty, 0));
  muv[5] = mesh__m34(g_v3_make(0, 1, 0), g_v3_make(1, 0, 0), ez, g_v3_make(1, 0, 0));
  (void)ex;
  (void)ey;

  mesh_result r = mesh_add_default_cluster(m);
  if (r != MESH_OK) return r;
  for (int i = 0; i < 6; i++) {
    mesh *g;
    if ((r = mesh_new(&g)) != MESH_OK) return r;
    if ((r = mesh_make_grid(g, gx[i], gz[i])) == MESH_OK && (r = mesh_transform(g, &mat[i])) == MESH_OK) {
      mesh_transform_uv(g, &muv[i]);
      r = mesh_add(m, g);
    }
    mesh_free(g);
    if (r != MESH_OK) return r;
  }
  return MESH_OK;
}

/* ---- normals and tangents ---- */

static int32_t mesh__find_lower_power(int32_t x)
{
  int32_t y = 0;
  while ((2 << y) <= x && y < 30) y++;
  return y;
} /* sFindLowerPower */

/* BasePos / BaseNormal: for each vertex the first earlier vertex that has the same position (and the same normal), or -1. The hash is the original's
   (a murmur of the bits), so two vertices that compare equal but differ in a sign of zero are not found: kept. */
static mesh_result mesh__base_map(const mesh *m, int with_normal, int32_t **out)
{
  const int32_t nv = (int32_t)m->n_vertices;
  int32_t *map = (int32_t *)MESH_MALLOC(sizeof(int32_t) * (size_t)(nv ? nv : 1));
  int32_t *next = (int32_t *)MESH_MALLOC(sizeof(int32_t) * (size_t)(nv ? nv : 1));
  const int32_t half = mesh__find_lower_power(nv / 2);
  const int32_t hash_size = (1 << half) > 4096 ? (1 << half) : 4096;
  int32_t *heads = (int32_t *)MESH_MALLOC(sizeof(int32_t) * (size_t)hash_size);
  if (!map || !next || !heads) {
    MESH_FREE(map);
    MESH_FREE(next);
    MESH_FREE(heads);
    return MESH_ERR_OUT_OF_MEMORY;
  }
  for (int32_t i = 0; i < hash_size; i++) heads[i] = -1;
  for (int32_t i = 0; i < nv; i++) {
    const mesh_vertex *vp = &m->vertices[i];
    uint32_t words[6];
    memcpy(words, &vp->pos, 12);
    memcpy(words + 3, &vp->normal, 12);
    const uint32_t hash = gm_murmur(words, with_normal ? 6 : 3) & (uint32_t)(hash_size - 1);
    int32_t index = heads[hash];
    int found = 0;
    while (index >= 0) {
      const mesh_vertex *o = &m->vertices[index];
      if (g_v3_equal(o->pos, vp->pos) && (!with_normal || g_v3_equal(o->normal, vp->normal))) {
        map[i] = index;
        found = 1;
        break;
      }
      index = next[index];
    }
    if (!found) {
      next[i] = heads[hash];
      heads[hash] = i;
      map[i] = -1;
    }
  }
  MESH_FREE(next);
  MESH_FREE(heads);
  *out = map;
  return MESH_OK;
}

MESH_API mesh_result mesh_calc_normal_and_tangents(mesh *m)
{
  if (!m) return MESH_ERR_ARGUMENT;
  if (!mesh_check(m)) return MESH_ERR_BAD_MESH;
  int32_t *map;
  mesh_result r = mesh__base_map(m, 1, &map);
  if (r != MESH_OK) return r;
  const uint32_t nv = m->n_vertices;

  /* CalcNormals */
  for (uint32_t i = 0; i < nv; i++) m->vertices[i].normal = g_v3_make(0, 0, 0);
  for (uint32_t fi = 0; fi < m->n_faces; fi++) {
    const mesh_face *fp = &m->faces[fi];
    g_v3 n = g_v3_make(0, 0, 0);
    for (int i = 0; i < fp->count; i++) {
      const g_v3 v0 = m->vertices[fp->vertex[(i + 0) % fp->count]].pos;
      const g_v3 v1 = m->vertices[fp->vertex[(i + 1) % fp->count]].pos;
      const g_v3 v2 = m->vertices[fp->vertex[(i + 2) % fp->count]].pos;
      const g_v3 d0 = g_v3_sub(v0, v1);
      const g_v3 d1 = g_v3_sub(v1, v2);
      n = g_v3_add(n, g_v3_cross(d0, d1));
    }
    const float l = g_v3_length_sq(n);
    if (l != 0.0f) n = g_v3_scale(n, gm_rsqrtf(l));
    for (int i = 0; i < fp->count; i++) {
      int32_t index = fp->vertex[i];
      if (map[index] != -1) index = map[index];
      m->vertices[index].normal = g_v3_add(m->vertices[index].normal, n);
    }
  }
  for (uint32_t i = 0; i < nv; i++) {
    if (map[i] == -1)
      m->vertices[i].normal = g_v3_unit(m->vertices[i].normal);
    else
      m->vertices[i].normal = m->vertices[map[i]].normal;
  }

  /* CalcTangents (with the original's habit of indexing the map by the corner of the face: i0 and i1 are 0..3 there) */
  for (uint32_t i = 0; i < nv; i++) {
    m->vertices[i].bisign = 1;
    m->vertices[i].tangent = g_v3_make(0, 0, 0);
  }
  for (uint32_t fi = 0; fi < m->n_faces; fi++) {
    const mesh_face *mf = &m->faces[fi];
    for (int i = 0; i < mf->count; i++) {
      int32_t i0 = i;
      const int32_t i1 = (i0 + 1) % mf->count;
      int32_t i1m = i1;
      if ((uint32_t)i0 < nv && map[i0] != -1) i0 = map[i0];
      if ((uint32_t)i1m < nv && map[i1m] != -1) i0 = map[i1m];
      if (i0 < 0 || i0 > 3) { /* a map entry that points beyond the face: only possible for a vertex of the first four */
        MESH_FREE(map);
        return MESH_ERR_BAD_MESH;
      }
      mesh_vertex *a = &m->vertices[mf->vertex[i0]], *b = &m->vertices[mf->vertex[i1]];
      const g_v3 dp = g_v3_sub(a->pos, b->pos);
      const float du = a->u0 - b->u0;
      const g_v3 t = g_v3_scale(dp, du / g_v3_dot(dp, dp));
      a->tangent = g_v3_add(a->tangent, t);
      b->tangent = g_v3_add(b->tangent, t);
    }
  }
  for (uint32_t i = 0; i < nv; i++) {
    if (map[i] == -1)
      m->vertices[i].tangent = g_v3_unit(m->vertices[i].tangent);
    else
      m->vertices[i].tangent = m->vertices[map[i]].tangent;
  }
  MESH_FREE(map);
  return MESH_OK;
}

/* ---- the operators ---- */

static int mesh__logic(int32_t selflag, float select)
{
  switch (selflag) {
  default: return 1;
  case 1: return 0;
  case 2: return select >= 0.5f;
  case 3: return select <= 0.5f;
  }
}

static float mesh__logic_f(int32_t selflag, float select)
{
  if (!(selflag & 0x04)) return mesh__logic(selflag, select) ? 1.0f : 0.0f;
  switch (selflag & 0x03) {
  default: return 1;
  case 1: return 0;
  case 2: return select;
  case 3: return 1.0f - select;
  }
}

MESH_API mesh_result mesh_op_grid(mesh *out, int32_t tess_x, int32_t tess_z, int32_t sides, float size)
{
  mesh_result r = mesh_make_grid(out, tess_x, tess_z);
  if (r != MESH_OK) return r;
  if (sides == 2) { /* a double sided grid: a copy turned over, added */
    mesh *m2;
    if ((r = mesh_clone(&m2, out)) != MESH_OK) return r;
    g_m34 mat;
    g_m34_init(&mat);
    mat.i.x = -1;
    mat.j.y = -1;
    mat.l.x = (float)tess_x;
    r = mesh_transform(m2, &mat);
    if (r == MESH_OK) r = mesh_add(out, m2);
    mesh_free(m2);
    if (r != MESH_OK) return r;
  }
  float sx = size / (float)tess_x, sz = size / (float)tess_z, sy = 1;
  float tx = -size * 0.5f, tz = -size * 0.5f;
  if (sides == 1) {
    sy = -sy;
    sz = -sz;
    tz = -tz;
  }
  g_m34 mat = mesh__m34(g_v3_make(sx, 0, 0), g_v3_make(0, sy, 0), g_v3_make(0, 0, sz), g_v3_make(tx, 0, tz));
  r = mesh_transform(out, &mat);
  for (uint32_t i = 0; i < out->n_vertices; i++) out->vertices[i].v0 = 1 - out->vertices[i].v0;
  return r;
}

MESH_API mesh_result mesh_op_cube(mesh *out, int32_t tx, int32_t ty, int32_t tz, g_v3 scale)
{
  mesh_result r = mesh_make_cube(out, tx, ty, tz);
  if (r != MESH_OK) return r;
  g_m34 mat = mesh__m34(g_v3_make(scale.x / (float)tx, 0, 0), g_v3_make(0, scale.y / (float)ty, 0), g_v3_make(0, 0, scale.z / (float)tz),
                        g_v3_make(-scale.x * 0.5f, -scale.y * 0.5f, -scale.z * 0.5f));
  if ((r = mesh_transform(out, &mat)) != MESH_OK) return r;
  for (uint32_t i = 0; i < out->n_vertices; i++) {
    out->vertices[i].normal = g_v3_unit(out->vertices[i].normal);
    out->vertices[i].tangent = g_v3_unit(out->vertices[i].tangent);
  }
  return mesh_calc_normal_and_tangents(out);
}

MESH_API mesh_result mesh_op_transform(mesh *m, g_v3 scale, g_v3 rot, g_v3 trans, int32_t selection)
{
  if (!m) return MESH_ERR_ARGUMENT;
  const g_m34 mat = g_srt_matrix(scale, rot, trans);
  g_m34 inv_t = mat;
  g_m34_invert3(&inv_t);
  g_m34_trans3(&inv_t);
  for (uint32_t i = 0; i < m->n_vertices; i++)
    if (mesh__logic(selection, m->vertices[i].select)) mesh__vertex_transform(&m->vertices[i], &mat, &inv_t);
  int flipped = 0;
  if (scale.x * scale.y * scale.z < 0.0f) {
    for (uint32_t i = 0; i < m->n_faces; i++) mesh_face_invert(&m->faces[i]);
    flipped = 1;
  }
  if (flipped || selection >= 2) return mesh_calc_normal_and_tangents(m);
  return MESH_OK;
}

MESH_API mesh_result mesh_op_transform_ex(mesh *m, g_v3 scale, g_v3 rot, g_v3 trans, int32_t flags, int32_t selection)
{
  if (!m) return MESH_ERR_ARGUMENT;
  const g_m34 mat = g_srt_matrix(scale, rot, trans);
  for (uint32_t i = 0; i < m->n_vertices; i++) {
    mesh_vertex *mv = &m->vertices[i];
    const float sel = mesh__logic_f(selection, mv->select);
    if (sel > 0) {
      g_v4 v = g_v4_make(0, 0, 0, 0);
      switch (flags & 15) { /* the input; the colour inputs (5, 6) exist only in the original's full-memory build */
      case 0: v = g_v4_make(mv->pos.x, mv->pos.y, mv->pos.z, 1); break;
      case 1: v = g_v4_make(mv->normal.x, mv->normal.y, mv->normal.z, 0); break;
      case 2: v = g_v4_make(mv->tangent.x, mv->tangent.y, mv->tangent.z, 0); break;
      case 3: v = g_v4_make(mv->u0, mv->v0, 0, 1); break;
      case 4: v = g_v4_make(mv->u1, mv->v1, 0, 1); break;
      default: break; /* the original leaves v as it was: the previous vertex's value; here zero (a document that selects a colour input has no effect on us) */
      }
      /* v * mat (sVector4 * sMatrix34: w multiplies the translation), then sFade(sel, v, v*mat) = v + (v*mat - v)*sel */
      const g_v4 vm = g_v4_make(v.x * mat.i.x + v.y * mat.j.x + v.z * mat.k.x + v.w * mat.l.x, v.x * mat.i.y + v.y * mat.j.y + v.z * mat.k.y + v.w * mat.l.y,
                                v.x * mat.i.z + v.y * mat.j.z + v.z * mat.k.z + v.w * mat.l.z, v.w);
      v = g_v4_make(v.x + (vm.x - v.x) * sel, v.y + (vm.y - v.y) * sel, v.z + (vm.z - v.z) * sel, v.w + (vm.w - v.w) * sel);
      switch ((flags >> 4) & 15) {
      case 0: mv->pos = g_v3_make(v.x, v.y, v.z); break;
      case 1: mv->normal = g_v3_make(v.x, v.y, v.z); break;
      case 2: mv->tangent = g_v3_make(v.x, v.y, v.z); break;
      case 3:
        mv->u0 = v.x;
        mv->v0 = v.y;
        break;
      case 4:
        mv->u1 = v.x;
        mv->v1 = v.y;
        break;
      default: break;
      }
    }
  }
  return MESH_OK;
}

MESH_API mesh_result mesh_op_invert(mesh *m, int32_t selection)
{
  if (!m) return MESH_ERR_ARGUMENT;
  for (uint32_t i = 0; i < m->n_faces; i++)
    if (mesh__logic(selection, (float)m->faces[i].select)) mesh_face_invert(&m->faces[i]);
  for (uint32_t i = 0; i < m->n_vertices; i++)
    if (mesh__logic(selection, m->vertices[i].select)) m->vertices[i].normal = g_v3_neg(m->vertices[i].normal);
  return MESH_OK;
}

MESH_API mesh_result mesh_op_multiply_old(mesh *out, const mesh *in, g_v3 scale, g_v3 rot, g_v3 trans, int32_t count, int32_t flags)
{
  if (!out || !in || !mesh_is_empty(out)) return MESH_ERR_ARGUMENT;
  if (count < 1 || count > 1024) return MESH_ERR_LIMIT;
  if ((uint64_t)in->n_vertices * (uint64_t)count > MESH_MAX_VERTICES || (uint64_t)in->n_faces * (uint64_t)count > MESH_MAX_FACES) return MESH_ERR_LIMIT;
  const g_m34 mat1 = g_srt_matrix(scale, rot, trans);
  mesh_result r;
  for (int32_t i = 0; i < count; i++)
    if ((r = mesh_add(out, in)) != MESH_OK) return r;

  const uint32_t vc = in->n_vertices;
  mesh_vertex *mv = out->vertices + vc;
  g_m34 mat;
  g_m34_init(&mat);
  for (int32_t i = 1; i < count; i++) {
    mat = g_m34_mul(&mat1, &mat);
    g_m34 inv_t = mat;
    g_m34_invert3(&inv_t);
    g_m34_trans3(&inv_t);
    for (uint32_t j = 0; j < vc; j++) {
      mesh__vertex_transform(mv, &mat, &inv_t);
      mv++;
    }
  }
  if (flags & 1) {
    g_m34_init(&mat);
    mat.l = g_v3_scale(trans, -(float)(count - 1) * 0.5f);
    return mesh_transform(out, &mat);
  }
  return MESH_OK;
}

MESH_API mesh_result mesh_op_set_material(mesh *m, int32_t selection, int32_t cluster, const void *mtrl)
{
  if (!m) return MESH_ERR_ARGUMENT;
  if (selection == 4) {
    if (cluster >= 0 && (uint32_t)cluster < m->n_clusters) m->clusters[cluster].mtrl = mtrl;
    return MESH_OK;
  }
  if (selection == 0) m->n_clusters = 0; /* all: the clusters are replaced */
  int32_t cli = -1;
  for (uint32_t i = 0; i < m->n_clusters; i++)
    if (m->clusters[i].mtrl == mtrl) cli = (int32_t)i;
  if (cli == -1) {
    mesh_result r = mesh__reserve_clusters(m, (uint64_t)m->n_clusters + 1);
    if (r != MESH_OK) return r;
    cli = (int32_t)m->n_clusters;
    m->clusters[m->n_clusters++].mtrl = mtrl;
  }
  for (uint32_t i = 0; i < m->n_faces; i++)
    if (mesh__logic(selection, (float)m->faces[i].select)) m->faces[i].cluster = cli;
  if (m->n_chunks) return mesh_split_clusters_chunked(m, 74);
  return MESH_OK;
}

MESH_API void mesh_trim(mesh *m)
{
  if (!m) return;
  if (m->cap_vertices - m->n_vertices > m->n_vertices / 8 + 16 && m->n_vertices) {
    mesh_vertex *v = (mesh_vertex *)MESH_MALLOC((size_t)m->n_vertices * sizeof *v);
    if (v) {
      memcpy(v, m->vertices, (size_t)m->n_vertices * sizeof *v);
      MESH_FREE(m->vertices);
      m->vertices = v;
      m->cap_vertices = m->n_vertices;
    }
  }
  if (m->cap_faces - m->n_faces > m->n_faces / 8 + 16 && m->n_faces) {
    mesh_face *f = (mesh_face *)MESH_MALLOC((size_t)m->n_faces * sizeof *f);
    if (f) {
      memcpy(f, m->faces, (size_t)m->n_faces * sizeof *f);
      MESH_FREE(m->faces);
      m->faces = f;
      m->cap_faces = m->n_faces;
    }
  }
}

MESH_API mesh_result mesh_append_vertices(mesh *m, uint32_t n, mesh_vertex **first)
{
  if (!m || !first) return MESH_ERR_ARGUMENT;
  const mesh_result r = mesh__reserve_vertices(m, (uint64_t)m->n_vertices + n);
  if (r != MESH_OK) return r;
  *first = m->vertices + m->n_vertices;
  for (uint32_t i = 0; i < n; i++) mesh__vertex_init(*first + i);
  m->n_vertices += n;
  return MESH_OK;
}

MESH_API mesh_result mesh_append_faces(mesh *m, uint32_t n, int count, mesh_face **first)
{
  if (!m || !first || (count != 3 && count != 4)) return MESH_ERR_ARGUMENT;
  const mesh_result r = mesh__reserve_faces(m, (uint64_t)m->n_faces + n);
  if (r != MESH_OK) return r;
  *first = m->faces + m->n_faces;
  for (uint32_t i = 0; i < n; i++) mesh__face_init(*first + i, count);
  m->n_faces += n;
  return MESH_OK;
}

MESH_API mesh_result mesh_split_clusters_chunked(mesh *m, int32_t max_mats)
{
  if (!m || max_mats < 1 || !mesh_check(m)) return m && max_mats >= 1 ? MESH_ERR_BAD_MESH : MESH_ERR_ARGUMENT;
  const uint32_t nf = m->n_faces;
  /* the faces of every cluster as linked lists; a new cluster is inserted after the one it was split from (the lists move along) */
  int64_t *first = (int64_t *)MESH_MALLOC(((size_t)m->n_clusters + 1) * sizeof *first);
  int64_t *next = (int64_t *)MESH_MALLOC(((size_t)nf + 1) * sizeof *next);
  if (!first || !next) {
    MESH_FREE(first);
    MESH_FREE(next);
    return MESH_ERR_OUT_OF_MEMORY;
  }
  uint32_t first_cap = m->n_clusters + 1, first_n = m->n_clusters;
  for (uint32_t i = 0; i < first_n; i++) first[i] = -1;
  for (int64_t i = (int64_t)nf - 1; i >= 0; i--) {
    const int32_t cl = m->faces[i].cluster;
    next[i] = first[cl];
    first[cl] = i;
  }
  mesh_result result = MESH_OK;
  for (uint32_t ci = 0; ci < m->n_clusters && result == MESH_OK; ci++) {
    int64_t first_mat = -1, fc, oldface = -1;
    for (fc = first[ci]; fc >= 0; fc = next[fc]) {
      m->faces[fc].cluster = (int32_t)ci;
      const int64_t mi = m->vertices[m->faces[fc].vertex[0]].chunk;
      if (first_mat == -1) first_mat = mi;
      if (mi - first_mat >= max_mats) break;
      oldface = fc;
    }
    if (fc >= 0) {
      if ((result = mesh__reserve_clusters(m, (uint64_t)m->n_clusters + 1)) != MESH_OK) break;
      if (first_n + 1 > first_cap) {
        int64_t *nfirst = (int64_t *)MESH_MALLOC(((size_t)first_cap * 2 + 1) * sizeof *nfirst);
        if (!nfirst) {
          result = MESH_ERR_OUT_OF_MEMORY;
          break;
        }
        memcpy(nfirst, first, (size_t)first_n * sizeof *first);
        MESH_FREE(first);
        first = nfirst;
        first_cap = first_cap * 2 + 1;
      }
      /* the new cluster takes the material of the old one and follows it */
      memmove(m->clusters + ci + 2, m->clusters + ci + 1, (size_t)(m->n_clusters - ci - 1) * sizeof *m->clusters);
      m->clusters[ci + 1] = m->clusters[ci];
      m->n_clusters++;
      next[oldface] = -1;
      memmove(first + ci + 2, first + ci + 1, (size_t)(first_n - ci - 1) * sizeof *first);
      first[ci + 1] = fc;
      first_n++;
    }
  }
  MESH_FREE(first);
  MESH_FREE(next);
  return result;
}

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif

#endif /* MESH_IMPLEMENTATION_DONE */
#endif /* MESH_IMPLEMENTATION */
