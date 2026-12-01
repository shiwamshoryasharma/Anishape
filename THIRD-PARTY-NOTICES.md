# Third-party notices

Anishape's own code is MIT (see `LICENSE`). The release package also contains or links the following. Full license texts for the native libraries are in `licenses/` inside the package.

| Component | Use | License |
|---|---|---|
| Open CASCADE Technology 8.0.1 (TK*.dll) | CAD kernel, STEP I/O (dynamically linked) | LGPL-2.1 with the OCCT exception |
| FreeType | OCCT dependency | FreeType License (FTL) |
| libpng, zlib, bzip2, Brotli | OCCT / FreeType dependencies | libpng license, zlib license, bzip2 license, MIT |
| React Native, React, Hermes | UI | MIT |
| React Native for Windows (Microsoft.ReactNative) | UI host | MIT |
| Windows App SDK / WinUI runtime | UI host (installed separately, not redistributed here) | Microsoft software license terms |
| Rust engine of the legacy prototype (wgpu, naga, tokio-tungstenite and others) | `engine/anishape-engine.exe`, the legacy UI path | MIT / Apache-2.0 (see `engine/Cargo.lock` for the full crate list) |
| URDF-BUILDER-2.0 concepts | Lineage of the URDF authoring (no code is copied in the new native path) | Apache-2.0 |

The AnishapeGeometry prototype is **not** a dependency and none of its code is included.

To obtain the OpenCascade source for the exact build, use the vcpkg `opencascade` port at the pinned version (see `docs/adr/0009-opencascade-cad-kernel.md`) or https://github.com/Open-Cascade-SAS/OCCT (tag V8_0_1).
