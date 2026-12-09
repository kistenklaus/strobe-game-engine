add_executable(strobe-flowlog-test EXCLUDE_FROM_ALL
  host.cpp
  lang.cpp
  main.cpp
  meta.cpp
)

target_link_googletest(strobe-flowlog-test PRIVATE)
target_link_libraries(strobe-flowlog-test PRIVATE strobe-flowlog-lang)

strobe_discover_tests(strobe-flowlog-test)
