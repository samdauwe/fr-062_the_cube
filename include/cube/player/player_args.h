/* player_args.h - the command line of the cube player, SDL-free so that it can be tested headless.
 *
 *   #define PLAYER_ARGS_IMPLEMENTATION in exactly one source file.
 *
 * poptions_parse() fills a poptions or explains in `error` what is wrong with the arguments (unknown option, missing or malformed value);
 * nothing is printed and nothing is exited here.
 *
 * The resolution follows the original selector dialog: "Resolution" is both the size of the window and the size the picture is rendered
 * at (the picture, of the document's 16:9 aspect, is fitted into the window, see player_view.h). Two options deviate from that:
 *   --window-size WxH       the window differs from the render resolution (the picture is scaled to it)
 *   --native-resolution     render at the window's own pixel size, whatever it is (and follow it when it is resized)
 * The web page offers the second as a check box; it passes the same option.
 */
#ifndef PLAYER_ARGS_H
#define PLAYER_ARGS_H

#include <stddef.h>

#ifndef PLAYER_ARGS_API
#ifdef PLAYER_ARGS_STATIC
#define PLAYER_ARGS_API static
#else
#define PLAYER_ARGS_API extern
#endif
#endif

#define PTIMES_MAX 64

typedef struct poptions {
  const char *pak_path;        /* --pak PATH; NULL: assets/fr-062.pak next to the executable (embedded on the web) */
  int res_width, res_height;   /* --resolution WxH (alias --size): the original's "Resolution"; default 1280x720 */
  int win_width, win_height;   /* --window-size WxH; 0: the same as the resolution */
  int native_resolution;       /* --native-resolution: render at the window's pixel size */
  int fullscreen;              /* --fullscreen */
  int vsync;                   /* 1; --no-vsync clears it (the original's "Wait for VSync" is on by default) */
  int loop;                    /* --loop: play again when the demo is over (the original's "Loop Demo") */
  int smoke;                   /* --smoke: create the context, draw one frame, check it, exit (headless self-test) */
  int gl_info;                 /* --gl-info: print the OpenGL capabilities and exit */
  int licences;                /* --licenses: print the credits and licences and exit */
  int version;                 /* --version */
  int help;                    /* --help */
  double exit_after;           /* --exit-after SECONDS: leave after that wall time; < 0: never */
  const char *screenshot_path; /* --screenshot PATH.ppm: write the last picture of the run (smoke) */
  double time; /* --time SECONDS: the demo time of the picture (smoke) or where the live run starts; < 0: the start of the demo (smoke renders a few times) */
  const char *picture_path; /* --picture PATH.ppm: write the demo's picture at --time (smoke) */
  unsigned fx_off;          /* --no-fx LIST: bit 1 bloom, 2 SSAO, 4 depth of field, 8 the 2D layers (a debugging switch: the picture without them) */
  int fx_selftest;  /* --fx-selftest: run every post-effect material on random input and compare with the original's HLSL evaluated in software (smoke) */
  double scale;     /* --scale F: render at F times the resolution (0.1 .. 4, default 1) and scale the picture to the window */
  int bench;        /* --bench: after the warm-up draw the demo at --sweep steps with the GPU waited for, and print the frame times by part (smoke) */
  int
    z_solid_slicer; /* --z-solid-slicer: reproduce the reference recording where it differs from the original's shaders: the sin-mode sphere slicer cuts no holes in the depth pass (SSAO of the 28..40 s scene) */
  int
    lose_meshes; /* --lose-meshes: a test hook: free the meshes' faces BEFORE the warm-up, so that every draw loses its geometry: the run must say so and fail */
  int keep_meshes; /* --keep-meshes: do not free the meshes' CPU data after the warm-up (the geometry is on the GPU by then); for comparing memory */
  int no_audio;    /* --no-audio: no sound device; the demo runs on the wall clock (the original's player does the same without a music file) */
  int
    self_check; /* --self-check: a live run that checks its own clock (never backwards, never ahead of the sound, at the wall's pace) and exits non-zero on a violation */
  double
    device_lead_ms; /* --simulate-device-lead MS: a test hook: the sound device over-reports what it has played by that much, like a real device does (self-check) */
  int
    seek_check; /* --seek-check: draw the --times pictures forwards, backwards and shuffled; every picture must equal the first one drawn at that time (smoke) */
  double times[PTIMES_MAX]; /* --times T1,T2,...: demo seconds, strictly increasing, drawn in one run (smoke); with --picture-dir the pictures are written */
  int n_times;
  double sweep_step;        /* --sweep SECONDS: after the warm-up, draw the whole demo at that step and report what had to be made late (smoke); 0: off */
  const char *picture_dir;  /* --picture-dir DIR: where --times writes cube_t<seconds>.ppm */
  int compile_all; /* --compile-all: also make and compile the programs of every material under every light-environment setup the tests grid covers (smoke) */
} poptions;

/* Returns 1 on success; 0 with a message in `error` (error_size > 0). argv[0] is skipped; the strings are not copied. */
PLAYER_ARGS_API int poptions_parse(int argc, char **argv, poptions *o, char *error, size_t error_size);
/* The defaults (what poptions_parse starts from). */
PLAYER_ARGS_API void poptions_defaults(poptions *o);
/* "WxH" (or "WXH") with both numbers in [16, CUBE_MAX_DIMENSION]: returns 1 and sets *w, *h; otherwise 0. */
PLAYER_ARGS_API int poptions_parse_size(const char *text, int *w, int *h);
/* Writes the usage text into `out`; returns the length it would have (snprintf semantics). */
PLAYER_ARGS_API size_t poptions_usage(char *out, size_t out_size, const char *argv0);
/* "bloom,ssao,dof,layers" (any of them, or "all"; commas only) to the bit mask of --no-fx: 1 if the list is good, else 0 and *mask is not written. */
PLAYER_ARGS_API int poptions_parse_fx(const char *list, unsigned *mask);
/* The window size the options ask for (the resolution unless --window-size was given). */
PLAYER_ARGS_API void poptions_window_size(const poptions *o, int *w, int *h);

#ifdef PLAYER_ARGS_IMPLEMENTATION

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../cube.h"

PLAYER_ARGS_API void poptions_defaults(poptions *o)
{
  memset(o, 0, sizeof *o);
  o->res_width = CUBE_DEFAULT_WIDTH;
  o->res_height = CUBE_DEFAULT_HEIGHT;
  o->vsync = 1;
  o->exit_after = -1.0;
  o->time = -1.0;
  o->scale = 1.0;
}

PLAYER_ARGS_API void poptions_window_size(const poptions *o, int *w, int *h)
{
  *w = o->win_width > 0 ? o->win_width : o->res_width;
  *h = o->win_height > 0 ? o->win_height : o->res_height;
}

static int player_args__int(const char *s, const char **end, long *v)
{
  if (*s < '0' || *s > '9') return 0; /* no sign, no blanks: strtol would take them */
  errno = 0;
  char *e = NULL;
  const long x = strtol(s, &e, 10);
  if (errno || e == s || x > 0x7fffffffL) return 0;
  *v = x;
  *end = e;
  return 1;
}

PLAYER_ARGS_API int poptions_parse_size(const char *text, int *w, int *h)
{
  long a = 0, b = 0;
  const char *p = text;
  if (!text || !player_args__int(p, &p, &a)) return 0;
  if (*p != 'x' && *p != 'X') return 0;
  p++;
  if (!player_args__int(p, &p, &b) || *p) return 0;
  if (a < 16 || b < 16 || a > CUBE_MAX_DIMENSION || b > CUBE_MAX_DIMENSION) return 0;
  *w = (int)a;
  *h = (int)b;
  return 1;
}

static int player_args__seconds(const char *s, double *v)
{
  if (!s || !*s) return 0;
  errno = 0;
  char *e = NULL;
  const double x = strtod(s, &e);
  if (errno || *e || e == s || !(x >= 0.0) || x > 1e9) return 0; /* also rejects nan */
  *v = x;
  return 1;
}

static int player_args__fail(char *error, size_t n, const char *fmt, const char *a)
{
  if (n) snprintf(error, n, fmt, a);
  return 0;
}

PLAYER_ARGS_API int poptions_parse_fx(const char *list, unsigned *mask)
{
  static const struct {
    const char *name;
    unsigned bit;
  } names[] = { { "bloom", 1u }, { "ssao", 2u }, { "dof", 4u }, { "layers", 8u }, { "all", 15u } };
  unsigned m = 0;
  const char *p = list;
  if (!p || !*p) return 0;
  while (*p) {
    const char *e = p;
    while (*e && *e != ',') e++;
    int found = 0;
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
      const size_t n = strlen(names[i].name);
      if ((size_t)(e - p) == n && !strncmp(p, names[i].name, n)) {
        m |= names[i].bit;
        found = 1;
      }
    }
    if (!found) return 0;
    p = *e ? e + 1 : e;
    if (!*e) break;
    if (!*p) return 0; /* a trailing comma */
  }
  *mask = m;
  return 1;
}

PLAYER_ARGS_API int poptions_parse(int argc, char **argv, poptions *o, char *error, size_t error_size)
{
  poptions_defaults(o);
  if (error_size) error[0] = 0;
  for (int i = 1; i < argc; i++) {
    const char *a = argv[i];
    const char *value = NULL;
#define PA_VALUE() (i + 1 < argc ? (value = argv[++i]) : (player_args__fail(error, error_size, "%s needs a value", a), (const char *)NULL))
    if (!strcmp(a, "--help") || !strcmp(a, "-h"))
      o->help = 1;
    else if (!strcmp(a, "--version"))
      o->version = 1;
    else if (!strcmp(a, "--licenses") || !strcmp(a, "--licences"))
      o->licences = 1;
    else if (!strcmp(a, "--gl-info"))
      o->gl_info = 1;
    else if (!strcmp(a, "--smoke"))
      o->smoke = 1;
    else if (!strcmp(a, "--fullscreen"))
      o->fullscreen = 1;
    else if (!strcmp(a, "--no-vsync"))
      o->vsync = 0;
    else if (!strcmp(a, "--loop"))
      o->loop = 1;
    else if (!strcmp(a, "--native-resolution"))
      o->native_resolution = 1;
    else if (!strcmp(a, "--resolution") || !strcmp(a, "--size")) {
      if (!PA_VALUE()) return 0;
      if (!poptions_parse_size(value, &o->res_width, &o->res_height))
        return player_args__fail(error, error_size, "%s is not a size (WxH, each 16..8192)", value);
    } else if (!strcmp(a, "--window-size")) {
      if (!PA_VALUE()) return 0;
      if (!poptions_parse_size(value, &o->win_width, &o->win_height))
        return player_args__fail(error, error_size, "%s is not a size (WxH, each 16..8192)", value);
    } else if (!strcmp(a, "--pak")) {
      if (!PA_VALUE()) return 0;
      o->pak_path = value;
    } else if (!strcmp(a, "--screenshot")) {
      if (!PA_VALUE()) return 0;
      o->screenshot_path = value;
    } else if (!strcmp(a, "--picture")) {
      if (!PA_VALUE()) return 0;
      o->picture_path = value;
    } else if (!strcmp(a, "--no-fx")) {
      if (!PA_VALUE()) return 0;
      if (!poptions_parse_fx(value, &o->fx_off)) return player_args__fail(error, error_size, "%s is not a list of bloom, ssao, dof, layers, all", value);
    } else if (!strcmp(a, "--scale")) {
      if (!PA_VALUE()) return 0;
      char *end = NULL;
      const double v = strtod(value, &end);
      if (end == value || *end || !(v >= 0.1 && v <= 4.0)) return player_args__fail(error, error_size, "%s is not a render scale (0.1 to 4)", value);
      o->scale = v;
    } else if (!strcmp(a, "--bench")) {
      o->bench = 1;
    } else if (!strcmp(a, "--z-solid-slicer")) {
      o->z_solid_slicer = 1;
    } else if (!strcmp(a, "--lose-meshes")) {
      o->lose_meshes = 1;
    } else if (!strcmp(a, "--keep-meshes")) {
      o->keep_meshes = 1;
    } else if (!strcmp(a, "--no-audio")) {
      o->no_audio = 1;
    } else if (!strcmp(a, "--self-check")) {
      o->self_check = 1;
    } else if (!strcmp(a, "--simulate-device-lead")) {
      if (!PA_VALUE()) return 0;
      if (!player_args__seconds(value, &o->device_lead_ms) || o->device_lead_ms > 2000.0)
        return player_args__fail(error, error_size, "%s is not a number of milliseconds (0 to 2000)", value);
    } else if (!strcmp(a, "--seek-check")) {
      o->seek_check = 1;
    } else if (!strcmp(a, "--sweep")) {
      if (!PA_VALUE()) return 0;
      if (!player_args__seconds(value, &o->sweep_step) || o->sweep_step < 0.01)
        return player_args__fail(error, error_size, "%s is not a step in seconds (0.01 or more)", value);
    } else if (!strcmp(a, "--picture-dir")) {
      if (!PA_VALUE()) return 0;
      o->picture_dir = value;
    } else if (!strcmp(a, "--times")) {
      if (!PA_VALUE()) return 0;
      o->n_times = 0;
      const char *p = value;
      while (*p) {
        char *end = NULL;
        errno = 0;
        const double t = strtod(p, &end);
        if (end == p || errno || (*end && *end != ',') || !(t >= 0.0 && t <= 3600.0) || o->n_times == PTIMES_MAX ||
            (o->n_times && t <= o->times[o->n_times - 1]))
          return player_args__fail(error, error_size, "--times wants up to 64 strictly increasing demo seconds from 0 to 3600 separated by commas, got '%s'",
                                   value);
        o->times[o->n_times++] = t;
        p = *end ? end + 1 : end;
        if (!*p && *end)
          return player_args__fail(error, error_size, "--times wants up to 64 strictly increasing demo seconds from 0 to 3600 separated by commas, got '%s'",
                                   value);
      }
      if (!o->n_times)
        return player_args__fail(error, error_size, "--times wants up to 64 strictly increasing demo seconds from 0 to 3600 separated by commas, got '%s'",
                                 value);
    } else if (!strcmp(a, "--fx-selftest")) {
      o->fx_selftest = 1;
    } else if (!strcmp(a, "--compile-all")) {
      o->compile_all = 1;
    } else if (!strcmp(a, "--time")) {
      if (!PA_VALUE()) return 0;
      if (!player_args__seconds(value, &o->time)) return player_args__fail(error, error_size, "%s is not a number of seconds (0 or more)", value);
    } else if (!strcmp(a, "--exit-after")) {
      if (!PA_VALUE()) return 0;
      if (!player_args__seconds(value, &o->exit_after)) return player_args__fail(error, error_size, "%s is not a number of seconds (0 or more)", value);
    } else if (a[0] == '-') {
      return player_args__fail(error, error_size, "unknown option %s", a);
    } else {
      return player_args__fail(error, error_size, "unexpected argument %s", a);
    }
#undef PA_VALUE
  }
  if (o->bench && o->sweep_step == 0.0) o->sweep_step = 1.0;
  if (o->n_times && o->picture_path)
    return player_args__fail(error, error_size, "%s", "--times writes its pictures to --picture-dir: use that instead of --picture");
  if (o->picture_dir && !o->n_times) return player_args__fail(error, error_size, "%s", "--picture-dir needs --times");
  if (o->n_times && !o->picture_dir && !o->seek_check) return player_args__fail(error, error_size, "%s", "--times needs --picture-dir (or --seek-check)");
  if (o->seek_check && o->time >= 0.0) return player_args__fail(error, error_size, "%s", "--seek-check draws the --times pictures: it does not take --time");
  if (o->no_audio && o->self_check)
    return player_args__fail(error, error_size, "%s", "--self-check checks the sound clock: it cannot be combined with --no-audio");
  return 1;
}

PLAYER_ARGS_API size_t poptions_usage(char *out, size_t out_size, const char *argv0)
{
  const int n = snprintf(
    out, out_size,
    "usage: %s [options]\n"
    "  --pak PATH             the data package (default: assets/" CUBE_PAK_NAME ")\n"
    "  --resolution WxH       window and render size, like the original's Resolution (default %dx%d); alias --size\n"
    "  --window-size WxH      a window of another size; the picture is scaled to it\n"
    "  --native-resolution    render at the window's own pixel size instead (follows resizing)\n"
    "  --fullscreen           start full screen\n"
    "  --no-vsync             do not wait for the vertical blank (the original does by default)\n"
    "  --loop                 start again when the demo is over\n"
    "  --exit-after SECONDS   leave after that wall time\n"
    "  --smoke                create the context, draw one checked frame, exit (self-test)\n"
    "  --screenshot PATH.ppm  write the window's last picture (with --smoke)\n"
    "  --time SECONDS         the demo time of --picture (with --smoke), or where the live run starts\n"
    "  --picture PATH.ppm     write the demo's picture at --time (with --smoke)\n"
    "  --no-fx LIST           leave out bloom, ssao, dof, layers or all (comma separated): the picture without them\n"
    "  --fx-selftest          run the post-effect shaders on random input against the original's HLSL evaluated in software (with --smoke)\n"
    "  --scale F              render at F times the resolution (0.1 to 4) and scale the picture to the window\n"
    "  --bench                warm up, then draw the demo at the --sweep step (default 1 s) waiting for the GPU, and print frame times by part (with --smoke)\n"
    "  --z-solid-slicer       as the reference recording shows: the sin-mode sphere slicer cuts no holes in the depth pass (no SSAO smudges at 28 to 40 s)\n"
    "  --lose-meshes          (test hook) free the meshes before the warm-up: every draw loses its geometry and the run fails, saying so\n"
    "  --keep-meshes          keep the meshes' CPU data after the warm-up (it is freed by default: the geometry is on the GPU)\n"
    "  --no-audio             no sound: the demo runs on the wall clock\n"
    "  --self-check           play and check the clock against the sound and the wall; exit non-zero on a violation\n"
    "  --times T1,T2,...      demo seconds (strictly increasing) drawn in one run (with --smoke)\n"
    "  --sweep SECONDS        warm up, then draw the whole demo at that step and report what had to be made late (with --smoke)\n"
    "  --picture-dir DIR      write the --times pictures there as cube_t<seconds>.ppm\n"
    "  --simulate-device-lead MS  (test hook) the sound device over-reports what it played by MS, as a real one does; the clock must not follow it\n"
    "  --seek-check           draw the --times pictures forwards, backwards and shuffled: all must be identical (with --smoke)\n"
    "  --compile-all          also compile the program of every material x light setup of the tests' grid (with --smoke)\n"
    "  --gl-info              print the OpenGL capabilities and exit\n"
    "  --licenses             print the credits and licences and exit\n"
    "  --version, --help\n",
    argv0 ? argv0 : CUBE_PROGRAM, CUBE_DEFAULT_WIDTH, CUBE_DEFAULT_HEIGHT);
  return n < 0 ? 0 : (size_t)n;
}

#endif /* PLAYER_ARGS_IMPLEMENTATION */
#endif /* PLAYER_ARGS_H */
