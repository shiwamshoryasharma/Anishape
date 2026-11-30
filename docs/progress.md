# Progress

Contract: `.idea/Anishape-Claude-Spec-01/CLAUDE.md` and files 01-07. Status values: NOT STARTED / IN PROGRESS / VERIFIED / BLOCKED. Last updated 2026-11-30. Nothing has been published from this work.

| Milestone | Status | Summary |
|---|---|---|
| M0 Audit | **VERIFIED** (two owner decisions open) | clones, SHAs, builds/tests, licenses, toolchain: [audit.md](audit.md) |
| M1 Native platform | **VERIFIED with owner waiver** (2026-11-30) | RNW Fabric component + native D3D12 viewport; the unverified items below were waived by the owner to start M2 |
| M2 Document | **VERIFIED** (2026-11-30; real-input harness 43/43, kill test, see M2 section) | C++ document, versioned command API, undo/redo, save/open/recovery, native gizmos |
| M3 CAD / mesh | **IN PROGRESS** (mesh import done and tested headless; app build + in-app import test pending; OCCT built, CAD not started) | see M3 section |
| M4 Robot | NOT STARTED | |
| M5 Materials / exchange | NOT STARTED | |
| M6 Simulation / API | NOT STARTED | |
| M7 Polish / performance | NOT STARTED | |
| M8 Package / release | NOT STARTED | |

M1's open items (real-input orbit/zoom, DPI other than 125 %, flyout capture, benchmarks) were **waived by the owner on 2026-11-30** to start M2; they remain unverified, not passed.

## M0 - Audit (VERIFIED)

Acceptance: commit SHAs, build commands/results, native screenshot, license decisions and ADRs.

- SHAs, remotes, ahead/behind, clean trees, per-repo install/lint/type/test/build results: [audit.md](audit.md) section 3. AnishapeGeometry: 26 test files / 160 tests pass; URDF-BUILDER-2.0 has no tests.
- Existing Windows code found and inventoried (section 2); baseline screenshot `docs/screenshot.png`, baseline run re-verified after M1 changes.
- License decisions and ADRs: [adr/](adr/).
- Open owner decisions: (1) authority to reuse/relicense AnishapeGeometry code (currently: no code copied); (2) retitle the already-published `v0.1.0-alpha.1` pre-release as an experimental prototype build.

## M1 - Native platform (IN PROGRESS)

### What exists

| Piece | Files |
|---|---|
| Standalone D3D12 renderer (no RNW dependency): DXGI adapter enumeration/selection, device, flip-free shared render target, grid/axes/boxes, selection outline, CPU ray pick, orbit camera, GPU timestamps, VRAM telemetry, device-removal recovery | `native/renderer/d3d12/Renderer.{h,cpp}` |
| D3D11 interop used to present into Microsoft.UI.Composition ([ADR-0002](adr/0002-composition-presentation.md)) | `native/renderer/d3d12/D3D11Interop.{h,cpp}` |
| RNW Fabric component `AnishapeViewport`, native module `AnishapeEngine` (adapters, telemetry, typed commands, events), render thread, pointer/keyboard routing | `native/bridge/ViewportComponent.{h,cpp}`, `windows/AnishapeStudio/*` |
| TypeScript wrapper + M1 lab screen | `src/native/*`, `src/ViewportLab.tsx` |
| Tests / tools | `native/renderer/tests/viewport_selftest.cpp`, `tools/test-native.ps1`, `tools/test-viewport-selftest.ps1` |

No WebView, no browser runtime, no Three.js in this path. The legacy Rust engine is not involved in `--viewport-lab`.

### Commands and actual results (2026-11-30, GTX 1660 Ti laptop, 125 % scaling)

```powershell
powershell -ExecutionPolicy Bypass -File tools/test-native.ps1          # headless native tests (CMake + Ninja + MSVC)
powershell -ExecutionPolicy Bypass -File scripts/build-windows.ps1       # engine + JS bundle + RNW host, packages dist\Anishape-win-x64
powershell -ExecutionPolicy Bypass -File tools/test-viewport-selftest.ps1  # real app, --viewport-lab --selftest, no input injection
```

Native headless test `viewport_selftest.exe`: **29 checks passed, 0 failed**. Covers: adapter enumeration (3 adapters, 1 selected hardware, software never selected), device/PSO/buffer creation, frame readback is non-uniform, CPU ray pick of three boxes and empty space, selection changes the image, orbit/zoom/pan, resize 960x540 to 640x360, device removal (`ID3D12Device5::RemoveDevice`) recovered once with scene and selection preserved, and the D3D12 to D3D11 shared-texture path (open, render, orbit, resize, device loss, rebuild). Evidence: `docs/evidence/m1-native-d3d12-offscreen.png`.

In-app test `test-viewport-selftest.ps1` (the real React Native app driving its own native commands): **15 checks passed, 0 failed**, 16 s. Real values: adapter `NVIDIA GeForce GTX 1660 Ti` reported by the native module (not hard-coded); pick of objects 1/2/3 returns 1/2/3 and empty space returns 0; **0 frames rendered over 2.2 s idle**; commands wake the renderer; an RN layout change resized the native target (525 to 656 px wide); the window was minimised and restored and rendering resumed; device removal was detected, recreated once, rendering continued. Peak working set of the single app process during the test: 198-202 MB.

Evidence of React Native overlays above the native viewport (buttons Menu/Iso/Front/Top/Frame/Ortho drawn over the D3D12 surface): `docs/evidence/m1-rn-overlay-over-native-viewport.png`.

### Acceptance matrix

| M1 requirement | State |
|---|---|
| Release build | VERIFIED (`scripts/build-windows.ps1`, Release x64) |
| Real hardware adapter selection + logs | VERIFIED (DXGI `EnumAdapterByGpuPreference(HIGH_PERFORMANCE)`, LUID/VRAM/driver/SM/binding tier reported) |
| Native cube/grid renders inside RNW | VERIFIED |
| Resize | VERIFIED (native + via RN layout) |
| Pick / selection | VERIFIED via ray test hook and native test; **one real mouse click** produced the expected selection event in an earlier manual run |
| Device recovery | VERIFIED (native test and in-app) |
| Minimise / restore | VERIFIED (in-app) |
| RN overlays above viewport | VERIFIED for always-visible buttons (screenshot). **Not verified:** the open flyout menu rendering over the viewport (same composition path, but not captured) |
| Mouse orbit / pan / zoom / Shift-pan / keyboard `F`, Home | **IMPLEMENTED, NOT VERIFIED.** A scripted real-input test was aborted on purpose: another application held the foreground and synthetic clicks would have hit it. Needs a manual pass or a harness that owns its own desktop |
| DPI 100/150/200 % | **NOT VERIFIED** (only 125 % available) |
| High contrast, hybrid-laptop explicit adapter override UI | NOT VERIFIED / not built |
| Pointer capture, focus rules | implemented (capture on press, release on up); not verified under drag-off-window |
| MSAA, depth-correct overlays, tessellated meshes | not in M1 scope; no MSAA yet (aliased lines) |

### Findings and deviations

- `Microsoft.UI.Composition` in WinAppSDK 1.8 has no swap-chain surface API and the compositor does not implement `ICompositorInterop2` (probe returned `E_NOINTERFACE`, 0x80004002). Presentation uses a D3D12 shared texture copied into a `CompositionDrawingSurface` through D3D11. Cost: one GPU copy per frame and a CPU wait for the D3D12 fence before the copy; no vsync present (frames are paced by a 120 fps cap). See [ADR-0002](adr/0002-composition-presentation.md).
- A D3D11 device that outlived a removed D3D12 device could not open the new shared texture (`E_INVALIDARG`); the D3D11/composition side is rebuilt on recovery.
- RNW 0.85 cannot be built (needs VS 18.6+). RNW 0.82.8 is pinned and built through MSBuild directly with a patched property sheet ([ADR-0001](adr/0001-rnw-pin-and-build.md)).
- `Compositor`-thread and render-thread ownership: only the render thread touches D3D; BeginDraw/EndDraw are called from the render thread, surface creation/resizing on the UI thread. Not yet stress-tested.

### Benchmarks (B0-B4 from the architecture spec): **NOT RUN**

Only these raw numbers exist, from the headless test (offscreen 960x540, 7 frames, includes CPU wait for the GPU): CPU frame 1.53 ms, GPU frame 0.020 ms, VRAM 16 MB used of a 5198 MB budget. They are smoke numbers for a 3-box scene, not benchmark results. No FPS, CPU %, 120 s / 3-repetition runs, p95 frame times or leak tests were performed.

## M2 - Document (VERIFIED)

### What exists

| Piece | Files |
|---|---|
| Authoritative document: UUID nodes (box/cylinder/sphere/frame), parent hierarchy, local TRS in SI units, material; validation (finite numbers, unit quaternions, cycles, names) | `native/core/Document.{h,cpp}`, `native/core/Json.h` |
| Versioned command API with `requestId`, `expectedRevision`, typed errors (`REVISION_CONFLICT`, `VALIDATION_ERROR`, `NOT_FOUND`, `HAS_DEPENDENTS`, `UNSUPPORTED`), diagnostics, events; reversible history; drag transactions (`history.begin/commit/rollback`); selection | `native/core/DocumentService.{h,cpp}`, [API.md](API.md) |
| `.anishape` v1: ZIP container with manifest + document, strict reader, atomic verified save, autosave/recovery | `native/persistence/*`, [FORMATS.md](FORMATS.md) |
| Native viewport integration: immutable snapshots -> renderer scene, selection owned by the document, native keyboard shortcuts (W/E/R/Q/X, Ctrl+Z/Y, Del, Esc, Ctrl+S), native gizmos (translate/rotate/scale, world/local, snapping) that commit ONE command per drag | `native/bridge/*`, `native/renderer/d3d12/Renderer.*` |
| RN workbench lab: outliner, inspector, toolbar, recovery and delete/discard confirmations | `src/ViewportLab.tsx`, `src/native/engine.ts` |
| Crash diagnostics (local log with symbolised stack) | `windows/AnishapeStudio/AnishapeStudio.cpp` -> `%TEMP%\anishape-crash.log` |

### Actual test results (2026-11-30, same machine)

| Suite | Result |
|---|---|
| `native/build/document_tests.exe` (headless) | **87 passed, 0 failed**: JSON strictness and bit-exact double round-trip (2000 random values), 5000 unique UUIDs, rpy math, stale-revision rejection, validation leaves the document untouched, cycle rejection, reparent keeps world transform, delete-with-dependents report + cascade + exact undo/redo (hash equality), 50-edit drag = 1 undo step, rollback, bounded history (limit 10 of 40), save/open exact round-trip, project still opens after being moved, **failed save leaves the previous file byte-identical and no temp file**, invalid document refused, 12 hostile-archive cases (truncation, bad CRC, `../`, absolute, backslash, `C:`, `a//b`, duplicate names, compressed entry, size limit, newer schema, wrong format id, zero scale, `1e999`, parent cycle, missing parent, non-unit quaternion, id mismatch), autosave never touches the user file, corrupt autosaves ignored, retention, document-to-render mapping |
| `native/build/viewport_selftest.exe` (D3D12, real GPU) | **44 passed, 0 failed** (29 from M1 + 15 new: cylinder/sphere/frame/rotated rendering, rotation-aware picking, gizmo draw, no drag from empty space, translate/scale/rotate drags with exact numeric results, world vs local space, snapping, cancel restores, one commit per drag) |
| `tools/test-viewport-selftest.ps1` (the real RNW app) | **41 passed, 0 failed**, ~17 s, 229 MB peak working set; passed 5 consecutive runs plus the final one. **One earlier run (the first after a rebuild) stopped reporting after its first check and was killed by the harness; not reproduced in 6 following runs, cause not found** |

Evidence: `docs/evidence/m2-native-gizmo.png` (translate gizmo over the selected box, rendered by the native renderer).

The in-app suite covers end to end: JS command -> C++ document -> immutable snapshot -> D3D12 scene; picking through the viewport selects in the document; gizmo drags (translate +0.5 m, rotate 90 degrees, scale 1.5x) arrive as one document command and one undo step; undo/redo restore exact values; stale revision rejected; dependents refused/cascade/undo; save, new, open round-trip with exact node data; missing file error keeps the open document; autosave listed, user file untouched, restore marks dirty, discard; device loss recovered with the document scene intact.


### M2 gap closure (2026-11-30) - real input, dialogs, kill tests

`tools/test-input.ps1` launches the real app (`--viewport-lab --inputtest`), takes the foreground, and injects **genuine** mouse/keyboard input with `SendInput`. The app only publishes screen positions and its state; the script decides pass/fail. Every injected event is guarded: the foreground window and the window under the cursor must belong to the app, otherwise the run aborts without injecting (this guard fired when an unrelated Chrome window sat on top of the app, and refused to click).

**43 passed, 0 failed**, repeated 3 times on the final build (plus earlier runs that found and fixed real bugs, below). Covers: click pick and clear; wheel zoom; middle-drag orbit; right-drag pan; Home; F (framing a zoomed-out, off-centre camera back to the scene centre); keys W/E/R/Q/X; real drags of the translate X handle (one undo step), Z rotation ring (0.297 sine = about 0.6 rad) and scale handle; Ctrl+Z / Ctrl+Y; Esc cancelling a drag in flight (the press was proven to have started a drag first); Delete + undo; toolbar buttons (Box, Undo, Redo, E Rotate, Q Select, New, Discard, Open...); outliner row click; typing 1.25 into the Position X field; Ctrl+S opening the native Save dialog, cancelling it (nothing changes), saving through it, then New -> confirmation -> Open dialog restoring the nodes exactly; autosave within 40 s, hard `Kill()` of the process, restart showing the recovery offer, Restore bringing back the unsaved node.

Bugs the real input found (all fixed): keyboard shortcuts never fired because the viewport never took keyboard focus (now `TryFocus()` on press); mouse wheel zoom did nothing (`GetCurrentPoint(0)` instead of the view tag); the inspector panel took half the window (RN `ScrollView` default `flexGrow`); header text overlapped the caption buttons; `FrameAll` clipped objects in narrow/portrait viewports (now fits the narrower field of view; native test added for portrait/landscape/square). One earlier harness run failed the Discard/Open steps and the next 4 runs passed; cause not identified (likely a timing issue in the harness's UI Automation click), so it counts as an unexplained flake.

`native/build/save_kill_test.exe` (hard `TerminateProcess` of a writer saving a 2000-node project in a loop, 60 kills at random moments, 47 of them with a temp file in flight): **the project file was valid after all 60 kills**, never torn or empty; a normal save afterwards succeeds and now removes the orphaned `*.tmp-*` files killed writers leave behind (new behaviour, tested).

Stalled in-app self-test: 8 consecutive further runs passed (14 in a row since the one stall); still **unexplained, not reproduced**.

All test output now goes to `<repo>\.testtmp` (git-ignored) via `tools/test-env.ps1` (TEMP/TMP and `ANISHAPE_RECOVERY_DIR`), because the owner's system drive is short of space; nothing from the test scripts is written to drive C. The app's own crash log and default autosave directory still use `%TEMP%` / `%LOCALAPPDATA%` for normal (non-test) runs.

Still unverified in M2: DPI other than 125 % (waived with M1), high-contrast, large-document scale, other GPUs.

### Acceptance (spec 06: round-trip and stale-command tests, delete dependencies, crash-safe save)

| Requirement | State |
|---|---|
| Commands, revisions, entity IDs, selection | VERIFIED (native + in-app) |
| Undo/redo | VERIFIED (history, drag transactions, bounded memory) |
| Save / open | VERIFIED (exact round-trip, relocation, atomic replace) |
| Stale-command tests | VERIFIED |
| Delete dependencies | VERIFIED |
| Crash-safe save | VERIFIED for write failure/locked destination and verify-before-replace. VERIFIED for process kill mid-write (60 kills, see gap closure). **Not tested:** power loss |
| Recovery | VERIFIED for autosave listing/restore/discard and corrupt-file handling. VERIFIED end to end: autosave, hard kill, restart offers recovery, Restore (real clicks) |

### Not verified in M2 (be explicit)

- Real pointer routing to gizmos (press on a handle, drag, release) and the native keyboard shortcuts: the gizmo logic and the commit path are tested through the same renderer/document functions, but no synthetic or manual mouse/keyboard session was run (foreground-focus constraint, see M1).
- The workbench UI controls (toolbar buttons, numeric fields, confirmations) type-check and render, but were not clicked; the equivalent commands are what the self-test exercises.
- Native Open/Save dialogs (`IFileDialog`) were not opened; the self-test uses explicit paths.
- Large documents: picking is O(n) over bounds, the snapshot copies the whole document per commit; no scale test beyond a handful of nodes.
- Gizmo lines are 1 px wide and small; usable but not polished (M7).
- Document persistence stores primitives and hierarchy only. Meshes, assets, materials beyond colour/roughness/metallic, robot joints and CAD features arrive with M3-M5.

### Findings

- Selection is deliberately **not** part of undo history; it is document-service state with its own event.
- A failing command restores the whole document (copy-on-execute), so partial edits cannot leak.
- `ReplaceFileW` fails cleanly against an exclusively locked destination; the temp file is removed.
- RNW sends `Origin: http://127.0.0.1:...`-style headers to its own WebSocket (legacy engine only); unrelated to the C++ path.
- ZIP: only stored entries are written and read, so malicious compression ratios cannot occur; interoperability with other tools that expect deflate is untested.


## M3 - CAD / mesh (IN PROGRESS, checkpoint 2026-11-30 end of day)

### Done and tested (headless, this machine)

| Piece | Files | Evidence |
|---|---|---|
| Content-addressed mesh asset (SHA-256 of geometry+materials, strict serializer/reader, limits) | `native/core/Mesh.*`, `Sha256.h` | `mesh_tests` |
| Importers: STL (binary/ASCII), OBJ+MTL, glTF 2.0/GLB, COLLADA (own XML reader that refuses DOCTYPE entities); unit + up-axis conversion, node transforms baked, materials (colour, alpha, roughness, texture *path only*), path-escape and network refs refused | `native/io/*` | `mesh_tests`: **55 checks, 0 failed**, incl. hostile files; the owner's **35 real DAE files import (2.33 M triangles, 9.8 s, 440 MB peak)** and **22/22 DAE+STL pairs agree in size per axis** (21/22 also in position; `printer3dp/body` DAE vs STL differ by a 180 degree rotation in the assets themselves, the DAE node matrix is identity) |
| `scene.import` command: staged (parsed OUTSIDE the document lock), merged in ONE transaction (one undo step), failed import changes nothing, shared assets deduplicated, root frame for multi-mesh files | `native/core/DocumentService.cpp` | `document_tests` **112 passed, 0 failed** (25 new) |
| `.anishape` v1 now embeds `assets/<sha256>.mesh`, verified on open (tampered or missing asset refused); unreferenced assets are not written | `native/persistence/Project.cpp`, `docs/FORMATS.md` (not yet updated) | `document_tests` |
| Renderer: zero-copy mesh upload, per-material draw, triangle-exact picking, bounds outline, framing, re-upload after device loss | `native/renderer/d3d12/Renderer.*`, `native/bridge/SceneBuild.cpp` | `viewport_selftest` (mesh section, all pass) |
| UI: `Import...` button + native file dialog, async import (`docCommandAsync`), mesh inspector, busy indicator | `src/ViewportLab.tsx`, `src/native/engine.ts`, `native/bridge/*` | type-checks; **not yet run** (see below) |
| Real-input harness steps for import (dialog, pick, gizmo, undo/redo, real LIDAR.dae) | `tools/test-input.ps1` | **written, not yet run against a successful build** |
| `native/build/mesh_info.exe <file> [unitScale] [Y|Z]` developer tool | `native/tests/mesh_info.cpp` | |

Also fixed today: `FrameAll` for narrow viewports; the process-kill test was repaired (its baseline save had been lost), and across 240+ hard kills `ReplaceFileW` never lost the file, so it stays.

### NOT done / NOT verified (be explicit)

- The last app build failed on `_CRT_SECURE_NO_WARNINGS` in the new importer sources (the fix is in, **not rebuilt**). So the app in `dist\` is the pre-import build; the in-app import harness steps and `tools/test-viewport-selftest.ps1` have **not** run on the import code.
- Textures: only the texture *path* is kept; pixels are not decoded or drawn (M5). Transparency is stored but drawn opaque. Skinning/morphs ignored. USD/FBX/STEP are not imported.
- **OCCT** is built (`D:\Project\29-Nov-2026\Anishape\deps`, vcpkg `opencascade 8.0.1`, triplet `x64-windows-release`, 7.8 GB, everything on D) but **no CAD code exists yet**: no sketch/extrude, primitives as B-rep, rebuild, feature tree, STEP import/export, STEP/STL equivalence, invalid-sketch diagnostics, dimensioned part fixture. These are the remaining M3 acceptance items.
- `docs/FORMATS.md` and `docs/API.md` still describe pre-M3 behaviour (need `scene.import`, `assets/`, mesh nodes, 4096-entry limit).
- The reported legacy bug "import collision" is only addressed structurally (staged single-transaction import); URDF/URDF-USD conversion is M4/M5.
- Nothing has been pushed or released; no `v0.1.0-alpha.2` exists yet.

### Resume here tomorrow

1. `powershell -ExecutionPolicy Bypass -File scripts/build-windows.ps1`, fix any compile error in the new sources, then run `tools/test-native.ps1`, `tools/test-viewport-selftest.ps1`, and `powershell.exe -ExecutionPolicy Bypass -File tools/test-input.ps1` (takes the foreground ~1.5 min, do not type meanwhile); fix what the import steps find.
2. OCCT integration: add `find_package`-style hookup (`-DCMAKE_TOOLCHAIN_FILE` or direct include/lib dirs under `deps\installed\x64-windows-release`), copy the OCCT DLLs next to the app, then primitives/sketch/extrude, tessellation to `MeshAsset`, STEP/STL export+import, diagnostics, tests (ADR needed: OCCT LGPL-2.1 + exception, dynamic linking, notices).
3. Update FORMATS/API docs, license/notices, then the gates for another alpha pre-release (owner asked for it; see release checklist in spec 06) and publish as `v0.1.0-alpha.2` pre-release with honest notes.

Dependency location rule: nothing on drive C (see `tools/test-env.ps1`; vcpkg caches are under `deps\`). To rebuild OCCT: `powershell -File D:\Project\29-Nov-2026\Anishape\deps\build-occt.ps1`.

## Backlog from the owner's reports

Tracked in [audit.md](audit.md) section 2. Status after M2: **gizmos - done in the C++ viewport** (translate/rotate/scale, world/local, snapping, one undo step per drag; the legacy prototype still has none). **Import placement/collision** - the document already has transactional, revisioned commands, but importers arrive in M3/M4 (staged document merged in one transaction, collision geometry as separate shapes). **DAE rendering** - M3 mesh import/M5 materials. **URDF to USD with textures** - M5. None of these are patched in the Rust prototype. If you want the prototype patched sooner, say so and I will treat that as a separate task.

## Architectural decisions

[adr/](adr/) - 0001 RNW pin and build path; 0002 composition presentation; 0003 legacy Rust engine; 0004 reference repos and licensing; 0005 shader compilation; 0006 build system; 0007 document core.

## Remaining work (next)

1. Close the M2 unverified items: a manual or harness-owned-desktop pass for real mouse/keyboard on gizmos and shortcuts, native file dialogs, start-up recovery offer after a forced kill, a mid-write kill test.
2. Find the cause of the single stalled in-app self-test run.
3. Decide the dependency manager (vcpkg is not installed) before M3 (OCCT); then M3: mesh import (STL/OBJ/glTF/DAE with materials) as staged transactions, native OCCT sketch/extrude.
