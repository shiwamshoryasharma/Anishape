# ADR-0009: OpenCascade as the CAD kernel (M3)

- Status: accepted (2026-12-01)
- Decisions:
  1. **OpenCascade Technology 8.0.1** built with vcpkg (`opencascade` port, triplet `x64-windows-release`, features core + freetype), linked **dynamically**. License: LGPL-2.1 with the OCCT exception. Dynamic linking keeps Anishape's own code MIT; the OCCT DLLs ship beside the exe with their license text (`licenses/`) and the source is available from the pinned vcpkg port. The version is pinned by the vcpkg commit recorded in `scripts/build-occt.ps1`; `scripts/build-occt.ps1` reproduces the build (about 50 minutes, 7.8 GB, all on drive D).
  2. **The document core does not link OCCT.** `DocumentService` exposes three hooks (`cadBuild`, `cadExportStep`, `cadImportStep`) installed by the host, so headless document tests run without the kernel and a build without OCCT still works (CAD commands answer `UNSUPPORTED`).
  3. **Feature = data, mesh = cache.** A part stores its sketch+extrude feature as JSON; the tessellation is a normal mesh asset regenerated on every `geometry.feature.update`. Kernel work runs before the document lock. Units: metres in the document, millimetres at the STEP boundary.
  4. **Validation before the kernel** (finite numbers, areas, self-intersection, holes, depth) so errors name the exact profile (`sketch.profiles[i]`); the kernel result is also checked with `BRepCheck_Analyzer`.
  5. **All STEP I/O goes through an ASCII temp file** because OCCT file functions take ANSI paths.
- Consequences: sketch (rect, circle, polygon, holes) + extrude, exact volume/area, STEP and STL export, STEP import work and are tested; revolve, fillets, booleans between parts, constraints and assemblies are not implemented.
