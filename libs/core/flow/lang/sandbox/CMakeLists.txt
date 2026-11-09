

add_executable(strobe-core-flow-lang-sandbox 
  ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
)

target_link_libraries(strobe-core-flow-lang-sandbox
  PRIVATE strobe-core-flow-lang
)
