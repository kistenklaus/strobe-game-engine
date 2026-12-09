include_guard(GLOBAL)

add_subdirectory(abi)

add_library(strobe-flowlog EXCLUDE_FROM_ALL
  src/strobe/flowlog/compiler/compile.cpp
  src/strobe/flowlog/compiler/dependency_analysis.cpp
  src/strobe/flowlog/frontend/frontend.cpp
  src/strobe/flowlog/intr/codegen.cpp
  src/strobe/flowlog/intr/entry_model.cpp
  src/strobe/flowlog/intr/intr.cpp
  src/strobe/flowlog/intr/memory_plan.cpp
  src/strobe/flowlog/intr/op_model.cpp
  src/strobe/flowlog/intr/task_model.cpp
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

# add_subdirectory(sandbox/stuff/sandbox)
add_subdirectory(sandbox)
add_subdirectory(test)
