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
#include <map>
#include <memory>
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

enum class Shape : uint8_t { Box, Cylinder, Sphere, Frame, Mesh };

/// Triangle mesh handed to the renderer WITHOUT copying: the pointers stay valid while `owner` is alive.
struct MeshSubset {
  uint32_t first = 0, count = 0;  // index range
  float color[4] = {0.7f, 0.72f, 0.78f, 1.f};
};
struct MeshData {
  const float* positions = nullptr;  // xyz per vertex
  const float* normals = nullptr;
  const uint32_t* indices = nullptr;
  uint32_t vertexCount = 0, indexCount = 0;
  std::vector<MeshSubset> subsets;
  float boundsMin[3] = {0, 0, 0}, boundsMax[3] = {0, 0, 0};
  std::shared_ptr<const void> owner;
};
enum class GizmoMode : uint8_t { None, Translate, Rotate, Scale };

/// Decoded picture (R8G8B8A8, sRGB) handed to the renderer; the pointer is the GPU cache key, so keep one instance per image.
struct ImageData {
  uint32_t width = 0, height = 0;
  std::vector<uint8_t> rgba;
};
/// Compiled surface material (core/Material.h): base = mix(A, B, f) or A * B, each source = tint * optional image (triplanar, object space).
struct SurfaceMat {
  bool use = false, hasB = false, multiply = false;
  std::shared_ptr<const ImageData> img[2];
  float tint[2][3] = {{1, 1, 1}, {1, 1, 1}};
  float tiling[2][2] = {{1, 1}, {1, 1}};
  float mix = 0.5f, roughness = 0.5f, metallic = 0.f;
};

struct SceneObject {
  uint32_t id = 0;
  DirectX::XMFLOAT3 position{0, 0, 0};  // world space (the document owns local transforms)
  DirectX::XMFLOAT3 size{1, 1, 1};
  DirectX::XMFLOAT3 color{0.6f, 0.7f, 0.9f};
  DirectX::XMFLOAT4 rotation{0, 0, 0, 1};  // world-space unit quaternion (x, y, z, w)
  Shape shape = Shape::Box;
  std::shared_ptr<const MeshData> mesh;  // Shape::Mesh; `size` is then the node scale (geometry multiplier)
  SurfaceMat mat;                         // node-graph material; when !mat.use the plain colour / authored mesh colours apply
};

struct GizmoResult {
  uint32_t id;
  DirectX::XMFLOAT3 position;  // world space after the drag
  DirectX::XMFLOAT4 rotation;
  DirectX::XMFLOAT3 size;
  GizmoMode mode;
};

struct LineVertex {
  float p[3];
  float c[4];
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
  void Frame(uint32_t onlyId);  // fits one object (0 = everything); an unknown id frames everything
  bool showGrid = true;
  /// CPU ray cast against scene boxes. Pixel coordinates inside the current viewport. Returns object id or 0.
  uint32_t Pick(float px, float py) const;

  // Transform gizmo (native, screen-space hit testing). A drag previews locally; GizmoEnd() commits ONCE via onGizmoCommit.
  void SetGizmoMode(GizmoMode m) { gizmoMode_ = m; }
  GizmoMode GetGizmoMode() const { return gizmoMode_; }
  void SetGizmoLocal(bool local) { gizmoLocal_ = local; }
  bool GizmoLocal() const { return gizmoLocal_; }
  bool GizmoBegin(float px, float py);  // true when a handle was hit (drag started)
  void GizmoUpdate(float px, float py);
  bool GizmoEnd();  // true if the transform changed (callback fired)
  void GizmoCancel();
  bool GizmoActive() const { return gizmo_.active; }
  bool GizmoHandlePixel(int axis, float* px, float* py) const;  // test helper
  bool GizmoRingPixel(int axis, float angleRad, float* px, float* py) const;
  float snapTranslate = 0, snapAngleDeg = 0, snapScale = 0;  // 0 = off
  std::function<void(const GizmoResult&)> onGizmoCommit;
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
  ComPtr<ID3D12Resource> msaaColor_;  // 4x multisampled colour target; resolved into the final target at the end of each frame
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
  struct GpuMesh {
    ComPtr<ID3D12Resource> vb, ib;
    std::shared_ptr<const MeshData> keep;
  };
  std::map<const MeshData*, GpuMesh> gpuMeshes_;
  GpuMesh* EnsureMesh(const std::shared_ptr<const MeshData>& m);

  // images: one shader-visible SRV heap (slot 0 = 1x1 white), textures with a CPU-built mip chain, uploaded while recording
  static constexpr uint32_t kSrvCapacity = 256;
  struct GpuImage {
    ComPtr<ID3D12Resource> tex;
    uint32_t slot = 0;
    std::shared_ptr<const ImageData> keep;
  };
  ComPtr<ID3D12DescriptorHeap> srvHeap_;
  uint32_t srvInc_ = 0, nextSrv_ = 0;
  std::map<const ImageData*, GpuImage> images_;
  std::vector<ComPtr<ID3D12Resource>> uploads_[kFrames];  // freed once the frame that used them has completed
  std::shared_ptr<const ImageData> white_;
  uint32_t EnsureImage(ID3D12GraphicsCommandList* cl, const std::shared_ptr<const ImageData>& img);

  void Ray(float px, float py, DirectX::XMVECTOR* o, DirectX::XMVECTOR* d) const;
  float GizmoLength() const;
  void GizmoAxes(const SceneObject& o, DirectX::XMVECTOR ax[3]) const;
  void BuildGizmoLines(std::vector<LineVertex>* out) const;
  struct GizmoState {
    bool active = false;
    int axis = -1;
    GizmoMode mode = GizmoMode::None;
    uint32_t id = 0;
    DirectX::XMFLOAT3 pos0{}, size0{}, dir{};
    DirectX::XMFLOAT4 rot0{0, 0, 0, 1};
    float t0 = 0, lastAngle = 0;
  } gizmo_;
  GizmoMode gizmoMode_ = GizmoMode::Translate;  // selecting an object shows the move gizmo straight away; Q switches to select-only
  bool gizmoLocal_ = false;
  static constexpr uint32_t kDynVerts = 4096;
  ComPtr<ID3D12Resource> vbCyl_, ibCyl_, vbSph_, ibSph_, vbAxes_, dyn_[kFrames];
  uint8_t* dynPtr_[kFrames] = {};
  uint32_t cylIdx_ = 0, sphIdx_ = 0, curSlot_ = 0;
  ComPtr<ID3D12PipelineState> psoOverlay_;
  uint32_t selected_ = 0;
  OrbitCamera cam_;
  Telemetry telem_;
  bool deviceLostHook_ = false;
};

}  // namespace anishape::render
