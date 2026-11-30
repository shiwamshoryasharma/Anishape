# Progress

Contract: `.idea/Anishape-Claude-Spec-01/CLAUDE.md` and files 01-07. Status values: NOT STARTED / IN PROGRESS / VERIFIED / BLOCKED. Last updated 2026-11-30. Nothing has been published from this work.

| Milestone | Status | Summary |
|---|---|---|
| M0 Audit | **VERIFIED** (two owner decisions open) | clones, SHAs, builds/tests, licenses, toolchain: [audit.md](audit.md) |
| M1 Native platform | **IN PROGRESS** (core gate passed, 4 acceptance items unverified) | RNW Fabric component + native D3D12 viewport working in the real app |
| M2 Document | NOT STARTED | |
| M3 CAD / mesh | NOT STARTED | |
| M4 Robot | NOT STARTED | |
| M5 Materials / exchange | NOT STARTED | |
| M6 Simulation / API | NOT STARTED | |
| M7 Polish / performance | NOT STARTED | |
| M8 Package / release | NOT STARTED | |

M2 must not start until the M1 items below are closed or explicitly waived by the owner.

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

## Backlog from the owner's reports

Tracked in [audit.md](audit.md) section 2 (import collision, DAE rendering, URDF to USD with textures, gizmos). They are scheduled into M2-M5 for the C++ engine, not patched in the Rust prototype. If you want the prototype patched sooner, say so and I will treat that as a separate task.

## Architectural decisions

[adr/](adr/) - 0001 RNW pin and build path; 0002 composition presentation; 0003 legacy Rust engine; 0004 reference repos and licensing; 0005 shader compilation; 0006 build system.

## Remaining work (next)

1. Close the unverified M1 items (real-input pass, DPI, flyout capture) or get a waiver.
2. M2: C++ document (UUID entities, revisioned command bus, undo/redo, save/open/recovery), gizmos, import as one transaction. The `Renderer` scene (3 hard-coded boxes) must be replaced by snapshots from the document.
3. Decide the dependency manager (vcpkg is not installed) before M3 (OCCT).
