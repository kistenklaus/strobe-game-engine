set(STROBE_CORE_LIB ${PROJECT_NAME}-core CACHE INTERNAL "")

add_subdirectory(memory)
add_subdirectory(lina)
add_subdirectory(containers)
add_subdirectory(graph)
add_subdirectory(sync)
add_subdirectory(events)
add_subdirectory(fs)
add_subdirectory(type_traits)
add_subdirectory(color)


add_subdirectory(graph2)
add_subdirectory(flow)

add_subdirectory(logic)

add_library(strobe-core INTERFACE)

target_link_libraries(strobe-core 
  INTERFACE strobe-core-memory
  INTERFACE strobe-core-lina
  INTERFACE strobe-core-containers
  INTERFACE strobe-core-graph
  INTERFACE strobe-core-sync
  INTERFACE strobe-core-events
  INTERFACE strobe-core-fs
  INTERFACE ${STROBE_CORE_TYPE_TRAITS_LIB}
  INTERFACE strobe-core-color
)

target_include_directories(strobe-core
  INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# target_precompile_headers(strobe-core
#   INTERFACE <strobe/core.hpp>
# )
