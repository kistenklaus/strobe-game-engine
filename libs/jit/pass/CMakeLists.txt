
list(APPEND CMAKE_MODULE_PATH "${LLVM_CMAKE_DIR}")
include(AddLLVM)

add_llvm_pass_plugin(StrobeJITPass
  strobe_jit_pass.cpp
  BUILDTREE_ONLY
  LINK_COMPONENTS
    Analysis
    BitWriter
    Core
    IPO
    Passes
    Support
    TransformUtils
)

target_compile_features(StrobeJITPass PRIVATE cxx_std_20)

target_include_directories(StrobeJITPass
  SYSTEM PRIVATE
    ${LLVM_INCLUDE_DIRS}
)
