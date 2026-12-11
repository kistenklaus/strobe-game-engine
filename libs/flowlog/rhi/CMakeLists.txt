

add_library(strobe-flowlog-rhi STATIC
  src/strobe/flowlog/rhi/command_pool.cpp
)

target_include_directories(strobe-flowlog-rhi
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(strobe-flowlog-rhi
  PUBLIC
    strobe-flowlog
    strobe-flowlog-lang
    strobe::rhi
)
