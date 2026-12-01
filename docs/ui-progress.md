# UI redesign progress

Contract: `Anishape-UI-Redesign-Implementation.md` (2026-12-01). Audit and source map: [`ui-audit.md`](ui-audit.md). Screenshots: `docs/evidence/ui/`.

**Status: UI-0 to UI-5 implemented in the native workbench; UI-6 partly; UI-7 partly. Nothing committed or released yet.**

## What changed for the user

- Plain `AnishapeStudio.exe` now starts the **native workbench** (it used to start the alpha-1 studio). `Anishape-Legacy.cmd` / `AnishapeStudio.exe --legacy` start the old studio; Home and the settings menu have an "Open the legacy studio" button (it starts a separate process).
- New shell: title bar (logo symbol + live wordmark, project name with unsaved mark, real GPU / FPS / RAM readouts), 8 workspace tabs, contextual toolbar per workspace with a real command search, utility rail, left dock (Scene / Features / Layers), right dock (Inspector / Joint / Physics / Material), bottom dock (Timeline / Console / Diagnostics / Jobs / Assets), 24 dip status bar. Docks have draggable splitters, collapse, and "Reset layout".
- The move gizmo is the default tool, so a click on an object shows it immediately (the original bug report). Keyboard shortcuts keep working after toolbar clicks and native dialogs because the viewport takes keyboard focus back.
- New commands: duplicate (with children), hide/show, frame selected, grid toggle, snap steps, view presets, `1/3/7/0` views, `Ctrl+D/N/O/I`.

## Before / after

| | Screenshot |
|---|---|
| Before (what plain `AnishapeStudio.exe` started) | `evidence/ui/before-legacy-studio.png` |
| After: Model, selected box with gizmo | `evidence/ui/after-model-selected-gizmo.png` |
| After: Home, Mesh, Assembly, Materials, Simulate, Script, Files | `evidence/ui/after-<workspace>.png` |
| After: Features menu showing gated commands with reasons; settings menu | `evidence/ui/after-features-menu.png`, `after-settings-menu.png` |

## Capability matrix (what is real, what is gated)

| Control | State |
|---|---|
| Select / Move / Rotate / Scale, snap, world/local, camera views, ortho, grid, frame | working |
| Box, cylinder, sphere, axes frame, parametric plate (needs the OpenCascade build) | working |
| New / Open / Save / Save as / Import (STL, OBJ, glTF, DAE, STEP) / Export STEP, STL / Undo / Redo / Duplicate / Delete / Hide | working |
| Outliner: tree, expand/collapse, search, indent guides, visibility, selection sync | working (virtualised list; no lock or layers: the document has neither) |
| Inspector: transform, dimensions, mesh info, material (colour, hex, roughness, metallic) | working |
| Console, Diagnostics, Jobs, Assets panels | working on real data (jobs: import/export with real duration; no cancel) |
| Add Link / Add Joint / Validate, Joint tab | disabled, reason "robot links and joints are not in this build (M4)" |
| Run / Pause / Step / Reset, Physics tab, Timeline content | disabled or empty state: no physics engine (M6) |
| Run script | disabled: no scripting |
| Import texture | disabled: texture pixels not loaded (M5) |
| Sketch, Revolve, Sweep, Loft, Fillet, Chamfer, Boolean | disabled in the Features menu with the reason |
| Wireframe, layers | disabled with the reason |
| Navigation cube | **not implemented** (view buttons instead) |
| Recent projects, dock layout saved between sessions | **not implemented** |

No telemetry is invented: GPU, FPS (0 shown as "idle": the renderer is on-demand), RAM (process private bytes), VRAM and frame times come from the engine.

## Tests (this machine: GTX 1660 Ti laptop, 125 % scaling)

| Suite | Result |
|---|---|
| `tools/test-native.ps1` (document 115+, importers, CAD, GPU, kill-during-save) | 5 of 5 suites pass |
| `tools/test-viewport-selftest.ps1` | 41 of 41 |
| `tools/test-input.ps1` (real mouse, keyboard, native dialogs) on the redesigned UI | 62 of 62 on the final run; see "Flaky" below |

New harness checks: a plain click shows the move gizmo; switching through all eight workspaces keeps node count, selection, camera and revision and never recreates the renderer; a gated command (Simulate > Run) does nothing.

**Flaky.** Earlier runs of the harness on the new UI failed 1 to 4 steps in different places. Causes found and fixed: the camera reframing after an import while the test already had pixel positions, the redo not having reached the renderer when handles were probed, and the test clicking a label that shares a button's name. One run failed "an invalid width is rejected" and the next run passed it; the cause was not found.

**Bugs found by looking at the running app and fixed.** The Home page was drawn over by the viewport overlays. The settings button sat in the window's drag region and ignored clicks (moved below it; interactive controls in the title band are therefore not supported yet). One capture showed a black viewport with `OpenSharedResource1 failed (0x887A0005)`: the D3D11 side of the presentation path was lost while the D3D12 device was fine and was never rebuilt. The code now rebuilds it and retries once; **that fix has not been exercised against the real fault** (it did not reproduce on demand), only the normal path was re-run.

## Not done (blockers and gaps)

- **Robot authoring is not in the new shell.** The alpha-1 studio has links, joints, a simulate tab and textures; the workbench cannot show or open them. Switching the default launch to the workbench is a regression for anyone who wants to author URDF today. Reverting is one line (`lab` in `windows/AnishapeStudio/AnishapeStudio.cpp`). Porting is milestone M4/M5.
- The original "gizmo on click fails" report was about the studio the owner was running; the studio's own gizmo code was not changed.
- Not tested: DPI other than 125 %, high contrast, reduced motion, contrast ratios (tokens follow the contract palette; no measurement), 1024 dip width (the rail hides below 1100 dip and the left dock below 900 dip; not exercised), real splitter drags and dock collapse by automated test, other GPUs.
- Not built: persisted layout, navigation cube, wireframe, motion/animation, logo art for launch, a Segoe Fluent Icons fallback for Windows 10 (the icon font is a Windows 11 font).
- Performance: no before/after benchmark was run. Spot readings during the tests: CPU frame 1.6 to 1.8 ms, private bytes 214 to 273 MB, VRAM 34 to 45 MB on the 3-object scene.
- Release: nothing was committed, tagged or published.
