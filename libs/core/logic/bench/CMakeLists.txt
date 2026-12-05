add_executable(strobe-core-logic-bench EXCLUDE_FROM_ALL
  ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
)

add_executable(strobe-core-logic-scheduling-bench EXCLUDE_FROM_ALL
  ${CMAKE_CURRENT_SOURCE_DIR}/scheduling.cpp
)

target_link_googlebenchmark(strobe-core-logic-bench PUBLIC)
target_link_googlebenchmark(strobe-core-logic-scheduling-bench PUBLIC)
target_link_libraries(strobe-core-logic-bench
  PRIVATE strobe-core-logic
)
target_link_libraries(strobe-core-logic-scheduling-bench
  PRIVATE strobe-core-logic
)

target_compile_definitions(strobe-core-logic-bench
  PRIVATE NDEBUG
)
target_compile_definitions(strobe-core-logic-scheduling-bench
  PRIVATE NDEBUG
)

target_compile_options(strobe-core-logic-bench
  PRIVATE
    $<$<CXX_COMPILER_ID:Clang,GNU>:-O3>
    $<$<CXX_COMPILER_ID:Clang>:-Wno-c2y-extensions>
    $<$<CXX_COMPILER_ID:MSVC>:/O2>
)
target_compile_options(strobe-core-logic-scheduling-bench
  PRIVATE
    $<$<CXX_COMPILER_ID:Clang,GNU>:-O3>
    $<$<CXX_COMPILER_ID:Clang>:-Wno-c2y-extensions>
    $<$<CXX_COMPILER_ID:MSVC>:/O2>
)
