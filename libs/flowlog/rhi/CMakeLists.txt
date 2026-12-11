

add_library(strobe-flowlog-rhi INTERFACE)

target_include_directories(strobe-flowlog-rhi 
  INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include/
)
target_link_libraries(strobe-flowlog-rhi
  INTERFACE strobe-flowlog
  INTERFACE strobe-flowlog-lang
  INTERFACE strobe::rhi
)
