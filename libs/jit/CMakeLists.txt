include_guard(GLOBAL)

find_package(LLVM CONFIG REQUIRED)
find_package(LLD CONFIG REQUIRED)
message(STATUS "Found LLVM ${LLVM_PACKAGE_VERSION}")

add_library(strobe-jit-dylib STATIC
  src/strobe/jit/dylib.cpp
)
add_library(strobe::jit-dylib ALIAS strobe-jit-dylib)

target_include_directories(strobe-jit-dylib PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_compile_features(strobe-jit-dylib PUBLIC cxx_std_20)
target_link_libraries(strobe-jit-dylib PRIVATE ${CMAKE_DL_LIBS})

add_library(strobe-jit STATIC
  src/strobe/jit/module.cpp
)
add_library(strobe::jit ALIAS strobe-jit)

target_include_directories(strobe-jit
  SYSTEM PRIVATE
    ${LLVM_INCLUDE_DIRS}
    ${LLD_INCLUDE_DIRS}
)

separate_arguments(
  LLVM_COMPILE_OPTIONS
  NATIVE_COMMAND
  "${LLVM_DEFINITIONS}"
)

target_compile_options(strobe-jit
  PRIVATE
    ${LLVM_COMPILE_OPTIONS}
)

target_link_libraries(strobe-jit
  PUBLIC
    strobe-jit-dylib
  PRIVATE
    LLVM
    lldELF
    lldCommon
    strobe::tracy
)

set_target_properties(strobe-jit strobe-jit-dylib PROPERTIES
  POSITION_INDEPENDENT_CODE ON
)

add_subdirectory(pass)

function(strobe_link_jit target visibility)
  if(NOT TARGET "${target}")
    message(FATAL_ERROR
      "strobe_link_jit expected an existing CMake target, got '${target}'"
    )
  endif()

  set(valid_visibilities PRIVATE PUBLIC INTERFACE)
  if(NOT "${visibility}" IN_LIST valid_visibilities)
    message(FATAL_ERROR
      "strobe_link_jit expected PRIVATE, PUBLIC, or INTERFACE visibility, got '${visibility}'"
    )
  endif()

  target_link_libraries("${target}"
    ${visibility}
      strobe-jit
  )

  target_compile_options("${target}"
    ${visibility}
      "$<$<COMPILE_LANG_AND_ID:CXX,Clang>:-fpass-plugin=$<TARGET_FILE:StrobeJITPass>>"
  )

  add_dependencies("${target}" StrobeJITPass)
endfunction()

add_subdirectory(sandbox)


