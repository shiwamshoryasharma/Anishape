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

# ---- M2: document, command API, persistence (platform-free core + Win32 persistence)
add_library(anishape_core STATIC core/Document.cpp core/DocumentService.cpp core/Mesh.cpp io/MeshExport.cpp io/MeshImport.cpp io/GltfImport.cpp io/DaeImport.cpp io/UrdfImport.cpp io/SceneExport.cpp io/UsdImport.cpp core/Material.cpp)
target_include_directories(anishape_core PUBLIC core)
add_library(anishape_persistence STATIC persistence/Archive.cpp persistence/Project.cpp)
target_link_libraries(anishape_persistence PUBLIC anishape_core)
add_library(anishape_scenebuild STATIC bridge/SceneBuild.cpp)
add_library(anishape_image STATIC bridge/ImageDecode.cpp)
target_link_libraries(anishape_image PUBLIC windowscodecs ole32)
target_link_libraries(anishape_scenebuild PUBLIC anishape_core)
add_executable(document_tests tests/document_tests.cpp)
target_link_libraries(document_tests PRIVATE anishape_persistence anishape_scenebuild anishape_core)
add_test(NAME document_tests COMMAND document_tests)

# process-kill-during-save test (hard kills a writer at random moments)
add_executable(save_kill_test tests/save_kill_test.cpp)
target_link_libraries(save_kill_test PRIVATE anishape_persistence anishape_core)
add_test(NAME save_kill_test COMMAND save_kill_test 40)

# mesh importers (M3); real-asset checks run when geometry-testing-files exists next to the repo sources
add_executable(mesh_tests tests/mesh_tests.cpp)
target_link_libraries(mesh_tests PRIVATE anishape_core)
target_compile_definitions(mesh_tests PRIVATE ANISHAPE_TEST_ASSETS="${CMAKE_SOURCE_DIR}/../geometry-testing-files")
add_test(NAME mesh_tests COMMAND mesh_tests)

# URDF importer (V3-1)
add_executable(urdf_tests tests/urdf_tests.cpp)
target_link_libraries(urdf_tests PRIVATE anishape_core)
target_compile_definitions(urdf_tests PRIVATE ANISHAPE_TEST_ASSETS="${CMAKE_SOURCE_DIR}/../geometry-testing-files")
add_test(NAME urdf_tests COMMAND urdf_tests)

# headless render tool: imports through the real commands, renders offscreen on the GPU, writes a PNG, measures frame stability
add_executable(render_snapshot tests/render_snapshot.cpp)
target_link_libraries(render_snapshot PRIVATE anishape_renderer anishape_scenebuild anishape_core)

# scene / robot exporters (alpha.4)
add_executable(export_tests tests/export_tests.cpp)
target_link_libraries(export_tests PRIVATE anishape_core)
target_compile_definitions(export_tests PRIVATE ANISHAPE_TEST_ASSETS="${CMAKE_SOURCE_DIR}/../geometry-testing-files" ANISHAPE_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/../tests/assets")
add_test(NAME export_tests COMMAND export_tests)

# updater network front end (manual verification; not a ctest)
add_executable(update_net tests/update_net.cpp bridge/Updater.cpp)
target_link_libraries(update_net PRIVATE anishape_core winhttp)

add_executable(material_tests tests/material_tests.cpp)
target_link_libraries(material_tests PRIVATE anishape_image anishape_renderer anishape_scenebuild anishape_persistence anishape_core)
add_test(NAME material_tests COMMAND material_tests)

add_executable(usd_tests tests/usd_tests.cpp)
target_link_libraries(usd_tests PRIVATE anishape_core)
target_compile_definitions(usd_tests PRIVATE ANISHAPE_TEST_ASSETS="${CMAKE_SOURCE_DIR}/../geometry-testing-files" ANISHAPE_TEST_FIXTURES="${CMAKE_SOURCE_DIR}/../tests/assets")
add_test(NAME usd_tests COMMAND usd_tests)

add_executable(mesh_info tests/mesh_info.cpp)
target_link_libraries(mesh_info PRIVATE anishape_core)

# ---- M3 CAD on OpenCascade (vcpkg, built on drive D by deps/build-occt.ps1); skipped when OCCT is not installed
set(ANISHAPE_OCCT_ROOT "${CMAKE_SOURCE_DIR}/../../deps/installed/x64-windows-release" CACHE PATH "OCCT install root (vcpkg x64-windows-release)")
if(EXISTS "${ANISHAPE_OCCT_ROOT}/include/opencascade")
  set(OCCT_LIBS TKernel TKMath TKG2d TKG3d TKGeomBase TKBRep TKGeomAlgo TKTopAlgo TKPrim TKBO TKBool TKFillet TKHLR TKShHealing TKMesh TKXSBase TKDE TKDESTEP)
  add_library(anishape_cad STATIC cad/Cad.cpp)
  target_include_directories(anishape_cad PUBLIC "${ANISHAPE_OCCT_ROOT}/include/opencascade")
  foreach(l ${OCCT_LIBS})
    target_link_libraries(anishape_cad PUBLIC "${ANISHAPE_OCCT_ROOT}/lib/${l}.lib")
  endforeach()
  target_link_libraries(anishape_cad PUBLIC anishape_core)
  add_executable(cad_tests tests/cad_tests.cpp)
  target_link_libraries(cad_tests PRIVATE anishape_cad anishape_persistence)
  add_test(NAME cad_tests COMMAND cad_tests)
  add_executable(cad_cli tests/cad_cli.cpp)
  target_link_libraries(cad_cli PRIVATE anishape_cad)
else()
  message(STATUS "OCCT not found at ${ANISHAPE_OCCT_ROOT}: CAD targets skipped")
endif()

add_executable(project_info tests/project_info.cpp)
target_link_libraries(project_info PRIVATE anishape_persistence anishape_core)
