# The test runner (tests/test_main.c + tests/suites/*.c) and its registration with CTest. Included from the top-level
# CMakeLists.txt when CUBE_BUILD_TESTS is ON.
#
#   ./cube_tests            runs every suite, a few at a time, and prints one line per suite
#   ctest                   the same suites, one CTest test each (tests/suites.def is the single list)
#   cmake --build . --target check

set(CUBE_TEST_DIR ${PROJECT_SOURCE_DIR}/tests)
set(CUBE_TEST_WORK_DIR ${PROJECT_BINARY_DIR}/tests/work)
file(MAKE_DIRECTORY ${CUBE_TEST_WORK_DIR})

file(GLOB _suite_sources CONFIGURE_DEPENDS ${CUBE_TEST_DIR}/suites/*.c)

add_executable(cube_tests ${CUBE_TEST_DIR}/test_main.c ${_suite_sources})
target_include_directories(cube_tests PRIVATE ${CUBE_TEST_DIR} ${PROJECT_BINARY_DIR}/generated)
target_link_libraries(cube_tests PRIVATE cube::headers)
cube_configure_target(cube_tests)
set_target_properties(cube_tests PROPERTIES FOLDER tests)

# Every suite gets its own copy of the libraries (static functions), so that white-box suites can use the internals and no two
# suites share state. The linkage suite undefines these to test the shared layout.
target_compile_definitions(cube_tests PRIVATE
  CUBE_ASSETS_DIR="${PROJECT_SOURCE_DIR}/assets"
  CUBE_TEST_DATA_DIR="${CUBE_TEST_DIR}/data"
  CUBE_TEST_WORK_DIR="${CUBE_TEST_WORK_DIR}"
  CCA_STATIC GFXMATH_STATIC SCRIPT_STATIC BITMAP_STATIC BITMAP_OPS_STATIC GEOM_STATIC MESH_STATIC BSP_STATIC MESH_OPS_STATIC FRAME_STATIC MATGEN_STATIC FX_STATIC DRAW_STATIC WZ4_STATIC PAK_STATIC GLR_STATIC PLAYER_ARGS_STATIC PLAYER_VIEW_STATIC PLAYER_CREDITS_STATIC PLAYER_LOAD_STATIC)
if(NOT MSVC)
  # a suite includes only what it needs of the libraries, so some static functions are unused in it
  target_compile_options(cube_tests PRIVATE -Wno-unused-function)
  target_compile_definitions(cube_tests PRIVATE _POSIX_C_SOURCE=200809L)
endif()
if(CUBE_PLAYER_AVAILABLE)
  target_compile_definitions(cube_tests PRIVATE CUBE_PLAYER_EXE="$<TARGET_FILE:cube>")
  add_dependencies(cube_tests cube)
endif()

add_custom_target(check COMMAND cube_tests DEPENDS cube_tests USES_TERMINAL COMMENT "Running every test suite")

# ---- CTest: one test per entry of suites.def ---------------------------------------------------------------------------------------
file(STRINGS ${CUBE_TEST_DIR}/suites.def _suite_lines REGEX "^SUITE\\(")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CUBE_TEST_DIR}/suites.def)
set(_timeout_scale 1)
if(CUBE_SANITIZE)
  set(_timeout_scale 4)
endif()
foreach(_line IN LISTS _suite_lines)
  if(NOT _line MATCHES "^SUITE\\(\"([a-z0-9_]+)\", *[a-z0-9_]+, *([0-9]+), *([A-Z_0-9]+)")
    message(FATAL_ERROR "tests/suites.def: cannot read the entry: ${_line}")
  endif()
  set(_name ${CMAKE_MATCH_1})
  set(_limit ${CMAKE_MATCH_2})
  set(_flags ${CMAKE_MATCH_3})
  math(EXPR _limit "${_limit} * ${_timeout_scale} + 60")
  add_test(NAME ${_name} COMMAND cube_tests ${_name})
  set(_labels unit)
  if(_name MATCHES "^player_cli")
    set(_labels player)
  endif()
  set_tests_properties(${_name} PROPERTIES
    TIMEOUT ${_limit} LABELS "${_labels}" SKIP_RETURN_CODE 77
    ENVIRONMENT "CUBE_TEST_TIMEOUT_SCALE=${_timeout_scale}")
  if(_flags MATCHES "SUITE_SERIAL")
    set_tests_properties(${_name} PROPERTIES RUN_SERIAL TRUE)
  endif()
endforeach()

# ---- static checks on the sources and the data ---------------------------------------------------------------------------------------
# no mutable global state in the headers (the libraries are reentrant: every instance owns its state)
file(GLOB_RECURSE _library_headers CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/include/cube/*.h ${PROJECT_SOURCE_DIR}/include/cube/*.inc)
list(JOIN _library_headers "|" _library_headers_arg)
add_test(NAME headers_no_mutable_statics
  COMMAND ${CMAKE_COMMAND} "-DHEADERS=${_library_headers_arg}" -P ${PROJECT_SOURCE_DIR}/cmake/scripts/check_no_mutable_statics.cmake)
set_tests_properties(headers_no_mutable_statics PROPERTIES LABELS unit)

# the shipped data is exactly the released data
add_test(NAME assets_manifest
  COMMAND ${CMAKE_COMMAND} -DASSETS_DIR=${PROJECT_SOURCE_DIR}/assets -P ${PROJECT_SOURCE_DIR}/cmake/scripts/check_assets.cmake)
set_tests_properties(assets_manifest PROPERTIES LABELS unit)

# the licenses of the original code and data are present and embedded in the player
add_test(NAME licenses
  COMMAND ${CMAKE_COMMAND} -DROOT=${PROJECT_SOURCE_DIR} -DHEADER=${PROJECT_BINARY_DIR}/generated/licenses_data.h
          -P ${PROJECT_SOURCE_DIR}/cmake/scripts/check_licenses.cmake)
set_tests_properties(licenses PROPERTIES LABELS unit)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  # the port's pictures against the stills of the original (SSIM, tools/compare_reference.py; skipped without numpy/scipy/Pillow or a GL context)
  if(TARGET cube)
    add_test(NAME reference_ssim COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/compare_reference.py
             --player $<TARGET_FILE:cube> --out ${CUBE_TEST_WORK_DIR}/compare)
    set_tests_properties(reference_ssim PROPERTIES LABELS player TIMEOUT 600 SKIP_RETURN_CODE 77)
  endif()
  # an independent Python reading of the shipped package gives the saved facts (document, reachable classes, package contents)
  add_test(NAME document_facts
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/check_fixtures.py ${PROJECT_SOURCE_DIR} ${CUBE_TEST_WORK_DIR})
  set_tests_properties(document_facts PROPERTIES LABELS unit)
  # the inventory tool on the shipped package: its report is the loader's numbers
  if(TARGET wz4_inventory)
    add_test(NAME wz4_inventory COMMAND wz4_inventory ${PROJECT_SOURCE_DIR}/assets/fr-062.pak)
    set_tests_properties(wz4_inventory PROPERTIES LABELS unit PASS_REGULAR_EXPRESSION
      "ops: 883 on 16 pages, 16 default ops, 51 stores \\(0 bad names, 0 duplicates\\), 0 unknown classes.*reachable from \"root\": 395 ops.*layout drift among the reachable ops: 83 with fewer words, 18 with fewer strings")
    add_test(NAME wz4_inventory_usage COMMAND wz4_inventory)
    set_tests_properties(wz4_inventory_usage PROPERTIES LABELS unit PASS_REGULAR_EXPRESSION "usage: wz4_inventory")
    add_test(NAME wz4_inventory_missing COMMAND wz4_inventory /nonexistent.pak)
    set_tests_properties(wz4_inventory_missing PROPERTIES LABELS unit WILL_FAIL TRUE)
  endif()

  # the generated class tables are what the generator makes of the committed fixtures
  add_test(NAME class_tables COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/gen_classes.py --check)
  set_tests_properties(class_tables PROPERTIES LABELS unit ENVIRONMENT PYTHONDONTWRITEBYTECODE=1)
endif()

# the test executable must not import libm's transcendental functions: the port does its own math (gfxmath)
find_program(CUBE_NM nm)
if(CUBE_NM AND NOT WIN32 AND NOT APPLE)
  add_test(NAME no_libm_imports
    COMMAND ${CMAKE_COMMAND} -DNM=${CUBE_NM} -DEXE=$<TARGET_FILE:cube_tests> -P ${PROJECT_SOURCE_DIR}/cmake/scripts/check_no_libm.cmake)
  set_tests_properties(no_libm_imports PROPERTIES LABELS unit)
endif()

# the GLSL of every shader the matgen suite makes, validated by the Khronos compiler outside the process that wrote it (skipped when it is not installed)
find_program(CUBE_GLSLANG glslangValidator)
if(CUBE_GLSLANG AND NOT WIN32)
  add_test(NAME glsl_validator COMMAND ${PROJECT_SOURCE_DIR}/tools/check_glsl.sh $<TARGET_FILE:cube_tests>)
  set_tests_properties(glsl_validator PROPERTIES LABELS unit TIMEOUT 600 SKIP_RETURN_CODE 77 ENVIRONMENT GLSLANG=${CUBE_GLSLANG})
endif()
