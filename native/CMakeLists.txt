cmake_minimum_required(VERSION 3.20)
project(AnishapeNative LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT MSVC)
  message(FATAL_ERROR "Anishape native targets require MSVC (Windows x64).")
endif()
add_compile_options(/W4 /permissive- /utf-8)
add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)

# Standalone D3D12 renderer: no RNW/WinRT dependency, testable headless.
add_library(anishape_renderer STATIC renderer/d3d12/Renderer.cpp renderer/d3d12/D3D11Interop.cpp)
target_include_directories(anishape_renderer PUBLIC renderer/d3d12)

add_executable(viewport_selftest renderer/tests/viewport_selftest.cpp)
target_link_libraries(viewport_selftest PRIVATE anishape_renderer)

enable_testing()
add_test(NAME viewport_selftest COMMAND viewport_selftest --png ${CMAKE_BINARY_DIR}/viewport.png --report ${CMAKE_BINARY_DIR}/viewport-report.json)
