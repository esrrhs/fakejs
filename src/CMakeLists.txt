if(FAKEJS_BUILD_SHARED)
  set(FAKEJS_LIBRARY_TYPE SHARED)
else()
  set(FAKEJS_LIBRARY_TYPE STATIC)
endif()

add_library(fakejs ${FAKEJS_LIBRARY_TYPE} runtime/fakejs.cpp)
add_library(fakejs::fakejs ALIAS fakejs)
set_target_properties(fakejs PROPERTIES
  CXX_STANDARD 20
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  POSITION_INDEPENDENT_CODE ON
)
target_include_directories(fakejs PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
foreach(backend TCC GCC LLVM)
  if(FAKEJS_ENABLE_${backend})
    target_compile_definitions(fakejs PRIVATE FAKEJS_ENABLE_${backend}=1)
  else()
    target_compile_definitions(fakejs PRIVATE FAKEJS_ENABLE_${backend}=0)
  endif()
endforeach()
fakejs_configure_target(fakejs)

add_executable(fjs main.cpp)
target_link_libraries(fjs PRIVATE fakejs::fakejs)
fakejs_configure_target(fjs)

if(WIN32 AND FAKEJS_BUILD_SHARED)
  target_compile_definitions(fakejs PRIVATE FAKEJS_BUILD_SHARED_EXPORTS PUBLIC FAKEJS_USE_SHARED)
endif()
