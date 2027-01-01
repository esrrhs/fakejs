cmake_minimum_required(VERSION 3.16 FATAL_ERROR)

project(fakejs VERSION 0.4.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(GNUInstallDirs)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/${CMAKE_INSTALL_LIBDIR})
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/${CMAKE_INSTALL_LIBDIR})
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/${CMAKE_INSTALL_BINDIR})

option(FAKEJS_BUILD_TESTS "Build unit tests" ON)
option(FAKEJS_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

# Sources are C++ in the subset shared by g++ and fakecc's class dialect
# (see docs/DESIGN.md). The exceptions/RTTI flags keep that subset honest on
# the host; fp-contract is off so the GCC and fakecc builds agree bit for bit.
function(fakejs_configure_target target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
    if(FAKEJS_ENABLE_SANITIZERS)
      message(FATAL_ERROR "FAKEJS_ENABLE_SANITIZERS requires GCC or Clang")
    endif()
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -fno-exceptions -fno-rtti)
    target_compile_options(${target} PRIVATE -ffp-contract=off)
    if(FAKEJS_ENABLE_SANITIZERS)
      target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
      target_link_options(${target} PUBLIC -fsanitize=address,undefined)
    endif()
  endif()
endfunction()

file(GLOB FJS_ENGINE_SOURCES CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/src/*.cpp)
list(FILTER FJS_ENGINE_SOURCES EXCLUDE REGEX ".*/main\\.cpp$")

add_library(fakejs STATIC ${FJS_ENGINE_SOURCES})
add_library(fakejs::fakejs ALIAS fakejs)
target_include_directories(fakejs PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_include_directories(fakejs PRIVATE ${PROJECT_SOURCE_DIR}/src)
set_target_properties(fakejs PROPERTIES POSITION_INDEPENDENT_CODE ON)
fakejs_configure_target(fakejs)

add_executable(fjs src/main.cpp)
target_link_libraries(fjs PRIVATE fakejs::fakejs)
target_include_directories(fjs PRIVATE ${PROJECT_SOURCE_DIR}/src)
fakejs_configure_target(fjs)
# Host JIT backends compile C snippets that call back into the engine, so
# the executable has to export its symbols for dlopen'ed code.
set_target_properties(fjs PROPERTIES ENABLE_EXPORTS ON)

enable_testing()
if(FAKEJS_BUILD_TESTS)
  file(GLOB FJS_TEST_SOURCES CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/test/*.cpp)
  add_executable(unit_tests ${FJS_TEST_SOURCES})
  target_link_libraries(unit_tests PRIVATE fakejs::fakejs)
  target_include_directories(unit_tests PRIVATE ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/test)
  fakejs_configure_target(unit_tests)
  add_test(NAME unit COMMAND unit_tests)

  add_test(NAME cli_help COMMAND fjs --help)
  set_tests_properties(cli_help PROPERTIES PASS_REGULAR_EXPRESSION "Usage:")
  add_test(NAME cli_version COMMAND fjs --version)
  set_tests_properties(cli_version PROPERTIES PASS_REGULAR_EXPRESSION "FakeJS 0.4.0")
  add_test(NAME cli_backends COMMAND fjs --list-backends)
  set_tests_properties(cli_backends PROPERTIES PASS_REGULAR_EXPRESSION "fakecc")
  add_test(NAME cli_eval COMMAND fjs -e "if (6 * 7 !== 42) throw new Error('bad'); 6 * 7")
  set_tests_properties(cli_eval PROPERTIES PASS_REGULAR_EXPRESSION "42")
  add_test(NAME cli_unknown_backend COMMAND fjs --backend unknown -e "1")
  set_tests_properties(cli_unknown_backend PROPERTIES WILL_FAIL TRUE)
endif()

install(TARGETS fakejs fjs
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(FILES include/fakejs/fakejs.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/fakejs)
