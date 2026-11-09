enable_testing()

add_executable(strobe-core-logic-test EXCLUDE_FROM_ALL
  ${CMAKE_CURRENT_SOURCE_DIR}/engine.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
)

target_link_googletest(strobe-core-logic-test PRIVATE)
target_link_libraries(strobe-core-logic-test
  PRIVATE strobe-core-logic
)

strobe_discover_tests(strobe-core-logic-test)
