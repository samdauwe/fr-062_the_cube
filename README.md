# the cube (native)

A native player for **fr-062: the cube**, the demo by Farbrausch (The Ultimate Meeting 2009), written in C99 on top of SDL3 and
OpenGL ES 3. It loads the original data package, evaluates the werkkzeug4 project inside it (textures, meshes, animation scripts,
materials and post effects), and plays it with its soundtrack, with intermediate results that are bit-identical to the original code
where that can be checked. The same code runs in the browser as WebAssembly with WebGL 2.

Original credits: **chaos** (code, the idea, most of the scenes), **paniq** (music, "sopho"), **fiver2** (made everything a lot prettier),
**ryg** (code), **kb** (code, the text overlays).

## Build and run

Requirements: a C99 compiler (GCC or Clang), CMake 3.25 or newer, Ninja (the presets use it), and either an installed SDL3
(3.2 or newer) or a network connection and git: without an installed SDL3 the pinned release (`CUBE_SDL3_TAG`) is fetched and built
as a static library. Linux needs the usual SDL3 build dependencies (X11 and/or Wayland, ALSA, Mesa/EGL development files).
The player asks for an OpenGL ES 3.0 context and falls back to OpenGL 3.3 core.

```sh
cmake --preset release            # build/release
cmake --build --preset release
./build/release/cube              # plays the demo; Esc quits
```

The executable looks for `fr-062.pak` in `assets/` next to itself (the build copies it there), then in `./assets`; `--pak PATH` names it
explicitly. The demo runs 3 minutes 36 seconds. Loading takes about a second, followed by a short warm-up in which the demo is drawn once
at every part so that nothing stalls later.

| Key | Action |
|---|---|
| Space | pause |
| J | jump one second ahead |
| F | fullscreen |
| Esc | quit (also while loading) |

Useful options: `--resolution 1280x720` (the default, as in the original), `--window-size WxH` (a window of another size; the picture is
scaled to it), `--native-resolution` (render at the size of the window instead), `--fullscreen`, `--no-vsync`, `--loop`, `--no-audio`
(the demo then runs on the wall clock), `--licenses`. The picture always has the 16:9 aspect of the production and is fitted into the window as the
original player does it. The options for tests and measurements (`--smoke`, `--time`, `--picture`, `--times`, `--seek-check`, `--sweep`,
`--bench`, `--scale`, `--no-fx`, `--self-check`, ...) are listed by `--help` and described at the top of [src/player/main.c](src/player/main.c).

## WebAssembly

The same player runs in the browser (WebGL 2, Web Audio) as one page, `index.html`, plus `index.js` and `index.wasm` (about 6.8 MB:
the 5.5 MB data package is inside). Requirements: [Emscripten](https://emscripten.org/docs/getting_started/downloads.html)
7.0.0 or newer, CMake 3.25+ and Ninja. SDL3 is fetched as for the native build.

```sh
git clone https://github.com/emscripten-core/emsdk.git ~/emsdk
~/emsdk/emsdk install 7.0.0 && ~/emsdk/emsdk activate 7.0.0
source ~/emsdk/emsdk_env.sh                 # sets EMSDK and puts emcc on PATH

cmake --preset web                          # build/web
cmake --build --preset web
python3 -m http.server -d build/web/dist    # then open http://localhost:8000
```

The page asks for a click (browsers only start audio after one) and offers the resolution and *Render at window size*, the page's form of
`--native-resolution`. The keys are the native ones. A browser without WebGL 2 gets a message on the page.

Browsers have no worker thread for a static page (it needs COOP/COEP headers), so the player loads in slices of about 10 ms between two
pictures of the loading bar. The WebAssembly memory may grow to 1 GB (`CUBE_WEB_MAX_MEMORY`); the demo needs about 0.5 GB while it generates
its meshes.

### GitHub Pages

[.github/workflows/pages.yml](.github/workflows/pages.yml) builds the web player with a pinned Emscripten on pushes to `main`, on pull
requests and on manual runs, and deploys it everywhere except on pull requests. Once per repository: *Settings > Pages > Build and
deployment > Source: GitHub Actions*. The site is then at `https://<user>.github.io/<repository>/`. The build fails when `index.wasm`
outgrows 8 MiB (`WASM_BUDGET_BYTES`).

## Tests

```sh
cmake --build --preset release --target check     # or: ./build/release/cube_tests
ctest --preset release -j8                        # the same suites, one CTest test each
```

`cube_tests` is a single program that needs no arguments. It runs every suite of [tests/suites](tests/suites) in a process of
its own, a few at a time (on Windows one after the other in the runner's process), and prints one line per suite; the output of a suite
is shown when it fails. The player itself is started headless (SDL offscreen video driver, dummy audio) by a few of the suites and they
skip when the machine has no OpenGL ES context. [doc/TESTING.md](doc/TESTING.md) describes the suites, the fixtures made by the original code, the
repository checks and the sanitizer and `-march=native` presets.

## Style

The code is C99, formatted by [.clang-format](.clang-format) (the targets exist when `clang-format` is installed):
`cmake --build build/release --target format` applies it and `--target format-check` verifies it. The vendored `third_party/stb` is excluded,
and so are the tables that `tools/gen_classes.py` generates.

## Layout

| Path | Contents |
|---|---|
| [include/cube/core](include/cube/core) | the portable libraries, no platform code: `pak.h` and `cca.h` (the data package), `wz4.h` (the werkkzeug4 document), `gfxmath.h` and `script.h` (math and the animation scripts), `bitmap.h`, `mesh.h`, `bsp.h` and the operator layers on top of them, `frame.h` (the render graph), `matgen.h` (the material system) |
| [include/cube/render](include/cube/render) | `glr.h` (OpenGL ES 3 / GL 3.3 function table and capability probe), `draw.h` (the drawer), `fx.h` (the post effects); no window, no loader |
| [include/cube/audio](include/cube/audio) | `ogg.h`: the soundtrack, decoded on demand |
| [include/cube/player](include/cube/player) | `player_*.h`: the SDL-free parts of the player (clock, loading in slices, window policy, command line, credits) |
| [src/player](src/player) | `main.c`: the SDL3 application (native and Emscripten) |
| [src/tools](src/tools) | `wz4_inventory`: what a package contains and which parts the demo reaches |
| [web](web) | `index.html`: the page of the WebAssembly build |
| [tools](tools) | scripts that make the fixtures and check the build: `tools/oracle` (the original code as a headless program), generators, `check_all.sh`, the browser tests |
| [tests](tests) | the test runner, its suites, the fixtures (`tests/data`) and the stills of the original (`tests/data/reference`) |
| [cmake](cmake) | the build modules and scripts used by `CMakeLists.txt` |
| [assets](assets), [third_party](third_party) | the production data, and the third-party code and licences |
| [doc](doc) | architecture, reference and testing |

The libraries are single headers in the style of stb: define `PAK_IMPLEMENTATION`, `WZ4_IMPLEMENTATION`, `GLR_IMPLEMENTATION`, ... in exactly
one source file before including the header. [doc/ARCHITECTURE.md](doc/ARCHITECTURE.md) explains the design and
[doc/REFERENCE.md](doc/REFERENCE.md) what each part corresponds to in the original.

## Build options

| Option | Default | Meaning |
|---|---|---|
| `CUBE_BUILD_PLAYER` | ON | build the SDL3 player |
| `CUBE_BUILD_TESTS` | ON (top level, not Emscripten) | build `cube_tests` and register it with CTest |
| `CUBE_FETCH_SDL3` | ON | fetch SDL3 (`CUBE_SDL3_TAG`, default `release-3.4.8`) when no installed SDL3 >= 3.2 is found; with OFF the player is skipped in that case |
| `CUBE_WEB_MAX_MEMORY` | 1GB | Emscripten only: the largest the WebAssembly memory may grow to |
| `CUBE_SANITIZE` | OFF | AddressSanitizer and UndefinedBehaviorSanitizer |

## Determinism

The generated textures, meshes and shaders must match the original bit for bit, so the code relies on strict IEEE-754 binary32
arithmetic: no `-ffast-math`, no fused multiply-add contraction (`-ffp-contract=off`, set through `cube::headers`), and the
transcendental functions are implemented in the headers (fdlibm) instead of taken from the C library. A test checks that the test program,
which contains the same library code as the player, imports none of them from libm (ELF platforms with `nm`), and the `native-march`
preset builds with `-march=native` to prove that contraction stays off.

## Licences

The code in this repository is derived from the released Altona and werkkzeug4 sources (2-clause BSD, see [LICENSE](LICENSE)); it
contains the fdlibm math (Sun permission notice) and, in `third_party/stb`, stb_vorbis (MIT or public domain); the player links SDL3 (zlib).
The production data (`assets/`) and the stills in `tests/data/reference` are released under CC BY-SA 3.0. The notices are in
[third_party/licenses](third_party/licenses) and [assets/ATTRIBUTION.md](assets/ATTRIBUTION.md), and `cube --licenses` prints them.
