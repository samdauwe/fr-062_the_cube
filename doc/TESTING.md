# Testing

## The runner

```sh
./build/release/cube_tests                    # every suite, a few at a time; no arguments needed
./build/release/cube_tests --list             # the names of the suites
./build/release/cube_tests wz4 player_        # the suites whose name contains one of the words
./build/release/cube_tests wz4                # exactly the suite named wz4 (a full suite name selects only that suite)
./build/release/cube_tests --jobs 2 --verbose
cmake --build build/release --target check    # builds and runs it
ctest --test-dir build/release -j8            # one CTest test per suite, plus the repository checks and the comparisons with the original
```

[tests/test_main.c](../tests/test_main.c) is the only `main` of the test program. The suites are the functions `int suite_<name>(int argc, char **argv)` of
[tests/suites](../tests/suites); [tests/suites.def](../tests/suites.def) lists them with their arguments (the directories of the shipped data and of the
fixtures), a time limit and flags. CMake reads the same file to register the CTest tests, so adding a suite means writing the function and adding one line.

A suite returns `0` on success, `77` when it cannot run on this machine (no OpenGL context, no browser) and anything else on failure.

On POSIX systems the runner starts every suite in a child process:

* a crash, an `exit()` or a hang (the time limit is enforced) in one suite cannot touch another;
* the output of a suite is captured and printed only when it fails (or with `--verbose`);
* up to `--jobs` suites run at once (default: the number of processors, at most 8; the option accepts 1 to 32); a suite flagged `SUITE_SERIAL` runs alone afterwards, and one flagged `SUITE_SOFTWARE_GL` runs on Mesa's software driver (the flags are available; the current suites need neither);
* `CUBE_TEST_TIMEOUT_SCALE=N` multiplies the time limits (slow machines; CTest sets it for the `asan` preset).

Elsewhere (Windows) the suites run one after the other in the runner's own process.

Each suite includes the library headers with `*_IMPLEMENTATION` and `*_STATIC`, so it has a private copy of the code it tests and can use its internals.
The one exception is the `linkage` suite: it compiles the implementation into one translation unit and uses the header without it in another, which is what a user of
the single-header libraries does. `CUBE_FUZZ_ITERATIONS=n` raises the number of random inputs of the fuzzing parts of the `script`, `bitmap`, `wz4` and `mesh` suites.

## Where the expectations come from

Most suites compare the port with **the original's own code**: [tests/data](../tests/data) holds what a headless Linux build of the original sources printed for the
same input (the oracle, [REFERENCE.md](REFERENCE.md) describes it and lists which fixture comes from which tool). The expected values are therefore not
typed in by hand and not derived from the port: a suite that passes says the port computes what the original computed, bit for bit (floats are compared as bits,
bitmaps, meshes and shader text as hashes or text). Where the original has undefined behaviour or no reference exists, the exception is written down in the suite.

## Suites

| Suite | Checks |
|---|---|
| `linkage` | the single-header layout links across translation units |
| `player_args` | defaults, every option, last one wins, malformed sizes (`+1280x720`, `1e3x720`, ` 1280x720` must be rejected), every error text, the usage text |
| `player_view` | the letterbox against fixtures computed by hand from the original's `DoPaint` formula, invariants over about 2,000 window sizes, the render size policy of the three resolution modes, `--scale` |
| `player_credits` | the credits and every licence, in order |
| `pak` | the real package (11 entries with their exact offsets and sizes), case and directory insensitive lookup, truncation at every length below 600 bytes with exact-size buffers so that a sanitizer sees an over-read, every byte of the directory set to hostile values: a successful open is always consistent |
| `cca` | the range coder: all 11 entries equal the SHA-256 fixture made by the independent Python transcription; truncation, every byte flipped, random streams; a **test-only CCA encoder** ([tests/support/cca_enc.h](../tests/support/cca_enc.h)) builds exact boundary streams (offset equal to the bytes so far, lengths at the caps, the repeat-offset code) |
| `wz4` | **the real document against the original's loader**: the suite writes the dump of the document from `wz4.h` and compares it line by line with `oracle_doc.txt` (options, 16 pages, 883 ops with class, position, words after the defaults, strings, links, wired inputs, 16 default ops, 51 stores, the class table, the types, the conversions); the reachability numbers (395 ops, 336 without Load/Store/Nop, 43 classes), the layout drift (83 ops with fewer words and 18 with fewer strings than their class has now), and damaged input: truncation at 1,100 lengths, 3,000 mutations, an allocation failing at each of many points |
| `wz4_synthetic` | the rules the one real document cannot show, on documents built by [tests/support/wz4_writer.h](../tests/support/wz4_writer.h): the wiring rules (overlap, order, hide, bypass), store naming, duplicates, links, default ops, tails and cuts, unknown classes, UTF-16, every document and operator version, and every allocation of a small document failing in turn |
| `gfxmath` | the numeric foundation: 4,527 correctly rounded references for sin, cos, tan, exp, log, atan, atan2 and pow (within 1 ulp, 84 to 98 % exact, and the float wrappers equal the float rounding of the reference); what the original prints for its random generators (`sRandom`, `sRandomMT`, `sRandomKISS`), `sChecksumMurMur`, the Perlin tables and values and the spline weights, **bit for bit**; signed zeros, infinities and NaN |
| `script` | the script language against **the original's engine**: every script of the document (105 ops, 2,100 runs: identical to the bit), 333 hand-written and 702 generated scripts, each with three valuations (results and error status compared with the original), scripts that make the original call `sFatal` must give an error here, and hostile input (token soup, mutated scripts, limits, endless loops) |
| `bitmap` | the procedural bitmaps and textures against **the original's code**: every bitmap and texture operator the document reaches (10 bitmaps, 14 textures, 8 imports, 4 conversions) with the hash of every pixel and mip level; 1,593 synthetic steps (all Perlin and Cell modes, odd sizes, non-finite floats, every Rotate border mode, MakeTexture and MakeTexture2 in every supported format); damaged `.wz4tex` files |
| `mesh` | meshes and BSP against **the original's code**: the 65 mesh and BSP operators of the document (vertex and face hashes, faces per cluster; the 3.2 million faces of the 21 meshes the document keeps), 2,192 synthetic steps run by the original's generated operator code, damaged input and allocation failures |
| `mesh_limits` | `bsp.h` built with a depth limit of 4: a cube is refused with `BSP_ERR_LIMIT` and leaves no node behind (the real limit, 4096, cannot be reached with a test mesh) |
| `frames` | the render graph against **the original's render nodes**: the oracle ran the nodes of the production for the 394 times of `frame_times.txt` with recording hooks instead of drawing, and the suite compares 5,839 lines (script order and parameters, cameras and their matrices, the 16 light environments, model matrices, which clusters the frustum keeps, 2D layers, effects); the maths properties, and graphs of its own for collapse, sort, conversions, limits, clips and camera modes |
| `matgen` | the shaders against **the original's `ShaderCreator`**: the HLSL of the 41 shader variants of the production's 1,115 passes and of 1,512 grid shaders, character by character (as hashes), with the parameter, bind, input and texture lists and the vertex format; the GLSL is the HLSL after a text normaliser and is self-contained; the original's `%f` printer on 10,080 values; the light environment; 31,118 parameter combinations the production does not use; allocation failures |
| `draw` | the drawer's plan (no GL) against the oracle: 394 frames, 1,115 passes, 1,276 clusters, **the constants of every draw**, **every quad of every post effect** (7,207 lines for 829 effects: target, material, permutation, textures, constants), the blend, cull and depth state of every material, the Z/normal rules and the mirror variant |
| `fx` | the post effects without OpenGL: half-float conversion, the blur kernels against independent references, the passes of bloom, SSAO and depth of field, the Z/normal target by quality, the ping-pong, the render target pool, the text of all 70 fragment shaders |
| `glr` | version strings of Mesa, NVIDIA and WebGL; the capability probe against a **mock driver** (formats, extensions with and without the `GL_` prefix, bindings restored, no object leaked); each requirement failing on its own; scissor and readback flips |
| `audio` | `ogg.h` against an independent decoder (`ogg_reference.txt`: ffmpeg's): all 9,524,207 frames, the energy and peak of every second of both channels (worst relative energy error 5e-8); sample-accurate seeks equal the decode in sequence; `paudio`; **`pclock` against a simulated device for 216 s** with frame jitter, hiccups and three buffer sizes: never backwards, never ahead of what is audible; pause and seek; the original's time conversion; damaged files |
| `load` | `player_load.h`: a sliced load (budgets of 0, 1, 5 and 40 ms) makes exactly what the one-shot load makes (counts, a hash of every kept mesh, the graph, the song); the stages come in order and the bar never goes back; failures name their stage, stick and free cleanly; abandoning a load in any stage leaks nothing; `mop_drop_geometry` frees more than 300 MB, and the render graph then produces the same controls, draws, clusters and effects as before |
| `player_cli_basic` | `--version`, `--help`, `--licenses`, exit codes 0, 1 and 2, and six damaged packages (text file, truncated, cut, wrong magic, empty directory, garbage document), **without a display**: the data is validated before SDL starts |
| `player_cli_gl` | the real driver, headless (SDL offscreen video driver, dummy audio, else the machine's own): `--gl-info`, `--smoke` in five geometries, a screenshot read back and checked pixel by pixel, a live loop, the picture at 27 s, all 756 programs of the shader grid and the 70 programs of the post effects linked (`--compile-all`), **the post effects on random input against the original's HLSL evaluated in software** (`--fx-selftest`: every material and permutation, at most one level of error on an 8-bit target), `--seek-check` (a time gives the same picture in any order), `--sweep 1` (after the warm-up the whole demo draws without making a program, a geometry or a texture), `--self-check` (pause, resume and `J` through real key events; the clock never backwards, never ahead of the wall), `--scale`, `--bench`, and a run that frees the meshes and loses none it needs (`--lose-meshes` must fail and say so); skipped only when no OpenGL ES 3 or 3.3 context can be made |

## Repository checks

CTest also runs checks that are not suites:

| Test | Checks |
|---|---|
| `headers_no_mutable_statics` | no mutable global state in `include/cube` |
| `no_libm_imports` | the test program, which holds the same library code as the player, imports no transcendental function from libm (needs `nm`, ELF platforms) |
| `assets_manifest` | `assets/MANIFEST.sha256`: the shipped data is exactly the released data |
| `licenses` | the original BSD text is in `LICENSE`, the CC-BY-SA notice in the data licence, the fdlibm notice is present, and all of them are embedded in the player |
| `class_tables` | `tools/gen_classes.py --check`: the generated `core/wz4/*.inc` are what the generator makes of the committed fixtures (needs Python 3) |
| `document_facts` | `tools/check_fixtures.py`: the Python reading of the package (pak, document, reachability) gives the facts saved in `tests/data` (needs Python 3) |
| `wz4_inventory`, `wz4_inventory_usage`, `wz4_inventory_missing` | the inventory tool on the shipped package (883 ops, 51 stores, 395 reachable, drift 83 + 18), its usage text and its exit code on a missing file |
| `glsl_validator` | `tools/check_glsl.sh`: the GLSL of every shader the `matgen` suite makes and of every permutation of the post effects goes through the Khronos `glslangValidator`, outside the process that wrote it (skipped without glslang) |
| `reference_ssim` | `tools/compare_reference.py`: the port's pictures at the 13 stills of `tests/data/reference` (the original, recorded under Wine): SSIM of the luminance at least 0.75 for every still (0.78 at 30 s and 0.62 at 36 s, see [REFERENCE.md](REFERENCE.md)) and 0.85 on average; with both pictures blurred at least 0.82 each and 0.94 on average. Needs numpy, scipy and Pillow and an OpenGL context, else skipped |
| `web_smoke`, `web_play` | (the `web` preset) headless Chrome with software WebGL 2: the player runs `--smoke`, opens the embedded package, draws the effects of its demo frames without a GL error, passes the same effect self-checks (`?fxtest=1`) and has the 16:9 letterbox; the live run loads behind the progress bar, plays the sound after a real click and checks the clock against the sound and the wall, and the memory. Both skip without node or Chrome |

## Presets and configurations

`release`, `debug`, `asan` (clang with AddressSanitizer and UndefinedBehaviorSanitizer; the runner suppresses the one-time allocations of Mesa and SDL in leak reports), `native-march` (`-march=native`: proves that FMA contraction stays off, because `-ffp-contract=off` travels with `cube::headers`) and
`web` (Emscripten, then `ctest --preset web`). [tools/check_all.sh](../tools/check_all.sh) builds and tests all five in turn (about 20 minutes), or the ones named on its command line.

## Regenerating the fixtures

The fixtures are committed, so none of this is needed to run the tests. It is needed to change what the tests expect, or to check that they come from the original:

* the oracle needs a checkout of <https://github.com/farbrausch/fr_public>, g++, python3, `patch` and `as`; see [REFERENCE.md](REFERENCE.md);
* each `tests/data/oracle_*.txt` starts with the command that regenerates it; the generators of the synthetic cases (`tools/gen_*.py`) take a `--seed` and write the case files;
* `gen_math_vectors.py` needs mpmath, `gen_ogg_reference.py` needs ffmpeg;
* `tools/gen_classes.py` rewrites the class tables after the fixtures change, and `class_tables` then passes.
