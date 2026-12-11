

add_executable(strobe-flowlog-sandbox EXCLUDE_FROM_ALL
  ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
)

target_link_libraries(strobe-flowlog-sandbox
  PRIVATE strobe-flowlog
  PRIVATE strobe-flowlog-lang
  PRIVATE strobe-flowlog-rhi
)

target_link_fmt(strobe-flowlog-sandbox PRIVATE)

strobe_link_jit(strobe-flowlog-sandbox PRIVATE)

