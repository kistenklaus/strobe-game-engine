add_library(strobe-core-graph2 INTERFACE)

target_include_directories(strobe-core-graph2
  INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(strobe-core-graph2
  INTERFACE strobe-core-memory
  INTERFACE strobe-core-containers
)

target_link_fmt(strobe-core-graph2 INTERFACE)

add_library(strobe::core-graph2 ALIAS strobe-core-graph2)


add_subdirectory(sandbox)
