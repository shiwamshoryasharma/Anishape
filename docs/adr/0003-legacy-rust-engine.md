# ADR-0003: keep the legacy Rust/wgpu engine as a frozen baseline

- Status: accepted (2026-11-30)
- Context: the already-published prototype (`v0.1.0-alpha.1`) is an RNW UI plus a separate Rust/wgpu engine process with an owned popup viewport window. The specification mandates a unified C++20 document engine, a composition viewport and no second native engine or renderer.
- Decision: do not extend `engine/`. It stays buildable and unchanged so existing functionality is preserved while the C++ path (`native/`) reaches parity. The new viewport is reachable with `AnishapeStudio.exe --viewport-lab`; the normal launch still starts the legacy engine. Once the C++ document/viewport replaces the prototype (after M2-M4 parity), `engine/` and its WebSocket API are removed in a dedicated commit.
- Consequences: defects reported against the prototype (import placement/collision, DAE materials, USD conversion, gizmos) are implemented in the C++ engine instead of patched twice. The README and release text describing the Rust architecture stay accurate for the shipped build only.
