/* player_view.h: the letterbox of the original player (fixtures computed by hand from its float formula), invariants over many window
 * sizes, and the render-size policy: the original's behaviour by default, --window-size and --native-resolution as the two deviations. */

#define PLAYER_VIEW_IMPLEMENTATION
#include <cube/player/player_view.h>
#include <cube/cube.h>

#include <stdio.h>
#include <stdlib.h>

#include "support/suite.h"

#define DX CUBE_DOC_SCREEN_X
#define DY CUBE_DOC_SCREEN_Y

static int rect_is(pview_rect r, int x0, int y0, int x1, int y1) { return r.x0 == x0 && r.y0 == y0 && r.x1 == x1 && r.y1 == y1; }

int suite_player_view(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  int failures = 0;

  /* fixtures: 16:9 fills the window; 4:3 is letterboxed; a square window too; an ultrawide one is pillarboxed */
  CHECK(rect_is(pview_letterbox(1280, 720, DX, DY), 0, 0, 1280, 720));
  CHECK(rect_is(pview_letterbox(1920, 1080, DX, DY), 0, 0, 1920, 1080));
  CHECK(rect_is(pview_letterbox(800, 600, DX, DY), 0, 75, 800, 525));     /* 800x450 */
  CHECK(rect_is(pview_letterbox(1000, 1000, DX, DY), 0, 219, 1000, 781)); /* arr 0.5625: h = 0.28125 -> 562 rows */
  CHECK(rect_is(pview_letterbox(2560, 720, DX, DY), 640, 0, 1920, 720));  /* arr 2: w = 0.25 -> 1280 columns */
  CHECK(rect_is(pview_letterbox(640, 360, DX, DY), 0, 0, 640, 360));
  CHECK(rect_is(pview_letterbox(1280, 1024, DX, DY), 0, 152, 1280, 872)); /* 5:4 */

  /* the picture's aspect is the document's, whatever the window: width/height within one pixel of 16:9 */
  int bad = 0;
  for (int h = 90; h <= 2160; h += 37) {
    for (int w = 160; w <= 4096; w += 53) {
      const pview_rect r = pview_letterbox(w, h, DX, DY);
      const int pw = r.x1 - r.x0, ph = r.y1 - r.y0;
      /* inside the window, centred within a pixel, touching two opposite edges, aspect error below ~1 pixel in the long direction */
      const int inside = r.x0 >= 0 && r.y0 >= 0 && r.x1 <= w && r.y1 <= h && pw > 0 && ph > 0;
      const int centred = abs(r.x0 - (w - r.x1)) <= 1 && abs(r.y0 - (h - r.y1)) <= 1;
      const int touching = (r.x0 == 0 && r.x1 == w) || (r.y0 == 0 && r.y1 == h) || (r.x0 <= 1 && w - r.x1 <= 1) || (r.y0 <= 1 && h - r.y1 <= 1);
      const long cross = (long)pw * DY - (long)ph * DX; /* 0 for an exact 16:9 */
      const int aspect = labs(cross) <= 2L * (DX + DY); /* both edges are truncated to whole pixels */
      if (!inside || !centred || !touching || !aspect) {
        if (bad++ < 5)
          printf("window %dx%d -> (%d,%d)-(%d,%d): inside %d centred %d touching %d aspect %d\n", w, h, r.x0, r.y0, r.x1, r.y1, inside, centred, touching,
                 aspect);
      }
    }
  }
  CHECK(bad == 0);

  /* the document aspect is only an aspect: 1280x720 and 16x9 give the same rectangle */
  CHECK(rect_is(pview_letterbox(800, 600, 1280, 720), 0, 75, 800, 525));
  CHECK(rect_is(pview_letterbox(800, 600, 16, 9), 0, 75, 800, 525));

  /* plan, the original's behaviour: Resolution is the window; the picture is rendered into the letterbox of it */
  pview_plan_out p = pview_plan(1280, 720, DX, DY, 0, 1280, 720);
  CHECK(rect_is(p.present, 0, 0, 1280, 720) && p.render_width == 1280 && p.render_height == 720 && !p.scaled);
  p = pview_plan(800, 600, DX, DY, 0, 800, 600);
  CHECK(rect_is(p.present, 0, 75, 800, 525) && p.render_width == 800 && p.render_height == 450 && !p.scaled); /* not stretched to 800x600 */

  /* --window-size: a fixed resolution scaled to another window */
  p = pview_plan(1920, 1080, DX, DY, 0, 1280, 720);
  CHECK(rect_is(p.present, 0, 0, 1920, 1080) && p.render_width == 1280 && p.render_height == 720 && p.scaled);
  p = pview_plan(800, 600, DX, DY, 0, 1280, 720);
  CHECK(rect_is(p.present, 0, 75, 800, 525) && p.render_width == 1280 && p.render_height == 720 && p.scaled);

  /* --native-resolution: render at the window's own letterbox size, nothing to scale */
  p = pview_plan(800, 600, DX, DY, 1, 1280, 720);
  CHECK(rect_is(p.present, 0, 75, 800, 525) && p.render_width == 800 && p.render_height == 450 && !p.scaled);
  p = pview_plan(3840, 2160, DX, DY, 1, 1280, 720);
  CHECK(p.render_width == 3840 && p.render_height == 2160 && !p.scaled);
  p = pview_plan(2560, 720, DX, DY, 1, 1280, 720);
  CHECK(rect_is(p.present, 640, 0, 1920, 720) && p.render_width == 1280 && p.render_height == 720 && !p.scaled);

  /* --scale: the render size follows, the present rectangle does not; 1 and nonsense change nothing; the limits clamp */
  p = pview_plan(1280, 720, DX, DY, 0, 1280, 720);
  pview_apply_scale(&p, 0.5);
  CHECK(rect_is(p.present, 0, 0, 1280, 720) && p.render_width == 640 && p.render_height == 360 && p.scaled);
  p = pview_plan(1280, 720, DX, DY, 0, 1280, 720);
  pview_apply_scale(&p, 2.0);
  CHECK(p.render_width == 2560 && p.render_height == 1440 && p.scaled);
  p = pview_plan(1280, 720, DX, DY, 0, 1280, 720);
  pview_apply_scale(&p, 1.0);
  CHECK(p.render_width == 1280 && !p.scaled);
  pview_apply_scale(&p, 0.0);
  CHECK(p.render_width == 1280 && p.render_height == 720);
  pview_apply_scale(&p, -3.0);
  CHECK(p.render_width == 1280);
  p = pview_plan(1280, 720, DX, DY, 0, 1280, 720);
  pview_apply_scale(&p, 0.01); /* clamped to 0.1: 128x72 */
  CHECK(p.render_width == 128 && p.render_height == 72);
  p = pview_plan(16, 16, DX, DY, 1, 1280, 720);
  pview_apply_scale(&p, 0.1); /* never below 16 pixels */
  CHECK(p.render_width == 16 && p.render_height == 16);
  p = pview_plan(8192, 4608, DX, DY, 1, 1280, 720);
  pview_apply_scale(&p, 4.0); /* never above 8192 */
  CHECK(p.render_width == 8192 && p.render_height == 8192);
  p = pview_plan(1280, 720, DX, DY, 0, 1280, 720);
  pview_apply_scale(&p, 0.8); /* a scale that brings back the present size is not "scaled" */
  pview_apply_scale(&p, 1.25);
  CHECK(p.render_width == 1280 && p.render_height == 720 && !p.scaled);

  p = pview_plan(160, 90, DX, DY, 1, 1280, 720);
  pview_apply_scale(&p, 100.0); /* clamped to 4 (not to the pixel limit): 640x360 */
  CHECK(p.render_width == 640 && p.render_height == 360);
  p = pview_plan(1280, 720, DX, DY, 0, 1280, 720);
  pview_apply_scale(&p, 0.3333); /* 426.6 and 239.98: rounded, not truncated */
  CHECK(p.render_width == 427 && p.render_height == 240);

  /* degenerate windows (minimised) never produce a zero or negative size */
  p = pview_plan(0, 0, DX, DY, 1, 1280, 720);
  CHECK(p.render_width >= 1 && p.render_height >= 1);
  p = pview_plan(-5, 3, DX, DY, 0, 0, -1);
  CHECK(p.render_width >= 1 && p.render_height >= 1);
  return failures ? 1 : 0;
}
