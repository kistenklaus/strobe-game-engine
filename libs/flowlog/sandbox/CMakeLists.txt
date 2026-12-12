embed_slang_spirv(strobe-flowlog-sandbox-increment-spv
  PREFIX ${CMAKE_CURRENT_SOURCE_DIR}
  SOURCE increment.slang
  SLANG_FLAGS
    -entry main
    -stage compute
    -target spirv
    -profile spirv_1_6
    -capability spvDescriptorHeapEXT
    -spirv-unified-descriptor-heap-stride
)

add_executable(strobe-flowlog-sandbox EXCLUDE_FROM_ALL
  ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
)

# The generated dylib resolves RHI calls against the sandbox executable.
set_target_properties(strobe-flowlog-sandbox PROPERTIES ENABLE_EXPORTS ON)

target_link_libraries(strobe-flowlog-sandbox
  PRIVATE strobe-flowlog
  PRIVATE strobe-flowlog-lang
  PRIVATE strobe-flowlog-rhi
  PRIVATE strobe-flowlog-sandbox-increment-spv
)

target_link_fmt(strobe-flowlog-sandbox PRIVATE)

strobe_link_jit(strobe-flowlog-sandbox PRIVATE)

