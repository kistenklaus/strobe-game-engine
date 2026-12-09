add_executable(strobe-flowlog-test EXCLUDE_FROM_ALL
  host.cpp
  lang.cpp
  main.cpp
  meta.cpp
)

target_link_googletest(strobe-flowlog-test PRIVATE)
target_link_libraries(strobe-flowlog-test PRIVATE strobe-flowlog-lang)

strobe_discover_tests(strobe-flowlog-test)

add_executable(strobe-flowlog-repr-test EXCLUDE_FROM_ALL
  host.cpp
  main.cpp
)

target_compile_definitions(strobe-flowlog-repr-test PRIVATE STROBE_FLOWLOG_TEST_REPR)
target_link_googletest(strobe-flowlog-repr-test PRIVATE)
target_link_libraries(strobe-flowlog-repr-test PRIVATE strobe-flowlog)

strobe_discover_tests(strobe-flowlog-repr-test)
