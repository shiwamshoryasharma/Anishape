#include "Renderer.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

using namespace DirectX;

namespace anishape::render {

namespace {

constexpr DXGI_FORMAT kBackFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
constexpr DXGI_FORMAT kRtvFormat = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;  // sRGB view over UNORM flip-model buffers
constexpr DXGI_FORMAT kDepthFormat = DXGI_FORMAT_D32_FLOAT;
constexpr UINT kMsaa = 4;  // multisampling: smooth silhouettes and edges

const char* kShaderSource = R"HLSL(
cbuffer Cb : register(b0) {
  row_major float4x4 vp;
  row_major float4x4 model;
  float4 color;   // rgb + alpha
  float4 misc;    // xyz camera position, w grid fade distance
  float4 misc2;   // x time, y selected flag
  float4 tA;      // graph material: source A tint rgb, flags (1 graph, 2 image A, 4 has B, 8 multiply, 16 image B)
  float4 tB;      // source B tint rgb, mix factor
  float4 m1;      // roughness, metallic, tiling A
  float4 m2;      // tiling B
};
Texture2D t0 : register(t0);
Texture2D t1 : register(t1);
SamplerState smp : register(s0);
struct MeshV { float3 p : POSITION; float3 n : NORMAL; };
struct MeshP { float4 pos : SV_POSITION; float3 wp : TEXCOORD0; float3 n : TEXCOORD1; float3 lp : TEXCOORD2; float3 ln : TEXCOORD3; };
MeshP VSMesh(MeshV i) {
  MeshP o;
  float4 w = mul(float4(i.p, 1), model);
  o.pos = mul(w, vp);
  o.wp = w.xyz;
  o.lp = i.p * float3(length(model[0].xyz), length(model[1].xyz), length(model[2].xyz));  // object space in metres: a texture sticks to its object
  o.ln = i.n;
  // exact inverse-transpose for rotation*non-uniform-scale (rows of the upper 3x3 are scale_i * rotated axis_i)
  float3 r0 = model[0].xyz, r1 = model[1].xyz, r2 = model[2].xyz;
  o.n = normalize(i.n.x * r0 / max(dot(r0, r0), 1e-8) + i.n.y * r1 / max(dot(r1, r1), 1e-8) + i.n.z * r2 / max(dot(r2, r2), 1e-8));
  return o;
}
float3 Tri(Texture2D t, float3 p, float3 n, float2 k) {  // triplanar projection: meshes carry no UV coordinates
  float3 w = pow(abs(n), 4.0);
  w /= max(w.x + w.y + w.z, 1e-5);
  return t.Sample(smp, p.yz * k).rgb * w.x + t.Sample(smp, p.xz * k).rgb * w.y + t.Sample(smp, p.xy * k).rgb * w.z;
}
float4 PSMesh(MeshP i) : SV_TARGET {
  float3 N = normalize(i.n);
  float3 V = normalize(misc.xyz - i.wp);
  float3 L = normalize(float3(0.45, -0.35, 0.85));
  float3 L2 = normalize(float3(-0.6, 0.5, 0.25));   // cool fill from the opposite side keeps shadowed faces readable
  float3 H = normalize(L + V);
  float3 base = color.rgb;
  float rough = 0.55, metal = 0.0;
  uint fl = (uint)(tA.w + 0.5);
  if (fl & 1) {
    float3 a = tA.rgb;
    if (fl & 2) a *= Tri(t0, i.lp, normalize(i.ln), m1.zw);
    base = a;
    if (fl & 4) {
      float3 b = tB.rgb;
      if (fl & 16) b *= Tri(t1, i.lp, normalize(i.ln), m2.xy);
      base = (fl & 8) ? a * b : lerp(a, b, tB.w);
    }
    rough = m1.x;
    metal = m1.y;
  }
  float ndl = saturate(dot(N, L));
  float fill = saturate(dot(N, L2));
  float3 hemi = lerp(float3(0.08, 0.09, 0.13), float3(0.34, 0.38, 0.48), N.z * 0.5 + 0.5);
  float spec = pow(saturate(dot(N, H)), lerp(140.0, 8.0, rough)) * lerp(0.55, 0.10, rough);
  float fres = pow(1.0 - saturate(dot(N, V)), 3.0);
  float3 diffuse = base * (1.0 - metal * 0.85);
  float3 specCol = lerp(float3(1, 1, 1), base, metal);
  float3 c = diffuse * (hemi + float3(1.0, 0.97, 0.92) * ndl * 0.80 + float3(0.45, 0.55, 0.75) * fill * 0.22) + spec * specCol + float3(0.3, 0.5, 0.9) * fres * 0.16;
  if (misc2.y > 0.5) c = lerp(c, float3(0.22, 0.84, 0.93), 0.22);
  return float4(c, 1);
}
struct LineV { float3 p : POSITION; float4 c : COLOR; };
struct LineP { float4 pos : SV_POSITION; float4 c : COLOR; float3 wp : TEXCOORD0; };
LineP VSLine(LineV i) {
  LineP o;
  float4 w = mul(float4(i.p, 1), model);
  o.pos = mul(w, vp);
  o.c = i.c * float4(color.rgb, color.a);
  o.wp = w.xyz;
  return o;
}
float4 PSLine(LineP i) : SV_TARGET {
  float d = distance(i.wp.xy, misc.xy);
  float fade = saturate(1.0 - d / misc.w);
  return float4(i.c.rgb, i.c.a * fade);
}
struct BgP { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };
BgP VSBg(uint vid : SV_VertexID) {
  float2 p[3] = { float2(-1, -1), float2(3, -1), float2(-1, 3) };
  BgP o; o.pos = float4(p[vid], 0.999, 1); o.uv = p[vid] * 0.5 + 0.5; return o;
}
float4 PSBg(BgP i) : SV_TARGET {
  float3 top = float3(0.012, 0.018, 0.034);
  float3 bot = float3(0.030, 0.040, 0.066);
  float3 c = lerp(bot, top, i.uv.y);
  c *= 1.0 - distance(i.uv, float2(0.5, 0.5)) * 0.45;
  return float4(c, 1);
}
)HLSL";

struct Cb {
  XMFLOAT4X4 vp;
  XMFLOAT4X4 model;
  XMFLOAT4 color;
  XMFLOAT4 misc;
  XMFLOAT4 misc2;
  XMFLOAT4 tA, tB, m1, m2;
};
static_assert(sizeof(Cb) / 4 + 2 <= 64, "root constants (+ two descriptor tables) are limited to 64 DWORDs");

struct MeshV {
  float p[3];
  float n[3];
};
using LineV = LineVertex;

HRESULT Check(HRESULT hr, std::string* err, const char* what) {
  if (FAILED(hr) && err) {
    char b[160];
    snprintf(b, sizeof(b), "%s failed (0x%08X)", what, static_cast<unsigned>(hr));
    *err = b;
  }
  return hr;
}

ComPtr<ID3D12Resource> UploadBuffer(ID3D12Device* dev, const void* data, size_t bytes) {
  D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_UPLOAD};
  D3D12_RESOURCE_DESC rd{};
  rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  rd.Width = bytes;
  rd.Height = rd.DepthOrArraySize = rd.MipLevels = 1;
  rd.SampleDesc.Count = 1;
  rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  ComPtr<ID3D12Resource> r;
  if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&r)))) return nullptr;
  void* m = nullptr;
  D3D12_RANGE none{0, 0};
  r->Map(0, &none, &m);
  memcpy(m, data, bytes);
  r->Unmap(0, nullptr);
  return r;
}

D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) {
  D3D12_RESOURCE_BARRIER bar{};
  bar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  bar.Transition.pResource = r;
  bar.Transition.StateBefore = a;
  bar.Transition.StateAfter = b;
  bar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  return bar;
}

std::string Utf8(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, 0);
  WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
  return s;
}

std::string JsonEscape(const std::string& s) {
  std::string o;
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if (static_cast<unsigned char>(c) < 0x20) continue;
    o += c;
  }
  return o;
}

}  // namespace

// ---------------------------------------------------------------- adapters
std::vector<AdapterInfo> EnumerateAdapters(int64_t overrideLuidLow) {
  std::vector<AdapterInfo> out;
  ComPtr<IDXGIFactory6> f;
  if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&f)))) return out;
  ComPtr<IDXGIAdapter1> a;
  for (UINT i = 0; SUCCEEDED(f->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a))); ++i, a.Reset()) {
    DXGI_ADAPTER_DESC1 d{};
    a->GetDesc1(&d);
    AdapterInfo info;
    info.name = d.Description;
    info.vendorId = d.VendorId;
    info.deviceId = d.DeviceId;
    info.luid = d.AdapterLuid;
    info.dedicatedVram = d.DedicatedVideoMemory;
    info.sharedMem = d.SharedSystemMemory;
    info.software = (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
    LARGE_INTEGER umd{};
    if (SUCCEEDED(a->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd))) {
      wchar_t b[64];
      swprintf(b, 64, L"%u.%u.%u.%u", HIWORD(umd.HighPart), LOWORD(umd.HighPart), HIWORD(umd.LowPart), LOWORD(umd.LowPart));
      info.driverVersion = b;
    }
    ComPtr<ID3D12Device> dev;
    if (!info.software && SUCCEEDED(D3D12CreateDevice(a.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)))) {
      info.d3d12Capable = true;
      D3D12_FEATURE_DATA_D3D12_OPTIONS o{};
      if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &o, sizeof(o)))) info.resourceBindingTier = o.ResourceBindingTier;
      D3D12_FEATURE_DATA_SHADER_MODEL sm{D3D_SHADER_MODEL_6_7};
      for (D3D_SHADER_MODEL m : {D3D_SHADER_MODEL_6_7, D3D_SHADER_MODEL_6_6, D3D_SHADER_MODEL_6_5, D3D_SHADER_MODEL_6_0, D3D_SHADER_MODEL_5_1}) {
        sm.HighestShaderModel = m;
        if (SUCCEEDED(dev->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof(sm)))) {
          info.maxShaderModel = sm.HighestShaderModel;
          break;
        }
      }
    }
    out.push_back(std::move(info));
  }
  // default selection = first hardware, D3D12-capable adapter in preference order; explicit override must validate
  int pick = -1;
  if (overrideLuidLow >= 0) {
    for (size_t i = 0; i < out.size(); ++i)
      if (out[i].d3d12Capable && out[i].luid.LowPart == (DWORD)overrideLuidLow) pick = (int)i;
  }
  if (pick < 0)
    for (size_t i = 0; i < out.size(); ++i)
      if (out[i].d3d12Capable) { pick = (int)i; break; }
  if (pick >= 0) out[pick].selected = true;
  return out;
}

std::string AdaptersToJson(const std::vector<AdapterInfo>& a) {
  std::string s = "[";
  for (size_t i = 0; i < a.size(); ++i) {
    const auto& x = a[i];
    char b[640];
    snprintf(b, sizeof(b),
             "%s{\"name\":\"%s\",\"vendorId\":%u,\"deviceId\":%u,\"luid\":\"%08lX-%08lX\",\"dedicatedVramMB\":%llu,\"sharedMemMB\":%llu,"
             "\"driver\":\"%s\",\"software\":%s,\"d3d12\":%s,\"resourceBindingTier\":%d,\"maxShaderModel\":\"0x%X\",\"selected\":%s}",
             i ? "," : "", JsonEscape(Utf8(x.name)).c_str(), x.vendorId, x.deviceId, (unsigned long)x.luid.HighPart, (unsigned long)x.luid.LowPart,
             (unsigned long long)(x.dedicatedVram >> 20), (unsigned long long)(x.sharedMem >> 20), JsonEscape(Utf8(x.driverVersion)).c_str(),
             x.software ? "true" : "false", x.d3d12Capable ? "true" : "false", x.resourceBindingTier, x.maxShaderModel, x.selected ? "true" : "false");
    s += b;
  }
  return s + "]";
}

// ---------------------------------------------------------------- camera
XMFLOAT3 OrbitCamera::Eye() const {
  return {target.x + distance * cosf(pitch) * cosf(yaw), target.y + distance * cosf(pitch) * sinf(yaw), target.z + distance * sinf(pitch)};
}

// ---------------------------------------------------------------- lifetime
Renderer::~Renderer() { Shutdown(); }

bool Renderer::Init(const Options& opt, std::string* error) {
  opt_ = opt;
  width_ = std::max(1u, opt.width);
  height_ = std::max(1u, opt.height);
  if (!CreateDevice(error)) return false;
  if (opt_.composition && !CreateSwapChain(error)) return false;
  if (!CreateTargets()) {
    if (error) *error = "render target creation failed";
    return false;
  }
  if (!CreateGpuResources(error)) return false;
  if (objects_.empty()) {
    SetScene({{1, {0, 0, 0.5f}, {1, 1, 1}, {0.30f, 0.65f, 0.95f}},
              {2, {2.2f, 0.6f, 0.4f}, {0.8f, 0.8f, 0.8f}, {0.95f, 0.55f, 0.30f}},
              {3, {-1.8f, -1.2f, 0.75f}, {0.9f, 0.9f, 1.5f}, {0.35f, 0.88f, 0.62f}}});
  }
  return true;
}

void Renderer::Shutdown() {
  if (queue_ && fence_) WaitIdle();
  ReleaseTargets();
  rtvHeap_.Reset();
  dsvHeap_.Reset();
  gpuMeshes_.clear();
  images_.clear();
  for (auto& u : uploads_) u.clear();
  srvHeap_.Reset();
  psoMesh_.Reset(); psoLine_.Reset(); psoBg_.Reset(); rootSig_.Reset();
  vbCube_.Reset(); ibCube_.Reset(); vbEdges_.Reset(); vbGrid_.Reset();
  vbCyl_.Reset(); ibCyl_.Reset(); vbSph_.Reset(); ibSph_.Reset(); vbAxes_.Reset(); psoOverlay_.Reset();
  for (auto& d : dyn_) d.Reset();
  for (auto& p : dynPtr_) p = nullptr;
  queryHeap_.Reset(); queryReadback_.Reset(); readback_.Reset();
  swap_.Reset();
  list_.Reset();
  for (auto& a : alloc_) a.Reset();
  fence_.Reset();
  if (fenceEvent_) { CloseHandle(fenceEvent_); fenceEvent_ = nullptr; }
  queue_.Reset();
  device_.Reset();
  dxgiAdapter_.Reset();
  factory_.Reset();
}

bool Renderer::CreateDevice(std::string* error) {
  UINT flags = 0;
  if (opt_.debugLayer) {
    ComPtr<ID3D12Debug> dbg;
    if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dbg)))) { dbg->EnableDebugLayer(); flags |= DXGI_CREATE_FACTORY_DEBUG; }
  }
  if (Check(CreateDXGIFactory2(flags, IID_PPV_ARGS(&factory_)), error, "CreateDXGIFactory2") < 0) return false;
  auto adapters = EnumerateAdapters(opt_.adapterLuidLowOverride);
  const AdapterInfo* chosen = nullptr;
  for (auto& a : adapters) if (a.selected) chosen = &a;
  if (!chosen) {
    if (error) *error = "no hardware D3D12 adapter available (software adapters are not used)";
    return false;
  }
  adapter_ = *chosen;
  if (Check(factory_->EnumAdapterByLuid(adapter_.luid, IID_PPV_ARGS(&dxgiAdapter_)), error, "EnumAdapterByLuid") < 0) return false;
  if (Check(D3D12CreateDevice(dxgiAdapter_.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device_)), error, "D3D12CreateDevice") < 0) return false;
  D3D12_COMMAND_QUEUE_DESC qd{};
  qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
  if (Check(device_->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue_)), error, "CreateCommandQueue") < 0) return false;
  for (auto& a : alloc_)
    if (Check(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&a)), error, "CreateCommandAllocator") < 0) return false;
  if (Check(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc_[0].Get(), nullptr, IID_PPV_ARGS(&list_)), error, "CreateCommandList") < 0) return false;
  list_->Close();
  if (Check(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)), error, "CreateFence") < 0) return false;
  fenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  fenceValue_ = 0;
  for (auto& f : frameFence_) f = 0;
  frameIndex_ = 0;
  telem_.adapter = Utf8(adapter_.name);
  telem_.compositionSwapChain = opt_.composition;
  queue_->GetTimestampFrequency(&timestampFreq_);
  return true;
}

bool Renderer::CreateSwapChain(std::string* error) {
  DXGI_SWAP_CHAIN_DESC1 sd{};
  sd.Width = width_;
  sd.Height = height_;
  sd.Format = kBackFormat;
  sd.SampleDesc.Count = 1;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sd.BufferCount = kFrames;
  sd.Scaling = DXGI_SCALING_STRETCH;
  sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
  sd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
  ComPtr<IDXGISwapChain1> sc;
  if (Check(factory_->CreateSwapChainForComposition(queue_.Get(), &sd, nullptr, &sc), error, "CreateSwapChainForComposition") < 0) return false;
  return SUCCEEDED(sc.As(&swap_));
}

bool Renderer::CreateTargets() {
  if (!rtvHeap_) {
    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kFrames + 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE};  // + the multisampled target
    if (FAILED(device_->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rtvHeap_)))) return false;
    D3D12_DESCRIPTOR_HEAP_DESC dd{D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE};
    if (FAILED(device_->CreateDescriptorHeap(&dd, IID_PPV_ARGS(&dsvHeap_)))) return false;
    rtvSize_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
  }
  D3D12_CPU_DESCRIPTOR_HANDLE h = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
  D3D12_RENDER_TARGET_VIEW_DESC rvd{};
  rvd.Format = kRtvFormat;
  rvd.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
  if (opt_.composition) {
    for (UINT i = 0; i < kFrames; ++i) {
      if (FAILED(swap_->GetBuffer(i, IID_PPV_ARGS(&backbuffers_[i])))) return false;
      device_->CreateRenderTargetView(backbuffers_[i].Get(), &rvd, h);
      h.ptr += rtvSize_;
    }
  } else {
    D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = width_;
    rd.Height = height_;
    rd.DepthOrArraySize = rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;
    rd.SampleDesc.Count = 1;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    if (opt_.sharedTarget) rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
    D3D12_CLEAR_VALUE cv{kRtvFormat, {0, 0, 0, 1}};
    if (FAILED(device_->CreateCommittedResource(&hp, opt_.sharedTarget ? D3D12_HEAP_FLAG_SHARED : D3D12_HEAP_FLAG_NONE, &rd,
                                                opt_.sharedTarget ? D3D12_RESOURCE_STATE_COMMON : D3D12_RESOURCE_STATE_RENDER_TARGET, opt_.sharedTarget ? nullptr : &cv,
                                                IID_PPV_ARGS(&offscreen_)))) return false;
    device_->CreateRenderTargetView(offscreen_.Get(), &rvd, h);
  }
  D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_DEFAULT};
  D3D12_RESOURCE_DESC dd{};
  dd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  dd.Width = width_;
  dd.Height = height_;
  dd.DepthOrArraySize = dd.MipLevels = 1;
  dd.Format = kDepthFormat;
  dd.SampleDesc.Count = kMsaa;
  dd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
  D3D12_CLEAR_VALUE dcv{};
  dcv.Format = kDepthFormat;
  dcv.DepthStencil.Depth = 0.0f;
  if (FAILED(device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &dd, D3D12_RESOURCE_STATE_DEPTH_WRITE, &dcv, IID_PPV_ARGS(&depth_)))) return false;
  D3D12_DEPTH_STENCIL_VIEW_DESC dvd{};
  dvd.Format = kDepthFormat;
  dvd.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DMS;
  device_->CreateDepthStencilView(depth_.Get(), &dvd, dsvHeap_->GetCPUDescriptorHandleForHeapStart());
  {  // multisampled colour target (the final target is a resolve destination)
    D3D12_RESOURCE_DESC md{};
    md.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    md.Width = width_;
    md.Height = height_;
    md.DepthOrArraySize = md.MipLevels = 1;
    md.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;
    md.SampleDesc.Count = kMsaa;
    md.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE mcv{kRtvFormat, {0.01f, 0.015f, 0.03f, 1.f}};
    if (FAILED(device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &md, D3D12_RESOURCE_STATE_RENDER_TARGET, &mcv, IID_PPV_ARGS(&msaaColor_)))) return false;
    D3D12_RENDER_TARGET_VIEW_DESC mrv{};
    mrv.Format = kRtvFormat;
    mrv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DMS;
    D3D12_CPU_DESCRIPTOR_HANDLE mh = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    mh.ptr += (SIZE_T)kFrames * rtvSize_;
    device_->CreateRenderTargetView(msaaColor_.Get(), &mrv, mh);
  }
  telem_.width = width_;
  telem_.height = height_;
  return true;
}

void Renderer::ReleaseTargets() {
  for (auto& b : backbuffers_) b.Reset();
  offscreen_.Reset();
  depth_.Reset();
  msaaColor_.Reset();
}

bool Renderer::CreateGpuResources(std::string* error) {
  // root signature: root constants (b0), two single-descriptor SRV tables (t0, t1: material images) and one anisotropic wrap sampler
  D3D12_DESCRIPTOR_RANGE range[2] = {{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND}, {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND}};
  D3D12_ROOT_PARAMETER rp[3]{};
  rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
  rp[0].Constants = {0, 0, sizeof(Cb) / 4};
  rp[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
  for (int k = 1; k <= 2; ++k) {
    rp[k].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    rp[k].DescriptorTable = {1, &range[k - 1]};
    rp[k].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  }
  D3D12_STATIC_SAMPLER_DESC ss{};
  ss.Filter = D3D12_FILTER_ANISOTROPIC;
  ss.AddressU = ss.AddressV = ss.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
  ss.MaxAnisotropy = 8;
  ss.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
  ss.MaxLOD = D3D12_FLOAT32_MAX;
  ss.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  D3D12_ROOT_SIGNATURE_DESC rsd{3, rp, 1, &ss, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
  ComPtr<ID3DBlob> blob, errs;
  if (Check(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errs), error, "SerializeRootSignature") < 0) return false;
  if (Check(device_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rootSig_)), error, "CreateRootSignature") < 0) return false;
  images_.clear();
  for (auto& u : uploads_) u.clear();
  nextSrv_ = 0;
  srvHeap_.Reset();
  {
    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kSrvCapacity, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    if (Check(device_->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&srvHeap_)), error, "CreateDescriptorHeap(SRV)") < 0) return false;
    srvInc_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    auto w = std::make_shared<ImageData>();
    w->width = w->height = 1;
    w->rgba = {255, 255, 255, 255};
    white_ = w;
  }

  auto compile = [&](const char* entry, const char* target, ComPtr<ID3DBlob>& out) {
    ComPtr<ID3DBlob> e;
    HRESULT hr = D3DCompile(kShaderSource, strlen(kShaderSource), "viewport.hlsl", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &out, &e);
    if (FAILED(hr) && error && e) *error = std::string("HLSL: ") + (const char*)e->GetBufferPointer();
    return SUCCEEDED(hr);
  };
  ComPtr<ID3DBlob> vsMesh, psMesh, vsLine, psLine, vsBg, psBg;
  if (!compile("VSMesh", "vs_5_1", vsMesh) || !compile("PSMesh", "ps_5_1", psMesh) || !compile("VSLine", "vs_5_1", vsLine) ||
      !compile("PSLine", "ps_5_1", psLine) || !compile("VSBg", "vs_5_1", vsBg) || !compile("PSBg", "ps_5_1", psBg))
    return false;

  D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
  pd.pRootSignature = rootSig_.Get();
  pd.SampleMask = UINT_MAX;
  pd.RasterizerState = {D3D12_FILL_MODE_SOLID, D3D12_CULL_MODE_BACK, TRUE /*front CCW*/, 0, 0, 0, TRUE, FALSE, FALSE, 0, D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF};
  pd.NumRenderTargets = 1;
  pd.RTVFormats[0] = kRtvFormat;
  pd.DSVFormat = kDepthFormat;
  pd.SampleDesc.Count = kMsaa;
  pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  D3D12_RENDER_TARGET_BLEND_DESC rb{};
  rb.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
  pd.BlendState.RenderTarget[0] = rb;
  pd.DepthStencilState = {TRUE, D3D12_DEPTH_WRITE_MASK_ALL, D3D12_COMPARISON_FUNC_GREATER, FALSE, 0, 0, {}, {}};

  D3D12_INPUT_ELEMENT_DESC meshLayout[] = {
      {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}};
  pd.InputLayout = {meshLayout, 2};
  pd.VS = {vsMesh->GetBufferPointer(), vsMesh->GetBufferSize()};
  pd.PS = {psMesh->GetBufferPointer(), psMesh->GetBufferSize()};
  if (Check(device_->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&psoMesh_)), error, "PSO mesh") < 0) return false;

  D3D12_INPUT_ELEMENT_DESC lineLayout[] = {
      {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}};
  pd.InputLayout = {lineLayout, 2};
  pd.VS = {vsLine->GetBufferPointer(), vsLine->GetBufferSize()};
  pd.PS = {psLine->GetBufferPointer(), psLine->GetBufferSize()};
  pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
  rb.BlendEnable = TRUE;
  rb.SrcBlend = D3D12_BLEND_SRC_ALPHA;
  rb.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
  rb.BlendOp = D3D12_BLEND_OP_ADD;
  rb.SrcBlendAlpha = D3D12_BLEND_ONE;
  rb.DestBlendAlpha = D3D12_BLEND_ZERO;
  rb.BlendOpAlpha = D3D12_BLEND_OP_ADD;
  pd.BlendState.RenderTarget[0] = rb;
  pd.DepthStencilState = {TRUE, D3D12_DEPTH_WRITE_MASK_ZERO, D3D12_COMPARISON_FUNC_GREATER_EQUAL, FALSE, 0, 0, {}, {}};
  if (Check(device_->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&psoLine_)), error, "PSO line") < 0) return false;
  pd.DepthStencilState = {FALSE, D3D12_DEPTH_WRITE_MASK_ZERO, D3D12_COMPARISON_FUNC_ALWAYS, FALSE, 0, 0, {}, {}};  // gizmo overlay: always on top
  if (Check(device_->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&psoOverlay_)), error, "PSO overlay") < 0) return false;

  pd.InputLayout = {nullptr, 0};
  pd.VS = {vsBg->GetBufferPointer(), vsBg->GetBufferSize()};
  pd.PS = {psBg->GetBufferPointer(), psBg->GetBufferSize()};
  pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
  pd.BlendState.RenderTarget[0] = D3D12_RENDER_TARGET_BLEND_DESC{FALSE, FALSE, {}, {}, {}, {}, {}, {}, D3D12_LOGIC_OP_NOOP, D3D12_COLOR_WRITE_ENABLE_ALL};
  pd.DepthStencilState = {FALSE, D3D12_DEPTH_WRITE_MASK_ZERO, D3D12_COMPARISON_FUNC_ALWAYS, FALSE, 0, 0, {}, {}};
  if (Check(device_->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&psoBg_)), error, "PSO bg") < 0) return false;

  // unit cube (CCW outward) + edge lines + grid
  std::vector<MeshV> v;
  std::vector<uint16_t> idx;
  struct Face { float n[3], u[3], w[3]; };
  const Face faces[6] = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}}, {{0, 1, 0}, {0, 0, 1}, {1, 0, 0}},
                         {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}}, {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}}, {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}}};
  for (const Face& f : faces) {
    uint16_t b = (uint16_t)v.size();
    for (auto [su, sw] : {std::pair{-1.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {-1.f, 1.f}}) {
      MeshV m{};
      for (int k = 0; k < 3; ++k) { m.p[k] = f.n[k] * 0.5f + f.u[k] * 0.5f * su + f.w[k] * 0.5f * sw; m.n[k] = f.n[k]; }
      v.push_back(m);
    }
    for (int i : {0, 1, 2, 0, 2, 3}) idx.push_back((uint16_t)(b + i));
  }
  vbCube_ = UploadBuffer(device_.Get(), v.data(), v.size() * sizeof(MeshV));
  ibCube_ = UploadBuffer(device_.Get(), idx.data(), idx.size() * 2);

  std::vector<LineV> e;
  const float c[4] = {0.22f, 0.84f, 0.93f, 1.f};
  auto corner = [](int i) { return std::array<float, 3>{(i & 1) ? .5f : -.5f, (i & 2) ? .5f : -.5f, (i & 4) ? .5f : -.5f}; };
  for (int i = 0; i < 8; ++i)
    for (int bit : {1, 2, 4})
      if (!(i & bit)) {
        auto a = corner(i), b = corner(i | bit);
        e.push_back({{a[0], a[1], a[2]}, {c[0], c[1], c[2], c[3]}});
        e.push_back({{b[0], b[1], b[2]}, {c[0], c[1], c[2], c[3]}});
      }
  vbEdges_ = UploadBuffer(device_.Get(), e.data(), e.size() * sizeof(LineV));

  // cylinder (Z axis, radius 0.5, height 1) and sphere (radius 0.5) share the MeshV layout with the cube
  auto upload = [&](std::vector<MeshV>& vv, std::vector<uint16_t>& ii, ComPtr<ID3D12Resource>& vb, ComPtr<ID3D12Resource>& ib, uint32_t* n) {
    vb = UploadBuffer(device_.Get(), vv.data(), vv.size() * sizeof(MeshV));
    ib = UploadBuffer(device_.Get(), ii.data(), ii.size() * 2);
    *n = (uint32_t)ii.size();
  };
  {
    std::vector<MeshV> cv;
    std::vector<uint16_t> ci;
    const int seg = 40;
    for (int s = 0; s <= seg; ++s) {
      float a = 6.2831853f * (float)s / (float)seg, cx = cosf(a), sy = sinf(a);
      cv.push_back({{0.5f * cx, 0.5f * sy, -0.5f}, {cx, sy, 0}});
      cv.push_back({{0.5f * cx, 0.5f * sy, 0.5f}, {cx, sy, 0}});
    }
    for (int s = 0; s < seg; ++s) {
      uint16_t i = (uint16_t)(s * 2);
      for (int k : {0, 2, 1, 1, 2, 3}) ci.push_back((uint16_t)(i + k));
    }
    for (float z : {0.5f, -0.5f}) {
      uint16_t c0 = (uint16_t)cv.size();
      cv.push_back({{0, 0, z}, {0, 0, z > 0 ? 1.f : -1.f}});
      for (int s = 0; s <= seg; ++s) {
        float a = 6.2831853f * (float)s / (float)seg;
        cv.push_back({{0.5f * cosf(a), 0.5f * sinf(a), z}, {0, 0, z > 0 ? 1.f : -1.f}});
      }
      for (int s = 0; s < seg; ++s) {
        if (z > 0) { ci.push_back(c0); ci.push_back((uint16_t)(c0 + 1 + s)); ci.push_back((uint16_t)(c0 + 2 + s)); }
        else { ci.push_back(c0); ci.push_back((uint16_t)(c0 + 2 + s)); ci.push_back((uint16_t)(c0 + 1 + s)); }
      }
    }
    upload(cv, ci, vbCyl_, ibCyl_, &cylIdx_);
    std::vector<MeshV> sv;
    std::vector<uint16_t> si;
    const int sg = 32, rg = 16;
    for (int r = 0; r <= rg; ++r) {
      float th = 3.14159265f * (float)r / (float)rg;
      for (int s = 0; s <= sg; ++s) {
        float ph = 6.2831853f * (float)s / (float)sg;
        float nx = sinf(th) * cosf(ph), ny = sinf(th) * sinf(ph), nz = cosf(th);
        sv.push_back({{nx * 0.5f, ny * 0.5f, nz * 0.5f}, {nx, ny, nz}});
      }
    }
    for (int r = 0; r < rg; ++r)
      for (int s = 0; s < sg; ++s) {
        uint16_t a = (uint16_t)(r * (sg + 1) + s), b = (uint16_t)(a + sg + 1);
        si.push_back(a); si.push_back((uint16_t)(a + 1)); si.push_back(b);
        si.push_back((uint16_t)(a + 1)); si.push_back((uint16_t)(b + 1)); si.push_back(b);
      }
    upload(sv, si, vbSph_, ibSph_, &sphIdx_);
  }
  {
    // frame glyph: three short coloured axes (kind "frame" has no solid geometry)
    std::vector<LineV> ax = {{{0, 0, 0}, {0.95f, 0.30f, 0.35f, 1}}, {{0.3f, 0, 0}, {0.95f, 0.30f, 0.35f, 1}},
                             {{0, 0, 0}, {0.35f, 0.90f, 0.45f, 1}}, {{0, 0.3f, 0}, {0.35f, 0.90f, 0.45f, 1}},
                             {{0, 0, 0}, {0.35f, 0.55f, 1.0f, 1}},  {{0, 0, 0.3f}, {0.35f, 0.55f, 1.0f, 1}}};
    vbAxes_ = UploadBuffer(device_.Get(), ax.data(), ax.size() * sizeof(LineV));
  }
  // per-frame dynamic line buffers (gizmo overlay), persistently mapped upload heaps
  for (uint32_t i = 0; i < kFrames; ++i) {
    D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_UPLOAD};
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = kDynVerts * sizeof(LineV);
    rd.Height = rd.DepthOrArraySize = rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&dyn_[i])))) {
      if (error) *error = "dynamic buffer creation failed";
      return false;
    }
    D3D12_RANGE none{0, 0};
    dyn_[i]->Map(0, &none, (void**)&dynPtr_[i]);
  }

  std::vector<LineV> g;
  const int half = 30;
  for (int i = -half; i <= half; ++i) {
    if (i == 0) continue;
    float a = (i % 5 == 0) ? 0.24f : 0.10f;
    float f = (float)i;
    g.push_back({{f, -(float)half, 0}, {0.55f, 0.65f, 0.85f, a}});
    g.push_back({{f, (float)half, 0}, {0.55f, 0.65f, 0.85f, a}});
    g.push_back({{-(float)half, f, 0}, {0.55f, 0.65f, 0.85f, a}});
    g.push_back({{(float)half, f, 0}, {0.55f, 0.65f, 0.85f, a}});
  }
  const float H = (float)half;
  g.push_back({{-H, 0, 0}, {0.95f, 0.30f, 0.35f, 0.7f}}); g.push_back({{H, 0, 0}, {0.95f, 0.30f, 0.35f, 0.7f}});
  g.push_back({{0, -H, 0}, {0.35f, 0.90f, 0.45f, 0.7f}}); g.push_back({{0, H, 0}, {0.35f, 0.90f, 0.45f, 0.7f}});
  g.push_back({{0, 0, 0}, {0.35f, 0.55f, 1.f, 0.9f}});    g.push_back({{0, 0, 2.f}, {0.35f, 0.55f, 1.f, 0.9f}});
  gridVerts_ = (uint32_t)g.size();
  vbGrid_ = UploadBuffer(device_.Get(), g.data(), g.size() * sizeof(LineV));
  if (!vbCube_ || !ibCube_ || !vbEdges_ || !vbGrid_) {
    if (error) *error = "vertex buffer creation failed";
    return false;
  }

  // GPU timestamps: 2 per in-flight frame
  D3D12_QUERY_HEAP_DESC qd{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, kFrames * 2, 0};
  if (SUCCEEDED(device_->CreateQueryHeap(&qd, IID_PPV_ARGS(&queryHeap_)))) {
    D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_READBACK};
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = kFrames * 2 * sizeof(uint64_t);
    rd.Height = rd.DepthOrArraySize = rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&queryReadback_));
  }
  return true;
}

// ---------------------------------------------------------------- frame
void Renderer::WaitIdle() {
  if (!queue_ || !fence_) return;
  const uint64_t v = ++fenceValue_;
  if (FAILED(queue_->Signal(fence_.Get(), v))) return;
  if (fence_->GetCompletedValue() < v) {
    fence_->SetEventOnCompletion(v, fenceEvent_);
    WaitForSingleObject(fenceEvent_, 3000);  // bounded: a removed device must not hang the host
  }
}

void Renderer::Resize(uint32_t w, uint32_t h) {
  w = std::max(1u, w);
  h = std::max(1u, h);
  if (!device_ || (w == width_ && h == height_)) return;
  WaitIdle();
  ReleaseTargets();
  width_ = w;
  height_ = h;
  if (opt_.composition && swap_) {
    HRESULT hr = swap_->ResizeBuffers(kFrames, w, h, kBackFormat, 0);
    if (FAILED(hr)) { deviceLostHook_ = true; return; }
  }
  if (!CreateTargets()) deviceLostHook_ = true;
  readback_.Reset();
  if (opt_.sharedTarget && onTargetRecreated) onTargetRecreated();
}

XMMATRIX Renderer::ViewProj() const {
  XMFLOAT3 e = cam_.Eye();
  XMMATRIX view = XMMatrixLookAtRH(XMLoadFloat3(&e), XMLoadFloat3(&cam_.target), XMVectorSet(0, 0, 1, 0));
  float aspect = (float)width_ / (float)height_;
  float nearZ = std::max(0.01f, cam_.distance * 0.01f), farZ = cam_.distance * 400.f + 200.f;
  // reversed-Z: near maps to depth 1, far to 0 (swapped plane arguments); with a float depth buffer this removes most z-fighting
  XMMATRIX proj = cam_.orthographic ? XMMatrixOrthographicRH(cam_.distance * aspect, cam_.distance, farZ, nearZ)
                                    : XMMatrixPerspectiveFovRH(XMConvertToRadians(45.f), aspect, farZ, nearZ);
  return view * proj;
}

uint32_t Renderer::EnsureImage(ID3D12GraphicsCommandList* cl, const std::shared_ptr<const ImageData>& img) {
  const std::shared_ptr<const ImageData>& use = img ? img : white_;
  if (!use) return 0;
  if (auto it = images_.find(use.get()); it != images_.end()) return it->second.slot;
  if (use->width == 0 || use->height == 0 || use->rgba.size() < (size_t)use->width * use->height * 4) return 0;
  if (nextSrv_ >= kSrvCapacity) return 0;  // out of descriptor slots: later images fall back to white (256 distinct images per scene)
  // CPU mip chain (2x2 box filter): without it textures shimmer when the camera moves away
  std::vector<std::vector<uint8_t>> levels;
  std::vector<std::pair<uint32_t, uint32_t>> dims;
  levels.push_back(std::vector<uint8_t>(use->rgba.begin(), use->rgba.begin() + (std::ptrdiff_t)((size_t)use->width * use->height * 4)));
  dims.push_back({use->width, use->height});
  while (dims.back().first > 1 || dims.back().second > 1) {
    const auto [w, h] = dims.back();
    const uint32_t nw = std::max(1u, w / 2), nh = std::max(1u, h / 2);
    std::vector<uint8_t> next((size_t)nw * nh * 4);
    const auto& src = levels.back();
    for (uint32_t y = 0; y < nh; ++y)
      for (uint32_t x = 0; x < nw; ++x)
        for (int c = 0; c < 4; ++c) {
          const uint32_t x0 = std::min(w - 1, x * 2), x1 = std::min(w - 1, x * 2 + 1), y0 = std::min(h - 1, y * 2), y1 = std::min(h - 1, y * 2 + 1);
          const uint32_t sum = src[((size_t)y0 * w + x0) * 4 + c] + src[((size_t)y0 * w + x1) * 4 + c] + src[((size_t)y1 * w + x0) * 4 + c] + src[((size_t)y1 * w + x1) * 4 + c];
          next[((size_t)y * nw + x) * 4 + c] = (uint8_t)((sum + 2) / 4);
        }
    levels.push_back(std::move(next));
    dims.push_back({nw, nh});
  }
  D3D12_RESOURCE_DESC td{};
  td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  td.Width = use->width;
  td.Height = use->height;
  td.DepthOrArraySize = 1;
  td.MipLevels = (UINT16)levels.size();
  td.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
  td.SampleDesc.Count = 1;
  D3D12_HEAP_PROPERTIES defaultHeap{D3D12_HEAP_TYPE_DEFAULT};
  GpuImage gi;
  if (FAILED(device_->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&gi.tex)))) return 0;
  std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> fp(levels.size());
  std::vector<UINT> rows(levels.size());
  std::vector<UINT64> rowBytes(levels.size());
  UINT64 total = 0;
  device_->GetCopyableFootprints(&td, 0, (UINT)levels.size(), 0, fp.data(), rows.data(), rowBytes.data(), &total);
  D3D12_HEAP_PROPERTIES uploadHeap{D3D12_HEAP_TYPE_UPLOAD};
  D3D12_RESOURCE_DESC bd{};
  bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  bd.Width = total;
  bd.Height = bd.DepthOrArraySize = bd.MipLevels = 1;
  bd.SampleDesc.Count = 1;
  bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  ComPtr<ID3D12Resource> upload;
  if (FAILED(device_->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload)))) return 0;
  uint8_t* mapped = nullptr;
  D3D12_RANGE none{0, 0};
  if (FAILED(upload->Map(0, &none, (void**)&mapped))) return 0;
  for (size_t m = 0; m < levels.size(); ++m)
    for (UINT r = 0; r < rows[m]; ++r)
      memcpy(mapped + fp[m].Offset + (size_t)r * fp[m].Footprint.RowPitch, levels[m].data() + (size_t)r * dims[m].first * 4, (size_t)dims[m].first * 4);
  upload->Unmap(0, nullptr);
  for (size_t m = 0; m < levels.size(); ++m) {
    D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
    dst.pResource = gi.tex.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.SubresourceIndex = (UINT)m;
    src.pResource = upload.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint = fp[m];
    cl->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
  }
  auto bar = Transition(gi.tex.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  cl->ResourceBarrier(1, &bar);
  D3D12_SHADER_RESOURCE_VIEW_DESC sv{};
  sv.Format = td.Format;
  sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  sv.Texture2D.MipLevels = (UINT)levels.size();
  gi.slot = nextSrv_++;
  D3D12_CPU_DESCRIPTOR_HANDLE h = srvHeap_->GetCPUDescriptorHandleForHeapStart();
  h.ptr += (SIZE_T)gi.slot * srvInc_;
  device_->CreateShaderResourceView(gi.tex.Get(), &sv, h);
  gi.keep = use;
  uploads_[curSlot_].push_back(std::move(upload));
  const uint32_t slot = gi.slot;
  images_[use.get()] = std::move(gi);
  return slot;
}

void Renderer::Record(ID3D12GraphicsCommandList* cl, D3D12_CPU_DESCRIPTOR_HANDLE rtv, ID3D12Resource*) {
  D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
  cl->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
  const float clear[4] = {0.01f, 0.015f, 0.03f, 1.f};
  cl->ClearRenderTargetView(rtv, clear, 0, nullptr);
  cl->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 0.f, 0, 0, nullptr);  // reversed-Z: far = 0
  D3D12_VIEWPORT vp{0, 0, (float)width_, (float)height_, 0, 1};
  D3D12_RECT sc{0, 0, (LONG)width_, (LONG)height_};
  cl->RSSetViewports(1, &vp);
  cl->RSSetScissorRects(1, &sc);
  cl->SetGraphicsRootSignature(rootSig_.Get());

  {
    ID3D12DescriptorHeap* heaps[] = {srvHeap_.Get()};
    cl->SetDescriptorHeaps(1, heaps);
    EnsureImage(cl, white_);  // slot 0
  }
  const auto gpuAt = [&](uint32_t slot) { D3D12_GPU_DESCRIPTOR_HANDLE h = srvHeap_->GetGPUDescriptorHandleForHeapStart(); h.ptr += (UINT64)slot * srvInc_; return h; };
  cl->SetGraphicsRootDescriptorTable(1, gpuAt(0));
  cl->SetGraphicsRootDescriptorTable(2, gpuAt(0));
  XMFLOAT3 eye = cam_.Eye();
  Cb cb{};
  XMStoreFloat4x4(&cb.vp, ViewProj());
  XMStoreFloat4x4(&cb.model, XMMatrixIdentity());
  cb.color = {1, 1, 1, 1};
  cb.misc = {eye.x, eye.y, eye.z, 45.f};
  auto push = [&](const XMMATRIX& model, XMFLOAT4 color, float selected, const SurfaceMat* sm = nullptr) {
    XMStoreFloat4x4(&cb.model, model);
    cb.color = color;
    cb.misc2 = {0, selected, 0, 0};
    cb.tA = cb.tB = cb.m1 = cb.m2 = {0, 0, 0, 0};
    if (sm && sm->use) {
      const uint32_t fl = 1u | (sm->img[0] ? 2u : 0u) | (sm->hasB ? 4u : 0u) | (sm->multiply ? 8u : 0u) | (sm->hasB && sm->img[1] ? 16u : 0u);
      cb.tA = {sm->tint[0][0], sm->tint[0][1], sm->tint[0][2], (float)fl};
      cb.tB = {sm->tint[1][0], sm->tint[1][1], sm->tint[1][2], sm->mix};
      cb.m1 = {sm->roughness, sm->metallic, sm->tiling[0][0], sm->tiling[0][1]};
      cb.m2 = {sm->tiling[1][0], sm->tiling[1][1], 0, 0};
      cl->SetGraphicsRootDescriptorTable(1, gpuAt(sm->img[0] ? EnsureImage(cl, sm->img[0]) : 0));
      cl->SetGraphicsRootDescriptorTable(2, gpuAt(sm->hasB && sm->img[1] ? EnsureImage(cl, sm->img[1]) : 0));
    }
    cl->SetGraphicsRoot32BitConstants(0, sizeof(Cb) / 4, &cb, 0);
  };

  // background
  push(XMMatrixIdentity(), {1, 1, 1, 1}, 0);
  cl->SetPipelineState(psoBg_.Get());
  cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  cl->DrawInstanced(3, 1, 0, 0);

  // grid + axes
  cl->SetPipelineState(psoLine_.Get());
  cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
  D3D12_VERTEX_BUFFER_VIEW vbv{vbGrid_->GetGPUVirtualAddress(), gridVerts_ * (UINT)sizeof(LineV), sizeof(LineV)};
  cl->IASetVertexBuffers(0, 1, &vbv);
  push(XMMatrixIdentity(), {1, 1, 1, 1}, 0);
  if (showGrid) cl->DrawInstanced(gridVerts_, 1, 0, 0);

  // solids (box / cylinder / sphere share one pipeline; "frame" is drawn as axes below)
  cl->SetPipelineState(psoMesh_.Get());
  cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  auto modelOf = [](const SceneObject& o, bool withScale) {
    XMMATRIX s = withScale ? XMMatrixScaling(o.size.x, o.size.y, o.size.z) : XMMatrixIdentity();
    return s * XMMatrixRotationQuaternion(XMLoadFloat4(&o.rotation)) * XMMatrixTranslation(o.position.x, o.position.y, o.position.z);
  };
  struct Geo { ID3D12Resource* vb; ID3D12Resource* ib; uint32_t vbytes, n; };
  const Geo geos[3] = {{vbCube_.Get(), ibCube_.Get(), 24 * (UINT)sizeof(MeshV), 36}, {vbCyl_.Get(), ibCyl_.Get(), 0, cylIdx_}, {vbSph_.Get(), ibSph_.Get(), 0, sphIdx_}};
  for (const auto& o : objects_) {
    if (o.shape == Shape::Frame || o.shape == Shape::Mesh) continue;
    const Geo& g = geos[(int)o.shape];
    D3D12_VERTEX_BUFFER_VIEW mv{g.vb->GetGPUVirtualAddress(), (UINT)g.vb->GetDesc().Width, sizeof(MeshV)};
    D3D12_INDEX_BUFFER_VIEW iv{g.ib->GetGPUVirtualAddress(), g.n * 2, DXGI_FORMAT_R16_UINT};
    cl->IASetVertexBuffers(0, 1, &mv);
    cl->IASetIndexBuffer(&iv);
    push(modelOf(o, true), {o.color.x, o.color.y, o.color.z, 1}, o.id == selected_ ? 1.f : 0.f, &o.mat);
    cl->DrawIndexedInstanced(g.n, 1, 0, 0, 0);
  }

  // imported meshes: one draw per material subset (authored colour * node tint)
  for (const auto& o : objects_) {
    if (o.shape != Shape::Mesh) continue;
    GpuMesh* g = EnsureMesh(o.mesh);
    if (!g) continue;
    D3D12_VERTEX_BUFFER_VIEW mv{g->vb->GetGPUVirtualAddress(), (UINT)g->vb->GetDesc().Width, sizeof(MeshV)};
    D3D12_INDEX_BUFFER_VIEW iv{g->ib->GetGPUVirtualAddress(), (UINT)g->ib->GetDesc().Width, DXGI_FORMAT_R32_UINT};
    cl->IASetVertexBuffers(0, 1, &mv);
    cl->IASetIndexBuffer(&iv);
    const XMMATRIX mm = modelOf(o, true);
    for (const auto& sub : o.mesh->subsets) {
      push(mm, {sub.color[0] * o.color.x, sub.color[1] * o.color.y, sub.color[2] * o.color.z, 1}, o.id == selected_ ? 1.f : 0.f, &o.mat);
      cl->DrawIndexedInstanced(sub.count, 1, sub.first, 0, 0);
    }
  }

  // frames (no geometry): small RGB axes, depth tested
  cl->SetPipelineState(psoLine_.Get());
  cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
  {
    D3D12_VERTEX_BUFFER_VIEW av{vbAxes_->GetGPUVirtualAddress(), 6 * (UINT)sizeof(LineV), sizeof(LineV)};
    cl->IASetVertexBuffers(0, 1, &av);
    for (const auto& o : objects_) {
      if (o.shape != Shape::Frame) continue;
      push(modelOf(o, true), o.id == selected_ ? XMFLOAT4{1, 1, 1, 1} : XMFLOAT4{0.8f, 0.8f, 0.8f, 1}, 0);  // the node scale sizes the axes (1 = the default 0.3 m triad)
      cl->DrawInstanced(6, 1, 0, 0);
    }
  }

  // selection outline: bounds edges of the selected object
  if (selected_) {
    D3D12_VERTEX_BUFFER_VIEW ev{vbEdges_->GetGPUVirtualAddress(), 24 * (UINT)sizeof(LineV), sizeof(LineV)};
    cl->IASetVertexBuffers(0, 1, &ev);
    for (const auto& o : objects_) {
      if (o.id != selected_) continue;
      SceneObject b = o;
      if (o.shape == Shape::Frame) b.size = {0.3f * o.size.x, 0.3f * o.size.x, 0.3f * o.size.x};
      b.size = {b.size.x * 1.004f, b.size.y * 1.004f, b.size.z * 1.004f};
      if (o.shape == Shape::Mesh && o.mesh) {  // unit cube -> mesh bounds (extent, then centre offset in the mesh's own space), then the node transform
        const auto& mb = *o.mesh;
        const XMMATRIX ext = XMMatrixScaling(std::max(mb.boundsMax[0] - mb.boundsMin[0], 1e-4f), std::max(mb.boundsMax[1] - mb.boundsMin[1], 1e-4f), std::max(mb.boundsMax[2] - mb.boundsMin[2], 1e-4f));
        const XMMATRIX cen = XMMatrixTranslation((mb.boundsMin[0] + mb.boundsMax[0]) / 2, (mb.boundsMin[1] + mb.boundsMax[1]) / 2, (mb.boundsMin[2] + mb.boundsMax[2]) / 2);
        push(ext * cen * modelOf(b, true), {1, 1, 1, 1}, 0);
      } else {
        push(modelOf(b, true), {1, 1, 1, 1}, 0);
      }
      cl->DrawInstanced(24, 1, 0, 0);
    }
  }

  // gizmo overlay (always on top)
  if (gizmoMode_ != GizmoMode::None && selected_) {
    std::vector<LineV> gl;
    BuildGizmoLines(&gl);
    if (!gl.empty() && gl.size() <= kDynVerts) {
      memcpy(dynPtr_[curSlot_], gl.data(), gl.size() * sizeof(LineV));
      cl->SetPipelineState(psoOverlay_.Get());
      D3D12_VERTEX_BUFFER_VIEW dv{dyn_[curSlot_]->GetGPUVirtualAddress(), (UINT)(gl.size() * sizeof(LineV)), sizeof(LineV)};
      cl->IASetVertexBuffers(0, 1, &dv);
      push(XMMatrixIdentity(), {1, 1, 1, 1}, 0);
      cl->DrawInstanced((UINT)gl.size(), 1, 0, 0);
    }
  }
}

void Renderer::RenderFrame() {
  if (!device_ || deviceLostHook_) {
    if (!RecoverDevice()) return;
  }
  const auto t0 = std::chrono::steady_clock::now();
  uint32_t fi = opt_.composition ? swap_->GetCurrentBackBufferIndex() : 0;
  uint32_t slot = frameIndex_ % kFrames;
  curSlot_ = slot;

  if (fence_->GetCompletedValue() < frameFence_[slot]) {
    fence_->SetEventOnCompletion(frameFence_[slot], fenceEvent_);
    if (WaitForSingleObject(fenceEvent_, 3000) == WAIT_TIMEOUT) { deviceLostHook_ = true; return; }
  }
  // previous GPU timing for this slot
  if (queryReadback_ && frameFence_[slot] > 0 && timestampFreq_) {
    uint64_t* t = nullptr;
    D3D12_RANGE rr{slot * 16, slot * 16 + 16};
    if (SUCCEEDED(queryReadback_->Map(0, &rr, (void**)&t)) && t) {
      uint64_t a = t[slot * 2], b = t[slot * 2 + 1];
      D3D12_RANGE none{0, 0};
      queryReadback_->Unmap(0, &none);
      if (b > a) {
        float ms = float(b - a) * 1000.f / float(timestampFreq_);
        telem_.gpuFrameMs = telem_.gpuFrameMs == 0 ? ms : telem_.gpuFrameMs * 0.9f + ms * 0.1f;
      }
    }
  }
  uploads_[slot].clear();  // the frame that used these staging buffers has completed
  alloc_[slot]->Reset();
  list_->Reset(alloc_[slot].Get(), nullptr);

  ID3D12Resource* target = opt_.composition ? backbuffers_[fi].Get() : offscreen_.Get();
  D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
  rtv.ptr += (SIZE_T)kFrames * rtvSize_;  // draw into the multisampled target
  if (opt_.composition) {
    auto b = Transition(target, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    list_->ResourceBarrier(1, &b);
  }
  if (opt_.sharedTarget) {
    auto b = Transition(target, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
    list_->ResourceBarrier(1, &b);
  }
  if (queryHeap_) list_->EndQuery(queryHeap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, slot * 2);
  Record(list_.Get(), rtv, target);
  {  // resolve the 4 samples into the final target (still in the render-target state here)
    D3D12_RESOURCE_BARRIER pre[2] = {Transition(msaaColor_.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_RESOLVE_SOURCE), Transition(target, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_RESOLVE_DEST)};
    list_->ResourceBarrier(2, pre);
    list_->ResolveSubresource(target, 0, msaaColor_.Get(), 0, kRtvFormat);
    D3D12_RESOURCE_BARRIER post[2] = {Transition(msaaColor_.Get(), D3D12_RESOURCE_STATE_RESOLVE_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET), Transition(target, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_RENDER_TARGET)};
    list_->ResourceBarrier(2, post);
  }
  if (queryHeap_) {
    list_->EndQuery(queryHeap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, slot * 2 + 1);
    list_->ResolveQueryData(queryHeap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, slot * 2, 2, queryReadback_.Get(), slot * 16);
  }
  if (opt_.composition) {
    auto b = Transition(target, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    list_->ResourceBarrier(1, &b);
  }
  if (opt_.sharedTarget) {
    auto b = Transition(target, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COMMON);
    list_->ResourceBarrier(1, &b);
  }
  list_->Close();
  ID3D12CommandList* lists[] = {list_.Get()};
  queue_->ExecuteCommandLists(1, lists);

  if (opt_.composition) {
    HRESULT hr = swap_->Present(1, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) { deviceLostHook_ = true; }
  }
  frameFence_[slot] = ++fenceValue_;
  queue_->Signal(fence_.Get(), frameFence_[slot]);
  if (!opt_.composition) WaitIdle();  // offscreen: deterministic for tests
  if (FAILED(device_->GetDeviceRemovedReason())) deviceLostHook_ = true;
  ++frameIndex_;
  ++telem_.frames;
  float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
  telem_.cpuFrameMs = telem_.cpuFrameMs == 0 ? ms : telem_.cpuFrameMs * 0.9f + ms * 0.1f;
  if (telem_.frames == 1 || (telem_.frames & 15) == 0) UpdateVideoMemory();
  if (deviceLostHook_) RecoverDevice();
}

void Renderer::UpdateVideoMemory() {
  ComPtr<IDXGIAdapter3> a3;
  if (dxgiAdapter_ && SUCCEEDED(dxgiAdapter_.As(&a3))) {
    DXGI_QUERY_VIDEO_MEMORY_INFO mi{};
    if (SUCCEEDED(a3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mi))) {
      telem_.vramLocalUsed = mi.CurrentUsage;
      telem_.vramLocalBudget = mi.Budget;
    }
  }
}

bool Renderer::RecoverDevice() {
  // Full teardown + recreate from the retained scene description; the document is never lost here.
  const auto objs = objects_;
  const auto cam = cam_;
  const uint32_t sel = selected_;
  const uint32_t recreations = telem_.deviceRecreations + 1;
  const uint64_t frames = telem_.frames;
  Shutdown();
  deviceLostHook_ = false;
  std::string err;
  if (!CreateDevice(&err) || (opt_.composition && !CreateSwapChain(&err)) || !CreateTargets() || !CreateGpuResources(&err)) {
    deviceLostHook_ = true;
    return false;
  }
  objects_ = objs;
  cam_ = cam;
  selected_ = sel;
  telem_.deviceRecreations = recreations;
  telem_.frames = frames;
  if (opt_.composition && onSwapChainRecreated) onSwapChainRecreated();
  if (opt_.sharedTarget && onTargetRecreated) onTargetRecreated();
  return true;
}

HANDLE Renderer::CreateSharedTargetHandle() {
  HANDLE h = nullptr;
  if (!opt_.sharedTarget || !offscreen_) return nullptr;
  if (FAILED(device_->CreateSharedHandle(offscreen_.Get(), nullptr, GENERIC_ALL, nullptr, &h))) return nullptr;
  return h;
}

void Renderer::DebugRemoveDevice() {
  ComPtr<ID3D12Device5> d5;
  if (device_ && SUCCEEDED(device_.As(&d5))) d5->RemoveDevice();
}

// ---------------------------------------------------------------- scene / camera / picking
void Renderer::SetScene(std::vector<SceneObject> o) {
  objects_ = std::move(o);
  if (gpuMeshes_.empty()) return;
  std::vector<const MeshData*> dead;
  for (auto& kv : gpuMeshes_) {
    bool used = false;
    for (const auto& ob : objects_) used = used || (ob.mesh && ob.mesh.get() == kv.first);
    if (!used) dead.push_back(kv.first);
  }
  if (!dead.empty()) {
    WaitIdle();  // the GPU may still read these buffers
    for (auto* d : dead) gpuMeshes_.erase(d);
  }
}

Renderer::GpuMesh* Renderer::EnsureMesh(const std::shared_ptr<const MeshData>& m) {
  if (!m || !device_ || !m->positions || !m->indices || !m->vertexCount || !m->indexCount) return nullptr;
  auto it = gpuMeshes_.find(m.get());
  if (it != gpuMeshes_.end()) return &it->second;
  std::vector<MeshV> verts(m->vertexCount);
  for (uint32_t i = 0; i < m->vertexCount; ++i) {
    memcpy(verts[i].p, &m->positions[(size_t)i * 3], 12);
    if (m->normals) memcpy(verts[i].n, &m->normals[(size_t)i * 3], 12);
    else { verts[i].n[0] = 0; verts[i].n[1] = 0; verts[i].n[2] = 1; }
  }
  GpuMesh g;
  g.vb = UploadBuffer(device_.Get(), verts.data(), verts.size() * sizeof(MeshV));
  g.ib = UploadBuffer(device_.Get(), m->indices, (size_t)m->indexCount * 4);
  if (!g.vb || !g.ib) return nullptr;
  g.keep = m;
  return &gpuMeshes_.emplace(m.get(), std::move(g)).first->second;
}

void Renderer::Orbit(float dx, float dy) {
  cam_.yaw -= dx * 0.008f;
  cam_.pitch = std::clamp(cam_.pitch + dy * 0.008f, -1.5f, 1.5f);
}

void Renderer::Pan(float dx, float dy) {
  XMFLOAT3 e = cam_.Eye();
  XMVECTOR fwd = XMVector3Normalize(XMLoadFloat3(&cam_.target) - XMLoadFloat3(&e));
  XMVECTOR right = XMVector3Normalize(XMVector3Cross(fwd, XMVectorSet(0, 0, 1, 0)));
  XMVECTOR up = XMVector3Cross(right, fwd);
  float s = cam_.distance * 0.0016f;
  XMVECTOR t = XMLoadFloat3(&cam_.target) + (-right * dx + up * dy) * s;
  XMStoreFloat3(&cam_.target, t);
}

void Renderer::Zoom(float ticks) { cam_.distance = std::clamp(cam_.distance * (1.f - ticks * 0.1f), 0.05f, 2000.f); }

void Renderer::FrameAll() { Frame(0); }

void Renderer::Frame(uint32_t onlyId) {
  if (objects_.empty()) return;
  if (onlyId && std::none_of(objects_.begin(), objects_.end(), [&](const SceneObject& o) { return o.id == onlyId; })) onlyId = 0;
  XMFLOAT3 mn{1e9f, 1e9f, 1e9f}, mx{-1e9f, -1e9f, -1e9f};
  for (auto& o : objects_) {
    if (onlyId && o.id != onlyId) continue;
    XMFLOAT3 c = o.position, h{o.size.x / 2, o.size.y / 2, o.size.z / 2};
    if (o.shape == Shape::Mesh && o.mesh) {  // rotated, scaled local bounds -> conservative world box
      const auto& mb = *o.mesh;
      const XMMATRIX m = XMMatrixScaling(o.size.x, o.size.y, o.size.z) * XMMatrixRotationQuaternion(XMLoadFloat4(&o.rotation));
      XMFLOAT3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
      for (int k = 0; k < 8; ++k) {
        XMFLOAT3 w;
        XMStoreFloat3(&w, XMVector3TransformCoord(XMVectorSet((k & 1) ? mb.boundsMax[0] : mb.boundsMin[0], (k & 2) ? mb.boundsMax[1] : mb.boundsMin[1], (k & 4) ? mb.boundsMax[2] : mb.boundsMin[2], 1), m));
        lo = {std::min(lo.x, w.x), std::min(lo.y, w.y), std::min(lo.z, w.z)};
        hi = {std::max(hi.x, w.x), std::max(hi.y, w.y), std::max(hi.z, w.z)};
      }
      c = {o.position.x + (lo.x + hi.x) / 2, o.position.y + (lo.y + hi.y) / 2, o.position.z + (lo.z + hi.z) / 2};
      h = {(hi.x - lo.x) / 2, (hi.y - lo.y) / 2, (hi.z - lo.z) / 2};
    }
    mn = {std::min(mn.x, c.x - h.x), std::min(mn.y, c.y - h.y), std::min(mn.z, c.z - h.z)};
    mx = {std::max(mx.x, c.x + h.x), std::max(mx.y, c.y + h.y), std::max(mx.z, c.z + h.z)};
  }
  cam_.target = {(mn.x + mx.x) / 2, (mn.y + mx.y) / 2, (mn.z + mx.z) / 2};
  // Fit the bounding sphere into the narrower of the two fields of view (portrait viewports used to clip the scene).
  const float r = 0.5f * std::sqrt((mx.x - mn.x) * (mx.x - mn.x) + (mx.y - mn.y) * (mx.y - mn.y) + (mx.z - mn.z) * (mx.z - mn.z));
  const float aspect = height_ ? (float)width_ / (float)height_ : 1.f;
  const float halfV = XMConvertToRadians(22.5f), halfH = std::atan(std::tan(halfV) * aspect);
  cam_.distance = std::max(1.f, cam_.orthographic ? 2.4f * r / std::min(1.f, aspect) : 1.25f * r / std::sin(std::min(halfV, halfH)));
}

bool Renderer::Project(const XMFLOAT3& w, float* px, float* py) const {
  XMVECTOR p = XMVector3TransformCoord(XMLoadFloat3(&w), ViewProj());
  XMVECTOR clip = XMVector4Transform(XMVectorSet(w.x, w.y, w.z, 1), ViewProj());
  if (XMVectorGetW(clip) <= 0) return false;
  *px = (XMVectorGetX(p) * 0.5f + 0.5f) * (float)width_;
  *py = (1.f - (XMVectorGetY(p) * 0.5f + 0.5f)) * (float)height_;
  return true;
}

void Renderer::Ray(float px, float py, XMVECTOR* o, XMVECTOR* d) const {
  XMMATRIX inv = XMMatrixInverse(nullptr, ViewProj());
  float nx = 2.f * px / (float)width_ - 1.f, ny = 1.f - 2.f * py / (float)height_;
  XMVECTOR a = XMVector3TransformCoord(XMVectorSet(nx, ny, 1, 1), inv), b = XMVector3TransformCoord(XMVectorSet(nx, ny, 0, 1), inv);  // reversed-Z: NDC 1 = near plane
  *o = a;
  *d = XMVector3Normalize(b - a);
}

uint32_t Renderer::Pick(float px, float py) const {
  XMVECTOR a, d;
  Ray(px, py, &a, &d);
  uint32_t best = 0;
  float bestT = 1e30f;
  for (const auto& o : objects_) {
    XMVECTOR qi = XMQuaternionConjugate(XMQuaternionNormalize(XMLoadFloat4(&o.rotation)));
    XMVECTOR lo = XMVector3Rotate(a - XMLoadFloat3(&o.position), qi), ld = XMVector3Rotate(d, qi);
    const bool isMesh = o.shape == Shape::Mesh && o.mesh;
    if (isMesh) {  // into the mesh's own (unscaled) space; the ray parameter t stays the world-space distance
      const XMVECTOR inv = XMVectorSet(1.f / o.size.x, 1.f / o.size.y, 1.f / o.size.z, 0);
      lo = XMVectorMultiply(lo, inv);
      ld = XMVectorMultiply(ld, inv);
    }
    XMFLOAT3 l, dv;
    XMStoreFloat3(&l, lo);
    XMStoreFloat3(&dv, ld);
    float ox[3] = {l.x, l.y, l.z};
    const float dd[3] = {dv.x, dv.y, dv.z};
    const float fh = 0.15f * o.size.x;  // frames: the pick box follows the (uniform) node scale
    float half[3] = {o.shape == Shape::Frame ? fh : o.size.x / 2, o.shape == Shape::Frame ? fh : o.size.y / 2, o.shape == Shape::Frame ? fh : o.size.z / 2};
    if (isMesh)
      for (int k = 0; k < 3; ++k) { half[k] = (o.mesh->boundsMax[k] - o.mesh->boundsMin[k]) / 2; ox[k] -= (o.mesh->boundsMin[k] + o.mesh->boundsMax[k]) / 2; }
    float t0 = 0, t1 = 1e30f;
    bool ok = true;
    for (int k = 0; k < 3 && ok; ++k) {
      if (fabsf(dd[k]) < 1e-9f) {
        if (ox[k] < -half[k] || ox[k] > half[k]) ok = false;
      } else {
        float s1 = (-half[k] - ox[k]) / dd[k], s2 = (half[k] - ox[k]) / dd[k];
        t0 = std::max(t0, std::min(s1, s2));
        t1 = std::min(t1, std::max(s1, s2));
      }
    }
    if (!(ok && t0 <= t1 && t0 < bestT)) continue;
    if (isMesh) {  // exact: Moller-Trumbore against every triangle (the bounds test above rejects most objects first)
      const auto& mh = *o.mesh;
      const float org[3] = {l.x, l.y, l.z};
      float hitT = 1e30f;
      for (uint32_t t = 0; t + 2 < mh.indexCount; t += 3) {
        const float* p0 = &mh.positions[(size_t)mh.indices[t] * 3];
        const float* p1 = &mh.positions[(size_t)mh.indices[t + 1] * 3];
        const float* p2 = &mh.positions[(size_t)mh.indices[t + 2] * 3];
        const float e1[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]}, e2[3] = {p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
        const float pv[3] = {dd[1] * e2[2] - dd[2] * e2[1], dd[2] * e2[0] - dd[0] * e2[2], dd[0] * e2[1] - dd[1] * e2[0]};
        const float det = e1[0] * pv[0] + e1[1] * pv[1] + e1[2] * pv[2];
        if (fabsf(det) < 1e-20f) continue;
        const float inv = 1.f / det, tv[3] = {org[0] - p0[0], org[1] - p0[1], org[2] - p0[2]};
        const float u = (tv[0] * pv[0] + tv[1] * pv[1] + tv[2] * pv[2]) * inv;
        if (u < 0 || u > 1) continue;
        const float qv[3] = {tv[1] * e1[2] - tv[2] * e1[1], tv[2] * e1[0] - tv[0] * e1[2], tv[0] * e1[1] - tv[1] * e1[0]};
        const float v = (dd[0] * qv[0] + dd[1] * qv[1] + dd[2] * qv[2]) * inv;
        if (v < 0 || u + v > 1) continue;
        const float tt = (e2[0] * qv[0] + e2[1] * qv[1] + e2[2] * qv[2]) * inv;
        if (tt > 0 && tt < hitT) hitT = tt;
      }
      if (hitT < bestT) { bestT = hitT; best = o.id; }
      continue;
    }
    bestT = t0;
    best = o.id;
  }
  return best;
}

// ---------------------------------------------------------------- transform gizmo
namespace {
constexpr float kPi = 3.14159265358979f;
float SegDist(float px, float py, float ax, float ay, float bx, float by) {
  float vx = bx - ax, vy = by - ay, wx = px - ax, wy = py - ay;
  float len2 = vx * vx + vy * vy;
  float t = len2 > 1e-6f ? std::clamp((wx * vx + wy * vy) / len2, 0.f, 1.f) : 0.f;
  float dx = px - (ax + t * vx), dy = py - (ay + t * vy);
  return sqrtf(dx * dx + dy * dy);
}
/// Parameter along line (p0 + s*dir) closest to the ray (ro + u*rd); dir and rd are unit vectors.
float LineParam(XMVECTOR p0, XMVECTOR dir, XMVECTOR ro, XMVECTOR rd) {
  XMVECTOR w0 = p0 - ro;
  float b = XMVectorGetX(XMVector3Dot(dir, rd)), d = XMVectorGetX(XMVector3Dot(dir, w0)), e = XMVectorGetX(XMVector3Dot(rd, w0));
  float den = 1.f - b * b;
  return fabsf(den) < 1e-6f ? 0.f : (b * e - d) / den;
}
void RingBasis(XMVECTOR n, XMVECTOR* b1, XMVECTOR* b2) {
  XMVECTOR ref = fabsf(XMVectorGetZ(n)) < 0.9f ? XMVectorSet(0, 0, 1, 0) : XMVectorSet(1, 0, 0, 0);
  *b1 = XMVector3Normalize(XMVector3Cross(n, ref));
  *b2 = XMVector3Cross(n, *b1);
}
}  // namespace

float Renderer::GizmoLength() const { return cam_.distance * 0.18f; }

void Renderer::GizmoAxes(const SceneObject& o, XMVECTOR ax[3]) const {
  const bool local = gizmoLocal_ || gizmoMode_ == GizmoMode::Scale;  // scale always acts on the object's own axes
  XMVECTOR q = local ? XMQuaternionNormalize(XMLoadFloat4(&o.rotation)) : XMQuaternionIdentity();
  ax[0] = XMVector3Rotate(XMVectorSet(1, 0, 0, 0), q);
  ax[1] = XMVector3Rotate(XMVectorSet(0, 1, 0, 0), q);
  ax[2] = XMVector3Rotate(XMVectorSet(0, 0, 1, 0), q);
}

void Renderer::BuildGizmoLines(std::vector<LineV>* out) const {
  const SceneObject* o = nullptr;
  for (auto& x : objects_) if (x.id == selected_) o = &x;
  if (!o) return;
  const float L = GizmoLength();
  XMVECTOR c = XMLoadFloat3(&o->position), ax[3];
  GizmoAxes(*o, ax);
  const float cols[3][3] = {{0.95f, 0.30f, 0.35f}, {0.35f, 0.90f, 0.45f}, {0.35f, 0.55f, 1.0f}};
  auto line = [&](XMVECTOR a, XMVECTOR b, const float* col) {
    XMFLOAT3 pa, pb;
    XMStoreFloat3(&pa, a);
    XMStoreFloat3(&pb, b);
    out->push_back({{pa.x, pa.y, pa.z}, {col[0], col[1], col[2], 1}});
    out->push_back({{pb.x, pb.y, pb.z}, {col[0], col[1], col[2], 1}});
  };
  for (int i = 0; i < 3; ++i) {
    float col[3] = {cols[i][0], cols[i][1], cols[i][2]};
    if (gizmo_.active && gizmo_.axis == i) { col[0] = 1.f; col[1] = 0.85f; col[2] = 0.2f; }
    XMVECTOR b1, b2;
    RingBasis(ax[i], &b1, &b2);
    if (gizmoMode_ == GizmoMode::Translate) {
      XMVECTOR tip = c + ax[i] * L;
      line(c, tip, col);
      for (XMVECTOR p : {b1, b2, -b1, -b2}) line(tip, tip - ax[i] * (L * 0.16f) + p * (L * 0.05f), col);
    } else if (gizmoMode_ == GizmoMode::Scale) {
      XMVECTOR tip = c + ax[i] * L;
      line(c, tip, col);
      const float h = L * 0.05f;  // cube handle at the tip
      for (int a = 0; a < 8; ++a)
        for (int bit : {1, 2, 4})
          if (!(a & bit)) {
            auto corner = [&](int k) { return tip + b1 * ((k & 1) ? h : -h) + b2 * ((k & 2) ? h : -h) + ax[i] * ((k & 4) ? h : -h); };
            line(corner(a), corner(a | bit), col);
          }
    } else if (gizmoMode_ == GizmoMode::Rotate) {
      const int seg = 64;
      XMVECTOR prev = c + b1 * (L * 0.9f);
      for (int s = 1; s <= seg; ++s) {
        float a = 2.f * kPi * (float)s / (float)seg;
        XMVECTOR cur = c + (b1 * cosf(a) + b2 * sinf(a)) * (L * 0.9f);
        line(prev, cur, col);
        prev = cur;
      }
    }
  }
}

bool Renderer::GizmoRingPixel(int axis, float angle, float* px, float* py) const {
  const SceneObject* o = nullptr;
  for (auto& x : objects_) if (x.id == selected_) o = &x;
  if (!o) return false;
  XMVECTOR ax[3], b1, b2;
  GizmoAxes(*o, ax);
  RingBasis(ax[axis], &b1, &b2);
  XMFLOAT3 w;
  XMStoreFloat3(&w, XMLoadFloat3(&o->position) + (b1 * cosf(angle) + b2 * sinf(angle)) * (GizmoLength() * 0.9f));
  return Project(w, px, py);
}

bool Renderer::GizmoHandlePixel(int axis, float* px, float* py) const {
  if (gizmoMode_ == GizmoMode::Rotate) return GizmoRingPixel(axis, 0.f, px, py);
  const SceneObject* o = nullptr;
  for (auto& x : objects_) if (x.id == selected_) o = &x;
  if (!o) return false;
  XMVECTOR ax[3];
  GizmoAxes(*o, ax);
  XMFLOAT3 w;
  XMStoreFloat3(&w, XMLoadFloat3(&o->position) + ax[axis] * (GizmoLength() * 0.7f));
  return Project(w, px, py);
}

bool Renderer::GizmoBegin(float px, float py) {
  if (gizmoMode_ == GizmoMode::None || !selected_ || gizmo_.active) return false;
  SceneObject* o = nullptr;
  for (auto& x : objects_) if (x.id == selected_) o = &x;
  if (!o) return false;
  const float L = GizmoLength();
  XMVECTOR c = XMLoadFloat3(&o->position), ax[3];
  GizmoAxes(*o, ax);
  int best = -1;
  float bestD = 12.f;  // pixels
  for (int i = 0; i < 3; ++i) {
    float d = 1e9f;
    if (gizmoMode_ == GizmoMode::Rotate) {
      XMVECTOR b1, b2;
      RingBasis(ax[i], &b1, &b2);
      float lx = 0, ly = 0, cx, cy;
      bool have = false;
      for (int s = 0; s <= 64; ++s) {
        float a = 2.f * kPi * (float)s / 64.f;
        XMFLOAT3 w;
        XMStoreFloat3(&w, c + (b1 * cosf(a) + b2 * sinf(a)) * (L * 0.9f));
        if (!Project(w, &cx, &cy)) { have = false; continue; }
        if (have) d = std::min(d, SegDist(px, py, lx, ly, cx, cy));
        lx = cx; ly = cy; have = true;
      }
    } else {
      XMFLOAT3 a, b;
      XMStoreFloat3(&a, c);
      XMStoreFloat3(&b, c + ax[i] * L);
      float ax2, ay2, bx2, by2;
      if (Project(a, &ax2, &ay2) && Project(b, &bx2, &by2)) d = SegDist(px, py, ax2, ay2, bx2, by2);
    }
    if (d < bestD) { bestD = d; best = i; }
  }
  if (best < 0) return false;
  XMVECTOR ro, rd;
  Ray(px, py, &ro, &rd);
  gizmo_ = {};
  gizmo_.active = true;
  gizmo_.axis = best;
  gizmo_.mode = gizmoMode_;
  gizmo_.id = o->id;
  gizmo_.pos0 = o->position;
  gizmo_.rot0 = o->rotation;
  gizmo_.size0 = o->size;
  XMStoreFloat3(&gizmo_.dir, ax[best]);
  if (gizmoMode_ == GizmoMode::Rotate) {
    XMVECTOR n = ax[best], b1, b2;
    RingBasis(n, &b1, &b2);
    float den = XMVectorGetX(XMVector3Dot(rd, n));
    if (fabsf(den) < 1e-6f) { gizmo_.active = false; return false; }
    float t = XMVectorGetX(XMVector3Dot(c - ro, n)) / den;
    XMVECTOR v = ro + rd * t - c;
    gizmo_.t0 = atan2f(XMVectorGetX(XMVector3Dot(v, b2)), XMVectorGetX(XMVector3Dot(v, b1)));
  } else {
    gizmo_.t0 = LineParam(c, ax[best], ro, rd);
  }
  return true;
}

void Renderer::GizmoUpdate(float px, float py) {
  if (!gizmo_.active) return;
  SceneObject* o = nullptr;
  for (auto& x : objects_) if (x.id == gizmo_.id) o = &x;
  if (!o) { gizmo_.active = false; return; }
  XMVECTOR ro, rd, c = XMLoadFloat3(&gizmo_.pos0), dir = XMLoadFloat3(&gizmo_.dir);
  Ray(px, py, &ro, &rd);
  if (gizmo_.mode == GizmoMode::Translate) {
    float delta = LineParam(c, dir, ro, rd) - gizmo_.t0;
    if (snapTranslate > 0) delta = roundf(delta / snapTranslate) * snapTranslate;
    XMStoreFloat3(&o->position, c + dir * delta);
  } else if (gizmo_.mode == GizmoMode::Scale) {
    float s = LineParam(c, dir, ro, rd);
    float f = fabsf(gizmo_.t0) > 1e-4f ? std::max(0.02f, s / gizmo_.t0) : 1.f;
    float* sz[3] = {&o->size.x, &o->size.y, &o->size.z};
    const float s0[3] = {gizmo_.size0.x, gizmo_.size0.y, gizmo_.size0.z};
    float v = s0[gizmo_.axis] * f;
    if (snapScale > 0) v = std::max(snapScale, roundf(v / snapScale) * snapScale);
    *sz[gizmo_.axis] = std::max(0.001f, v);
  } else if (gizmo_.mode == GizmoMode::Rotate) {
    XMVECTOR b1, b2;
    RingBasis(dir, &b1, &b2);
    float den = XMVectorGetX(XMVector3Dot(rd, dir));
    if (fabsf(den) < 1e-6f) return;
    float t = XMVectorGetX(XMVector3Dot(c - ro, dir)) / den;
    XMVECTOR v = ro + rd * t - c;
    float ang = atan2f(XMVectorGetX(XMVector3Dot(v, b2)), XMVectorGetX(XMVector3Dot(v, b1)));
    float delta = ang - gizmo_.t0;
    while (delta > kPi) delta -= 2.f * kPi;
    while (delta < -kPi) delta += 2.f * kPi;
    if (snapAngleDeg > 0) { float st = snapAngleDeg * kPi / 180.f; delta = roundf(delta / st) * st; }
    XMVECTOR q = XMQuaternionMultiply(XMQuaternionNormalize(XMLoadFloat4(&gizmo_.rot0)), XMQuaternionRotationAxis(dir, delta));  // world-axis rotation after the old one
    XMStoreFloat4(&o->rotation, XMQuaternionNormalize(q));
    gizmo_.lastAngle = delta;
  }
}

bool Renderer::GizmoEnd() {
  if (!gizmo_.active) return false;
  gizmo_.active = false;
  SceneObject* o = nullptr;
  for (auto& x : objects_) if (x.id == gizmo_.id) o = &x;
  if (!o) return false;
  const bool changed = !(o->position.x == gizmo_.pos0.x && o->position.y == gizmo_.pos0.y && o->position.z == gizmo_.pos0.z && o->size.x == gizmo_.size0.x &&
                         o->size.y == gizmo_.size0.y && o->size.z == gizmo_.size0.z && o->rotation.x == gizmo_.rot0.x && o->rotation.y == gizmo_.rot0.y &&
                         o->rotation.z == gizmo_.rot0.z && o->rotation.w == gizmo_.rot0.w);
  if (changed && onGizmoCommit) onGizmoCommit(GizmoResult{o->id, o->position, o->rotation, o->size, gizmo_.mode});
  return changed;
}

void Renderer::GizmoCancel() {
  if (!gizmo_.active) return;
  gizmo_.active = false;
  for (auto& x : objects_)
    if (x.id == gizmo_.id) { x.position = gizmo_.pos0; x.rotation = gizmo_.rot0; x.size = gizmo_.size0; }
}

// ---------------------------------------------------------------- readback (offscreen tests)
bool Renderer::ReadbackBgra(std::vector<uint8_t>* pixels, uint32_t* w, uint32_t* h) {
  if (opt_.composition || opt_.sharedTarget || !offscreen_) return false;
  const uint32_t rowPitch = (width_ * 4 + 255) & ~255u;
  if (!readback_) {
    D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_READBACK};
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = (uint64_t)rowPitch * height_;
    rd.Height = rd.DepthOrArraySize = rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback_)))) return false;
  }
  alloc_[0]->Reset();
  list_->Reset(alloc_[0].Get(), nullptr);
  auto b1 = Transition(offscreen_.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
  list_->ResourceBarrier(1, &b1);
  D3D12_TEXTURE_COPY_LOCATION src{offscreen_.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
  src.SubresourceIndex = 0;
  D3D12_TEXTURE_COPY_LOCATION dst{readback_.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
  dst.PlacedFootprint.Footprint = {DXGI_FORMAT_B8G8R8A8_UNORM, width_, height_, 1, rowPitch};
  list_->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
  auto b2 = Transition(offscreen_.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
  list_->ResourceBarrier(1, &b2);
  list_->Close();
  ID3D12CommandList* l[] = {list_.Get()};
  queue_->ExecuteCommandLists(1, l);
  WaitIdle();
  uint8_t* m = nullptr;
  D3D12_RANGE rr{0, (SIZE_T)rowPitch * height_};
  if (FAILED(readback_->Map(0, &rr, (void**)&m))) return false;
  pixels->resize((size_t)width_ * height_ * 4);
  for (uint32_t y = 0; y < height_; ++y) memcpy(pixels->data() + (size_t)y * width_ * 4, m + (size_t)y * rowPitch, (size_t)width_ * 4);
  D3D12_RANGE none{0, 0};
  readback_->Unmap(0, &none);
  *w = width_;
  *h = height_;
  return true;
}

}  // namespace anishape::render
