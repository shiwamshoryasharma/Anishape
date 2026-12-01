# Workbench V3 audit (V3-0)

Date: 2026-12-01. Contract: `Anishape-Workbench-V3-Claude.md`. Earlier audit: [`ui-audit.md`](ui-audit.md).

## Entry points and layers (verified in the repository)

| Layer | Path |
|---|---|
| Process entry, window, `--legacy` flag, caption/drag region | `windows/AnishapeStudio/AnishapeStudio.cpp` |
| React root registered as `AnishapeViewportLab` | `index.js` -> `src/ViewportLab.tsx` |
| State + engine glue (document, jobs, log, layouts, URDF/update flows, test hosts) | `src/ViewportLab.tsx` |
| Shell, command registry, menus, context menus | `src/ui/workbench.tsx` |
| Controls (nested menus, tabs, splitter, fields, error boundary) | `src/ui/kit.tsx` |
| Panels (outliner, inspector, joint, diagnostics + import report, jobs, assets, console, Home) | `src/ui/panels.tsx` |
| Typed bridge to the native module | `src/native/engine.ts` |
| Native module + composition viewport component, input, telemetry, right-click event | `native/bridge/ViewportComponent.cpp` |
| Document engine (one authoritative document, revisioned commands, undo) | `native/core/DocumentService.cpp` |
| URDF importer, resolver, staging | `native/io/UrdfImport.{h,cpp}` |
| Mesh decoders used by URDF | `native/io/{MeshImport,GltfImport,DaeImport}.cpp` |
| Updater (WinHTTP), release-feed logic | `native/bridge/Updater.cpp`, `native/core/Update.h` |
| Renderer (single D3D12 device per viewport host) | `native/renderer/d3d12/Renderer.cpp` |
| Installer | `scripts/build-installer.ps1`, `scripts/installer/{install,uninstall}.ps1` |

Pinned versions: React Native Windows 0.82.8 (Fabric, composition), Windows App SDK runtime 1.8, OpenCascade 8.0.1 (vcpkg), MSVC 14.44.

## Capability inventory against the V3 priorities

| V3 requirement | State in this build |
|---|---|
| URDF import (P0) | **Implemented** natively (parse, validate, resolve, decode, stage, one undo step). Primitives and STL/OBJ/glTF/COLLADA visuals. See `urdf-import-troubleshooting.md`. |
| Joint preview with forward kinematics | **Implemented** (`robot.joint.set`, revolute/continuous/prismatic, limits, one undo step per drag). Not a physics simulation. |
| Right-click context menus, nested submenus | **Implemented** (viewport background and object; the click resolves the target natively). Keyboard navigation of menus (arrows, Esc, Shift+F10) is **not** implemented. |
| Classic menu bar and shared command registry | **Implemented** (File Edit View Add Select Object Tools Robot Simulation Window Help; the same registry feeds menu, toolbar, context menu and command search). Not yet a scripting API. |
| Startup welcome surface (dismissible) | **Implemented** (recent projects are not tracked). |
| Unity-style docking, drag/tab/split, floating native windows, multi-monitor | **Not implemented.** Docks resize and collapse, layouts are per workspace and per session. No second top-level window, no second viewport, no layout persistence. V3-2 (native multi-window spike) was **not started**. |
| Multiple GPU viewports sharing one device | **Not implemented** (one viewport host with its own D3D12 device). |
| Onshape-style feature history with rollback, constraints | **Not implemented.** Sketch + extrude exists (alpha.2); the Features list shows it read-only. |
| Mesh editing, Boolean/fillet/revolve, mate constraints, collision/inertia editing, physics, scripting | **Not implemented** (shown disabled with the reason). |
| Installer + update from GitHub releases | **Implemented** (see release notes). Unsigned. |

## Baseline measured before this change

alpha.2 on the development machine: native 5/5 suites, self-test 41/41, real-input harness 62/62 (see `docs/ui-progress.md`).
