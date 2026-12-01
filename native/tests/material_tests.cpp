// Material graph + image tests: graph validation / compilation, image.import (content addressed, Windows imaging decode), graph assignment
// as an undoable command, project save / open with the picture inside, and a real GPU render of a textured box (offscreen).
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "../bridge/ImageDecode.h"
#include "../bridge/SceneBuild.h"
#include "../core/DocumentService.h"
#include "../core/Material.h"
#include "../persistence/Project.h"
#include "../renderer/d3d12/Renderer.h"

namespace fs = std::filesystem;
using namespace anishape;
using core::Json;

static int checks = 0, failures = 0;
#define CHECK(cond, msg) do { ++checks; if (cond) printf("  PASS  %s\n", msg); else { ++failures; printf("  FAIL  %s   (line %d)\n", msg, __LINE__); } } while (0)

static Json J(const std::string& t) { std::string e; Json j = Json::Parse(t, &e); if (!e.empty()) printf("fixture JSON error: %s\n", e.c_str()); return j; }
static bool Compile(const std::string& graph, core::SurfaceMaterial* m, std::string* why, bool imagesExist = true) {
  core::MaterialDiag d;
  const bool ok = core::CompileMaterialGraph(J(graph), [&](const std::string&) { return imagesExist; }, m, &d);
  if (why) *why = d.message + " [" + d.entity + "]";
  return ok;
}

// ---- a tiny PNG writer (stored deflate blocks) so the test needs no image files
static uint32_t Crc(const uint8_t* d, size_t n) {
  static uint32_t t[256];
  if (!t[1]) for (uint32_t i = 0; i < 256; ++i) { uint32_t v = i; for (int k = 0; k < 8; ++k) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1; t[i] = v; }
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i = 0; i < n; ++i) c = t[(c ^ d[i]) & 0xFF] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}
static void Be32(std::vector<uint8_t>& o, uint32_t v) { for (int s = 24; s >= 0; s -= 8) o.push_back((v >> s) & 0xFF); }
static void Chunk(std::vector<uint8_t>& o, const char* type, const std::vector<uint8_t>& data) {
  Be32(o, (uint32_t)data.size());
  std::vector<uint8_t> td(type, type + 4);
  td.insert(td.end(), data.begin(), data.end());
  o.insert(o.end(), td.begin(), td.end());
  Be32(o, Crc(td.data(), td.size()));
}
static std::vector<uint8_t> Png(uint32_t w, uint32_t h, const std::vector<uint8_t>& rgba) {
  std::vector<uint8_t> raw;
  for (uint32_t y = 0; y < h; ++y) { raw.push_back(0); raw.insert(raw.end(), rgba.begin() + (size_t)y * w * 4, rgba.begin() + (size_t)(y + 1) * w * 4); }
  std::vector<uint8_t> z = {0x78, 0x01};
  for (size_t at = 0; at < raw.size() || raw.empty();) {
    const size_t n = std::min<size_t>(65535, raw.size() - at);
    const bool last = at + n >= raw.size();
    z.push_back(last ? 1 : 0);
    z.push_back((uint8_t)(n & 255)); z.push_back((uint8_t)(n >> 8)); z.push_back((uint8_t)(~n & 255)); z.push_back((uint8_t)((~n >> 8) & 255));
    z.insert(z.end(), raw.begin() + (std::ptrdiff_t)at, raw.begin() + (std::ptrdiff_t)(at + n));
    at += n;
    if (last) break;
  }
  uint32_t a = 1, b = 0;
  for (uint8_t c : raw) { a = (a + c) % 65521; b = (b + a) % 65521; }
  Be32(z, (b << 16) | a);
  std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  std::vector<uint8_t> ihdr;
  Be32(ihdr, w); Be32(ihdr, h);
  ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});
  Chunk(png, "IHDR", ihdr);
  Chunk(png, "IDAT", z);
  Chunk(png, "IEND", {});
  return png;
}
/// 8x8 picture: red | green on top, blue | white below (4x4 pixel quadrants)
static std::vector<uint8_t> Quadrants() {
  std::vector<uint8_t> px;
  for (int y = 0; y < 8; ++y)
    for (int x = 0; x < 8; ++x) {
      const bool right = x >= 4, bottom = y >= 4;
      const uint8_t c[4] = {(uint8_t)(!right && !bottom ? 255 : bottom && right ? 255 : 0), (uint8_t)(right && !bottom ? 255 : bottom && right ? 255 : 0), (uint8_t)(!right && bottom ? 255 : bottom && right ? 255 : 0), 255};
      px.insert(px.end(), c, c + 4);
    }
  return px;
}
static void WriteFile(const fs::path& p, const std::vector<uint8_t>& b) { fs::create_directories(p.parent_path()); std::ofstream f(p, std::ios::binary); f.write((const char*)b.data(), (std::streamsize)b.size()); }
static std::string U8(const fs::path& p) { auto u = p.u8string(); return std::string(u.begin(), u.end()); }
static core::Response Run(core::DocumentService& s, const char* type, Json payload) {
  core::Request r;
  r.requestId = "t";
  r.type = type;
  r.payload = std::move(payload);
  r.expectedRevision = (int64_t)s.Revision();
  return s.Execute(r);
}

int main() {
  const fs::path dir = fs::temp_directory_path() / ("anishape-material-tests-" + std::to_string(GetCurrentProcessId()));
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);

  printf("== graph validation and compilation\n");
  {
    core::SurfaceMaterial m;
    std::string why;
    CHECK(Compile(R"({"nodes":[{"id":"c","type":"color","rgb":[0.9,0.2,0.1]},{"id":"o","type":"output","baseColor":"c","roughness":0.3,"metallic":0.7}]})", &m, &why) &&
          m.a.tint[0] > 0.89f && m.a.image.empty() && !m.hasB && std::fabs(m.roughness - 0.3f) < 1e-6f && std::fabs(m.metallic - 0.7f) < 1e-6f, "a colour straight into the output");
    CHECK(Compile(R"({"nodes":[{"id":"i","type":"image","image":"abc","tiling":[2,3]},{"id":"o","type":"output","baseColor":"i"}]})", &m, &why) && m.a.image == "abc" && m.a.tiling[0] == 2.f && m.a.tiling[1] == 3.f, "an image with tiling");
    CHECK(Compile(R"({"nodes":[{"id":"i","type":"image","image":"abc"},{"id":"c","type":"color","rgb":[1,0.5,0.5]},{"id":"m","type":"multiply","a":"c","b":"i"},{"id":"o","type":"output","baseColor":"m"}]})", &m, &why) &&
          m.a.image == "abc" && std::fabs(m.a.tint[1] - 0.5f) < 1e-6f, "colour x image becomes a tinted image");
    CHECK(Compile(R"({"nodes":[{"id":"i","type":"image","image":"a"},{"id":"j","type":"image","image":"b"},{"id":"v","type":"value","v":0.25},{"id":"x","type":"mix","a":"i","b":"j","factor":"v"},{"id":"o","type":"output","baseColor":"x"}]})", &m, &why) &&
          m.hasB && !m.multiply && m.a.image == "a" && m.b.image == "b" && std::fabs(m.mix - 0.25f) < 1e-6f, "mix of two images with a Value factor");
    CHECK(Compile(R"({"nodes":[{"id":"i","type":"image","image":"a"},{"id":"j","type":"image","image":"b"},{"id":"x","type":"multiply","a":"i","b":"j"},{"id":"o","type":"output","baseColor":"x"}]})", &m, &why) && m.hasB && m.multiply, "two images multiplied");
    CHECK(!Compile(R"({"nodes":[{"id":"c","type":"color","rgb":[1,1,1]}]})", &m, &why) && why.find("no Output") != std::string::npos, "a graph without an Output is refused");
    CHECK(!Compile(R"({"nodes":[{"id":"o","type":"output","baseColor":"zzz"}]})", &m, &why) && why.find("unknown node 'zzz'") != std::string::npos, "an edge to a missing node names it");
    CHECK(!Compile(R"({"nodes":[{"id":"i","type":"image","image":"a"},{"id":"o","type":"output","baseColor":"i","roughness":"i"}]})", &m, &why) && why.find("Value node") != std::string::npos, "an image cannot drive roughness (said plainly, not faked)");
    CHECK(!Compile(R"({"nodes":[{"id":"a","type":"color","rgb":[1,0,0]},{"id":"b","type":"color","rgb":[0,1,0]},{"id":"x","type":"mix","a":"a","b":"b"},{"id":"y","type":"mix","a":"x","b":"b"},{"id":"o","type":"output","baseColor":"y"}]})", &m, &why) && why.find("mix node cannot be used as a colour source") != std::string::npos, "a mix inside a mix is refused with the node named");
    CHECK(!Compile(R"({"nodes":[{"id":"i","type":"image","image":"a"},{"id":"o","type":"output","baseColor":"i"}]})", &m, &why, false) && why.find("not in this project") != std::string::npos, "an image that is not in the project is refused");
    CHECK(!Compile(R"({"nodes":[{"id":"i","type":"image","image":"a","tiling":[0,1]},{"id":"o","type":"output","baseColor":"i"}]})", &m, &why), "zero tiling is refused");
    CHECK(!Compile(R"({"nodes":[{"id":"m","type":"multiply","a":"m","b":"m"},{"id":"o","type":"output","baseColor":"m"}]})", &m, &why) && why.find("nested too deeply") != std::string::npos, "a cycle is refused");
    CHECK(!Compile(R"({"nodes":[{"id":"o","type":"output","baseColor":"o"},{"id":"o","type":"output"}]})", &m, &why), "duplicate ids are refused");
  }

  printf("== image.import and material commands\n");
  const fs::path png = dir / "quad.png";
  WriteFile(png, Png(8, 8, Quadrants()));
  core::DocumentService s;
  s.imageProbe = [](const std::vector<uint8_t>& b, uint32_t* w, uint32_t* h, std::string* e) { return bridge::ProbeImage(b, w, h, e); };
  std::string imageId, boxId;
  {
    auto box = Run(s, "scene.node.create", Json::MakeObject().Set("kind", "box").Set("name", "Cube").Set("translation", Json(Json::Array{0.0, 0.0, 0.5})));
    CHECK(box.ok, "a box to paint");
    boxId = box.ok ? box.result["id"].AsString() : "";
    auto im = Run(s, "image.import", Json::MakeObject().Set("path", U8(png)));
    CHECK(im.ok && im.result["width"].AsNumber() == 8 && im.result["height"].AsNumber() == 8 && im.result["id"].AsString().size() == 64, "image.import decodes the PNG and returns its content id and size");
    imageId = im.ok ? im.result["id"].AsString() : "";
    const uint64_t rev = s.Revision();
    auto im2 = Run(s, "image.import", Json::MakeObject().Set("path", U8(png)));
    CHECK(im2.ok && im2.result["id"].AsString() == imageId && s.Snapshot()->images.size() == 1 && s.Revision() == rev, "importing the same picture again is one asset and no history entry");
    WriteFile(dir / "junk.png", {1, 2, 3, 4, 5});
    CHECK(!Run(s, "image.import", Json::MakeObject().Set("path", U8(dir / "junk.png"))).ok, "garbage is refused");
    CHECK(!Run(s, "image.import", Json::MakeObject().Set("path", U8(dir / "nope.png"))).ok, "a missing file is refused");

    const std::string g = R"({"nodes":[{"id":"i","type":"image","image":")" + imageId + R"(","tiling":[1,1],"x":10,"y":10},{"id":"o","type":"output","baseColor":"i","roughness":0.6,"metallic":0}]})";
    auto mat = Run(s, "scene.node.material", Json::MakeObject().Set("id", boxId).Set("graph", J(g)));
    CHECK(mat.ok && !s.Snapshot()->nodes[0].material.empty() && s.UndoDepth() == 2, "a graph is assigned as one undoable step");
    CHECK(Run(s, "history.undo", Json::MakeObject()).ok && s.Snapshot()->nodes[0].material.empty() && Run(s, "history.redo", Json::MakeObject()).ok && !s.Snapshot()->nodes[0].material.empty(), "undo and redo restore the graph");
    auto bad = Run(s, "scene.node.material", Json::MakeObject().Set("id", boxId).Set("graph", J(R"({"nodes":[{"id":"i","type":"image","image":"deadbeef"},{"id":"o","type":"output","baseColor":"i"}]})")));
    CHECK(!bad.ok && bad.errorMessage.find("not in this project") != std::string::npos, "a graph naming an unknown image is rejected");
    auto bad2 = Run(s, "scene.node.material", Json::MakeObject().Set("id", boxId).Set("graph", J(R"({"nodes":[{"id":"o","type":"output"}]})")));
    CHECK(!bad2.ok, "an Output with nothing connected is rejected");
  }

  printf("== project save / open carries the picture\n");
  {
    const fs::path proj = dir / "tex.anishape";
    std::string e;
    CHECK(persist::SaveProject(proj, *s.Snapshot(), &e), "project with a textured node saves");
    core::Document back;
    CHECK(persist::OpenProject(proj, &back, &e) && back.images.count(imageId) == 1 && back.nodes[0].material == s.Snapshot()->nodes[0].material, "reopened: same graph and the image bytes are inside");
    CHECK(back.images.count(imageId) && back.images.at(imageId)->bytes == s.Snapshot()->images.at(imageId)->bytes, "image bytes are identical");
    auto px = bridge::DecodeImage(back.images.at(imageId)->bytes);
    CHECK(px && px->width == 8 && px->rgba[0] == 255 && px->rgba[1] == 0, "the stored picture decodes to the original pixels (top-left red)");
  }

  printf("== GPU: the textured box really shows the picture\n");
  {
    bridge::SetImageDecoder([](const core::ImageAsset& a) -> std::shared_ptr<const render::ImageData> { return bridge::DecodeImage(a.bytes); });
    render::Renderer rd;
    render::Options o;
    o.composition = false;
    o.width = 480;
    o.height = 360;
    std::string err;
    if (!rd.Init(o, &err)) { printf("  SKIP  no D3D12 device: %s\n", err.c_str()); }
    else {
      auto classify = [&](const core::Document& doc, int* counts) {
        rd.SetScene(bridge::BuildScene(doc));
        rd.FrameAll();
        rd.Camera().pitch = 1.5f;  // looking down onto the top face
        rd.Camera().yaw = 0.f;
        rd.RenderFrame();
        std::vector<uint8_t> px;
        uint32_t w = 0, h = 0;
        rd.ReadbackBgra(&px, &w, &h);
        for (int k = 0; k < 4; ++k) counts[k] = 0;
        for (size_t i = 0; i + 3 < px.size(); i += 4) {
          const int b = px[i], g = px[i + 1], r = px[i + 2];
          if (r > 150 && g < 90 && b < 90) ++counts[0];                       // red
          else if (g > 150 && r < 90 && b < 90) ++counts[1];                  // green
          else if (b > 150 && r < 90 && g < 90) ++counts[2];                  // blue
          else if (r > 200 && g > 200 && b > 200) ++counts[3];                // white
        }
      };
      int withTex[4], plain[4];
      classify(*s.Snapshot(), withTex);
      printf("        red %d green %d blue %d white %d\n", withTex[0], withTex[1], withTex[2], withTex[3]);
      CHECK(withTex[0] > 300 && withTex[1] > 300 && withTex[2] > 300, "all of the picture's quadrant colours appear on the box (triplanar projection works)");
      core::DocumentService s2;
      Run(s2, "scene.node.create", Json::MakeObject().Set("kind", "box").Set("color", Json(Json::Array{0.4, 0.5, 0.6})).Set("translation", Json(Json::Array{0.0, 0.0, 0.5})));
      classify(*s2.Snapshot(), plain);
      CHECK(plain[0] < 20 && plain[1] < 20 && plain[2] < 20, "the same box without the graph shows none of them");
    }
  }

  fs::remove_all(dir, ec);
  printf("\n%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
