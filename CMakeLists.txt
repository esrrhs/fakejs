cmake_minimum_required(VERSION 3.16 FATAL_ERROR)

project(fakejs VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(GNUInstallDirs)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/${CMAKE_INSTALL_LIBDIR})
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/${CMAKE_INSTALL_LIBDIR})
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/${CMAKE_INSTALL_BINDIR})

option(FAKEJS_ENABLE_TCC "Prepare the optional TCC JIT backend" ON)
option(FAKEJS_ENABLE_GCC "Prepare the optional GCC JIT backend" ON)
option(FAKEJS_ENABLE_LLVM "Prepare the optional in-process LLVM JIT backend" OFF)
option(FAKEJS_BUILD_TESTS "Build unit tests" ON)
option(FAKEJS_BUILD_SHARED "Build fakejs as a shared library" OFF)
option(FAKEJS_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

if(EMSCRIPTEN)
  set(FAKEJS_ENABLE_TCC OFF)
  set(FAKEJS_ENABLE_GCC OFF)
  set(FAKEJS_ENABLE_LLVM OFF)
endif()

function(fakejs_configure_target target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive-)
    if(FAKEJS_ENABLE_SANITIZERS)
      message(FATAL_ERROR "FAKEJS_ENABLE_SANITIZERS requires GCC or Clang")
    endif()
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    if(FAKEJS_ENABLE_SANITIZERS)
      target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
      target_link_options(${target} PUBLIC -fsanitize=address,undefined)
    endif()
  endif()
endfunction()

add_subdirectory(src)
enable_testing()
if(FAKEJS_BUILD_TESTS)
  add_subdirectory(test)
endif()

install(TARGETS fakejs fjs
  EXPORT fakejsTargets
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(FILES include/fakejs/fakejs.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/fakejs)

include(CMakePackageConfigHelpers)
write_basic_package_version_file(
  "${CMAKE_CURRENT_BINARY_DIR}/fakejsConfigVersion.cmake"
  VERSION ${PROJECT_VERSION}
  COMPATIBILITY SameMajorVersion
)
configure_package_config_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/cmake/fakejsConfig.cmake.in"
  "${CMAKE_CURRENT_BINARY_DIR}/fakejsConfig.cmake"
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/fakejs
)
install(EXPORT fakejsTargets
  FILE fakejsTargets.cmake
  NAMESPACE fakejs::
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/fakejs
)
install(FILES
  "${CMAKE_CURRENT_BINARY_DIR}/fakejsConfig.cmake"
  "${CMAKE_CURRENT_BINARY_DIR}/fakejsConfigVersion.cmake"
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/fakejs
)
