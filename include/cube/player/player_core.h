/* player_core.h - the SDL-free halves of the cube player (stb-style single header)

   pclock  The visual master clock. It turns "frames the audio device has played" (put - queued - device latency, read from any audio API)
           into a song position that advances smoothly between polls, never runs backwards and never leads the audio that is actually
           audible. The original does the same with the position of its Vorbis player (`MusicPlayer.GetPosition()`, wz4player main.cpp):
           the music is the master and the demo time is derived from it.
   paudio  The soundtrack on top of ogg.h: the stream that plays, silence while paused or stopped, the song position of what has been put
           to the device (the clock's "put"), seeking to a sample, the end of the song.

   Neither part touches SDL, a thread or a clock of its own: main.c supplies the time and the locking, the tests supply a simulated device.

     #define PLAYER_CORE_IMPLEMENTATION
     #include <cube/player/player_core.h>

   (ogg.h's implementation is external, define OGG_IMPLEMENTATION in one translation unit.)
*/
#ifndef PLAYER_CORE_H_INCLUDED
#define PLAYER_CORE_H_INCLUDED

#include <stddef.h>
#include <stdint.h>

#ifndef OGG_H_INCLUDED
#include <cube/audio/ogg.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#ifndef PC_API
#ifdef PLAYER_CORE_STATIC
#define PC_API static
#else
#define PC_API extern
#endif
#endif

/* ---- clock ---- */

typedef struct pclock {
  double rate;           /* song sample rate in Hz */
  int64_t anchor_sample; /* the last played-frame count the device reported ... */
  uint64_t anchor_ns;    /* ... and the time at which the caller noticed it */
  int64_t reported;      /* last reported value (a change re-anchors) */
  int64_t last;          /* last value handed out: the clock never goes below it */
  uint64_t max_extrapolate_ns;
  int running;
} pclock;

/* max_extrapolate_ms bounds how far the clock may run past the last change of the reported value (an underrunning stream must not let
   the picture race ahead of the sound). */
PC_API void pclock_init(pclock *c, uint32_t sample_rate, uint32_t max_extrapolate_ms);
/* Start or seek: the song position is `sample` now. */
PC_API void pclock_reset(pclock *c, int64_t sample, uint64_t now_ns);
/* played = frames put to the device - frames still queued - device latency, clamped at 0 by the caller or not. */
PC_API void pclock_report(pclock *c, int64_t played, uint64_t now_ns);
PC_API void pclock_set_running(pclock *c, int running, uint64_t now_ns);
/* The song position in frames. Monotonic between resets; while stopped it returns the last value. */
PC_API int64_t pclock_now(pclock *c, uint64_t now_ns);

/* ---- audio ---- */

typedef struct paudio {
  ogg *ogg;               /* the song; the bytes belong to the caller and must outlive paudio_stop */
  uint32_t rate;          /* the rate of the device stream, which the song must have */
  int playing;            /* paudio_play(1) was called: until then, and while paused, the render is silence */
  int paused;
  uint64_t frames;        /* frames of the song rendered since the last start or seek (the clock's "put") */
  uint64_t base;          /* the song position of the start or seek */
  uint64_t length_frames; /* the length of the song */
} paudio;

PC_API void paudio_init(paudio *a, uint32_t sample_rate);
PC_API void paudio_destroy(paudio *a);
/* Opens the song, stopped at `from_sample`. A song of another rate than paudio_init's is refused (OGG_ERR_FORMAT). */
PC_API ogg_result paudio_open(paudio *a, const void *ogg_bytes, size_t size, int64_t from_sample);
PC_API void paudio_stop(paudio *a);
PC_API void paudio_play(paudio *a, int play);
PC_API void paudio_set_paused(paudio *a, int paused);
/* Makes `sample` (clamped to 0..length) the next frame to play. Returns 0, or -1 with no song or when the seek failed (then the song is back
   at its start). */
PC_API int paudio_seek_sample(paudio *a, int64_t sample);
/* The song position of what has been rendered so far: the clock's "put". */
PC_API int64_t paudio_position(const paudio *a);
/* The song has been rendered to its end. */
PC_API int paudio_finished(const paudio *a);
/* Interleaved stereo float. Silence when nothing plays, before paudio_play and while paused. */
PC_API void paudio_render(paudio *a, float *out, uint32_t frames);

/* ---- time ---- */

/* The original's `Time`: milliseconds of the song position (wz4player main.cpp: sMax(0, sInt(1000 * MusicPlayer.GetPosition()))), truncated. */
PC_API int32_t ptime_ms_of_sample(int64_t sample, uint32_t rate);
PC_API int32_t ptime_ms_of_seconds(double seconds);
/* wDocument::MilliSecondsToBeats for a document with one tempo: sMulDiv(ms, BeatsPerSecond, 1000) + BeatStart, in 16.16 beats (the product is
   64 bit, the division truncates). */
PC_API int32_t ptime_beats_of_ms(int32_t ms, int32_t beats_per_second, int32_t beat_start);
/* the demo is over: (TimeBeat >> 16) >= Beats */
PC_API int ptime_over(int32_t beats16, int32_t beats);

#ifdef __cplusplus
}
#endif

#endif /* PLAYER_CORE_H_INCLUDED */

#ifdef PLAYER_CORE_IMPLEMENTATION
#ifndef PLAYER_CORE_IMPLEMENTATION_DONE
#define PLAYER_CORE_IMPLEMENTATION_DONE

#include <string.h>

PC_API void pclock_init(pclock *c, uint32_t sample_rate, uint32_t max_extrapolate_ms)
{
  memset(c, 0, sizeof *c);
  c->rate = (double)sample_rate;
  c->max_extrapolate_ns = (uint64_t)max_extrapolate_ms * 1000000ull;
}

PC_API void pclock_reset(pclock *c, int64_t sample, uint64_t now_ns)
{
  c->anchor_sample = c->reported = c->last = sample;
  c->anchor_ns = now_ns;
}

PC_API void pclock_report(pclock *c, int64_t played, uint64_t now_ns)
{
  if (played == c->reported) return;
  c->reported = played;
  c->anchor_sample = played;
  c->anchor_ns = now_ns;
}

PC_API void pclock_set_running(pclock *c, int running, uint64_t now_ns)
{
  if (running && !c->running) { /* extrapolate from where the picture stopped */
    c->anchor_sample = c->last;
    c->anchor_ns = now_ns;
  }
  c->running = running != 0;
}

PC_API int64_t pclock_now(pclock *c, uint64_t now_ns)
{
  if (!c->running) return c->last;
  uint64_t elapsed = now_ns > c->anchor_ns ? now_ns - c->anchor_ns : 0;
  if (elapsed > c->max_extrapolate_ns) elapsed = c->max_extrapolate_ns;
  const int64_t estimate = c->anchor_sample + (int64_t)((double)elapsed * c->rate / 1e9);
  if (estimate > c->last) c->last = estimate;
  return c->last;
}

PC_API void paudio_init(paudio *a, uint32_t sample_rate)
{
  memset(a, 0, sizeof *a);
  a->rate = sample_rate;
}

PC_API void paudio_stop(paudio *a)
{
  ogg_close(a->ogg);
  a->ogg = NULL;
  a->playing = 0;
  a->frames = a->base = a->length_frames = 0;
}

PC_API void paudio_destroy(paudio *a) { paudio_stop(a); }

PC_API ogg_result paudio_open(paudio *a, const void *ogg_bytes, size_t size, int64_t from_sample)
{
  paudio_stop(a);
  ogg *o = NULL;
  ogg_result res = ogg_open(ogg_bytes, size, &o);
  if (res != OGG_OK) return res;
  if (ogg_rate(o) != a->rate) {
    ogg_close(o);
    return OGG_ERR_FORMAT;
  }
  if (from_sample > 0 && (res = ogg_seek(o, (uint64_t)from_sample)) != OGG_OK) {
    ogg_close(o);
    return res;
  }
  a->ogg = o;
  a->length_frames = ogg_length_frames(o);
  a->base = from_sample > 0 ? (uint64_t)from_sample : 0;
  if (a->base > a->length_frames) a->base = a->length_frames;
  a->frames = 0;
  return OGG_OK;
}

PC_API void paudio_play(paudio *a, int play) { a->playing = play != 0 && a->ogg != NULL; }

PC_API void paudio_set_paused(paudio *a, int paused) { a->paused = paused != 0; }

PC_API int paudio_seek_sample(paudio *a, int64_t sample)
{
  if (!a->ogg) return -1;
  if (sample < 0) sample = 0;
  if ((uint64_t)sample > a->length_frames) sample = (int64_t)a->length_frames;
  if (ogg_seek(a->ogg, (uint64_t)sample) != OGG_OK) {
    a->frames = a->base = 0;
    return -1;
  }
  a->frames = 0;
  a->base = (uint64_t)sample;
  return 0;
}

PC_API int64_t paudio_position(const paudio *a) { return (int64_t)(a->base + a->frames); }

PC_API int paudio_finished(const paudio *a) { return a->ogg != NULL && a->base + a->frames >= a->length_frames; }

PC_API void paudio_render(paudio *a, float *out, uint32_t frames)
{
  if (!a->ogg || !a->playing || a->paused) {
    memset(out, 0, (size_t)frames * 2 * sizeof(float));
    return;
  }
  ogg_render(a->ogg, out, frames);
  a->frames += frames; /* the stream pads its end with silence, and the device plays it: the position runs on */
}

PC_API int32_t ptime_ms_of_sample(int64_t sample, uint32_t rate)
{
  if (sample <= 0 || rate == 0) return 0;
  const int64_t ms = sample * 1000 / (int64_t)rate;
  return ms > 0x7fffffff ? 0x7fffffff : (int32_t)ms;
}

PC_API int32_t ptime_ms_of_seconds(double seconds)
{
  if (!(seconds > 0.0)) return 0;
  return seconds >= 2147483.0 ? 0x7fffffff : (int32_t)(seconds * 1000.0);
}

PC_API int32_t ptime_beats_of_ms(int32_t ms, int32_t beats_per_second, int32_t beat_start)
{ return (int32_t)((int64_t)ms * (int64_t)beats_per_second / 1000) + beat_start; }

PC_API int ptime_over(int32_t beats16, int32_t beats) { return (beats16 >> 16) >= beats; }

#endif /* PLAYER_CORE_IMPLEMENTATION_DONE */
#endif /* PLAYER_CORE_IMPLEMENTATION */
