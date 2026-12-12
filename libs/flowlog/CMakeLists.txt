include_guard(GLOBAL)

add_subdirectory(abi)

add_library(strobe-flowlog EXCLUDE_FROM_ALL
  src/strobe/flowlog/compiler/codegen.cpp
  src/strobe/flowlog/compiler/compile.cpp
  src/strobe/flowlog/compiler/dependency_analysis.cpp
  src/strobe/flowlog/compiler/device_dependency_analysis.cpp
  src/strobe/flowlog/compiler/host_device_link_analysis.cpp
  src/strobe/flowlog/compiler/memory_plan.cpp
  src/strobe/flowlog/frontend/frontend.cpp
  src/strobe/flowlog/repr/codegen.cpp
  src/strobe/flowlog/repr/entry_model.cpp
  src/strobe/flowlog/repr/flowlog.cpp
  src/strobe/flowlog/repr/memory_plan.cpp
  src/strobe/flowlog/repr/op_model.cpp
  src/strobe/flowlog/repr/task_model.cpp
)

target_include_directories(strobe-flowlog
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(strobe-flowlog
  PUBLIC
    strobe-flowlog-abi
    strobe-core-memory
    strobe-core-containers
    strobe-core-logic
    strobe-core-type-traits
    strobe-core-graph2
    strobe-core-sync
    strobe::tracy
)

strobe_link_jit(strobe-flowlog PUBLIC)

add_subdirectory(lang)
add_subdirectory(rhi)

# add_subdirectory(sandbox/stuff/sandbox)
add_subdirectory(sandbox)
add_subdirectory(test)
add_subdirectory(bench)
