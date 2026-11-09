
add_executable(strobe-core-flow-meta-sandbox 
  ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
)

target_link_libraries(strobe-core-flow-meta-sandbox
  PRIVATE strobe-core-flow-meta
)
