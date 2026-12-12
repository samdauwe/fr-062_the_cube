/* geom.h - vectors, matrices and boxes of the original's math library - single-header C99 library (stb style)

   The pieces of base/math.cpp that the document's operators use, with the same operations in the same order (a*b+c is two roundings: the
   project compiles with -ffp-contract=off), so that the results equal the original's bit for bit:

     g_v3        sVector30 / sVector31 (a direction and a position share the type; which matrix product applies is the caller's choice)
     g_v4        sVector4 as a plane (xyz = normal, w = offset)
     g_m34       sMatrix34: three axes and a translation, row vectors (v * M)
     g_box       sAABBox
     g_aabbc     sAABBoxC (centre and radius)
     g_m44       sMatrix44 (row vectors: v * M)
     g_frustum   sFrustum (six planes, as sFrustum::Init/Transform/IsInside)
     g_viewport  sViewport (the projective and orthogonal cases: the camera, the target, the model-view-projection matrices)

   The trigonometry is gfxmath.h's, i.e. the Windows build's: sFSinCos(x) is (float)sin((double)x) and (float)cos((double)x).

   USAGE
     #define GEOM_IMPLEMENTATION  (in one translation unit; GFXMATH_IMPLEMENTATION is needed too)
     #include <cube/core/geom.h>

   CONFIGURATION: GEOM_STATIC makes every API function static.

   LICENSE: BSD (the original code).
*/
#ifndef GEOM_H_INCLUDED
#define GEOM_H_INCLUDED

#include <cube/core/gfxmath.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef GEOM_API
#ifdef GEOM_STATIC
#define GEOM_API static
#else
#define GEOM_API extern
#endif
#endif

typedef struct g_v3 {
  float x, y, z;
} g_v3;
typedef struct g_v4 {
  float x, y, z, w;
} g_v4;
typedef struct g_m34 {
  g_v3 i, j, k, l;
} g_m34;
typedef struct g_box {
  g_v3 min, max;
} g_box;
typedef struct g_aabbc {
  g_v3 center, radius;
} g_aabbc;
typedef struct g_m44 {
  g_v4 i, j, k, l;
} g_m44;
typedef struct g_frustum {
  g_v4 planes[6], abs_planes[6];
} g_frustum;

/* sViewport::Orthogonal */
enum { G_VO_PROJECTIVE = 0, G_VO_ORTHOGONAL = 3 };
typedef struct g_viewport {
  g_m34 model, camera, view, model_view;
  g_m44 proj, model_screen;
  int32_t target_size_x, target_size_y; /* the render target's size in pixels */
  float target_aspect;
  int32_t target[4];                    /* the window in the target: x0, y0, x1, y1 */
  float clip_near, clip_far, zoom_x, zoom_y;
  int32_t orthogonal;
  float depth_offset;
} g_viewport;

/* sTEST_OUT, sTEST_CLIP, sTEST_IN */
enum { G_TEST_OUT = 0, G_TEST_CLIP = 1, G_TEST_IN = 2 };

#define G_PI2F    6.28318530717958647692528676655901f
#define G_EPSILON 0.000000001f /* sEPSILON */

static inline g_v3 g_v3_make(float x, float y, float z)
{
  g_v3 v;
  v.x = x;
  v.y = y;
  v.z = z;
  return v;
}
static inline g_v4 g_v4_make(float x, float y, float z, float w)
{
  g_v4 v;
  v.x = x;
  v.y = y;
  v.z = z;
  v.w = w;
  return v;
}
static inline g_v3 g_v3_add(g_v3 a, g_v3 b) { return g_v3_make(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline g_v3 g_v3_sub(g_v3 a, g_v3 b) { return g_v3_make(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline g_v3 g_v3_scale(g_v3 a, float s) { return g_v3_make(a.x * s, a.y * s, a.z * s); }
static inline g_v3 g_v3_neg(g_v3 a) { return g_v3_make(-a.x, -a.y, -a.z); }
static inline float g_v3_dot(g_v3 a, g_v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline float g_v3_length_sq(g_v3 a) { return a.x * a.x + a.y * a.y + a.z * a.z; }
/* sVector31 == sVector31: the components compare as floats (-0 equals 0) */
static inline int g_v3_equal(g_v3 a, g_v3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
static inline g_v3 g_v3_cross(g_v3 a, g_v3 b) { return g_v3_make(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
/* position ^ plane: the distance, w included (sVector31 ^ sVector4) */
static inline float g_v3_plane(g_v3 p, g_v4 plane) { return p.x * plane.x + p.y * plane.y + p.z * plane.z + plane.w; }
static inline g_v3 g_v4_normal(g_v4 p) { return g_v3_make(p.x, p.y, p.z); }

GEOM_API float g_v3_length(g_v3 a);                                 /* sFSqrt(x*x+y*y+z*z) */
GEOM_API g_v3 g_v3_unit(g_v3 a);                                    /* sVector30::Unit: <1,0,0> when the length is under 1e-6 */
GEOM_API int g_v3_max_axis_abs(g_v3 a);                             /* sVector30::MaxAxisAbs */

GEOM_API void g_m34_init(g_m34 *m);                                 /* identity */
GEOM_API void g_m34_euler_xyz(g_m34 *m, float x, float y, float z); /* the axes only: l is left as it is */
GEOM_API void g_m34_scale(g_m34 *m, float x, float y, float z);     /* scales the axes (rows i, j, k) */
GEOM_API g_m34 g_m34_mul(const g_m34 *a, const g_m34 *b);           /* a * b: first a, then b */
GEOM_API float g_m34_det3(const g_m34 *m);
GEOM_API int g_m34_invert3(g_m34 *m);                               /* by cofactors; 0 (matrix kept) when |det| < 1e-9 */
GEOM_API void g_m34_trans3(g_m34 *m);                               /* transposes the 3x3 part */
GEOM_API g_v3 g_v3_dir_mul(g_v3 v, const g_m34 *m);                 /* sVector30 * sMatrix34: no translation */
GEOM_API g_v3 g_v3_pos_mul(g_v3 v, const g_m34 *m);                 /* sVector31 * sMatrix34: with translation */
/* sSRT::MakeMatrix: euler (turns, not radians) then scale, then translation */
GEOM_API g_m34 g_srt_matrix(g_v3 scale, g_v3 rotate, g_v3 translate);

GEOM_API void g_box_clear(g_box *b);
GEOM_API void g_box_add(g_box *b, g_v3 p);
GEOM_API g_v3 g_box_center(const g_box *b);
GEOM_API void g_aabbc_init(g_aabbc *c, const g_box *b);     /* sAABBoxC::Init(sAABBox) */

GEOM_API void g_m34_look(g_m34 *m, g_v3 dir);               /* sMatrix34::Look(v): the axes from a direction, l = 0 */
GEOM_API void g_m34_look_at(g_m34 *m, g_v3 dest, g_v3 pos); /* sMatrix34::LookAt */
GEOM_API int g_m34_invert34(g_m34 *m);                      /* Invert3 and the translation; 0 (matrix kept) when singular */

GEOM_API g_m44 g_m44_from_m34(const g_m34 *m);              /* sMatrix44(sMatrix34): w = 0 for the axes, 1 for the translation */
GEOM_API g_m44 g_m44_mul(const g_m44 *a, const g_m44 *b);
GEOM_API void g_m44_transpose(g_m44 *m);
GEOM_API g_v4 g_v4_mul_m44(g_v4 v, const g_m44 *m);

GEOM_API void g_frustum_init(g_frustum *f, const g_m44 *m);                            /* sFrustum::Init(m): the clip volume -1..1, -1..1, 0..1 */
GEOM_API void g_frustum_transform(g_frustum *f, const g_frustum *src, const g_m34 *m); /* f may not be src */
GEOM_API int g_frustum_is_inside(const g_frustum *f, const g_aabbc *b);                /* G_TEST_* */

GEOM_API void g_viewport_init(g_viewport *v);                                          /* the constructor, with the target set by g_viewport_set_target */
GEOM_API void g_viewport_set_target(g_viewport *v, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t size_x, int32_t size_y, float aspect);
GEOM_API void g_viewport_set_zoom(g_viewport *v, float zoom);                          /* SetZoom(zoom): against target_aspect */
GEOM_API void g_viewport_prepare(g_viewport *v); /* Prepare(sVUF_ALL) for G_VO_PROJECTIVE and G_VO_ORTHOGONAL, the centre at 0.5 */

#ifdef __cplusplus
}
#endif
#endif /* GEOM_H_INCLUDED */

#ifdef GEOM_IMPLEMENTATION
#ifndef GEOM_IMPLEMENTATION_DONE
#define GEOM_IMPLEMENTATION_DONE

#include <string.h>

#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#elif defined(__GNUC__)
#pragma GCC push_options
#pragma GCC optimize("fp-contract=off")
#endif

GEOM_API float g_v3_length(g_v3 a) { return gm_sqrtf(a.x * a.x + a.y * a.y + a.z * a.z); }

GEOM_API g_v3 g_v3_unit(g_v3 a)
{
  const float e = 1.0f * a.x * a.x + 1.0f * a.y * a.y + 1.0f * a.z * a.z;
  if (e > 1e-12f) {
    const float r = gm_rsqrtf(e);
    return g_v3_make((float)(r * a.x), (float)(r * a.y), (float)(r * a.z));
  }
  return g_v3_make(1, 0, 0);
}

GEOM_API int g_v3_max_axis_abs(g_v3 a)
{
  const float ax = a.x < 0 ? -a.x : a.x, ay = a.y < 0 ? -a.y : a.y, az = a.z < 0 ? -a.z : a.z;
  return (ax > ay) ? ((ax > az) ? 0 : 2) : ((ay > az) ? 1 : 2);
}

GEOM_API void g_m34_init(g_m34 *m)
{
  m->i = g_v3_make(1, 0, 0);
  m->j = g_v3_make(0, 1, 0);
  m->k = g_v3_make(0, 0, 1);
  m->l = g_v3_make(0, 0, 0);
}

GEOM_API void g_m34_euler_xyz(g_m34 *m, float x, float y, float z)
{
  const float sx = gm_sinf(x), cx = gm_cosf(x);
  const float sy = gm_sinf(y), cy = gm_cosf(y);
  const float sz = gm_sinf(z), cz = gm_cosf(z);
  m->i.x = cy * cz;
  m->i.y = cy * sz;
  m->i.z = -sy;
  m->j.x = sx * cz * sy - cx * sz;
  m->j.y = sx * sz * sy + cx * cz;
  m->j.z = sx * cy;
  m->k.x = cx * cz * sy + sx * sz;
  m->k.y = cx * sz * sy - sx * cz;
  m->k.z = cx * cy;
}

GEOM_API void g_m34_scale(g_m34 *m, float x, float y, float z)
{
  m->i.x *= x;
  m->i.y *= x;
  m->i.z *= x;
  m->j.x *= y;
  m->j.y *= y;
  m->j.z *= y;
  m->k.x *= z;
  m->k.y *= z;
  m->k.z *= z;
}

GEOM_API g_m34 g_m34_mul(const g_m34 *a, const g_m34 *b)
{
  g_m34 r;
  r.i.x = a->i.x * b->i.x + a->i.y * b->j.x + a->i.z * b->k.x;
  r.i.y = a->i.x * b->i.y + a->i.y * b->j.y + a->i.z * b->k.y;
  r.i.z = a->i.x * b->i.z + a->i.y * b->j.z + a->i.z * b->k.z;

  r.j.x = a->j.x * b->i.x + a->j.y * b->j.x + a->j.z * b->k.x;
  r.j.y = a->j.x * b->i.y + a->j.y * b->j.y + a->j.z * b->k.y;
  r.j.z = a->j.x * b->i.z + a->j.y * b->j.z + a->j.z * b->k.z;

  r.k.x = a->k.x * b->i.x + a->k.y * b->j.x + a->k.z * b->k.x;
  r.k.y = a->k.x * b->i.y + a->k.y * b->j.y + a->k.z * b->k.y;
  r.k.z = a->k.x * b->i.z + a->k.y * b->j.z + a->k.z * b->k.z;

  r.l.x = a->l.x * b->i.x + a->l.y * b->j.x + a->l.z * b->k.x + b->l.x;
  r.l.y = a->l.x * b->i.y + a->l.y * b->j.y + a->l.z * b->k.y + b->l.y;
  r.l.z = a->l.x * b->i.z + a->l.y * b->j.z + a->l.z * b->k.z + b->l.z;
  return r;
}

GEOM_API float g_m34_det3(const g_m34 *m)
{
  return (m->i.x * m->j.y * m->k.z + m->i.y * m->j.z * m->k.x + m->i.z * m->j.x * m->k.y) -
         (m->i.z * m->j.y * m->k.x + m->i.x * m->j.z * m->k.y + m->i.y * m->j.x * m->k.z);
}

GEOM_API int g_m34_invert3(g_m34 *m)
{
  g_m34 inv;
  inv.i.x = m->j.y * m->k.z - m->j.z * m->k.y;
  inv.i.y = m->i.z * m->k.y - m->i.y * m->k.z;
  inv.i.z = m->i.y * m->j.z - m->i.z * m->j.y;
  inv.j.x = m->j.z * m->k.x - m->j.x * m->k.z;
  inv.j.y = m->i.x * m->k.z - m->i.z * m->k.x;
  inv.j.z = m->i.z * m->j.x - m->i.x * m->j.z;
  inv.k.x = m->j.x * m->k.y - m->j.y * m->k.x;
  inv.k.y = m->i.y * m->k.x - m->i.x * m->k.y;
  inv.k.z = m->i.x * m->j.y - m->i.y * m->j.x;

  float det = m->i.x * inv.i.x + m->i.y * inv.j.x + m->i.z * inv.k.x;
  if ((det < 0 ? -det : det) < G_EPSILON) return 0;
  det = 1.0f / det;
  m->i = g_v3_scale(inv.i, det);
  m->j = g_v3_scale(inv.j, det);
  m->k = g_v3_scale(inv.k, det);
  return 1;
}

GEOM_API void g_m34_trans3(g_m34 *m)
{
  float t = m->i.y;
  m->i.y = m->j.x;
  m->j.x = t;
  t = m->i.z;
  m->i.z = m->k.x;
  m->k.x = t;
  t = m->j.z;
  m->j.z = m->k.y;
  m->k.y = t;
}

GEOM_API g_v3 g_v3_dir_mul(g_v3 a, const g_m34 *b)
{ return g_v3_make(a.x * b->i.x + a.y * b->j.x + a.z * b->k.x, a.x * b->i.y + a.y * b->j.y + a.z * b->k.y, a.x * b->i.z + a.y * b->j.z + a.z * b->k.z); }

GEOM_API g_v3 g_v3_pos_mul(g_v3 a, const g_m34 *b)
{
  return g_v3_make(a.x * b->i.x + a.y * b->j.x + a.z * b->k.x + b->l.x, a.x * b->i.y + a.y * b->j.y + a.z * b->k.y + b->l.y,
                   a.x * b->i.z + a.y * b->j.z + a.z * b->k.z + b->l.z);
}

GEOM_API g_m34 g_srt_matrix(g_v3 scale, g_v3 rotate, g_v3 translate)
{
  g_m34 m;
  m.l = g_v3_make(0, 0, 0); /* a sMatrix34 starts uninitialised; the product below and the translation overwrite everything */
  g_m34_euler_xyz(&m, rotate.x * G_PI2F, rotate.y * G_PI2F, rotate.z * G_PI2F);
  g_m34_scale(&m, scale.x, scale.y, scale.z);
  m.l = translate;
  return m;
}

GEOM_API void g_aabbc_init(g_aabbc *c, const g_box *b)
{
  const g_v3 d = g_v3_sub(b->max, b->min);
  c->radius = g_v3_make(0.5f * d.x, 0.5f * d.y, 0.5f * d.z);
  c->center = g_v3_make(0.5f * (b->max.x + b->min.x), 0.5f * (b->max.y + b->min.y), 0.5f * (b->max.z + b->min.z));
}

GEOM_API void g_m34_look(g_m34 *m, g_v3 dir)
{
  m->j = g_v3_make(0, 1, 0);
  m->k = g_v3_unit(dir);
  m->i = g_v3_unit(g_v3_cross(m->j, m->k));
  m->j = g_v3_unit(g_v3_cross(m->k, m->i));
  m->l = g_v3_make(0, 0, 0);
}

GEOM_API void g_m34_look_at(g_m34 *m, g_v3 dest, g_v3 pos)
{
  const g_v3 dir = g_v3_unit(g_v3_sub(dest, pos));
  g_m34_look(m, dir);
  m->l = pos;
}

GEOM_API int g_m34_invert34(g_m34 *m)
{
  if (!g_m34_invert3(m)) return 0;
  m->l = g_v3_dir_mul(g_v3_neg(m->l), m);
  return 1;
}

GEOM_API g_m44 g_m44_from_m34(const g_m34 *m)
{
  g_m44 r;
  r.i = g_v4_make(m->i.x, m->i.y, m->i.z, 0);
  r.j = g_v4_make(m->j.x, m->j.y, m->j.z, 0);
  r.k = g_v4_make(m->k.x, m->k.y, m->k.z, 0);
  r.l = g_v4_make(m->l.x, m->l.y, m->l.z, 1);
  return r;
}

GEOM_API g_m44 g_m44_mul(const g_m44 *a, const g_m44 *b)
{
  g_m44 r;
  const g_v4 *ar[4] = { &a->i, &a->j, &a->k, &a->l };
  g_v4 *rr[4] = { &r.i, &r.j, &r.k, &r.l };
  for (int n = 0; n < 4; n++) {
    const g_v4 *x = ar[n];
    rr[n]->x = x->x * b->i.x + x->y * b->j.x + x->z * b->k.x + x->w * b->l.x;
    rr[n]->y = x->x * b->i.y + x->y * b->j.y + x->z * b->k.y + x->w * b->l.y;
    rr[n]->z = x->x * b->i.z + x->y * b->j.z + x->z * b->k.z + x->w * b->l.z;
    rr[n]->w = x->x * b->i.w + x->y * b->j.w + x->z * b->k.w + x->w * b->l.w;
  }
  return r;
}

GEOM_API void g_m44_transpose(g_m44 *m)
{
  float t;
#define G_SWAP(a, b) \
  t = (a);           \
  (a) = (b);         \
  (b) = t
  G_SWAP(m->i.y, m->j.x);
  G_SWAP(m->i.z, m->k.x);
  G_SWAP(m->i.w, m->l.x);
  G_SWAP(m->j.z, m->k.y);
  G_SWAP(m->j.w, m->l.y);
  G_SWAP(m->k.w, m->l.z);
#undef G_SWAP
}

GEOM_API g_v4 g_v4_mul_m44(g_v4 a, const g_m44 *b)
{
  return g_v4_make(a.x * b->i.x + a.y * b->j.x + a.z * b->k.x + a.w * b->l.x, a.x * b->i.y + a.y * b->j.y + a.z * b->k.y + a.w * b->l.y,
                   a.x * b->i.z + a.y * b->j.z + a.z * b->k.z + a.w * b->l.z, a.x * b->i.w + a.y * b->j.w + a.z * b->k.w + a.w * b->l.w);
}

static void g_frustum__abs(g_frustum *f)
{
  for (int n = 0; n < 6; n++) {
    f->abs_planes[n].x = f->planes[n].x < 0 ? -f->planes[n].x : f->planes[n].x;
    f->abs_planes[n].y = f->planes[n].y < 0 ? -f->planes[n].y : f->planes[n].y;
    f->abs_planes[n].z = f->planes[n].z < 0 ? -f->planes[n].z : f->planes[n].z;
    f->abs_planes[n].w = f->planes[n].w;
  }
}

GEOM_API void g_frustum_init(g_frustum *f, const g_m44 *m)
{
  const g_v4 cx = g_v4_make(m->i.x, m->j.x, m->k.x, m->l.x), cy = g_v4_make(m->i.y, m->j.y, m->k.y, m->l.y);
  const g_v4 cz = g_v4_make(m->i.z, m->j.z, m->k.z, m->l.z), cw = g_v4_make(m->i.w, m->j.w, m->k.w, m->l.w);
  const float x_min = -1.0f, x_max = 1.0f, y_min = -1.0f, y_max = 1.0f, z_min = 0.0f, z_max = 1.0f;
#define G_PLANE_SUB(dst, a, s, b)  dst = g_v4_make((a).x - (s) * (b).x, (a).y - (s) * (b).y, (a).z - (s) * (b).z, (a).w - (s) * (b).w)
#define G_PLANE_RSUB(dst, s, b, a) dst = g_v4_make((s) * (b).x - (a).x, (s) * (b).y - (a).y, (s) * (b).z - (a).z, (s) * (b).w - (a).w)
  G_PLANE_SUB(f->planes[0], cx, x_min, cw);
  G_PLANE_RSUB(f->planes[1], x_max, cw, cx);
  G_PLANE_SUB(f->planes[2], cy, y_min, cw);
  G_PLANE_RSUB(f->planes[3], y_max, cw, cy);
  G_PLANE_SUB(f->planes[4], cz, z_min, cw);
  G_PLANE_RSUB(f->planes[5], z_max, cw, cz);
#undef G_PLANE_SUB
#undef G_PLANE_RSUB
  g_frustum__abs(f);
}

GEOM_API void g_frustum_transform(g_frustum *f, const g_frustum *src, const g_m34 *m)
{
  g_m44 mat = g_m44_from_m34(m);
  g_m44_transpose(&mat);
  for (int n = 0; n < 6; n++) f->planes[n] = g_v4_mul_m44(src->planes[n], &mat);
  g_frustum__abs(f);
}

GEOM_API int g_frustum_is_inside(const g_frustum *f, const g_aabbc *b)
{
  int result = G_TEST_IN;
  for (int n = 0; n < 6; n++) {
    const float m = b->center.x * f->planes[n].x + b->center.y * f->planes[n].y + b->center.z * f->planes[n].z + f->planes[n].w;
    const float r = b->radius.x * f->abs_planes[n].x + b->radius.y * f->abs_planes[n].y + b->radius.z * f->abs_planes[n].z;
    if (m + r < 0) return G_TEST_OUT;
    if (m - r < 0) result = G_TEST_CLIP;
  }
  return result;
}

GEOM_API void g_viewport_init(g_viewport *v)
{
  memset(v, 0, sizeof *v);
  g_m34_init(&v->model);
  g_m34_init(&v->camera);
  g_m34_init(&v->view);
  g_m34_init(&v->model_view);
  v->clip_near = 0.125f;
  v->clip_far = 1024.0f * 2;
  v->zoom_x = 1.0f;
  v->zoom_y = 1.0f;
  v->orthogonal = G_VO_PROJECTIVE;
  v->depth_offset = 0.0f;
  v->proj = g_m44_from_m34(&v->view);
  v->model_screen = v->proj;
}

GEOM_API void g_viewport_set_target(g_viewport *v, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t size_x, int32_t size_y, float aspect)
{
  v->target[0] = x0;
  v->target[1] = y0;
  v->target[2] = x1;
  v->target[3] = y1;
  v->target_size_x = size_x;
  v->target_size_y = size_y;
  v->target_aspect = aspect;
}

GEOM_API void g_viewport_set_zoom(g_viewport *v, float zoom)
{
  const float aspect = v->target_aspect;
  v->zoom_x = zoom;
  v->zoom_y = zoom;
  if (aspect < 1.0f)
    v->zoom_y *= aspect;
  else
    v->zoom_x /= aspect;
}

GEOM_API void g_viewport_prepare(g_viewport *v)
{
  g_m44 mat;
  memset(&mat, 0, sizeof mat);
  const float xs = 1.0f, ys = 1.0f;
  if (v->orthogonal == G_VO_ORTHOGONAL) {
    const float q = 1 / (v->clip_far - v->clip_near);
    mat.i.x = v->zoom_x;
    mat.j.y = v->zoom_y;
    mat.k.z = q + v->depth_offset;
    mat.l.z = -q * v->clip_near;
    mat.l.w = 1;
  } else {
    /* TargetSizeX/2 is an integer division in the original */
    const float xo = (float)((float)(v->target_size_x / 2) - 0.5f) / (float)v->target_size_x * 2 - 1.0f;
    const float yo = (float)((float)(v->target_size_y / 2) - 0.5f) / (float)v->target_size_y * 2 - 1.0f;
    const float q = 1 / (v->clip_far - v->clip_near);
    mat.i.x = xs * v->zoom_x;
    mat.j.y = ys * v->zoom_y;
    mat.k.x = xo;
    mat.k.y = -yo;
    mat.k.z = q * v->clip_far + v->depth_offset;
    mat.k.w = 1;
    mat.l.z = -q * v->clip_far * v->clip_near;
  }
  v->proj = mat;
  v->view = v->camera;
  g_m34_invert34(&v->view);
  v->model_view = g_m34_mul(&v->model, &v->view);
  const g_m44 mv = g_m44_from_m34(&v->model_view);
  v->model_screen = g_m44_mul(&mv, &v->proj);
}

GEOM_API void g_box_clear(g_box *b)
{
  b->min = g_v3_make(1e30f, 1e30f, 1e30f);
  b->max = g_v3_make(-1e30f, -1e30f, -1e30f);
}

GEOM_API void g_box_add(g_box *b, g_v3 p)
{
  if (p.x < b->min.x) b->min.x = p.x;
  if (p.y < b->min.y) b->min.y = p.y;
  if (p.z < b->min.z) b->min.z = p.z;
  if (p.x > b->max.x) b->max.x = p.x;
  if (p.y > b->max.y) b->max.y = p.y;
  if (p.z > b->max.z) b->max.z = p.z;
}

GEOM_API g_v3 g_box_center(const g_box *b) { return g_v3_make((b->min.x + b->max.x) / 2, (b->min.y + b->max.y) / 2, (b->min.z + b->max.z) / 2); }

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif

#endif /* GEOM_IMPLEMENTATION_DONE */
#endif /* GEOM_IMPLEMENTATION */
