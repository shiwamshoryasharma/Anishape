<div align="center">

<img src="docs/logo.svg" width="96" alt="Anishape logo" />

# ANISHAPE

**Design it. Rig it. Simulate it.**
A GPU-native 3D design, robotics and simulation studio for Windows.

[![Release](https://img.shields.io/github/v/release/shiwamshoryasharma/Anishape?include_prereleases&style=flat-square&color=4cc9f0&label=alpha)](https://github.com/shiwamshoryasharma/Anishape/releases)
[![License: MIT](https://img.shields.io/badge/license-MIT-7c5cff?style=flat-square)](LICENSE)
[![Platform](https://img.shields.io/badge/platform-Windows%2010%2F11%20x64-0d111b?style=flat-square&logo=windows&logoColor=white)](#install)
[![UI](https://img.shields.io/badge/UI-React%20Native%20Windows-43e0a0?style=flat-square&logo=react&logoColor=black)](#architecture)
[![GPU](https://img.shields.io/badge/GPU-DX12%20%C2%B7%20Vulkan%20%C2%B7%20CUDA-76b900?style=flat-square&logo=nvidia&logoColor=white)](#gpu-first-by-design)

<br />

<img src="docs/screenshot.png" alt="Anishape studio" width="920" />

</div>

---

## What is Anishape?

Anishape is one workspace for the whole path from a **shape** to a **moving robot**:
CAD-style modelling, Maya/Blender-style scene editing, and Gazebo/Isaac-style
simulation, without writing XML by hand.

You build links in 3D, attach joints with a click, tune materials, and drive the result from
the UI or from your own scripts over a local API. When you are done, export to the formats
your pipeline already uses.

> **Alpha 4 preview (`0.1.0-alpha.4`): an experimental, partial build.** Smooth-shaded, flicker-free 3D; URDF import with **export to USD, glTF, URDF, OBJ and STL**; parametric CAD with a feature history (sketch, extrude / cut, revolve, fillet, chamfer, booleans, rollback, suppression), STEP I/O and SVG / DXF **drawings**. Docking, multi-window / multi-viewport and sketch constraints are **not** in this build. Alpha.3 installs cannot self-update (fixed in alpha.4): install this one by hand once. See [docs/releases/v0.1.0-alpha.4.md](docs/releases/v0.1.0-alpha.4.md) for what was checked and what was not.
>
> **Earlier: alpha 3 preview 1 (`0.1.0-alpha.3`): an experimental, partial build** with the first installer, URDF robot import and a standard desktop layout (docking and multi-window are **not** in it; see [the release notes](docs/releases/v0.1.0-alpha.3.md)).
>
> **Earlier: alpha preview 2 (`0.1.0-alpha.2`).** It contains the first
> milestones (M0-M3) of the rewrite as a **native workbench** (`Anishape-Workbench.cmd`) next to the
> legacy alpha-1 studio (`AnishapeStudio.exe`). The workbench is a real React Native Windows app with a
> native DirectX 12 viewport, a C++ document engine, undo/redo, crash-safe save, native gizmos, mesh import
> and a parametric CAD kernel; robot building, simulation, textures and an installer are **not** in it yet.
> See [What is new in alpha 2](#what-is-new-in-alpha-2) and [Status](#status-what-works-and-what-does-not).

## Highlights

| | |
| :-- | :-- |
| **3D URDF authoring** | Build links with primitives or imported meshes, set parents, joint type, axis, limits and mass in a visual inspector, then export a valid URDF with meshes. |
| **Native GPU renderer** | A Rust + wgpu engine renders through **DirectX 12** (Vulkan fallback) on your best GPU, with a procedural animated background and a PBR-style shader. |
| **GPU 0 first** | NVIDIA Optimus / AMD PowerXpress hints plus a Windows high-performance preference make laptops use the dedicated GPU; on a desktop the viewport lives entirely on the discrete card. |
| **CUDA detected** | The engine loads the CUDA driver at runtime (no toolkit required) and reports device, compute capability and VRAM, so the compute budget is ready for the simulation parts. |
| **Light footprint** | Render-on-demand, vsync-paced loop, frame cap (default 120), MSAA that sheds itself under load. Measured engine working set is about 240 MB. |
| **Scriptable** | A local WebSocket API drives joints from Python, C++, ROS bridges or anything else. |
| **Open formats** | `.anishape`, URDF, STL, OBJ, glTF/GLB, DAE, USDA today; STEP, FBX and binary USD are on the roadmap. |

## What is new in alpha 2

<img src="docs/evidence/m3-import-and-cad.png" alt="A 317,000-triangle robot body imported from COLLADA in the native workbench" width="760" />

*A real robot body (`body.dae`, 317,762 triangles, 10 materials) imported into the native viewport.*

Run `Anishape-Workbench.cmd` (or `AnishapeStudio.exe --viewport-lab`):

- **Native GPU viewport inside React Native Windows** (DirectX 12 on your hardware GPU, composition-hosted so
  React Native menus and overlays draw above it; no WebView, no browser rendering).
- **One C++ document** with a versioned command API (revision-checked commands, undo/redo, selection, drag
  transactions), `.anishape` save/open with atomic verified writes, autosave and crash recovery.
- **Gizmos**: translate / rotate / scale, world or local, one undo step per drag.
- **Mesh import**: STL, OBJ, glTF/GLB and COLLADA (`.dae`, including the units, up-axis and material handling that
  broke the alpha-1 importer), imported off the UI thread as one undoable step and placed beside what is already there.
- **Parametric CAD** on OpenCascade: sketch rectangles, circles and polygons (with holes), extrude, edit the
  dimensions and the part rebuilds; invalid sketches are rejected with the exact reason; STEP and STL export, STEP import.
- **Tested on real input**: a harness drives the real app with genuine mouse and keyboard events, native file dialogs
  and a forced process kill; see `docs/progress.md` for the actual results and for everything that is still unverified.

## Install

1. Download `Anishape-Setup-0.1.0-alpha.4-win-x64.exe` from the [latest release](https://github.com/shiwamshoryasharma/Anishape/releases), check its SHA-256 against the `.sha256` asset, and run it (per-user, no administrator rights, you choose the folder). A portable `.zip` is attached too.
2. Start **Anishape** from the Start menu. `AnishapeStudio.exe` opens the native workbench; `AnishapeStudio.exe --legacy` (Start menu: "Anishape (legacy URDF studio)") opens the alpha-1 studio.
3. **Updates:** the app checks this repository's releases after start (Help > Check for updates...; the automatic check can be switched off). A newer release with an installer shows an *Install and restart* banner; the download is verified against the release's SHA-256 file first. See `docs/releases/v0.1.0-alpha.3.md`.

**Requirements**

- Windows 10 (1809+) or Windows 11, x64
- A DirectX 12 capable GPU (NVIDIA recommended for the CUDA readout)
- [Windows App Runtime 1.8](https://learn.microsoft.com/windows/apps/windows-app-sdk/downloads) (x64). It ships with current Windows 11 updates and many apps.

The alpha is **unsigned**, so SmartScreen may warn you the first time. Choose *More info → Run anyway*.

## Using it

| Tab | What it is for |
| :-- | :-- |
| **Model** | Add box, cylinder, sphere and frame links; duplicate, delete; edit position, rotation, size and material. |
| **Assembly** | Pick a parent, choose `fixed / revolute / continuous / prismatic`, set axis and limits, set mass. Export URDF. |
| **Simulate** | Joint sliders, a joint demo, performance controls and the script API. |
| **Textures** | Colour swatches plus roughness and metallic. |
| **Files** | New / Open / Save `.anishape`, Import, and one-click Export for every supported format. |

**Viewport:** drag to orbit, Shift-drag / right-drag / middle-drag to pan, wheel to zoom,
click to select, `F` frame, `1` `3` `7` front / right / top, `Home` iso, `Del` delete.

### Drive it from a script

The engine listens on `ws://127.0.0.1:9477` (loopback only; browser origins are rejected).

```python
from websocket import create_connection
import json, math, time
ws = create_connection("ws://127.0.0.1:9477")
while True:
    t = time.time()
    ws.send(json.dumps({"t": "joints", "values": {"link1": math.sin(t), "link2": 0.8 * math.sin(2 * t)}}))
    time.sleep(1 / 60)
```

Values are radians (metres for prismatic joints) and are clamped to the joint limits.
See [`examples/drive_joints.py`](examples/drive_joints.py).

## File formats

> The table below is the **legacy studio's** I/O. The formats of the new native workbench (and what each one loses) are in [`docs/FORMATS.md`](docs/FORMATS.md).

| Format | Import | Export | Notes |
| :-- | :--: | :--: | :-- |
| `.anishape` | ✅ | ✅ | Native project: scene graph, joints, materials and embedded meshes (JSON, versioned). |
| **URDF** | ✅ | ✅ | Links, joints, limits, mass, materials, `package://` and relative mesh paths. Exports meshes as STL beside the file. |
| **STL** | ✅ | ✅ | ASCII and binary in, binary out. |
| **OBJ** | ✅ | ✅ | Triangulated; normals kept when present. |
| **glTF / GLB** | ✅ | ✅ (GLB) | Scene transforms baked in, Y-up converted to Z-up. Textures are not loaded yet. |
| **DAE (Collada)** | ✅ | ✅ | Triangles and polylists; units and up-axis honoured. |
| **USD** | ✅ (`.usda` text) | ✅ (`.usda`) | Mesh prims only; prim transforms and binary `.usdc/.usdz` are not read yet. |
| **STEP** | 🛣️ | 🛣️ | Needs a B-rep kernel (OpenCascade, as in the AnishapeGeometry prototype). |
| **FBX** | 🛣️ | 🛣️ | Planned. |

## GPU-first by design

- **Adapter choice.** At start-up the engine lists every DX12 and Vulkan adapter that can present,
  ranks them (discrete NVIDIA, discrete AMD, other discrete, integrated) and picks the best one.
  The chosen adapter and backend are shown in the title bar and status bar.
- **Laptops.** The engine exports `NvOptimusEnablement` and `AmdPowerXpressRequestHighPerformance`,
  and registers a *High performance* preference for its own exe in Windows Graphics settings, so
  hybrid laptops run it on the dedicated GPU (GPU 0).
- **Light GPU load.** The loop renders only when something changed, falls back to a 24 fps ambient
  tick for the background effect, uses one instanced draw per mesh, a single pass, 32-bit depth and
  no shadows. That leaves compute headroom for the simulation parts.
- **Frame rate.** Default cap is 120 fps (60 / 120 / 240 / uncapped selectable). If the frame rate
  drops under 55 fps while you work, MSAA steps down (4x → 2x → 1x) and returns when there is headroom.
- **CUDA.** The CUDA driver API is bound dynamically via `cudarc`; the app starts fine without it.

## Architecture

```mermaid
flowchart LR
  subgraph UI["React Native for Windows (UI process)"]
    A["Ribbon · Outliner · Inspector<br/>Hermes JS, native-driver animation"]
  end
  subgraph ENG["anishape-engine.exe (Rust)"]
    S["Scene graph + joints"] --> R["wgpu renderer<br/>DX12 / Vulkan"]
    S --> IO["Importers / exporters"]
    C["CUDA probe"]
  end
  A <-- "ws://127.0.0.1:9477 (JSON)" --> S
  R -- "owned borderless window<br/>placed over the viewport slot" --> A
  X["Your scripts / ROS bridge"] <-- "same WebSocket API" --> S
```

- The **UI** is React Native for Windows (WinAppSDK host, frameless web-style layout, system caption buttons kept).
- The **engine** is a separate native process. It owns the scene, runs all file I/O and renders on the GPU into
  its own borderless window that follows the UI's viewport slot, so the heavy path never goes through JavaScript.
- The UI never touches the GPU; the engine never touches UI state. Both sides speak the same JSON API that scripts use.
- The engine exits when the UI closes (job object) and refuses WebSocket connections that carry a browser `Origin`.

```
anishape/
├─ App.tsx, src/            React Native UI
├─ engine/                  Rust engine (scene, renderer, I/O, CUDA probe)
├─ windows/                 React Native Windows host (C++/WinRT)
├─ scripts/                 build + RNW patch scripts
└─ examples/                API examples
```

## Build from source

```powershell
git clone https://github.com/shiwamshoryasharma/Anishape.git
cd Anishape
powershell -ExecutionPolicy Bypass -File scripts/build-windows.ps1
```

Needs Node 22+, Rust (MSVC toolchain) and Visual Studio 2022 or Build Tools with *Desktop development with C++*.
The CAD kernel is optional: run `scripts/build-occt.ps1` once (vcpkg builds OpenCascade, about 50 minutes and 8 GB; nothing is
written outside the `deps` folder) and the build links it in; without it the CAD commands answer `UNSUPPORTED`.
Tests: `tools/test-native.ps1` (headless + GPU), `tools/test-viewport-selftest.ps1` (in-app), `tools/test-input.ps1` (real input; takes the foreground for a few minutes).
The output lands in `dist/Anishape-win-x64`. Details and the reasons for the two RNW workarounds are in the script.

Engine only: `cd engine && cargo test && cargo run --release` (opens the viewport standalone for development).

## Status: what works and what does not

**Native workbench (alpha 2), tested on this project's development machine only (GTX 1660 Ti laptop, Windows 11, 125 % scaling):**
documents, undo/redo, save/open/recovery, gizmos, mesh import (35 real robot DAE files, 22 DAE/STL pairs agree in size),
sketch + extrude parts with exact volumes, STEP/STL round trips.

**Not in alpha 2 (honest list):** robot links, joints, URDF and URDF-to-USD conversion in the new workbench (the legacy studio still does URDF);
physics and simulation; image textures (texture file names are kept, pixels are not drawn) and transparency; USD, FBX;
revolve, fillet, boolean features, sketch constraints, assemblies; dockable workspaces; the performance benchmarks of the architecture spec;
DPI other than 125 %, high-contrast and other GPUs are unverified; no installer, unsigned (SmartScreen will warn), no clean-machine install test, no CI.

**Working in alpha 1 (legacy studio):** GPU viewport, primitives and mesh links, hierarchy, URDF authoring and export, joint
kinematics, materials (colour, roughness, metallic), `.anishape` save/load, the import/export formats above,
CUDA detection, local API.

**Not yet (honest list):**

- No physics solver yet. Simulation is forward kinematics plus scripted joints; rigid bodies, contacts,
  CUDA kernels and sensors are the next parts.
- No transform gizmos in the viewport; edit transforms in the inspector.
- No CAD sketching or booleans (see the [AnishapeGeometry](https://github.com/shiwamshoryasharma/AnishapeGeometry) prototype); no image textures; no undo/redo.
- STEP, FBX and binary USD are not implemented.
- Menus and tool-tips cannot float over the viewport (it is a native window); the layout avoids overlays.
- Unsigned build, x64 only, tested on one NVIDIA + Intel hybrid laptop.

## Roadmap

1. Part 2: undo/redo, gizmos, picking improvements, texture import, glTF materials.
2. Part 3: physics (rigid body, joints, contacts) with CUDA-backed solvers, sensors, scripted scenarios.
3. Part 4: CAD kernel (sketch, extrude, boolean) and STEP; FBX and USDC/USDZ.
4. Part 5: sharing: project packages, asset library, cloud sync.

## Lineage

Anishape grows out of two prototypes: [AnishapeGeometry](https://github.com/shiwamshoryasharma/AnishapeGeometry)
(CAD kernel experiments) and [URDF-BUILDER-2.0](https://github.com/shiwamshoryasharma/URDF-BUILDER-2.0)
(Electron URDF editor).

## License

[MIT](LICENSE) © 2026 Shiwam Shorya Sharma
