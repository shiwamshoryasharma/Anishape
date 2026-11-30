# ADR-0004: reference repositories and licensing

- Status: accepted, owner questions open (2026-11-30)
- Decisions:
  1. The two reference clones remain at `D:\Project\29-Nov-2026\Anishape\AnishapeGeometry` and `...\URDF-BUILDER-2.0` (outside the new Git tree) instead of a second copy under `references/`. Verified clean and in sync with `origin`.
  2. AnishapeGeometry (Personal Noncommercial License) is a behavioural reference only: no source, tests or assets are copied until the owner confirms authority to relicense every contribution. Native OCCT code is written independently from the documented capabilities.
  3. URDF-BUILDER-2.0 (Apache-2.0) may be reused with attribution, NOTICE preservation and modification notices; parser/exporter semantics become golden tests for M4.
  4. OCCT (LGPL-2.1 + exception) and planeGCS (LGPL-2.1+) obligations are decided when the dependency is vendored (M3); PhysX, OpenUSD, CUDA redistributables and codecs when pinned.
  5. New original code is MIT, `Copyright (c) 2026 Shiwam Shorya Sharma`, subject to the owner's rights confirmation; combined distributions are not described as MIT-only.
- Open owner questions: relicensing authority for AnishapeGeometry; whether to retitle the existing public pre-release as an experimental build.
