# Command-line tools that use the libraries but no SDL and no GL (not built for the browser). Included from the top-level CMakeLists.txt.
if(NOT EMSCRIPTEN)
  add_executable(wz4_inventory src/tools/wz4_inventory.c)
  target_link_libraries(wz4_inventory PRIVATE cube::headers)
  cube_configure_target(wz4_inventory)
  set_target_properties(wz4_inventory PROPERTIES FOLDER tools)
endif()
