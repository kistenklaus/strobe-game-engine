

add_executable(strobe-core-logic-sandbox EXCLUDE_FROM_ALL
  ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
)

target_link_fmt(strobe-core-logic-sandbox PUBLIC)

target_link_libraries(strobe-core-logic-sandbox
  PRIVATE strobe-core-logic
)
