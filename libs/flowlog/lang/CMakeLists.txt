

add_library(strobe-flowlog-lang INTERFACE)

target_include_directories(strobe-flowlog-lang 
  INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include/
)

target_link_libraries(strobe-flowlog-lang 
  INTERFACE strobe-flowlog
)

