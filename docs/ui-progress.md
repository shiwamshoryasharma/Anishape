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


---

# Alpha.3 preview 1 (V3 contract), 2026-12-01

Contract: `Anishape-Workbench-V3-Claude.md`. Audit: [`workbench-v3-audit.md`](workbench-v3-audit.md). Release notes: [`releases/v0.1.0-alpha.3.md`](releases/v0.1.0-alpha.3.md).

**Owner feedback taken:** the concept images were mood and feature direction, not a layout to copy. The shell was redone as a conventional desktop application (menu bar, flat viewport, text-tab docks, compact controls, the V3 "Precision Studio" palette) instead of reproducing the concept board.

## Delivered

| Item | Evidence |
|---|---|
| URDF import: parser, graph validation, resolver (relative, `package://`, `file://`, drive/UNC with permission), mesh decode, one undo step, report | `native/tests/urdf_tests.cpp`: contract fixture FK numbers, failure modes, resolver cases, owner's real robots (AMR, CNC, printer x2, Yaskawa x3 + pedestal all `ready`, up to 1.6 M triangles) |
| Joint preview (`robot.joint.set`, limits, one undo step) | unit tests + real-input harness (type an angle, link moves, Undo) |
| Real-asset finding | `YaskawaGP12.urdf` and `pedestal.urdf` are xacro-**expanded** files that keep `xmlns:xacro`; a first version of the Xacro check refused them. Fixed (detection by use, comments ignored) and covered by tests. |
| Menu bar, command registry, nested context menus (object / background), welcome surface | real-input harness: right-click selects the target, no camera pan, Duplicate acts on it, background menu clears selection, outside click dismisses |
| Installer (`scripts/build-installer.ps1`, IExpress, per-user, silent `/Q`) | silent install into a test folder, installed exe identical to the build, Start Menu + Apps & features entries, in-app self-test 41/41 **on the installed copy**, silent uninstall leaves nothing |
| Updater (`native/bridge/Updater.cpp`, `native/core/Update.h`): GitHub releases feed, version ordering, SHA-256 verification | 11 unit checks (ordering, draft/prerelease filtering, only installable+checksummed releases, only https GitHub hosts, strict hash file); real request to the feed via `update_net check` |

## Test results (development machine)

| Suite | Result |
|---|---|
| `tools/test-native.ps1` | 6 of 6 suites pass |
| In-app self-test, installed copy | 41 of 41 |
| `tools/test-input.ps1` (real input) | 71 of 71 on the final run (earlier runs on the new shell failed 2 to 7 steps while three test-side problems and two app bugs were found and fixed, below) |

**Updater, verified against the published release:** `update_net download 0.1.0-alpha.2 <dir>` found alpha.3, followed GitHub's redirect to the asset CDN, downloaded the 43 MB installer and its SHA-256 matched the `.sha256` asset and the local build. Two bugs found by doing exactly that and fixed before the final assets were uploaded: the redirect's signed query string was dropped, and the 8 s connect timeout was too short for the asset CDN on this network (27 s end to end). GitHub's release list can also lag a few seconds behind a publish, so a check right after publishing may say "up to date".

Found by running the app: `accessibilityValue` with non-integer numbers makes React Native Windows throw while drawing the slider, which blanked the whole window; fixed, and every dock panel now sits in an error boundary that shows the error instead of blanking the window. A click on the native viewport did not dismiss an open menu (clicks on the composition surface bypass RN's dismiss layer); the native side now reports the press.

## Not done (V3 blockers, in contract order)

- **V3-2 native multi-window spike was not started.** No second top-level window, no second viewport, no docking drag/tab/split/float, no multi-monitor layouts, no saved layouts. These are P0 in the contract: **Alpha.3 is therefore not complete.**
- Sketch constraints and mouse-driven sketching, sweep / loft / shell / pattern, mesh editing, assembly mates, authoring links/joints, collision/inertia, physics, scripting. (Feature history with rollback, fillet / chamfer / revolve / booleans, scene export to USD / glTF / URDF / OBJ / STL and SVG / DXF drawings arrived in alpha.4; see docs/releases/v0.1.0-alpha.4.md. Their UI was type-checked and its generators were checked against the real kernel, but the new Features panel and export buttons were not clicked in the running app: only headless tests were run in that session.)
- Menu keyboard navigation, recent projects, clipboard, multi-selection.
- Not verified: the update **install** step on a machine that has an older version installed (the download and checksum check was verified end to end, see below); DPI other than 125 %, high contrast, reduced motion, other GPUs, a clean machine, the interactive installer wizard beyond rendering the form, performance benchmarks.
- The original "URDF import fails" report could not be tied to a cause (no failing file was supplied).

## alpha.5: one studio (redesign)

The eight workspaces, the workspace tab strip and the per-workspace toolbars are gone. There is one environment: a tool rail on the left (Transform, Create, CAD, Robot, Surface groups; gated tools say why), the scene outliner, one viewport, and one right dock whose tabs (Properties, Features, Material, Joint) follow the selection (a part opens its Features, a robot link its Joint). The bottom dock holds Nodes (the material graph editor), Console, Diagnostics, Jobs and Assets. The menu bar is File, Edit, View, Create, Tools, Window, Help; quick actions (new, open, save, import, undo, redo) sit in the same row. The old `tools/test-input.ps1` harness drove the workspace tabs and is out of date for this shell.
