#include "D3D11Interop.h"

#include <cstdio>
#include <cstring>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

namespace anishape::render {

using Microsoft::WRL::ComPtr;

static bool Fail(std::string* e, const char* what, HRESULT hr) {
  if (e) {
    char b[160];
    snprintf(b, sizeof(b), "%s failed (0x%08X)", what, static_cast<unsigned>(hr));
    *e = b;
  }
  return false;
}

bool D3D11Interop::Init(LUID luid, std::string* error) {
  ComPtr<IDXGIFactory6> f;
  HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&f));
  if (FAILED(hr)) return Fail(error, "CreateDXGIFactory2", hr);
  ComPtr<IDXGIAdapter1> a;
  hr = f->EnumAdapterByLuid(luid, IID_PPV_ARGS(&a));
  if (FAILED(hr)) return Fail(error, "EnumAdapterByLuid", hr);
  const D3D_FEATURE_LEVEL fl[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
  hr = D3D11CreateDevice(a.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, fl, 2, D3D11_SDK_VERSION, &device_, nullptr, &ctx_);
  if (FAILED(hr)) return Fail(error, "D3D11CreateDevice", hr);
  ComPtr<ID3D11Multithread> mt;
  if (SUCCEEDED(device_.As(&mt))) mt->SetMultithreadProtected(TRUE);  // the compositor shares this device
  if (FAILED(device_.As(&device1_))) return Fail(error, "ID3D11Device1", E_NOINTERFACE);
  D3D11_QUERY_DESC qd{D3D11_QUERY_EVENT, 0};
  device_->CreateQuery(&qd, &eventQuery_);
  return true;
}

void D3D11Interop::Shutdown() {
  eventQuery_.Reset();
  src_.Reset();
  ctx_.Reset();
  device1_.Reset();
  device_.Reset();
}

bool D3D11Interop::OpenShared(HANDLE h, std::string* error) {
  src_.Reset();
  if (!device1_ || !h) return Fail(error, "OpenShared (no device or handle)", E_INVALIDARG);
  HRESULT hr = device1_->OpenSharedResource1(h, IID_PPV_ARGS(&src_));
  CloseHandle(h);
  if (FAILED(hr)) return Fail(error, "OpenSharedResource1", hr);
  D3D11_TEXTURE2D_DESC d{};
  src_->GetDesc(&d);
  w_ = d.Width;
  h_ = d.Height;
  return true;
}

bool D3D11Interop::CopyTo(ID3D11Texture2D* dst, int x, int y) {
  if (!src_ || !dst) return false;
  ctx_->CopySubresourceRegion(dst, 0, (UINT)x, (UINT)y, 0, src_.Get(), 0, nullptr);
  static const bool skipWait = GetEnvironmentVariableA("ANISHAPE_NO_COPY_WAIT", nullptr, 0) > 0;  // diagnostic switch: reproduces the old unsynchronised copy
  if (eventQuery_ && !skipWait) {  // the next D3D12 frame overwrites this texture: do not return before the copy has really finished (it flickered on heavy scenes)
    ctx_->End(eventQuery_.Get());
    ctx_->Flush();
    BOOL done = FALSE;
    for (int i = 0; i < 4000 && ctx_->GetData(eventQuery_.Get(), &done, sizeof(done), 0) == S_FALSE; ++i) Sleep(0);
  }
  return true;
}

bool D3D11Interop::ReadbackBgra(std::vector<uint8_t>* out) {
  if (!src_) return false;
  D3D11_TEXTURE2D_DESC d{};
  src_->GetDesc(&d);
  D3D11_TEXTURE2D_DESC sd = d;
  sd.Usage = D3D11_USAGE_STAGING;
  sd.BindFlags = 0;
  sd.MiscFlags = 0;
  sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;  // typeless source is reinterpreted by the copy (same format family)
  ComPtr<ID3D11Texture2D> st;
  if (FAILED(device_->CreateTexture2D(&sd, nullptr, &st))) return false;
  ctx_->CopyResource(st.Get(), src_.Get());
  D3D11_MAPPED_SUBRESOURCE m{};
  if (FAILED(ctx_->Map(st.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
  out->resize((size_t)d.Width * d.Height * 4);
  for (UINT y = 0; y < d.Height; ++y) memcpy(out->data() + (size_t)y * d.Width * 4, (const uint8_t*)m.pData + (size_t)y * m.RowPitch, (size_t)d.Width * 4);
  ctx_->Unmap(st.Get(), 0);
  return true;
}

}  // namespace anishape::render
