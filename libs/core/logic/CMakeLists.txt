
add_library(strobe-core-logic
  src/strobe/core/logic/logic.cpp
)

target_include_directories(strobe-core-logic
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(strobe-core-logic
  PUBLIC strobe-core-containers
  PUBLIC strobe-core-memory
)

add_library(strobe::logic ALIAS strobe-core-logic)

add_subdirectory(test)
add_subdirectory(bench)
add_subdirectory(sandbox)
