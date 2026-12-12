cmake_minimum_required(VERSION 3.25)

project(cube
  VERSION 1.0.0
  DESCRIPTION "fr-062: the cube (Farbrausch) - native player: C99, SDL3 and OpenGL ES 3, also built for WebAssembly"
  LANGUAGES C)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(GNUInstallDirs)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
if(EMSCRIPTEN)
  set(CMAKE_C_EXTENSIONS ON) # EM_ASM, and SDL3's own use of it, do not compile in -std=c99
endif()
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ---- options -----------------------------------------------------------------------------------------------------------------
set(_is_root OFF)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(_is_root ON)
endif()
# the tools and the tests are native programs; the browser build is the player only
set(_native_default ${_is_root})
if(EMSCRIPTEN)
  set(_native_default OFF)
endif()

option(CUBE_BUILD_PLAYER "Build the SDL3 player (cube)" ON)
option(CUBE_BUILD_TESTS "Build the test runner (cube_tests) and register it with CTest" ${_native_default})
option(CUBE_FETCH_SDL3 "Fetch and build SDL3 when no installed SDL3 >= 3.2 is found" ON)
set(CUBE_SDL3_TAG "release-3.4.8" CACHE STRING "SDL3 tag used when it is fetched")
set(CUBE_WEB_MAX_MEMORY "1GB" CACHE STRING "Emscripten builds: the largest the WebAssembly memory may grow to (the production peaks at 0.5 GB: a regression past 1 GB fails loudly)")
option(CUBE_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

include(CubeCompile)

# CTest is on for the native build (the suites) and for the browser build (the browser smoke test)
enable_testing()

# ---- libraries -----------------------------------------------------------------------------------------------------------------
# The libraries are single headers in the style of stb: define <NAME>_IMPLEMENTATION in exactly one translation unit
# (see doc/ARCHITECTURE.md). They only carry usage requirements. Bit-exact results need strict binary32 arithmetic, so
# every consumer is compiled without floating-point contraction.
add_library(cube_headers INTERFACE)
add_library(cube::headers ALIAS cube_headers)
target_include_directories(cube_headers INTERFACE
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_features(cube_headers INTERFACE c_std_99)
if(MSVC)
  target_compile_options(cube_headers INTERFACE /fp:precise)
else()
  target_compile_options(cube_headers INTERFACE -ffp-contract=off)
  target_link_libraries(cube_headers INTERFACE m)
endif()

# ---- licenses ----------------------------------------------------------------------------------------------------------------
include(EmbedLicenses)
# The notices of everything the player is built from, embedded in the executable (cube --licenses). The header is generated into the
# build tree; the player and its tests include it.
set(_licenses ${PROJECT_SOURCE_DIR}/third_party/licenses)
cube_embed_licenses(${PROJECT_BINARY_DIR}/generated/licenses_data.h
  "Altona / werkkzeug4 (Farbrausch fr_public), 2-clause BSD license" ${_licenses}/altona-wz4-LICENSE.txt
  "Production data and music, Creative Commons Attribution-ShareAlike 3.0" ${PROJECT_SOURCE_DIR}/assets/ATTRIBUTION.md
  "SDL3, zlib license" ${_licenses}/SDL3-NOTICE.txt
  "fdlibm (Sun Microsystems), permission notice" ${_licenses}/fdlibm-LICENSE.txt
  "Ogg Vorbis decoder (stb_vorbis v1.22 by Sean Barrett, patched), MIT or public domain" ${_licenses}/stb-LICENSE.txt)

# ---- player --------------------------------------------------------------------------------------------------------------------
set(CUBE_PLAYER_AVAILABLE OFF)
if(CUBE_BUILD_PLAYER)
  include(CubePlayer)
endif()

# ---- tools ---------------------------------------------------------------------------------------------------------------------
include(CubeTools)

# ---- tests ---------------------------------------------------------------------------------------------------------------------
if(CUBE_BUILD_TESTS)
  include(CubeTests)
endif()

# ---- formatting ----------------------------------------------------------------------------------------------------------------
# `cmake --build <dir> --target format` applies .clang-format; `format-check` fails when a file does not conform. The vendored
# third_party/ is left alone.
find_program(CUBE_CLANG_FORMAT clang-format)
if(CUBE_CLANG_FORMAT AND _is_root)
  file(GLOB_RECURSE _formatted CONFIGURE_DEPENDS
    include/*.h include/*.inc src/*.c src/*.h tests/*.c tests/*.h tools/*.c tools/*.cpp tools/*.inc)
  add_custom_target(format COMMAND ${CUBE_CLANG_FORMAT} -i ${_formatted}
    WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} COMMENT "Formatting the sources" VERBATIM)
  add_custom_target(format-check COMMAND ${CUBE_CLANG_FORMAT} --dry-run -Werror ${_formatted}
    WORKING_DIRECTORY ${PROJECT_SOURCE_DIR} COMMENT "Checking the formatting of the sources" VERBATIM)
endif()

# ---- install -------------------------------------------------------------------------------------------------------------------
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} FILES_MATCHING PATTERN "*.h" PATTERN "*.inc")
