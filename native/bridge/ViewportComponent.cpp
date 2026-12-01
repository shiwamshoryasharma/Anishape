#include "pch.h"
#include "ViewportComponent.h"

#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.System.h>
#include <winrt/Microsoft.ReactNative.Composition.Input.h>
#include <psapi.h>
#pragma comment(lib, "psapi.lib")
#include <cstdarg>
#include <cstdio>

#include <atomic>
#include <chrono>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <mutex>
#include <thread>

#include "NativeModules.h"
#include "../renderer/d3d12/Renderer.h"
#include "../renderer/d3d12/D3D11Interop.h"
#include "DocumentBridge.h"
#include "Updater.h"
#include "SceneBuild.h"
#include <winrt/Microsoft.Graphics.DirectX.h>

/// Private bytes of this process in MB (what the process has committed for itself, not shared system DLL pages).
uint64_t ProcessPrivateMB() {
  PROCESS_MEMORY_COUNTERS_EX pmc{};
  pmc.cb = sizeof(pmc);
  return GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc)) ? (uint64_t)(pmc.PrivateUsage >> 20) : 0;
}


namespace rn = winrt::Microsoft::ReactNative;
namespace comp = winrt::Microsoft::UI::Composition;
namespace input = winrt::Microsoft::ReactNative::Composition::Input;

// Microsoft.UI.Composition ABI interop is not shipped as a C++ header (only WinRT projections), so the interfaces from
// Microsoft.UI.Composition.Interop.h that we need are declared locally by IID (layout copied from the SDK header).
MIDL_INTERFACE("FAB19398-6D19-4D8A-B752-8F096C396069")
ICompositorInteropLocal : public IUnknown {
  virtual HRESULT STDMETHODCALLTYPE CreateGraphicsDevice(IUnknown* renderingDevice, IUnknown** result) = 0;
};
MIDL_INTERFACE("2D6355C2-AD57-4EAE-92E4-4C3EFF65D578")
ICompositionDrawingSurfaceInteropLocal : public IUnknown {
  virtual HRESULT STDMETHODCALLTYPE BeginDraw(const RECT* updateRect, REFIID iid, void** updateObject, POINT* updateOffset) = 0;
  virtual HRESULT STDMETHODCALLTYPE EndDraw() = 0;
  virtual HRESULT STDMETHODCALLTYPE Resize(SIZE sizePixels) = 0;
  virtual HRESULT STDMETHODCALLTYPE Scroll(const RECT* scrollRect, const RECT* clipRect, int offsetX, int offsetY) = 0;
  virtual HRESULT STDMETHODCALLTYPE ResumeDraw() = 0;
  virtual HRESULT STDMETHODCALLTYPE SuspendDraw() = 0;
};

namespace anishape::bridge {
namespace {

void ProbeLog(const char* fmt, ...) {
  char path[MAX_PATH];
  GetTempPathA(MAX_PATH, path);
  strcat_s(path, "anishape-m1-probe.log");
  FILE* f = nullptr;
  if (fopen_s(&f, path, "ab") == 0 && f) {
    va_list a;
    va_start(a, fmt);
    vfprintf(f, fmt, a);
    va_end(a);
    fputc(10, f);
    fclose(f);
  }
}

using render::Renderer;
using core::Json;

// ---------------------------------------------------------------- JS event channel
std::mutex g_ctxMutex;
rn::ReactContext g_context{nullptr};

void EmitToJs(const std::string& json) {
  std::lock_guard lock(g_ctxMutex);
  if (g_context) g_context.EmitJSEvent(L"RCTDeviceEventEmitter", L"anishapeViewport", std::wstring(winrt::to_hstring(json)));
}

void EmitDoc(const std::string& json) {
  std::lock_guard lock(g_ctxMutex);
  if (g_context) g_context.EmitJSEvent(L"RCTDeviceEventEmitter", L"anishapeDocument", std::wstring(winrt::to_hstring(json)));
}

// Document commands issued from native input (UI thread). All go through the same versioned command API as scripts.
core::Response DocRun(const char* type, Json payload = Json::MakeObject(), bool needsRevision = false) {
  core::Request rq;
  rq.requestId = "native-input";
  rq.type = type;
  rq.payload = std::move(payload);
  if (needsRevision) rq.expectedRevision = (int64_t)Doc().Revision();
  return Doc().Execute(rq);
}

void EmitSelection(const std::string& viewportId, uint32_t id);

// ---------------------------------------------------------------- viewport host (owns the render thread)
// Presentation: D3D12 renders into a shared texture; the render thread copies it into a Microsoft.UI.Composition
// CompositionDrawingSurface through D3D11 interop. This keeps the viewport inside the RNW composition tree, so React
// Native overlays (menus, tooltips) draw above it. (Microsoft.UI.Composition has no swap-chain surface API.)
class ViewportHost : public std::enable_shared_from_this<ViewportHost> {
 public:
  ViewportHost(comp::Compositor compositor, comp::SpriteVisual visual, winrt::Microsoft::UI::Dispatching::DispatcherQueue uiQueue)
      : compositor_(compositor), visual_(visual), ui_(uiQueue) {
    wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  }
  ~ViewportHost() { Stop(); CloseHandle(wake_); }

  void Start() { thread_ = std::thread([this] { Run(); }); }
  /// Gives keyboard focus back to the viewport after a toolbar/panel action, so the shortcuts (Ctrl+Z, W/E/R, Del...) keep working.
  void SetFocusFn(std::function<void()> f) { focusFn_ = std::move(f); }
  void FocusView() { if (auto f = focusFn_) ui_.TryEnqueue([f] { f(); }); }
  void Stop() {
    stop_ = true;
    if (wake_) SetEvent(wake_);
    if (thread_.joinable()) thread_.join();
  }

  void SetId(const std::string& id) { std::lock_guard l(mu_); id_ = id; }
  std::string Id() { std::lock_guard l(mu_); return id_; }

  // UI thread: layout is in DIPs; the render target is sized in physical pixels.
  void SetLayout(float wDip, float hDip, float scale) {
    visual_.Size({wDip, hDip});
    uint32_t pw = (uint32_t)std::max(1.0f, std::round(wDip * scale)), ph = (uint32_t)std::max(1.0f, std::round(hDip * scale));
    {
      std::lock_guard l(mu_);
      pendingW_ = pw;
      pendingH_ = ph;
      scale_ = scale;
    }
    if (wDip > 8 && hDip > 8) sizeValid_ = true;
    Invalidate();
  }
  float Scale() { std::lock_guard l(mu_); return scale_; }
  void BeginDrag() { dragRev_ = Doc().Revision(); }
  /// Render thread: select the document node behind a pick (0 = clear). Selection lives in the document service.
  void SelectRuntime(uint32_t id) {
    const std::string uuid = bridge::UuidOf(id);
    Json ids = Json::MakeArray();
    if (!uuid.empty()) ids.Push(uuid);
    DocRun("scene.select", Json::MakeObject().Set("ids", std::move(ids)));
    EmitSelection(Id(), id);
  }

  void Post(std::function<void(Renderer&)> op) {
    { std::lock_guard l(mu_); ops_.push_back(std::move(op)); }
    Invalidate();
  }
  void Invalidate() { dirty_ = true; SetEvent(wake_); }

  std::string TelemetryJson() { std::lock_guard l(mu_); return telemetryJson_; }

  /// Input-test support: where things are on screen, in viewport pixels (computed on the render thread; blocks up to 2 s).
  std::string ProbeJson() {
    auto prom = std::make_shared<std::promise<std::string>>();
    auto fut = prom->get_future();
    Post([prom](Renderer& r) {
      Json o = Json::MakeObject();
      auto arr = Json::MakeArray();
      for (const auto& so : r.Scene()) {
        float px = 0, py = 0;
        DirectX::XMFLOAT3 at = so.position;
        if (so.shape == render::Shape::Mesh && so.mesh) {  // meshes: project the centre of their bounds
          const auto& mb = *so.mesh;
          DirectX::XMFLOAT3 c{(mb.boundsMin[0] + mb.boundsMax[0]) / 2 * so.size.x, (mb.boundsMin[1] + mb.boundsMax[1]) / 2 * so.size.y, (mb.boundsMin[2] + mb.boundsMax[2]) / 2 * so.size.z};
          DirectX::XMStoreFloat3(&c, DirectX::XMVector3Rotate(DirectX::XMLoadFloat3(&c), DirectX::XMLoadFloat4(&so.rotation)));
          at = {so.position.x + c.x, so.position.y + c.y, so.position.z + c.z};
        }
        if (!r.Project(at, &px, &py)) continue;
        arr.Push(Json::MakeObject().Set("id", bridge::UuidOf(so.id)).Set("px", (double)px).Set("py", (double)py));
      }
      o.Set("objects", std::move(arr));
      auto handles = Json::MakeArray(), rings = Json::MakeArray(), ring2 = Json::MakeArray();
      for (int a = 0; a < 3; a++) {
        float x = 0, y = 0, x2 = 0, y2 = 0;
        const bool hh = r.GizmoHandlePixel(a, &x, &y);
        handles.Push(Json::MakeObject().Set("ok", hh).Set("px", (double)x).Set("py", (double)y));
        const bool rr = r.GizmoRingPixel(a, 0.6f, &x, &y) & r.GizmoRingPixel(a, 1.2f, &x2, &y2);
        rings.Push(Json::MakeObject().Set("ok", rr).Set("px", (double)x).Set("py", (double)y).Set("px2", (double)x2).Set("py2", (double)y2));
      }
      o.Set("handles", std::move(handles)).Set("rings", std::move(rings));
      {
        float gx = 0, gy = 0;
        bool have = false;
        for (const auto& so : r.Scene()) if (so.id == r.Selected()) have = r.Project(so.position, &gx, &gy);  // the gizmo sits at the node origin, not at the geometry
        o.Set("gizmoOrigin", Json::MakeObject().Set("ok", have).Set("px", (double)gx).Set("py", (double)gy));
      }
      o.Set("gizmoMode", (double)(int)r.GetGizmoMode()).Set("gizmoLocal", r.GizmoLocal()).Set("gizmoActive", r.GizmoActive());
      o.Set("camera", Json::MakeObject().Set("yaw", (double)r.Camera().yaw).Set("pitch", (double)r.Camera().pitch)
                                         .Set("distance", (double)r.Camera().distance).Set("tx", (double)r.Camera().target.x)
                                         .Set("ty", (double)r.Camera().target.y).Set("tz", (double)r.Camera().target.z));
      prom->set_value(o.Dump());
    });
    if (fut.wait_for(std::chrono::seconds(2)) != std::future_status::ready) return "{}";
    return fut.get();
  }

  /// UI thread: (re)create the composition graphics device + drawing surface for the current D3D11 device / target size.
  void BindSurface() {
    Microsoft::WRL::ComPtr<ID3D11Device> dev;
    uint32_t w, h, gen;
    {
      std::lock_guard l(mu_);
      dev = d3d11Device_;
      w = targetW_;
      h = targetH_;
      gen = deviceGen_;
    }
    if (!dev || !w || !h) return;
    try {
      if (surface_ && boundGen_ == gen) {  // same device: only resize the surface
        surface_.Resize({(int32_t)w, (int32_t)h});
        std::lock_guard l(mu_);
        surfaceW_ = w;
        surfaceH_ = h;
        Invalidate();
        return;
      }
      auto unk = winrt::get_unknown(compositor_);
      winrt::com_ptr<ICompositorInteropLocal> ci;
      if (FAILED(unk->QueryInterface(__uuidof(ICompositorInteropLocal), ci.put_void()))) { ProbeLog("QI ICompositorInterop failed"); return; }
      winrt::com_ptr<IUnknown> gdAbi;
      HRESULT hr = ci->CreateGraphicsDevice(dev.Get(), gdAbi.put());
      if (FAILED(hr)) { ProbeLog("CreateGraphicsDevice hr=0x%08X", (unsigned)hr); return; }
      comp::CompositionGraphicsDevice gd{nullptr};
      winrt::copy_from_abi(gd, gdAbi.get());
      surface_ = gd.CreateDrawingSurface({(float)w, (float)h},winrt::Microsoft::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                                         winrt::Microsoft::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
      graphicsDevice_ = gd;
      winrt::com_ptr<ICompositionDrawingSurfaceInteropLocal> si;
      if (FAILED(winrt::get_unknown(surface_)->QueryInterface(__uuidof(ICompositionDrawingSurfaceInteropLocal), si.put_void()))) {
        ProbeLog("QI ICompositionDrawingSurfaceInterop failed");
        return;
      }
      auto brush = compositor_.CreateSurfaceBrush(surface_);
      brush.Stretch(comp::CompositionStretch::Fill);
      visual_.Brush(brush);
      {
        std::lock_guard l(mu_);
        surfaceInterop_ = si;
        surfaceW_ = w;
        surfaceH_ = h;
      }
      boundGen_ = gen;
      ProbeLog("composition drawing surface bound %ux%u (device generation %u)", w, h, gen);
      Invalidate();
    } catch (winrt::hresult_error const& e) {
      ProbeLog("BindSurface exception 0x%08X", (unsigned)e.code().value);
    }
  }

 private:
  /// Render thread: rebuild the renderer scene from the newest immutable document snapshot when the revision or selection changed.
  void SyncScene(Renderer& r, std::string* key) {
    if (r.GizmoActive()) return;  // never replace the object being dragged
    const uint64_t rev = Doc().Revision();
    const auto sel = Doc().Selection();
    std::string k = std::to_string(rev) + "|";
    for (auto& x : sel) k += x + ",";
    if (forceSync_.exchange(false)) key->clear();
    if (k == *key) return;
    *key = k;
    auto snap = Doc().Snapshot();
    r.SetScene(bridge::BuildScene(*snap));
    r.Select(sel.empty() ? 0 : bridge::RuntimeId(sel[0]));
    dirty_ = true;
  }

  /// Render thread: one gizmo drag => ONE scene.node.transform command (one undo step).
  void CommitGizmo(const render::GizmoResult& g) {
    const std::string uuid = bridge::UuidOf(g.id);
    auto snap = Doc().Snapshot();
    const core::Node* n = snap->Find(uuid);
    forceSync_ = true;  // reconcile the preview with whatever the document ends up as
    if (!n) return;
    core::Transform world{{g.position.x, g.position.y, g.position.z}, core::Normalized({g.rotation.x, g.rotation.y, g.rotation.z, g.rotation.w})};
    core::Transform local = bridge::LocalFromWorld(*snap, n->parent, world);
    Json p = Json::MakeObject();
    p.Set("id", uuid);
    auto v3 = [](double x, double y, double z) { return Json(Json::Array{x, y, z}); };
    if (g.mode == render::GizmoMode::Translate) p.Set("translation", v3(local.t.x, local.t.y, local.t.z));
    else if (g.mode == render::GizmoMode::Rotate) p.Set("rotation", Json(Json::Array{local.q.x, local.q.y, local.q.z, local.q.w}));
    else p.Set("scale", v3(g.size.x, g.size.y, g.size.z));
    core::Request rq;
    rq.requestId = "gizmo";
    rq.type = "scene.node.transform";
    rq.payload = std::move(p);
    rq.expectedRevision = (int64_t)dragRev_;
    auto resp = Doc().Execute(rq);
    if (!resp.ok) EmitDoc(Json::MakeObject().Set("type", "commandRejected").Set("code", resp.errorCode).Set("message", resp.errorMessage).Dump());
  }

  void PostBind() {
    std::weak_ptr<ViewportHost> weak = shared_from_this();
    ui_.TryEnqueue([weak] { if (auto s = weak.lock()) s->BindSurface(); });
  }

  // Render thread: copy the freshly rendered shared texture into the composition surface.
  void PresentToSurface(render::D3D11Interop& dx) {
    winrt::com_ptr<ICompositionDrawingSurfaceInteropLocal> si;
    uint32_t sw, sh;
    {
      std::lock_guard l(mu_);
      si = surfaceInterop_;
      sw = surfaceW_;
      sh = surfaceH_;
    }
    if (!si || dx.Width() != sw || dx.Height() != sh) return;  // surface not (yet) resized to the new target
    RECT rc{0, 0, (LONG)sw, (LONG)sh};
    POINT off{};
    ID3D11Texture2D* tex = nullptr;
    if (SUCCEEDED(si->BeginDraw(&rc, __uuidof(ID3D11Texture2D), (void**)&tex, &off)) && tex) {
      dx.CopyTo(tex, off.x, off.y);
      tex->Release();
      si->EndDraw();
    }
  }

  void Run() {
    while (!stop_ && !sizeValid_) WaitForSingleObject(wake_, 100);
    if (stop_) return;
    Renderer r;
    render::D3D11Interop dx;
    render::Options o;
    o.composition = false;
    o.sharedTarget = true;
    { std::lock_guard l(mu_); o.width = pendingW_; o.height = pendingH_; }
    std::string err;
    if (!r.Init(o, &err) || !dx.Init(r.AdapterLuid(), &err)) {
      std::lock_guard l(mu_);
      telemetryJson_ = "{\"error\":\"" + err + "\"}";
      EmitToJs("{\"type\":\"error\",\"message\":\"" + err + "\"}");
      return;
    }
    r.SetScene({});  // the document, not the renderer, owns scene content
    r.onGizmoCommit = [this](const render::GizmoResult& g) { CommitGizmo(g); };
    std::string syncKey;
    uint32_t lastRecreations = 0;
    auto retarget = [&] {
      std::string e;
      const uint32_t rec = r.GetTelemetry().deviceRecreations;
      const bool recovered = rec != lastRecreations;
      if (recovered) {  // device loss: rebuild the D3D11 side as well (a stale D3D11 device cannot open the new shared texture)
        lastRecreations = rec;
        dx.Shutdown();
        if (!dx.Init(r.AdapterLuid(), &e)) { EmitToJs("{\"type\":\"error\",\"message\":\"D3D11 interop: " + e + "\"}"); return; }
      }
      bool dxRebuilt = false;
      if (!dx.OpenShared(r.CreateSharedTargetHandle(), &e)) {
        // The D3D11 side can be removed (driver reset) while the D3D12 device is fine: rebuild it and retry once instead of leaving a black viewport.
        std::string e2;
        dx.Shutdown();
        if (!dx.Init(r.AdapterLuid(), &e2) || !dx.OpenShared(r.CreateSharedTargetHandle(), &e2)) {
          EmitToJs("{\"type\":\"error\",\"message\":\"shared texture: " + e + " (rebuild failed: " + e2 + ")\"}");
          return;
        }
        dxRebuilt = true;
      }
      {
        std::lock_guard l(mu_);
        d3d11Device_ = dx.Device();
        targetW_ = dx.Width();
        targetH_ = dx.Height();
        if (recovered || dxRebuilt) { ++deviceGen_; surfaceInterop_ = nullptr; }
      }
      PostBind();
      if (recovered || dxRebuilt) EmitToJs("{\"type\":\"deviceRecreated\"}");
    };
    r.onTargetRecreated = retarget;
    { std::lock_guard l(mu_); ++deviceGen_; }
    retarget();
    EmitToJs("{\"type\":\"ready\",\"adapter\":\"" + r.GetTelemetry().adapter + "\"}");

    using clock = std::chrono::steady_clock;
    auto lastStats = clock::now();
    uint32_t framesInWindow = 0;
    float fps = 0;
    dirty_ = true;
    while (!stop_) {
      WaitForSingleObject(wake_, dirty_ ? 0 : 250);  // idle: wake only for work or the 2 Hz stats tick
      std::deque<std::function<void(Renderer&)>> ops;
      uint32_t pw, ph;
      {
        std::lock_guard l(mu_);
        ops.swap(ops_);
        pw = pendingW_;
        ph = pendingH_;
      }
      if (pw != r.Width() || ph != r.Height()) { r.Resize(pw, ph); dirty_ = true; }
      for (auto& op : ops) op(r);
      SyncScene(r, &syncKey);
      if (dirty_.exchange(false)) {
        const auto t0 = clock::now();
        r.RenderFrame();
        PresentToSurface(dx);
        ++framesInWindow;
        const auto minFrame = std::chrono::microseconds(1000000 / 120);  // default cap 120 fps
        const auto spent = clock::now() - t0;
        if (spent < minFrame) std::this_thread::sleep_for(minFrame - spent);
      }
      const auto now = clock::now();
      if (now - lastStats >= std::chrono::milliseconds(500)) {
        fps = framesInWindow / std::chrono::duration<float>(now - lastStats).count();
        framesInWindow = 0;
        lastStats = now;
        auto t = r.GetTelemetry();
        char buf[640];
        snprintf(buf, sizeof(buf),
                 "{\"adapter\":\"%s\",\"width\":%u,\"height\":%u,\"fps\":%.1f,\"cpuFrameMs\":%.3f,\"gpuFrameMs\":%.3f,\"vramUsedMB\":%llu,\"vramBudgetMB\":%llu,"
                 "\"frames\":%llu,\"deviceRecreations\":%u,\"selected\":%u,\"ortho\":%s}",
                 t.adapter.c_str(), t.width, t.height, fps, t.cpuFrameMs, t.gpuFrameMs, (unsigned long long)(t.vramLocalUsed >> 20),
                 (unsigned long long)(t.vramLocalBudget >> 20), (unsigned long long)t.frames, t.deviceRecreations, r.Selected(),
                 r.Camera().orthographic ? "true" : "false");
        std::string tj = buf;
        tj.pop_back();
        tj += R"(,"objects":)" + std::to_string(r.Scene().size()) + R"(,"docRevision":)" + std::to_string(Doc().Revision()) + R"(,"gizmo":)" + std::to_string((int)r.GetGizmoMode()) +
              R"(,"ramMB":)" + std::to_string(ProcessPrivateMB()) + R"(,"gizmoLocal":)" + (r.GizmoLocal() ? "true" : "false") + R"(,"grid":)" + (r.showGrid ? "true" : "false") + "}";
        std::lock_guard l(mu_);
        telemetryJson_ = tj;
      }
    }
    r.onTargetRecreated = nullptr;
    { std::lock_guard l(mu_); surfaceInterop_ = nullptr; d3d11Device_.Reset(); }
    dx.Shutdown();
    r.Shutdown();
  }

  comp::Compositor compositor_{nullptr};
  comp::SpriteVisual visual_{nullptr};
  winrt::Microsoft::UI::Dispatching::DispatcherQueue ui_{nullptr};
  comp::CompositionGraphicsDevice graphicsDevice_{nullptr};
  comp::CompositionDrawingSurface surface_{nullptr};
  uint32_t boundGen_ = 0;  // UI thread only
  std::thread thread_;
  std::function<void()> focusFn_;
  HANDLE wake_ = nullptr;
  std::atomic<bool> stop_{false}, dirty_{false}, sizeValid_{false}, forceSync_{false};
  uint64_t dragRev_ = 0;
  std::mutex mu_;
  std::deque<std::function<void(Renderer&)>> ops_;
  uint32_t pendingW_ = 1, pendingH_ = 1, targetW_ = 0, targetH_ = 0, surfaceW_ = 0, surfaceH_ = 0, deviceGen_ = 0;
  float scale_ = 1.0f;
  std::string id_;
  std::string telemetryJson_ = "{}";
  Microsoft::WRL::ComPtr<ID3D11Device> d3d11Device_;
  winrt::com_ptr<ICompositionDrawingSurfaceInteropLocal> surfaceInterop_;
};

std::mutex g_hostsMutex;
std::map<std::string, std::weak_ptr<ViewportHost>> g_hosts;

void InvalidateAllHosts() {
  std::lock_guard l(g_hostsMutex);
  for (auto& [id, w] : g_hosts) if (auto h = w.lock()) h->Invalidate();
}

std::shared_ptr<ViewportHost> FindHost(const std::string& id) {
  std::lock_guard l(g_hostsMutex);
  auto it = g_hosts.find(id);
  if (it != g_hosts.end()) return it->second.lock();
  if (id.empty() && !g_hosts.empty()) return g_hosts.begin()->second.lock();
  return nullptr;
}

// ---------------------------------------------------------------- per-view state (UI thread only)
struct ViewState : winrt::implements<ViewState, winrt::Windows::Foundation::IInspectable> {
  std::shared_ptr<ViewportHost> host;
  bool down[3] = {false, false, false};  // left, middle, right
  winrt::Windows::Foundation::Point last{0, 0}, downPos{0, 0};
  bool dragged = false;
};

void EmitSelection(const std::string& viewportId, uint32_t id) {
  EmitToJs("{\"type\":\"selection\",\"viewportId\":\"" + viewportId + "\",\"id\":" + std::to_string(id) + "}");
}

void DeleteSelection() {
  auto sel = Doc().Selection();
  if (sel.empty()) return;
  auto r = DocRun("scene.node.delete", Json::MakeObject().Set("id", sel[0]), true);
  if (!r.ok && r.errorCode == "HAS_DEPENDENTS")  // the UI asks for confirmation, then re-sends with cascade:true
    EmitDoc("{\"type\":\"deleteBlocked\",\"id\":\"" + sel[0] + "\",\"dependents\":" + std::to_string(r.details["dependentIds"].AsArray().size()) + "}");
}

void ApplyPreset(Renderer& r, const std::string& pr) {
  auto& c = r.Camera();
  if (pr == "front") { c.yaw = -1.5707963f; c.pitch = 0.f; }
  else if (pr == "right") { c.yaw = 0.f; c.pitch = 0.f; }
  else if (pr == "top") { c.yaw = -1.5707963f; c.pitch = 1.5f; }
  else { c.yaw = -0.8f; c.pitch = 0.5f; }
}

void DuplicateSelection() {
  auto sel = Doc().Selection();
  if (!sel.empty()) DocRun("scene.node.duplicate", Json::MakeObject().Set("id", sel[0]), true);
}

void WireInput(const rn::ComponentView& view, ViewState* st) {
  const int32_t tag = view.Tag();
  view.PointerPressed([st, tag](auto const& sender, input::PointerRoutedEventArgs const& a) {
    auto pt = a.GetCurrentPoint(tag);
    auto p = pt.Properties();
    sender.as<rn::Composition::ComponentView>().TryFocus();  // keyboard shortcuts need focus; a click in the viewport takes it
    st->down[0] = p.IsLeftButtonPressed();
    st->down[1] = p.IsMiddleButtonPressed();
    st->down[2] = p.IsRightButtonPressed();
    st->last = st->downPos = pt.Position();
    st->dragged = false;
    EmitDoc("{\"type\":\"viewportPress\"}");  // JS closes any open menu: clicks on the native surface never reach RN's own dismiss layer
    sender.as<rn::Composition::ComponentView>().CapturePointer(a.Pointer());
    if (st->down[0] && st->host) {  // a press on a gizmo handle starts a drag (decided on the render thread)
      const float s = st->host->Scale(), px = pt.Position().X * s, py = pt.Position().Y * s;
      auto host = st->host;
      host->Post([px, py, host](Renderer& r) { if (r.GizmoBegin(px, py)) host->BeginDrag(); });
    }
    a.Handled(true);
  });
  view.PointerMoved([st, tag](auto const&, input::PointerRoutedEventArgs const& a) {
    if (!st->host || !(st->down[0] || st->down[1] || st->down[2])) return;
    auto pos = a.GetCurrentPoint(tag).Position();
    const float s = st->host->Scale();
    float dx = (pos.X - st->last.X) * s, dy = (pos.Y - st->last.Y) * s;
    st->last = pos;
    if (std::abs(pos.X - st->downPos.X) + std::abs(pos.Y - st->downPos.Y) > 3.0f) st->dragged = true;
    if (st->down[0]) {
      const float px = pos.X * s, py = pos.Y * s;
      st->host->Post([px, py](Renderer& r) { r.GizmoUpdate(px, py); });  // no-op unless a gizmo drag is active
    }
    if (!st->dragged) return;
    const bool shift = (a.KeyModifiers() & winrt::Windows::System::VirtualKeyModifiers::Shift) == winrt::Windows::System::VirtualKeyModifiers::Shift;
    const bool alt = (a.KeyModifiers() & winrt::Windows::System::VirtualKeyModifiers::Menu) == winrt::Windows::System::VirtualKeyModifiers::Menu;
    if (st->down[1] || (st->down[0] && alt)) {
      if (shift) st->host->Post([dx, dy](Renderer& r) { r.Pan(dx, dy); });
      else st->host->Post([dx, dy](Renderer& r) { r.Orbit(dx, dy); });
    } else if (st->down[2]) {
      st->host->Post([dx, dy](Renderer& r) { r.Pan(dx, dy); });
    }
    a.Handled(true);
  });
  view.PointerReleased([st, tag](auto const& sender, input::PointerRoutedEventArgs const& a) {
    auto pt = a.GetCurrentPoint(tag);
    const bool wasLeft = st->down[0], wasRight = st->down[2], dragged = st->dragged;
    st->down[0] = st->down[1] = st->down[2] = false;
    sender.as<rn::Composition::ComponentView>().ReleasePointerCapture(a.Pointer());
    if (wasRight && !dragged && st->host) {  // a right CLICK (not a pan): resolve the target under the pointer, then ask JS to show the context menu there
      const float s = st->host->Scale(), px = pt.Position().X * s, py = pt.Position().Y * s, dx = pt.Position().X, dy = pt.Position().Y;
      auto host = st->host;
      host->Post([px, py, dx, dy, host](Renderer& r) {
        const uint32_t hit = r.Pick(px, py);
        if (hit != r.Selected()) host->SelectRuntime(hit);  // an unselected target becomes the selection; the background clears it (no stale target)
        char buf[320];
        snprintf(buf, sizeof buf, "{\"type\":\"contextMenu\",\"target\":\"%s\",\"id\":\"%s\",\"x\":%.1f,\"y\":%.1f}", hit ? "object" : "background", bridge::UuidOf(hit).c_str(), dx, dy);
        EmitDoc(buf);
      });
    }
    if (wasLeft && st->host) {
      const float s = st->host->Scale(), px = pt.Position().X * s, py = pt.Position().Y * s;
      auto host = st->host;
      host->Post([px, py, dragged, host](Renderer& r) {
        if (r.GizmoActive()) { r.GizmoUpdate(px, py); r.GizmoEnd(); }  // commit: ONE transform command for the whole drag
        else if (!dragged) host->SelectRuntime(r.Pick(px, py));
      });
    }
    a.Handled(true);
  });
  view.PointerWheelChanged([st, tag](auto const&, input::PointerRoutedEventArgs const& a) {
    if (!st->host) return;
    float ticks = a.GetCurrentPoint(tag).Properties().MouseWheelDelta() / 120.0f;
    st->host->Post([ticks](Renderer& r) { r.Zoom(ticks); });
    a.Handled(true);
  });
  view.KeyDown([st](auto const&, input::KeyRoutedEventArgs const& a) {
    if (!st->host) return;
    using K = winrt::Windows::System::VirtualKey;
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0, shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    auto mode = [&](render::GizmoMode m) { st->host->Post([m](Renderer& r) { r.GizmoCancel(); r.SetGizmoMode(m); }); a.Handled(true); };
    switch (a.Key()) {
      case K::F: st->host->Post([shift](Renderer& r) { r.Frame(shift ? 0 : r.Selected()); }); a.Handled(true); break;  // selection if any, Shift+F = everything
      case K::Number1: case K::NumberPad1: st->host->Post([](Renderer& r) { ApplyPreset(r, "front"); }); a.Handled(true); break;
      case K::Number3: case K::NumberPad3: st->host->Post([](Renderer& r) { ApplyPreset(r, "right"); }); a.Handled(true); break;
      case K::Number7: case K::NumberPad7: st->host->Post([](Renderer& r) { ApplyPreset(r, "top"); }); a.Handled(true); break;
      case K::Number0: case K::NumberPad0: st->host->Post([](Renderer& r) { ApplyPreset(r, "iso"); }); a.Handled(true); break;
      case K::D: if (ctrl) { DuplicateSelection(); a.Handled(true); } break;
      case K::N: if (ctrl) { EmitDoc("{\"type\":\"shortcut\",\"name\":\"new\"}"); a.Handled(true); } break;
      case K::O: if (ctrl) { EmitDoc("{\"type\":\"shortcut\",\"name\":\"open\"}"); a.Handled(true); } break;
      case K::I: if (ctrl) { EmitDoc("{\"type\":\"shortcut\",\"name\":\"import\"}"); a.Handled(true); } break;
      case K::Home: st->host->Post([](Renderer& r) { r.Camera() = render::OrbitCamera{}; }); a.Handled(true); break;
      case K::Q: if (!ctrl) mode(render::GizmoMode::None); break;
      case K::W: if (!ctrl) mode(render::GizmoMode::Translate); break;
      case K::E: if (!ctrl) mode(render::GizmoMode::Rotate); break;
      case K::R: if (!ctrl) mode(render::GizmoMode::Scale); break;
      case K::X: if (!ctrl) { st->host->Post([](Renderer& r) { r.SetGizmoLocal(!r.GizmoLocal()); }); a.Handled(true); } break;
      case K::Escape: st->host->Post([](Renderer& r) { r.GizmoCancel(); }); a.Handled(true); break;
      case K::Z: if (ctrl) { DocRun(shift ? "history.redo" : "history.undo"); a.Handled(true); } break;
      case K::Y: if (ctrl) { DocRun("history.redo"); a.Handled(true); } break;
      case K::Delete: DeleteSelection(); a.Handled(true); break;
      case K::S: if (ctrl) { EmitDoc(shift ? "{\"type\":\"shortcut\",\"name\":\"saveAs\"}" : "{\"type\":\"shortcut\",\"name\":\"save\"}"); a.Handled(true); } break;
      default: break;
    }
  });
}

}  // namespace

// ---------------------------------------------------------------- native module (typed commands / telemetry / adapters)
REACT_MODULE(AnishapeEngineModule, L"AnishapeEngine")
struct AnishapeEngineModule {
  REACT_INIT(Init)
  void Init(rn::ReactContext const& ctx) noexcept {
    {
      std::lock_guard l(g_ctxMutex);
      g_context = ctx;
    }
    Doc().onEvent = [](const core::Event& e) {
      EmitDoc(Json::MakeObject().Set("type", e.type).Set("data", e.data).Dump());
      InvalidateAllHosts();
    };
    StartAutosave();
  }

  // ---- document / project API (typed, versioned; same service the viewport input uses)
  REACT_METHOD(DocCommand, L"docCommand")
  void DocCommand(std::string json, rn::ReactPromise<std::string>&& p) noexcept { p.Resolve(Doc().ExecuteJson(json).ToJson().Dump()); }

  // Same command API, run on a worker thread: imports can take seconds and must not freeze the UI thread.
  REACT_METHOD(DocCommandAsync, L"docCommandAsync")
  void DocCommandAsync(std::string json, rn::ReactPromise<std::string>&& p) noexcept {
    std::thread([p = std::move(p), json = std::move(json)]() mutable { p.Resolve(Doc().ExecuteJson(json).ToJson().Dump()); }).detach();
  }

  REACT_METHOD(DocState, L"docState")
  void DocState(rn::ReactPromise<std::string>&& p) noexcept {
    auto r = DocRun("document.get");
    Json j = r.result;
    j.Set("path", CurrentProjectPath());
    p.Resolve(j.Dump());
  }

  REACT_METHOD(ProjectNewM, L"projectNew")
  void ProjectNewM(rn::ReactPromise<std::string>&& p) noexcept { p.Resolve(ProjectNew()); }

  REACT_METHOD(ProjectOpenM, L"projectOpen")
  void ProjectOpenM(std::string path, rn::ReactPromise<std::string>&& p) noexcept {
    std::thread([p = std::move(p), path]() mutable { p.Resolve(ProjectOpen(path)); }).detach();  // may show a dialog
  }

  REACT_METHOD(ProjectSaveM, L"projectSave")
  void ProjectSaveM(std::string path, bool saveAs, rn::ReactPromise<std::string>&& p) noexcept {
    std::thread([p = std::move(p), path, saveAs]() mutable { p.Resolve(ProjectSave(path, saveAs)); }).detach();
  }

  REACT_METHOD(PickImageFileM, L"pickImageFile")
  void PickImageFileM(rn::ReactPromise<std::string>&& p) noexcept {
    std::thread([p = std::move(p)]() mutable { p.Resolve(PickImageFile()); }).detach();  // shows a dialog
  }
  REACT_METHOD(PickMeshFileM, L"pickMeshFile")
  void PickMeshFileM(rn::ReactPromise<std::string>&& p) noexcept {
    std::thread([p = std::move(p)]() mutable { p.Resolve(PickMeshFile()); }).detach();  // shows a dialog
  }

  REACT_METHOD(PickExportFileM, L"pickExportFile")
  void PickExportFileM(int kind, std::string suggested, rn::ReactPromise<std::string>&& p) noexcept {
    std::thread([p = std::move(p), kind, suggested]() mutable { p.Resolve(PickExportFile(kind, suggested)); }).detach();
  }

  REACT_METHOD(CadAvailableM, L"cadAvailable")
  void CadAvailableM(rn::ReactPromise<bool>&& p) noexcept {
#ifdef ANISHAPE_CAD
    p.Resolve(true);
#else
    p.Resolve(false);
#endif
  }

  REACT_METHOD(AutosaveNowM, L"autosaveNow")
  void AutosaveNowM(rn::ReactPromise<std::string>&& p) noexcept { p.Resolve(AutosaveNow()); }

  REACT_METHOD(RecoveryListM, L"recoveryList")
  void RecoveryListM(rn::ReactPromise<std::string>&& p) noexcept { p.Resolve(RecoveryList()); }

  REACT_METHOD(RecoveryRestoreM, L"recoveryRestore")
  void RecoveryRestoreM(std::string file, rn::ReactPromise<std::string>&& p) noexcept { p.Resolve(RecoveryRestore(file)); }

  REACT_METHOD(RecoveryDiscardM, L"recoveryDiscard")
  void RecoveryDiscardM(std::string file, rn::ReactPromise<std::string>&& p) noexcept { p.Resolve(RecoveryDiscard(file)); }

  REACT_METHOD(TempDirM, L"tempDir")
  void TempDirM(rn::ReactPromise<std::string>&& p) noexcept {
    char path[MAX_PATH];
    GetTempPathA(MAX_PATH, path);
    p.Resolve(std::string(path));
  }

  REACT_METHOD(GetAdapters, L"getAdapters")
  void GetAdapters(rn::ReactPromise<std::string>&& p) noexcept { p.Resolve(render::AdaptersToJson(render::EnumerateAdapters())); }

  // Self-test support (launched with --selftest): the app drives its own native commands and records a JSON report.
  REACT_METHOD(GetLaunchArgs, L"launchArgs")
  void GetLaunchArgs(rn::ReactPromise<std::string>&& p) noexcept { p.Resolve(winrt::to_string(winrt::hstring(GetCommandLineW()))); }

  REACT_METHOD(WriteReport, L"writeReport")
  void WriteReport(std::string json, rn::ReactPromise<std::string>&& p) noexcept {
    char path[MAX_PATH];
    GetTempPathA(MAX_PATH, path);
    strcat_s(path, "anishape-m1-selftest.json");
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") == 0 && f) { fwrite(json.data(), 1, json.size(), f); fclose(f); p.Resolve(path); }
    else p.Reject(rn::ReactError{"IO_ERROR", "cannot write report"});
  }

  // Self-test only: minimise then restore this app's own top-level window (no input injection into other apps).
  REACT_METHOD(TestMinimizeRestore, L"testMinimizeRestore")
  void TestMinimizeRestore(rn::ReactPromise<std::string>&& p) noexcept {
    if (!wcsstr(GetCommandLineW(), L"--selftest")) { p.Reject(rn::ReactError{"UNSUPPORTED", "self-test mode only"}); return; }
    std::thread([p = std::move(p)]() mutable {
      HWND w = FindWindowW(nullptr, L"Anishape");
      DWORD pid = 0;
      if (w) GetWindowThreadProcessId(w, &pid);
      if (!w || pid != GetCurrentProcessId()) { p.Reject(rn::ReactError{"NO_WINDOW", "app window not found"}); return; }
      ShowWindow(w, SW_MINIMIZE);
      Sleep(900);
      const bool wasIconic = IsIconic(w) != FALSE;
      ShowWindow(w, SW_RESTORE);
      Sleep(700);
      p.Resolve(wasIconic ? "minimized-and-restored" : "not-minimized");
    }).detach();
  }

  REACT_METHOD(SettingsGetM, L"settingsGet")
  void SettingsGetM(rn::ReactPromise<std::string>&& p) noexcept { p.Resolve(bridge::SettingsGet()); }
  REACT_METHOD(SettingsSetM, L"settingsSet")
  void SettingsSetM(std::string json, rn::ReactPromise<std::string>&& p) noexcept { p.Resolve(bridge::SettingsSet(json)); }

  /// Auto-update (see Updater.h). The network work runs on its own thread.
  REACT_METHOD(UpdateCheckM, L"updateCheck")
  void UpdateCheckM(std::string version, bool pre, rn::ReactPromise<std::string>&& p) noexcept {
    std::thread([p = std::move(p), version = std::move(version), pre]() mutable { p.Resolve(bridge::UpdateCheck(version, pre)); }).detach();
  }
  REACT_METHOD(UpdateDownloadM, L"updateDownload")
  void UpdateDownloadM(std::string url, std::string hashUrl, std::string name, rn::ReactPromise<std::string>&& p) noexcept {
    std::thread([p = std::move(p), url = std::move(url), hashUrl = std::move(hashUrl), name = std::move(name)]() mutable {
      wchar_t exe[MAX_PATH];
      GetModuleFileNameW(nullptr, exe, MAX_PATH);
      const auto dir = (std::filesystem::path(exe).parent_path() / L"updates").u8string();  // beside the install, so nothing is written to another drive
      p.Resolve(bridge::UpdateDownload(url, hashUrl, name, std::string(dir.begin(), dir.end())));
    }).detach();
  }
  REACT_METHOD(UpdateInstallM, L"updateInstall")
  void UpdateInstallM(std::string path, rn::ReactPromise<std::string>&& p) noexcept {
    const std::string r = bridge::UpdateInstall(path);
    const bool ok = r.find("\"ok\":true") != std::string::npos;
    p.Resolve(r);
    if (ok) std::thread([] { Sleep(700); ExitProcess(0); }).detach();  // the installer replaces our files: leave the way
  }

  /// Starts the alpha-1 studio (its own Rust engine) as a separate process: `AnishapeStudio.exe --legacy`.
  REACT_METHOD(LaunchLegacy, L"launchLegacy")
  void LaunchLegacy(rn::ReactPromise<std::string>&& p) noexcept {
    wchar_t exe[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) { p.Resolve(R"({"ok":false,"error":"cannot locate the executable"})"); return; }
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --legacy";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) { p.Resolve(R"({"ok":false,"error":"CreateProcess failed"})"); return; }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    p.Resolve(R"({"ok":true})");
  }

  REACT_METHOD(Quit, L"quit")
  void Quit() noexcept {
    if (wcsstr(GetCommandLineW(), L"--selftest") || wcsstr(GetCommandLineW(), L"--inputtest")) ExitProcess(0);  // only in test modes
  }

  // Input-test support (only with --inputtest): where this app's client area is on screen, and what the viewport shows.
  REACT_METHOD(WindowGeometry, L"windowGeometry")
  void WindowGeometry(rn::ReactPromise<std::string>&& p) noexcept {
    if (!wcsstr(GetCommandLineW(), L"--inputtest")) { p.Reject(rn::ReactError{"UNSUPPORTED", "input-test mode only"}); return; }
    HWND w = FindWindowW(nullptr, L"Anishape");
    DWORD pid = 0;
    if (w) GetWindowThreadProcessId(w, &pid);
    if (!w || pid != GetCurrentProcessId()) { p.Reject(rn::ReactError{"NO_WINDOW", "app window not found"}); return; }
    RECT rc{};
    GetClientRect(w, &rc);
    POINT o{0, 0};
    ClientToScreen(w, &o);
    char b[256];
    snprintf(b, sizeof(b), "{\"hwnd\":%llu,\"pid\":%lu,\"clientX\":%ld,\"clientY\":%ld,\"clientW\":%ld,\"clientH\":%ld,\"dpi\":%u}", (unsigned long long)(uintptr_t)w,
             (unsigned long)pid, o.x, o.y, rc.right, rc.bottom, GetDpiForWindow(w));
    p.Resolve(b);
  }

  REACT_METHOD(ViewportProbe, L"viewportProbe")
  void ViewportProbe(std::string viewportId, rn::ReactPromise<std::string>&& p) noexcept {
    if (!wcsstr(GetCommandLineW(), L"--inputtest")) { p.Reject(rn::ReactError{"UNSUPPORTED", "input-test mode only"}); return; }
    auto h = FindHost(viewportId);
    if (!h) { p.Resolve("{}"); return; }
    std::thread([p = std::move(p), h]() mutable { p.Resolve(h->ProbeJson()); }).detach();
  }

  REACT_METHOD(GetTelemetry, L"telemetry")
  void GetTelemetry(std::string viewportId, rn::ReactPromise<std::string>&& p) noexcept {
    auto h = FindHost(viewportId);
    p.Resolve(h ? h->TelemetryJson() : std::string("{}"));
  }

  // Typed command channel. { "type": "camera.preset", "preset": "iso|front|top|right" }, "viewport.frame",
  // "viewport.orthographic" {on}, "viewport.select" {id}, "debug.removeDevice".
  REACT_METHOD(Command, L"command")
  void Command(std::string viewportId, std::string json, rn::ReactPromise<std::string>&& p) noexcept {
    auto h = FindHost(viewportId);
    if (!h) { p.Reject(rn::ReactError{"NO_VIEWPORT", "viewport not mounted"}); return; }
    winrt::Windows::Data::Json::JsonObject obj{nullptr};
    if (!winrt::Windows::Data::Json::JsonObject::TryParse(winrt::to_hstring(json), obj)) {
      p.Reject(rn::ReactError{"VALIDATION_ERROR", "command is not valid JSON"});
      return;
    }
    const std::string type = winrt::to_string(obj.GetNamedString(L"type", L""));
    if (type == "camera.preset") {
      const std::string pr = winrt::to_string(obj.GetNamedString(L"preset", L"iso"));
      h->Post([pr](Renderer& r) { ApplyPreset(r, pr); });
    } else if (type == "viewport.frame") {
      const bool selected = obj.GetNamedBoolean(L"selected", false);  // true: fit the selected object (everything when nothing is selected)
      h->Post([selected](Renderer& r) { r.Frame(selected ? r.Selected() : 0); });
    } else if (type == "viewport.focus") {
      h->FocusView();
    } else if (type == "viewport.grid") {
      const bool on = obj.GetNamedBoolean(L"on", true);
      h->Post([on](Renderer& r) { r.showGrid = on; });
    } else if (type == "viewport.orthographic") {
      const bool on = obj.GetNamedBoolean(L"on", false);
      h->Post([on](Renderer& r) { r.Camera().orthographic = on; });
    } else if (type == "viewport.select") {
      const uint32_t id = (uint32_t)obj.GetNamedNumber(L"id", 0);
      h->Post([id, h](Renderer&) { h->SelectRuntime(id); });
    } else if (type == "debug.removeDevice") {
      h->Post([](Renderer& r) { r.DebugRemoveDevice(); });
    } else if (type == "viewport.pickObject") {
      // test hook: ray-cast through the projected centre of object `id` (must hit that object); `id` 0 = empty corner
      const uint32_t id = obj.HasKey(L"nodeId") ? (obj.GetNamedString(L"nodeId").empty() ? 0u : bridge::RuntimeId(winrt::to_string(obj.GetNamedString(L"nodeId")))) : (uint32_t)obj.GetNamedNumber(L"id", 0);
      h->Post([id, h](Renderer& r) {
        float px = 2, py = 2;
        for (const auto& o : r.Scene()) if (o.id == id) r.Project(o.position, &px, &py);
        const uint32_t hit = r.Pick(px, py);
        h->SelectRuntime(hit);
      });
    } else if (type == "viewport.gizmo") {
      const std::string m = winrt::to_string(obj.GetNamedString(L"mode", L"none"));
      const bool local = obj.GetNamedBoolean(L"local", false);
      const float st = (float)obj.GetNamedNumber(L"snapTranslate", 0), sa = (float)obj.GetNamedNumber(L"snapAngle", 0);
      h->Post([m, local, st, sa](Renderer& r) {
        r.GizmoCancel();
        r.SetGizmoMode(m == "translate" ? render::GizmoMode::Translate : m == "rotate" ? render::GizmoMode::Rotate : m == "scale" ? render::GizmoMode::Scale : render::GizmoMode::None);
        r.SetGizmoLocal(local);
        r.snapTranslate = st;
        r.snapAngleDeg = sa;
      });
    } else if (type == "debug.gizmoDrag") {
      // test hook: drives the real gizmo code path (hit test -> drag -> release -> one document command) without input injection
      const std::string m = winrt::to_string(obj.GetNamedString(L"mode", L"translate"));
      const int axis = (int)obj.GetNamedNumber(L"axis", 0);
      const double amount = obj.GetNamedNumber(L"amount", 0);
      h->Post([m, axis, amount, h](Renderer& r) {
        render::SceneObject o{};
        bool found = false;
        for (auto& x : r.Scene()) if (x.id == r.Selected()) { o = x; found = true; }
        if (!found) return;
        r.GizmoCancel();
        r.SetGizmoLocal(false);
        r.SetGizmoMode(m == "rotate" ? render::GizmoMode::Rotate : m == "scale" ? render::GizmoMode::Scale : render::GizmoMode::Translate);
        const float L = r.Camera().distance * 0.18f;
        float hx = 0, hy = 0, tx = 0, ty = 0;
        if (m == "rotate") {
          r.GizmoRingPixel(axis, 0.6f, &hx, &hy);
          r.GizmoRingPixel(axis, 0.6f + (float)amount * 3.14159265f / 180.f, &tx, &ty);
        } else {
          r.GizmoHandlePixel(axis, &hx, &hy);
          const float dist = m == "scale" ? 0.7f * L * (float)amount : 0.7f * L + (float)amount;
          const float d[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
          DirectX::XMVECTOR dv = DirectX::XMVectorSet(d[axis][0], d[axis][1], d[axis][2], 0);
          if (m == "scale") dv = DirectX::XMVector3Rotate(dv, DirectX::XMLoadFloat4(&o.rotation));  // scale handles follow the object's own axes
          DirectX::XMFLOAT3 df;
          DirectX::XMStoreFloat3(&df, dv);
          r.Project({o.position.x + df.x * dist, o.position.y + df.y * dist, o.position.z + df.z * dist}, &tx, &ty);
        }
        if (r.GizmoBegin(hx, hy)) {
          h->BeginDrag();
          r.GizmoUpdate(tx, ty);
          r.GizmoEnd();
        }
      });
    } else {
      p.Reject(rn::ReactError{"UNSUPPORTED", "unknown command type: " + type});
      return;
    }
    p.Resolve("{\"ok\":true}");
  }
};

// ---------------------------------------------------------------- Fabric component
namespace {
// RNW requires every custom view component to supply a props object (same pattern as generated codegen props).
struct ViewportProps : winrt::implements<ViewportProps, rn::IComponentProps> {
  ViewportProps(rn::ViewProps props, rn::IComponentProps const&) : ViewProps(props) {}
  void SetProp(uint32_t, winrt::hstring, rn::IJSValueReader) noexcept {}  // no custom props yet; id travels in testID
  const rn::ViewProps ViewProps;
};

ViewState* StateOf(rn::ComponentView const& view) {
  auto ud = view.UserData();
  return ud ? winrt::get_self<ViewState>(ud) : nullptr;  // ViewState is the only UserData we ever set
}
}  // namespace

void RegisterViewportComponent(rn::IReactPackageBuilder const& packageBuilder) noexcept {
  packageBuilder.as<rn::IReactPackageBuilderFabric>().AddViewComponent(L"AnishapeViewport", [](rn::IReactViewComponentBuilder const& builder) noexcept {
    auto compBuilder = builder.as<rn::Composition::IReactCompositionViewComponentBuilder>();

    builder.SetCreateProps([](rn::ViewProps props, rn::IComponentProps const& cloneFrom) noexcept { return winrt::make<ViewportProps>(props, cloneFrom); });

    builder.SetUpdatePropsHandler([](rn::ComponentView const& view, rn::IComponentProps const& newProps, rn::IComponentProps const&) noexcept {
      auto* st = StateOf(view);
      if (!st || !newProps) return;
      const std::string id = winrt::to_string(winrt::get_self<ViewportProps>(newProps)->ViewProps.TestId());
      if (id.empty() || !st->host || st->host->Id() == id) return;
      st->host->SetId(id);
      std::lock_guard l(g_hostsMutex);
      g_hosts[id] = st->host;
    });

    compBuilder.SetUpdateLayoutMetricsHandler(
        [](rn::ComponentView const& view, rn::LayoutMetrics const& n, rn::LayoutMetrics const&) noexcept {
          if (auto* st = StateOf(view); st && st->host) st->host->SetLayout(n.Frame.Width, n.Frame.Height, n.PointScaleFactor);
        });

    compBuilder.SetViewComponentViewInitializer([](rn::ComponentView const& view) noexcept {
      auto st = winrt::make_self<ViewState>();
      view.UserData(*st);
      WireInput(view, st.get());
      view.Destroying([st](auto const&, auto const&) {
        if (st->host) {
          std::lock_guard l(g_hostsMutex);
          g_hosts.erase(st->host->Id());
        }
        if (st->host) st->host->Stop();
        st->host = nullptr;
      });
    });

    compBuilder.SetCreateVisualHandler([](rn::ComponentView const& view) noexcept {
      auto compositor = view.as<rn::Composition::ComponentView>().Compositor();
      auto visual = compositor.CreateSpriteVisual();
      visual.Brush(compositor.CreateColorBrush(winrt::Windows::UI::Color{255, 5, 7, 12}));  // shown until the swap chain binds
      auto* st = StateOf(view);
      if (!st) return visual;
      auto queue = winrt::Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread();
      st->host = std::make_shared<ViewportHost>(compositor, visual, queue);
      st->host->SetFocusFn([weak = winrt::make_weak(view)] { if (auto v = weak.get()) v.TryFocus(); });
      st->host->Start();
      return visual;
    });
  });
}

}  // namespace anishape::bridge
