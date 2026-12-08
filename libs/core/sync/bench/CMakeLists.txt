add_executable(strobe-core-sync-bench EXCLUDE_FROM_ALL
  worker_pool.cpp
)

target_link_googlebenchmark(strobe-core-sync-bench PRIVATE)
target_link_libraries(strobe-core-sync-bench PRIVATE strobe-core-sync)
