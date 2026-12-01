// Headless render tool (no window): imports a URDF / mesh through the real document commands, builds the render scene exactly as the app
// does, renders it offscreen on the GPU, writes a PNG, and can measure temporal stability.
//   render_snapshot <file.urdf|.dae|.stl|.obj|.glb> <out.png> [--flicker N] [--yaw rad] [--pitch rad] [--size WxH]
// --flicker N renders N frames twice: re-submitting the same scene (what every document event does) and re-rendering without changes, and
// reports how many pixels differ from the first frame (0 = perfectly stable).
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "../bridge/SceneBuild.h"
#include "../core/DocumentService.h"
#include "../renderer/d3d12/D3D11Interop.h"
#include "../renderer/d3d12/Renderer.h"

using namespace anishape;
namespace fs = std::filesystem;

static uint32_t Crc(const uint8_t* d, size_t n, uint32_t c = 0xFFFFFFFFu) {
  static uint32_t t[256];
  if (!t[1]) for (uint32_t i = 0; i < 256; ++i) { uint32_t v = i; for (int k = 0; k < 8; ++k) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1; t[i] = v; }
  for (size_t i = 0; i < n; ++i) c = t[(c ^ d[i]) & 0xFF] ^ (c >> 8);
  return c;
}
static void Be32(std::vector<uint8_t>& o, uint32_t v) { for (int s = 24; s >= 0; s -= 8) o.push_back((v >> s) & 0xFF); }
static void Chunk(std::vector<uint8_t>& o, const char* type, const std::vector<uint8_t>& data) {
  Be32(o, (uint32_t)data.size());
  std::vector<uint8_t> td(type, type + 4);
  td.insert(td.end(), data.begin(), data.end());
  o.insert(o.end(), td.begin(), td.end());
  Be32(o, Crc(td.data(), td.size()) ^ 0xFFFFFFFFu);
}
static bool WritePng(const char* path, const std::vector<uint8_t>& bgra, uint32_t w, uint32_t h) {
  std::vector<uint8_t> raw;
  for (uint32_t y = 0; y < h; ++y) {
    raw.push_back(0);
    for (uint32_t x = 0; x < w; ++x) { const uint8_t* p = &bgra[((size_t)y * w + x) * 4]; raw.push_back(p[2]); raw.push_back(p[1]); raw.push_back(p[0]); }
  }
  std::vector<uint8_t> z{0x78, 0x01};
  uint32_t a = 1, b = 0;
  for (uint8_t c : raw) { a = (a + c) % 65521; b = (b + a) % 65521; }
  for (size_t i = 0; i < raw.size(); i += 65535) {
    size_t n = (std::min<size_t>)(65535, raw.size() - i);
    z.push_back(i + n >= raw.size() ? 1 : 0);
    z.push_back((uint8_t)(n & 0xFF)); z.push_back((uint8_t)(n >> 8)); z.push_back((uint8_t)(~n & 0xFF)); z.push_back((uint8_t)((~n >> 8) & 0xFF));
    z.insert(z.end(), raw.begin() + i, raw.begin() + i + n);
  }
  Be32(z, (b << 16) | a);
  std::vector<uint8_t> out{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A}, ihdr;
  Be32(ihdr, w); Be32(ihdr, h);
  ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});
  Chunk(out, "IHDR", ihdr);
  Chunk(out, "IDAT", z);
  Chunk(out, "IEND", {});
  FILE* f = fopen(path, "wb");
  if (!f) return false;
  fwrite(out.data(), 1, out.size(), f);
  fclose(f);
  return true;
}

static size_t Diff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
  size_t n = 0;
  for (size_t i = 0; i + 3 < a.size() && i + 3 < b.size(); i += 4)
    if (std::abs((int)a[i] - b[i]) > 2 || std::abs((int)a[i + 1] - b[i + 1]) > 2 || std::abs((int)a[i + 2] - b[i + 2]) > 2) ++n;
  return n;
}

int main(int argc, char** argv) {
  if (argc < 3) { printf("usage: render_snapshot <file> <out.png> [--flicker N] [--yaw r] [--pitch r] [--size WxH]\n"); return 2; }
  int flicker = 0, shared = 0, W = 1280, H = 720;
  double smooth = 50;
  float yaw = -0.8f, pitch = 0.45f, dist = 1.f;
  for (int i = 3; i < argc; ++i) {
    if (!strcmp(argv[i], "--flicker") && i + 1 < argc) flicker = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--shared") && i + 1 < argc) shared = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--smooth") && i + 1 < argc) smooth = atof(argv[++i]);
    else if (!strcmp(argv[i], "--yaw") && i + 1 < argc) yaw = (float)atof(argv[++i]);
    else if (!strcmp(argv[i], "--pitch") && i + 1 < argc) pitch = (float)atof(argv[++i]);
    else if (!strcmp(argv[i], "--dist") && i + 1 < argc) dist = (float)atof(argv[++i]);
    else if (!strcmp(argv[i], "--size") && i + 1 < argc) sscanf(argv[++i], "%dx%d", &W, &H);
  }
  const fs::path file = argv[1];
  const std::string f8 = [&] { auto u = file.u8string(); return std::string(u.begin(), u.end()); }();
  core::DocumentService s;
  core::Request r;
  r.requestId = "snap";
  const bool urdf = file.extension() == ".urdf";
  r.type = urdf ? "robot.import" : "scene.import";
  r.payload = core::Json::MakeObject().Set("path", f8);
  if (!urdf) r.payload.Set("smoothAngle", smooth);
  r.expectedRevision = (int64_t)s.Revision();
  const auto t0 = GetTickCount64();
  auto resp = s.Execute(r);
  if (!resp.ok) { printf("import failed: %s %s\n", resp.errorCode.c_str(), resp.errorMessage.c_str()); return 1; }
  const auto snap = s.Snapshot();
  uint64_t tris = 0;
  for (const auto& [id, a] : snap->assets) tris += a->indices.size() / 3;
  printf("imported %zu nodes, %zu assets, %llu triangles in %llu ms\n", snap->nodes.size(), snap->assets.size(), (unsigned long long)tris, (unsigned long long)(GetTickCount64() - t0));

  render::Renderer rd;
  render::Options o;
  o.composition = false;
  o.width = (uint32_t)W;
  o.height = (uint32_t)H;
  std::string err;
  if (!rd.Init(o, &err)) { printf("renderer init failed: %s\n", err.c_str()); return 1; }
  rd.SetScene(bridge::BuildScene(*snap));
  rd.FrameAll();
  rd.Camera().yaw = yaw;
  rd.Camera().pitch = pitch;
  rd.Camera().distance *= dist;
  rd.RenderFrame();
  std::vector<uint8_t> first;
  uint32_t w = 0, h = 0;
  if (!rd.ReadbackBgra(&first, &w, &h)) { printf("readback failed\n"); return 1; }
  WritePng(argv[2], first, w, h);
  printf("wrote %s (%ux%u) on %s\n", argv[2], w, h, rd.GetTelemetry().adapter.c_str());

  if (shared > 0) {  // the app's presentation path: D3D12 -> shared texture -> D3D11 copy; frames differ (the camera moves) so a racing copy shows up as a mismatch
    render::Renderer sr;
    render::Options so;
    so.composition = false;
    so.sharedTarget = true;
    so.width = (uint32_t)W;
    so.height = (uint32_t)H;
    render::D3D11Interop dx;
    if (!sr.Init(so, &err) || !dx.Init(sr.AdapterLuid(), &err) || !dx.OpenShared(sr.CreateSharedTargetHandle(), &err)) { printf("shared init failed: %s\n", err.c_str()); return 1; }
    sr.SetScene(bridge::BuildScene(*snap));
    sr.FrameAll();
    sr.Camera().distance *= dist;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = (UINT)W; td.Height = (UINT)H; td.MipLevels = td.ArraySize = 1; td.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB; td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> stage;
    std::vector<Microsoft::WRL::ComPtr<ID3D11Texture2D>> dsts((size_t)shared);
    for (auto& d : dsts) dx.Device()->CreateTexture2D(&td, nullptr, &d);
    td.Usage = D3D11_USAGE_STAGING; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; td.BindFlags = 0;
    dx.Device()->CreateTexture2D(&td, nullptr, &stage);
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> cx;
    dx.Device()->GetImmediateContext(&cx);
    // Back-to-back frames exactly like a busy viewport: render, copy, render the next... with NO readback in between. Each copy goes to its own
    // texture; afterwards every copy must equal the reference render of that frame (a copy that raced the next frame shows another pose).
    std::vector<std::vector<uint8_t>> refs((size_t)shared);
    for (int i = 0; i < shared; ++i) {
      const float y = yaw + 0.06f * (float)i;
      rd.Camera().yaw = y; rd.RenderFrame();
      rd.ReadbackBgra(&refs[(size_t)i], &w, &h);
    }
    for (int i = 0; i < shared; ++i) {
      sr.Camera().yaw = yaw + 0.06f * (float)i; sr.Camera().pitch = pitch; sr.Camera().target = rd.Camera().target; sr.Camera().distance = rd.Camera().distance;
      sr.RenderFrame();
      dx.CopyTo(dsts[(size_t)i].Get(), 0, 0);   // what the viewport host does after every frame
    }
    int bad = 0;
    for (int i = 0; i < shared; ++i) {
      cx->CopyResource(stage.Get(), dsts[(size_t)i].Get());
      D3D11_MAPPED_SUBRESOURCE m{};
      if (SUCCEEDED(cx->Map(stage.Get(), 0, D3D11_MAP_READ, 0, &m))) {
        std::vector<uint8_t> got((size_t)W * H * 4);
        for (int r2 = 0; r2 < H; ++r2) memcpy(&got[(size_t)r2 * W * 4], (const uint8_t*)m.pData + (size_t)r2 * m.RowPitch, (size_t)W * 4);
        cx->Unmap(stage.Get(), 0);
        if (Diff(refs[(size_t)i], got) > 50) ++bad;
      }
    }
    printf("presentation path (%d moving frames): %d frame(s) differ from the reference render (0 = no tearing)%s\n", shared, bad, GetEnvironmentVariableA("ANISHAPE_NO_COPY_WAIT", nullptr, 0) ? "  [copy wait DISABLED]" : "");
  }
  if (flicker > 0) {
    size_t worstResubmit = 0, worstStatic = 0;
    double msResubmit = 0;
    for (int i = 0; i < flicker; ++i) {
      const auto t1 = GetTickCount64();
      rd.SetScene(bridge::BuildScene(*snap));  // exactly what a document event does
      rd.RenderFrame();
      std::vector<uint8_t> px;
      rd.ReadbackBgra(&px, &w, &h);
      msResubmit += (double)(GetTickCount64() - t1);
      worstResubmit = (std::max)(worstResubmit, Diff(first, px));
    }
    for (int i = 0; i < flicker; ++i) {
      rd.RenderFrame();
      std::vector<uint8_t> px;
      rd.ReadbackBgra(&px, &w, &h);
      worstStatic = (std::max)(worstStatic, Diff(first, px));
    }
    printf("flicker test (%d frames): re-submitting the scene -> worst %zu differing pixels (avg %.1f ms/frame); re-rendering unchanged -> worst %zu differing pixels\n", flicker, worstResubmit, msResubmit / flicker, worstStatic);
    // orbit a little and back: a stable renderer returns to the identical image
    rd.Camera().yaw += 0.3f; rd.RenderFrame();
    rd.Camera().yaw = yaw; rd.RenderFrame();
    std::vector<uint8_t> back;
    rd.ReadbackBgra(&back, &w, &h);
    printf("orbit and return -> %zu differing pixels\n", Diff(first, back));
  }
  return 0;
}
