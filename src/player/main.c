/* cube: the SDL3 player of fr-062: the cube.
 *
 * The platform seam of the project: everything below this file is free of platform code. This file reads the data package, creates
 * the window and the OpenGL ES 3.0 (else OpenGL 3.3 core) context, hands SDL_GL_GetProcAddress to glr_create, plays the soundtrack and runs the loop.
 *
 * What the player does, in the order the original's wz4player does it (OnPaint3D, main.cpp):
 *   loading   the document, the textures, the meshes and the render graph (player_load.h) in time slices, so that the page or the window can show
 *             a loading bar; the production has no loading scene, the original shows its progress window
 *   warm-up   the demo is drawn at every 16th beat from the end to the start before it plays (the original's CacheWarmup): the programs compile,
 *             the textures and the geometry reach the GPU, and nothing stalls later
 *   play      the soundtrack is the master clock (player_core.h: pclock follows what the audio device has played); the demo time is derived from
 *             it exactly as the original does (milliseconds, MilliSecondsToBeats); without sound (--no-audio, no device) the wall clock
 * Keys, as in the original: Esc quits, Space pauses, J jumps one second ahead; F toggles full screen (the original's F is its fps display).
 * The smoke test (--smoke) is a headless self-test: it loads in one go, renders the demo at a few times and judges the drawer; --times, --seek-check
 * and --sweep draw pictures at chosen times and check that a time always gives the same picture.
 * Native and WebAssembly share this code; the web differences are marked.
 */
#define PLAYER_ARGS_IMPLEMENTATION
#include <cube/player/player_args.h>
#define PLAYER_VIEW_IMPLEMENTATION
#include <cube/player/player_view.h>
#define PLAYER_CREDITS_IMPLEMENTATION
#include <cube/player/player_credits.h>
#define OGG_IMPLEMENTATION
#include <cube/audio/ogg.h>
#define PLAYER_CORE_IMPLEMENTATION
#include <cube/player/player_core.h>
#define CCA_IMPLEMENTATION
#include <cube/core/cca.h>
#define PAK_IMPLEMENTATION
#include <cube/core/pak.h>
#define WZ4_IMPLEMENTATION
#include <cube/core/wz4.h>
#define GFXMATH_IMPLEMENTATION
#include <cube/core/gfxmath.h>
#define BITMAP_IMPLEMENTATION
#include <cube/core/bitmap.h>
#define BITMAP_OPS_IMPLEMENTATION
#include <cube/core/bitmap_ops.h>
#define GEOM_IMPLEMENTATION
#include <cube/core/geom.h>
#define SCRIPT_IMPLEMENTATION
#include <cube/core/script.h>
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
#define PLAYER_LOAD_IMPLEMENTATION
#include <cube/player/player_load.h>
#include "fx_selftest.h"
#include <cube/cube.h>
#include "licenses_data.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#if defined(__EMSCRIPTEN__)
#include <GLES3/gl3.h>
#include <emscripten.h>
#include <emscripten/heap.h>
#else
#include <sys/resource.h>
#include <unistd.h>
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* colours of the empty picture and of the bars around it; the smoke test checks the pixels against them */
static const float PICTURE_RGB[3] = { 0.10f, 0.35f, 0.60f };
static const float BAR_RGB[3] = { 0.0f, 0.0f, 0.0f };

/* the phases of the live run */
typedef enum phase {
  PH_LOADING = 0, /* pload_step in slices, with a bar */
  PH_WARMUP,      /* the demo drawn at every 16th beat */
  PH_AUDIO_WAIT,  /* web: the browser has not started the sound yet (autoplay policy); the demo waits for it */
  PH_PLAY,
  PH_OVER
} phase;

#define SONG_RATE            44100 /* the soundtrack's rate (the document says so as well: options.sample_rate) */
#define AUDIO_CHUNK_FRAMES   1024
#define CLOCK_EXTRAPOLATE_MS 100
#define LOAD_SLICE_NS        10000000ull /* the longest a frame of the loading screen spends loading (the budget of pload_step): 10 ms */
#define WARMUP_SLICE_NS      10000000ull
#define FRAME_TIMES          8192

typedef struct app {
  poptions opt;
  SDL_Window *window;
  SDL_GLContext gl;
  glr *renderer;
  unsigned char *pak_bytes;
  size_t pak_size;
  pak package;
  pload *loader;      /* the loading in slices; it owns what follows */
  const wz4_doc *doc; /* the production's document, loaded from the package (borrowed from the loader once it is done) */
  uint32_t reached;   /* page ops the store "root" needs */
  bop_cache *bitmaps; /* the bitmaps and textures of the operators it needs (kept: the renderer uploads them later) */
  bop_stats bitmap_stats;
  mop_cache *meshes;  /* the meshes the document keeps: what a render operator needs (the intermediate ones are freed as they are used up) */
  mop_stats mesh_stats;
  frame_graph *graph; /* the render graph of the production what the frames are made from */
  uint32_t graph_nodes;
  uint32_t graph_frames, graph_controls, graph_draws, graph_clusters, graph_effects, graph_layers; /* what evaluating it at the sampled times produced */
  mg_ctx *mg;                                                                                      /* the materials of the document */
  rd *drawer;                                                                                      /* turns the graph's draws into OpenGL calls */
  int target_w, target_h;                                                                          /* the offscreen picture's size */
  int win_w, win_h;                                                                                /* window size in pixels */
  pview_plan_out plan;
  uint64_t start_ns;
  uint64_t frames;
  int rc;
  int quit;

  /* the live run */
  phase ph;
  uint64_t load_started_ns, load_done_ns, warm_done_ns, play_started_ns, play_first_ns;
  int warm_next, warm_total; /* the warm-up draws the beats of the 16th multiples downwards */
  uint32_t programs_after_warmup;
  uint64_t mesh_bytes_freed; /* what mop_drop_geometry released after the warm-up */
  double bar;                /* what the loading bar shows: 0..1 */
  int paused;
  int ended;                 /* the demo reached its last beat */
  /* sound and clock */
  SDL_AudioStream *stream;
  paudio audio;
  pclock clock;
  uint32_t device_latency_frames;
  int have_audio, dummy_audio;
  int64_t sample;    /* the demo clock of the last frame, in song frames */
  int64_t wall_base; /* the song position at play_started_ns: the wall clock without sound, and the self-check's reference */
  /* the self-check and the frame statistics */
  int check_step;     /* --self-check: where the scripted scenario is (pause, resume, skip ahead) */
  int64_t check_mark; /* the song position noted by the step */
  uint64_t check_mark_ns;
  int64_t last_clock;
  int violations;
  int64_t max_lag, max_lead, max_device_lead;
  double frame_ms[FRAME_TIMES];
  uint32_t n_frame_ms;
  uint64_t last_frame_ns, last_title_ns;
  uint32_t title_frames;
} app;

static int fail(const char *what, const char *detail)
{
  fprintf(stderr, "cube: %s%s%s\n", what, detail ? ": " : "", detail ? detail : "");
  return 1;
}

/* ---- data ---- */

static unsigned char *read_file(const char *path, size_t *size)
{
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  unsigned char *data = NULL;
  long n = -1;
  if (fseek(f, 0, SEEK_END) == 0) n = ftell(f);
  if (n >= 0 && fseek(f, 0, SEEK_SET) == 0 && (data = (unsigned char *)malloc((size_t)n ? (size_t)n : 1)) != NULL) {
    if (fread(data, 1, (size_t)n, f) != (size_t)n) {
      free(data);
      data = NULL;
    } else {
      *size = (size_t)n;
    }
  }
  fclose(f);
  return data;
}

/* The package: --pak, else assets/ next to the executable, else assets/ in the working directory (embedded at /assets on the web). */
static int load_pak(app *a, const char **tried)
{
  char path[1024];
  static const char *const where[] = { "%sassets/" CUBE_PAK_NAME, "assets/" CUBE_PAK_NAME, "/assets/" CUBE_PAK_NAME };
  if (a->opt.pak_path) {
    *tried = a->opt.pak_path;
    a->pak_bytes = read_file(a->opt.pak_path, &a->pak_size);
    return a->pak_bytes != NULL;
  }
  const char *base = SDL_GetBasePath();
  for (size_t i = 0; i < sizeof where / sizeof where[0]; i++) {
    snprintf(path, sizeof path, where[i], base ? base : "");
    *tried = where[0];
    if ((a->pak_bytes = read_file(path, &a->pak_size)) != NULL) return 1;
  }
  return 0;
}

/* ---- window and context ---- */

static void graph_control(void *user, const frame_control *c)
{
  (void)c;
  ((app *)user)->graph_controls++;
}

static void graph_draw(void *user, const frame_node *n, int mode, const g_m34 *mat, const uint8_t *tests, uint32_t n_clusters)
{
  app *a = (app *)user;
  (void)n;
  (void)mat;
  if ((mode & FRAME_TARGET_MASK) != FRAME_TARGET_MAIN) return;
  a->graph_draws++;
  for (uint32_t i = 0; i < n_clusters; i++) a->graph_clusters += tests[i] != G_TEST_OUT;
}

static void graph_effect(void *user, const frame_node *n)
{
  (void)n;
  ((app *)user)->graph_effects++;
}

static void graph_layer(void *user, const frame_node *n)
{
  (void)n;
  ((app *)user)->graph_layers++;
}

/* The render graph, evaluated at a few times of the production (in beats, 16.16): the smoke test prints what it made. */
static int evaluate_graph_samples(app *a)
{
  static const int32_t beats[] = { 0, 16, 112, 192, 288, 400, 560 };
  frame_sink sink;
  memset(&sink, 0, sizeof sink);
  sink.user = a;
  sink.control = graph_control;
  sink.draw_mesh = graph_draw;
  sink.effect = graph_effect;
  sink.layer_draw = graph_layer;
  for (size_t i = 0; i < sizeof beats / sizeof beats[0]; i++) {
    const frame_result fr = frame_run(a->graph, beats[i] * 65536 + 17, 1280, 720, &sink);
    if (fr != FRAME_OK) return fail("render graph", frame_result_string(fr));
    a->graph_frames++;
  }
  return 0;
}

/* what the finished loader made, as the fields the rest of the player reads */
static void adopt_loaded(app *a)
{
  a->doc = pload_doc(a->loader);
  a->reached = pload_reached(a->loader);
  a->bitmaps = pload_bitmaps(a->loader);
  a->bitmap_stats = *pload_bitmap_stats(a->loader);
  a->meshes = pload_meshes(a->loader);
  a->mesh_stats = *pload_mesh_stats(a->loader);
  a->graph = pload_graph(a->loader);
  a->graph_nodes = pload_graph_nodes(a->loader);
}

/* The loading in one go (the smoke test and the options that draw pictures): the same state machine as the live run's slices, with no budget. */
static int load_all(app *a)
{
  a->loader = pload_new(&a->package);
  if (!a->loader) return fail("out of memory", NULL);
  if (pload_step(a->loader, UINT64_MAX, NULL, NULL) == PLOAD_ERROR) return fail(pload_error(a->loader), NULL);
  adopt_loaded(a);
  return evaluate_graph_samples(a);
}

static int create_window(app *a)
{
  int w, h;
  poptions_window_size(&a->opt, &w, &h);
  SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
  if (a->opt.fullscreen) flags |= SDL_WINDOW_FULLSCREEN;
#if !defined(__EMSCRIPTEN__) /* a canvas has no hidden state of its own: the page decides */
  if (a->opt.smoke || a->opt.gl_info) flags |= SDL_WINDOW_HIDDEN;
#endif
  static const struct {
    int profile, major, minor;
  } contexts[] = { { SDL_GL_CONTEXT_PROFILE_ES, 3, 0 }, { SDL_GL_CONTEXT_PROFILE_CORE, 3, 3 } };
  for (size_t i = 0; i < sizeof contexts / sizeof contexts[0] && !a->gl; i++) {
    SDL_GL_ResetAttributes();
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, contexts[i].profile);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, contexts[i].major);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, contexts[i].minor);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
#if defined(__EMSCRIPTEN__)
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0); /* a canvas with alpha is composited with the page; the picture has none */
#endif
    a->window = SDL_CreateWindow(CUBE_TITLE, w, h, flags);
    if (!a->window) return fail("window", SDL_GetError());
    a->gl = SDL_GL_CreateContext(a->window);
    if (!a->gl) {
      SDL_DestroyWindow(a->window);
      a->window = NULL;
    }
  }
  if (!a->gl) return fail("OpenGL context (ES 3.0 and 3.3 core failed)", SDL_GetError());
  SDL_GL_SetSwapInterval(a->opt.vsync ? 1 : 0);
  return 0;
}

static void *proc_address(const char *name)
{
#if defined(__EMSCRIPTEN__)
  /* the WebGL 2 entry points are linked directly; nothing glr does not call is linked */
#define CUBE_WEB_FN(ret, fn, args) \
  if (!strcmp(name, #fn)) return (void *)fn;
  GLR_GL_FUNCTIONS(CUBE_WEB_FN)
#undef CUBE_WEB_FN
  return NULL;
#else
  const SDL_FunctionPointer f = SDL_GL_GetProcAddress(name);
  void *p = NULL;
  memcpy(&p, &f, sizeof p < sizeof f ? sizeof p : sizeof f);
  return p;
#endif
}

static int create_drawer(app *a)
{
  char error[512] = "";
  if (mg_ctx_new(&a->mg, a->doc, a->bitmaps) != MG_OK) return fail("materials", "out of memory");
  if (rd_new(&a->drawer, a->renderer, a->mg, error, sizeof error) != RD_OK) return fail("drawer", error);
  rd_set_effects(a->drawer, RD_FX_ALL & ~a->opt.fx_off);
  rd_set_z_solid_slicer(a->drawer, a->opt.z_solid_slicer);
  return 0;
}

static int create_renderer(app *a)
{
  char error[512] = "";
  glr_options o;
  memset(&o, 0, sizeof o);
  o.error = error;
  o.error_size = sizeof error;
  glr_result res;
  a->renderer = glr_create(proc_address, &o, &res);
  if (!a->renderer) return fail("renderer", error);
  if (a->doc) return create_drawer(a); /* the smoke test has the document by now; the live run makes the drawer when its loading is done (--gl-info has none) */
  return 0;
}

/* ---- the letterbox, empty: the picture of the first checks and the bars around the demo ---- */

static void fit(app *a)
{
  SDL_GetWindowSizeInPixels(a->window, &a->win_w, &a->win_h);
  a->plan = pview_plan(a->win_w, a->win_h, CUBE_DOC_SCREEN_X, CUBE_DOC_SCREEN_Y, a->opt.native_resolution, a->opt.res_width, a->opt.res_height);
  pview_apply_scale(&a->plan, a->opt.scale);
  glr_set_window(a->renderer, a->win_w, a->win_h);
}

static void draw(app *a, float pulse)
{
  glr_clear_window(a->renderer, BAR_RGB[0], BAR_RGB[1], BAR_RGB[2], 1.0f);
  glr_clear_rect(a->renderer, a->plan.present.x0, a->plan.present.y0, a->plan.present.x1, a->plan.present.y1, PICTURE_RGB[0] * pulse, PICTURE_RGB[1] * pulse,
                 PICTURE_RGB[2] * pulse, 1.0f);
}

/* ---- the demo ---- */

/* the demo time in 16.16 beats (the player's TimeBeat) for a time in seconds: the original's own conversion, whole milliseconds and
   sMulDiv(ms, BeatsPerSecond, 1000) + BeatStart (player_core.h); a time past the end draws the last beat */
static int32_t beats_of(const app *a, double seconds)
{
  const int32_t b = ptime_beats_of_ms(ptime_ms_of_seconds(seconds), a->doc->options.beats_per_second, a->doc->options.beat_start);
  const int32_t last = a->doc->options.beats * 65536;
  return b > last ? last : b;
}

/* the offscreen target follows the render size (which follows the window in native resolution) */
static int ensure_target(app *a)
{
  const int w = a->plan.render_width, h = a->plan.render_height;
  if (a->drawer && (w != a->target_w || h != a->target_h)) {
    if (rd_set_target(a->drawer, w, h) != RD_OK) return fail("offscreen target", rd_error(a->drawer));
    a->target_w = w;
    a->target_h = h;
  }
  return 0;
}

static int render_demo(app *a, int32_t beats16)
{
  if (ensure_target(a)) return 1;
  frame_sink sink;
  rd_get_sink(a->drawer, &sink);
  const frame_result fr = frame_run(a->graph, beats16, a->target_w, a->target_h, &sink);
  if (fr != FRAME_OK) return fail("render", frame_result_string(fr));
  return 0;
}

static int write_ppm(const char *path, const unsigned char *rgba, int w, int h)
{
  FILE *f = fopen(path, "wb");
  if (!f) return 0;
  fprintf(f, "P6\n%d %d\n255\n", w, h);
  for (int i = 0; i < w * h; i++) fwrite(rgba + (size_t)i * 4, 1, 3, f);
  return fclose(f) == 0;
}

/* ---- the warm-up ---- */

/* wz4player's CacheWarmup: the demo is drawn at every 16th beat before it plays (the original sorts the list downwards: from the end to the start).
   The programs are compiled, the textures and the geometry uploaded by the first draw that needs them, so nothing is left to stall the demo. */
static int warmup_beats(const app *a) { return a->doc->options.beats / 16; }

static void keep_mesh_cb(void *user, const mesh *m) { rd_keep_mesh((rd *)user, m); }

static int warmup_one(app *a, int index)
{
  const int n = warmup_beats(a);
  return render_demo(a, (int32_t)((n - 1 - index) * 16) * 65536);
}

/* ---- pictures at chosen times ---- */

static uint64_t fnv64(const unsigned char *p, size_t n)
{
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
  return h;
}

/* draws the demo at `seconds`, reads the picture back: its hash, and the file when a path is given */
static int picture_at(app *a, double seconds, const char *path, uint64_t *hash)
{
  if (render_demo(a, beats_of(a, seconds))) return 1;
  unsigned char *img = (unsigned char *)malloc((size_t)a->target_w * (size_t)a->target_h * 4);
  if (!img || rd_read_target(a->drawer, img) != RD_OK) {
    free(img);
    return fail("picture", "cannot read the render target");
  }
  *hash = fnv64(img, (size_t)a->target_w * (size_t)a->target_h * 4);
  const int ok = !path || write_ppm(path, img, a->target_w, a->target_h);
  free(img);
  return ok ? 0 : fail("cannot write", path);
}

static int cmp_ms(const void *x, const void *y)
{
  const double p = *(const double *)x, q = *(const double *)y;
  return p < q ? -1 : p > q;
}

static double percentile(double *v, uint32_t n, double q) /* v is sorted */ { return v[(size_t)((double)(n - 1) * q)]; }

/* --bench: the frame times by part of the demo (a part is 24 s: the demo is 9 scenes of ≈ 24 s) and over all; GPU-inclusive */
static void bench_report(const app *a, double *ms, uint32_t frames, double length)
{
  const double step = a->opt.sweep_step, part = 24.0;
  const int parts = (int)(length / part) + 1;
  printf("bench: %u frames at %dx%d (%.3f s steps), GPU waited for after each\n", frames, a->target_w, a->target_h, step);
  printf("bench: %-12s %6s %8s %8s %8s %8s\n", "demo seconds", "frames", "median", "95%", "worst", "fps@med");
  double *all = (double *)malloc(sizeof(double) * frames);
  if (!all) return;
  memcpy(all, ms, sizeof(double) * frames);
  uint32_t over_16 = 0;
  for (uint32_t i = 0; i < frames; i++) over_16 += ms[i] > 1000.0 / 60.0;
  for (int k = 0; k < parts; k++) {
    uint32_t lo = (uint32_t)((double)k * part / step), hi = (uint32_t)((double)(k + 1) * part / step);
    if (hi > frames) hi = frames;
    if (lo >= hi) continue;
    double *seg = (double *)malloc(sizeof(double) * (hi - lo));
    if (!seg) continue;
    memcpy(seg, ms + lo, sizeof(double) * (hi - lo));
    qsort(seg, hi - lo, sizeof(double), cmp_ms);
    const double med = percentile(seg, hi - lo, 0.5);
    printf("bench: %3d..%-3d s    %6u %7.2f %8.2f %8.2f %8.0f\n", k * 24, (k + 1) * 24, hi - lo, med, percentile(seg, hi - lo, 0.95), seg[hi - lo - 1],
           med > 0 ? 1000.0 / med : 0.0);
    free(seg);
  }
  qsort(all, frames, sizeof(double), cmp_ms);
  printf("bench: %-12s %6u %7.2f %8.2f %8.2f %8.0f   (%u frames slower than 60 fps)\n", "all", frames, percentile(all, frames, 0.5),
         percentile(all, frames, 0.95), all[frames - 1], 1000.0 / percentile(all, frames, 0.5), over_16);
  free(all);
}

/* --times, --picture-dir, --seek-check and --sweep; returns 1 when something is wrong */
static int run_picture_set(app *a)
{
  static const double default_times[] = { 0.0, 0.5, 7.0, 27.0, 48.0, 89.0, 140.0, 168.0, 195.0, 212.0, 215.9 };
  const double *times = a->opt.n_times ? a->opt.times : default_times;
  const int n = a->opt.n_times ? a->opt.n_times : (int)(sizeof default_times / sizeof default_times[0]);
  uint64_t first[PTIMES_MAX];
  int bad = 0;
  if (a->opt.n_times || a->opt.seek_check) {
    for (int i = 0; i < n && !bad; i++) {
      char path[1100];
      if (a->opt.picture_dir) snprintf(path, sizeof path, "%s/cube_t%07.3f.ppm", a->opt.picture_dir, times[i]);
      bad = picture_at(a, times[i], a->opt.picture_dir ? path : NULL, &first[i]);
    }
    if (!bad && a->opt.n_times) printf("smoke: %d pictures at the --times\n", n);
  }
  if (!bad && a->opt.seek_check) {
    /* the same time must give the same picture whatever was drawn before it: backwards, shuffled, twice in a row, and after a far jump */
    int different = 0, drawn = 0;
    for (int pass = 0; pass < 3 && !bad; pass++) {
      for (int k = 0; k < n && !bad; k++) {
        const int i = pass == 0 ? n - 1 - k : pass == 1 ? (k * 7 + 3) % n : k;
        uint64_t h = 0;
        bad = picture_at(a, times[i], NULL, &h);
        if (pass == 2) bad = bad || picture_at(a, times[i], NULL, &h); /* twice in a row */
        drawn++;
        if (!bad && h != first[i]) {
          fprintf(stderr, "cube: smoke: seek-check: the picture at %.3f s differs from the first one drawn there (pass %d)\n", times[i], pass);
          different++;
        }
      }
    }
    printf("smoke: seek-check: %d times, %d more pictures in other orders, %d different\n", n, drawn, different);
    if (different) bad = 1;
  }
  if (!bad && a->opt.sweep_step > 0.0) {
    uint8_t *marks = (uint8_t *)calloc(a->doc->n_ops ? a->doc->n_ops : 1, 1);
    if (marks) wz4_reachable(a->doc, wz4_find_store(a->doc, "root"), marks);
    const int uploaded = marks ? rd_upload_textures(a->drawer, a->doc, marks) : -1;
    free(marks);
    for (int i = 0; i < warmup_beats(a) && !bad; i++) bad = warmup_one(a, i);
    rd_poll_errors(a->drawer);
    const rd_stats warm = *rd_get_stats(a->drawer);
    const double length = (double)a->doc->options.beats / ((double)a->doc->options.beats_per_second / 65536.0);
    uint32_t frames = 0, late_events = 0;
    rd_stats prev = warm;
    double *ms = a->opt.bench ? (double *)calloc((size_t)(length / a->opt.sweep_step) + 2, sizeof(double)) : NULL;
    for (double t = 0.0; t < length && !bad; t += a->opt.sweep_step, frames++) {
      const uint64_t t0 = SDL_GetTicksNS();
      bad = render_demo(a, beats_of(a, t));
      if (ms) {
        rd_finish(a->drawer); /* the frame's own time, the GPU included */
        ms[frames] = (double)(SDL_GetTicksNS() - t0) / 1e6;
      }
      const rd_stats *now = rd_get_stats(a->drawer);
      if ((now->programs != prev.programs || now->geometries != prev.geometries || now->textures != prev.textures) && late_events++ < 8)
        printf("smoke: sweep: made late at %.3f s: programs %u -> %u, geometries %u -> %u, textures %u -> %u\n", t, prev.programs, now->programs,
               prev.geometries, now->geometries, prev.textures, now->textures);
      prev = *now;
    }
    rd_poll_errors(a->drawer);
    const rd_stats end = *rd_get_stats(a->drawer);
    printf("smoke: sweep: %d textures uploaded up front\n", uploaded);
    printf("smoke: sweep: %u frames at %.3f s steps after a warm-up of %d: programs %u -> %u, geometries %u -> %u, textures %u -> %u, %u GL errors\n", frames,
           a->opt.sweep_step, warmup_beats(a), warm.programs, end.programs, warm.geometries, end.geometries, warm.textures, end.textures, end.gl_errors);
    if (end.gl_errors) bad = 1;
    if (ms && frames) bench_report(a, ms, frames, length);
    free(ms);
  }
  return bad;
}

/* ---- the self-test: one frame, judged by pixels, the capabilities and the data package ---- */

static int near_rgb(const unsigned char *p, const float *c)
{
  for (int i = 0; i < 3; i++)
    if (fabsf((float)p[i] - c[i] * 255.0f) > 2.0f) return 0;
  return 1;
}

static int run_smoke(app *a)
{
  fit(a);
  draw(a, 1.0f);
  const pview_rect r = a->plan.present;
  unsigned char px[4];
  int bad = 0;
  if (glr_read_pixel(a->renderer, (r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2, px) != GLR_OK || !near_rgb(px, PICTURE_RGB)) {
    fprintf(stderr, "cube: smoke: the picture centre is %d,%d,%d, expected the picture colour\n", px[0], px[1], px[2]);
    bad = 1;
  }
  if (r.y0 > 0) { /* letterboxed top and bottom */
    if (glr_read_pixel(a->renderer, a->win_w / 2, r.y0 / 2, px) != GLR_OK || !near_rgb(px, BAR_RGB)) {
      fprintf(stderr, "cube: smoke: the bar above the picture is not black\n");
      bad = 1;
    }
  } else if (r.x0 > 0) { /* pillarboxed left and right */
    if (glr_read_pixel(a->renderer, r.x0 / 2, a->win_h / 2, px) != GLR_OK || !near_rgb(px, BAR_RGB)) {
      fprintf(stderr, "cube: smoke: the bar beside the picture is not black\n");
      bad = 1;
    }
  }
  if (glr_poll_error(a->renderer)) {
    fprintf(stderr, "cube: smoke: OpenGL error after drawing\n");
    bad = 1;
  }
  if (a->opt.screenshot_path) {
    unsigned char *img = (unsigned char *)malloc((size_t)a->win_w * (size_t)a->win_h * 4);
    if (!img || glr_read_rect(a->renderer, 0, 0, a->win_w, a->win_h, img) != GLR_OK || !write_ppm(a->opt.screenshot_path, img, a->win_w, a->win_h)) {
      fprintf(stderr, "cube: smoke: cannot write %s\n", a->opt.screenshot_path);
      bad = 1;
    }
    free(img);
  }
  const glr_caps *c = glr_get_caps(a->renderer);
  char report[1024];
  const int unmet = glr_requirements(c, report, sizeof report);
  if (unmet) {
    fprintf(stderr, "cube: smoke: this driver cannot run the production:\n%s", report);
    bad = 1;
  }
  /* the demo through the drawer, at a few times spread over its 216 seconds */
  static const double times[] = { 1.0, 20.0, 50.0, 90.0, 130.0, 170.0, 210.0 };
  uint32_t demo_frames = 0;
  if (a->drawer && !bad) {
    for (size_t i = 0; i < sizeof times / sizeof times[0] && !bad; i++) {
      bad = render_demo(a, beats_of(a, times[i]));
      demo_frames++;
    }
    if (!bad && a->opt.time >= 0.0) {
      bad = render_demo(a, beats_of(a, a->opt.time));
      demo_frames++;
    }
    if (!bad && a->opt.picture_path) {
      unsigned char *img = (unsigned char *)malloc((size_t)a->target_w * (size_t)a->target_h * 4);
      if (!img || rd_read_target(a->drawer, img) != RD_OK || !write_ppm(a->opt.picture_path, img, a->target_w, a->target_h)) {
        fprintf(stderr, "cube: smoke: cannot write %s\n", a->opt.picture_path);
        bad = 1;
      }
      free(img);
    }
    if (!bad && (a->opt.n_times || a->opt.seek_check || a->opt.sweep_step > 0.0 || a->opt.bench)) bad = run_picture_set(a);
    rd_poll_errors(a->drawer);
    const rd_stats *rs = rd_get_stats(a->drawer);
    if (!bad && (rs->programs_failed || rs->gl_errors || rs->skipped_material || rs->skipped_phase || !rs->draws)) {
      fprintf(stderr, "cube: smoke: the drawer: %u programs failed, %u GL errors, %u clusters without a usable material, %u draws: %s\n", rs->programs_failed,
              rs->gl_errors, rs->skipped_material, rs->draws, rd_error(a->drawer));
      bad = 1;
    }
  }
  printf("smoke: %s on %s (%s)\n", bad ? "FAILED" : "ok", c->renderer, c->version);
  printf("smoke: window %dx%d, picture %dx%d at (%d,%d), render %dx%d%s%s\n", a->win_w, a->win_h, r.x1 - r.x0, r.y1 - r.y0, r.x0, r.y0, a->plan.render_width,
         a->plan.render_height, a->plan.scaled ? " (scaled to the picture)" : "", a->opt.native_resolution ? ", native resolution" : "");
  printf("smoke: data package %u files, %zu bytes\n", a->package.count, a->pak_size);
  printf("smoke: document %u ops on %u pages, %u stores, %u ops reached from root\n", a->doc->n_ops, a->doc->n_pages, a->doc->n_stores, a->reached);
  printf("smoke: textures %u bitmap and %u texture operators run (%u bitmaps, %u textures, %u imported), %.1f MB\n", a->bitmap_stats.bitmap_ops,
         a->bitmap_stats.texture_ops, a->bitmap_stats.bitmaps, a->bitmap_stats.textures, a->bitmap_stats.imports,
         (double)a->bitmap_stats.bytes / (1024.0 * 1024.0));
  printf("smoke: meshes %u mesh and %u BSP operators run (%u meshes kept, %llu faces, %llu vertices), %.1f MB, peak %.1f MB\n", a->mesh_stats.mesh_ops,
         a->mesh_stats.bsp_ops, a->mesh_stats.meshes, (unsigned long long)a->mesh_stats.faces, (unsigned long long)a->mesh_stats.vertices,
         (double)a->mesh_stats.bytes / (1024.0 * 1024.0), (double)a->mesh_stats.peak_bytes / (1024.0 * 1024.0));
  printf("smoke: render graph %u nodes; %u frames: %u cameras rendered, %u meshes drawn (%u clusters in view), %u effects, %u 2D layers\n", a->graph_nodes,
         a->graph_frames, a->graph_controls, a->graph_draws, a->graph_clusters, a->graph_effects, a->graph_layers);
  if (a->drawer) {
    const rd_stats *rs = rd_get_stats(a->drawer);
    printf(
      "smoke: drawer %u frames at %dx%d: %u clusters drawn, %u programs linked (%u failed), %u textures, %u geometries, %u effects of %u drawn, %u GL errors\n",
      demo_frames, a->target_w, a->target_h, rs->draws, rs->programs, rs->programs_failed, rs->textures, rs->geometries, rs->effects_drawn, rs->effects,
      rs->gl_errors);
    if (a->opt.compile_all) {
      uint8_t *marks = (uint8_t *)calloc(a->doc->n_ops ? a->doc->n_ops : 1, 1);
      uint32_t made = 0, linked = 0;
      const wz4_op *root = wz4_find_store(a->doc, "root");
      if (marks && root) wz4_reachable(a->doc, root, marks);
      const int failed = marks ? rd_compile_grid(a->drawer, a->doc, marks, &made, &linked) : -1;
      printf("smoke: compile-all: %u shaders made, %u programs linked, %d failed\n", made, linked, failed);
      unsigned fx_linked = 0;
      const int fx_failed = fx_compile_all(rd_fx(a->drawer), &fx_linked);
      printf("smoke: compile-all: %u post-effect programs linked, %d failed\n", fx_linked, fx_failed);
      if (fx_failed) {
        fprintf(stderr, "cube: smoke: a post-effect program does not compile: %s\n", fx_error(rd_fx(a->drawer)));
        bad = 1;
      }
      if (failed) {
        fprintf(stderr, "cube: smoke: a program does not compile: %s\n", rd_error(a->drawer));
        bad = 1;
      }
      free(marks);
    }
  }
  if (a->opt.fx_selftest) {
    if (fx_selftest(a->renderer, getenv("CUBE_FX_SELFTEST_VERBOSE") ? atoi(getenv("CUBE_FX_SELFTEST_VERBOSE")) : 0) != 0) {
      fprintf(stderr, "cube: smoke: a post-effect shader does not compute what the original's HLSL does\n");
      bad = 1;
    }
  }
  return bad;
}

/* ---- the sound ---- */

/* The device asks for frames; the stream is locked while this runs, so the main thread takes the same lock to touch the paudio. */
static void SDLCALL audio_callback(void *user, SDL_AudioStream *stream, int additional, int total)
{
  app *a = (app *)user;
  float buf[AUDIO_CHUNK_FRAMES * 2];
  (void)total;
  if (!a->audio.playing || a->audio.paused) return; /* no data: the device plays silence */
  while (additional >= (int)(2 * sizeof(float))) {
    int frames = additional / (int)(2 * sizeof(float));
    if (frames > AUDIO_CHUNK_FRAMES) frames = AUDIO_CHUNK_FRAMES;
    paudio_render(&a->audio, buf, (uint32_t)frames);
    if (!SDL_PutAudioStreamData(stream, buf, frames * (int)(2 * sizeof(float)))) return;
    additional -= frames * (int)(2 * sizeof(float));
  }
}

/* Opens the sound device with the song's rate (SDL converts if the hardware wants another). Returns 0 with a message in `why` when there is none:
   the demo then runs on the wall clock, as the original's player does without a music file. */
static int audio_open(app *a, const char **why)
{
  if (a->opt.no_audio) {
    *why = "--no-audio";
    return 0;
  }
  if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
    *why = SDL_GetError();
    return 0;
  }
  SDL_AudioSpec spec;
  SDL_zero(spec);
  spec.format = SDL_AUDIO_F32;
  spec.channels = 2;
  spec.freq = SONG_RATE;
#if !defined(__EMSCRIPTEN__)
  /* The dummy driver waits a whole number of milliseconds per buffer: 23 ms for 1024 frames of 23.2 ms, so it plays 1% too fast. 441 frames are
     exactly 10 ms (the self-check runs on it). Web Audio only takes power-of-two buffers. */
  if (a->opt.self_check) SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "441");
#endif
  a->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, audio_callback, a);
  if (!a->stream) {
    *why = SDL_GetError();
    return 0;
  }
  SDL_AudioSpec device;
  int device_frames = 0;
  if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(a->stream), &device, &device_frames) && device.freq > 0 && device_frames > 0)
    a->device_latency_frames = (uint32_t)((double)device_frames * SONG_RATE / device.freq);
  const char *driver = SDL_GetCurrentAudioDriver();
  a->dummy_audio = driver && !strcmp(driver, "dummy");
  if (!SDL_ResumeAudioStreamDevice(a->stream)) {
    *why = SDL_GetError();
    SDL_DestroyAudioStream(a->stream);
    a->stream = NULL;
    return 0;
  }
  return 1;
}

/* The song position the device has reached: frames put - frames still queued - the device's own buffer. */
static int64_t audio_played_frames(app *a)
{
  SDL_LockAudioStream(a->stream);
  const int64_t put = paudio_position(&a->audio);
  const int64_t queued = SDL_GetAudioStreamQueued(a->stream) / (int)(2 * sizeof(float));
  SDL_UnlockAudioStream(a->stream);
  const int64_t played = put - queued - (int64_t)a->device_latency_frames + (int64_t)(a->opt.device_lead_ms * SONG_RATE / 1000.0); /* the lead: a test hook */
  return played < 0 ? 0 : played;
}

/* Where the song is to be heard from: the sound is told, what the device still holds of the old position is thrown away. */
static void audio_seek(app *a, int64_t sample)
{
  if (!a->stream) return;
  SDL_LockAudioStream(a->stream);
  paudio_seek_sample(&a->audio, sample);
  SDL_ClearAudioStream(a->stream);
  SDL_UnlockAudioStream(a->stream);
}

static void audio_set_playing(app *a, int playing, int paused)
{
  if (!a->stream) return;
  SDL_LockAudioStream(a->stream);
  paudio_play(&a->audio, playing);
  paudio_set_paused(&a->audio, paused);
  SDL_UnlockAudioStream(a->stream);
}

/* ---- the loading screen ---- */

static void draw_bar(app *a, double fraction)
{
  const pview_rect r = a->plan.present;
  const int w = r.x1 - r.x0, h = r.y1 - r.y0;
  const int bw = w / 2, bh = h / 60 > 4 ? h / 60 : 4;
  const int x0 = r.x0 + (w - bw) / 2, y0 = r.y0 + (h - bh) / 2;
  glr_clear_window(a->renderer, BAR_RGB[0], BAR_RGB[1], BAR_RGB[2], 1.0f);
  glr_clear_rect(a->renderer, x0 - 2, y0 - 2, x0 + bw + 2, y0 + bh + 2, 0.25f, 0.25f, 0.25f, 1.0f);
  glr_clear_rect(a->renderer, x0, y0, x0 + bw, y0 + bh, 0.0f, 0.0f, 0.0f, 1.0f);
  const int filled = (int)((double)bw * (fraction < 0.0 ? 0.0 : fraction > 1.0 ? 1.0 : fraction));
  if (filled > 0) glr_clear_rect(a->renderer, x0, y0, x0 + filled, y0 + bh, 0.95f, 0.60f, 0.15f, 1.0f);
}

#if defined(__EMSCRIPTEN__)
/* the page shows its own bar and text: Module.onProgress(fraction, what) and Module.onPlaying() */
static void web_progress(double fraction, const char *what)
{
  EM_ASM(
    {
      if (Module.onProgress) Module.onProgress($0, UTF8ToString($1));
    },
    fraction, what);
}
/* the AudioContext of SDL's backend: the browser starts it only after a user gesture */
// clang-format off: the formatter does not know JavaScript (it splits `===`)
static int web_audio_running(void)
{
  return EM_ASM_INT({
    const s = Module['SDL3'];
    return (s && s.audioContext && s.audioContext.state === 'running') ? 1 : 0;
  });
}
// clang-format on
#endif

static void set_title(app *a, const char *text)
{
#if !defined(__EMSCRIPTEN__)
  if (a->window) SDL_SetWindowTitle(a->window, text);
#else
  (void)a;
  (void)text;
#endif
}

/* ---- memory ---- */

/* the memory the player holds: the peak resident set natively, the WebAssembly heap (it only grows) on the web */
static const char *const memory_what =
#if defined(__EMSCRIPTEN__)
  "WebAssembly heap, which only grows";
#else
  "resident set now";
#endif

/* the memory the player holds now: the resident set natively (/proc), the WebAssembly heap (it only grows, so it is also its peak) on the web */
static double memory_mb(void)
{
#if defined(__EMSCRIPTEN__)
  return (double)emscripten_get_heap_size() / (1024.0 * 1024.0);
#else
  long pages = 0, resident = 0;
  FILE *f = fopen("/proc/self/statm", "r");
  if (f) {
    if (fscanf(f, "%ld %ld", &pages, &resident) != 2) resident = 0;
    fclose(f);
  }
  return resident > 0 ? (double)resident * (double)sysconf(_SC_PAGESIZE) / (1024.0 * 1024.0) : 0.0;
#endif
}

/* the most it has held: the resident set's high-water mark (the web heap never shrinks) */
static double memory_peak_mb(void)
{
#if defined(__EMSCRIPTEN__)
  return memory_mb();
#else
  struct rusage ru;
  return getrusage(RUSAGE_SELF, &ru) == 0 ? (double)ru.ru_maxrss / 1024.0 : 0.0; /* kilobytes on Linux */
#endif
}

/* ---- the live run ---- */

static double length_seconds(const app *a) { return (double)a->doc->options.beats / ((double)a->doc->options.beats_per_second / 65536.0); }

/* from the first frame of the demo (or --time) on: the clock starts here, the song with it */
static void begin_play(app *a)
{
  const uint64_t now = SDL_GetTicksNS();
  const int64_t from = a->opt.time > 0.0 ? (int64_t)(a->opt.time * SONG_RATE) : 0;
  a->play_started_ns = a->play_first_ns = now;
  a->wall_base = from;
  a->sample = a->last_clock = from;
  pclock_init(&a->clock, SONG_RATE, CLOCK_EXTRAPOLATE_MS);
  pclock_reset(&a->clock, from, now);
  pclock_set_running(&a->clock, 1, now);
  if (a->stream) {
    SDL_LockAudioStream(a->stream);
    paudio_seek_sample(&a->audio, from);
    SDL_ClearAudioStream(a->stream);
    paudio_play(&a->audio, 1);
    SDL_UnlockAudioStream(a->stream);
  }
  a->ph = PH_PLAY;
#if defined(__EMSCRIPTEN__)
  EM_ASM({
    if (Module.onPlaying) Module.onPlaying();
  });
#endif
}

static void restart_demo(app *a) /* --loop: the end of the demo is the start of the next run */
{
  const uint64_t now = SDL_GetTicksNS();
  a->play_started_ns = now;
  a->wall_base = 0;
  a->sample = a->last_clock = 0;
  pclock_reset(&a->clock, 0, now);
  pclock_set_running(&a->clock, 1, now);
  audio_seek(a, 0);
  audio_set_playing(a, 1, 0);
}

static void set_paused(app *a, int paused)
{
  if (a->ph != PH_PLAY || paused == a->paused) return;
  const uint64_t now = SDL_GetTicksNS();
  if (paused) {
    const int64_t at = pclock_now(&a->clock, now);
    pclock_set_running(&a->clock, 0, now);
    if (a->stream) { /* the sound goes back to the picture, so that resuming loses and repeats nothing */
      audio_set_playing(a, 1, 1);
      audio_seek(a, at);
    }
    a->sample = at;
  } else {
    a->play_started_ns = now;
    a->wall_base = a->sample;
    pclock_reset(&a->clock, a->sample, now);
    pclock_set_running(&a->clock, 1, now);
    audio_set_playing(a, 1, 0);
  }
  a->paused = paused;
}

/* 'j' of the original: one second ahead (MusicPlayer.Skip(SampleRate)) */
static void skip_ahead(app *a)
{
  if (a->ph != PH_PLAY) return;
  const uint64_t now = SDL_GetTicksNS();
  int64_t to = (a->paused ? a->sample : pclock_now(&a->clock, now)) + SONG_RATE;
  const int64_t end = (int64_t)(length_seconds(a) * SONG_RATE);
  if (to > end) to = end;
  a->sample = a->last_clock = to;
  a->play_started_ns = now;
  a->wall_base = to;
  pclock_reset(&a->clock, to, now);
  audio_seek(a, to);
}

static void note_frame_time(app *a, uint64_t now)
{
  if (a->last_frame_ns && a->n_frame_ms < FRAME_TIMES) a->frame_ms[a->n_frame_ms++] = (double)(now - a->last_frame_ns) / 1e6;
  a->last_frame_ns = now;
}

static int cmp_double(const void *x, const void *y)
{
  const double a = *(const double *)x, b = *(const double *)y;
  return a < b ? -1 : a > b;
}

static void print_stats(const app *a)
{
  if (a->n_frame_ms < 2) return;
  double *v = (double *)malloc(sizeof(double) * a->n_frame_ms);
  if (!v) return;
  memcpy(v, a->frame_ms, sizeof(double) * a->n_frame_ms);
  qsort(v, a->n_frame_ms, sizeof(double), cmp_double);
  printf("cube: frame time (the first %u frames of the demo): median %.2f ms, 95%% %.2f ms, worst %.2f ms\n", a->n_frame_ms, v[a->n_frame_ms / 2],
         v[(size_t)((double)a->n_frame_ms * 0.95)], v[a->n_frame_ms - 1]);
  free(v);
}

/* pload's clock: a wrapper with the signature it wants (calling SDL_GetTicksNS through another function type traps in WebAssembly) */
static uint64_t ticks_ns(void *user)
{
  (void)user;
  return SDL_GetTicksNS();
}

/* one frame of the loading phase: a slice of work and the bar */
static void loading_frame(app *a)
{
  if (a->ph == PH_LOADING) {
    const pload_result r = pload_step(a->loader, LOAD_SLICE_NS, ticks_ns, NULL);
    a->bar = pload_progress(a->loader) * 0.5; /* loading is half the bar, the warm-up the rest: natively 0.65 s and 0.3 s, in software WebGL 0.7 s and 9 s */
    if (r == PLOAD_ERROR) {
      fprintf(stderr, "cube: %s\n", pload_error(a->loader));
      a->quit = 1;
      a->rc = 1;
      return;
    }
    if (r == PLOAD_DONE) {
      a->load_done_ns = SDL_GetTicksNS();
      adopt_loaded(a);
      if (create_drawer(a)) {
        a->quit = 1;
        a->rc = 1;
        return;
      }
      if (ensure_target(a)) {
        a->quit = 1;
        a->rc = 1;
        return;
      }
      a->warm_total = warmup_beats(a);
      a->warm_next = 0;
      rd_upload_textures(a->drawer, a->doc, pload_marks(a->loader));                 /* every texture of the production, whichever frames show it */
      if (a->opt.lose_meshes) mop_drop_geometry(a->meshes, keep_mesh_cb, a->drawer); /* the test hook: nothing left to upload */
      a->ph = PH_WARMUP;
    }
  } else if (a->ph == PH_WARMUP) {
    const uint64_t begin = SDL_GetTicksNS();
    do {
      if (a->warm_next < a->warm_total && warmup_one(a, a->warm_next++)) {
        a->quit = 1;
        a->rc = 1;
        return;
      }
    } while (a->warm_next < a->warm_total && SDL_GetTicksNS() - begin < WARMUP_SLICE_NS);
    a->bar = 0.5 + 0.5 * (double)a->warm_next / (double)(a->warm_total ? a->warm_total : 1);
    if (a->warm_next >= a->warm_total) {
      rd_poll_errors(a->drawer);
      a->warm_done_ns = SDL_GetTicksNS();
      a->programs_after_warmup = rd_get_stats(a->drawer)->programs;
      /* the geometry is on the GPU: what the CPU still holds of the meshes (357 MB) is not needed any more; the drawer keeps which clusters have faces */
      if (!a->opt.keep_meshes) a->mesh_bytes_freed = mop_drop_geometry(a->meshes, keep_mesh_cb, a->drawer);
      printf("cube: memory after the warm-up: %.0f MB (%s), %.0f MB of mesh data freed\n", memory_mb(), memory_what,
             (double)a->mesh_bytes_freed / (1024.0 * 1024.0));
      a->bar = 1.0;
      a->ph = PH_AUDIO_WAIT;
    }
  }
  draw_bar(a, a->bar);
#if defined(__EMSCRIPTEN__)
  web_progress(a->bar, a->ph == PH_LOADING ? pload_stage_name(pload_current(a->loader)) : "warming up");
#endif
}

/* Pushes the key the way the window system would. */
static void push_key(SDL_Keycode key)
{
  SDL_Event e;
  SDL_zero(e);
  e.type = SDL_EVENT_KEY_DOWN;
  e.key.key = key;
  SDL_PushEvent(&e);
}

static int check_fail(app *a, const char *what, double got, double want)
{
  fprintf(stderr, "self-check: %s (%.3f, expected %.3f)\n", what, got, want);
  a->violations++;
  return 0;
}

/* The scripted part of --self-check: the keys of the original player must do what they say. Times are wall seconds since the demo started. */
static void self_check_scenario(app *a, uint64_t now)
{
  const double t = (double)(now - a->play_started_ns) / 1e9;
  switch (a->check_step) {
  case 0: /* 3 s in: pause */
    if (t >= 3.0 && !a->paused) {
      push_key(SDLK_SPACE);
      a->check_step = 1;
    }
    break;
  case 1: /* the pause has been taken: note where the demo is and when */
    if (a->paused) {
      a->check_mark = a->sample;
      a->check_mark_ns = now;
      a->check_step = 2;
    }
    break;
  case 2: /* 1.5 s of pause: the demo clock must not have moved; then resume */
    if (now - a->check_mark_ns >= 1500000000ull) {
      if (a->sample != a->check_mark) check_fail(a, "the clock moved while paused (frames)", (double)a->sample, (double)a->check_mark);
      push_key(SDLK_SPACE);
      a->check_step = 3;
    }
    break;
  case 3: /* resumed: 1 s later the clock has advanced by about a second, not by the 1.5 s of the pause */
    if (!a->paused) {
      a->check_mark = a->sample;
      a->check_mark_ns = now;
      a->check_step = 4;
    }
    break;
  case 4:
    if (now - a->check_mark_ns >= 1000000000ull) {
      const double advanced = (double)(a->sample - a->check_mark) / SONG_RATE, wall = (double)(now - a->check_mark_ns) / 1e9;
      if (advanced < wall - 0.25 || advanced > wall + 0.05) check_fail(a, "after the pause the clock did not advance with the wall (seconds)", advanced, wall);
      push_key(SDLK_J);
      a->check_mark = a->sample;
      a->check_mark_ns = now;
      a->check_step = 5;
    }
    break;
  case 5: /* 'j': one second ahead, at once */
    if (a->sample >= a->check_mark + SONG_RATE / 2 || now - a->check_mark_ns > 500000000ull) {
      const double jumped = (double)(a->sample - a->check_mark) / SONG_RATE;
      if (jumped < 0.95 || jumped > 1.25) check_fail(a, "'j' did not jump one second (seconds)", jumped, 1.0);
      a->check_step = 6;
    }
    break;
  default: break;
  }
}

static void live_frame(app *a)
{
  SDL_Event e;
  while (SDL_PollEvent(&e)) {
    if (e.type == SDL_EVENT_QUIT)
      a->quit = 1;
    else if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE)
      a->quit = 1;
    else if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_F && !e.key.repeat)
      SDL_SetWindowFullscreen(a->window, !(SDL_GetWindowFlags(a->window) & SDL_WINDOW_FULLSCREEN));
    else if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_SPACE && !e.key.repeat)
      set_paused(a, !a->paused);
    else if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_J)
      skip_ahead(a);
    else if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
      fit(a);
  }
  const uint64_t now = SDL_GetTicksNS();
  if (a->opt.exit_after >= 0 && (double)(now - a->start_ns) / 1e9 >= a->opt.exit_after) a->quit = 1;
  if (a->quit) return;

  if (a->ph == PH_LOADING || a->ph == PH_WARMUP) {
    loading_frame(a);
    SDL_GL_SwapWindow(a->window);
    return;
  }
  if (a->ph == PH_AUDIO_WAIT) {
    /* the sound opens here, after the loading: the device and its first callbacks must not run while the page is busy (and on the web the
       browser starts it only after a gesture, SDL's backend discards what it is given until then: the demo must not start before) */
    if (!a->have_audio && !a->stream) {
      const char *why = "";
      if (audio_open(a, &why)) {
        a->have_audio = 1;
        paudio_init(&a->audio, SONG_RATE);
        size_t song_size = 0;
        const uint8_t *song = pload_song(a->loader, &song_size);
        const ogg_result res = paudio_open(&a->audio, song, song_size, 0);
        if (res != OGG_OK) {
          fprintf(stderr, "cube: the soundtrack does not play: %s; running without sound\n", ogg_result_string(res));
          SDL_DestroyAudioStream(a->stream);
          a->stream = NULL;
          a->have_audio = 0;
        }
      } else {
        fprintf(stderr, "cube: no sound (%s); the demo runs on the wall clock\n", why);
        a->have_audio = -1;
      }
    }
#if defined(__EMSCRIPTEN__)
    if (a->stream && !web_audio_running()) {
      web_progress(1.0, "click or press a key to start the sound");
      draw_bar(a, 1.0);
      SDL_GL_SwapWindow(a->window);
      return;
    }
#endif
    begin_play(a);
  }

  /* the demo clock */
  int64_t clock, device_clock;
  uint64_t sampled;
  if (a->paused) {
    clock = device_clock = a->sample;
    sampled = SDL_GetTicksNS();
  } else if (a->stream) {
    pclock_report(&a->clock, audio_played_frames(a), SDL_GetTicksNS());
    sampled = SDL_GetTicksNS();
    clock = device_clock = pclock_now(&a->clock, sampled);
    /* SDL3 reports one device buffer of output latency, a real device holds more (PipeWire: about 70 ms measured here, in a burst when the stream
       starts), so "put - queued - latency" overstates what has been heard. What is certain: a sound cannot be heard before it was queued, so the
       demo never runs ahead of the wall time since the sound started. In steady state that makes the picture follow the wall, and the sound
       whenever the device falls behind (a stall, a device that runs slow); the remaining offset is the start latency of the device, tens of ms. */
    const int64_t wall_now = a->wall_base + (int64_t)((double)(sampled - a->play_started_ns) * SONG_RATE / 1e9);
    if (clock > wall_now) clock = wall_now;
  } else {
    sampled = SDL_GetTicksNS();
    clock = device_clock = a->wall_base + (int64_t)((double)(sampled - a->play_started_ns) * SONG_RATE / 1e9);
  }
  if (a->opt.self_check && !a->paused) {
    /* what a viewer notices: the picture must not run ahead of the sound, never go back, and not lag behind it by more than a few frames */
    const int64_t wall = a->wall_base + (int64_t)((double)(sampled - a->play_started_ns) * SONG_RATE / 1e9);
    const int64_t slack = SONG_RATE / 1000 + (a->dummy_audio ? 4 * SONG_RATE / 1000 : (int64_t)a->device_latency_frames);
    if (clock < a->last_clock && a->violations++ < 5)
      fprintf(stderr, "self-check: the clock went backwards %lld -> %lld\n", (long long)a->last_clock, (long long)clock);
    if (device_clock - wall > a->max_device_lead) a->max_device_lead = device_clock - wall;
    if (clock - wall > a->max_lead) a->max_lead = clock - wall;
    if (wall - clock > a->max_lag) a->max_lag = wall - clock;
    /* the dummy driver sleeps 10 ms per buffer and overshoots by 0.6%: the sound itself runs slow there, and the picture follows the sound */
#if defined(__EMSCRIPTEN__)
    const int64_t start_lag = SONG_RATE; /* Web Audio starts 0.3 s late: the buffers of the script node and of the context */
#else
    const int64_t start_lag = SONG_RATE / 4;
#endif
    const int64_t lag_allowed = start_lag + (int64_t)((double)(sampled - a->play_started_ns) / 1e9 * SONG_RATE * 0.012);
    if (wall - clock > lag_allowed && a->violations++ < 5)
      fprintf(stderr, "self-check: the clock lags the wall by %lld frames (allowed %lld)\n", (long long)(wall - clock), (long long)lag_allowed);
    if (clock > wall + slack && a->violations++ < 5)
      fprintf(stderr, "self-check: the clock leads the wall by %lld frames (allowed %lld)\n", (long long)(clock - wall), (long long)slack);
  }
  a->last_clock = clock;
  if (clock > a->sample) a->sample = clock;
  if (a->opt.self_check) self_check_scenario(a, sampled);

  const int32_t beats = ptime_beats_of_ms(ptime_ms_of_sample(a->sample, SONG_RATE), a->doc->options.beats_per_second, a->doc->options.beat_start);
  if (ptime_over(beats, a->doc->options.beats)) {
    a->ended = 1;
    if (a->opt.loop) {
      restart_demo(a);
    } else {
      a->quit = 1;
      return;
    }
  }
  glr_clear_window(a->renderer, BAR_RGB[0], BAR_RGB[1], BAR_RGB[2], 1.0f);
  if (render_demo(a, beats)) {
    a->quit = 1;
    a->rc = 1;
    return;
  }
  rd_present(a->drawer, a->win_w, a->win_h, a->plan.present.x0, a->plan.present.y0, a->plan.present.x1, a->plan.present.y1);
  SDL_GL_SwapWindow(a->window);
  note_frame_time(a, now);
  a->frames++;
  a->title_frames++;
  if (now - a->last_title_ns >= 1000000000ull) {
    char title[96];
    snprintf(title, sizeof title, CUBE_TITLE " - %.0f fps - %d:%02d", (double)a->title_frames * 1e9 / (double)(now - a->last_title_ns),
             (int)(a->sample / SONG_RATE / 60), (int)(a->sample / SONG_RATE % 60));
    set_title(a, title);
    a->title_frames = 0;
    a->last_title_ns = now;
  }
}

/* what the live run says when it is over (the native end of main() and the web's last frame): the numbers, and whether the self-check passed */
static int report_end(app *a)
{
  int failed = 0;
  if (a->frames) {
    const double secs = (double)(SDL_GetTicksNS() - a->play_first_ns) / 1e9;
    printf("cube: %llu frames in %.2f s (%.1f frames/s)\n", (unsigned long long)a->frames, secs, secs > 0 ? (double)a->frames / secs : 0.0);
    print_stats(a);
  }
  if (a->load_done_ns) {
    printf("cube: loading %.0f ms (document, textures, meshes, graph; slices of %llu ms), warm-up %.0f ms, %u programs compiled by it, %u at the end\n",
           (double)(a->load_done_ns - a->load_started_ns) / 1e6, (unsigned long long)(LOAD_SLICE_NS / 1000000ull),
           a->warm_done_ns ? (double)(a->warm_done_ns - a->load_done_ns) / 1e6 : 0.0, a->programs_after_warmup,
           a->drawer ? rd_get_stats(a->drawer)->programs : 0);
    if (a->ph == PH_PLAY) {
      /* the stages of the load, measured by pload on its own clock */
      printf("cube: load stages:");
      for (int st = 0; st < PLOAD_S_COUNT; st++)
        printf(" %s %.0f ms;", pload_stage_name((pload_stage)st), (double)pload_stage_ns(a->loader, (pload_stage)st) / 1e6);
      printf(" longest step %.0f ms\n", (double)pload_longest_step_ns(a->loader) / 1e6);
    }
  }
  if (a->frames) printf("cube: memory at the end: %.0f MB (%s), peak %.0f MB\n", memory_mb(), memory_what, memory_peak_mb());
  if (a->drawer) {
    rd_poll_errors(a->drawer);
    const rd_stats *rs = rd_get_stats(a->drawer);
    printf("cube: drawer: %u programs, %u geometries, %u textures, %u clusters without usable geometry, %u GL errors; %.0f MB of geometry on the GPU\n",
           rs->programs, rs->geometries, rs->textures, rs->geometry_lost, rs->gl_errors, (double)rs->geometry_bytes / (1024.0 * 1024.0));
    if (rs->geometry_lost || rs->gl_errors) failed = 1;
  }
  if (a->opt.self_check) {
    const double played = a->play_first_ns ? (double)(SDL_GetTicksNS() - a->play_first_ns) / 1e9 : 0.0;
    const int scenario = a->check_step == 6;
    const int ok = a->violations == 0 && a->ph == PH_PLAY && (scenario || (played < 12.0 && !a->ended));
    printf("self-check: %s: %d violations, the clock led the wall by at most %.1f ms and lagged it by at most %.1f ms (the device alone claimed to lead by "
           "%.1f ms), %s; pause, resume and 'j' %s\n",
           ok ? "ok" : "FAILED", a->violations, (double)a->max_lead * 1000.0 / SONG_RATE, (double)a->max_lag * 1000.0 / SONG_RATE,
           (double)a->max_device_lead * 1000.0 / SONG_RATE, a->ended ? "the demo played to its end" : "stopped before the end",
           scenario ? "checked" : "not reached (the run was too short)");
    if (!ok) failed = 1;
  }
  return failed;
}

#if defined(__EMSCRIPTEN__)
static void web_frame(void *arg)
{
  app *a = (app *)arg;
  live_frame(a);
  if (!a->quit) return;
  emscripten_cancel_main_loop();
  const int failed = report_end(a) || a->rc;
  EM_ASM(
    {
      if (Module.onEnded) Module.onEnded($0);
    },
    failed);
}
#endif

static int run_live(app *a)
{
  fit(a);
  a->start_ns = SDL_GetTicksNS();
  a->load_started_ns = a->start_ns;
  a->ph = PH_LOADING;
  printf("cube: window %dx%d, render %dx%d%s\n", a->win_w, a->win_h, a->plan.render_width, a->plan.render_height,
         a->opt.native_resolution ? " (native resolution)" : "");
#if defined(__EMSCRIPTEN__)
  emscripten_set_main_loop_arg(web_frame, a, 0, 1); /* does not return */
  return 0;
#else
  while (!a->quit) live_frame(a);
  return 0;
#endif
}

int main(int argc, char **argv)
{
  app *a = (app *)calloc(1, sizeof *a);
  if (!a) return fail("out of memory", NULL);
  int rc = 1;
  char error[256];
  char text[4096];
  if (!poptions_parse(argc, argv, &a->opt, error, sizeof error)) {
    poptions_usage(text, sizeof text, argv[0]);
    fprintf(stderr, "cube: %s\n%s", error, text);
    free(a);
    return 2;
  }
  if (a->opt.help) {
    poptions_usage(text, sizeof text, argv[0]);
    fputs(text, stdout);
    free(a);
    return 0;
  }
  if (a->opt.version) {
    printf(CUBE_TITLE " player, version " CUBE_VERSION_STRING "\n");
    free(a);
    return 0;
  }
  if (a->opt.licences) {
    const int ok = pcredits_print(stdout, player_licenses, player_n_licenses);
    free(a);
    return ok ? 0 : 1;
  }
  const char *tried = NULL;
  if (!a->opt.gl_info) { /* the data first: a missing or damaged package is reported without a display */
    if (!load_pak(a, &tried)) {
      rc = fail("cannot read the data package", tried);
      goto done;
    }
    const pak_result pr = pak_open(&a->package, a->pak_bytes, a->pak_size);
    if (pr != PAK_OK) {
      rc = fail("data package", pak_result_string(pr));
      goto done;
    }
    if (!pak_find(&a->package, PLOAD_DOCUMENT_NAME) || !pak_find(&a->package, PLOAD_SONG_NAME)) {
      rc = fail("data package", "the document or the music is missing: this is not the package of fr-062");
      goto done;
    }
    if (a->opt.smoke) { /* the smoke test and the picture options load in one go, before any window; the live run loads in slices behind its loading bar */
      if (load_all(a)) {
        rc = 1;
        goto done;
      }
    } else {
      a->loader = pload_new(&a->package);
      if (!a->loader) {
        rc = fail("out of memory", NULL);
        goto done;
      }
    }
  }
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    rc = fail("SDL", SDL_GetError());
    goto done;
  }
  if (create_window(a) || create_renderer(a)) goto done;
  if (a->opt.gl_info) {
    char out[2048];
    glr_format_caps(glr_get_caps(a->renderer), out, sizeof out);
    fputs(out, stdout);
    char report[1024];
    const int unmet = glr_requirements(glr_get_caps(a->renderer), report, sizeof report);
    fputs(report, stdout);
    printf("requirements: %s\n", unmet ? "NOT met" : "met");
    rc = 0;
    goto done;
  }
  {
    char report[1024];
    if (glr_requirements(glr_get_caps(a->renderer), report, sizeof report) && !a->opt.smoke) {
      rc = fail("this driver cannot run the production", NULL);
      fputs(report, stderr);
      goto done;
    }
  }
  if (a->opt.smoke) {
    rc = run_smoke(a);
    goto done;
  }
  rc = run_live(a);
  if (a->rc) rc = a->rc;
  if (report_end(a)) rc = 1;

done:
  if (a->stream) SDL_DestroyAudioStream(a->stream); /* stops the callback before paudio goes away */
  paudio_destroy(&a->audio);
  rd_free(a->drawer);
  mg_ctx_free(a->mg);
  if (a->renderer) glr_destroy(a->renderer);
  pload_free(a->loader); /* the graph, the meshes, the bitmaps and the document are its */
  pak_close(&a->package);
  free(a->pak_bytes);
  if (a->gl) SDL_GL_DestroyContext(a->gl);
  if (a->window) SDL_DestroyWindow(a->window);
  SDL_Quit();
#if defined(__EMSCRIPTEN__)
  if (a->opt.smoke || a->opt.gl_info)
    EM_ASM(
      {
        if (Module.onEnded) Module.onEnded($0);
      },
      rc); /* the page is told, as at the end of the live loop */
#endif
  free(a);
  return rc;
}
