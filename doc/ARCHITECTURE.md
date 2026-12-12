# Architecture

## Layers

```mermaid
flowchart TB
  main["src/player/main.c<br/>SDL3: window, GL context, loop, files, audio device, Emscripten"]
  player["include/cube/player/player_*.h<br/>clock, loading in slices, window policy, command line, credits"]
  render["include/cube/render/<br/>glr.h (GL), draw.h (drawer), fx.h (post effects)"]
  audio["include/cube/audio/ogg.h<br/>the soundtrack"]
  core["include/cube/core/*.h<br/>pak, cca, wz4, gfxmath, script, bitmap, mesh, bsp, frame, matgen, and their operator layers"]
  main --> player
  main --> render
  main --> audio
  main --> core
  player --> core
  render -.-> core
```

Everything below `main.c` is free of platform code: no window, no OpenGL loader, no audio device, no threads and no file access beyond what the
caller hands in. The seam is small and lives in `main.c`: it reads the data package, creates the window and the context (OpenGL ES 3.0, else
OpenGL 3.3 core), passes `SDL_GL_GetProcAddress` (native) or the linked WebGL 2 entry points (web) to `glr_create`, feeds the audio device, and runs the
loop (`while` natively, `emscripten_set_main_loop_arg` in the browser). `draw.h` and `fx.h` include the headers of `core` for the frame events and the
shader text; `core` never includes anything from `render`.

| Header | Role |
|---|---|
| `cube.h` | constants of the production: the document's resolution hint (640x360), the default resolution (1280x720), the timeline (504 beats, 152917/65536 beats per second, 216.0005 s) |
| `core/pak.h` | the original's `sDemoPackFile`: a validating directory reader, `pak_find` with the original's lookup rules, `pak_load` (a stored copy or a CCA unpack, size-capped) |
| `core/cca.h` | the original's range-coder decompressor (`DecodeChunk`), with checked reads, offsets and numbers (the original validates none of them) |
| `core/wz4.h` | the werkkzeug4 document: the original's `Serialize_` functions over a bounds-checked reader, the class defaults laid under the stored words, the stack wiring (`ConnectStack`), stores and links, conversions with the type hierarchy; it owns its memory in one arena. `core/wz4/class_ids.inc` (`WZ4T_*`, `WZ4C_*`) and `classes.inc` (the 76 classes the document uses, with defaults, inputs and field layout) are **generated** by `tools/gen_classes.py` from the original's own dump |
| `core/wz4_inputs.h` | `wBuilder::ParseR`'s mapping of stack inputs, links and default ops to the inputs of a class (with varargs), and the field lookup; shared by the operator layers |
| `core/gfxmath.h` | fdlibm `sin cos tan atan atan2 exp log log2 acos pow` (no host libm), the original's float wrappers (`(float)sin((double)x)`), `sClamp`/`sMin`/`sMax`/`sAbsMod`/`sSmoothStep` with their edge cases, the spline basis weights, `sRandom`/`sRandomMT`/`sRandomKISS`/`sChecksumMurMur`, Perlin noise |
| `core/script.h` | the animation script language: scanner, type-checking compiler (constant folding, typed vectors and colours, swizzles), bytecode VM and `ScriptSpline`, after `wz4lib/script.cpp`; bounded and checked where the original is not (the limits are listed in the header) |
| `core/anim.h` | binds a node's animatable parameters for its script from the class table (`wz4_class_info.anims`, generated from the original's `Anim<Class>::Bind`) |
| `core/bitmap.h` | procedural bitmaps and textures: `GenBitmap` (four 15 bit channels in a `uint64`) with Flat, Perlin, Cell and Rotate (the original's SSE2 colour arithmetic written out lane by lane), `sImage` (ARGB8888, the box-filter `Half`), the converted texture (I8, A8, ARGB8888 and the float formats, with the mip chain) made by `MakeTexture`/`MakeTexture2`, and the `.wz4tex` reader |
| `core/bitmap_ops.h` | the bitmap and texture operators of the document (Flat, Perlin, Cell, Rotate, MakeTexture, MakeTexture2, Import) over a loaded `wz4_doc`: input mapping as `wBuilder::ParseR` does it, Store/Load as pass-throughs, the implicit `GenBitmap -> Texture2D` conversion, a memoising cache |
| `core/geom.h` | the vectors, `sMatrix34` (3x4, rows `i j k l`), `sSRT::MakeMatrix` (turns, not radians), `sAABBox`, the viewport and the frustum of the original, in its order of operations: the products and the cofactor inverse are written out so that the floats equal the original's bit for bit |
| `core/mesh.h` | `Wz4Mesh` as the renderer reads it: a vertex of 15 floats and the piece (chunk) it belongs to, a face of 3 or 4 vertices, a cluster per material; Grid, Cube, Add (+ MergeClusters), Transform, TransformEx, Invert, Multiply, SetMaterial, `CalcNormalAndTangents` with the original's lookup quirks; limits instead of the original's undefined behaviour |
| `core/bsp.h` | `Wz4BSP`: the tree of a mesh (`FromMesh`), the random cuts of the solid cells (`SliceAndDice`, the same random numbers in the same order) and the convex pieces as a mesh of chunks (`BSPToMesh`); depth-bounded, allocation failures reported |
| `core/mesh_ops.h` | the mesh and BSP operators over a loaded `wz4_doc`, with the input mapping of `wz4_inputs.h`; Store/Load/Nop as pass-throughs, the material as the op behind its Store. `mop_calc_all` counts the consumers, **takes a result over** when its last consumer modifies it (the executive's `RefCount == 1`) and frees it after its last use |
| `core/frame.h` | the render graph: the nodes of the `Wz4Render` operators built from the document (inputs, Store/Load pass-through, the `RenderMesh` conversion per producer, `AddChilds` collapse and sort) and one frame as the player shows it: `BeginShow`, the animation scripts in the original's order, cameras, clips, `Transform` matrices, `Prepare` and `Render` per pass. The result is a stream of events to a `frame_sink` (what the renderer will draw); nothing is drawn here |
| `core/matgen.h` | the material system, after the original's `ShaderCreator` (the fragment linker, the register assignment), `ModMtrl::CreateShader`, the light environment and the modules (lights, Lambert, Phong, textures, constants, displacement, fog, ground fog, clip planes) and the production's own sphere slicer. A material plus a light-environment setup and a target make a shader: the pixel and vertex shader as **HLSL (compared character by character with the original's)** and as **GLSL ES 3.00** from the same fragments, the lists of constants, inputs, binds and textures, and the vertex format. Only the original's "one matrix" mode is implemented, without shadows and spot lights, which the production does not use |
| `render/glr.h` | the GL function table (`GLR_GL_FUNCTIONS`), the **capability probe** (render targets are asked of the driver by creating them: RGBA8/16F/32F, R16F/R32F; extensions by name; limits), `glr_requirements` (what the port cannot run without, and warnings for what has a fallback), programs, buffers, vertex arrays, samplers, renderbuffers, blits and the readback; on desktop core the `#version 300 es` line becomes `#version 330 core` |
| `render/draw.h` | the drawer, the sink of `frame.h`: for each cluster the frustum keeps it takes the cluster's material, asks `SkipPhase`, makes the shader (`matgen.h`) and either records it in the **plan** (no GL: the tests compare the plan with the original's) or draws it: program, constants, textures and samplers, the vertex array of the cluster (triangle fans, vertices in order of first use, 32-bit indices above 65534), the state of the material (depth, cull with the mirror variant, blend, colour mask) and the offscreen picture. The Z/normal pass has a target of its own (RGBA16F at half size, cleared white). The Direct3D 9 to OpenGL conventions are listed in the header |
| `render/fx.h` | the post effects of the original's IPP: bloom, SSAO, depth of field 2, the blur they share (`BlurFirst`'s 16 bilinear taps, `BlurLine`'s nine, the chain by radius), the Z/normal target and its low-resolution copy, the picture's ping-pong (two RGBA8 targets that change hands) and a pool of render targets. Two parts like `draw.h`: the **plan** (every quad goes to a recorder) and the **GL part** (nine programs, 70 permutations, GLSL ES 3.00 in the original's Direct3D texture coordinates with one flip where they meet GL's). RGBA32F (the blurred depth) falls back to RGBA16F without float filtering |
| `audio/ogg.h` | the soundtrack: an Ogg Vorbis stream decoded on demand through `third_party/stb/stb_vorbis.c` (v1.22, with small patches for damaged files, each marked `cube patch:`); the 5.5 MB file stays compressed in memory, and the decoder's tables use small own `sin/cos/exp/log/pow`, so the samples do not depend on the C library |
| `player/player_core.h` | `pclock` (the audio device's played frames as a smooth, never-backwards clock that never leads what is audible), `paudio` (the song: play, pause, seek to a sample, position, end) and the original's time conversion (`ptime_*`: whole milliseconds, `sMulDiv(ms, BeatsPerSecond, 1000) + BeatStart`, `(TimeBeat >> 16) >= Beats`) |
| `player/player_load.h` | the loading as a state machine (`pload`): document, analysis, bitmaps and textures, meshes, render graph, song bytes. `pload_step(budget)` runs whole steps until the budget is spent (a step is one operator), so a page can draw a bar between them; one-shot loading is the same code with no budget |
| `player/player_args.h` | the command line, SDL-free |
| `player/player_view.h` | `pview_letterbox`, the original's `DoPaint` rectangle step for step, and `pview_plan`, the render size and present rectangle for the three resolution policies |
| `player/player_credits.h` | the credits and the embedded licences (`cube --licenses`) |

## Single-header convention

Every library follows the stb pattern:

* including a header declares the API; defining `<NAME>_IMPLEMENTATION` before the include in exactly one translation unit also compiles the implementation (`main.c` does it for all of them);
* `<NAME>_STATIC` (`PAK_STATIC`, `GLR_STATIC`, `PLAYER_ARGS_STATIC`, ...) makes every function `static`: the test runner uses it so that many suites can share one program and test white-box;
* `<PREFIX>_MALLOC` and `<PREFIX>_FREE` (`PAK_MALLOC`, `GLR_MALLOC`, ...) replace the allocator of a library;
* **no header has mutable global state**; every function works on an object the caller owns (the CTest test `headers_no_mutable_statics` scans `include/cube`);
* errors are return codes or `NULL`; no exceptions and no `exit()` in a library;
* strict binary32 arithmetic: `-ffp-contract=off` travels with `cube::headers`, never `-ffast-math`.

## From the data package to the picture

```mermaid
flowchart LR
  pak["fr-062.pak"] --> cca["cca.h<br/>unpack"]
  cca --> wz4["wz4.h<br/>document: ops, stores, links"]
  cca --> ogg["ogg.h<br/>music"]
  wz4 --> bop["bitmap_ops.h<br/>textures"]
  wz4 --> mop["mesh_ops.h<br/>meshes, BSP"]
  wz4 --> frame["frame.h<br/>render graph"]
  wz4 --> matgen["matgen.h<br/>shaders"]
  frame -->|events| draw["draw.h<br/>drawer"]
  bop --> draw
  mop --> draw
  matgen --> draw
  draw --> fx["fx.h<br/>post effects"]
  fx --> screen["picture"]
```

The data package holds 11 files: the werkkzeug4 document of the production, the music, eight pre-rendered text textures and the name of the
project file. The document is a graph of 883 operators on 16 pages; 51 of them are stores, and 395 are reachable from the store `root`, which is
what the demo shows. The player works through it as the original does:

1. **Document.** `pak_load` unpacks the entry (`cca.h`), `wz4_load` builds the operators, their wiring and the stores.
2. **Textures.** `bop_run_*` runs the 24 bitmap and texture operators the demo reaches. The results are bit-identical to the original's, including every mip level.
3. **Meshes.** `mop_run_*` runs the 65 mesh and BSP operators, which produce about 3.2 million faces in the 21 meshes the document keeps.
4. **Render graph.** `frame.h` builds the nodes of the render operators. For a demo time it runs the animation scripts, places the cameras and the clips, and emits events: a control (camera, clear, light environment), a mesh with its matrices, the clusters that the frustum keeps, 2D layer quads and the post effects of the pass.
5. **Drawing.** `draw.h` turns each event into GL calls. `matgen.h` writes the shader of every material and light setup at the first use, `fx.h` draws bloom, SSAO and depth of field between the passes, and the picture ends in the window's letterbox.

The original shows a progress window while it loads and draws the whole demo once before the music starts, to fill its caches
(`CacheWarmup`). The port does the same, in the same order, which is why nothing is compiled or uploaded after the demo has started.

## Resolution policy

The original's selector has one "Resolution" that is both the window size and the render size; the picture (16:9, from the project's 640x360 hint) is
rendered into the letterbox of that window. The port keeps that as the default (`1280x720`) and adds two deliberate deviations: `--window-size` (a window of
another size; the picture is rendered at the resolution's letterbox size and scaled) and `--native-resolution` (render at the window's own letterbox size; on the
web a check box). Bloom and SSAO depend on the render size, so the default matches the original. `player_view.h` and the `player_view` and `player_cli_gl` suites pin all of
it, including the original's float truncation.

## The player's run

`src/player/main.c` runs three phases in the order the original's `wz4player` does (`OnPaint3D`):

* **Loading** (`pload_step` in slices of 10 ms behind a progress bar). Natively the load takes about a second, almost all of it in the meshes.
* **Warm-up**: the demo is drawn at every 16th beat from the end to the start, after every texture has been uploaded. The programs compile and the geometry reaches the GPU.
* **Play.** The sound opens after the loading. On the web the browser starts the AudioContext only after a gesture, and SDL's backend discards what it is given until then, so the demo waits for it. The sound is the master clock: `pclock` follows `put - queued - latency`, and the demo time is its position in whole milliseconds turned into beats as the original does.

SDL3 reports one device buffer of output latency while a real device holds more (about 70 ms were measured on PipeWire), so the clock is also bounded by the wall time
since the sound started (sound cannot be heard before it is queued): the picture is never ahead of the sound, and follows the sound when the device falls
behind. Without sound (`--no-audio`, or no device) the wall clock is used. Pause rewinds the sound to the picture; `J` jumps a second (the original's `MusicPlayer.Skip`).

A time always gives the same picture, whatever was drawn before (`--seek-check`): no state of one frame leaks into the next.

## Memory

The meshes are generated on the CPU (357 MB for the 21 the document keeps: 4.67 million vertices of 64 bytes and 3.16 million faces). The warm-up uploads what the
demo draws (27 geometries, 186 MB on the GPU: a cluster is uploaded once per vertex format, and the depth pass and the main pass mostly use the same one), and then
`mop_drop_geometry` frees the vertices, the faces and the BSP trees. The resident set of a native run falls from 481 MB to 196 MB. The drawer remembers which
clusters have faces (`rd_keep_mesh`) and counts a draw that needs geometry that is gone (`rd_stats.geometry_lost`: the run says so and fails; a sweep of the whole demo
after the warm-up proves that none is needed). The peak is the generation of the meshes (537 MB natively, 508 MB of WebAssembly heap, which cannot shrink), so the web
build starts at 256 MB and may grow to 1 GB (`CUBE_WEB_MAX_MEMORY`); a regression past that fails loudly. `--keep-meshes` keeps the CPU data.

## Capability probe

The demo needs RGBA16F render targets (the Z/normal pass), RGBA32F ones and R32F height maps read in the vertex shader (the displaced grids). These are the places
where a browser or a driver can disappoint. `glr_create` therefore checks them at start-up by creating the targets, and `--gl-info` prints the result. The player
refuses to start on a driver that misses a *requirement* and prints *warnings* for features that have a fallback in the port.

## Determinism

The textures, meshes and shaders of the original are reproduced bit for bit, and the test suites compare them with what the original's own code makes (see
[REFERENCE.md](REFERENCE.md) and [TESTING.md](TESTING.md)). That needs the same arithmetic on every platform:

* strict binary32 arithmetic: no `-ffast-math`, no fused multiply-add (`-ffp-contract=off`), `/fp:precise` with MSVC;
* the transcendental functions come from `core/gfxmath/fdlibm.inc` and `fdlibm_extra.inc`, never from the C library, because libm's results differ between platforms and versions. The original used the same Sun code through its C runtime. Only the IEEE-exact `sqrt`, `ldexp`, `floor` and `fabs` remain;
* the original's SSE2 colour arithmetic is written out lane by lane, and `%f` is Altona's printer (`sFloatInfo`), because shader text and constants are compared as text.

## The web build

`cmake --preset web` builds the same `main.c` with Emscripten into `build/web/dist` (`index.html`, `index.js`, `index.wasm`). The data package is linked into the module
(`--embed-file`), so the page makes three requests. SDL3 supplies the window, the WebGL 2 context and the audio (an AudioContext). There are no pthreads: a page can only
share memory between threads with COOP/COEP headers, which GitHub Pages does not send, so the loading and the warm-up run in time slices on the main thread
between two pictures of the loading bar. The page (`web/index.html`) offers the resolution, "render at window size" (the same `--native-resolution`) and a loop switch, and
tells the player when the demo has started and when it has ended.
