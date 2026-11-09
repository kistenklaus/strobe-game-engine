
add_library(strobe-core-flow-meta
  src/strobe/core/flow/meta/database.cpp
)

target_include_directories(strobe-core-flow-meta
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(strobe-core-flow-meta
  PUBLIC strobe-core
)

add_library(strobe::flowlang ALIAS strobe-core-flow-meta)


add_subdirectory(sandbox)
