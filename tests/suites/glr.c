/* glr.h against a mock driver: version parsing, the loader, the capability probe (render targets are asked of the driver by creating
 * them, bindings are restored, nothing leaks), the requirement judgement, and the coordinate conversions of the drawing calls (the
 * player works top-left, GL bottom-left). The real driver is exercised by the player_cli_gl suite. */

#define GLR_IMPLEMENTATION
#include <cube/render/glr.h>

#include <stdio.h>
#include <string.h>

#include "support/suite.h"

/* ---- the mock ---- */
#define MAX_OBJ 64

static struct mock {
  const char *vendor, *renderer, *version;
  const char *exts[8];
  int n_ext;
  int supports[5]; /* RGBA8, RGBA16F, RGBA32F, R16F, R32F */
  GLRuint next_id, bound_fbo, bound_tex;
  int live_tex, live_fbo;
  GLRint tex_format[MAX_OBJ];
  GLRuint fbo_tex[MAX_OBJ];
  int viewport[4], scissor[4], scissor_on, cleared;
  float clear_colour[4];
  GLRint read_y, read_h;
  unsigned int error;
} M;

static int format_index(GLRint f)
{
  switch ((unsigned)f) {
  case GLR_RGBA8: return 0;
  case GLR_RGBA16F: return 1;
  case GLR_RGBA32F: return 2;
  case GLR_R16F: return 3;
  case GLR_R32F: return 4;
  }
  return -1;
}

static const unsigned char *m_glGetString(GLRenum n)
{ return (const unsigned char *)(n == GLR_VENDOR ? M.vendor : n == GLR_RENDERER ? M.renderer : n == GLR_VERSION ? M.version : NULL); }
static const unsigned char *m_glGetStringi(GLRenum n, GLRuint i) { return n == GLR_EXTENSIONS && (int)i < M.n_ext ? (const unsigned char *)M.exts[i] : NULL; }
static void m_glGetIntegerv(GLRenum n, GLRint *v)
{
  switch (n) {
  case GLR_NUM_EXTENSIONS: *v = M.n_ext; break;
  case GLR_FRAMEBUFFER_BINDING: *v = (GLRint)M.bound_fbo; break;
  case GLR_TEXTURE_BINDING_2D: *v = (GLRint)M.bound_tex; break;
  case GLR_MAX_TEXTURE_SIZE: *v = 16384; break;
  case GLR_MAX_TEXTURE_IMAGE_UNITS: *v = 16; break;
  case GLR_MAX_VERTEX_TEXTURE_UNITS: *v = 16; break;
  case GLR_MAX_DRAW_BUFFERS: *v = 8; break;
  case GLR_MAX_COLOR_ATTACHMENTS: *v = 8; break;
  case GLR_MAX_VERTEX_UNIFORM_VEC: *v = 1024; break;
  case GLR_MAX_FRAGMENT_UNIFORM_VEC: *v = 1024; break;
  case GLR_MAX_VARYING_VECTORS: *v = 15; break;
  default: *v = 0;
  }
}
static GLRenum m_glGetError(void)
{
  const unsigned e = M.error;
  M.error = 0;
  return e;
}
static void m_glClearColor(GLRfloat r, GLRfloat g, GLRfloat b, GLRfloat a)
{ M.clear_colour[0] = r, M.clear_colour[1] = g, M.clear_colour[2] = b, M.clear_colour[3] = a; }
static void m_glClear(GLRuint mask)
{
  if (mask & GLR_COLOR_BUFFER_BIT) M.cleared++;
}
static void m_glViewport(GLRint x, GLRint y, GLRsizei w, GLRsizei h) { M.viewport[0] = x, M.viewport[1] = y, M.viewport[2] = w, M.viewport[3] = h; }
static void m_glScissor(GLRint x, GLRint y, GLRsizei w, GLRsizei h) { M.scissor[0] = x, M.scissor[1] = y, M.scissor[2] = w, M.scissor[3] = h; }
static void m_glEnable(GLRenum c)
{
  if (c == GLR_SCISSOR_TEST) M.scissor_on = 1;
}
static void m_glDisable(GLRenum c)
{
  if (c == GLR_SCISSOR_TEST) M.scissor_on = 0;
}
static void m_glReadPixels(GLRint x, GLRint y, GLRsizei w, GLRsizei h, GLRenum f, GLRenum t, void *p)
{
  (void)x, (void)f, (void)t;
  unsigned char *d = (unsigned char *)p;
  M.read_y = y;
  M.read_h = h;
  for (GLRint j = 0; j < h; j++) /* GL order: row j is window row y+j counted from the bottom; its bytes say which */
    for (GLRint i = 0; i < w * 4; i++) d[(size_t)j * (size_t)w * 4 + (size_t)i] = (unsigned char)(10 * (y + j));
}
static void m_glGenTextures(GLRsizei n, GLRuint *ids)
{
  for (GLRsizei i = 0; i < n; i++) ids[i] = ++M.next_id % MAX_OBJ, M.live_tex++;
}
static void m_glDeleteTextures(GLRsizei n, const GLRuint *ids)
{
  (void)ids;
  M.live_tex -= n;
}
static void m_glBindTexture(GLRenum t, GLRuint id)
{
  (void)t;
  M.bound_tex = id;
}
static void m_glTexImage2D(GLRenum t, GLRint l, GLRint internal, GLRsizei w, GLRsizei h, GLRint b, GLRenum f, GLRenum ty, const void *p)
{
  (void)t, (void)l, (void)w, (void)h, (void)b, (void)f, (void)ty, (void)p;
  M.tex_format[M.bound_tex] = internal;
}
static void m_glTexParameteri(GLRenum t, GLRenum n, GLRint v) { (void)t, (void)n, (void)v; }
static void m_glGenFramebuffers(GLRsizei n, GLRuint *ids)
{
  for (GLRsizei i = 0; i < n; i++) ids[i] = ++M.next_id % MAX_OBJ, M.live_fbo++;
}
static void m_glDeleteFramebuffers(GLRsizei n, const GLRuint *ids)
{
  (void)ids;
  M.live_fbo -= n;
}
static void m_glBindFramebuffer(GLRenum t, GLRuint id)
{
  (void)t;
  M.bound_fbo = id;
}
static void m_glFramebufferTexture2D(GLRenum t, GLRenum a, GLRenum tt, GLRuint tex, GLRint l)
{
  (void)t, (void)a, (void)tt, (void)l;
  M.fbo_tex[M.bound_fbo] = tex;
}
static GLRenum m_glCheckFramebufferStatus(GLRenum t)
{
  (void)t;
  const int i = format_index(M.tex_format[M.fbo_tex[M.bound_fbo]]);
  return i >= 0 && M.supports[i] ? GLR_FRAMEBUFFER_COMPLETE : 0x8CD6u;
}

/* the functions of the drawer (draw.h): the mock never draws, a loader that finds them is all the capability probe needs */
static GLRuint m_glCreateShader(GLRenum t)
{
  (void)t;
  return 1;
}
static void m_glShaderSource(GLRuint s, GLRsizei n, const GLRchar *const *src, const GLRint *len) { (void)s, (void)n, (void)src, (void)len; }
static void m_glCompileShader(GLRuint s) { (void)s; }
static void m_glGetShaderiv(GLRuint s, GLRenum p, GLRint *v)
{
  (void)s, (void)p;
  *v = 1;
}
static void m_glGetShaderInfoLog(GLRuint s, GLRsizei n, GLRsizei *l, GLRchar *b)
{
  (void)s, (void)n;
  if (l) *l = 0;
  if (b) b[0] = 0;
}
static void m_glDeleteShader(GLRuint s) { (void)s; }
static GLRuint m_glCreateProgram(void) { return 1; }
static void m_glAttachShader(GLRuint p, GLRuint s) { (void)p, (void)s; }
static void m_glLinkProgram(GLRuint p) { (void)p; }
static void m_glGetProgramiv(GLRuint p, GLRenum n, GLRint *v)
{
  (void)p, (void)n;
  *v = 1;
}
static void m_glGetProgramInfoLog(GLRuint p, GLRsizei n, GLRsizei *l, GLRchar *b)
{
  (void)p, (void)n;
  if (l) *l = 0;
  if (b) b[0] = 0;
}
static void m_glDeleteProgram(GLRuint p) { (void)p; }
static void m_glUseProgram(GLRuint p) { (void)p; }
static GLRint m_glGetUniformLocation(GLRuint p, const GLRchar *n)
{
  (void)p, (void)n;
  return 0;
}
static void m_glUniform1i(GLRint l, GLRint v) { (void)l, (void)v; }
static void m_glUniform4fv(GLRint l, GLRsizei n, const GLRfloat *v) { (void)l, (void)n, (void)v; }
static void m_glGenBuffers(GLRsizei n, GLRuint *ids)
{
  for (GLRsizei i = 0; i < n; i++) ids[i] = 1;
}
static void m_glDeleteBuffers(GLRsizei n, const GLRuint *ids) { (void)n, (void)ids; }
static void m_glBindBuffer(GLRenum t, GLRuint id) { (void)t, (void)id; }
static void m_glBufferData(GLRenum t, GLRsizeiptr n, const void *d, GLRenum u) { (void)t, (void)n, (void)d, (void)u; }
static void m_glGenVertexArrays(GLRsizei n, GLRuint *ids)
{
  for (GLRsizei i = 0; i < n; i++) ids[i] = 1;
}
static void m_glDeleteVertexArrays(GLRsizei n, const GLRuint *ids) { (void)n, (void)ids; }
static void m_glBindVertexArray(GLRuint id) { (void)id; }
static void m_glEnableVertexAttribArray(GLRuint i) { (void)i; }
static void m_glVertexAttribPointer(GLRuint i, GLRint n, GLRenum t, GLRboolean nm, GLRsizei s, const void *p)
{ (void)i, (void)n, (void)t, (void)nm, (void)s, (void)p; }
static void m_glDrawElements(GLRenum m, GLRsizei n, GLRenum t, const void *p) { (void)m, (void)n, (void)t, (void)p; }
static void m_glFinish(void) {}
static void m_glDrawArrays(GLRenum m, GLRint first, GLRsizei n) { (void)m, (void)first, (void)n; }
static void m_glActiveTexture(GLRenum t) { (void)t; }
static void m_glGenSamplers(GLRsizei n, GLRuint *ids)
{
  for (GLRsizei i = 0; i < n; i++) ids[i] = 1;
}
static void m_glDeleteSamplers(GLRsizei n, const GLRuint *ids) { (void)n, (void)ids; }
static void m_glBindSampler(GLRuint u, GLRuint s) { (void)u, (void)s; }
static void m_glSamplerParameteri(GLRuint s, GLRenum p, GLRint v) { (void)s, (void)p, (void)v; }
static void m_glSamplerParameterf(GLRuint s, GLRenum p, GLRfloat v) { (void)s, (void)p, (void)v; }
static void m_glBlendFuncSeparate(GLRenum a, GLRenum b, GLRenum c, GLRenum d) { (void)a, (void)b, (void)c, (void)d; }
static void m_glBlendEquationSeparate(GLRenum a, GLRenum b) { (void)a, (void)b; }
static void m_glBlendColor(GLRfloat a, GLRfloat b, GLRfloat c, GLRfloat d) { (void)a, (void)b, (void)c, (void)d; }
static void m_glDepthFunc(GLRenum f) { (void)f; }
static void m_glDepthMask(GLRboolean m) { (void)m; }
static void m_glColorMask(GLRboolean r, GLRboolean g, GLRboolean b, GLRboolean a) { (void)r, (void)g, (void)b, (void)a; }
static void m_glCullFace(GLRenum m) { (void)m; }
static void m_glFrontFace(GLRenum m) { (void)m; }
static void m_glPixelStorei(GLRenum p, GLRint v) { (void)p, (void)v; }
static void m_glGenRenderbuffers(GLRsizei n, GLRuint *ids)
{
  for (GLRsizei i = 0; i < n; i++) ids[i] = 1;
}
static void m_glDeleteRenderbuffers(GLRsizei n, const GLRuint *ids) { (void)n, (void)ids; }
static void m_glBindRenderbuffer(GLRenum t, GLRuint id) { (void)t, (void)id; }
static void m_glRenderbufferStorage(GLRenum t, GLRenum f, GLRsizei w, GLRsizei h) { (void)t, (void)f, (void)w, (void)h; }
static void m_glFramebufferRenderbuffer(GLRenum t, GLRenum a, GLRenum rt, GLRuint rb) { (void)t, (void)a, (void)rt, (void)rb; }
static void m_glBlitFramebuffer(GLRint a, GLRint b, GLRint c, GLRint d, GLRint e, GLRint f, GLRint g, GLRint h, GLRuint m, GLRenum fl)
{ (void)a, (void)b, (void)c, (void)d, (void)e, (void)f, (void)g, (void)h, (void)m, (void)fl; }
static void m_glTexParameterf(GLRenum t, GLRenum p, GLRfloat v) { (void)t, (void)p, (void)v; }

static const char *g_missing; /* the one function the loader refuses */

static void *loader(const char *name)
{
  if (g_missing && !strcmp(name, g_missing)) return NULL;
#define MOCK_FN(ret, fn, args) \
  if (!strcmp(name, #fn)) return (void *)m_##fn;
  GLR_GL_FUNCTIONS(MOCK_FN)
#undef MOCK_FN
  return NULL;
}

static void reset(const char *version, int all_formats)
{
  memset(&M, 0, sizeof M);
  M.vendor = "Mock Vendor";
  M.renderer = "Mock Renderer";
  M.version = version;
  for (int i = 0; i < 5; i++) M.supports[i] = all_formats;
  M.bound_fbo = 7;
  M.bound_tex = 9;
  g_missing = NULL;
}

static glr *create(glr_result *res, char *error, size_t n)
{
  glr_options o;
  o.error = error;
  o.error_size = n;
  if (n) error[0] = 0;
  return glr_create(loader, &o, res);
}

int suite_glr(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  int failures = 0;
  int es, major, minor;

  /* ---- version strings of the drivers we meet ---- */
  CHECK(glr_parse_version("OpenGL ES 3.0 Mesa 25.1.4", &es, &major, &minor) && es && major == 3 && minor == 0);
  CHECK(glr_parse_version("OpenGL ES 3.2 NVIDIA 570.133", &es, &major, &minor) && es && major == 3 && minor == 2);
  CHECK(glr_parse_version("OpenGL ES 3.0 (WebGL 2.0 (OpenGL ES 3.0 Chromium))", &es, &major, &minor) && es && major == 3 && minor == 0);
  CHECK(glr_parse_version("WebGL 2.0 (OpenGL ES 3.0 Chromium)", &es, &major, &minor) && es && major == 3 && minor == 0);
  CHECK(glr_parse_version("3.3.0 NVIDIA 570.133", &es, &major, &minor) && !es && major == 3 && minor == 3);
  CHECK(glr_parse_version("4.6 (Core Profile) Mesa 25.1.4", &es, &major, &minor) && !es && major == 4 && minor == 6);
  CHECK(glr_parse_version("OpenGL ES-CM 1.1", &es, &major, &minor) && es && major == 1 && minor == 1);
  CHECK(!glr_parse_version(NULL, &es, &major, &minor) && !glr_parse_version("", &es, &major, &minor) && !glr_parse_version("OpenGL ES", &es, &major, &minor) &&
        !glr_parse_version("OpenGL ES 3", &es, &major, &minor) && !glr_parse_version("abc", &es, &major, &minor) &&
        !glr_parse_version("3.", &es, &major, &minor));

  /* ---- create: everything supported (ES 3.0) ---- */
  char error[256];
  glr_result res;
  reset("OpenGL ES 3.0 Mock", 1);
  M.exts[0] = "GL_EXT_color_buffer_float"; /* prefixed, as Emscripten reports */
  M.exts[1] = "OES_texture_float_linear";  /* unprefixed, as WebGL reports */
  M.exts[2] = "KHR_parallel_shader_compile";
  M.n_ext = 3;
  glr *r = create(&res, error, sizeof error);
  CHECK(r != NULL && res == GLR_OK);
  if (r) {
    const glr_caps *c = glr_get_caps(r);
    CHECK(c->is_es && c->major == 3 && c->minor == 0);
    CHECK(!strcmp(c->vendor, "Mock Vendor") && !strcmp(c->renderer, "Mock Renderer"));
    CHECK(c->max_texture_size == 16384 && c->max_texture_units == 16 && c->max_vertex_texture_units == 16 && c->max_draw_buffers == 8);
    CHECK(c->ext_color_buffer_float && c->ext_texture_float_linear && c->ext_parallel_shader_compile && !c->ext_disjoint_timer_query && !c->ext_anisotropic);
    CHECK(c->rt_rgba8 && c->rt_rgba16f && c->rt_rgba32f && c->rt_r16f && c->rt_r32f && c->float_linear);
    /* the probe is invisible: nothing left over, the application's bindings are back, no error pending */
    CHECK(M.live_tex == 0 && M.live_fbo == 0 && M.bound_fbo == 7 && M.bound_tex == 9 && M.error == 0);
    char report[512];
    CHECK(glr_requirements(c, report, sizeof report) == 0 && report[0] == 0);
    char text[1024];
    CHECK(glr_format_caps(c, text, sizeof text) < sizeof text && strstr(text, "Mock Renderer") && strstr(text, "RGBA16F yes"));
    glr_destroy(r);
  }

  /* ---- an ES 3.0 driver without float render targets (no EXT_color_buffer_float): the RGBA16F requirement fails, RGBA8 stays ---- */
  reset("OpenGL ES 3.0 Mock", 0);
  M.supports[0] = 1;
  r = create(&res, error, sizeof error);
  CHECK(r != NULL);
  if (r) {
    const glr_caps *c = glr_get_caps(r);
    CHECK(c->rt_rgba8 && !c->rt_rgba16f && !c->rt_rgba32f && !c->ext_color_buffer_float && !c->float_linear);
    char report[1024];
    CHECK(glr_requirements(c, report, sizeof report) == 1 && strstr(report, "RGBA16F") && strstr(report, "required"));
    CHECK(strstr(report, "warning: no RGBA32F") && strstr(report, "OES_texture_float_linear") && strstr(report, "KHR_parallel_shader_compile"));
    CHECK(M.live_tex == 0 && M.live_fbo == 0);
    glr_destroy(r);
  }

  /* ---- 16F but no 32F: runs, with the documented fallbacks as warnings ---- */
  reset("OpenGL ES 3.0 Mock", 1);
  M.supports[2] = 0;
  M.supports[4] = 0;
  r = create(&res, error, sizeof error);
  CHECK(r != NULL);
  if (r) {
    char report[1024];
    CHECK(glr_requirements(glr_get_caps(r), report, sizeof report) == 0 && strstr(report, "warning: no RGBA32F"));
    glr_destroy(r);
  }

  /* ---- desktop core: the extensions are core features ---- */
  reset("4.6 (Core Profile) Mesa 25.1.4", 1);
  r = create(&res, error, sizeof error);
  CHECK(r != NULL);
  if (r) {
    const glr_caps *c = glr_get_caps(r);
    CHECK(!c->is_es && c->ext_color_buffer_float && c->ext_texture_float_linear && c->float_linear);
    glr_destroy(r);
  }

  /* ---- versions that cannot run it ---- */
  static const char *const too_old[] = { "OpenGL ES 2.0 Mock", "3.2 Mesa (compatibility)", "2.1 Mesa", "OpenGL ES-CM 1.1", "who knows", "" };
  for (int i = 0; i < 6; i++) {
    reset(too_old[i], 1);
    r = create(&res, error, sizeof error);
    if (r || res != GLR_ERR_VERSION || !error[0]) {
      printf("version \"%s\": r=%p res=%d error=\"%s\"\n", too_old[i], (void *)r, (int)res, error);
      failures++;
    }
    glr_destroy(r);
  }

  /* ---- the loader: a missing function is named, the arguments are checked ---- */
  reset("OpenGL ES 3.0 Mock", 1);
  g_missing = "glClear";
  r = create(&res, error, sizeof error);
  CHECK(r == NULL && res == GLR_ERR_LOADER && strstr(error, "glClear"));
  g_missing = NULL;
  glr_options o = { NULL, 0 };
  CHECK(glr_create(NULL, &o, &res) == NULL && res == GLR_ERR_ARGUMENT);
  r = glr_create(loader, NULL, NULL); /* options and result are optional */
  CHECK(r != NULL);
  glr_destroy(r);
  CHECK(glr_get_caps(NULL) == NULL && glr_last_error(NULL)[0] == 0);

  /* ---- drawing: top-left window coordinates, GL is bottom-left ---- */
  reset("OpenGL ES 3.0 Mock", 1);
  r = create(&res, error, sizeof error);
  CHECK(r != NULL);
  if (r) {
    glr_set_window(r, 400, 100);
    CHECK(M.viewport[2] == 400 && M.viewport[3] == 100);
    glr_clear_rect(r, 10, 20, 30, 50, 0.1f, 0.2f, 0.3f, 1.0f);
    CHECK(M.scissor[0] == 10 && M.scissor[1] == 50 && M.scissor[2] == 20 && M.scissor[3] == 30); /* y: 100 - 50 */
    CHECK(!M.scissor_on && M.clear_colour[1] == 0.2f && M.cleared == 1);
    glr_clear_rect(r, 5, 5, 5, 9, 0, 0, 0, 1);                                                   /* empty: nothing */
    CHECK(M.cleared == 1);
    glr_clear_window(r, 0, 0, 0, 1);
    CHECK(M.cleared == 2 && !M.scissor_on);

    glr_set_window(r, 4, 3);
    unsigned char px[4];
    CHECK(glr_read_pixel(r, 2, 0, px) == GLR_OK && M.read_y == 2 && px[0] == 20); /* the top row is GL row 2 */
    CHECK(glr_read_pixel(r, 2, 2, px) == GLR_OK && M.read_y == 0 && px[0] == 0);
    CHECK(glr_read_pixel(r, 4, 0, px) == GLR_ERR_ARGUMENT && glr_read_pixel(r, 0, 3, px) == GLR_ERR_ARGUMENT);
    CHECK(glr_read_pixel(r, -1, 0, px) == GLR_ERR_ARGUMENT && glr_read_pixel(r, 0, 0, NULL) == GLR_ERR_ARGUMENT);
    unsigned char img[4 * 3 * 4];
    CHECK(glr_read_rect(r, 0, 0, 4, 3, img) == GLR_OK);
    CHECK(img[0] == 20 && img[4 * 4] == 10 && img[2 * 4 * 4] == 0); /* flipped: top row first */
    CHECK(glr_read_rect(r, 1, 1, 2, 1, img) == GLR_OK && M.read_y == 1 && M.read_h == 1 && img[0] == 10);
    CHECK(glr_read_rect(r, 3, 0, 2, 1, img) == GLR_ERR_ARGUMENT && glr_read_rect(r, 0, 0, 0, 1, img) == GLR_ERR_ARGUMENT);
    M.error = 0x0502;
    CHECK(glr_read_pixel(r, 0, 0, px) == GLR_ERR_GL && strstr(glr_last_error(r), "glReadPixels"));
    M.error = 0x0500;
    CHECK(glr_poll_error(r) == 0x0500 && glr_poll_error(r) == 0);
    glr_destroy(r);
  }

  /* ---- requirements on hand-made capabilities: each requirement fails on its own, and the text says which ---- */
  glr_caps good;
  memset(&good, 0, sizeof good);
  good.is_es = 1, good.major = 3, good.max_texture_units = 16, good.max_vertex_texture_units = 4;
  good.rt_rgba8 = good.rt_rgba16f = good.rt_rgba32f = good.rt_r16f = good.float_linear = good.ext_parallel_shader_compile = 1;
  char report[1024];
  CHECK(glr_requirements(&good, report, sizeof report) == 0);
  glr_caps c = good;
  c.rt_rgba8 = 0;
  CHECK(glr_requirements(&c, report, sizeof report) == 1 && strstr(report, "RGBA8"));
  c = good;
  c.max_vertex_texture_units = 0;
  CHECK(glr_requirements(&c, report, sizeof report) == 1 && strstr(report, "vertex shader"));
  c = good;
  c.max_texture_units = 7;
  CHECK(glr_requirements(&c, report, sizeof report) == 1 && strstr(report, "8 texture units"));
  c = good;
  c.major = 2;
  CHECK(glr_requirements(&c, report, sizeof report) == 1 && strstr(report, "OpenGL ES 3.0"));
  c = good;
  c.is_es = 0, c.major = 3, c.minor = 2;
  CHECK(glr_requirements(&c, report, sizeof report) == 1);
  c.minor = 3;
  CHECK(glr_requirements(&c, report, sizeof report) == 0);
  c = good;
  c.rt_rgba8 = c.rt_rgba16f = 0;
  CHECK(glr_requirements(&c, report, sizeof report) == 2);
  CHECK(glr_requirements(NULL, report, sizeof report) == 1);
  /* a tiny report buffer is cut, never overrun, and still counts */
  char tiny[8];
  c = good;
  c.rt_rgba8 = c.rt_rgba16f = 0;
  CHECK(glr_requirements(&c, tiny, sizeof tiny) == 2 && strlen(tiny) < sizeof tiny);
  CHECK(glr_requirements(&c, NULL, 0) == 2);
  return failures ? 1 : 0;
}
