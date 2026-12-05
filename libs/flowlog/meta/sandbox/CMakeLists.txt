

add_executable(strobe-flowlog-meta-sandbox EXCLUDE_FROM_ALL
  ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
)

target_link_libraries(strobe-flowlog-meta-sandbox 
  PRIVATE strobe-flowlog-meta
)

target_link_fmt(strobe-flowlog-meta-sandbox PRIVATE)

