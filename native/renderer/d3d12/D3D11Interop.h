// D3D11 side of the D3D12 -> Microsoft.UI.Composition path (M1).
// WinAppSDK's Microsoft.UI.Composition has no swap-chain surface API, so frames are rendered by D3D12 into a shared
// texture and copied (GPU-to-GPU, same adapter) into a CompositionDrawingSurface through its D3D11 interop.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <vector>

namespace anishape::render {

class D3D11Interop {
 public:
  /// Creates a BGRA-capable, multithread-protected D3D11 device on the adapter identified by `luid`.
  bool Init(LUID luid, std::string* error);
  void Shutdown();
  ID3D11Device* Device() const { return device_.Get(); }

  /// Opens the D3D12 shared render target. Takes ownership of (closes) `ntHandle`.
  bool OpenShared(HANDLE ntHandle, std::string* error);
  uint32_t Width() const { return w_; }
  uint32_t Height() const { return h_; }

  /// Copies the shared texture into `dst` at (x, y). `dst` comes from ICompositionDrawingSurfaceInterop::BeginDraw.
  bool CopyTo(ID3D11Texture2D* dst, int x, int y);
  /// Test helper: CPU readback (BGRA, tightly packed) through a staging texture.
  bool ReadbackBgra(std::vector<uint8_t>* pixels);

 private:
  Microsoft::WRL::ComPtr<ID3D11Device> device_;
  Microsoft::WRL::ComPtr<ID3D11Device1> device1_;
  Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx_;
  Microsoft::WRL::ComPtr<ID3D11Texture2D> src_;
  Microsoft::WRL::ComPtr<ID3D11Query> eventQuery_;  // signals that a copy out of the shared texture has finished
  uint32_t w_ = 0, h_ = 0;
};

}  // namespace anishape::render
