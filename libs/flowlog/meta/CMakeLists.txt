
add_library(strobe-flowlog-meta INTERFACE)

target_include_directories(strobe-flowlog-meta
  INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include
  # PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(strobe-flowlog-meta
  INTERFACE strobe-core-memory
  INTERFACE strobe-core-containers
  INTERFACE strobe-core-logic
  INTERFACE strobe-core-type-traits
)

add_subdirectory(sandbox)
