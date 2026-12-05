
add_executable(strobe-core-graph2-sandbox  EXCLUDE_FROM_ALL
  ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
)

target_link_libraries(strobe-core-graph2-sandbox 
  PRIVATE strobe-core-graph2
)
