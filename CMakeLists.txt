cmake_minimum_required(VERSION 3.16 FATAL_ERROR)

project(fakejs VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(GNUInstallDirs)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/${CMAKE_INSTALL_LIBDIR})
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/${CMAKE_INSTALL_LIBDIR})
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/${CMAKE_INSTALL_BINDIR})

option(FAKEJS_BUILD_TESTS "Build unit tests" ON)
option(FAKEJS_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

find_package(Python3 REQUIRED COMPONENTS Interpreter)

function(fakejs_prepare src dst)
  add_custom_command(
    OUTPUT ${dst}
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/fcc_host_prep.py ${src} ${dst}
    DEPENDS ${src} ${PROJECT_SOURCE_DIR}/tools/fcc_host_prep.py
    VERBATIM
  )
endfunction()

function(fakejs_configure_target target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
    if(FAKEJS_ENABLE_SANITIZERS)
      message(FATAL_ERROR "FAKEJS_ENABLE_SANITIZERS requires GCC or Clang")
    endif()
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -fno-exceptions -fno-rtti)
    if(FAKEJS_ENABLE_SANITIZERS)
      target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
      target_link_options(${target} PUBLIC -fsanitize=address,undefined)
    endif()
  endif()
endfunction()

set(FAKEJS_GEN ${CMAKE_BINARY_DIR}/generated)
fakejs_prepare(${PROJECT_SOURCE_DIR}/src/pal.cpp ${FAKEJS_GEN}/pal.cpp)
fakejs_prepare(${PROJECT_SOURCE_DIR}/src/runtime.cpp ${FAKEJS_GEN}/runtime.cpp)
fakejs_prepare(${PROJECT_SOURCE_DIR}/src/main.cpp ${FAKEJS_GEN}/main.cpp)

add_library(fakejs STATIC ${FAKEJS_GEN}/pal.cpp ${FAKEJS_GEN}/runtime.cpp)
add_library(fakejs::fakejs ALIAS fakejs)
target_include_directories(fakejs PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
set_target_properties(fakejs PROPERTIES POSITION_INDEPENDENT_CODE ON)
fakejs_configure_target(fakejs)

add_executable(fjs ${FAKEJS_GEN}/main.cpp)
target_link_libraries(fjs PRIVATE fakejs::fakejs)
fakejs_configure_target(fjs)

enable_testing()
if(FAKEJS_BUILD_TESTS)
  fakejs_prepare(${PROJECT_SOURCE_DIR}/test/test_skeleton.cpp ${FAKEJS_GEN}/test_skeleton.cpp)
  add_executable(unit_tests ${FAKEJS_GEN}/test_skeleton.cpp)
  target_link_libraries(unit_tests PRIVATE fakejs::fakejs)
  fakejs_configure_target(unit_tests)
  add_test(NAME skeleton COMMAND unit_tests)

  add_test(NAME cli_help COMMAND fjs --help)
  set_tests_properties(cli_help PROPERTIES PASS_REGULAR_EXPRESSION "Usage:")
  add_test(NAME cli_version COMMAND fjs --version)
  set_tests_properties(cli_version PROPERTIES PASS_REGULAR_EXPRESSION "FakeJS 0.2.0")
  add_test(NAME cli_backends COMMAND fjs --list-backends)
  set_tests_properties(cli_backends PROPERTIES PASS_REGULAR_EXPRESSION "fakecc")
  add_test(NAME cli_unimplemented COMMAND fjs -e "1 + 1")
  set_tests_properties(cli_unimplemented PROPERTIES WILL_FAIL TRUE)
  add_test(NAME cli_unknown_backend COMMAND fjs --backend unknown -e "1")
  set_tests_properties(cli_unknown_backend PROPERTIES WILL_FAIL TRUE)
  add_test(NAME cli_fakecc_backend COMMAND fjs --backend fakecc -e "1")
  set_tests_properties(cli_fakecc_backend PROPERTIES WILL_FAIL TRUE)
endif()

install(TARGETS fakejs fjs
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(FILES include/fakejs/fakejs.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/fakejs)
