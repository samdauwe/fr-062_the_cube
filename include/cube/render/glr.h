/* glr.h - OpenGL ES 3.0 / OpenGL 3.3 core layer of the cube player - single-header C99 library (stb style)

   The function table and its loader, the capability probe, the program and buffer helpers and the few window-level calls the player needs (clear a
   rectangle, read a pixel). The material and effect code that draws with them is in draw.h and fx.h.

   The layer talks to the driver only through a function table that the host fills with its loader
   (glr_loader_fn): SDL_GL_GetProcAddress natively, the linked WebGL 2 entry points on the web. It owns no window or context.

   The probe answers the questions the demo will ask of the driver (see doc/ARCHITECTURE.md, "Capability probe"): can the scene,
   the Z/normal pass (RGBA16F) and the depth blur (RGBA32F) be rendered to; can R32F height maps be sampled in a vertex shader; is
   linear filtering of 32-bit float textures available. Render targets are checked by creating them and asking the driver whether
   the framebuffer is complete, not by trusting extension names.

   USAGE
     In exactly one translation unit:

         #define GLR_IMPLEMENTATION
         #include <cube/render/glr.h>

   CONFIGURATION (before including the implementation)
     GLR_STATIC            make every API function static
     GLR_MALLOC/GLR_FREE   replace the allocator
*/
#ifndef GLR_H_INCLUDED
#define GLR_H_INCLUDED

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef GLR_API
#ifdef GLR_STATIC
#define GLR_API static
#else
#define GLR_API extern
#endif
#endif

typedef unsigned int GLRenum;
typedef unsigned int GLRuint;
typedef int GLRint;
typedef int GLRsizei;
typedef float GLRfloat;
typedef char GLRchar;
typedef ptrdiff_t GLRsizeiptr;
typedef unsigned char GLRboolean;

typedef enum glr_result {
  GLR_OK = 0,
  GLR_ERR_ARGUMENT,
  GLR_ERR_OUT_OF_MEMORY,
  GLR_ERR_LOADER,  /* a required GL function is missing; the error text names it */
  GLR_ERR_VERSION, /* neither OpenGL ES 3.0 nor OpenGL 3.3 core */
  GLR_ERR_GL       /* the driver reported an error */
} glr_result;

typedef void *(*glr_loader_fn)(const char *name);

typedef struct glr_options {
  char *error; /* receives the reason when glr_create fails (may be NULL) */
  size_t error_size;
} glr_options;

typedef struct glr_caps {
  char vendor[64], renderer[128], version[128];
  int is_es;        /* OpenGL ES (and WebGL 2), as opposed to desktop OpenGL core */
  int major, minor; /* of the version string */
  int max_texture_size, max_texture_units, max_vertex_texture_units, max_draw_buffers, max_color_attachments;
  int max_vertex_uniform_vectors, max_fragment_uniform_vectors, max_varying_vectors;
  /* extensions by name (always set on desktop core, where these are core features) */
  int ext_color_buffer_float, ext_color_buffer_half_float, ext_texture_float_linear, ext_parallel_shader_compile, ext_disjoint_timer_query, ext_anisotropic;
  /* measured: a framebuffer with a colour attachment of that format is complete */
  int rt_rgba8, rt_rgba16f, rt_rgba32f, rt_r16f, rt_r32f;
  int float_linear; /* 32-bit float textures can be filtered linearly */
} glr_caps;

typedef struct glr glr;

/* Loads the functions, reads the capabilities and runs the render-target probe. A context must be current. On failure returns NULL
   with *res and options->error set. */
GLR_API glr *glr_create(glr_loader_fn load, const glr_options *options, glr_result *res);
GLR_API void glr_destroy(glr *r);
GLR_API const glr_caps *glr_get_caps(const glr *r);
GLR_API const char *glr_last_error(const glr *r);

/* Pure: judges capabilities. Returns the number of unmet *requirements* of the port (0: it can run) and writes one line per finding
   (requirements first, then warnings about optional features whose absence has a fallback) into `report`. */
GLR_API int glr_requirements(const glr_caps *caps, char *report, size_t report_size);
/* Pure: "OpenGL ES 3.0 Mesa ...", "OpenGL ES 3.0 (WebGL 2.0 ...)" or "3.3.0 ..." -> is_es, major, minor. Returns 0 if unreadable. */
GLR_API int glr_parse_version(const char *text, int *is_es, int *major, int *minor);
/* Formats the capabilities as text (the --gl-info output). */
GLR_API size_t glr_format_caps(const glr_caps *caps, char *out, size_t out_size);

/* Drawing (window pixels, origin at the top left like the player's rectangles). */
GLR_API void glr_set_window(glr *r, int width, int height);
GLR_API void glr_clear_window(glr *r, float red, float green, float blue, float alpha);
GLR_API void glr_clear_rect(glr *r, int x0, int y0, int x1, int y1, float red, float green, float blue, float alpha);
/* Reads one pixel of the window as RGBA bytes. */
GLR_API glr_result glr_read_pixel(glr *r, int x, int y, unsigned char rgba[4]);
/* Reads a rectangle of the window as RGBA bytes, top row first (width*height*4 bytes in `out`). */
GLR_API glr_result glr_read_rect(glr *r, int x, int y, int width, int height, unsigned char *out);
/* Returns the first pending GL error code (0: none) and clears all of them. */
GLR_API unsigned int glr_poll_error(glr *r);

#define GLR_GL_FUNCTIONS(X)                                                                                      \
  X(const unsigned char *, glGetString, (GLRenum))                                                               \
  X(const unsigned char *, glGetStringi, (GLRenum, GLRuint))                                                     \
  X(void, glGetIntegerv, (GLRenum, GLRint *))                                                                    \
  X(GLRenum, glGetError, (void))                                                                                 \
  X(void, glClearColor, (GLRfloat, GLRfloat, GLRfloat, GLRfloat))                                                \
  X(void, glClear, (GLRuint))                                                                                    \
  X(void, glViewport, (GLRint, GLRint, GLRsizei, GLRsizei))                                                      \
  X(void, glScissor, (GLRint, GLRint, GLRsizei, GLRsizei))                                                       \
  X(void, glEnable, (GLRenum))                                                                                   \
  X(void, glDisable, (GLRenum))                                                                                  \
  X(void, glReadPixels, (GLRint, GLRint, GLRsizei, GLRsizei, GLRenum, GLRenum, void *))                          \
  X(void, glFinish, (void))                                                                                      \
  X(void, glGenTextures, (GLRsizei, GLRuint *))                                                                  \
  X(void, glDeleteTextures, (GLRsizei, const GLRuint *))                                                         \
  X(void, glBindTexture, (GLRenum, GLRuint))                                                                     \
  X(void, glTexImage2D, (GLRenum, GLRint, GLRint, GLRsizei, GLRsizei, GLRint, GLRenum, GLRenum, const void *))   \
  X(void, glTexParameteri, (GLRenum, GLRenum, GLRint))                                                           \
  X(void, glGenFramebuffers, (GLRsizei, GLRuint *))                                                              \
  X(void, glDeleteFramebuffers, (GLRsizei, const GLRuint *))                                                     \
  X(void, glBindFramebuffer, (GLRenum, GLRuint))                                                                 \
  X(void, glFramebufferTexture2D, (GLRenum, GLRenum, GLRenum, GLRuint, GLRint))                                  \
  X(GLRenum, glCheckFramebufferStatus, (GLRenum))                                                                \
  X(GLRuint, glCreateShader, (GLRenum))                                                                          \
  X(void, glShaderSource, (GLRuint, GLRsizei, const GLRchar *const *, const GLRint *))                           \
  X(void, glCompileShader, (GLRuint))                                                                            \
  X(void, glGetShaderiv, (GLRuint, GLRenum, GLRint *))                                                           \
  X(void, glGetShaderInfoLog, (GLRuint, GLRsizei, GLRsizei *, GLRchar *))                                        \
  X(void, glDeleteShader, (GLRuint))                                                                             \
  X(GLRuint, glCreateProgram, (void))                                                                            \
  X(void, glAttachShader, (GLRuint, GLRuint))                                                                    \
  X(void, glLinkProgram, (GLRuint))                                                                              \
  X(void, glGetProgramiv, (GLRuint, GLRenum, GLRint *))                                                          \
  X(void, glGetProgramInfoLog, (GLRuint, GLRsizei, GLRsizei *, GLRchar *))                                       \
  X(void, glDeleteProgram, (GLRuint))                                                                            \
  X(void, glUseProgram, (GLRuint))                                                                               \
  X(GLRint, glGetUniformLocation, (GLRuint, const GLRchar *))                                                    \
  X(void, glUniform1i, (GLRint, GLRint))                                                                         \
  X(void, glUniform4fv, (GLRint, GLRsizei, const GLRfloat *))                                                    \
  X(void, glGenBuffers, (GLRsizei, GLRuint *))                                                                   \
  X(void, glDeleteBuffers, (GLRsizei, const GLRuint *))                                                          \
  X(void, glBindBuffer, (GLRenum, GLRuint))                                                                      \
  X(void, glBufferData, (GLRenum, GLRsizeiptr, const void *, GLRenum))                                           \
  X(void, glGenVertexArrays, (GLRsizei, GLRuint *))                                                              \
  X(void, glDeleteVertexArrays, (GLRsizei, const GLRuint *))                                                     \
  X(void, glBindVertexArray, (GLRuint))                                                                          \
  X(void, glEnableVertexAttribArray, (GLRuint))                                                                  \
  X(void, glVertexAttribPointer, (GLRuint, GLRint, GLRenum, GLRboolean, GLRsizei, const void *))                 \
  X(void, glDrawElements, (GLRenum, GLRsizei, GLRenum, const void *))                                            \
  X(void, glDrawArrays, (GLRenum, GLRint, GLRsizei))                                                             \
  X(void, glActiveTexture, (GLRenum))                                                                            \
  X(void, glGenSamplers, (GLRsizei, GLRuint *))                                                                  \
  X(void, glDeleteSamplers, (GLRsizei, const GLRuint *))                                                         \
  X(void, glBindSampler, (GLRuint, GLRuint))                                                                     \
  X(void, glSamplerParameteri, (GLRuint, GLRenum, GLRint))                                                       \
  X(void, glSamplerParameterf, (GLRuint, GLRenum, GLRfloat))                                                     \
  X(void, glBlendFuncSeparate, (GLRenum, GLRenum, GLRenum, GLRenum))                                             \
  X(void, glBlendEquationSeparate, (GLRenum, GLRenum))                                                           \
  X(void, glBlendColor, (GLRfloat, GLRfloat, GLRfloat, GLRfloat))                                                \
  X(void, glDepthFunc, (GLRenum))                                                                                \
  X(void, glDepthMask, (GLRboolean))                                                                             \
  X(void, glColorMask, (GLRboolean, GLRboolean, GLRboolean, GLRboolean))                                         \
  X(void, glCullFace, (GLRenum))                                                                                 \
  X(void, glFrontFace, (GLRenum))                                                                                \
  X(void, glPixelStorei, (GLRenum, GLRint))                                                                      \
  X(void, glGenRenderbuffers, (GLRsizei, GLRuint *))                                                             \
  X(void, glDeleteRenderbuffers, (GLRsizei, const GLRuint *))                                                    \
  X(void, glBindRenderbuffer, (GLRenum, GLRuint))                                                                \
  X(void, glRenderbufferStorage, (GLRenum, GLRenum, GLRsizei, GLRsizei))                                         \
  X(void, glFramebufferRenderbuffer, (GLRenum, GLRenum, GLRenum, GLRuint))                                       \
  X(void, glBlitFramebuffer, (GLRint, GLRint, GLRint, GLRint, GLRint, GLRint, GLRint, GLRint, GLRuint, GLRenum)) \
  X(void, glTexParameterf, (GLRenum, GLRenum, GLRfloat))

/* the few constants used (ES 3.0 / GL 3.3 values) */
#define GLR_VENDOR                   0x1F00
#define GLR_RENDERER                 0x1F01
#define GLR_VERSION                  0x1F02
#define GLR_NUM_EXTENSIONS           0x821D
#define GLR_EXTENSIONS               0x1F03
#define GLR_MAX_TEXTURE_SIZE         0x0D33
#define GLR_MAX_TEXTURE_IMAGE_UNITS  0x8872
#define GLR_MAX_VERTEX_TEXTURE_UNITS 0x8B4C
#define GLR_MAX_DRAW_BUFFERS         0x8824
#define GLR_MAX_COLOR_ATTACHMENTS    0x8CDF
#define GLR_MAX_VERTEX_UNIFORM_VEC   0x8DFB
#define GLR_MAX_FRAGMENT_UNIFORM_VEC 0x8DFD
#define GLR_MAX_VARYING_VECTORS      0x8DFC
#define GLR_FRAMEBUFFER              0x8D40
#define GLR_FRAMEBUFFER_BINDING      0x8CA6
#define GLR_FRAMEBUFFER_COMPLETE     0x8CD5
#define GLR_COLOR_ATTACHMENT0        0x8CE0
#define GLR_TEXTURE_2D               0x0DE1
#define GLR_TEXTURE_BINDING_2D       0x8069
#define GLR_TEXTURE_MIN_FILTER       0x2801
#define GLR_TEXTURE_MAG_FILTER       0x2800
#define GLR_NEAREST                  0x2600
#define GLR_COLOR_BUFFER_BIT         0x4000
#define GLR_SCISSOR_TEST             0x0C11
#define GLR_RGBA                     0x1908
#define GLR_RED                      0x1903
#define GLR_UNSIGNED_BYTE            0x1401
#define GLR_HALF_FLOAT               0x140B
#define GLR_FLOAT                    0x1406
#define GLR_RGBA8                    0x8058
#define GLR_RGBA16F                  0x881A
#define GLR_RGBA32F                  0x8814
#define GLR_R16F                     0x822D
#define GLR_R32F                     0x822E
#define GLR_LINK_STATUS              0x8B82
#define GLR_COMPILE_STATUS           0x8B81
#define GLR_INFO_LOG_LENGTH          0x8B84
#define GLR_VERTEX_SHADER            0x8B31
#define GLR_FRAGMENT_SHADER          0x8B30
#define GLR_ARRAY_BUFFER             0x8892
#define GLR_ELEMENT_ARRAY_BUFFER     0x8893
#define GLR_STATIC_DRAW              0x88E4
#define GLR_TRIANGLES                0x0004
#define GLR_TRIANGLE_STRIP           0x0005
#define GLR_UNSIGNED_SHORT           0x1403
#define GLR_UNSIGNED_INT             0x1405
#define GLR_TEXTURE0                 0x84C0
#define GLR_TEXTURE_WRAP_S           0x2802
#define GLR_TEXTURE_WRAP_T           0x2803
#define GLR_TEXTURE_MAX_LEVEL        0x813D
#define GLR_TEXTURE_MAX_ANISOTROPY   0x84FE
#define GLR_LINEAR                   0x2601
#define GLR_NEAREST_MIPMAP_NEAREST   0x2700
#define GLR_LINEAR_MIPMAP_NEAREST    0x2701
#define GLR_LINEAR_MIPMAP_LINEAR     0x2703
#define GLR_REPEAT                   0x2901
#define GLR_CLAMP_TO_EDGE            0x812F
#define GLR_MIRRORED_REPEAT          0x8370
#define GLR_BLEND                    0x0BE2
#define GLR_CULL_FACE                0x0B44
#define GLR_DEPTH_TEST               0x0B71
#define GLR_DEPTH_BUFFER_BIT         0x0100
#define GLR_FRONT                    0x0404
#define GLR_BACK                     0x0405
#define GLR_CW                       0x0900
#define GLR_CCW                      0x0901
#define GLR_NEVER                    0x0200
#define GLR_LESS                     0x0201
#define GLR_EQUAL                    0x0202
#define GLR_LEQUAL                   0x0203
#define GLR_GREATER                  0x0204
#define GLR_NOTEQUAL                 0x0205
#define GLR_GEQUAL                   0x0206
#define GLR_ALWAYS                   0x0207
#define GLR_ZERO                     0
#define GLR_ONE                      1
#define GLR_SRC_COLOR                0x0300
#define GLR_ONE_MINUS_SRC_COLOR      0x0301
#define GLR_SRC_ALPHA                0x0302
#define GLR_ONE_MINUS_SRC_ALPHA      0x0303
#define GLR_DST_ALPHA                0x0304
#define GLR_ONE_MINUS_DST_ALPHA      0x0305
#define GLR_DST_COLOR                0x0306
#define GLR_ONE_MINUS_DST_COLOR      0x0307
#define GLR_SRC_ALPHA_SATURATE       0x0308
#define GLR_CONSTANT_COLOR           0x8001
#define GLR_ONE_MINUS_CONSTANT_COLOR 0x8002
#define GLR_FUNC_ADD                 0x8006
#define GLR_MIN                      0x8007
#define GLR_MAX                      0x8008
#define GLR_FUNC_SUBTRACT            0x800A
#define GLR_FUNC_REVERSE_SUBTRACT    0x800B
#define GLR_DEPTH_COMPONENT24        0x81A6
#define GLR_DEPTH_ATTACHMENT         0x8D00
#define GLR_RENDERBUFFER             0x8D41
#define GLR_READ_FRAMEBUFFER         0x8CA8
#define GLR_DRAW_FRAMEBUFFER         0x8CA9
#define GLR_UNPACK_ALIGNMENT         0x0CF5

/* The function table the layers above (draw.h) call through: copies of the pointers glr_create loaded. */
typedef struct glr_funcs {
#define GLR_MEMBER(ret, fn, args) ret(*fn) args;
  GLR_GL_FUNCTIONS(GLR_MEMBER)
#undef GLR_MEMBER
} glr_funcs;
GLR_API void glr_get_funcs(const glr *r, glr_funcs *out);

/* Compiles and links a program from GLSL ES 3.00 sources (on desktop core the version line becomes "#version 330 core"). Returns the program, or 0
   with the compiler's or linker's log in `log` (when given). The shaders are deleted after linking. */
GLR_API GLRuint glr_program_create(glr *r, const char *vs, const char *fs, char *log, size_t log_size);

#ifdef __cplusplus
}
#endif

#ifdef GLR_IMPLEMENTATION

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef GLR_MALLOC
#define GLR_MALLOC(n) malloc(n)
#define GLR_FREE(p)   free(p)
#endif

struct glr {
#define GLR_MEMBER(ret, fn, args) ret(*fn) args;
  GLR_GL_FUNCTIONS(GLR_MEMBER)
#undef GLR_MEMBER
  glr_caps caps;
  int win_w, win_h;
  char error[256];
};

static void glr__set_error(glr *r, const char *fmt, const char *a)
{
  if (r) snprintf(r->error, sizeof r->error, fmt, a);
}

GLR_API const char *glr_last_error(const glr *r) { return r ? r->error : ""; }
GLR_API const glr_caps *glr_get_caps(const glr *r) { return r ? &r->caps : NULL; }

GLR_API int glr_parse_version(const char *text, int *is_es, int *major, int *minor)
{
  if (!text) return 0;
  int es = strstr(text, "OpenGL ES") != NULL;
  const char *p = text;
  if (es) {
    p = strstr(text, "OpenGL ES");
    p += 9;
    if (*p == '-') { /* "OpenGL ES-CM 1.1" (ES 1): not what we need, but still a version */
      while (*p && *p != ' ') p++;
    }
  }
  while (*p && (*p < '0' || *p > '9')) p++;
  if (!*p) return 0;
  const int a = atoi(p);
  while (*p >= '0' && *p <= '9') p++;
  if (*p != '.') return 0;
  p++;
  if (*p < '0' || *p > '9') return 0;
  *is_es = es;
  *major = a;
  *minor = atoi(p);
  return 1;
}

static void glr__copy(char *dst, size_t n, const unsigned char *src)
{
  if (!src) {
    dst[0] = 0;
    return;
  }
  snprintf(dst, n, "%s", (const char *)src);
}

/* the extension list as a name search that does not depend on a "GL_" prefix (WebGL and Emscripten differ) */
static int glr__has(const glr *r, const char *name)
{
  GLRint n = 0;
  r->glGetIntegerv(GLR_NUM_EXTENSIONS, &n);
  const size_t len = strlen(name);
  for (GLRint i = 0; i < n; i++) {
    const char *e = (const char *)r->glGetStringi(GLR_EXTENSIONS, (GLRuint)i);
    if (!e) continue;
    if (!strncmp(e, "GL_", 3)) e += 3;
    if (!strncmp(e, name, len) && !e[len]) return 1;
  }
  return 0;
}

/* creates a 4x4 texture of the format and asks whether a framebuffer with it as the colour attachment is complete */
static int glr__render_target_ok(glr *r, GLRint internal_format, GLRenum format, GLRenum type)
{
  GLRuint tex = 0, fbo = 0;
  GLRint old_fbo = 0, old_tex = 0;
  int ok = 0;
  r->glGetIntegerv(GLR_FRAMEBUFFER_BINDING, &old_fbo);
  r->glGetIntegerv(GLR_TEXTURE_BINDING_2D, &old_tex);
  r->glGenTextures(1, &tex);
  r->glBindTexture(GLR_TEXTURE_2D, tex);
  r->glTexParameteri(GLR_TEXTURE_2D, GLR_TEXTURE_MIN_FILTER, GLR_NEAREST);
  r->glTexParameteri(GLR_TEXTURE_2D, GLR_TEXTURE_MAG_FILTER, GLR_NEAREST);
  r->glTexImage2D(GLR_TEXTURE_2D, 0, internal_format, 4, 4, 0, format, type, NULL);
  r->glGenFramebuffers(1, &fbo);
  r->glBindFramebuffer(GLR_FRAMEBUFFER, fbo);
  r->glFramebufferTexture2D(GLR_FRAMEBUFFER, GLR_COLOR_ATTACHMENT0, GLR_TEXTURE_2D, tex, 0);
  ok = r->glCheckFramebufferStatus(GLR_FRAMEBUFFER) == GLR_FRAMEBUFFER_COMPLETE && r->glGetError() == 0;
  r->glBindFramebuffer(GLR_FRAMEBUFFER, (GLRuint)old_fbo);
  r->glBindTexture(GLR_TEXTURE_2D, (GLRuint)old_tex);
  r->glDeleteFramebuffers(1, &fbo);
  r->glDeleteTextures(1, &tex);
  while (r->glGetError() != 0) {}
  return ok;
}

GLR_API unsigned int glr_poll_error(glr *r)
{
  unsigned int first = 0;
  if (!r) return 0;
  for (int i = 0; i < 16; i++) {
    const unsigned int e = r->glGetError();
    if (!e) break;
    if (!first) first = e;
  }
  return first;
}

GLR_API glr *glr_create(glr_loader_fn load, const glr_options *options, glr_result *res)
{
  glr_result dummy;
  if (!res) res = &dummy;
  char *err = options ? options->error : NULL;
  const size_t err_n = options ? options->error_size : 0;
#define GLR_FAIL(code, ...)                              \
  do {                                                   \
    if (err && err_n) snprintf(err, err_n, __VA_ARGS__); \
    *res = (code);                                       \
    GLR_FREE(r);                                         \
    return NULL;                                         \
  } while (0)
  glr *r = (glr *)GLR_MALLOC(sizeof *r);
  if (!load) {
    *res = GLR_ERR_ARGUMENT;
    GLR_FREE(r);
    return NULL;
  }
  if (!r) {
    *res = GLR_ERR_OUT_OF_MEMORY;
    return NULL;
  }
  memset(r, 0, sizeof *r);
#define GLR_LOAD(ret, fn, args)                                                        \
  {                                                                                    \
    void *p_ = load(#fn);                                                              \
    if (!p_) GLR_FAIL(GLR_ERR_LOADER, "the OpenGL function %s is not available", #fn); \
    memcpy(&r->fn, &p_, sizeof p_);                                                    \
  }
  GLR_GL_FUNCTIONS(GLR_LOAD)
#undef GLR_LOAD
  glr_caps *c = &r->caps;
  glr__copy(c->vendor, sizeof c->vendor, r->glGetString(GLR_VENDOR));
  glr__copy(c->renderer, sizeof c->renderer, r->glGetString(GLR_RENDERER));
  glr__copy(c->version, sizeof c->version, r->glGetString(GLR_VERSION));
  if (!glr_parse_version(c->version, &c->is_es, &c->major, &c->minor)) GLR_FAIL(GLR_ERR_VERSION, "cannot read the OpenGL version \"%s\"", c->version);
  if (c->is_es ? c->major < 3 : (c->major < 3 || (c->major == 3 && c->minor < 3)))
    GLR_FAIL(GLR_ERR_VERSION, "OpenGL ES 3.0 or OpenGL 3.3 is required, the driver offers \"%s\"", c->version);
  r->glGetIntegerv(GLR_MAX_TEXTURE_SIZE, &c->max_texture_size);
  r->glGetIntegerv(GLR_MAX_TEXTURE_IMAGE_UNITS, &c->max_texture_units);
  r->glGetIntegerv(GLR_MAX_VERTEX_TEXTURE_UNITS, &c->max_vertex_texture_units);
  r->glGetIntegerv(GLR_MAX_DRAW_BUFFERS, &c->max_draw_buffers);
  r->glGetIntegerv(GLR_MAX_COLOR_ATTACHMENTS, &c->max_color_attachments);
  r->glGetIntegerv(GLR_MAX_VERTEX_UNIFORM_VEC, &c->max_vertex_uniform_vectors);
  r->glGetIntegerv(GLR_MAX_FRAGMENT_UNIFORM_VEC, &c->max_fragment_uniform_vectors);
  r->glGetIntegerv(GLR_MAX_VARYING_VECTORS, &c->max_varying_vectors);
  c->ext_color_buffer_float = glr__has(r, "EXT_color_buffer_float");
  c->ext_color_buffer_half_float = glr__has(r, "EXT_color_buffer_half_float");
  c->ext_texture_float_linear = glr__has(r, "OES_texture_float_linear");
  c->ext_parallel_shader_compile = glr__has(r, "KHR_parallel_shader_compile");
  c->ext_disjoint_timer_query = glr__has(r, "EXT_disjoint_timer_query_webgl2") || glr__has(r, "EXT_disjoint_timer_query");
  c->ext_anisotropic = glr__has(r, "EXT_texture_filter_anisotropic");
  if (!c->is_es) { /* desktop core: floating-point targets and filtering are core features */
    c->ext_color_buffer_float = 1;
    c->ext_texture_float_linear = 1;
  }
  while (r->glGetError() != 0) {}
  c->rt_rgba8 = glr__render_target_ok(r, (GLRint)GLR_RGBA8, GLR_RGBA, GLR_UNSIGNED_BYTE);
  c->rt_rgba16f = glr__render_target_ok(r, (GLRint)GLR_RGBA16F, GLR_RGBA, GLR_HALF_FLOAT);
  c->rt_rgba32f = glr__render_target_ok(r, (GLRint)GLR_RGBA32F, GLR_RGBA, GLR_FLOAT);
  c->rt_r16f = glr__render_target_ok(r, (GLRint)GLR_R16F, GLR_RED, GLR_HALF_FLOAT);
  c->rt_r32f = glr__render_target_ok(r, (GLRint)GLR_R32F, GLR_RED, GLR_FLOAT);
  c->float_linear = c->ext_texture_float_linear;
  *res = GLR_OK;
  return r;
#undef GLR_FAIL
}

GLR_API void glr_destroy(glr *r) { GLR_FREE(r); }

/* appends a formatted line to the report; the text is cut at the end of the buffer, never beyond it */
static void glr__append(char *buf, size_t size, size_t *used, const char *fmt, ...)
{
  va_list ap;
  int n;
  if (!size || *used + 1 >= size) return;
  va_start(ap, fmt);
  n = vsnprintf(buf + *used, size - *used, fmt, ap);
  va_end(ap);
  if (n > 0) *used += (size_t)n < size - *used ? (size_t)n : size - *used - 1;
}

GLR_API int glr_requirements(const glr_caps *c, char *report, size_t report_size)
{
  int unmet = 0;
  size_t used = 0;
  if (report_size) report[0] = 0;
#define GLR_LINE(...) glr__append(report, report_size, &used, __VA_ARGS__)
  if (!c) return 1;
  /* requirements: what the original needs and has no fallback for */
  if (c->is_es ? c->major < 3 : (c->major < 3 || (c->major == 3 && c->minor < 3))) {
    unmet++;
    GLR_LINE("required: OpenGL ES 3.0 or OpenGL 3.3 core (have %s)\n", c->version);
  }
  if (!c->rt_rgba8) {
    unmet++;
    GLR_LINE("required: rendering to RGBA8 textures\n");
  }
  if (!c->rt_rgba16f) {
    unmet++;
    GLR_LINE("required: rendering to RGBA16F textures (the Z/normal pass; EXT_color_buffer_float)\n");
  }
  if (c->max_vertex_texture_units < 1) {
    unmet++;
    GLR_LINE("required: texture fetch in the vertex shader (the displaced grids; have %d units)\n", c->max_vertex_texture_units);
  }
  if (c->max_texture_units < 8) {
    unmet++;
    GLR_LINE("required: at least 8 texture units in the fragment shader (have %d)\n", c->max_texture_units);
  }
  /* optional: the port has a fallback */
  if (!c->rt_rgba32f) GLR_LINE("warning: no RGBA32F render target: the depth blur of the depth-of-field effect uses RGBA16F\n");
  if (!c->rt_r16f) GLR_LINE("warning: no R16F render target: single-channel effect masks use RGBA16F\n");
  if (!c->float_linear) GLR_LINE("warning: no linear filtering of 32-bit float textures (OES_texture_float_linear): manual filtering\n");
  if (!c->ext_parallel_shader_compile) GLR_LINE("warning: no KHR_parallel_shader_compile: shaders compile on the calling thread\n");
#undef GLR_LINE
  return unmet;
}

GLR_API size_t glr_format_caps(const glr_caps *c, char *out, size_t out_size)
{
  const int n = snprintf(out, out_size,
                         "vendor:    %s\nrenderer:  %s\nversion:   %s (%s %d.%d)\n"
                         "limits:    texture %d, fragment units %d, vertex units %d, draw buffers %d, colour attachments %d,\n"
                         "           vertex uniforms %d, fragment uniforms %d, varyings %d\n"
                         "render targets: RGBA8 %s, RGBA16F %s, RGBA32F %s, R16F %s, R32F %s\n"
                         "extensions: color_buffer_float %s, color_buffer_half_float %s, texture_float_linear %s,\n"
                         "            parallel_shader_compile %s, disjoint_timer_query %s, anisotropic %s\n",
                         c->vendor, c->renderer, c->version, c->is_es ? "ES" : "core", c->major, c->minor, c->max_texture_size, c->max_texture_units,
                         c->max_vertex_texture_units, c->max_draw_buffers, c->max_color_attachments, c->max_vertex_uniform_vectors,
                         c->max_fragment_uniform_vectors, c->max_varying_vectors, c->rt_rgba8 ? "yes" : "no", c->rt_rgba16f ? "yes" : "no",
                         c->rt_rgba32f ? "yes" : "no", c->rt_r16f ? "yes" : "no", c->rt_r32f ? "yes" : "no", c->ext_color_buffer_float ? "yes" : "no",
                         c->ext_color_buffer_half_float ? "yes" : "no", c->ext_texture_float_linear ? "yes" : "no",
                         c->ext_parallel_shader_compile ? "yes" : "no", c->ext_disjoint_timer_query ? "yes" : "no", c->ext_anisotropic ? "yes" : "no");
  return n < 0 ? 0 : (size_t)n;
}

GLR_API void glr_get_funcs(const glr *r, glr_funcs *out)
{
  memset(out, 0, sizeof *out);
  if (!r) return;
#define GLR_COPY(ret, fn, args) out->fn = r->fn;
  GLR_GL_FUNCTIONS(GLR_COPY)
#undef GLR_COPY
}

/* the sources as the driver wants them: "#version 300 es" stays on ES, becomes "#version 330 core" on desktop core */
static char *glr__adapt_version(const glr *r, const char *src)
{
  static const char es[] = "#version 300 es";
  const size_t n = strlen(src);
  if (r->caps.is_es || strncmp(src, es, sizeof es - 1) != 0) {
    char *c = (char *)GLR_MALLOC(n + 1);
    if (c) memcpy(c, src, n + 1);
    return c;
  }
  static const char core[] = "#version 330 core";
  char *c = (char *)GLR_MALLOC(n + sizeof core);
  if (!c) return NULL;
  memcpy(c, core, sizeof core - 1);
  memcpy(c + sizeof core - 1, src + sizeof es - 1, n - (sizeof es - 1) + 1);
  return c;
}

static GLRuint glr__compile(glr *r, GLRenum type, const char *src, char *log, size_t log_size, const char *what)
{
  char *text = glr__adapt_version(r, src);
  if (!text) {
    if (log && log_size) snprintf(log, log_size, "out of memory");
    return 0;
  }
  const GLRuint sh = r->glCreateShader(type);
  const GLRchar *list[1] = { text };
  r->glShaderSource(sh, 1, list, NULL);
  r->glCompileShader(sh);
  GLRint ok = 0;
  r->glGetShaderiv(sh, GLR_COMPILE_STATUS, &ok);
  GLR_FREE(text);
  if (!ok) {
    if (log && log_size) {
      const int k = snprintf(log, log_size, "%s: ", what);
      GLRsizei got = 0;
      if (k > 0 && (size_t)k < log_size) r->glGetShaderInfoLog(sh, (GLRsizei)(log_size - (size_t)k), &got, log + k);
    }
    r->glDeleteShader(sh);
    return 0;
  }
  return sh;
}

GLR_API GLRuint glr_program_create(glr *r, const char *vs, const char *fs, char *log, size_t log_size)
{
  if (log && log_size) log[0] = 0;
  if (!r || !vs || !fs) return 0;
  const GLRuint v = glr__compile(r, GLR_VERTEX_SHADER, vs, log, log_size, "vertex shader");
  if (!v) return 0;
  const GLRuint f = glr__compile(r, GLR_FRAGMENT_SHADER, fs, log, log_size, "pixel shader");
  if (!f) {
    r->glDeleteShader(v);
    return 0;
  }
  const GLRuint p = r->glCreateProgram();
  r->glAttachShader(p, v);
  r->glAttachShader(p, f);
  r->glLinkProgram(p);
  r->glDeleteShader(v);
  r->glDeleteShader(f);
  GLRint ok = 0;
  r->glGetProgramiv(p, GLR_LINK_STATUS, &ok);
  if (!ok) {
    if (log && log_size) {
      const int k = snprintf(log, log_size, "link: ");
      GLRsizei got = 0;
      if (k > 0 && (size_t)k < log_size) r->glGetProgramInfoLog(p, (GLRsizei)(log_size - (size_t)k), &got, log + k);
    }
    r->glDeleteProgram(p);
    return 0;
  }
  return p;
}

GLR_API void glr_set_window(glr *r, int width, int height)
{
  r->win_w = width < 1 ? 1 : width;
  r->win_h = height < 1 ? 1 : height;
  r->glViewport(0, 0, r->win_w, r->win_h);
}

GLR_API void glr_clear_window(glr *r, float red, float green, float blue, float alpha)
{
  r->glDisable(GLR_SCISSOR_TEST);
  r->glClearColor(red, green, blue, alpha);
  r->glClear(GLR_COLOR_BUFFER_BIT);
}

GLR_API void glr_clear_rect(glr *r, int x0, int y0, int x1, int y1, float red, float green, float blue, float alpha)
{
  if (x1 <= x0 || y1 <= y0) return;
  r->glEnable(GLR_SCISSOR_TEST);
  r->glScissor(x0, r->win_h - y1, x1 - x0, y1 - y0);
  r->glClearColor(red, green, blue, alpha);
  r->glClear(GLR_COLOR_BUFFER_BIT);
  r->glDisable(GLR_SCISSOR_TEST);
}

GLR_API glr_result glr_read_pixel(glr *r, int x, int y, unsigned char rgba[4])
{
  if (!r || !rgba || x < 0 || y < 0 || x >= r->win_w || y >= r->win_h) return GLR_ERR_ARGUMENT;
  r->glReadPixels(x, r->win_h - 1 - y, 1, 1, GLR_RGBA, GLR_UNSIGNED_BYTE, rgba);
  if (glr_poll_error(r)) {
    glr__set_error(r, "%s", "glReadPixels failed");
    return GLR_ERR_GL;
  }
  return GLR_OK;
}

GLR_API glr_result glr_read_rect(glr *r, int x, int y, int width, int height, unsigned char *out)
{
  if (!r || !out || width < 1 || height < 1 || x < 0 || y < 0 || x + width > r->win_w || y + height > r->win_h) return GLR_ERR_ARGUMENT;
  r->glReadPixels(x, r->win_h - y - height, width, height, GLR_RGBA, GLR_UNSIGNED_BYTE, out);
  if (glr_poll_error(r)) {
    glr__set_error(r, "%s", "glReadPixels failed");
    return GLR_ERR_GL;
  }
  for (int a = 0, b = height - 1; a < b; a++, b--) { /* GL's rows run bottom up */
    unsigned char *ra = out + (size_t)a * (size_t)width * 4, *rb = out + (size_t)b * (size_t)width * 4;
    for (size_t i = 0; i < (size_t)width * 4; i++) {
      const unsigned char t = ra[i];
      ra[i] = rb[i];
      rb[i] = t;
    }
  }
  return GLR_OK;
}

#endif /* GLR_IMPLEMENTATION */
#endif /* GLR_H_INCLUDED */
