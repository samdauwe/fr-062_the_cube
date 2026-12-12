/* bsp.h - the BSP slicer of the document - single-header C99 library (stb style)

   What werkkzeug4's Wz4BSP does for the three operators the production uses (wz4frlib/wz4_bsp.cpp and wz4_bsp_ops.ops): FromMesh (a BSP tree of
   the faces of a mesh), SliceAndDice (random planes that cut the solid cells of the tree into pieces of a given size) and BSPToMesh (one convex
   polyhedron per solid cell, as a mesh of chunks), with the same arithmetic and the same random numbers in the same order, so that the pieces,
   their faces and the vertices equal the original's bit for bit (tools/oracle -meshes and -meshcases).

   The mesh BSPToMesh makes is the original's: polygons with 3 to 4 corners stay one face, bigger ones become a fan; the vertex carries the
   plane normal and the projected uv; the original also writes a chunk index and weight into each vertex and a physics chunk per piece (mass
   properties) for the original renderer, and then splits the cluster in groups of 74 chunks (SplitClustersChunked) because a vertex shader
   has a limited number of bone matrices. Here the chunk index only decides the cluster of each face (that split is reproduced: the production's
   mesh has 41 clusters at this point), and neither the physics nor the bone data exist: the following operator, Multiply, drops them in the original too.

   DELIBERATE DIFFERENCES. The input is untrusted and the original asserts or recurses without a bound: the depth of the tree is bounded
   (BSP_MAX_DEPTH), a polygon that crosses the splitting plane more often than the original's fixed buffer of 4 allows is a roundoff error,
   allocation failures are reported (BSP_ERR_OUT_OF_MEMORY) instead of aborting, a failed split never hands out a pointer to a face that was
   released (the original does, and then releases it again), and the debug assertions (sVERIFY) of the original are not evaluated.

   USAGE
     #define BSP_IMPLEMENTATION  (in one translation unit; MESH_, GEOM_ and GFXMATH_IMPLEMENTATION too)
     #include <cube/core/bsp.h>

     bsp *b;  bsp_new(&b);  bsp_from_mesh(b, cube, 2e-5f);  bsp_make_random_splits(b, 0.1f, 0.01f, 0.15f, 1, 50000);  bsp_generate_polyhedra(b, out, 0);

   CONFIGURATION: BSP_STATIC, BSP_MALLOC/BSP_FREE (BSP_MALLOC returns NULL on failure).

   LICENSE: BSD (the original code).
*/
#ifndef BSP_H_INCLUDED
#define BSP_H_INCLUDED

#include <cube/core/mesh.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef BSP_API
#ifdef BSP_STATIC
#define BSP_API static
#else
#define BSP_API extern
#endif
#endif

#ifndef BSP_MAX_DEPTH
#define BSP_MAX_DEPTH 4096 /* the deepest tree or recursion; a build may lower it (the tests do, to reach the limit with a small mesh) */
#endif

/* 0..7 are the original's Wz4BSPError; the rest is ours */
typedef enum bsp_error {
  BSP_OK = 0,
  BSP_ERR_NONPLANAR_INPUT = 1,
  BSP_ERR_NONPLANAR_POLY = 2,
  BSP_ERR_DEGENERATE_POLY = 3,
  BSP_ERR_CANT_HIT_CLIP_PLANE = 4,
  BSP_ERR_CANT_HIT_BOTH_PLANES = 5,
  BSP_ERR_ROUNDOFF = 6,
  BSP_ERR_INTERNAL = 7, /* the original's "WHAT_THE_FUCK": a split that produced nothing */
  BSP_ERR_OUT_OF_MEMORY = 8,
  BSP_ERR_LIMIT = 9,
  BSP_ERR_ARGUMENT = 10,
  BSP_ERR_BAD_MESH = 11
} bsp_error;

typedef struct bsp bsp;

BSP_API const char *bsp_error_string(bsp_error e);
BSP_API bsp_error bsp_new(bsp **out);
BSP_API void bsp_free(bsp *b);
BSP_API bsp_error bsp_copy(bsp **out, const bsp *src); /* CopyFrom (a new tree) */
/* the document's "Plane thickness (epsilon)" choice (0..6, clamped) as the epsilon of the plane tests */
BSP_API float bsp_plane_thickness(int32_t choice);
/* FromMesh: the faces, centred on the middle of the mesh's box, as a tree. planeThickness is the epsilon of every plane test */
BSP_API bsp_error bsp_from_mesh(bsp *b, const mesh *m, float plane_thickness);
/* MakeRandomSplits (SliceAndDice): cells larger than max_edge^3 are cut; between min_edge^3 and max_edge^3 with a growing probability;
   random_plane_prob is the document's RandomPlanesAtMin; at most max_splits solid cells are created */
BSP_API bsp_error bsp_make_random_splits(bsp *b, float random_plane_prob, float min_edge, float max_edge, int32_t seed, int32_t max_splits);
/* GeneratePolyhedrons (BSPToMesh): out must be empty */
BSP_API bsp_error bsp_generate_polyhedra(bsp *b, mesh *out, float explode);

#ifdef __cplusplus
}
#endif
#endif /* BSP_H_INCLUDED */

#ifdef BSP_IMPLEMENTATION
#ifndef BSP_IMPLEMENTATION_DONE
#define BSP_IMPLEMENTATION_DONE

#include <stdlib.h>
#include <string.h>

#ifndef BSP_MALLOC
#define BSP_MALLOC(n) malloc(n)
#define BSP_FREE(p)   free(p)
#endif

#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#elif defined(__GNUC__)
#pragma GCC push_options
#pragma GCC optimize("fp-contract=off")
#endif

BSP_API float bsp_plane_thickness(int32_t choice)
{
  static const float thick[7] = { 1e-10f, 3e-7f, 1e-6f, 2e-5f, 1e-4f, 1e-2f, 2.0f };
  return thick[choice < 0 ? 0 : choice > 6 ? 6 : choice];
}

BSP_API const char *bsp_error_string(bsp_error e)
{
  switch (e) {
  case BSP_OK: return "No error";
  case BSP_ERR_NONPLANAR_INPUT: return "Nonplanar input (try increasing epsilon)";
  case BSP_ERR_NONPLANAR_POLY: return "Cannot produce planar polygon - increase epsilon.";
  case BSP_ERR_DEGENERATE_POLY: return "Unfixable degenerate polygon produced - increase epsilon.";
  case BSP_ERR_CANT_HIT_CLIP_PLANE: return "Cannot hit clip plane in SplitEdgeAlongPlane - increase epsilon.";
  case BSP_ERR_CANT_HIT_BOTH_PLANES: return "Cannot hit both clip and poly plane in SplitEdgeAlongPlane - increase epsilon!";
  case BSP_ERR_ROUNDOFF: return "Nonplanar polygons due to roundoff drift (try increasing epsilon)";
  case BSP_ERR_INTERNAL: return "A split produced nothing (internal error of the original)";
  case BSP_ERR_OUT_OF_MEMORY: return "Out of memory";
  case BSP_ERR_LIMIT: return "Over a limit";
  case BSP_ERR_ARGUMENT: return "Bad argument";
  case BSP_ERR_BAD_MESH: return "A face of the mesh names a vertex or a cluster that does not exist";
  }
  return "This error code doesn't exist.";
}

/* ---- polygons ---- */

typedef struct bsp__face {
  int32_t count, refcount;
  g_v4 plane;
  g_v3 points[1]; /* count of them: the allocation is bigger than the struct */
} bsp__face;

enum { BSP__BACK = 0, BSP__ON = 1, BSP__FRONT = 2, BSP__STRADDLING = 3 };

/* an allocation that failed sets the flag; the operations report it at their end (the original's callers ignore some errors, so it is sticky) */
typedef struct bsp__ctx {
  int oom;
} bsp__ctx;

static bsp__face *bsp__face_alloc(bsp__ctx *c, int32_t count)
{
  bsp__face *f = (bsp__face *)BSP_MALLOC(sizeof(bsp__face) + (size_t)(count > 1 ? count - 1 : 0) * sizeof(g_v3));
  if (!f) {
    c->oom = 1;
    return NULL;
  }
  f->count = count;
  f->refcount = 1;
  f->plane = g_v4_make(0, 0, 0, 0);
  return f;
}

static void bsp__face_release(bsp__face *f)
{
  if (f && --f->refcount == 0) BSP_FREE(f);
}
static void bsp__face_addref(bsp__face *f) { f->refcount++; }

static int bsp__classify_point(g_v3 p, g_v4 plane, float eps)
{
  const float dp = g_v3_plane(p, plane);
  return (dp > eps) ? 1 : (dp < -eps) ? -1 : 0;
}

static bsp_error bsp__split_edge(g_v3 a, g_v3 b, g_v4 plane, g_v4 proj_plane, g_v3 *out, float eps)
{
  const float da = g_v3_plane(a, plane);
  const float db = g_v3_plane(b, plane);
  const float t = da / (da - db);
  *out = g_v3_make((1.0f - t) * a.x + t * b.x, (1.0f - t) * a.y + t * b.y, (1.0f - t) * a.z + t * b.z);
  if (bsp__classify_point(*out, plane, eps) != 0) return BSP_ERR_CANT_HIT_CLIP_PLANE;
  if (bsp__classify_point(*out, proj_plane, eps) != 0) {
    const float adjust = 0.5f * g_v3_plane(*out, proj_plane);
    out->x -= adjust * proj_plane.x;
    out->y -= adjust * proj_plane.y;
    out->z -= adjust * proj_plane.z;
    if (bsp__classify_point(*out, plane, eps) != 0 || bsp__classify_point(*out, proj_plane, eps) != 0) return BSP_ERR_CANT_HIT_BOTH_PLANES;
  }
  return BSP_OK;
}

static void bsp__solve_coord(g_v3 *p, g_v4 plane, int axis)
{
  switch (axis) {
  case 0: p->x = (-plane.w - p->y * plane.y - p->z * plane.z) / plane.x; break;
  case 1: p->y = (-plane.w - p->z * plane.z - p->x * plane.x) / plane.y; break;
  default: p->z = (-plane.w - p->x * plane.x - p->y * plane.y) / plane.z; break;
  }
}

static float bsp__comp(const g_v3 *v, int axis) { return axis == 0 ? v->x : axis == 1 ? v->y : v->z; }
static void bsp__set_comp(g_v3 *v, int axis, float f)
{
  if (axis == 0)
    v->x = f;
  else if (axis == 1)
    v->y = f;
  else
    v->z = f;
}
static float bsp__plane_comp(g_v4 p, int axis) { return axis == 0 ? p.x : axis == 1 ? p.y : p.z; }

static void bsp__child_boxes(const g_box *parent, g_v4 plane, g_box *bb, int *empty_flag)
{
  bb[0] = bb[1] = *parent;
  const int normal_axis = g_v3_max_axis_abs(g_v4_normal(plane));
  const int sign = bsp__plane_comp(plane, normal_axis) < 0.0f;
  g_v3 minp = parent->min, maxp = parent->max;
  float t;
  if (plane.x < 0.0f) {
    t = minp.x;
    minp.x = maxp.x;
    maxp.x = t;
  }
  if (plane.y < 0.0f) {
    t = minp.y;
    minp.y = maxp.y;
    maxp.y = t;
  }
  if (plane.z < 0.0f) {
    t = minp.z;
    minp.z = maxp.z;
    maxp.z = t;
  }
  bsp__solve_coord(&minp, plane, normal_axis);
  bsp__solve_coord(&maxp, plane, normal_axis);
  if (bsp__comp(&minp, normal_axis) > bsp__comp(&maxp, normal_axis)) {
    t = bsp__comp(&minp, normal_axis);
    bsp__set_comp(&minp, normal_axis, bsp__comp(&maxp, normal_axis));
    bsp__set_comp(&maxp, normal_axis, t);
  }
  /* bb[sign^0].Max[axis] = sMin(.., maxp[axis]); bb[sign^1].Min[axis] = sMax(.., minp[axis]) */
  {
    const float cur = bsp__comp(&bb[sign ^ 0].max, normal_axis), other = bsp__comp(&maxp, normal_axis);
    bsp__set_comp(&bb[sign ^ 0].max, normal_axis, cur < other ? cur : other);
    const float cur1 = bsp__comp(&bb[sign ^ 1].min, normal_axis), other1 = bsp__comp(&minp, normal_axis);
    bsp__set_comp(&bb[sign ^ 1].min, normal_axis, cur1 > other1 ? cur1 : other1);
  }
  *empty_flag = (bsp__comp(&bb[0].min, normal_axis) >= bsp__comp(&bb[0].max, normal_axis)) ? 1 : 0;
  *empty_flag |= (bsp__comp(&bb[1].min, normal_axis) >= bsp__comp(&bb[1].max, normal_axis)) ? 2 : 0;
}

static g_v3 bsp__random_direction(gm_random_mt *rnd)
{
  g_v3 dir;
  do {
    do { /* sVector30::InitRandom */
      dir.x = gm_random_mt_float(rnd, 2) - 1;
      dir.y = gm_random_mt_float(rnd, 2) - 1;
      dir.z = gm_random_mt_float(rnd, 2) - 1;
    } while (dir.x * dir.x + dir.y * dir.y + dir.z * dir.z > 1);
  } while (g_v3_length_sq(dir) == 0.0f);
  return g_v3_unit(dir);
}

static g_v4 bsp__random_plane(const g_box *bounds, gm_random_mt *rnd)
{
  const g_v3 dir = bsp__random_direction(rnd);
  g_v4 plane = g_v4_make(dir.x, dir.y, dir.z, 0);
  const g_v3 half = g_v3_scale(g_v3_sub(bounds->max, bounds->min), 0.5f);
  const float fx = half.x * dir.x, fy = half.y * dir.y, fz = half.z * dir.z;
  const float r = (fx < 0 ? -fx : fx) + (fy < 0 ? -fy : fy) + (fz < 0 ? -fz : fz);
  plane.w = -g_v3_dot(g_box_center(bounds), dir) + r * (gm_random_mt_float(rnd, 2.0f) - 1.0f);
  return plane;
}

static void bsp__face_calc_plane(bsp__face *f)
{
  g_v3 centroid = g_v3_make(0, 0, 0), normal = g_v3_make(0, 0, 0);
  for (int32_t i = f->count - 1, j = 0; j < f->count; i = j, j++) {
    normal.x += (f->points[i].y - f->points[j].y) * (f->points[i].z + f->points[j].z);
    normal.y += (f->points[i].z - f->points[j].z) * (f->points[i].x + f->points[j].x);
    normal.z += (f->points[i].x - f->points[j].x) * (f->points[i].y + f->points[j].y);
    centroid = g_v3_add(centroid, f->points[j]);
  }
  if (f->count == 3) normal = g_v3_cross(g_v3_sub(f->points[1], f->points[0]), g_v3_sub(f->points[2], f->points[0]));
  const float len = g_v3_length(normal);
  normal.x /= len;
  normal.y /= len;
  normal.z /= len;
  f->plane = g_v4_make(normal.x, normal.y, normal.z, 0);
  f->plane.w = -g_v3_dot(centroid, normal) / (float)f->count;
}

static int bsp__face_is_planar(const bsp__face *f, float eps)
{
  for (int32_t i = 0; i < f->count; i++)
    if (bsp__classify_point(f->points[i], f->plane, eps) != 0) return 0;
  return 1;
}

static int bsp__face_classify(const bsp__face *f, g_v4 plane, float eps)
{
  int back = 0, front = 0;
  for (int32_t i = 0; i < f->count; i++) {
    const int cl = bsp__classify_point(f->points[i], plane, eps);
    back += (cl == -1);
    front += (cl == 1);
  }
  if (back && front) return BSP__STRADDLING;
  if (back) return BSP__BACK;
  if (front) return BSP__FRONT;
  return BSP__ON;
}

/* removes the duplicates of the first vertex at the end and consecutive equal points; releases `in`; NULL when fewer than 3 points are left */
static bsp__face *bsp__face_clean_up(bsp__ctx *c, bsp__face *in)
{
  g_v3 stackbuf[16], *cleaned = stackbuf;
  if (in->count > 16) {
    cleaned = (g_v3 *)BSP_MALLOC(sizeof(g_v3) * (size_t)in->count);
    if (!cleaned) {
      c->oom = 1;
      bsp__face_release(in);
      return NULL;
    }
  }
  int32_t n = in->count;
  for (int32_t i = 0; i < in->count; i++) cleaned[i] = in->points[i];
  while (n > 1 && g_v3_equal(cleaned[n - 1], cleaned[0])) n--;
  int32_t out_count = 1;
  for (int32_t i = 1; i < n; i++)
    if (!g_v3_equal(cleaned[i], cleaned[out_count - 1])) cleaned[out_count++] = cleaned[i];
  bsp__face *result = in;
  if (out_count != in->count) {
    if (out_count >= 3) {
      bsp__face *out = bsp__face_alloc(c, out_count);
      if (out) {
        out->plane = in->plane;
        for (int32_t i = 0; i < out_count; i++) out->points[i] = cleaned[i];
      }
      bsp__face_release(in);
      result = out;
    } else {
      bsp__face_release(in);
      result = NULL;
    }
  }
  if (cleaned != stackbuf) BSP_FREE(cleaned);
  return result;
}

/* Split: front and back are NULL on any error (the original leaves a pointer to a released face in them) */
static bsp_error bsp__face_split(bsp__ctx *c, const bsp__face *f, g_v4 plane, bsp__face **front, bsp__face **back, float eps)
{
  *front = NULL;
  *back = NULL;
  if (!bsp__face_is_planar(f, eps)) return BSP_ERR_ROUNDOFF;

  int32_t stack_back[16], stack_front[16];
  int32_t *back_vert = stack_back, *front_vert = stack_front;
  if (f->count + 3 > 16) {
    back_vert = (int32_t *)BSP_MALLOC(sizeof(int32_t) * (size_t)(f->count + 3));
    front_vert = (int32_t *)BSP_MALLOC(sizeof(int32_t) * (size_t)(f->count + 3));
    if (!back_vert || !front_vert) {
      BSP_FREE(back_vert);
      BSP_FREE(front_vert);
      c->oom = 1;
      return BSP_ERR_OUT_OF_MEMORY;
    }
  }
  g_v3 temp_vert[4];
  int32_t back_count = 0, front_count = 0, temp_count = 0;
  bsp_error error = BSP_OK;
  bsp__face *fr = NULL, *bk = NULL;

  int cls, last_cls = bsp__classify_point(f->points[f->count - 1], plane, eps);
  for (int32_t j = f->count - 1, k = 0; k < f->count; j = k, last_cls = cls, k++) {
    cls = bsp__classify_point(f->points[k], plane, eps);
    switch (last_cls * 3 + cls) {
    case -1 * 3 - 1: back_vert[back_count++] = k; break;
    case -1 * 3 + 0:
      back_vert[back_count++] = k;
      front_vert[front_count++] = k;
      break;
    case -1 * 3 + 1:
      if (temp_count >= 4) {
        error = BSP_ERR_ROUNDOFF;
        goto done;
      } /* a polygon with more than 4 crossings: the original overruns its buffer */
      error = bsp__split_edge(f->points[k], f->points[j], plane, f->plane, &temp_vert[temp_count++], eps);
      if (error != BSP_OK) goto done;
      back_vert[back_count++] = -temp_count;
      front_vert[front_count++] = -temp_count;
      front_vert[front_count++] = k;
      break;
    case 0 * 3 - 1:
      back_vert[back_count++] = j;
      back_vert[back_count++] = k;
      break;
    case 0 * 3 + 0:
    case 0 * 3 + 1: front_vert[front_count++] = k; break;
    case 1 * 3 - 1:
      if (temp_count >= 4) {
        error = BSP_ERR_ROUNDOFF;
        goto done;
      }
      error = bsp__split_edge(f->points[j], f->points[k], plane, f->plane, &temp_vert[temp_count++], eps);
      if (error != BSP_OK) goto done;
      front_vert[front_count++] = -temp_count;
      back_vert[back_count++] = -temp_count;
      back_vert[back_count++] = k;
      break;
    case 1 * 3 + 0:
    case 1 * 3 + 1: front_vert[front_count++] = k; break;
    }
    if (front_count > f->count + 2 || back_count > f->count + 2) {
      error = BSP_ERR_ROUNDOFF;
      goto done;
    }
  }

  if (front_count < 3 && back_count < 3) {
    error = BSP_ERR_INTERNAL; /* no polygon generated whatsoever */
    goto done;
  }

  if (front_count >= 3) {
    fr = bsp__face_alloc(c, front_count);
    if (!fr) {
      error = BSP_ERR_OUT_OF_MEMORY;
      goto done;
    }
    fr->plane = f->plane;
    for (int32_t i = 0; i < front_count; i++) fr->points[i] = (front_vert[i] >= 0) ? f->points[front_vert[i]] : temp_vert[-1 - front_vert[i]];
    if (!bsp__face_is_planar(fr, eps)) {
      error = BSP_ERR_NONPLANAR_POLY;
      goto done;
    }
    fr = bsp__face_clean_up(c, fr);
  }

  if (back_count >= 3) {
    bk = bsp__face_alloc(c, back_count);
    if (!bk) {
      error = BSP_ERR_OUT_OF_MEMORY;
      goto done;
    }
    bk->plane = f->plane;
    for (int32_t i = 0; i < back_count; i++) bk->points[i] = (back_vert[i] >= 0) ? f->points[back_vert[i]] : temp_vert[-1 - back_vert[i]];
    if (!bsp__face_is_planar(bk, eps)) {
      error = BSP_ERR_NONPLANAR_POLY;
      goto done;
    }
    bk = bsp__face_clean_up(c, bk);
  }

done:
  if (back_vert != stack_back) BSP_FREE(back_vert);
  if (front_vert != stack_front) BSP_FREE(front_vert);
  if (error != BSP_OK || c->oom) {
    bsp__face_release(fr);
    bsp__face_release(bk);
    return error != BSP_OK ? error : BSP_ERR_OUT_OF_MEMORY;
  }
  *front = fr;
  *back = bk;
  return BSP_OK;
}

/* ---- polyhedra ---- */

typedef struct bsp__poly {
  bsp__face **faces;
  uint32_t n, cap;
} bsp__poly;

static void bsp__poly_clear(bsp__poly *p)
{
  for (uint32_t i = 0; i < p->n; i++) bsp__face_release(p->faces[i]);
  p->n = 0;
}
static void bsp__poly_free(bsp__poly *p)
{
  bsp__poly_clear(p);
  BSP_FREE(p->faces);
  p->faces = NULL;
  p->cap = 0;
}
static int bsp__poly_add(bsp__ctx *c, bsp__poly *p, bsp__face *f) /* takes the reference */
{
  if (!f) return 1;
  if (p->n == p->cap) {
    const uint32_t cap = p->cap ? p->cap * 2 : 8;
    bsp__face **nf = (bsp__face **)BSP_MALLOC(sizeof(bsp__face *) * cap);
    if (!nf) {
      c->oom = 1;
      bsp__face_release(f);
      return 0;
    }
    if (p->n) memcpy(nf, p->faces, sizeof(bsp__face *) * p->n);
    BSP_FREE(p->faces);
    p->faces = nf;
    p->cap = cap;
  }
  p->faces[p->n++] = f;
  return 1;
}
/* dst = src (the faces are shared) */
static void bsp__poly_assign(bsp__ctx *c, bsp__poly *dst, const bsp__poly *src)
{
  bsp__poly_clear(dst);
  for (uint32_t i = 0; i < src->n; i++) {
    bsp__face_addref(src->faces[i]);
    bsp__poly_add(c, dst, src->faces[i]);
  }
}

static const uint8_t bsp__cube_faces[6][4] = { { 1, 3, 7, 5 }, { 4, 6, 2, 0 }, { 2, 6, 7, 3 }, { 4, 0, 1, 5 }, { 5, 7, 6, 4 }, { 0, 2, 3, 1 } };

static void bsp__box_points(const g_box *box, g_v3 *p)
{
  for (int i = 0; i < 8; i++) p[i] = g_v3_make((i & 1) ? box->max.x : box->min.x, (i & 2) ? box->max.y : box->min.y, (i & 4) ? box->max.z : box->min.z);
}

static void bsp__poly_init_box(bsp__ctx *c, bsp__poly *p, const g_box *box)
{
  g_v3 points[8];
  bsp__box_points(box, points);
  for (int i = 0; i < 6; i++) {
    bsp__face *f = bsp__face_alloc(c, 4);
    if (!f) return;
    for (int k = 0; k < 4; k++) f->points[k] = points[bsp__cube_faces[i][k]];
    bsp__face_calc_plane(f);
    bsp__poly_add(c, p, f);
  }
}

static void bsp__poly_calc_box(const bsp__poly *p, g_box *box)
{
  g_box_clear(box);
  for (uint32_t i = 0; i < p->n; i++)
    for (int32_t k = 0; k < p->faces[i]->count; k++) g_box_add(box, p->faces[i]->points[k]);
}

static float bsp__face_area(const bsp__face *f)
{
  float area = 0.0f;
  for (int32_t i = 2; i < f->count; i++) area += g_v3_length(g_v3_cross(g_v3_sub(f->points[i - 1], f->points[0]), g_v3_sub(f->points[i], f->points[0])));
  return 0.5f * area;
}

static float bsp__poly_volume(const bsp__poly *p)
{
  if (p->n == 0) return 0.0f;
  const g_v3 corner = p->faces[0]->points[0];
  float volume = 0.0f;
  for (uint32_t i = 1; i < p->n; i++) {
    const float height = -g_v3_plane(corner, p->faces[i]->plane); /* sVector31 ^ sVector4 includes w */
    volume += height * bsp__face_area(p->faces[i]);
  }
  return volume / 3.0f;
}

static int bsp__poly_classify(const bsp__poly *p, g_v4 plane, float eps)
{
  int back = 0, front = 0, straddling = 0;
  for (uint32_t i = 0; i < p->n; i++) switch (bsp__face_classify(p->faces[i], plane, eps)) {
    case BSP__STRADDLING: straddling++; break;
    case BSP__BACK: back++; break;
    case BSP__FRONT: front++; break;
    default: break;
    }
  if (straddling || (back && front)) return BSP__STRADDLING;
  if (back) return BSP__BACK;
  if (front) return BSP__FRONT;
  return BSP__ON;
}

static void bsp__poly_closer_vertex(const bsp__poly *p, g_v3 target, g_v3 *closest,
                                    float closest_dist_sq) /* the distance is by value: a second call starts again */
{
  for (uint32_t i = 0; i < p->n; i++)
    for (int32_t k = 0; k < p->faces[i]->count; k++) {
      const float dist_sq = g_v3_length_sq(g_v3_sub(p->faces[i]->points[k], target));
      if (dist_sq < closest_dist_sq) {
        *closest = p->faces[i]->points[k];
        closest_dist_sq = dist_sq;
      }
    }
}

static bsp_error bsp__poly_split(bsp__ctx *c, const bsp__poly *poly, g_v4 plane, bsp__poly *front, bsp__poly *back, float eps)
{
  bsp_error error = BSP_OK;
  bsp__poly_clear(front);
  bsp__poly_clear(back);

  switch (bsp__poly_classify(poly, plane, eps)) {
  case BSP__BACK: bsp__poly_assign(c, back, poly); return c->oom ? BSP_ERR_OUT_OF_MEMORY : BSP_OK;
  case BSP__ON:
  case BSP__FRONT: bsp__poly_assign(c, front, poly); return c->oom ? BSP_ERR_OUT_OF_MEMORY : BSP_OK;
  default: break;
  }

  g_box box;
  bsp__poly_calc_box(poly, &box);
  g_v3 bb_points[8];
  bsp__box_points(&box, bb_points);

  for (uint32_t i = 0; i < poly->n; i++) {
    bsp__face *ff, *bf;
    if (error == BSP_OK) {
      error = bsp__face_split(c, poly->faces[i], plane, &ff, &bf, eps);
      bsp__poly_add(c, front, ff);
      bsp__poly_add(c, back, bf);
    }
  }
  if (error == BSP_OK && c->oom) error = BSP_ERR_OUT_OF_MEMORY;
  if (error == BSP_OK && back->n == 0 && front->n == 0) error = BSP_ERR_INTERNAL; /* polygons clipped out of existence */
  if (error != BSP_OK) {
    bsp__poly_clear(back);
    bsp__poly_clear(front);
    return error;
  }

  /* the faces on the splitting plane that close the two pieces */
  const int normal_axis = g_v3_max_axis_abs(g_v4_normal(plane));
  const int flip = bsp__plane_comp(plane, normal_axis) < 0.0f;
  const int configuration = normal_axis * 2 + flip;
  g_v3 v[4];
  for (int i = 0; i < 4; i++) {
    v[i] = bb_points[bsp__cube_faces[configuration][i]];
    bsp__solve_coord(&v[i], plane, normal_axis);
  }
  bsp__face *front_face = bsp__face_alloc(c, 4);
  if (!front_face) {
    bsp__poly_clear(back);
    bsp__poly_clear(front);
    return BSP_ERR_OUT_OF_MEMORY;
  }
  for (int i = 0; i < 4; i++) front_face->points[i] = v[i];
  bsp__face_calc_plane(front_face);
  front_face->plane = plane;
  if (!bsp__face_is_planar(front_face, eps)) error = BSP_ERR_NONPLANAR_POLY;

  /* clip it against all input planes */
  for (uint32_t i = 0; front_face && i < poly->n; i++) {
    bsp__face *new_front, *temp;
    if (error == BSP_OK) {
      error = bsp__face_split(c, front_face, poly->faces[i]->plane, &temp, &new_front, eps);
      bsp__face_release(temp);
      bsp__face_release(front_face);
      front_face = new_front;
    }
  }
  if (error != BSP_OK) {
    bsp__face_release(front_face);
    bsp__poly_clear(back);
    bsp__poly_clear(front);
    return error;
  }
  if (front_face) front_face = bsp__face_clean_up(c, front_face);

  if (front_face) {
    /* snap the vertices of the closing face to the closest vertices of the pieces, to close the meshes */
    for (int32_t i = 0; i < front_face->count; i++) {
      g_v3 closest = g_v3_make(0, 0, 0);
      bsp__poly_closer_vertex(back, front_face->points[i], &closest, 1e+30f);
      bsp__poly_closer_vertex(front, front_face->points[i], &closest, 1e+30f);
      front_face->points[i] = closest;
    }
    if (bsp__face_is_planar(front_face, eps)) {
      bsp__face *back_face = bsp__face_alloc(c, front_face->count);
      if (back_face) {
        for (int32_t j = 0; j < front_face->count; j++) back_face->points[j] = front_face->points[front_face->count - 1 - j];
        back_face->plane = g_v4_make(-plane.x, -plane.y, -plane.z, -plane.w);
      }
      bsp__poly_add(c, back, front_face);
      if (back_face) {
        const int planar = bsp__face_is_planar(back_face, eps);
        bsp__poly_add(c, front, back_face);
        if (!planar) {
          bsp__poly_clear(back);
          bsp__poly_clear(front);
          return BSP_ERR_INTERNAL; /* the front face is planar and the back face is not */
        }
      }
    } else { /* triangulate */
      for (int32_t j = 2; j < front_face->count; j++) {
        bsp__face *frontf = bsp__face_alloc(c, 3);
        if (frontf) {
          frontf->points[0] = front_face->points[0];
          frontf->points[1] = front_face->points[j - 1];
          frontf->points[2] = front_face->points[j];
          frontf = bsp__face_clean_up(c, frontf);
        }
        int bad = 0;
        if (frontf) {
          bsp__face_calc_plane(frontf);
          bad |= !bsp__face_is_planar(frontf, eps);
          bsp__poly_add(c, back, frontf); /* the reference now belongs to back: do not touch frontf for more than a read */
        }
        bsp__face *backf = bsp__face_alloc(c, 3);
        if (backf) {
          backf->points[0] = front_face->points[0];
          backf->points[1] = front_face->points[j];
          backf->points[2] = front_face->points[j - 1];
          backf = bsp__face_clean_up(c, backf);
        }
        if (backf) {
          bsp__face_calc_plane(backf);
          bad |= !bsp__face_is_planar(backf, eps);
          bsp__poly_add(c, front, backf);
        }
        if (bad) {
          bsp__face_release(front_face);
          bsp__poly_clear(back);
          bsp__poly_clear(front);
          return BSP_ERR_NONPLANAR_POLY;
        }
      }
      bsp__face_release(front_face);
    }
  } else {
    /* the closing face was clipped out of existence: the split is degenerate; the piece goes to the side with more of its points */
    int back_on = 0, front_n = 0;
    for (uint32_t i = 0; i < poly->n; i++)
      for (int32_t j = 0; j < poly->faces[i]->count; j++) {
        if (bsp__classify_point(poly->faces[i]->points[j], plane, eps) > 0)
          front_n++;
        else
          back_on++;
      }
    bsp__poly_clear(back);
    bsp__poly_clear(front);
    if (back_on >= front_n)
      bsp__poly_assign(c, back, poly);
    else
      bsp__poly_assign(c, front, poly);
  }
  if (c->oom) {
    bsp__poly_clear(back);
    bsp__poly_clear(front);
    return BSP_ERR_OUT_OF_MEMORY;
  }
  return BSP_OK;
}

/* ---- the tree ---- */

enum { BSP__INNER = 0, BSP__EMPTY = 1, BSP__SOLID = 2 };

typedef struct bsp__node {
  g_v4 plane;
  int type;
  g_box bounds;
  struct bsp__node *child[2];
} bsp__node;

struct bsp {
  bsp__node *root;
  g_box bounds;
  g_v3 center_pos;
  float plane_thickness;
  bsp_error error;
  float random_plane_prob, max_volume, min_volume;
  bsp__ctx ctx;
};

static bsp__node *bsp__node_new(bsp__ctx *c, int type)
{
  bsp__node *n = (bsp__node *)BSP_MALLOC(sizeof *n);
  if (!n) {
    c->oom = 1;
    return NULL;
  }
  n->plane = g_v4_make(0, 0, 0, 0);
  n->type = type;
  g_box_clear(&n->bounds);
  n->child[0] = n->child[1] = NULL;
  return n;
}

static void bsp__node_free(bsp__node *n)
{
  if (!n) return;
  bsp__node_free(n->child[0]);
  bsp__node_free(n->child[1]);
  BSP_FREE(n);
}

static bsp__node *bsp__node_copy_tree(bsp__ctx *c, const bsp__node *node, int depth)
{
  if (depth > BSP_MAX_DEPTH) {
    c->oom = 2;
    return NULL;
  }
  bsp__node *out = bsp__node_new(c, node->type);
  if (!out) return NULL;
  *out = *node;
  out->child[0] = out->child[1] = NULL;
  if (out->type == BSP__INNER) {
    out->child[0] = bsp__node_copy_tree(c, node->child[0], depth + 1);
    out->child[1] = bsp__node_copy_tree(c, node->child[1], depth + 1);
    if (!out->child[0] || !out->child[1]) {
      bsp__node_free(out);
      return NULL;
    }
  }
  return out;
}

BSP_API bsp_error bsp_new(bsp **out)
{
  if (!out) return BSP_ERR_ARGUMENT;
  *out = NULL;
  bsp *b = (bsp *)BSP_MALLOC(sizeof *b);
  if (!b) return BSP_ERR_OUT_OF_MEMORY;
  memset(b, 0, sizeof *b);
  g_box_clear(&b->bounds);
  b->plane_thickness = 1e-5f;
  *out = b;
  return BSP_OK;
}

BSP_API void bsp_free(bsp *b)
{
  if (!b) return;
  bsp__node_free(b->root);
  BSP_FREE(b);
}

BSP_API bsp_error bsp_copy(bsp **out, const bsp *src)
{
  if (!out || !src) return BSP_ERR_ARGUMENT;
  bsp_error e = bsp_new(out);
  if (e != BSP_OK) return e;
  bsp *b = *out;
  if (src->root) {
    b->root = bsp__node_copy_tree(&b->ctx, src->root, 0);
    if (!b->root) {
      const bsp_error r = b->ctx.oom == 2 ? BSP_ERR_LIMIT : BSP_ERR_OUT_OF_MEMORY;
      bsp_free(b);
      *out = NULL;
      return r;
    }
  }
  b->bounds = src->bounds;
  b->center_pos = src->center_pos;
  b->plane_thickness = src->plane_thickness;
  b->random_plane_prob = src->random_plane_prob;
  b->min_volume = src->min_volume;
  b->max_volume = src->max_volume;
  return BSP_OK;
}

typedef struct bsp__farr {
  bsp__face **p;
  uint32_t n, cap;
} bsp__farr;

static int bsp__farr_add(bsp__ctx *c, bsp__farr *a, bsp__face *f) /* takes the reference */
{
  if (!f) return 1;
  if (a->n == a->cap) {
    const uint32_t cap = a->cap ? a->cap * 2 : 8;
    bsp__face **np = (bsp__face **)BSP_MALLOC(sizeof(bsp__face *) * cap);
    if (!np) {
      c->oom = 1;
      bsp__face_release(f);
      return 0;
    }
    if (a->n) memcpy(np, a->p, sizeof(bsp__face *) * a->n);
    BSP_FREE(a->p);
    a->p = np;
    a->cap = cap;
  }
  a->p[a->n++] = f;
  return 1;
}
static void bsp__farr_release(bsp__farr *a)
{
  for (uint32_t i = 0; i < a->n; i++) bsp__face_release(a->p[i]);
  BSP_FREE(a->p);
  a->p = NULL;
  a->n = a->cap = 0;
}

static g_v4 bsp__pick_splitting_plane(const bsp *b, const bsp__farr *faces, gm_random_mt *rnd)
{
  static const float K = 0.9f;
  enum { MAX_TESTS = 8 };
  float best_cost = 0;
  g_v4 best_plane = g_v4_make(0, 0, 0, 0);
  int32_t candidates[MAX_TESTS];
  int32_t max_tries;
  if (faces->n <= MAX_TESTS) {
    max_tries = (int32_t)faces->n;
    for (int32_t i = 0; i < max_tries; i++) candidates[i] = i;
  } else {
    max_tries = MAX_TESTS;
    for (int32_t i = 0; i < MAX_TESTS; i++) { /* a bunch of random candidate faces, all different */
      int32_t j;
      do {
        candidates[i] = gm_random_mt_int(rnd, (int32_t)faces->n);
        for (j = 0; j < i; j++)
          if (candidates[j] == candidates[i]) break;
      } while (j != i);
    }
  }
  for (int32_t i = 0; i < max_tries; i++) {
    int32_t in_front = 0, behind = 0, straddling = 0;
    const g_v4 plane = faces->p[candidates[i]]->plane;
    for (uint32_t j = 0; j < faces->n; j++) {
      switch (bsp__face_classify(faces->p[j], plane, b->plane_thickness)) {
      case BSP__ON:
      case BSP__BACK: behind++; break;
      case BSP__FRONT: in_front++; break;
      default: straddling++; break;
      }
    }
    const int32_t diff = in_front - behind;
    const float cost = K * (float)straddling + (1.0f - K) * (float)(diff < 0 ? -diff : diff);
    if (i == 0 || cost < best_cost) {
      best_cost = cost;
      best_plane = plane;
    }
  }
  return best_plane;
}

static bsp__node *bsp__build_tree(bsp *b, bsp__farr *split_faces, gm_random_mt *rnd, int depth)
{
  bsp__ctx *c = &b->ctx;
  if (b->error != BSP_OK) return NULL;
  if (depth > BSP_MAX_DEPTH) {
    b->error = BSP_ERR_LIMIT;
    return NULL;
  }
  if (!split_faces->n) {
    bsp__node *n = bsp__node_new(c, BSP__EMPTY);
    if (!n) b->error = BSP_ERR_OUT_OF_MEMORY;
    return n;
  }
  const g_v4 split_plane = bsp__pick_splitting_plane(b, split_faces, rnd);
  bsp__farr front_split = { NULL, 0, 0 }, back_split = { NULL, 0, 0 };

  for (uint32_t i = 0; i < split_faces->n; i++) {
    switch (bsp__face_classify(split_faces->p[i], split_plane, b->plane_thickness)) {
    case BSP__BACK:
      bsp__face_addref(split_faces->p[i]);
      bsp__farr_add(c, &back_split, split_faces->p[i]);
      break;
    case BSP__FRONT:
      bsp__face_addref(split_faces->p[i]);
      bsp__farr_add(c, &front_split, split_faces->p[i]);
      break;
    case BSP__STRADDLING:
      if (b->error == BSP_OK) {
        bsp__face *ff, *bf;
        b->error = bsp__face_split(c, split_faces->p[i], split_plane, &ff, &bf, b->plane_thickness);
        bsp__farr_add(c, &front_split, ff);
        bsp__farr_add(c, &back_split, bf);
      }
      break;
    default: break;
    }
  }
  if (c->oom && b->error == BSP_OK) b->error = BSP_ERR_OUT_OF_MEMORY;
  if (b->error != BSP_OK) {
    bsp__farr_release(&back_split);
    bsp__farr_release(&front_split);
    return NULL;
  }

  bsp__node *node = bsp__node_new(c, BSP__INNER);
  if (!node) {
    b->error = BSP_ERR_OUT_OF_MEMORY;
    bsp__farr_release(&back_split);
    bsp__farr_release(&front_split);
    return NULL;
  }
  node->plane = split_plane;
  node->child[0] = bsp__build_tree(b, &back_split, rnd, depth + 1);
  bsp__farr_release(&back_split);
  node->child[1] = bsp__build_tree(b, &front_split, rnd, depth + 1);
  bsp__farr_release(&front_split);

  if (b->error == BSP_OK && node->child[0] && node->child[1]) {
    if (node->child[0]->type == BSP__EMPTY) node->child[0]->type = BSP__SOLID;
    return node;
  }
  bsp__node_free(node);
  return NULL;
}

static void bsp__calc_bounds(bsp__node *node, const g_box *box)
{
  node->bounds = *box;
  if (node->type == BSP__INNER) {
    g_box bb[2];
    int empty;
    bsp__child_boxes(box, node->plane, bb, &empty);
    if (!(empty & 1)) bsp__calc_bounds(node->child[0], &bb[0]);
    if (!(empty & 2)) bsp__calc_bounds(node->child[1], &bb[1]);
  }
}

BSP_API bsp_error bsp_from_mesh(bsp *b, const mesh *m, float plane_thickness)
{
  if (!b || !m) return BSP_ERR_ARGUMENT;
  if (!mesh_check(m)) return BSP_ERR_BAD_MESH;
  bsp__ctx *c = &b->ctx;
  c->oom = 0;
  bsp__node_free(b->root);
  b->root = NULL;
  b->plane_thickness = plane_thickness;
  b->error = BSP_OK;
  g_box_clear(&b->bounds);

  g_box orig;
  g_box_clear(&orig);
  for (uint32_t i = 0; i < m->n_vertices; i++) g_box_add(&orig, m->vertices[i].pos);
  b->center_pos = g_v3_make((orig.min.x + orig.max.x) * 0.5f, (orig.min.y + orig.max.y) * 0.5f, (orig.min.z + orig.max.z) * 0.5f);

  bsp__farr faces = { NULL, 0, 0 };
  gm_random_mt rnd;
  gm_random_mt_seed(&rnd, 0);
  bsp_error result = BSP_OK;
  for (uint32_t i = 0; i < m->n_faces && result == BSP_OK; i++) {
    const mesh_face *mf = &m->faces[i];
    bsp__face *face = bsp__face_alloc(c, mf->count);
    if (!face) {
      result = BSP_ERR_OUT_OF_MEMORY;
      break;
    }
    for (int j = 0; j < mf->count; j++) face->points[j] = g_v3_sub(m->vertices[mf->vertex[j]].pos, b->center_pos);
    bsp__face_calc_plane(face);
    for (int32_t j = 0; j < face->count; j++) g_box_add(&b->bounds, face->points[j]);
    if (!bsp__face_is_planar(face, plane_thickness)) {
      bsp__face_release(face);
      for (int j = 2; j < mf->count; j++) { /* triangulate on the fly */
        face = bsp__face_alloc(c, 3);
        if (!face) {
          result = BSP_ERR_OUT_OF_MEMORY;
          break;
        }
        face->points[0] = g_v3_sub(m->vertices[mf->vertex[0]].pos, b->center_pos);
        face->points[1] = g_v3_sub(m->vertices[mf->vertex[j - 1]].pos, b->center_pos);
        face->points[2] = g_v3_sub(m->vertices[mf->vertex[j]].pos, b->center_pos);
        bsp__face_calc_plane(face);
        if (!bsp__face_is_planar(face, plane_thickness)) {
          bsp__face_release(face);
          result = BSP_ERR_NONPLANAR_INPUT;
          break;
        }
        if (!bsp__farr_add(c, &faces, face)) {
          result = BSP_ERR_OUT_OF_MEMORY;
          break;
        }
      }
    } else if (!bsp__farr_add(c, &faces, face)) {
      result = BSP_ERR_OUT_OF_MEMORY;
    }
  }
  if (result != BSP_OK) {
    bsp__farr_release(&faces);
    return result;
  }
  b->error = BSP_OK;
  b->root = bsp__build_tree(b, &faces, &rnd, 0);
  if (b->root) bsp__calc_bounds(b->root, &b->bounds);
  bsp__farr_release(&faces);
  if (b->error == BSP_OK && c->oom) return BSP_ERR_OUT_OF_MEMORY;
  return b->error;
}

/* ---- slicing ---- */

static bsp__node *bsp__split_tree_r(bsp__ctx *c, const bsp__node *node, const g_box *box, g_v4 plane, int side, int32_t *split_solids, int depth)
{
  if (depth > BSP_MAX_DEPTH) {
    c->oom = 2;
    return NULL;
  }
  g_box bb[2];
  int empty;
  bsp__child_boxes(box, plane, bb, &empty);
  if (empty & (1 << side)) return bsp__node_new(c, BSP__EMPTY);
  bsp__node *out = bsp__node_new(c, node->type);
  if (!out) return NULL;
  *out = *node;
  out->child[0] = out->child[1] = NULL;
  out->bounds = bb[side];
  if (out->type == BSP__INNER) {
    const g_box ref = bb[side];
    bsp__child_boxes(&ref, node->plane, bb, &empty);
    for (int i = 0; i < 2; i++) {
      out->child[i] = (empty & (1 << i)) ? bsp__node_new(c, BSP__EMPTY) : bsp__split_tree_r(c, node->child[i], &bb[i], plane, side, split_solids, depth + 1);
      if (!out->child[i]) {
        bsp__node_free(out);
        return NULL;
      }
    }
  } else if (out->type == BSP__SOLID) {
    (*split_solids)++;
  }
  return out;
}

/* replaces the leaf `root` by a node that splits it with `plane` (the original frees root: its pieces were copied) */
static bsp__node *bsp__split_tree(bsp__ctx *c, bsp__node *root, g_v4 plane, int32_t *split_solids)
{
  g_box bb[2];
  int empty;
  bsp__child_boxes(&root->bounds, plane, bb, &empty);
  bsp__node *node = bsp__node_new(c, BSP__INNER);
  if (!node) return NULL;
  node->plane = plane;
  node->bounds = root->bounds;
  for (int i = 0; i < 2; i++) {
    node->child[i] = (empty & (1 << i)) ? bsp__node_new(c, BSP__EMPTY) : bsp__split_tree_r(c, root, &bb[i], plane, i, split_solids, 0);
    if (!node->child[i]) {
      bsp__node_free(node);
      return NULL;
    }
  }
  bsp__node_free(root);
  return node;
}

static bsp__node *bsp__make_random_splits_r(bsp *b, bsp__node *node, gm_random_mt *rnd, const bsp__poly *poly, int32_t *max_splits, int depth)
{
  bsp__ctx *c = &b->ctx;
  if (depth > BSP_MAX_DEPTH) {
    c->oom = 2;
    return node;
  }
  if (node->type == BSP__SOLID) {
    const float volume = bsp__poly_volume(poly);
    int cut = 0;
    if (volume >= b->max_volume) {
      cut = 1;
    } else {
      float t = (volume - b->min_volume) / (b->max_volume - b->min_volume);
      t = (t >= 1.0f) ? 1.0f : (t <= 0.0f) ? 0.0f : t; /* sClamp<sF32>(t, 0, 1) */
      if (t > 0.0f) t = gm_powf(t, 1.0f / 3.0f);
      const float prob = b->random_plane_prob + (1.0f - b->random_plane_prob) * t;
      if (gm_random_mt_float(rnd, 1.0f) < prob) cut = 1;
    }
    if (cut && *max_splits > 0) {
      g_box bounds;
      bsp__poly_calc_box(poly, &bounds);
      int32_t n_splits = 0;
      const g_v4 plane = bsp__random_plane(&bounds, rnd);
      bsp__node *split = bsp__split_tree(c, node, plane, &n_splits);
      if (!split) return node; /* out of memory (the flag says so) or too deep: the old leaf is still there (the failed copy freed nothing of it) */
      node = split;
      *max_splits -= n_splits;
    }
  }
  if (node->type == BSP__INNER) {
    bsp__poly front = { NULL, 0, 0 }, back = { NULL, 0, 0 };
    bsp__poly_split(c, poly, node->plane, &front, &back, b->plane_thickness);
    if (back.n) node->child[0] = bsp__make_random_splits_r(b, node->child[0], rnd, &back, max_splits, depth + 1);
    if (front.n) node->child[1] = bsp__make_random_splits_r(b, node->child[1], rnd, &front, max_splits, depth + 1);
    bsp__poly_free(&front);
    bsp__poly_free(&back);
  }
  return node;
}

static float bsp__clamp(float a, float lo, float hi) { return (a >= hi) ? hi : (a <= lo) ? lo : a; }

BSP_API bsp_error bsp_make_random_splits(bsp *b, float random_plane_prob, float min_edge, float max_edge, int32_t seed, int32_t max_splits)
{
  if (!b) return BSP_ERR_ARGUMENT;
  if (!b->root) return BSP_ERR_ARGUMENT;
  bsp__ctx *c = &b->ctx;
  c->oom = 0;
  b->random_plane_prob = bsp__clamp(random_plane_prob * 0.5f, 0.0f, 0.45f);
  b->min_volume = min_edge * min_edge * min_edge;
  b->max_volume = max_edge * max_edge * max_edge;
  gm_random_mt rnd;
  gm_random_mt_seed(&rnd, (uint32_t)seed);
  bsp__poly poly = { NULL, 0, 0 };
  bsp__poly_init_box(c, &poly, &b->bounds);
  if (c->oom) {
    bsp__poly_free(&poly);
    return BSP_ERR_OUT_OF_MEMORY;
  }
  b->root = bsp__make_random_splits_r(b, b->root, &rnd, &poly, &max_splits, 0);
  bsp__poly_free(&poly);
  if (c->oom == 2) return BSP_ERR_LIMIT;
  return c->oom ? BSP_ERR_OUT_OF_MEMORY : BSP_OK;
}

/* ---- the polyhedra as a mesh ---- */

typedef struct bsp__gen {
  mesh *out;
  uint32_t n_chunks;
  float explode;
  g_v3 shift;
  mesh_result mr;
} bsp__gen;

static void bsp__gen_mesh(bsp__gen *g, const bsp__poly *poly)
{
  mesh *m = g->out;
  g_box box;
  bsp__poly_calc_box(poly, &box);
  const uint32_t bone = g->n_chunks++;
  const g_v3 offset = g_v3_add(g->shift, g_v3_scale(g_box_center(&box), g->explode));
  for (uint32_t fi = 0; fi < poly->n && g->mr == MESH_OK; fi++) {
    const bsp__face *face = poly->faces[fi];
    const uint32_t nfaces = face->count <= 4 ? 1u : (uint32_t)(face->count - 2);
    const int proj_axis = g_v3_max_axis_abs(g_v4_normal(face->plane));
    const uint32_t vb = m->n_vertices;
    mesh_vertex *dst;
    mesh_face *fdst;
    if ((g->mr = mesh_append_vertices(m, (uint32_t)face->count, &dst)) != MESH_OK) return;
    for (int32_t i = 0; i < face->count; i++) {
      mesh_vertex *mv = dst + i;
      mv->chunk = (int32_t)bone;
      mv->pos = g_v3_add(face->points[i], offset);
      mv->normal = g_v4_normal(face->plane);
      switch (proj_axis) {
      case 0:
        mv->u0 = mv->pos.y;
        mv->v0 = mv->pos.z;
        break;
      case 1:
        mv->u0 = mv->pos.z;
        mv->v0 = mv->pos.x;
        break;
      default:
        mv->u0 = mv->pos.x;
        mv->v0 = mv->pos.y;
        break;
      }
    }
    if ((g->mr = mesh_append_faces(m, nfaces, face->count <= 4 ? face->count : 3, &fdst)) != MESH_OK) return;
    if (face->count <= 4) {
      for (int32_t i = 0; i < face->count; i++) fdst->vertex[i] = (int32_t)vb + i;
    } else {
      for (int32_t i = 2; i < face->count; i++) {
        mesh_face *f = fdst + (i - 2);
        f->vertex[0] = (int32_t)vb;
        f->vertex[1] = (int32_t)vb + i - 1;
        f->vertex[2] = (int32_t)vb + i;
      }
    }
  }
}

static void bsp__generate_r(bsp *b, bsp__node *node, const bsp__poly *base, bsp__gen *g, int depth)
{
  bsp__ctx *c = &b->ctx;
  if (depth > BSP_MAX_DEPTH) {
    b->error = BSP_ERR_LIMIT;
    return;
  }
  bsp__poly front = { NULL, 0, 0 }, back = { NULL, 0, 0 };
  b->error = bsp__poly_split(c, base, node->plane, &front, &back, b->plane_thickness);
  if (b->error == BSP_OK && back.n) {
    if (node->child[0]->type == BSP__INNER)
      bsp__generate_r(b, node->child[0], &back, g, depth + 1);
    else if (node->child[0]->type == BSP__SOLID)
      bsp__gen_mesh(g, &back);
  }
  if (b->error == BSP_OK && g->mr == MESH_OK && front.n) {
    if (node->child[1]->type == BSP__INNER)
      bsp__generate_r(b, node->child[1], &front, g, depth + 1);
    else if (node->child[1]->type == BSP__SOLID)
      bsp__gen_mesh(g, &front);
  }
  bsp__poly_free(&front);
  bsp__poly_free(&back);
}

BSP_API bsp_error bsp_generate_polyhedra(bsp *b, mesh *out, float explode)
{
  if (!b || !out || !mesh_is_empty(out) || !b->root) return BSP_ERR_ARGUMENT;
  bsp__ctx *c = &b->ctx;
  c->oom = 0;
  mesh_result mr = mesh_add_default_cluster(out);
  if (mr != MESH_OK) return mr == MESH_ERR_OUT_OF_MEMORY ? BSP_ERR_OUT_OF_MEMORY : BSP_ERR_LIMIT;
  bsp__poly poly = { NULL, 0, 0 };
  b->error = BSP_OK;
  bsp__poly_init_box(c, &poly, &b->bounds);
  bsp__gen g;
  g.out = out;
  g.n_chunks = 0;
  g.explode = explode;
  g.shift = b->center_pos;
  g.mr = MESH_OK;
  if (!c->oom && b->root->type == BSP__INNER) bsp__generate_r(b, b->root, &poly, &g, 0);
  bsp__poly_free(&poly);

  if (g.mr == MESH_OK) {
    out->n_chunks = g.n_chunks;
    g.mr = mesh_split_clusters_chunked(out, 74);
  }
  if (g.mr != MESH_OK) return g.mr == MESH_ERR_OUT_OF_MEMORY ? BSP_ERR_OUT_OF_MEMORY : BSP_ERR_LIMIT;
  if (c->oom) return BSP_ERR_OUT_OF_MEMORY;
  return b->error;
}

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif

#endif /* BSP_IMPLEMENTATION_DONE */
#endif /* BSP_IMPLEMENTATION */
