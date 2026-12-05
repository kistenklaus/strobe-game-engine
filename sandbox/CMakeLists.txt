
find_package(LLVM CONFIG REQUIRED)
message(STATUS "Found LLVM ${LLVM_PACKAGE_VERSION}")

add_executable(strobe-sandbox EXCLUDE_FROM_ALL
  ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
)

target_compile_features(strobe-sandbox 
  PRIVATE cxx_std_20
)

target_include_directories(strobe-sandbox
  SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS}
)

separate_arguments(
  LLVM_COMPILE_OPTIONS
  NATIVE_COMMAND
  "${LLVM_DEFINITIONS}"
)

target_compile_options(strobe-sandbox
  PRIVATE
    ${LLVM_COMPILE_OPTIONS}
)
target_link_libraries(strobe-sandbox
  PRIVATE LLVM
)

