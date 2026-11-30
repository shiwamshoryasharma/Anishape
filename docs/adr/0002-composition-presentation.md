# ADR-0002: present the D3D12 viewport through a CompositionDrawingSurface (D3D11 interop)

- Status: accepted for M1, to be re-evaluated (2026-11-30)
- Context: the specification requires a native D3D12 viewport inside the RNW Fabric composition tree, preferring `CreateSwapChainForComposition`. Findings on WinAppSDK 1.8.260209005 / RNW 0.82.8:
  - `Microsoft.UI.Composition` exposes no swap-chain surface API (`CreateCompositionSurfaceForSwapChain` does not exist; the shipped interop header has `ICompositorInterop` with `CreateGraphicsDevice` only).
  - `ICompositorInterop2::CreateCompositionTexture` is declared in the header but the runtime compositor does not implement it (`QueryInterface` returned `E_NOINTERFACE`, logged by the probe in `anishape-m1-probe.log`).
  - XAML `SwapChainPanel` needs a WinUI XAML stack that the Fabric host does not provide.
  - A child HWND works but has airspace limits: RN overlays (menus, tooltips) cannot draw above it.
- Decision: render with D3D12 into a shareable texture (`ALLOW_SIMULTANEOUS_ACCESS`, shared NT handle), open it in a D3D11 device on the same adapter LUID, and copy it each frame into a `CompositionDrawingSurface` obtained from `ICompositorInterop::CreateGraphicsDevice` + `ICompositionDrawingSurfaceInterop::BeginDraw/EndDraw`. The visual is a `SpriteVisual` returned by `SetCreateVisualHandler`, so RN overlays composite above it (verified with always-visible buttons).
- Consequences:
  - One GPU-to-GPU copy per frame and a CPU wait for the D3D12 fence before the copy (no cross-API fence yet). No vsync present; the render thread paces to a 120 fps cap. These costs must be measured in B1-B3 before M7 sign-off.
  - On hybrid laptops the compositor may still be on the iGPU; the copy stays on the render adapter's D3D11 device. Not benchmarked.
  - D3D11/composition objects are rebuilt after D3D12 device loss (a stale D3D11 device cannot open the new shared texture; observed `E_INVALIDARG`).
  - The three local interface declarations (`ICompositorInteropLocal`, `ICompositionDrawingSurfaceInteropLocal`) are copied from `Microsoft.UI.Composition.Interop.h` by IID because the ABI header it includes is not shipped.
- Alternatives kept: child-HWND fallback (needs owner-reviewed airspace ADR), shared fences instead of CPU wait, `CompositionTexture` if a future WinAppSDK implements it.
