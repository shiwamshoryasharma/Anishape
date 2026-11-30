# ADR-0005: HLSL via FXC (SM 5.1) compiled at runtime for M1

- Status: accepted for M1 (2026-11-30)
- Context: the spec asks for baseline HLSL compiled for the detected capabilities. `dxc.exe` exists in the Windows SDK but adds an offline build step and a DXIL signing dependency; the M1 shaders are small (grid, lit boxes, background).
- Decision: embed the HLSL source in `Renderer.cpp` and compile with `D3DCompile` (`vs_5_1`/`ps_5_1`) at start-up; the device is D3D12 feature level 11_0. Reported capability: SM 6.7 on the GTX 1660 Ti, 6.4 on the UHD 630.
- Consequences: shader compile happens on first launch (about 20 ms of the first-frame CPU time was observed). Move to offline DXC (SM 6.x, cached blobs) when features need it (M5 PBR, M7 profiles).
