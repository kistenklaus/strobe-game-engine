add_executable(strobe-flowlog-bench EXCLUDE_FROM_ALL compile.cpp)

target_link_googlebenchmark(strobe-flowlog-bench PRIVATE)
target_link_libraries(strobe-flowlog-bench PRIVATE strobe-flowlog)
