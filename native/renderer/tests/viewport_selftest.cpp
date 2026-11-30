// Headless native test for the D3D12 viewport renderer (M1). Requires a real D3D12 hardware adapter.
// Usage: viewport_selftest.exe [--png out.png] [--report out.json]
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "../d3d12/Renderer.h"
#include "../d3d12/D3D11Interop.h"

using namespace anishape::render;

static int g_fail = 0;
#define CHECK(cond, msg)                                  \
  do {                                                    \
    if (cond) { printf("  PASS  %s\n", msg); }            \
    else { printf("  FAIL  %s\n", msg); ++g_fail; }       \
  } while (0)

// --- minimal PNG writer (stored deflate) so evidence screenshots need no encoder dependency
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
    size_t n = std::min<size_t>(65535, raw.size() - i);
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

static uint64_t Hash(const std::vector<uint8_t>& v) {
  uint64_t h = 1469598103934665603ull;
  for (uint8_t c : v) { h ^= c; h *= 1099511628211ull; }
  return h;
}
static size_t CountDistinct(const std::vector<uint8_t>& v) {
  size_t differing = 0;
  for (size_t i = 4; i < v.size(); i += 4 * 97)
    if (memcmp(&v[i], &v[0], 3) != 0) ++differing;
  return differing;
}

int main(int argc, char** argv) {
  const char* pngPath = nullptr;
  const char* reportPath = nullptr;
  for (int i = 1; i + 1 < argc; ++i) {
    if (!strcmp(argv[i], "--png")) pngPath = argv[i + 1];
    if (!strcmp(argv[i], "--report")) reportPath = argv[i + 1];
  }

  printf("== adapters\n");
  auto adapters = EnumerateAdapters();
  std::string json = AdaptersToJson(adapters);
  printf("%s\n", json.c_str());
  int hw = 0, selected = 0;
  for (auto& a : adapters) { hw += a.d3d12Capable; selected += a.selected; }
  CHECK(hw >= 1, "at least one hardware D3D12 adapter enumerated");
  CHECK(selected == 1, "exactly one adapter selected");
  bool selectedIsSoftware = false;
  for (auto& a : adapters) if (a.selected && a.software) selectedIsSoftware = true;
  CHECK(!selectedIsSoftware, "selected adapter is not a software adapter");

  printf("== init + render\n");
  Renderer r;
  Options opt;
  opt.composition = false;
  opt.width = 960;
  opt.height = 540;
  std::string err;
  bool ok = r.Init(opt, &err);
  CHECK(ok, ok ? "renderer initialised (device, queue, PSOs, buffers)" : err.c_str());
  if (!ok) return 1;
  printf("  adapter: %s\n", r.GetTelemetry().adapter.c_str());
  for (int i = 0; i < 4; ++i) r.RenderFrame();
  std::vector<uint8_t> px;
  uint32_t w = 0, h = 0;
  CHECK(r.ReadbackBgra(&px, &w, &h) && w == 960 && h == 540, "readback 960x540");
  CHECK(CountDistinct(px) > 200, "frame contains grid and solids (not a uniform clear)");
  if (pngPath) CHECK(WritePng(pngPath, px, w, h), "wrote evidence PNG");

  printf("== picking\n");
  float sx = 0, sy = 0;
  CHECK(r.Project({0, 0, 0.5f}, &sx, &sy), "project cube 1 centre");
  CHECK(r.Pick(sx, sy) == 1, "pick at cube 1 centre returns id 1");
  r.Project({2.2f, 0.6f, 0.4f}, &sx, &sy);
  CHECK(r.Pick(sx, sy) == 2, "pick at cube 2 centre returns id 2");
  CHECK(r.Pick(2, 2) == 0, "pick on empty corner returns 0");
  r.Select(1);
  r.RenderFrame();
  std::vector<uint8_t> sel;
  r.ReadbackBgra(&sel, &w, &h);
  CHECK(Hash(sel) != Hash(px), "selection changes the rendered image (outline pass)");

  printf("== camera + resize\n");
  r.Orbit(120, -40);
  r.Zoom(2);
  r.Pan(30, 10);
  r.RenderFrame();
  std::vector<uint8_t> moved;
  r.ReadbackBgra(&moved, &w, &h);
  CHECK(Hash(moved) != Hash(sel), "orbit/zoom/pan change the image");
  r.Resize(640, 360);
  r.RenderFrame();
  std::vector<uint8_t> tiny;
  CHECK(r.ReadbackBgra(&tiny, &w, &h) && w == 640 && h == 360, "resize to 640x360 renders at new size");
  CHECK(CountDistinct(tiny) > 100, "resized frame still valid");

  printf("== telemetry\n");
  auto t = r.GetTelemetry();
  printf("  frames=%llu cpuMs=%.3f gpuMs=%.3f vramUsedMB=%llu vramBudgetMB=%llu\n", (unsigned long long)t.frames, t.cpuFrameMs, t.gpuFrameMs,
         (unsigned long long)(t.vramLocalUsed >> 20), (unsigned long long)(t.vramLocalBudget >> 20));
  CHECK(t.frames >= 6, "frame counter advances");
  CHECK(t.cpuFrameMs > 0, "CPU frame time measured");

  printf("== device removal recovery\n");
  const auto objsBefore = r.Scene().size();
  r.DebugRemoveDevice();
  r.RenderFrame();  // detects removal, tears down, recreates
  r.RenderFrame();
  CHECK(r.GetTelemetry().deviceRecreations == 1, "device recreated exactly once after RemoveDevice");
  CHECK(r.Scene().size() == objsBefore && r.Selected() == 1, "scene and selection survive device loss");
  std::vector<uint8_t> rec;
  CHECK(r.ReadbackBgra(&rec, &w, &h) && CountDistinct(rec) > 100, "renders correctly after recovery");

  printf("== shared-target interop (D3D12 render -> D3D11 read, as used by the composition surface)\n");
  {
    Renderer sr;
    Options so;
    so.composition = false;
    so.sharedTarget = true;
    so.width = 800;
    so.height = 450;
    std::string e2;
    bool sok = sr.Init(so, &e2);
    CHECK(sok, sok ? "shared-target renderer initialised" : e2.c_str());
    if (sok) {
      anishape::render::D3D11Interop dx;
      std::string e3;
      CHECK(dx.Init(sr.AdapterLuid(), &e3), "D3D11 device created on the same adapter LUID");
      bool reopened = false;
      sr.onTargetRecreated = [&] {
        std::string e;
        // after device loss the D3D11 side must be rebuilt too (the bridge also calls SetRenderingDevice on the composition graphics device)
        static uint32_t lastRecreations = 0;
        if (sr.GetTelemetry().deviceRecreations != lastRecreations) { lastRecreations = sr.GetTelemetry().deviceRecreations; dx.Shutdown(); dx.Init(sr.AdapterLuid(), &e); }
        HANDLE hh = sr.CreateSharedTargetHandle();
        reopened = dx.OpenShared(hh, &e);
        printf("  [debug] recreated cb: removedReason=0x%08X handle=%p open=%d err=%s\n", (unsigned)dx.Device()->GetDeviceRemovedReason(), (void*)hh, (int)reopened, e.c_str());
      };
      CHECK(dx.OpenShared(sr.CreateSharedTargetHandle(), &e3) && dx.Width() == 800 && dx.Height() == 450, "D3D11 opened the shared D3D12 texture (800x450)");
      sr.RenderFrame();
      std::vector<uint8_t> p11;
      CHECK(dx.ReadbackBgra(&p11) && CountDistinct(p11) > 200, "D3D11 reads the D3D12-rendered frame (grid + solids visible)");
      sr.Orbit(90, 20);
      sr.RenderFrame();
      std::vector<uint8_t> p12;
      dx.ReadbackBgra(&p12);
      CHECK(Hash(p12) != Hash(p11), "second frame differs after orbit (cross-API sync works)");
      sr.Resize(640, 360);
      CHECK(reopened && dx.Width() == 640 && dx.Height() == 360, "resize recreates the shared texture and notifies the presenter");
      sr.RenderFrame();
      std::vector<uint8_t> p13;
      CHECK(dx.ReadbackBgra(&p13) && CountDistinct(p13) > 100, "frame valid after shared-target resize");
      sr.DebugRemoveDevice();
      sr.RenderFrame();
      sr.RenderFrame();
      CHECK(sr.GetTelemetry().deviceRecreations == 1 && dx.Width() == 640, "device loss in shared mode recovers and re-notifies");
      std::vector<uint8_t> p14;
      bool rb14 = dx.ReadbackBgra(&p14);
      printf("  [debug] readback=%d size=%zu distinct=%zu\n", (int)rb14, p14.size(), p14.empty() ? 0 : CountDistinct(p14));
      CHECK(rb14 && CountDistinct(p14) > 100, "frame valid after shared-target device recovery");
    }
  }

  if (reportPath) {
    FILE* f = fopen(reportPath, "wb");
    if (f) {
      auto tt = r.GetTelemetry();
      fprintf(f, "{\"adapters\":%s,\"selected\":\"%s\",\"frames\":%llu,\"cpuFrameMs\":%.4f,\"gpuFrameMs\":%.4f,\"deviceRecreations\":%u,\"failures\":%d}\n", json.c_str(),
              tt.adapter.c_str(), (unsigned long long)tt.frames, tt.cpuFrameMs, tt.gpuFrameMs, tt.deviceRecreations, g_fail);
      fclose(f);
    }
  }
  printf("\n%s (%d failure(s))\n", g_fail ? "FAILED" : "ALL PASSED", g_fail);
  return g_fail ? 1 : 0;
}
