/* cube.h - facts about the production that every layer shares. Header only, no state.
 *
 * The numbers come from the original (see doc/REFERENCE.md): the project document of the production (DocOptions: 640x360, 504 beats,
 * 152917/65536 beats per second) and the selector dialog of the original player (default resolution 1280x720).
 */
#ifndef CUBE_H_INCLUDED
#define CUBE_H_INCLUDED

#define CUBE_VERSION_MAJOR  1
#define CUBE_VERSION_MINOR  0
#define CUBE_VERSION_PATCH  0
#define CUBE_VERSION_STRING "1.0.0"

#define CUBE_TITLE    "fr-062: the cube"
#define CUBE_PAK_NAME "fr-062.pak"
#define CUBE_PROGRAM  "cube"

/* The document's resolution hint (wDocOptions ScreenX/ScreenY). Only its aspect (16:9) is used: the original player fits the picture
 * of this aspect into the window (wz4player main.cpp DoPaint); text overlays are sized relative to ScreenY (Layer2D, DocScreenY). */
#define CUBE_DOC_SCREEN_X 640
#define CUBE_DOC_SCREEN_Y 360

/* The resolution the original selector dialog offered by default, and the one the reference recording was made at. The original renders at
 * the selected resolution; so does the port unless --native-resolution asks for the window's own size. */
#define CUBE_DEFAULT_WIDTH  1280
#define CUBE_DEFAULT_HEIGHT 720

/* Timeline: 504 beats at 152917/65536 beats per second = 216.0005 s (the music is 215.968 s long). */
#define CUBE_BEATS                504
#define CUBE_BEATS_PER_SECOND_NUM 152917
#define CUBE_BEATS_PER_SECOND_DEN 65536
#define CUBE_DURATION_SECONDS     ((double)CUBE_BEATS * (double)CUBE_BEATS_PER_SECOND_DEN / (double)CUBE_BEATS_PER_SECOND_NUM)

/* Largest window or render size accepted on the command line */
#define CUBE_MAX_DIMENSION 8192

#endif /* CUBE_H_INCLUDED */
