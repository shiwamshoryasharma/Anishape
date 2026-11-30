# ADR-0006: build system for native code

- Status: accepted for M1, revisit before M3 (2026-11-30)
- Context: the spec proposes CMake + vcpkg. vcpkg is not installed; CMake and Ninja ship inside VS Build Tools; the RNW host is an MSBuild `.vcxproj`.
- Decision: `native/CMakeLists.txt` builds the standalone renderer library and the headless test with MSVC + Ninja (`tools/test-native.ps1`). The RNW host project compiles the same source files directly (`ClCompile Include="../../native/..."`), so there is one source of truth and no binary hand-off. The renderer has no RNW/WinRT dependency.
- Consequences: no pinned third-party dependencies exist yet (only the OS SDK). A dependency manifest (vcpkg baseline or hashed vendored sources) must be chosen before OCCT/PhysX/OpenUSD enter in M3-M6.
