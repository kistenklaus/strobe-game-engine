

add_executable(strobe-flowlog-lang-sandbox EXCLUDE_FROM_ALL
  ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
)

target_link_libraries(strobe-flowlog-lang-sandbox 
  PRIVATE strobe-flowlog-lang
)

target_link_fmt(strobe-flowlog-lang-sandbox PRIVATE)

strobe_link_jit(strobe-flowlog-lang-sandbox PRIVATE)

