#include "ImageDecode.h"

#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

namespace anishape::bridge {

using Microsoft::WRL::ComPtr;

namespace {
struct ComScope {  // COM must be initialised on the calling thread; a different apartment model already set up is fine
  bool owned = false;
  ComScope() { const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED); owned = SUCCEEDED(hr); }
  ~ComScope() { if (owned) CoUninitialize(); }
};

bool OpenFrame(const std::vector<uint8_t>& bytes, ComPtr<IWICImagingFactory>* factory, ComPtr<IWICBitmapFrameDecode>* frame, std::string* err) {
  auto fail = [&](const char* m) { if (err) *err = m; return false; };
  if (bytes.empty() || bytes.size() > (64u << 20)) return fail("the image is empty or larger than 64 MiB");
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory->GetAddressOf())))) return fail("the Windows imaging component is not available");
  ComPtr<IWICStream> stream;
  if (FAILED((*factory)->CreateStream(&stream)) || FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), (DWORD)bytes.size()))) return fail("cannot read the image data");
  ComPtr<IWICBitmapDecoder> dec;
  if (FAILED((*factory)->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec))) return fail("not a picture Windows can decode (use PNG, JPEG or BMP)");
  if (FAILED(dec->GetFrame(0, frame->GetAddressOf()))) return fail("the picture has no readable frame");
  return true;
}
}  // namespace

bool ProbeImage(const std::vector<uint8_t>& bytes, uint32_t* width, uint32_t* height, std::string* err) {
  ComScope com;
  ComPtr<IWICImagingFactory> f;
  ComPtr<IWICBitmapFrameDecode> frame;
  if (!OpenFrame(bytes, &f, &frame, err)) return false;
  UINT w = 0, h = 0;
  if (FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0 || w > 32768 || h > 32768) { if (err) *err = "the picture size is invalid or larger than 32768 pixels"; return false; }
  *width = w;
  *height = h;
  return true;
}

std::shared_ptr<render::ImageData> DecodeImage(const std::vector<uint8_t>& bytes, uint32_t maxDim) {
  ComScope com;
  ComPtr<IWICImagingFactory> f;
  ComPtr<IWICBitmapFrameDecode> frame;
  std::string err;
  if (!OpenFrame(bytes, &f, &frame, &err)) return nullptr;
  UINT w = 0, h = 0;
  if (FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0) return nullptr;
  ComPtr<IWICBitmapSource> src = frame;
  if (w > maxDim || h > maxDim) {
    const double k = (double)maxDim / (double)std::max(w, h);
    const UINT nw = std::max(1u, (UINT)(w * k)), nh = std::max(1u, (UINT)(h * k));
    ComPtr<IWICBitmapScaler> sc;
    if (FAILED(f->CreateBitmapScaler(&sc)) || FAILED(sc->Initialize(src.Get(), nw, nh, WICBitmapInterpolationModeFant))) return nullptr;
    src = sc;
    w = nw;
    h = nh;
  }
  ComPtr<IWICFormatConverter> conv;
  if (FAILED(f->CreateFormatConverter(&conv)) || FAILED(conv->Initialize(src.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return nullptr;
  auto out = std::make_shared<render::ImageData>();
  out->width = w;
  out->height = h;
  out->rgba.resize((size_t)w * h * 4);
  if (FAILED(conv->CopyPixels(nullptr, w * 4, (UINT)out->rgba.size(), out->rgba.data()))) return nullptr;
  return out;
}

}  // namespace anishape::bridge
