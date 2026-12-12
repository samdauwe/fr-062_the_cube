/* ogg.h, player_core.h: the soundtrack and the clock that follows it.
 *
 *  - the decoder against an INDEPENDENT decoder (ffmpeg, tests/data/ogg_reference.txt): the length, the energy and the peak of every
 *    second of both channels, a few samples; sample-accurate seeks against the same stream decoded in sequence
 *  - paudio: silence until play, while paused and without a song; the position the clock reads; the end
 *  - pclock against a simulated device for the whole 216 s: never backwards, never ahead of what is audible, never more than a chunk and
 *    a frame behind it; stalls, pause, resume, seek
 *  - hostile input: not an Ogg, every truncation, flipped bytes; none may crash (the sanitizer builds run this too)
 * ogg.h's decoder has external linkage (stb_vorbis): this is the only translation unit of cube_tests that implements it. */

#define OGG_IMPLEMENTATION
#include <cube/audio/ogg.h>
#define PLAYER_CORE_IMPLEMENTATION
#include <cube/player/player_core.h>
#define CCA_IMPLEMENTATION
#include <cube/core/cca.h>
#define PAK_IMPLEMENTATION
#include <cube/core/pak.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "support/suite.h"

#define RATE 44100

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
    } else if (size) {
      *size = (size_t)n;
    }
  }
  fclose(f);
  return data;
}

/* the soundtrack, unpacked from the package */
static int load_song(const char *assets, uint8_t **song, size_t *size, unsigned char **keep_pak)
{
  char path[1024];
  snprintf(path, sizeof path, "%s/fr-062.pak", assets);
  size_t pak_size = 0;
  unsigned char *bytes = read_file(path, &pak_size);
  if (!bytes) return 0;
  pak p;
  if (pak_open(&p, bytes, pak_size) != PAK_OK) {
    free(bytes);
    return 0;
  }
  const pak_entry *e = pak_find(&p, "sopho (edited).ogg");
  cca_result detail;
  const int ok = e && pak_load(&p, e, song, size, &detail) == PAK_OK;
  pak_close(&p);
  *keep_pak = bytes;
  return ok;
}

/* a deterministic generator: the tests must not depend on rand() */
static uint32_t lcg(uint32_t *s)
{
  *s = *s * 1664525u + 1013904223u;
  return *s >> 8;
}

/* ---- the decoder against the independent reference ---- */

typedef struct block_ref {
  double sum[2], peak[2];
} block_ref;

static int check_decoder(const char *data_dir, const uint8_t *song, size_t size)
{
  int failures = 0;
  char path[1024];
  snprintf(path, sizeof path, "%s/ogg_reference.txt", data_dir);
  size_t fsize = 0;
  unsigned char *raw = read_file(path, &fsize);
  CHECK(raw != NULL);
  if (!raw) return failures + 1;
  char *text = (char *)malloc(fsize + 1);
  memcpy(text, raw, fsize);
  text[fsize] = 0;
  free(raw);

  uint64_t want_frames = 0;
  block_ref *blocks = (block_ref *)calloc(400, sizeof *blocks);
  int n_blocks = 0;
  struct {
    uint64_t frame;
    float l, r;
  } spots[32];
  int n_spots = 0;
  for (char *line = strtok(text, "\n"); line; line = strtok(NULL, "\n")) {
    unsigned long long f;
    int b;
    block_ref r;
    if (sscanf(line, "frames %llu", &f) == 1)
      want_frames = f;
    else if (sscanf(line, "block %d %lf %lf %lf %lf", &b, &r.sum[0], &r.sum[1], &r.peak[0], &r.peak[1]) == 5 && b >= 0 && b < 400) {
      blocks[b] = r;
      if (b + 1 > n_blocks) n_blocks = b + 1;
    } else if (sscanf(line, "sample %llu %f %f", &f, &spots[n_spots < 31 ? n_spots : 31].l, &spots[n_spots < 31 ? n_spots : 31].r) == 3 && n_spots < 32) {
      spots[n_spots++].frame = f;
    }
  }
  free(text);
  CHECK(want_frames == 9524207 && n_blocks == 216 && n_spots >= 8);

  ogg *o = NULL;
  CHECK(ogg_open(song, size, &o) == OGG_OK && o);
  if (!o) {
    free(blocks);
    return failures + 1;
  }
  CHECK(ogg_rate(o) == RATE);
  CHECK(ogg_length_frames(o) == want_frames); /* the length from the last page is the decoder's length */
  CHECK(ogg_position(o) == 0);

  /* decode in sequence in blocks of an awkward size: every block's energy and peak, and the spot samples */
  static float buf[1237 * 2];
  uint64_t pos = 0;
  double sum[2] = { 0, 0 }, peak[2] = { 0, 0 };
  int block = 0, bad_blocks = 0, bad_spots = 0;
  double worst = 0;
  while (pos < want_frames) {
    const uint32_t n = (uint32_t)(want_frames - pos < 1237 ? want_frames - pos : 1237);
    const uint32_t got = ogg_render(o, buf, n);
    if (got != n) {
      printf("decoder stopped after %llu of %llu frames\n", (unsigned long long)(pos + got), (unsigned long long)want_frames);
      failures++;
      break;
    }
    for (uint32_t i = 0; i < n; i++) {
      const uint64_t f = pos + i;
      for (int c = 0; c < 2; c++) {
        const double v = fabs((double)buf[i * 2 + (uint32_t)c]);
        sum[c] += v;
        if (v > peak[c]) peak[c] = v;
      }
      for (int s = 0; s < n_spots; s++)
        if (spots[s].frame == f) {
          const double dl = fabs((double)buf[i * 2] - spots[s].l), dr = fabs((double)buf[i * 2 + 1] - spots[s].r);
          if (dl > 2e-3 || dr > 2e-3) {
            printf("sample %llu: %g %g, ffmpeg %g %g\n", (unsigned long long)f, (double)buf[i * 2], (double)buf[i * 2 + 1], (double)spots[s].l,
                   (double)spots[s].r);
            bad_spots++;
          }
        }
      if ((f + 1) % RATE == 0 || f + 1 == want_frames) {
        for (int c = 0; c < 2; c++) {
          const double es = fabs(sum[c] - blocks[block].sum[c]) / (blocks[block].sum[c] + 1.0);
          const double ep = fabs(peak[c] - blocks[block].peak[c]);
          if (es > worst) worst = es;
          if (es > 2e-3 || ep > 2e-3) {
            if (bad_blocks < 5)
              printf("second %d channel %d: sum %.3f peak %.4f, ffmpeg %.3f %.4f\n", block, c, sum[c], peak[c], blocks[block].sum[c], blocks[block].peak[c]);
            bad_blocks++;
          }
          sum[c] = peak[c] = 0;
        }
        block++;
      }
    }
    pos += n;
  }
  CHECK(bad_blocks == 0 && bad_spots == 0 && block == 216);
  CHECK(ogg_position(o) == want_frames);
  /* past the end: silence, and no more frames from the stream */
  float tail[16];
  memset(tail, 0x55, sizeof tail);
  CHECK(ogg_render(o, tail, 8) == 0 && ogg_position(o) == want_frames); /* the padding of silence is not part of the song's position */
  int silent = 1;
  for (int i = 0; i < 16; i++) silent &= tail[i] == 0.0f;
  CHECK(silent);
  printf("audio: %llu frames equal ffmpeg's decode per second (worst relative energy error %.2e)\n", (unsigned long long)want_frames, worst);
  ogg_close(o);
  free(blocks);
  return failures;
}

/* ---- sample-accurate seeks: the samples after a seek are the samples of a sequential decode ---- */

static int check_seeks(const uint8_t *song, size_t size)
{
  int failures = 0;
  static const uint64_t targets[] = { 0, 1, 1023, 12345, 44100 * 3 + 17, 44100 * 100 + 7, 4999999, 9524207 - 3000 };
  const int n_t = (int)(sizeof targets / sizeof targets[0]);
  enum { WIN = 700 };
  float *want = (float *)calloc((size_t)n_t * WIN * 2, sizeof(float));
  ogg *o = NULL;
  CHECK(ogg_open(song, size, &o) == OGG_OK && o && want);
  if (!o || !want) {
    free(want);
    ogg_close(o);
    return failures + 1;
  }
  /* the windows from a sequential decode */
  static float buf[2048 * 2];
  uint64_t pos = 0;
  while (pos < 9524207) {
    uint32_t n = 2048;
    if (pos + n > 9524207) n = (uint32_t)(9524207 - pos);
    ogg_render(o, buf, n);
    for (int t = 0; t < n_t; t++)
      for (uint32_t i = 0; i < n; i++) {
        const uint64_t f = pos + i;
        if (f >= targets[t] && f < targets[t] + WIN) memcpy(&want[((size_t)t * WIN + (f - targets[t])) * 2], &buf[i * 2], 2 * sizeof(float));
      }
    pos += n;
  }
  /* then seek there, in a shuffled order (backwards and forwards), and compare */
  static const int order[] = { 5, 0, 7, 3, 2, 6, 1, 4, 5, 5 };
  for (size_t k = 0; k < sizeof order / sizeof order[0]; k++) {
    const int t = order[k];
    CHECK(ogg_seek(o, targets[t]) == OGG_OK);
    CHECK(ogg_position(o) == targets[t]);
    float got[WIN * 2];
    const uint32_t n = ogg_render(o, got, WIN);
    CHECK(n == WIN || targets[t] + WIN > 9524207);
    CHECK(memcmp(got, &want[(size_t)t * WIN * 2], sizeof got) == 0); /* the same decoder: the same bits */
  }
  /* at and past the end: nothing left, no error */
  CHECK(ogg_seek(o, 9524207) == OGG_OK && ogg_position(o) == 9524206 + 1);
  float last[8];
  CHECK(ogg_render(o, last, 4) == 0);
  CHECK(ogg_seek(o, 1ull << 40) == OGG_OK);
  CHECK(ogg_seek(NULL, 0) == OGG_ERR_ARGUMENT);
  ogg_close(o);
  free(want);
  return failures;
}

/* ---- paudio ---- */

static int check_paudio(const uint8_t *song, size_t size)
{
  int failures = 0;
  paudio a;
  float out[512 * 2];
  paudio_init(&a, RATE);
  /* no song: silence, no position, a seek says no */
  memset(out, 0x55, sizeof out);
  paudio_render(&a, out, 512);
  CHECK(out[0] == 0.0f && out[1023] == 0.0f && paudio_position(&a) == 0 && paudio_seek_sample(&a, 10) == -1 && !paudio_finished(&a));
  paudio_play(&a, 1);
  CHECK(!a.playing); /* nothing to play */

  CHECK(paudio_open(&a, song, size, 0) == OGG_OK);
  CHECK(a.length_frames == 9524207 && paudio_position(&a) == 0);
  /* opened but not playing: silent, and the position does not move */
  memset(out, 0x55, sizeof out);
  paudio_render(&a, out, 512);
  CHECK(out[0] == 0.0f && out[1023] == 0.0f && paudio_position(&a) == 0);
  paudio_play(&a, 1);
  paudio_render(&a, out, 512);
  int sound = 0;
  for (int i = 0; i < 1024; i++) sound |= out[i] != 0.0f;
  CHECK(sound && paudio_position(&a) == 512);
  /* paused: silence, the position stays (the clock must not run on) */
  paudio_set_paused(&a, 1);
  memset(out, 0x55, sizeof out);
  paudio_render(&a, out, 512);
  CHECK(out[0] == 0.0f && out[1023] == 0.0f && paudio_position(&a) == 512);
  paudio_set_paused(&a, 0);
  /* seeks: the position is the target, the render goes on from it */
  CHECK(paudio_seek_sample(&a, 44100 * 10) == 0 && paudio_position(&a) == 44100 * 10);
  paudio_render(&a, out, 512);
  CHECK(paudio_position(&a) == 44100 * 10 + 512);
  CHECK(paudio_seek_sample(&a, -5) == 0 && paudio_position(&a) == 0);
  CHECK(paudio_seek_sample(&a, 1ll << 40) == 0 && paudio_position(&a) == 9524207 && paudio_finished(&a));
  paudio_render(&a, out, 512); /* silence from the end, and the position runs on like the device's */
  CHECK(out[0] == 0.0f && paudio_position(&a) == 9524207 + 512);
  /* the end is reached by playing, too */
  CHECK(paudio_seek_sample(&a, 9524207 - 700) == 0 && !paudio_finished(&a));
  paudio_render(&a, out, 512);
  CHECK(!paudio_finished(&a));
  paudio_render(&a, out, 512);
  CHECK(paudio_finished(&a));
  /* an open at a position starts there */
  CHECK(paudio_open(&a, song, size, 44100 * 50) == OGG_OK && paudio_position(&a) == 44100 * 50);
  CHECK(paudio_open(&a, song, size, 1ll << 40) == OGG_OK && paudio_position(&a) == 9524207);
  /* what is not a song */
  CHECK(paudio_open(&a, "RIFF....", 8, 0) == OGG_ERR_FORMAT && a.ogg == NULL);
  CHECK(paudio_open(&a, NULL, 0, 0) == OGG_ERR_ARGUMENT);
  paudio other;
  paudio_init(&other, 48000);
  CHECK(paudio_open(&other, song, size, 0) == OGG_ERR_FORMAT); /* the device rate must be the song's */
  paudio_destroy(&other);
  paudio_stop(&a);
  paudio_destroy(&a);
  paudio_destroy(&a); /* twice is fine */
  return failures;
}

/* ---- the clock against a simulated device ---- */

typedef struct device {
  uint64_t t0;       /* ns: the device started */
  double stall_from; /* seconds of device time during which it consumes nothing */
  double stall_len;
  int64_t chunk;     /* frames: the device reports in whole callbacks */
} device;

/* the song position the device has played at time t (ns), and what the application can read: the same, rounded down to a chunk */
static int64_t device_played(const device *d, uint64_t t)
{
  double secs = (double)(t - d->t0) / 1e9;
  if (d->stall_len > 0 && secs > d->stall_from) secs -= secs > d->stall_from + d->stall_len ? d->stall_len : secs - d->stall_from;
  return (int64_t)(secs * RATE);
}
static int64_t device_report(const device *d, uint64_t t) { return device_played(d, t) / d->chunk * d->chunk; }

static int check_clock(void)
{
  int failures = 0;
  /* 216 s with frame intervals between 5 and 45 ms and a few 150 ms hiccups of the application */
  for (int variant = 0; variant < 3; variant++) {
    device d = { 1000000000ull, 0, 0, variant == 0 ? 1024 : variant == 1 ? 441 : 4096 };
    pclock c;
    pclock_init(&c, RATE, 100);
    pclock_reset(&c, 0, d.t0);
    pclock_set_running(&c, 1, d.t0);
    uint32_t seed = 12345u + (uint32_t)variant;
    uint64_t t = d.t0;
    int64_t last = 0, worst_lag = 0, worst_lead = 0;
    while (t < d.t0 + 216ull * 1000000000ull) {
      t += (uint64_t)(5 + lcg(&seed) % 40) * 1000000ull;
      if (lcg(&seed) % 500 == 0) t += 150ull * 1000000ull;
      pclock_report(&c, device_report(&d, t), t);
      const int64_t now = pclock_now(&c, t);
      CHECK(now >= last); /* never backwards */
      last = now;
      const int64_t played = device_played(&d, t);
      if (now - played > worst_lead) worst_lead = now - played;
      if (played - now > worst_lag) worst_lag = played - now;
    }
    CHECK(worst_lead <= 1);                              /* never ahead of what is audible (1 frame: the two roundings of the model) */
    CHECK(worst_lag <= d.chunk + RATE * 150 / 1000 + 1); /* behind by a chunk and, after a hiccup, the hiccup */
    printf("audio: clock, chunk %d: never ahead, at most %.1f ms behind over 216 s\n", (int)d.chunk, (double)worst_lag * 1000.0 / RATE);
  }

  /* a stalled device: the clock runs on for the extrapolation bound (100 ms) and then holds */
  {
    device d = { 0, 10.0, 5.0, 1024 };
    pclock c;
    pclock_init(&c, RATE, 100);
    pclock_reset(&c, 0, 0);
    pclock_set_running(&c, 1, 0);
    int64_t at_stall = 0, during = 0;
    for (uint64_t t = 0; t <= 14ull * 1000000000ull; t += 10000000ull) {
      pclock_report(&c, device_report(&d, t), t);
      const int64_t now = pclock_now(&c, t);
      if (t == 10010000000ull - 10000000ull) at_stall = now;
      if (t == 13ull * 1000000000ull) during = now;
    }
    CHECK(during - at_stall <= RATE * 100 / 1000 + RATE / 100);
    CHECK(during - at_stall >= 0);
  }

  /* a report that jitters downwards (the device's queue and the time it was read are two measurements): the clock never goes back, it holds
     the picture until the sound has caught up, and then follows */
  {
    pclock c;
    pclock_init(&c, RATE, 100);
    pclock_reset(&c, 0, 0);
    pclock_set_running(&c, 1, 0);
    pclock_report(&c, 44100, 1000000000ull);
    const int64_t before = pclock_now(&c, 1100000000ull); /* 1 s + 0.1 s of extrapolation */
    CHECK(before == 44100 + RATE / 10);
    pclock_report(&c, 43000, 1300000000ull);              /* lower than what was reported before */
    CHECK(pclock_now(&c, 1300000000ull) == before);       /* held, not 43000 */
    CHECK(pclock_now(&c, 1350000000ull) == before);
    int64_t prev = before;
    for (uint64_t t = 1400000000ull; t <= 1800000000ull; t += 10000000ull) { /* the sound moves on from 43000 */
      pclock_report(&c, 43000 + (int64_t)((double)(t - 1300000000ull) * RATE / 1e9), t);
      const int64_t now = pclock_now(&c, t);
      CHECK(now >= prev);
      prev = now;
    }
    CHECK(prev > before + RATE / 10); /* and the clock follows again */
  }

  /* stopped: the clock keeps its value; started again it continues from there (a pause) */
  {
    pclock c;
    pclock_init(&c, RATE, 100);
    pclock_reset(&c, 1000, 0);
    pclock_set_running(&c, 1, 0);
    const int64_t a = pclock_now(&c, 50000000ull);
    CHECK(a == 1000 + RATE / 20);
    pclock_set_running(&c, 0, 50000000ull);
    CHECK(pclock_now(&c, 5000000000ull) == a);
    pclock_set_running(&c, 1, 5000000000ull);
    CHECK(pclock_now(&c, 5000000000ull) == a);
    CHECK(pclock_now(&c, 5010000000ull) == a + RATE / 100);
    /* a seek: the clock goes where it is told, also backwards */
    pclock_reset(&c, 44100 * 30, 6000000000ull);
    CHECK(pclock_now(&c, 6000000000ull) == 44100 * 30);
    pclock_reset(&c, 7, 6100000000ull);
    CHECK(pclock_now(&c, 6100000000ull) == 7);
    /* a time that goes back (never from SDL, but) does not move the clock back */
    CHECK(pclock_now(&c, 1ull) == 7);
  }
  return failures;
}

/* ---- the original's time conversion ---- */

static int check_time(void)
{
  int failures = 0;
  /* the production: 504 beats at 152917 / 65536 beats per second */
  const int32_t bps = 152917;
  CHECK(ptime_beats_of_ms(0, bps, 0) == 0);
  CHECK(ptime_beats_of_ms(1000, bps, 0) == bps);
  CHECK(ptime_beats_of_ms(1, bps, 0) == 152);                                                           /* 152.917 truncated: sMulDiv truncates */
  CHECK(ptime_beats_of_ms(215968, bps, 0) == (int32_t)(215968ll * bps / 1000));
  CHECK(ptime_beats_of_ms(1000, bps, 7) == bps + 7);                                                    /* BeatStart */
  CHECK(ptime_beats_of_ms(2000000000, 0x7fffffff, 0) == (int32_t)(2000000000ll * 0x7fffffffll / 1000)); /* the product does not overflow 32 bits */
  /* the end of the demo is the beat 504: reached at 216.001 s of the music, which is 33 ms after the Ogg's last frame (215.968 s): the original
     ends the same way, the picture of the last beat is shown while the music has stopped */
  CHECK(!ptime_over(ptime_beats_of_ms(216000, bps, 0), 504) && ptime_over(ptime_beats_of_ms(216001, bps, 0), 504));
  CHECK(!ptime_over(503 << 16 | 0xffff, 504) && ptime_over(504 << 16, 504) && ptime_over(600 << 16, 504));
  CHECK(ptime_ms_of_sample(0, RATE) == 0 && ptime_ms_of_sample(-5, RATE) == 0 && ptime_ms_of_sample(44100, RATE) == 1000 &&
        ptime_ms_of_sample(44099, RATE) == 999);
  CHECK(ptime_ms_of_sample(44100ll * 100000, RATE) == 100000000 && ptime_ms_of_sample(44100ll * 100000000, RATE) == 0x7fffffff);
  CHECK(ptime_ms_of_sample(1, 0) == 0);
  CHECK(ptime_ms_of_seconds(-1.0) == 0 && ptime_ms_of_seconds(0.0) == 0 && ptime_ms_of_seconds(1.9996) == 1999 && ptime_ms_of_seconds(27.0) == 27000);
  CHECK(ptime_ms_of_seconds(1e12) == 0x7fffffff);
  /* the beat of every second of the song is monotonic */
  int32_t last = -1;
  for (int sec = 0; sec <= 216; sec++) {
    const int32_t b = ptime_beats_of_ms(sec * 1000, bps, 0);
    CHECK(b > last);
    last = b;
  }
  return failures;
}

/* ---- hostile input ---- */

static int check_hostile(const uint8_t *song, size_t size)
{
  int failures = 0;
  ogg *o = NULL;
  float buf[256 * 2];
  CHECK(ogg_open(NULL, 10, &o) == OGG_ERR_ARGUMENT && ogg_open(song, 0, &o) == OGG_ERR_ARGUMENT && ogg_open(song, 10, NULL) == OGG_ERR_ARGUMENT);
  CHECK(ogg_open("OggS", 4, &o) == OGG_ERR_FORMAT && o == NULL);
  CHECK(ogg_rate(NULL) == 0 && ogg_length_frames(NULL) == 0 && ogg_position(NULL) == 0);
  ogg_close(NULL);

  /* every truncation of the head and a few of the body: open must refuse or play, never crash */
  int refused = 0;
  static const size_t cuts[] = { 1, 4, 27, 28, 100, 300, 1000, 3000, 5000, 9000, 20000, 65536, 300000, 2000000, 5000000 };
  for (size_t i = 0; i < sizeof cuts / sizeof cuts[0] && cuts[i] < size; i++) {
    ogg *t = NULL;
    if (ogg_open(song, cuts[i], &t) == OGG_OK) {
      ogg_render(t, buf, 256);
      ogg_seek(t, 1000);
      ogg_render(t, buf, 256);
      ogg_close(t);
    } else {
      refused++;
    }
  }
  CHECK(refused > 8); /* the length comes from the last page: a cut file has none */
  /* the comment header: a count that its byte size cannot hold (150 million entries of 8 bytes, as an int) was a heap overflow in the decoder's cleanup */
  {
    uint8_t *c2 = (uint8_t *)malloc(size);
    CHECK(c2 != NULL);
    size_t at = 0;
    if (c2) {
      memcpy(c2, song, size);
      while (at + 7 < size && memcmp(c2 + at, "\x03vorbis", 7) != 0) at++;
      CHECK(at + 11 < size && at < 4096);
      uint32_t vendor = (uint32_t)c2[at + 7] | (uint32_t)c2[at + 8] << 8 | (uint32_t)c2[at + 9] << 16 | (uint32_t)c2[at + 10] << 24;
      CHECK(vendor < 256);
      const size_t count_at = at + 11 + vendor;
      static const uint32_t counts[] = { 150000000u, 0x7fffffffu, 0x80000000u, 0xffffffffu, 65537u, 1u << 24 };
      for (size_t i = 0; i < sizeof counts / sizeof counts[0]; i++) {
        for (int b = 0; b < 4; b++) c2[count_at + (size_t)b] = (uint8_t)(counts[i] >> (8 * b));
        ogg *t = NULL;
        CHECK(ogg_open(c2, size, &t) == OGG_ERR_FORMAT && t == NULL);
      }
      for (int b = 0; b < 4; b++) c2[count_at + (size_t)b] = song[count_at + (size_t)b];
      ogg *t = NULL;
      CHECK(ogg_open(c2, size, &t) == OGG_OK); /* the original again */
      ogg_close(t);
      free(c2);
    }
  }
  /* flipped bytes anywhere: the head (set-up headers, codebooks) and the body */
  uint8_t *copy = (uint8_t *)malloc(size);
  CHECK(copy != NULL);
  uint32_t seed = 99;
  int survived = 0;
  if (copy) {
    for (int it = 0; it < 150; it++) {
      memcpy(copy, song, size);
      const int flips = 1 + (int)(lcg(&seed) % 6);
      for (int k = 0; k < flips; k++) {
        const size_t at = it < 100 ? lcg(&seed) % 8192 : lcg(&seed) % size; /* two thirds in the headers, where it hurts most */
        copy[at] ^= (uint8_t)(1u << (lcg(&seed) % 8));
      }
      ogg *t = NULL;
      if (ogg_open(copy, size, &t) == OGG_OK) {
        for (int k = 0; k < 40; k++) ogg_render(t, buf, 256);
        ogg_seek(t, lcg(&seed) % ogg_length_frames(t));
        ogg_render(t, buf, 256);
        ogg_close(t);
        survived++;
      }
    }
    free(copy);
  }
  printf("audio: hostile input: %d of 15 cuts refused, 150 damaged files: %d opened and played on (none crashed)\n", refused, survived);
  return failures;
}

int suite_audio(int argc, char **argv)
{
  int failures = 0;
  const char *assets = argc > 1 ? argv[1] : CUBE_ASSETS_DIR;
  const char *data = argc > 2 ? argv[2] : CUBE_TEST_DATA_DIR;
  uint8_t *song = NULL;
  size_t size = 0;
  unsigned char *pak_bytes = NULL;
  if (!load_song(assets, &song, &size, &pak_bytes)) {
    printf("cannot read the soundtrack from %s/fr-062.pak\n", assets);
    free(song);
    free(pak_bytes);
    return 1;
  }
  CHECK(size == 5476351);
  const clock_t t0 = clock();
  failures += check_decoder(data, song, size);
  printf("audio: decoded 215.97 s in %.2f s of CPU\n", (double)(clock() - t0) / CLOCKS_PER_SEC);
  failures += check_seeks(song, size);
  failures += check_paudio(song, size);
  failures += check_clock();
  failures += check_time();
  failures += check_hostile(song, size);
  free(song);
  free(pak_bytes);
  return failures;
}
