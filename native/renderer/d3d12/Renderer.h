// Anishape native D3D12 viewport renderer (M1). Standalone: no RNW / WinRT dependency.
// Threading: every Renderer method must be called from ONE thread (the render thread).
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <DirectXMath.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace anishape::render {

using Microsoft::WRL::ComPtr;

struct AdapterInfo {
  std::wstring name;
  uint32_t vendorId = 0, deviceId = 0;
  LUID luid{};
  uint64_t dedicatedVram = 0, sharedMem = 0;
  std::wstring driverVersion;
  bool software = false;
  bool d3d12Capable = false;   // D3D12CreateDevice(FL 11_0) probe succeeded
  int resourceBindingTier = 0;
  int maxShaderModel = 0;      // D3D_SHADER_MODEL value (0x51 = 5.1, 0x66 = 6.6), 0 if unknown
  bool selected = false;
};

/// All DXGI adapters in IDXGIFactory6 high-performance order, each probed with D3D12CreateDevice.
/// `overrideLuidLow >= 0` forces the adapter whose LUID low part matches (validated, else ignored).
std::vector<AdapterInfo> EnumerateAdapters(int64_t overrideLuidLow = -1);
std::string AdaptersToJson(const std::vector<AdapterInfo>& a);

struct SceneObject {
  uint32_t id = 0;
  DirectX::XMFLOAT3 position{0, 0, 0};
  DirectX::XMFLOAT3 size{1, 1, 1};
  DirectX::XMFLOAT3 color{0.6f, 0.7f, 0.9f};
};

struct OrbitCamera {
  DirectX::XMFLOAT3 target{0, 0, 0.5f};
  float distance = 6.0f, yaw = -0.8f, pitch = 0.5f;  // Z-up, radians
  bool orthographic = false;
  DirectX::XMFLOAT3 Eye() const;
};

struct Telemetry {
  std::string adapter;
  uint32_t width = 0, height = 0;
  uint64_t frames = 0;
  float cpuFrameMs = 0;      // CPU time to record+submit last frame (EMA)
  float gpuFrameMs = 0;      // GPU time from timestamp queries (EMA)
  uint64_t vramLocalUsed = 0, vramLocalBudget = 0;
  uint32_t deviceRecreations = 0;
  bool compositionSwapChain = false;
};

struct Options {
  bool composition = true;          // true: CreateSwapChainForComposition; false: offscreen target (tests/screenshots)
  uint32_t width = 800, height = 600;
  bool sharedTarget = false;        // with composition=false: offscreen target is shareable (D3D11 / Microsoft.UI.Composition interop)
  int64_t adapterLuidLowOverride = -1;
  bool debugLayer = false;
};

class Renderer {
 public:
  Renderer() = default;
  ~Renderer();
  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;

  bool Init(const Options& opt, std::string* error);
  void Shutdown();

  void Resize(uint32_t w, uint32_t h);
  /// Renders one frame. Recovers from device removal transparently (see deviceRecreations).
  void RenderFrame();

  // Scene / camera (render thread)
  void SetScene(std::vector<SceneObject> objects);
  const std::vector<SceneObject>& Scene() const { return objects_; }
  void Select(uint32_t id) { selected_ = id; }
  uint32_t Selected() const { return selected_; }
  OrbitCamera& Camera() { return cam_; }
  void Orbit(float dxPixels, float dyPixels);
  void Pan(float dxPixels, float dyPixels);
  void Zoom(float ticks);
  void FrameAll();
  /// CPU ray cast against scene boxes. Pixel coordinates inside the current viewport. Returns object id or 0.
  uint32_t Pick(float px, float py) const;
  /// Screen position (pixels) of a world point; false when behind the camera.
  bool Project(const DirectX::XMFLOAT3& world, float* px, float* py) const;

  // Presentation
  IDXGISwapChain1* SwapChain() const { return swap_.Get(); }
  ID3D12Device* Device() const { return device_.Get(); }
  ID3D12CommandQueue* Queue() const { return queue_.Get(); }
  /// Called after the swap chain object was replaced (device recovery) so the host can rebind its composition surface.
  std::function<void()> onSwapChainRecreated;
  /// Shared-target mode: called after the shared texture object was replaced (Resize or device recovery).
  std::function<void()> onTargetRecreated;
  /// NT handle to the shared render target (caller closes). Null unless sharedTarget.
  HANDLE CreateSharedTargetHandle();
  LUID AdapterLuid() const { return adapter_.luid; }

  // Tests / diagnostics
  bool ReadbackBgra(std::vector<uint8_t>* pixels, uint32_t* w, uint32_t* h);  // offscreen mode only
  void DebugRemoveDevice();
  Telemetry GetTelemetry() const { return telem_; }
  const AdapterInfo& Adapter() const { return adapter_; }
  uint32_t Width() const { return width_; }
  uint32_t Height() const { return height_; }

 private:
  bool CreateDevice(std::string* error);
  bool CreateSwapChain(std::string* error);
  bool CreateTargets();
  void ReleaseTargets();
  bool CreateGpuResources(std::string* error);
  void WaitIdle();
  bool RecoverDevice();
  void UpdateVideoMemory();
  void Record(ID3D12GraphicsCommandList* cl, D3D12_CPU_DESCRIPTOR_HANDLE rtv, ID3D12Resource* backbuffer);
  DirectX::XMMATRIX ViewProj() const;

  static constexpr uint32_t kFrames = 2;
  Options opt_;
  AdapterInfo adapter_;
  ComPtr<IDXGIFactory6> factory_;
  ComPtr<IDXGIAdapter1> dxgiAdapter_;
  ComPtr<ID3D12Device> device_;
  ComPtr<ID3D12CommandQueue> queue_;
  ComPtr<ID3D12CommandAllocator> alloc_[kFrames];
  ComPtr<ID3D12GraphicsCommandList> list_;
  ComPtr<ID3D12Fence> fence_;
  HANDLE fenceEvent_ = nullptr;
  uint64_t fenceValue_ = 0;
  uint64_t frameFence_[kFrames] = {};
  uint32_t frameIndex_ = 0;

  ComPtr<IDXGISwapChain3> swap_;
  ComPtr<ID3D12Resource> backbuffers_[kFrames];
  ComPtr<ID3D12Resource> offscreen_;
  ComPtr<ID3D12Resource> depth_;
  ComPtr<ID3D12DescriptorHeap> rtvHeap_, dsvHeap_;
  uint32_t rtvSize_ = 0;
  uint32_t width_ = 0, height_ = 0;

  ComPtr<ID3D12RootSignature> rootSig_;
  ComPtr<ID3D12PipelineState> psoMesh_, psoLine_, psoBg_;
  ComPtr<ID3D12Resource> vbCube_, ibCube_, vbEdges_, vbGrid_;
  uint32_t gridVerts_ = 0;

  // GPU timestamps
  ComPtr<ID3D12QueryHeap> queryHeap_;
  ComPtr<ID3D12Resource> queryReadback_;
  uint64_t timestampFreq_ = 0;

  ComPtr<ID3D12Resource> readback_;

  std::vector<SceneObject> objects_;
  uint32_t selected_ = 0;
  OrbitCamera cam_;
  Telemetry telem_;
  bool deviceLostHook_ = false;
};

}  // namespace anishape::render
