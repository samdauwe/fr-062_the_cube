# Reference implementation

What the port is measured against, which code of the original each part corresponds to, and where the test data comes from.

## The original

The production was made with werkkzeug4, Farbrausch's tool, and released as the player `fr-062.exe` plus its data. Its source is part of the
public Farbrausch release, <https://github.com/farbrausch/fr_public>, in the `altona_wz4` folder:

| Path (below `altona_wz4`) | Contents |
|---|---|
| `altona/main/base`, `altona/main/util` | the Altona base library: types, math, serialization, the render target manager, the post effects helper |
| `altona/main/wz4lib` | the werkkzeug4 document, builder, scripts and the executive |
| `wz4/wz4frlib` | the operators the production uses: bitmaps, meshes, BSP, materials, the render nodes, the post effects |
| `wz4/wz4player` | the player: window, music, timeline |
| `demos/the_cube` | the project (`fr-062_party.wz4`), the music, the text textures, the readme and the data licence |

This repository does not contain that source. It is only needed to rebuild the fixtures (see below), through the `FR_PUBLIC` variable of
[tools/oracle/build_oracle.sh](../tools/oracle/build_oracle.sh).

## Which code corresponds to which source

| Port | Original |
|---|---|
| `core/pak.h`, `core/cca.h` | `wz4/wz4frlib/packfile.cpp`: `sDemoPackFile`, the range coder `DecodeChunk` |
| `core/wz4.h`, `core/wz4_inputs.h`, `core/wz4/*.inc` | `altona/main/wz4lib/doc.cpp` (`Serialize_`, `ConnectStack`, stores, links), `build.cpp` (`wBuilder::ParseR`); the class tables come from the `*_ops.ops` files through Altona's `wz4ops` tool |
| `core/gfxmath.h` | `altona/main/base/types.cpp`, `types.hpp`: `sRandom`, `sRandomMT`, `sRandomKISS`, `sChecksumMurMur`, `sMakeMask`, `sSmoothStep`, `sFloatInfo`; Perlin and the spline weights from `wz4/wz4frlib/wz3_bitmap_code.cpp` and `altona/main/wz4lib/script.cpp`; the transcendental functions are the fdlibm of the original's C runtime |
| `core/script.h`, `core/anim.h` | `altona/main/wz4lib/script.cpp`: scanner, compiler, `ScriptContext`, `ScriptSpline`; the generated `Anim<Class>::Bind` functions |
| `core/bitmap.h`, `core/bitmap_ops.h` | `wz4/wz4frlib/wz3_bitmap_code.cpp`, `wz3_bitmap_ops.ops`; `altona/main/util/image.cpp` (`sImage`, `sImageData`) |
| `core/geom.h` | `altona/main/base/math.cpp`, `math.hpp`: `sMatrix34`, `sSRT`, `sAABBox`, `sViewport`, `sFrustum` |
| `core/mesh.h`, `core/mesh_ops.h` | `wz4/wz4frlib/wz4_mesh.cpp`, `wz4_mesh_ops.ops` |
| `core/bsp.h` | `wz4/wz4frlib/wz4_bsp.cpp`, `wz4_bsp_ops.ops` |
| `core/frame.h` | `wz4/wz4frlib/wz4_demo2.cpp`, `wz4_demo2nodes.cpp`, `wz4_demo2_ops.ops`: the render nodes, cameras, clips, light environments, `Layer2D` |
| `core/matgen.h` | `wz4/wz4frlib/wz4_modmtrlsc.cpp` (`ShaderCreator`), `wz4_modmtrl.cpp` (`ModMtrl::CreateShader`), `wz4_modmtrlmod.cpp` (the modules, `ModLightEnv`), `fr062_ops.ops` (the sphere slicer) |
| `render/draw.h` | the Direct3D 9 renderer of Altona (`altona/main/base/graphics_dx9.cpp`) as the render nodes drive it, with OpenGL ES 3 in its place |
| `render/fx.h` | `wz4/wz4frlib/wz4_ipp.cpp` (`RNSSAO`, `RNDof2`), `tron.cpp` (`RNBloom`), `altona/main/util/ipp.cpp` (the blur, `ReadScreen`/`WriteScreen`, `sRenderTargetManager_`) and the shaders of `wz4_ipp_shader.asc`, written as GLSL |
| `player/player_core.h`, `player_load.h`, `player_view.h` | `wz4/wz4player/main.cpp` (`OnPaint3D`, `DoPaint`, the music clock), `altona/main/wz4lib/doc.cpp` (`CacheWarmup`), `basic.cpp` (`MilliSecondsToBeats`) |
| `audio/ogg.h` | `wz4/wz4player/vorbisplayer.cpp`; the decoder is stb_vorbis |

The names of types and functions follow the original where a part is a transcription, so that the two sources can be read side by side.

## The data

[assets/fr-062.pak](../assets/fr-062.pak) is the data package of the release, byte for byte. [tools/pak_extract.py](../tools/pak_extract.py) unpacks it (11
entries; see [assets/ATTRIBUTION.md](../assets/ATTRIBUTION.md)). The document in it is identical to `demos/the_cube/fr-062_party.wz4` of the source release, as
are the music and three of the text textures; `txt_cr_5.wz4tex` of the package differs from the one in the data folder in 1,454 bytes, and the package's is the one
the player uses. [tools/wz4_doc.py](../tools/wz4_doc.py) and [tools/reach.py](../tools/reach.py) read the document independently of the port: 883 operators, 51 stores, 395 operators
reachable from the store `root`, of which 336 are not just Load, Store or Nop, in 43 classes.

The project's own hints are 640x360, 504 beats and 152917/65536 beats per second. The original's selector offers resolutions and starts at 1280x720.

## The letterbox

`wz4/wz4player/main.cpp`, `MyApp::DoPaint`:

```
scrnaspect = sGetRendertargetAspect();  demoaspect = ScreenX/ScreenY (640/360);  arr = scrnaspect/demoaspect;
w = h = 0.5;  if (arr > 1) w /= arr; else h *= arr;
ScreenRect.Init(sx*(0.5-w)+0.5, sy*(0.5-h)+0.5, sx*(0.5+w)+0.5, sy*(0.5+h)+0.5)      // truncated to integer pixels
```

`pview_letterbox` is this, in float, and the `player_view` suite holds fixtures computed from it by hand (800x600 gives 800x450 at y 75; 2560x720 gives
1280x720 at x 640). The original renders the picture into that rectangle, so "Resolution 800x600" renders 800x450; `pview_plan` does the same.

## Behaviour of the original that the port depends on

* the player loads the document, draws every 16th beat once (the cache warm-up), then starts the music; the clock is the audio position;
* the Z/normal pass is an ARGB16F colour pass, not a depth texture, and the displaced grids read R32F vertex textures; this is why the port needs RGBA16F render targets and vertex texture fetch (see the capability probe in [ARCHITECTURE.md](ARCHITECTURE.md));
* the demo's texture quality is 0, so only the texture formats and sizes of that setting occur (I8, ARGB8888 and R32F); DXT textures, which other quality settings of the original would make, have no platform-independent reference, so the port answers such a request with the same picture uncompressed (see `core/bitmap.h`);
* the original's float printer (`%f`) decides the text of the shaders, and the shaders' constants are compared as text.

## Where the test data comes from

Most of [tests/data](../tests/data) is the output of the original code. [tools/oracle](../tools/oracle) builds a **headless Linux program from the original sources**: the
original loader, builder, scripts, bitmap, mesh and BSP operators, render nodes, shader generator and post effects, with the renderer replaced by one that
draws nothing and writes down what it is asked to draw. [build_oracle.sh](../tools/oracle/build_oracle.sh) copies the source tree named by `FR_PUBLIC`, applies the small
patches in [tools/oracle/patches](../tools/oracle/patches) to the copy (the Linux and C runtime model, recording hooks, the shader generator's hook), generates the operator tables and builds
the program; the source tree itself is never touched. The logic of the nodes (`Simulate`, `Transform`, `Prepare`, `Render`, the clip and camera code) is the original's, unchanged.

```sh
FR_PUBLIC=~/fr_public tools/oracle/build_oracle.sh build/oracle     # a few minutes; needs g++, python3, patch, as
python3 tools/pak_extract.py assets/fr-062.pak build/pak            # the document and the textures for the oracle
(cd build/oracle && ./oracle ../pak/fr-062_merged2.wz4 -dump)       # one mode per fixture, see the header of each file
```

| Fixture (in `tests/data`) | Made by | Used by suite |
|---|---|---|
| `pak_entries.txt` | `tools/pak_extract.py` (an independent transcription of the CCA decoder) | `cca`, `pak` |
| `document_classes.txt`, `document_reachability.txt` | `tools/wz4_doc.py`, `tools/reach.py` (kept honest by the CTest test `document_facts`) | `wz4`, `load` (`document_reachability.txt`) |
| `oracle_doc.txt`, `oracle_fields.txt` | `oracle -dump`, and the structs `wz4ops` generates (`tools/gen_classes.py --oracle`) | `wz4` |
| `oracle_math.txt`, `math_vectors.txt` | `oracle -math`; correctly rounded references made with mpmath (`tools/gen_math_vectors.py`) | `gfxmath` |
| `oracle_script.txt`, `oracle_cases.txt`, `oracle_cases_fuzz.txt`, `script_cases*.txt` | `oracle -script`, `-scriptcases`; the scripts are hand-written or made by `tools/gen_script_cases.py` | `script` |
| `oracle_bitmaps.txt`, `oracle_stores.txt`, `oracle_bmpcases.txt`, `bmp_cases.txt` | `oracle -bitmaps`, `oracle <doc>` (its default mode: the stores), `-bmpcases`; the cases by `tools/gen_bitmap_cases.py` | `bitmap` |
| `oracle_meshes.txt`, `oracle_meshcases.txt`, `mesh_cases.txt` | `oracle -meshes`, `-meshcases`; the cases by `tools/gen_mesh_cases.py` | `mesh` |
| `frame_times.txt`, `oracle_frames.txt` | `tools/gen_frame_times.py`; `oracle -frames` | `frames`, `draw` |
| `oracle_shaders.txt`, `floatfmt_cases.txt`, `oracle_floatfmt.txt` | `oracle -shaders`, `-floatfmt` (`tools/gen_floatfmt_cases.py`) | `matgen` |
| `oracle_ipp.txt` | `oracle -frames ... -ipp`: every quad of every post effect | `draw`, `fx` |
| `ogg_reference.txt` | ffmpeg's Vorbis decoder (`tools/gen_ogg_reference.py`) | `audio` |
| `reference/demo_tNNNs.png` | stills of a recording of the original, see below | `reference_ssim` |

Every fixture says in its first lines how to regenerate it. The generated class tables `core/wz4/classes.inc` and `class_ids.inc` are written by `tools/gen_classes.py` from
`oracle_doc.txt` and `oracle_fields.txt`; the CTest test `class_tables` checks that they are up to date.

Where the original has undefined behaviour the port defines the behaviour, and the copy of the original that the oracle runs is patched the same way: Cell writes its 16x16 tiles clipped to
the bitmap (the original writes past the end of a bitmap smaller than 16 pixels; `patches/wz3_bitmap_code.cpp.diff`), and the C runtime model of the oracle makes `float` functions behave as the Windows
build's. Scripts that make the original call `sFatal` (a ternary, `!` on a float) cannot be run by it: `script_cases_fatal.txt` only requires that the port reports an error.

## The original picture

`tests/data/reference/` holds 13 stills (640x360, at 7, 20, 27, 30, 36, 48, 68, 89, 115, 140, 168, 195 and 212 s) of a recording of the original `fr-062.exe` running at 1280x720
under Wine (Direct3D translated to OpenGL by wined3d) with the full post-processing chain. The recording shows the demo with a fixed offset: `video_time = 1.00008 x demo_time + 2.102 s`,
and the capture lags the demo by about 0.045 s, which [tools/compare_reference.py](../tools/compare_reference.py) takes into account. The comparison cannot be exact, because
the recording is compressed video made through a translation layer, and so it is a regression check with thresholds (SSIM of the luminance, and with both pictures blurred), not an equality.

Measured over the 13 stills: SSIM 0.67 to 0.99, mean 0.88; blurred (sigma 2) 0.85 to 1.00, mean 0.95.

Known differences between the recording and the port:

* **The 28 to 40 s scene.** The recording shows no SSAO smudges on the sphere slicer, while the shader text of the original's depth pass would cut holes there. `--z-solid-slicer` reproduces the recording (30 s: SSIM 0.775 to 0.842); it is off by default, so the port draws what the original's shaders say. The two stills at 30 and 36 s have lower thresholds because of this.
* **Brightness.** At 20, 27 and 140 s the recording is 13 to 37 % darker on flat surfaces than the port. The cause is not known: the shaders are identical in text to the original's, and the comparison of every post-effect quad matches. It may lie in the recording (Wine's Direct3D renderer, the video capture), but that was not established.
