# UI audit (UI-0)

Date: 2026-12-01. Scope: the redesign contract `Anishape-UI-Redesign-Implementation.md`.

## What the baseline screenshot actually is

The baseline in the contract (five tabs *Model, Assembly, Simulate, Textures, Files*, a three-link robot, a sparse inspector) is the **legacy alpha-1 studio**: `App.tsx` plus `src/engine.ts`, started by plain `AnishapeStudio.exe`. It talks to the alpha-1 Rust engine through `StartEngine` in `windows/AnishapeStudio/AnishapeStudio.cpp`.

The **native workbench** (milestones M0-M3) is a different React component, `AnishapeViewportLab` (`src/ViewportLab.tsx`), over the C++ document engine and D3D12 renderer. Until this change it only started with `--viewport-lab`, so the owner's default launch showed the legacy UI. The two share nothing: different engines, different file formats (the studio cannot open `.anishape`).

## Source map (after this change)

| Area | Path |
|---|---|
| Entry / flags | `index.js`, `windows/AnishapeStudio/AnishapeStudio.cpp` (default = workbench, `--legacy` = alpha-1 studio) |
| State + engine glue (document, jobs, log, layouts, self-test, input-test host) | `src/ViewportLab.tsx` |
| Design tokens + icon code points | `src/ui/tokens.ts` |
| Controls (icon, toolbar button, tooltip with disabled reason, numeric field, section, splitter, menu, pills) | `src/ui/kit.tsx` |
| Shell: title bar, 8 workspaces, contextual toolbar, utility rail, docks, status bar, command registry | `src/ui/workbench.tsx` |
| Panels: outliner, features, inspector, material, console, diagnostics, jobs, assets, timeline, Home | `src/ui/panels.tsx` |
| Shared types, capability reasons, snap presets | `src/ui/types.ts` |
| Typed bridge | `src/native/engine.ts` |
| Native module + viewport component | `native/bridge/ViewportComponent.cpp` |
| Legacy UI (unchanged, still reachable) | `App.tsx`, `src/ui.tsx`, `src/theme.ts` |

## Capability inventory of the native workbench (what a control may claim to do)

| Capability | Real? | Source |
|---|---|---|
| Document: create box/cylinder/sphere/frame, transform, rename, material, reparent (API only), delete, duplicate, hide/show, selection | yes | `native/core/DocumentService.cpp` |
| Undo / redo, drag = one step | yes | same |
| Save / open / autosave / recovery, atomic verified `.anishape` | yes | `native/persistence/Project.cpp` |
| Mesh import STL, OBJ, glTF/GLB, DAE; STEP import | yes | `native/io/*`, `native/cad/Cad.cpp` |
| Parametric plate (sketch + extrude), dimension edits, STEP/STL export | yes (OpenCascade build only) | `native/cad/Cad.cpp` |
| Camera presets, orthographic, frame selected/all, grid toggle, gizmo mode/space/snap | yes | `ViewportComponent.cpp` commands |
| Telemetry: adapter, VRAM, CPU/GPU frame ms, fps (on demand, 0 when idle), private-bytes RAM | yes | `ViewportComponent.cpp` |
| Wireframe shading, navigation cube, layers/collections, locking | **no** | not implemented |
| Robot links, joints, collision, inertia | **no** (M4) | exists only in the legacy studio |
| Physics, timeline samples, joint animation | **no** (M6) | |
| Scripting | **no** | |
| Texture pixels, USD/FBX | **no** (M5) | |
| Recent-projects list, persisted dock layout | **no** | layout is per session |

Anything in the "no" rows is shown disabled with the reason in its tooltip (see `REASON` in `src/ui/types.ts`) or omitted. There is no fabricated telemetry: the title-bar GPU / FPS / RAM pills and the status bar read the real telemetry object.

## Overlay spike (airspace)

The viewport is composition-hosted, not a child HWND. Evidence that RN controls composite above it: the vertical tool strip, snap pills and the Home page are drawn over the native viewport in `docs/evidence/` screenshots and receive real mouse input (`tools/test-input.ps1`).

## Baseline numbers

Taken before this change on the same machine (GTX 1660 Ti laptop, Windows 11): 41/41 in-app self-test, 59/59 real-input harness on the previous UI (see `docs/progress.md`). Idle behaviour: 0 frames over 2.2 s idle (render on demand).
