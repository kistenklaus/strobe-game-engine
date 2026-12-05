

add_executable(strobe-jit-sandbox EXCLUDE_FROM_ALL
  ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
)

target_link_fmt(strobe-jit-sandbox PRIVATE)
strobe_link_jit(strobe-jit-sandbox PRIVATE)

