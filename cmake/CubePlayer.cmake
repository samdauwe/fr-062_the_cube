# The cube executable. Included from the top-level CMakeLists.txt when CUBE_BUILD_PLAYER is ON.

include(CubeSDL3)

cube_find_sdl3(_have_sdl3)
if(NOT _have_sdl3)
  return()
endif()
set(CUBE_PLAYER_AVAILABLE ON)

add_executable(cube src/player/main.c)
target_include_directories(cube PRIVATE ${PROJECT_BINARY_DIR}/generated)
target_link_libraries(cube PRIVATE cube::headers SDL3::SDL3)
cube_configure_target(cube)

if(EMSCRIPTEN)
  include(CubeWeb)
  cube_configure_web(cube)
  return()
endif()

# the data the player looks for next to the executable
add_custom_command(TARGET cube POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:cube>/assets
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PROJECT_SOURCE_DIR}/assets/fr-062.pak $<TARGET_FILE_DIR:cube>/assets)

include(GNUInstallDirs)
install(TARGETS cube RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES ${PROJECT_SOURCE_DIR}/assets/fr-062.pak DESTINATION ${CMAKE_INSTALL_DATADIR}/cube)
