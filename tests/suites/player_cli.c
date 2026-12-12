/* The player executable, run as a child process and judged by its exit status and output. argv[1] picks the group, argv[2] is the assets
 * directory.
 *   basic: the command line, the licences and the data-package errors. Needs no display and no GL.
 *   gl:    --gl-info, --smoke (one frame judged by pixels), the resolution options and a short live loop. Headless: the SDL offscreen video
 *          driver first, then whatever the machine has; skipped when no OpenGL ES 3 / 3.3 context can be made at all. */

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "support/suite.h"

#if !defined(_WIN32) && defined(CUBE_PLAYER_EXE)

#include <sys/wait.h>
#include <unistd.h>

#define WORK    CUBE_TEST_WORK_DIR
#define OUT_MAX (256 * 1024)

static const char *g_env = "SDL_AUDIODRIVER=dummy "; /* the video driver and the dummy audio driver, set before a case runs */
static char g_assets[512];

typedef struct cli_case {
  const char *name;
  const char *args;            /* after the executable; %W is replaced by the work directory */
  int exit_code;               /* expected */
  const char *const *contains; /* fragments of the output, NULL-terminated */
  int (*verify)(const char *output);
} cli_case;

/* runs the player and returns its exit status (-1: could not run); the output (stdout and stderr) is in `out` */
static int run(const char *args, char *out, size_t out_size)
{
  char work_args[1024], cmd[2048];
  const char *w = strstr(args, "%W");
  if (w) {
    snprintf(work_args, sizeof work_args, "%.*s%s%s", (int)(w - args), args, WORK, w + 2);
    args = work_args;
  }
  snprintf(cmd, sizeof cmd, "%s\"%s\" %s 2>&1", g_env, CUBE_PLAYER_EXE, args);
  FILE *p = popen(cmd, "r");
  if (!p) return -1;
  size_t n = 0, got;
  while (n + 1 < out_size && (got = fread(out + n, 1, out_size - 1 - n, p)) > 0) n += got;
  out[n] = 0;
  const int status = pclose(p);
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static int run_case(const cli_case *c, char *out)
{
  const int code = run(c->args, out, OUT_MAX);
  int ok = code == c->exit_code;
  if (!ok) printf("%s: exit status %d, expected %d\n", c->name, code, c->exit_code);
  for (int i = 0; ok && c->contains && c->contains[i]; i++) {
    if (!strstr(out, c->contains[i])) {
      printf("%s: the output does not contain \"%s\"\n", c->name, c->contains[i]);
      ok = 0;
    }
  }
  if (ok && c->verify) ok = c->verify(out);
  if (!ok) printf("---- output ----\n%.1500s\n----\n", out);
  return ok;
}

/* ---- the picture written by --screenshot ---- */

static unsigned char *read_ppm(const char *path, int *w, int *h)
{
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  int maxv = 0;
  if (fscanf(f, "P6 %d %d %d", w, h, &maxv) != 3 || maxv != 255 || *w < 1 || *h < 1) {
    fclose(f);
    return NULL;
  }
  fgetc(f); /* the single whitespace after the header */
  unsigned char *d = (unsigned char *)malloc((size_t)*w * (size_t)*h * 3);
  if (d && fread(d, 3, (size_t)*w * (size_t)*h, f) != (size_t)*w * (size_t)*h) {
    free(d);
    d = NULL;
  }
  fclose(f);
  return d;
}

static int pixel_is(const unsigned char *img, int w, int x, int y, int r, int g, int b)
{
  const unsigned char *p = img + ((size_t)y * (size_t)w + (size_t)x) * 3;
  return abs(p[0] - r) <= 2 && abs(p[1] - g) <= 2 && abs(p[2] - b) <= 2;
}

static int verify_screenshot(const char *output)
{
  (void)output;
  int w = 0, h = 0;
  unsigned char *img = read_ppm(WORK "/smoke.ppm", &w, &h);
  if (!img) {
    printf("cannot read " WORK "/smoke.ppm\n");
    return 0;
  }
  /* 800x600 window: the 800x450 picture sits at y 75..525; the bars are black, the picture is (26, 89, 153) */
  int ok = w == 800 && h == 600;
  ok = ok && pixel_is(img, w, 400, 300, 26, 89, 153) && pixel_is(img, w, 0, 75, 26, 89, 153) && pixel_is(img, w, 799, 524, 26, 89, 153);
  ok =
    ok && pixel_is(img, w, 0, 74, 0, 0, 0) && pixel_is(img, w, 799, 525, 0, 0, 0) && pixel_is(img, w, 400, 0, 0, 0, 0) && pixel_is(img, w, 400, 599, 0, 0, 0);
  if (!ok) printf("the screenshot is %dx%d and the pixels are not as expected\n", w, h);
  free(img);
  return ok;
}

/* the demo's picture at 27 s (--picture): a lit scene, not a flat colour; the rows differ and many colours are in use */
static int verify_picture(const char *output)
{
  (void)output;
  int w = 0, h = 0;
  unsigned char *img = read_ppm(WORK "/demo.ppm", &w, &h);
  if (!img) {
    printf("cannot read " WORK "/demo.ppm\n");
    return 0;
  }
  static unsigned char seen[1 << 15];
  memset(seen, 0, sizeof seen);
  int colours = 0, dark = 0, light = 0;
  for (size_t i = 0; i < (size_t)w * (size_t)h; i++) {
    const unsigned char *p = img + i * 3;
    const unsigned key = ((unsigned)(p[0] >> 3) << 10) | ((unsigned)(p[1] >> 3) << 5) | (p[2] >> 3);
    if (!seen[key]) {
      seen[key] = 1;
      colours++;
    }
    const int l = p[0] + p[1] + p[2];
    dark += l < 60;
    light += l > 300;
  }
  const int ok = w == 1280 && h == 720 && colours > 40 && dark > 1000 && light > 1000;
  if (!ok) printf("the demo picture is %dx%d with %d colours, %d dark and %d light pixels\n", w, h, colours, dark, light);
  free(img);
  return ok;
}

/* ---- the bad data packages ---- */

/* written under another name and renamed: the basic and the gl group both make these files, and they run at the same time */
static int write_file(const char *path, const void *data, size_t n)
{
  char tmp[1100];
  snprintf(tmp, sizeof tmp, "%s.%ld.tmp", path, (long)getpid());
  FILE *f = fopen(tmp, "wb");
  if (!f) return 0;
  const int ok = fwrite(data, 1, n, f) == n;
  return fclose(f) == 0 && ok && rename(tmp, path) == 0;
}

static int make_bad_packages(void)
{
  char path[1024];
  char *real = NULL;
  size_t n = 0;
  snprintf(path, sizeof path, "%s/fr-062.pak", g_assets);
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  fseek(f, 0, SEEK_END);
  n = (size_t)ftell(f);
  fseek(f, 0, SEEK_SET);
  real = (char *)malloc(n);
  const int ok = real && fread(real, 1, n, f) == n;
  fclose(f);
  if (!ok) {
    free(real);
    return 0;
  }
  int good = write_file(WORK "/notapak.bin", "this is not a data package at all", 33);
  good = good && write_file(WORK "/truncated.pak", real, 100); /* ends inside the directory */
  good = good && write_file(WORK "/cut.pak", real, n - 1000);  /* ends inside the last entries */
  real[0] ^= 0x55;                                             /* wrong magic */
  good = good && write_file(WORK "/badmagic.pak", real, n);
  real[0] ^= 0x55;
  /* a real package of another production would lack our document: an empty directory */
  static const unsigned char empty[16] = { 0xef, 0xbe, 0xad, 0xde, 0, 0, 0, 0, 16, 0, 0, 0, 0, 0, 0, 0 };
  good = good && write_file(WORK "/empty.pak", empty, sizeof empty);
  free(real);
  /* a package that has the two files, but the document is not one: stored, 64 bytes of 'x' */
  {
    unsigned char pk[512];
    memset(pk, 0, sizeof pk);
    const uint32_t doc_name = 56, music_name = 56 + 38, data = 56 + 38 + 40;
    const uint32_t fields[] = { 0xdeadbeefu, 2, data, 0, doc_name, data, 64, 64, 0, music_name, data + 64, 4, 4, 0 };
    for (size_t k = 0; k < sizeof fields / sizeof fields[0]; k++)
      for (int b = 0; b < 4; b++) pk[4 * k + (size_t)b] = (unsigned char)(fields[k] >> (8 * b));
    const char *names[2] = { "fr-062_merged2.wz4", "sopho (edited).ogg" };
    for (int e = 0; e < 2; e++)
      for (size_t k = 0; names[e][k]; k++) pk[(e ? music_name : doc_name) + 2 * k] = (unsigned char)names[e][k];
    memset(pk + data, 'x', 64);
    good = good && write_file(WORK "/baddoc.pak", pk, data + 68);
  }
  return good;
}

static const char *const C_VERSION[] = { "fr-062: the cube", "1.0.0", NULL };
static const char *const C_HELP[] = { "usage:", "--native-resolution", "--window-size", "--resolution", "1280x720", "--pak", NULL };
static const char *const C_LICENCES[] = { "chaos did code",
                                          "paniq wrote the music",
                                          "Dierk Ohlerich",
                                          "Redistributions of source code",
                                          "Creative Commons Attribution-ShareAlike 3.0",
                                          "zlib license",
                                          "SDL3",
                                          NULL };
static const char *const C_UNKNOWN[] = { "unknown option --frobnicate", "usage:", NULL };
static const char *const C_BADSIZE[] = { "is not a size", NULL };
static const char *const C_NOFILE[] = { "cannot read the data package", "/nonexistent/x.pak", NULL };
static const char *const C_NOTPAK[] = { "data package: not a data package", NULL };
static const char *const C_SHORT[] = { "data package: the file is shorter", NULL };
static const char *const C_CUT[] = { "data package: a directory entry points outside the file", NULL };
static const char *const C_EMPTY[] = { "this is not the package of fr-062", NULL };
static const char *const C_BADDOC[] = { "document: not a werkkzeug4 document", NULL };

static const char *const C_NOAUDIO_CHECK[] = { "--self-check checks the sound clock", "usage:", NULL };
static const char *const C_TIMES_DIR[] = { "--times needs --picture-dir", NULL };
static const char *const C_TIMES_ORDER[] = { "strictly increasing", NULL };

static const cli_case BASIC[] = {
  { "version", "--version", 0, C_VERSION, NULL },
  { "help", "--help", 0, C_HELP, NULL },
  { "licenses", "--licenses", 0, C_LICENCES, NULL },
  { "unknown option", "--frobnicate", 2, C_UNKNOWN, NULL },
  { "bad size", "--resolution 100", 2, C_BADSIZE, NULL },
  { "missing package", "--smoke --pak /nonexistent/x.pak", 1, C_NOFILE, NULL },
  { "text file as package", "--smoke --pak %W/notapak.bin", 1, C_NOTPAK, NULL },
  { "truncated package", "--smoke --pak %W/truncated.pak", 1, C_SHORT, NULL },
  { "package cut short", "--smoke --pak %W/cut.pak", 1, C_CUT, NULL },
  { "wrong magic", "--smoke --pak %W/badmagic.pak", 1, C_NOTPAK, NULL },
  { "package without the production", "--smoke --pak %W/empty.pak", 1, C_EMPTY, NULL },
  { "package with a damaged document", "--smoke --pak %W/baddoc.pak", 1, C_BADDOC, NULL },
  { "the self-check does not take --no-audio", "--self-check --no-audio", 2, C_NOAUDIO_CHECK, NULL },
  { "--times needs somewhere to write", "--smoke --times 1,2", 2, C_TIMES_DIR, NULL },
  { "--times must increase", "--smoke --times 5,2 --picture-dir %W", 2, C_TIMES_ORDER, NULL },
};

static const char *const G_INFO[] = { "renderer:", "version:", "RGBA16F", "requirements: met", NULL };
static const char *const G_SMOKE[] = { "smoke: ok",
                                       "window 1280x720, picture 1280x720 at (0,0), render 1280x720",
                                       "data package 11 files",
                                       "document 883 ops on 16 pages, 51 stores, 395 ops reached from root",
                                       "textures 10 bitmap and 14 texture operators run (10 bitmaps, 14 textures, 8 imported)",
                                       "meshes 63 mesh and 2 BSP operators run (21 meshes kept, 3158772 faces, 4673104 vertices)",
                                       "render graph 196 nodes; 7 frames: 13 cameras rendered, 11 meshes drawn (11 clusters in view), 10 effects, 1 2D layers",
                                       NULL };
static const char *const G_43[] = { "smoke: ok", "window 800x600, picture 800x450 at (0,75), render 800x450", NULL };
static const char *const G_WINDOW[] = { "smoke: ok", "window 800x600, picture 800x450 at (0,75), render 1280x720 (scaled to the picture)", NULL };
static const char *const G_NATIVE[] = { "smoke: ok", "window 640x480, picture 640x360 at (0,60), render 640x360, native resolution", NULL };
static const char *const G_NATIVE_WIDE[] = { "smoke: ok", "window 1600x600, picture 1066x600 at (267,0), render 1066x600, native resolution", NULL };
static const char *const G_DRAWER[] = { "smoke: ok", "smoke: drawer 8 frames at 1280x720: ", " programs linked (0 failed)", "0 GL errors", NULL };
static const char *const G_FXSELF[] = { "smoke: ok", "fx-selftest: 28 checks, 0 failed", NULL };
static const char *const G_COMPILE[] = { "smoke: ok", "smoke: compile-all: 756 shaders made, 756 programs linked, 0 failed",
                                         "smoke: compile-all: 70 post-effect programs linked, 0 failed", NULL };
static const char *const G_LIVE[] = { "cube: window 1280x720, render 1280x720", NULL };

static const char *const G_SEEK[] = { "smoke: ok", "smoke: seek-check: 11 times, 33 more pictures in other orders, 0 different", NULL };
static const char *const G_TIMES[] = { "smoke: ok", "smoke: 3 pictures at the --times", NULL };
/* the production's whole 216 s drawn at 1 s steps after the warm-up: no program, no geometry and no texture is made late (the counts are the production's) */
static const char *const G_SWEEP[] = { "smoke: ok", "smoke: sweep: 4 textures uploaded up front",
                                       "programs 41 -> 41, geometries 27 -> 27, textures 18 -> 18, 0 GL errors", NULL };
static const char *const G_SELFCHECK[] = { "self-check: ok: 0 violations", "pause, resume and 'j' checked", "41 programs compiled by it, 41 at the end", NULL };
/* a device that claims to have played 80 ms more than it has: the self-check sees the claim, and the clock does not follow it (the wall bound) */
static const char *const G_LEAD[] = { "self-check: ok: 0 violations, the clock led the wall by at most 0.0 ms", "pause, resume and 'j' checked", NULL };

static int verify_lead(const char *output)
{
  const char *p = strstr(output, "the device alone claimed to lead by ");
  if (!p) {
    printf("no device lead in the output\n");
    return 0;
  }
  const double ms = atof(p + strlen("the device alone claimed to lead by "));
  if (ms < 70.0) {
    printf("the simulated lead of 80 ms was seen as %.1f ms\n", ms);
    return 0;
  }
  return 1;
}

static const char *const G_SCALE[] = { "smoke: ok", "window 1280x720, picture 1280x720 at (0,0), render 640x360 (scaled to the picture)", NULL };
static const char *const G_SCALE_UP[] = { "smoke: ok", "window 640x360, picture 640x360 at (0,0), render 1280x720 (scaled to the picture)", NULL };
static const char *const G_BENCH[] = { "smoke: ok", " frames at 1280x720 (2.000 s steps), GPU waited for after each", "bench: all", "0 GL errors", NULL };
static const char *const G_FREED[] = {
  "MB of mesh data freed",
  "cube: drawer: 41 programs, 27 geometries, 18 textures, 0 clusters without usable geometry, 0 GL errors; 186 MB of geometry on the GPU", NULL
};

/* the live run frees the meshes' faces after the warm-up: the resident memory afterwards is far below what it was with them (the first number is "now") */
static int verify_freed(const char *output)
{
  const char *p = strstr(output, "memory after the warm-up: ");
  const char *f = strstr(output, "MB (resident set now), ");
  if (!p || !f) return 1; /* no /proc: nothing to check */
  const double now = atof(p + strlen("memory after the warm-up: ")), freed = atof(f + strlen("MB (resident set now), "));
  if (freed < 300.0 || now > 250.0) {
    printf("after the warm-up the resident set is %.0f MB and %.0f MB were freed: expected under 250 and over 300\n", now, freed);
    return 0;
  }
  return 1;
}

static const char *const G_LOST[] = { "clusters without usable geometry", NULL };

/* a run that lost its geometry says how many clusters, and that number is not zero */
static int verify_lost(const char *output)
{
  const char *p = strstr(output, "cube: drawer: ");
  const char *q = p ? strstr(p, " textures, ") : NULL;
  if (!q) {
    printf("no drawer line in the output\n");
    return 0;
  }
  if (atoi(q + strlen(" textures, ")) < 1) {
    printf("the run lost every draw's geometry but reported none lost\n");
    return 0;
  }
  return 1;
}

static const char *const G_NOAUDIO[] = { "cube: window 1280x720, render 1280x720", "cube: loading ", NULL };
static const char *const G_LIVEBAD[] = { "cube: document: not a werkkzeug4 document", NULL };

static int verify_times(const char *output)
{
  (void)output;
  static const char *const names[] = { "cube_t000.500.ppm", "cube_t027.000.ppm", "cube_t168.250.ppm" };
  for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
    char path[1024];
    int w = 0, h = 0;
    snprintf(path, sizeof path, WORK "/%s", names[i]);
    unsigned char *img = read_ppm(path, &w, &h);
    if (!img || w != 1280 || h != 720) {
      printf("the picture %s is missing or not 1280x720\n", names[i]);
      free(img);
      return 0;
    }
    free(img);
  }
  return 1;
}

static const cli_case GL[] = {
  { "gl-info", "--gl-info", 0, G_INFO, NULL },
  { "smoke", "--smoke", 0, G_SMOKE, NULL },
  { "smoke 800x600 (letterbox, rendered at the picture size)", "--smoke --size 800x600", 0, G_43, NULL },
  { "smoke --window-size (scaled)", "--smoke --window-size 800x600", 0, G_WINDOW, NULL },
  { "smoke --native-resolution", "--smoke --native-resolution --size 640x480", 0, G_NATIVE, NULL },
  { "smoke --native-resolution, wide window", "--smoke --native-resolution --size 1600x600", 0, G_NATIVE_WIDE, NULL },
  { "screenshot", "--smoke --size 800x600 --screenshot %W/smoke.ppm", 0, G_43, verify_screenshot },
  { "demo picture at 27 s", "--smoke --time 27 --picture %W/demo.ppm", 0, G_DRAWER, verify_picture },
  { "post effects against the original's HLSL", "--smoke --fx-selftest", 0, G_FXSELF, NULL },
  { "every program of the grid links", "--smoke --compile-all", 0, G_COMPILE, NULL },
  { "live loop", "--exit-after 0.5 --no-vsync", 0, G_LIVE, NULL },
  { "pictures at chosen times", "--smoke --times 0.5,27,168.25 --picture-dir %W", 0, G_TIMES, verify_times },
  { "a time always gives the same picture, whatever was drawn before", "--smoke --seek-check", 0, G_SEEK, NULL },
  { "nothing is made after the warm-up", "--smoke --sweep 1", 0, G_SWEEP, NULL },
  { "play: pause, resume and skip, the clock against the sound and the wall", "--self-check --exit-after 16 --no-vsync", 0, G_SELFCHECK, NULL },
  { "a sound device that over-reports its position does not move the clock", "--self-check --simulate-device-lead 80 --exit-after 16 --no-vsync", 0, G_LEAD,
    verify_lead },
  { "render scale 0.5 renders half-size and scales the picture", "--smoke --scale 0.5", 0, G_SCALE, NULL },
  { "render scale 2 in a small window", "--smoke --size 640x360 --scale 2 --window-size 640x360", 0, G_SCALE_UP, NULL },
  { "the frame times by part of the demo", "--smoke --bench --sweep 2", 0, G_BENCH, NULL },
  { "the meshes' CPU data is freed after the warm-up and the whole demo still draws", "--no-audio --exit-after 6 --no-vsync", 0, G_FREED, verify_freed },
  { "geometry that is gone is reported and fails the run (never silently)", "--no-audio --lose-meshes --exit-after 4 --no-vsync", 1, G_LOST, verify_lost },
  { "play without sound", "--no-audio --exit-after 4 --no-vsync", 0, G_NOAUDIO, NULL },
  { "a damaged document fails the live run in the loading screen", "--pak %W/baddoc.pak --exit-after 20", 1, G_LIVEBAD, NULL },
};

/* --z-solid-slicer changes the picture of the 28 to 40 s scene (the depth pass of the sin-mode slicer) and nothing anywhere else */
static unsigned char *picture_of(const char *flags, int seconds, int *w, int *h)
{
  char args[1400], path[1024], out[4096];
  snprintf(path, sizeof path, WORK "/zs_%d_%d.ppm", seconds, flags[0] ? 1 : 0);
  snprintf(args, sizeof args, "--smoke --time %d --picture %s %s", seconds, path, flags);
  if (run(args, out, sizeof out) != 0) {
    printf("the player failed: %.300s\n", out);
    return NULL;
  }
  return read_ppm(path, w, h);
}

static int check_z_solid_slicer(void)
{
  int failures = 0, w = 0, h = 0;
  for (size_t k = 0; k < 4; k++) {
    static const int seconds[] = { 30, 36, 100, 168 };
    unsigned char *a = picture_of("", seconds[k], &w, &h), *b = picture_of("--z-solid-slicer", seconds[k], &w, &h);
    if (!a || !b) {
      failures++;
      free(a);
      free(b);
      continue;
    }
    size_t diff = 0;
    for (size_t i = 0; i < (size_t)w * (size_t)h * 3; i++) diff += a[i] != b[i];
    const int should_differ = seconds[k] == 30 || seconds[k] == 36;
    if (
      should_differ) { /* only the depth pass changes, so the picture changes in its shading (about 10 levels on average); a main pass without its holes is a different picture */
      double sum = 0;
      for (size_t i = 0; i < (size_t)w * (size_t)h * 3; i++) sum += a[i] > b[i] ? a[i] - b[i] : b[i] - a[i];
      const double mean = sum / ((double)w * (double)h * 3.0);
      if (mean < 3.0 || mean > 25.0) {
        printf("--z-solid-slicer at %d s: the mean difference is %.1f levels, expected 3 to 25\n", seconds[k], mean);
        failures++;
      }
    }
    if (should_differ ? diff < (size_t)w * (size_t)h / 4 : diff != 0) {
      printf("--z-solid-slicer at %d s: %zu bytes differ (%s)\n", seconds[k], diff,
             should_differ ? "expected a different picture" : "expected the same picture");
      failures++;
    }
    free(a);
    free(b);
  }
  return failures;
}

int suite_player_cli(int argc, char **argv)
{
  if (argc < 3) {
    printf("usage: player_cli basic|gl <assets dir>\n");
    return 2;
  }
  snprintf(g_assets, sizeof g_assets, "%s", argv[2]);
  char *out = (char *)malloc(OUT_MAX);
  if (!out) return 1;
  int failures = 0;
  const cli_case *cases;
  size_t n;
  if (!strcmp(argv[1], "basic")) {
    if (!make_bad_packages()) {
      printf("cannot prepare the damaged packages in " WORK "\n");
      free(out);
      return 1;
    }
    cases = BASIC;
    n = sizeof BASIC / sizeof BASIC[0];
  } else if (!strcmp(argv[1], "gl")) {
    /* find a way to get a context: the offscreen driver first (no display needed), then the machine's own */
    /* the sound device is always the dummy one: a test run must not play the soundtrack, and the dummy driver is the one with a known clock */
    static const char *const drivers[] = { "SDL_AUDIODRIVER=dummy SDL_VIDEODRIVER=offscreen ", "SDL_AUDIODRIVER=dummy " };
    int found = 0;
    for (size_t i = 0; i < 2 && !found; i++) {
      g_env = drivers[i];
      found = run("--gl-info", out, OUT_MAX) == 0;
    }
    if (!found) {
      printf("no OpenGL ES 3 / 3.3 context can be created here (%.200s)\n", out);
      free(out);
      return CUBE_TEST_SKIP;
    }
    printf("driver: %s\n", g_env[0] ? g_env : "(default)");
    if (!make_bad_packages()) {
      printf("cannot prepare the damaged packages in " WORK "\n");
      free(out);
      return 1;
    }
    cases = GL;
    n = sizeof GL / sizeof GL[0];
  } else {
    printf("unknown group %s\n", argv[1]);
    free(out);
    return 2;
  }
  for (size_t i = 0; i < n; i++)
    if (!run_case(&cases[i], out)) failures++;
  if (cases == GL) failures += check_z_solid_slicer();
  free(out);
  return failures ? 1 : 0;
}

#else /* no player executable to run (Windows, or CUBE_BUILD_PLAYER off) */

int suite_player_cli(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  return CUBE_TEST_SKIP;
}

#endif
