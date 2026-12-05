

add_library(strobe-flowlog-lang EXCLUDE_FROM_ALL
  ${CMAKE_CURRENT_SOURCE_DIR}/src/strobe/flowlog/intr/intr.cpp
)

target_include_directories(strobe-flowlog-lang
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(strobe-flowlog-lang
  PUBLIC strobe-flowlog-meta
  PUBLIC strobe-core-type-traits
  PUBLIC strobe-core-graph2
  PUBLIC strobe-core-sync
  PUBLIC strobe::rhi
  PUBLIC strobe::tracy
)

strobe_link_jit(strobe-flowlog-lang PUBLIC)

add_subdirectory(sandbox)
