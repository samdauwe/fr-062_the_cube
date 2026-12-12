# The browser build of the player (Emscripten): WebAssembly, WebGL 2 and the single page in web/index.html.
#
#   cube_configure_web(<target>)
#
# <build>/dist receives everything a static host serves: index.html, index.js, index.wasm. The data package of the production is linked into
# the module, so the page makes three requests and nothing else. There are no pthreads: a page can only share memory between threads with
# COOP/COEP headers and static hosting (GitHub Pages) does not send them, so the production loads in time slices on the main thread.
# The page offers "render at window size" (the native resolution option); it passes the same --native-resolution as the native player.

function(cube_configure_web target)
  set(dist ${PROJECT_BINARY_DIR}/dist)
  set(data ${PROJECT_SOURCE_DIR}/assets/fr-062.pak)
  set_target_properties(${target} PROPERTIES OUTPUT_NAME index SUFFIX ".js" RUNTIME_OUTPUT_DIRECTORY ${dist})

  target_link_options(${target} PRIVATE
    -sMODULARIZE=1 -sEXPORT_NAME=createCube
    -sENVIRONMENT=web
    -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2
    -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=256MB -sMAXIMUM_MEMORY=${CUBE_WEB_MAX_MEMORY} -sSTACK_SIZE=1MB
    $<$<CONFIG:Debug>:-sASSERTIONS=1>)
  foreach(file IN LISTS data)
    get_filename_component(name ${file} NAME)
    target_link_options(${target} PRIVATE "SHELL:--embed-file ${file}@/assets/${name}")
  endforeach()
  set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS ${data} ${PROJECT_SOURCE_DIR}/web/index.html) # the page is copied after the link: a changed page must link again

  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PROJECT_SOURCE_DIR}/web/index.html ${dist}/index.html)

  # the browser smoke test: headless Chrome loads dist/index.html, starts the player and waits for its report
  find_program(CUBE_NODE node)
  find_program(CUBE_CHROME NAMES google-chrome google-chrome-stable chromium chromium-browser chrome)
  if(CUBE_NODE AND CUBE_CHROME)
    add_test(NAME web_smoke COMMAND ${CUBE_NODE} ${PROJECT_SOURCE_DIR}/tools/web_smoke.mjs ${dist} ${CUBE_CHROME})
    set_tests_properties(web_smoke PROPERTIES TIMEOUT 180 LABELS web SKIP_RETURN_CODE 77)
    # the live run: loading in slices behind a progress bar, the sound (Chrome's autoplay policy, a real click), the clock against the sound and the wall
    add_test(NAME web_play COMMAND ${CUBE_NODE} ${PROJECT_SOURCE_DIR}/tools/web_play.mjs ${dist} ${CUBE_CHROME})
    set_tests_properties(web_play PROPERTIES TIMEOUT 400 LABELS web SKIP_RETURN_CODE 77 RUN_SERIAL TRUE)
  else()
    message(STATUS "cube: node or Chrome not found: the web_smoke test is not registered")
  endif()
endfunction()
