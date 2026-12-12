/* player_view.h - where the picture goes: the letterbox of the original player and the render size the options ask for.
 *
 *   #define PLAYER_VIEW_IMPLEMENTATION in exactly one source file.
 *
 * pview_letterbox() is wz4player's DoPaint, step for step (float arithmetic, truncation to integer pixels):
 *     scrnaspect = sx/sy;  demoaspect = ScreenX/ScreenY;  arr = scrnaspect/demoaspect;
 *     w = h = 0.5;  if (arr > 1) w /= arr; else h *= arr;
 *     rect = (sx*(0.5-w)+0.5, sy*(0.5-h)+0.5, sx*(0.5+w)+0.5, sy*(0.5+h)+0.5)
 * The picture has the document's aspect and is centred in the window; the rest is black.
 *
 * The original renders the picture into that rectangle of the window it runs in, so the render size is the letterbox of the
 * *resolution* (its "Resolution" is also the window size): 1280x720 renders 1280x720, 800x600 renders the 800x450 picture.
 * pview_plan() adds what the original does not have: a window that differs from the resolution (the picture is rendered at the
 * resolution's letterbox size and scaled to the window's letterbox), and native_resolution (render at the window's own letterbox size).
 */
#ifndef PLAYER_VIEW_H
#define PLAYER_VIEW_H

#ifndef PLAYER_VIEW_API
#ifdef PLAYER_VIEW_STATIC
#define PLAYER_VIEW_API static
#else
#define PLAYER_VIEW_API extern
#endif
#endif

typedef struct pview_rect {
  int x0, y0, x1, y1; /* pixels, origin top left, x1/y1 exclusive */
} pview_rect;

typedef struct pview_plan_out {
  pview_rect present;              /* where the picture goes in the window */
  int render_width, render_height; /* what the scene is rendered at */
  int scaled;                      /* the render size differs from the present size (a scaling blit is needed) */
} pview_plan_out;

/* The letterbox of an `sx` x `sy` window for a picture of `doc_x` x `doc_y` (only the aspect matters). All arguments must be > 0. */
PLAYER_VIEW_API pview_rect pview_letterbox(int sx, int sy, int doc_x, int doc_y);
/* The render size and the present rectangle for a window of `win_w` x `win_h` pixels. Fixed resolution: render at the letterbox size of
   `res_w` x `res_h` (the original's behaviour); native: at the letterbox size of the window. Sizes below 1 are clamped to 1. */
PLAYER_VIEW_API pview_plan_out pview_plan(int win_w, int win_h, int doc_x, int doc_y, int native_resolution, int res_w, int res_h);

/* A render scale (--scale): the scene is rendered at `scale` times the size the plan gave (0.1 to 4, the result is clamped to 16 .. 8192 pixels) and the picture
   is scaled to the present rectangle. Bloom, SSAO and depth of field work in render pixels, so they change with it (documented in doc/REFERENCE.md). */
PLAYER_VIEW_API void pview_apply_scale(pview_plan_out *p, double scale);

#ifdef PLAYER_VIEW_IMPLEMENTATION

PLAYER_VIEW_API pview_rect pview_letterbox(int sx, int sy, int doc_x, int doc_y)
{
  const float scrnaspect = (float)sx / (float)sy;
  const float demoaspect = (float)doc_x / (float)doc_y;
  const float arr = scrnaspect / demoaspect;
  float w = 0.5f, h = 0.5f;
  if (arr > 1)
    w /= arr;
  else
    h *= arr;
  pview_rect r;
  r.x0 = (int)((float)sx * (0.5f - w) + 0.5f);
  r.y0 = (int)((float)sy * (0.5f - h) + 0.5f);
  r.x1 = (int)((float)sx * (0.5f + w) + 0.5f);
  r.y1 = (int)((float)sy * (0.5f + h) + 0.5f);
  return r;
}

PLAYER_VIEW_API pview_plan_out pview_plan(int win_w, int win_h, int doc_x, int doc_y, int native_resolution, int res_w, int res_h)
{
  pview_plan_out p;
  if (win_w < 1) win_w = 1;
  if (win_h < 1) win_h = 1;
  p.present = pview_letterbox(win_w, win_h, doc_x, doc_y);
  const int pw = p.present.x1 - p.present.x0, ph = p.present.y1 - p.present.y0;
  if (native_resolution) {
    p.render_width = pw < 1 ? 1 : pw;
    p.render_height = ph < 1 ? 1 : ph;
  } else {
    const pview_rect rr = pview_letterbox(res_w < 1 ? 1 : res_w, res_h < 1 ? 1 : res_h, doc_x, doc_y);
    p.render_width = rr.x1 - rr.x0 < 1 ? 1 : rr.x1 - rr.x0;
    p.render_height = rr.y1 - rr.y0 < 1 ? 1 : rr.y1 - rr.y0;
  }
  p.scaled = p.render_width != pw || p.render_height != ph;
  return p;
}

PLAYER_VIEW_API void pview_apply_scale(pview_plan_out *p, double scale)
{
  if (!(scale > 0.0) || scale == 1.0) return;
  if (scale < 0.1) scale = 0.1;
  if (scale > 4.0) scale = 4.0;
  int w = (int)((double)p->render_width * scale + 0.5), h = (int)((double)p->render_height * scale + 0.5);
  w = w < 16 ? 16 : w > 8192 ? 8192 : w;
  h = h < 16 ? 16 : h > 8192 ? 8192 : h;
  p->render_width = w;
  p->render_height = h;
  p->scaled = w != p->present.x1 - p->present.x0 || h != p->present.y1 - p->present.y0;
}

#endif /* PLAYER_VIEW_IMPLEMENTATION */
#endif /* PLAYER_VIEW_H */
