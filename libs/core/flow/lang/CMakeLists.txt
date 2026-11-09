
add_library(strobe-core-flow-lang
  src/strobe/core/flow/flow.cpp
)

target_include_directories(strobe-core-flow-lang
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(strobe-core-flow-lang 
  PUBLIC strobe-core
)

add_library(strobe::flowlang ALIAS strobe-core-flow-lang)


add_subdirectory(sandbox)
