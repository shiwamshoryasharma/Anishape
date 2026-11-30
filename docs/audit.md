# M0 audit (2026-11-30)

Evidence collected on the development machine. Every statement below was observed by running the command shown or by reading the named file; items I did not verify are marked **not verified**.

## 1. Environment

| Item | Observed |
|---|---|
| OS | Windows 11 Pro, `10.0.26300` |
| CPU / RAM | Intel Core i7-9750H, 12 logical processors, 15.9 GiB |
| GPUs (WMI + DXGI) | NVIDIA GeForce GTX 1660 Ti (driver 32.0.16.2140, D3D12, SM 6.7, binding tier 3, 5966 MB dedicated); Intel UHD Graphics 630 (26.20.100.6911, SM 6.4); Microsoft Basic Render Driver (software, never selected) |
| Display scale used for all tests | 125 % (the only DPI tested) |
| MSVC / MSBuild | VS Build Tools 2022 17.14, MSVC 14.44.35207, MSBuild 17.14.60.43110 |
| Windows SDK | 10.0.26100.0 (headers + libs + `dxc.exe` present) |
| CMake / Ninja | not on `PATH`; bundled with Build Tools under `Common7\IDE\CommonExtensions\Microsoft\CMake` (used by `tools/test-native.ps1`) |
| vcpkg | **missing** |
| DXC | `C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\dxc.exe` |
| CUDA toolkit (`nvcc`) | **missing** (driver-side CUDA works: sm_75, 24 SMs, 6 GB via `nvcuda.dll`) |
| Node / npm | v24.13.1 / 11.17.0 |
| Rust | rustc 1.100.1 (still used by the legacy prototype only, see ADR-0003) |
| Windows App Runtime | 1.8 (`8000.994.2142.0`) installed |
| Visual Studio 2026 | an "Insiders" install exists at `D:\Program Files\Microsoft VS Studio 2026\18\Insiders` (18.4) **without** the C++ workload; RNW 0.85 needs VS ≥ 18.6, so it cannot be used |
| Inno Setup | present (desktop shortcut), path not recorded; MSIX tooling **not verified** |

## 2. Existing native prototype (this repository)

- Path `D:\Project\29-Nov-2026\Anishape\anishape`, remote `https://github.com/shiwamshoryasharma/Anishape.git`, branch `main`.
- Baseline commit `93ee21e` ("Anishape 0.1.0-alpha.1 ...") plus the M0/M1 work in this session. Working tree before this session: clean except untracked `geometry-testing-files/` (user test assets, 227 MB, 35 DAE / 28 STL / 41 images / 5 URDF) and `.idea/` (the specification pack). Both are now git-ignored; nothing was deleted or overwritten.
- Tags / releases: GitHub release `v0.1.0-alpha.1` (pre-release) **already exists**, published earlier on the owner's explicit request, before the specification existed. It contains the legacy Rust prototype. New milestone builds must not reuse that tag.
- Stack of the shipped prototype: React Native Windows 0.82.8 UI (TypeScript) + a separate Rust/wgpu engine process (WebSocket JSON API, owned popup window for the viewport). This **violates** the specification's architecture (C++ engine, composition viewport, no second native engine). It is preserved unmodified as a working baseline (ADR-0003). Its baseline numbers measured earlier in this project: engine ~240-265 MB + UI ~111-143 MB working set, ~92-100 fps while interacting on the GTX 1660 Ti.
- Baseline regression check after the M1 changes: launching the normal app still starts the UI and engine and the WebSocket connects (re-run 2026-11-30, engine 241 MB, UI 114 MB).

### User-reported defects in the prototype (screenshot + notes, 2026-11-30)

| Report | Observed cause (code reading + screenshot) | Plan |
|---|---|---|
| Importing a URDF "collides" with the existing scene | `engine/src/io.rs::import` appends nodes to the current scene at the origin; the starter arm and the imported AMR overlap. The importer also ignores every `<collision>` element, so collision geometry is not imported at all | new C++ document: import is a staged document merged in one transaction with placement (M2); collision shapes imported as separate, toggleable geometry (M4) |
| DAE renders wrong | `read_dae` ignores `library_visual_scenes` node transforms, materials, effects and texture images, and uses flat normals only; the AMR `.dae` files reference `.jpg/.png` textures | mesh/DAE adapter with materials and textures (M3 mesh, M5 materials; DAE is P1 in the spec) |
| No URDF to USD (or other) conversion with textures | no texture pipeline exists; USDA export writes `displayColor` only | M5 exchange (textures, USD) |
| Gizmos missing | the legacy viewport has none | native viewport gizmos with command transactions in M2 |

These are tracked as regression cases for the C++ implementation (`geometry-testing-files/AMR` is the fixture). They are intentionally **not** patched in the Rust prototype.

## 3. Reference repositories

Cloned earlier into `D:\Project\29-Nov-2026\Anishape\` (outside the new Git tree, so they cannot be committed). The specification suggests a `references/` sub-folder; the existing clones were kept in place instead of cloning a second copy (ADR-0004). `git fetch` run 2026-11-30: both are `0 0` ahead/behind `origin/HEAD`, working trees clean.

| | AnishapeGeometry | URDF-BUILDER-2.0 |
|---|---|---|
| Remote | `shiwamshoryasharma/AnishapeGeometry` | `shiwamshoryasharma/URDF-BUILDER-2.0` |
| HEAD | `8d66e1fbb169e4e85ef6c48594c268ff5f6c5ec6` (2026-09-17, 4 commits) | `bce3e5d83b46702e5ccdb3685bd140bf95be1b1d` (2026-05-29, 10 commits) |
| Tracked files | 149 | 122 |
| License | **AnishapeGeometry Personal Noncommercial License 1.0** (source available, no commercial use or redistribution) | **Apache-2.0** |
| Stack | React 19, Vite, Three 0.186, Zustand, Dexie, Tailwind, OpenCascade.js 2.0.0-beta (LGPL-2.1), planeGCS 1.2.0 (LGPL-2.1+) | Electron, React 19, Vite, Three/R3F, Zustand, fast-xml-parser, xmlbuilder2, Monaco, urdf-loader |
| Install | `npm ci --ignore-scripts` exit 0 (121 packages) | `npm ci --ignore-scripts` exit 0 (539 packages; Electron binary not downloaded) |
| Lint | `oxlint` exit 0 | `eslint .` exit 0 |
| Types | included in `npm run build` (`tsc -b`) | `tsc -b` exit 0 |
| Tests | `vitest run`: **26 files, 160 tests, all passed**, 114.5 s | **no test script exists** (0 tests) |
| Build | `npm run build` exit 0 | `vite build` exit 0 (largest chunk 1.86 MB) |
| E2E / Electron run | Playwright suite **not run**; app **not launched** | Electron app **not launched** |

### Reusable semantics (candidates, not yet ported)

- AnishapeGeometry `src/cad/` (1565 lines): `parameters.ts`, `features.ts`, `kernel-sketch.ts`, `sketch-constraints.ts`, `sketch-solver.ts`, `extrusion-extents.ts`, `units.ts`, `planes.ts`; `src/tests/` (26 files, 1261 lines) are the best source of behavioural fixtures for M3. Documented capability list: `docs/CAD-CAPABILITIES.md` (sketch constraints, extrude end conditions, holes, shell, loft, sweep, booleans).
- URDF Builder `src/core/urdf/` (1115 lines: `parser.ts`, `exporter.ts`, `validator.ts`, `pathResolver.ts`, `symbols.ts`), `src/core/robot-model/` (724 lines), `src/core/controllers/previewController.ts` (206 lines): parser/serializer behaviour, validation rules and `package://` resolution are candidates for M4 golden tests.
- Everything under `src/components`, `src/renderer`, `src/electron`, `src/viewport` is DOM/Electron/Three and will be rewritten, not transplanted.
- Feature matrix tested/untested: only the automated suites above were run. Interactive CAD tools, sketch UI, Electron IPC, mesh loading and controller preview were **not exercised**.

### License decisions (engineering gate, not legal advice)

1. AnishapeGeometry code and tests are **not copied**. Behaviour is re-specified from `docs/CAD-CAPABILITIES.md` and re-implemented independently in C++/OCCT. Copying would need the owner to confirm authority to relicense all contributions ("Shiwam Shorya Sharma and other applicable contributors"). Open question for the owner.
2. URDF Builder (Apache-2.0) material may be reused with NOTICE/attribution and modification notices; the combined distribution is not "MIT only".
3. OCCT and planeGCS are LGPL: linking model and notices must be decided when OCCT is vendored (M3). PhysX, OpenUSD, glTF/image codecs, CUDA redistributables are reviewed when pinned (M5/M6).

## 4. Gaps for later milestones (from the toolchain audit)

| Need | State |
|---|---|
| OCCT, PhysX, OpenUSD, glTF/image libs | not installed; pinned dependency manifest to be created (vcpkg or vendored sources) before M3; vcpkg itself is missing |
| MSVC + Windows SDK for D3D12/DXGI | present, proven by `native/` build and tests |
| CUDA toolkit | absent: M6 probe must use the driver API only (already how the legacy engine works) |
| Packaging | MSIX prerequisites and signing certificate **not verified**; Inno Setup exists locally |
| CI | none yet (M8) |

## 5. Release state and blockers recorded for the owner

- A public repository and a pre-release named "first alpha preview" already exist and describe the legacy prototype. Per the specification they should be treated as an experimental internal build; retitling that release is an owner decision (not done).
- Repository visibility and MIT rights for new code remain owner-confirmed items before any further publication.
