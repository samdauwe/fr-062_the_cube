/* player_args.h: defaults, every option, last-one-wins, and the errors that must be reported (never silently accepted). */

#define PLAYER_ARGS_IMPLEMENTATION
#include <cube/player/player_args.h>
#include <cube/cube.h>

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "support/suite.h"

static int parse(poptions *o, char *error, size_t n, int count, ...)
{
  char *argv[16];
  va_list ap;
  va_start(ap, count);
  argv[0] = (char *)"cube";
  for (int i = 0; i < count; i++) argv[i + 1] = va_arg(ap, char *);
  va_end(ap);
  return poptions_parse(count + 1, argv, o, error, n);
}

static int fails_with(const char *what, const char *a, const char *b, const char *expect)
{
  poptions o;
  char error[128];
  const int ok = b ? parse(&o, error, sizeof error, 2, (char *)a, (char *)b) : parse(&o, error, sizeof error, 1, (char *)a);
  if (ok || !strstr(error, expect)) {
    printf("%s: expected an error containing \"%s\", got ok=%d \"%s\"\n", what, expect, ok, error);
    return 1;
  }
  return 0;
}

int suite_player_args(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  int failures = 0;
  poptions o;
  char error[128];
  int w = 0, h = 0;

  /* defaults: the original selector's 1280x720, vsync on, windowed, no loop */
  CHECK(poptions_parse(1, (char *[]){ (char *)"cube" }, &o, error, sizeof error));
  CHECK(o.res_width == CUBE_DEFAULT_WIDTH && o.res_height == CUBE_DEFAULT_HEIGHT);
  CHECK(o.win_width == 0 && o.win_height == 0);
  poptions_window_size(&o, &w, &h);
  CHECK(w == 1280 && h == 720);
  CHECK(o.vsync == 1 && !o.fullscreen && !o.loop && !o.native_resolution && !o.smoke && !o.gl_info && !o.licences && !o.version && !o.help);
  CHECK(o.exit_after < 0 && o.pak_path == NULL && o.screenshot_path == NULL);
  CHECK(o.time < 0 && o.picture_path == NULL && !o.compile_all && o.fx_off == 0 && !o.fx_selftest);

  /* every option */
  CHECK(parse(&o, error, sizeof error, 2, "--resolution", "1920x1080") && o.res_width == 1920 && o.res_height == 1080);
  CHECK(parse(&o, error, sizeof error, 2, "--size", "640X360") && o.res_width == 640 && o.res_height == 360); /* alias, capital X */
  CHECK(parse(&o, error, sizeof error, 2, "--window-size", "800x600") && o.win_width == 800 && o.win_height == 600);
  poptions_window_size(&o, &w, &h);
  CHECK(w == 800 && h == 600 && o.res_width == 1280); /* the window differs, the resolution does not */
  CHECK(parse(&o, error, sizeof error, 1, "--native-resolution") && o.native_resolution);
  CHECK(parse(&o, error, sizeof error, 1, "--fullscreen") && o.fullscreen);
  CHECK(parse(&o, error, sizeof error, 1, "--no-vsync") && !o.vsync);
  CHECK(parse(&o, error, sizeof error, 1, "--loop") && o.loop);
  CHECK(parse(&o, error, sizeof error, 2, "--exit-after", "2.5") && o.exit_after == 2.5);
  CHECK(parse(&o, error, sizeof error, 2, "--exit-after", "0") && o.exit_after == 0.0);
  CHECK(parse(&o, error, sizeof error, 2, "--pak", "/x/y.pak") && !strcmp(o.pak_path, "/x/y.pak"));
  CHECK(parse(&o, error, sizeof error, 2, "--screenshot", "a.ppm") && !strcmp(o.screenshot_path, "a.ppm"));
  CHECK(parse(&o, error, sizeof error, 2, "--time", "12.5") && o.time == 12.5);
  CHECK(parse(&o, error, sizeof error, 2, "--picture", "p.ppm") && !strcmp(o.picture_path, "p.ppm"));
  CHECK(parse(&o, error, sizeof error, 1, "--compile-all") && o.compile_all);
  CHECK(parse(&o, error, sizeof error, 1, "--fx-selftest") && o.fx_selftest);
  CHECK(parse(&o, error, sizeof error, 2, "--no-fx", "bloom") && o.fx_off == 1);
  CHECK(parse(&o, error, sizeof error, 2, "--no-fx", "ssao,dof") && o.fx_off == 6);
  CHECK(parse(&o, error, sizeof error, 2, "--no-fx", "layers,bloom,bloom") && o.fx_off == 9);
  CHECK(parse(&o, error, sizeof error, 2, "--no-fx", "all") && o.fx_off == 15);
  failures += fails_with("an effect that does not exist", "--no-fx", "glow", "is not a list");
  failures += fails_with("an empty effect list", "--no-fx", "", "is not a list");
  failures += fails_with("a trailing comma", "--no-fx", "bloom,", "is not a list");
  failures += fails_with("an empty name", "--no-fx", "bloom,,ssao", "is not a list");
  failures += fails_with("a prefix is not a name", "--no-fx", "blo", "is not a list");
  failures += fails_with("a longer name is not a name", "--no-fx", "bloomy", "is not a list");
  CHECK(parse(&o, error, sizeof error, 1, "--smoke") && o.smoke);
  CHECK(parse(&o, error, sizeof error, 1, "--gl-info") && o.gl_info);
  CHECK(parse(&o, error, sizeof error, 1, "--licenses") && o.licences);
  CHECK(parse(&o, error, sizeof error, 1, "--licences") && o.licences); /* both spellings */
  CHECK(parse(&o, error, sizeof error, 1, "--version") && o.version);
  CHECK(parse(&o, error, sizeof error, 1, "--help") && o.help);
  CHECK(parse(&o, error, sizeof error, 1, "-h") && o.help);

  /* the last one wins, and options combine */
  CHECK(parse(&o, error, sizeof error, 4, "--size", "640x360", "--resolution", "800x450") && o.res_width == 800);
  CHECK(parse(&o, error, sizeof error, 5, "--smoke", "--no-vsync", "--native-resolution", "--window-size", "1000x500") && o.smoke && !o.vsync &&
        o.native_resolution && o.win_width == 1000);

  /* sizes: strict WxH, 16..8192 */
  CHECK(poptions_parse_size("16x16", &w, &h) && w == 16 && h == 16);
  CHECK(poptions_parse_size("8192x8192", &w, &h) && w == 8192);
  static const char *const bad_sizes[] = { "",          "1280",      "1280x",      "x720",     "0x0",        "15x720",    "1280x15", "8193x720",        "-5x5",
                                           " 1280x720", "1280x720 ", "1280x720x2", "1280*720", "0x1280x720", "+1280x720", "1e3x720", "99999999999x720", NULL };
  for (int i = 0; bad_sizes[i]; i++) {
    if (poptions_parse_size(bad_sizes[i], &w, &h)) {
      printf("the size \"%s\" was accepted\n", bad_sizes[i]);
      failures++;
    }
  }
  CHECK(!poptions_parse_size(NULL, &w, &h));

  /* errors name the problem */
  failures += fails_with("unknown option", "--frobnicate", NULL, "unknown option --frobnicate");
  failures += fails_with("positional", "demo.wz4", NULL, "unexpected argument demo.wz4");
  failures += fails_with("missing size", "--resolution", NULL, "needs a value");
  failures += fails_with("missing pak", "--pak", NULL, "needs a value");
  failures += fails_with("bad size", "--resolution", "1280", "is not a size");
  failures += fails_with("bad window size", "--window-size", "0x0", "is not a size");
  failures += fails_with("bad time", "--exit-after", "soon", "is not a number of seconds");
  failures += fails_with("negative time", "--exit-after", "-1", "is not a number of seconds");
  failures += fails_with("nan time", "--exit-after", "nan", "is not a number of seconds");
  failures += fails_with("empty time", "--exit-after", "", "is not a number of seconds");
  failures += fails_with("bad demo time", "--time", "later", "is not a number of seconds");
  failures += fails_with("negative demo time", "--time", "-1", "is not a number of seconds");
  /* audio, the clock check, the picture set */
  CHECK(parse(&o, error, sizeof error, 1, "--smoke") && o.scale == 1.0 && !o.bench);
  CHECK(parse(&o, error, sizeof error, 2, "--scale", "0.5") && o.scale == 0.5);
  CHECK(parse(&o, error, sizeof error, 2, "--scale", "4") && o.scale == 4.0 && parse(&o, error, sizeof error, 2, "--scale", "0.1") && o.scale == 0.1);
  failures += fails_with("scale 0", "--scale", "0", "is not a render scale");
  failures += fails_with("scale too small", "--scale", "0.05", "is not a render scale");
  failures += fails_with("scale too big", "--scale", "4.5", "is not a render scale");
  failures += fails_with("scale text", "--scale", "half", "is not a render scale");
  failures += fails_with("scale trailing text", "--scale", "2x", "is not a render scale");
  CHECK(parse(&o, error, sizeof error, 1, "--bench") && o.bench && o.sweep_step == 1.0);
  CHECK(parse(&o, error, sizeof error, 3, "--bench", "--sweep", "0.25") && o.sweep_step == 0.25);
  CHECK(parse(&o, error, sizeof error, 1, "--z-solid-slicer") && o.z_solid_slicer);
  CHECK(parse(&o, error, sizeof error, 1, "--smoke") && !o.z_solid_slicer);
  CHECK(parse(&o, error, sizeof error, 1, "--lose-meshes") && o.lose_meshes);
  CHECK(parse(&o, error, sizeof error, 1, "--keep-meshes") && o.keep_meshes);
  CHECK(parse(&o, error, sizeof error, 1, "--smoke") && !o.keep_meshes);
  CHECK(parse(&o, error, sizeof error, 1, "--no-audio") && o.no_audio && !o.self_check);
  CHECK(parse(&o, error, sizeof error, 1, "--self-check") && o.self_check && !o.no_audio);
  CHECK(!parse(&o, error, sizeof error, 4, "--smoke", "--times", "1,2.5,30", "--picture-dir") && strstr(error, "needs a value"));
  CHECK(parse(&o, error, sizeof error, 5, "--smoke", "--times", "1,2.5,30", "--picture-dir", "out") && o.n_times == 3 && o.times[0] == 1.0 &&
        o.times[1] == 2.5 && o.times[2] == 30.0 && !strcmp(o.picture_dir, "out"));
  CHECK(parse(&o, error, sizeof error, 3, "--times", "0", "--seek-check") && o.n_times == 1 && o.seek_check && o.times[0] == 0.0);
  failures += fails_with("times not increasing", "--times", "5,5", "strictly increasing");
  failures += fails_with("times going back", "--times", "9,3", "strictly increasing");
  failures += fails_with("times with a hole", "--times", "1,,2", "strictly increasing");
  failures += fails_with("times with a trailing comma", "--times", "1,2,", "strictly increasing");
  failures += fails_with("empty times", "--times", "", "strictly increasing");
  failures += fails_with("times past the limit", "--times", "3601", "strictly increasing");
  failures += fails_with("negative time in times", "--times", "-1", "strictly increasing");
  failures += fails_with("times that are not numbers", "--times", "a,b", "strictly increasing");
  {
    char big[1024] = "0";
    for (int i = 1; i < 65; i++) sprintf(big + strlen(big), ",%d", i);
    failures += fails_with("65 times", "--times", big, "strictly increasing");
    big[0] = 0;
    for (int i = 0; i < 64; i++) sprintf(big + strlen(big), "%s%d", i ? "," : "", i);
    CHECK(parse(&o, error, sizeof error, 4, "--times", big, "--picture-dir", "d") && o.n_times == 64);
  }
  CHECK(!parse(&o, error, sizeof error, 2, "--times", "1") && strstr(error, "--picture-dir"));
  CHECK(!parse(&o, error, sizeof error, 2, "--picture-dir", "d") && strstr(error, "needs --times"));
  CHECK(parse(&o, error, sizeof error, 4, "--times", "1", "--picture-dir", "d"));
  CHECK(!parse(&o, error, sizeof error, 5, "--times", "1", "--picture-dir", "d", "--picture") && strstr(error, "needs a value"));
  CHECK(!parse(&o, error, sizeof error, 6, "--times", "1", "--picture-dir", "d", "--picture", "x.ppm") && strstr(error, "--picture-dir"));
  CHECK(!parse(&o, error, sizeof error, 4, "--seek-check", "--time", "3", "--times", "1") && strstr(error, "--time"));
  CHECK(!parse(&o, error, sizeof error, 2, "--no-audio", "--self-check") && strstr(error, "--no-audio"));
  CHECK(parse(&o, error, sizeof error, 2, "--simulate-device-lead", "80") && o.device_lead_ms == 80.0);
  failures += fails_with("device lead text", "--simulate-device-lead", "lots", "is not a number of milliseconds");
  failures += fails_with("device lead too big", "--simulate-device-lead", "5000", "is not a number of milliseconds");
  CHECK(parse(&o, error, sizeof error, 2, "--sweep", "0.5") && o.sweep_step == 0.5);
  CHECK(parse(&o, error, sizeof error, 1, "--smoke") && o.sweep_step == 0.0);
  failures += fails_with("sweep step too small", "--sweep", "0.001", "is not a step");
  failures += fails_with("sweep step zero", "--sweep", "0", "is not a step");
  failures += fails_with("sweep step text", "--sweep", "often", "is not a step");
  /* a value is always the next argument, even when it looks like an option: --pak --smoke names a file called --smoke */
  CHECK(parse(&o, error, sizeof error, 2, "--pak", "--smoke") && !strcmp(o.pak_path, "--smoke") && !o.smoke);

  /* a failure leaves nothing half-parsed that the caller could mistake for success: the error text is set and non-empty */
  CHECK(!parse(&o, error, sizeof error, 1, "--nope") && error[0] != 0);
  CHECK(!parse(&o, error, 0, 1, "--nope")); /* error_size 0: no write, still a failure */

  /* usage text mentions every option and the default */
  char usage[4096];
  const size_t n = poptions_usage(usage, sizeof usage, "cube");
  CHECK(n > 100 && n < sizeof usage);
  static const char *const options[] = { "--pak",
                                         "--resolution",
                                         "--window-size",
                                         "--native-resolution",
                                         "--fullscreen",
                                         "--no-vsync",
                                         "--loop",
                                         "--exit-after",
                                         "--smoke",
                                         "--screenshot",
                                         "--time",
                                         "--picture",
                                         "--no-fx",
                                         "--fx-selftest",
                                         "--compile-all",
                                         "--no-audio",
                                         "--self-check",
                                         "--times",
                                         "--scale",
                                         "--bench",
                                         "--z-solid-slicer",
                                         "--lose-meshes",
                                         "--keep-meshes",
                                         "--picture-dir",
                                         "--seek-check",
                                         "--sweep",
                                         "--simulate-device-lead",
                                         "--gl-info",
                                         "--licenses",
                                         "--version",
                                         "--help",
                                         NULL };
  for (int i = 0; options[i]; i++) {
    if (!strstr(usage, options[i])) {
      printf("the usage text does not mention %s\n", options[i]);
      failures++;
    }
  }
  CHECK(strstr(usage, "1280x720") != NULL);
  return failures ? 1 : 0;
}
