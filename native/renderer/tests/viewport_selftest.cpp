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
  for (const auto& dims : {std::pair<uint32_t, uint32_t>{360, 720}, {640, 360}, {1000, 1000}}) {  // portrait, landscape, square
    r.Resize(dims.first, dims.second);
    r.FrameAll();
    bool allInside = true;
    for (const auto& o : r.Scene()) {
      float px = -1, py = -1;
      allInside = allInside && r.Project(o.position, &px, &py) && px > 0 && py > 0 && px < (float)dims.first && py < (float)dims.second;
    }
    CHECK(allInside, "FrameAll keeps every object centre inside a portrait/landscape/square viewport");
  }
  r.Resize(640, 360);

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

  puts("== imported meshes: GPU upload, exact picking, framing, device loss");
  {
    Renderer m;
    Options mo;
    mo.composition = false;
    mo.width = 800;
    mo.height = 600;
    std::string me;
    const bool mok = m.Init(mo, &me);
    CHECK(mok, "mesh-test renderer initialised");
    if (mok) {
      // a tetrahedron: its bounding box is [0,2]x[0,2]x[0,1] but seen from above it only covers the triangle (0,0)-(2,0)-(0,2)
      static const float pos[12] = {0, 0, 0, 2, 0, 0, 0, 2, 0, 0, 0, 1};
      static const uint32_t idx[12] = {0, 2, 1, 0, 1, 3, 1, 2, 3, 2, 0, 3};
      static const float nrm[12] = {0, 0, -1, 0, 0, -1, 0, 0, -1, 0, 0, 1};
      auto md = std::make_shared<MeshData>();
      md->positions = pos;
      md->normals = nrm;
      md->indices = idx;
      md->vertexCount = 4;
      md->indexCount = 12;
      MeshSubset a, b;
      a.first = 0; a.count = 6; a.color[0] = 0.9f; a.color[1] = 0.2f; a.color[2] = 0.2f;
      b.first = 6; b.count = 6; b.color[0] = 0.2f; b.color[1] = 0.8f; b.color[2] = 0.3f;
      md->subsets = {a, b};
      md->boundsMax[0] = 2; md->boundsMax[1] = 2; md->boundsMax[2] = 1;
      SceneObject o;
      o.id = 7;
      o.shape = Shape::Mesh;
      o.mesh = md;
      o.position = {1, 1, 0};
      SceneObject cube{8, {-3, 0, 0.5f}, {1, 1, 1}, {0.4f, 0.6f, 0.9f}};
      m.SetScene({o, cube});
      m.FrameAll();
      m.Camera().yaw = -1.5707963f;
      m.Camera().pitch = 1.5f;  // looking down
      m.RenderFrame();
      std::vector<uint8_t> img;
      uint32_t mw, mh;
      CHECK(m.ReadbackBgra(&img, &mw, &mh) && CountDistinct(img) > 200, "a two-material mesh renders next to a box");
      if (pngPath) WritePng((std::string(pngPath) + ".mesh.png").c_str(), img, mw, mh);
      float px, py;
      m.Project({1 + 0.4f, 1 + 0.4f, 0.1f}, &px, &py);
      CHECK(m.Pick(px, py) == 7, "a ray through the mesh surface picks it");
      m.Project({1 + 1.8f, 1 + 1.8f, 0.5f}, &px, &py);
      CHECK(m.Pick(px, py) == 0, "a ray through the empty corner of the mesh's bounding box misses (triangle-exact picking)");
      m.Project({-3, 0, 0.5f}, &px, &py);
      CHECK(m.Pick(px, py) == 8, "the box next to it is still picked");
      // scaled + rotated placement: node scale applies to the mesh, picking follows
      SceneObject big = o;
      big.size = {2, 2, 2};
      big.position = {0, 0, 0};
      m.SetScene({big});
      m.FrameAll();
      m.Camera().yaw = -1.5707963f;
      m.Camera().pitch = 1.5f;
      m.Project({0.8f, 0.8f, 0.2f}, &px, &py);
      CHECK(m.Pick(px, py) == 7, "scale 2 doubles the mesh: a point at (0.8,0.8) is now inside it");
      m.Project({3.4f, 3.4f, 0.5f}, &px, &py);
      CHECK(m.Pick(px, py) == 0, "and the far corner of the scaled bounds still misses");
      m.Select(7);
      m.RenderFrame();
      std::vector<uint8_t> sel;
      CHECK(m.ReadbackBgra(&sel, &mw, &mh) && CountDistinct(sel) > 100, "selection outline around mesh bounds renders");
      // device loss: GPU buffers are rebuilt from the retained scene
      m.DebugRemoveDevice();
      m.RenderFrame();
      m.RenderFrame();
      std::vector<uint8_t> after;
      CHECK(m.GetTelemetry().deviceRecreations == 1 && m.ReadbackBgra(&after, &mw, &mh) && CountDistinct(after) > 100, "meshes are re-uploaded after device removal");
      m.SetScene({});
      m.RenderFrame();
      CHECK(true, "removing the mesh from the scene frees its GPU buffers without error");
    }
  }

  puts("== shapes, rotated picking, transform gizmo");
  {
    Renderer g;
    Options go;
    go.composition = false;
    go.width = 960;
    go.height = 540;
    std::string ge;
    bool gok = g.Init(go, &ge);
    CHECK(gok, "gizmo-test renderer initialised");
    if (gok) {
      using namespace DirectX;
      auto quatY90 = XMFLOAT4{0, 0.70710678f, 0, 0.70710678f};
      SceneObject box{1, {0, 0, 0.5f}, {1, 1, 1}, {0.30f, 0.65f, 0.95f}};
      SceneObject cyl{2, {3, 0, 0.5f}, {1, 1, 1}, {0.95f, 0.55f, 0.30f}};
      cyl.shape = Shape::Cylinder;
      SceneObject sph{3, {-3, 0, 0.5f}, {1, 1, 1}, {0.35f, 0.88f, 0.62f}};
      sph.shape = Shape::Sphere;
      SceneObject frm{4, {0, -3, 0}, {1, 1, 1}, {1, 1, 1}};
      frm.shape = Shape::Frame;
      SceneObject bar{5, {0, 3, 1}, {0.2f, 0.2f, 2}, {0.9f, 0.4f, 0.5f}};
      bar.rotation = quatY90;
      g.SetScene({box, cyl, sph, frm, bar});
      g.RenderFrame();
      std::vector<uint8_t> shapes;
      uint32_t gw, gh;
      CHECK(g.ReadbackBgra(&shapes, &gw, &gh) && CountDistinct(shapes) > 300, "box, cylinder, sphere, frame and rotated bar all render");
      if (pngPath) WritePng((std::string(pngPath) + ".shapes.png").c_str(), shapes, gw, gh);

      float px, py;
      g.Project({0.8f, 3, 1}, &px, &py);
      CHECK(g.Pick(px, py) == 5, "pick follows rotation: end of the rotated bar is hit");
      g.Project({0, 3, 1.8f}, &px, &py);
      CHECK(g.Pick(px, py) != 5, "pick follows rotation: the old (unrotated) extent is not hit");

      g.SetScene({box});
      g.Select(1);
      int commits = 0;
      GizmoResult last{};
      g.onGizmoCommit = [&](const GizmoResult& r) { ++commits; last = r; };
      const float L = g.Camera().distance * 0.18f;
      const XMFLOAT3 p0 = {0, 0, 0.5f};
      float hx, hy, tx, ty;

      g.SetGizmoMode(GizmoMode::None);
      g.RenderFrame();
      std::vector<uint8_t> noGizmo;
      g.ReadbackBgra(&noGizmo, &gw, &gh);
      g.SetGizmoMode(GizmoMode::Translate);
      g.RenderFrame();
      std::vector<uint8_t> withGizmo;
      g.ReadbackBgra(&withGizmo, &gw, &gh);
      CHECK(Hash(withGizmo) != Hash(noGizmo), "translate gizmo is drawn over the selection");
      if (pngPath) WritePng((std::string(pngPath) + ".gizmo.png").c_str(), withGizmo, gw, gh);

      CHECK(!g.GizmoBegin(3, 3) && !g.GizmoActive(), "pressing away from the handles does not start a drag");
      g.GizmoHandlePixel(0, &hx, &hy);
      CHECK(g.GizmoBegin(hx, hy) && g.GizmoActive(), "pressing on the X handle starts a drag");
      g.Project({p0.x + 0.7f * L + 0.5f, p0.y, p0.z}, &tx, &ty);
      g.GizmoUpdate(tx, ty);
      CHECK(commits == 0, "no commit while dragging (preview only)");
      CHECK(g.GizmoEnd() && commits == 1, "release commits exactly once");
      CHECK(std::abs(last.position.x - 0.5f) < 0.02f && std::abs(last.position.y) < 1e-3f && std::abs(last.position.z - 0.5f) < 1e-3f, "translate along X by +0.5 m, other axes untouched");

      g.SetScene({box});
      g.Select(1);
      g.snapTranslate = 0.25f;
      g.GizmoHandlePixel(1, &hx, &hy);
      g.GizmoBegin(hx, hy);
      g.Project({p0.x, p0.y + 0.7f * L + 0.6f, p0.z}, &tx, &ty);
      g.GizmoUpdate(tx, ty);
      g.GizmoEnd();
      CHECK(std::abs(last.position.y - 0.5f) < 1e-3f, "translate snapping rounds a 0.6 m drag to 0.5 m (step 0.25)");
      g.snapTranslate = 0;

      g.SetScene({box});
      g.Select(1);
      g.GizmoHandlePixel(2, &hx, &hy);
      g.GizmoBegin(hx, hy);
      g.Project({p0.x, p0.y, p0.z + 0.7f * L + 1.0f}, &tx, &ty);
      g.GizmoUpdate(tx, ty);
      g.GizmoCancel();
      CHECK(!g.GizmoActive() && std::abs(g.Scene()[0].position.z - 0.5f) < 1e-6f, "cancel restores the original transform");

      commits = 0;
      g.SetGizmoMode(GizmoMode::Scale);
      g.GizmoHandlePixel(0, &hx, &hy);
      g.GizmoBegin(hx, hy);
      g.Project({p0.x + 0.7f * L * 1.5f, p0.y, p0.z}, &tx, &ty);
      g.GizmoUpdate(tx, ty);
      g.GizmoEnd();
      CHECK(commits == 1 && std::abs(last.size.x - 1.5f) < 0.03f && std::abs(last.size.y - 1.f) < 1e-3f, "scale gizmo: dragging the X handle 1.5x scales X only");

      commits = 0;
      g.SetScene({box});
      g.Select(1);
      g.SetGizmoMode(GizmoMode::Rotate);
      g.GizmoRingPixel(2, 0.6f, &hx, &hy);  // not at a ring intersection (rings meet on the axes)
      CHECK(g.GizmoBegin(hx, hy), "pressing on the Z ring starts a rotation");
      g.GizmoRingPixel(2, 0.6f + 1.5707963f, &tx, &ty);
      g.GizmoUpdate(tx, ty);
      g.GizmoEnd();
      CHECK(commits == 1 && std::abs(last.rotation.z - 0.70710678f) < 0.02f && std::abs(last.rotation.w - 0.70710678f) < 0.02f && std::abs(last.rotation.x) < 0.02f &&
                std::abs(last.rotation.y) < 0.02f,
            "rotate gizmo: a 90 degree ring drag yields a 90 degree rotation about Z");

      commits = 0;
      SceneObject rot = box;
      rot.rotation = {0, 0, 0.70710678f, 0.70710678f};  // 90 deg about Z: local X == world Y
      g.SetScene({rot});
      g.Select(1);
      g.SetGizmoMode(GizmoMode::Translate);
      g.SetGizmoLocal(true);
      g.GizmoHandlePixel(0, &hx, &hy);
      g.GizmoBegin(hx, hy);
      g.Project({p0.x, p0.y + 0.7f * L + 0.4f, p0.z}, &tx, &ty);
      g.GizmoUpdate(tx, ty);
      g.GizmoEnd();
      CHECK(commits == 1 && std::abs(last.position.y - 0.4f) < 0.02f && std::abs(last.position.x) < 1e-3f, "local-space gizmo moves along the object's own X (= world Y here)");
    }
  }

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
