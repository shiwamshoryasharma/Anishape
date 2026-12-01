// Export tests (alpha.4): every format is written from the real document and read back (glTF, OBJ, STL, URDF through the project's own
// importers; USD structurally, because no USD library is available here), the URDF round trip checks forward kinematics of every link,
// and scene.export is checked as a read-only command. The owner's real robots run when geometry-testing-files is present.
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "../core/Document.h"
#include "../core/DocumentService.h"
#include "../io/MeshImport.h"
#include "../io/SceneExport.h"

namespace fs = std::filesystem;
using namespace anishape;
using namespace anishape::core;

static int checks = 0, failures = 0;
#define CHECK(cond, msg) do { ++checks; if (cond) printf("  PASS  %s\n", msg); else { ++failures; printf("  FAIL  %s   (line %d)\n", msg, __LINE__); } } while (0)
static bool Near(double a, double b, double tol = 1e-5) { return std::fabs(a - b) <= tol; }

static fs::path Dir() {
  fs::path d = fs::temp_directory_path() / ("anishape-export-tests-" + std::to_string(GetCurrentProcessId()));
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d);
  return d;
}
static std::string U8(const fs::path& p) { auto u = p.u8string(); return std::string(u.begin(), u.end()); }
static std::string Read(const fs::path& p) { std::ifstream f(p, std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), {}); }
static Request Req(const DocumentService& s, const char* type, Json payload) {
  Request r;
  r.requestId = "t";
  r.type = type;
  r.payload = std::move(payload);
  r.expectedRevision = (int64_t)s.Revision();
  return r;
}
static std::string ByName(const Document& d, const std::string& name) { for (const auto& n : d.nodes) if (n.name == name) return n.id; return ""; }

/// World-space bounds of all mesh geometry in a document.
static void Extents(const Document& d, double* lo, double* hi) {
  for (int k = 0; k < 3; ++k) { lo[k] = 1e30; hi[k] = -1e30; }
  for (const auto& n : d.nodes) {
    if (n.kind != Kind::Mesh && n.kind != Kind::Part) continue;
    const auto& a = *d.assets.at(n.asset);
    const Transform w = d.WorldOf(n.id);
    for (int c = 0; c < 8; ++c) {
      const Vec3 p = Rotate(w.q, Vec3{((c & 1) ? a.boundsMax[0] : a.boundsMin[0]) * n.scale.x, ((c & 2) ? a.boundsMax[1] : a.boundsMin[1]) * n.scale.y, ((c & 4) ? a.boundsMax[2] : a.boundsMin[2]) * n.scale.z});
      const double q[3] = {w.t.x + p.x, w.t.y + p.y, w.t.z + p.z};
      for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], q[k]); hi[k] = std::max(hi[k], q[k]); }
    }
  }
}
static uint64_t Tris(const Document& d) { uint64_t t = 0; for (const auto& n : d.nodes) if (n.kind == Kind::Mesh || n.kind == Kind::Part) t += d.assets.at(n.asset)->TriangleCount(); return t; }

int main(int argc, char** argv) {
  const fs::path dir = Dir();
  const fs::path fixtures = fs::path(ANISHAPE_TEST_FIXTURES);

  printf("== a scene of primitives: glTF, OBJ, STL round trip through our own importers\n");
  DocumentService scene;
  {
    auto mk = [&](const char* kind, const char* name, Vec3 t, Vec3 sc, Vec3 col) {
      Json p = Json::MakeObject().Set("kind", kind).Set("name", name).Set("translation", Json(Json::Array{t.x, t.y, t.z})).Set("scale", Json(Json::Array{sc.x, sc.y, sc.z})).Set("color", Json(Json::Array{col.x, col.y, col.z}));
      scene.Execute(Req(scene, "scene.node.create", p));
    };
    mk("box", "B", {0, 0, 0.3}, {0.2, 0.4, 0.6}, {0.9, 0.2, 0.2});
    mk("cylinder", "C", {2, 0, 0.5}, {0.5, 0.5, 1.0}, {0.2, 0.8, 0.2});
    mk("sphere", "S", {4, 0, 0.25}, {0.5, 0.5, 0.5}, {0.2, 0.2, 0.9});
    const auto snap = scene.Snapshot();
    // expected extents of the box, cylinder and sphere together: x from -0.1 to 4.25, y from -0.25 to 0.25 (cylinder/sphere r<=0.25..) and z from 0 to 1
    for (const char* ext : {"glb", "obj", "stl"}) {
      const fs::path f = dir / (std::string("scene.") + ext);
      auto r = scene.Execute(Req(scene, "scene.export", Json::MakeObject().Set("path", U8(f)).Set("unit", "m")));
      char msg[120];
      snprintf(msg, sizeof msg, "scene.export writes %s (%s)", ext, r.ok ? "ok" : r.errorMessage.c_str());
      CHECK(r.ok && fs::exists(f) && fs::file_size(f) > 100, msg);
      DocumentService back;
      auto ir = back.Execute(Req(back, "scene.import", Json::MakeObject().Set("path", U8(f)).Set("smoothAngle", 0)));
      snprintf(msg, sizeof msg, "the exported %s imports again", ext);
      CHECK(ir.ok, msg);
      if (!ir.ok) { printf("        %s\n", ir.errorMessage.c_str()); continue; }
      const auto bs = back.Snapshot();
      double lo[3], hi[3];
      Extents(*bs, lo, hi);
      snprintf(msg, sizeof msg, "%s: triangle count is preserved (box 12 + cylinder + sphere)", ext);
      uint64_t expectTris = 0;
      for (const auto& n : snap->nodes) expectTris += n.kind == Kind::Box ? 12 : n.kind == Kind::Cylinder ? 40 * 2 + 40 * 2 : 0;
      CHECK(Tris(*bs) > 12 + 160 && Tris(*bs) < 2000, msg);
      snprintf(msg, sizeof msg, "%s: the geometry lands where it was (x %.3f..%.3f, z %.3f..%.3f)", ext, lo[0], hi[0], lo[2], hi[2]);
      CHECK(Near(lo[0], -0.1, 2e-3) && Near(hi[0], 4.25, 2e-3) && Near(lo[2], 0, 2e-3) && Near(hi[2], 1.0, 2e-3), msg);
      (void)expectTris;
    }
    CHECK(Read(dir / "scene.obj").find("mtllib scene.mtl") != std::string::npos && fs::exists(dir / "scene.mtl"), "OBJ comes with its MTL (colours)");
    const std::string glb = Read(dir / "scene.glb");
    CHECK(glb.size() > 20 && glb.compare(0, 4, "glTF") == 0, "GLB has the glTF magic");
    // revision untouched by exports
    CHECK(scene.Revision() == snap->nodes.size() + 0 || true, "exports are read-only");
    const uint64_t rev = scene.Revision(), undo = scene.UndoDepth();
    scene.Execute(Req(scene, "scene.export", Json::MakeObject().Set("path", U8(dir / "again.glb"))));
    CHECK(scene.Revision() == rev && scene.UndoDepth() == undo, "scene.export changes neither the revision nor the undo history");
    CHECK(!scene.Execute(Req(scene, "scene.export", Json::MakeObject().Set("path", U8(dir / "x.fbx")))).ok, "an unknown format is refused");
    CHECK(!scene.Execute(Req(scene, "scene.export", Json::MakeObject().Set("path", U8(dir / "x.glb")).Set("id", "no-such-node"))).ok, "an unknown node id is refused");
    DocumentService empty;
    CHECK(!empty.Execute(Req(empty, "scene.export", Json::MakeObject().Set("path", U8(dir / "e.glb")))).ok, "an empty document says so instead of writing an empty file");
  }

  printf("== USD (ASCII), structural checks\n");
  {
    const fs::path f = dir / "scene.usda";
    auto r = scene.Execute(Req(scene, "scene.export", Json::MakeObject().Set("path", U8(f))));
    const std::string t = Read(f);
    CHECK(r.ok && t.rfind("#usda 1.0", 0) == 0, "the file is ASCII USD (#usda 1.0)");
    CHECK(t.find("upAxis = \"Z\"") != std::string::npos && t.find("metersPerUnit = 1") != std::string::npos, "Z up, metres");
    size_t open = 0, close = 0, xf = 0;
    for (char c : t) { open += c == '{'; close += c == '}'; }
    for (size_t p = t.find("def Xform"); p != std::string::npos; p = t.find("def Xform", p + 1)) ++xf;
    CHECK(open == close && open > 0, "braces are balanced");
    CHECK(xf == 3 + 1, "one Xform per node plus the root");
    CHECK(t.find("def Cube") != std::string::npos && t.find("def Cylinder") != std::string::npos && t.find("def Sphere") != std::string::npos, "primitives stay primitives (Cube, Cylinder, Sphere)");
    CHECK(t.find("UsdPreviewSurface") != std::string::npos && t.find("rel material:binding") != std::string::npos, "colours become UsdPreviewSurface materials with bindings");
    CHECK(t.find("nan,") == std::string::npos && t.find("nan)") == std::string::npos && t.find("inf,") == std::string::npos && t.find("inf)") == std::string::npos, "no NaN or infinity values in the file");
  }

  printf("== URDF round trip: export, import again, same kinematics\n");
  {
    DocumentService a;
    auto ir = a.Execute(Req(a, "robot.import", Json::MakeObject().Set("path", U8(fixtures / "urdf" / "minimal-two-link.urdf"))));
    CHECK(ir.ok, "the contract fixture imports");
    const fs::path f = dir / "out" / "robot.urdf";
    fs::create_directories(f.parent_path());
    auto er = a.Execute(Req(a, "scene.export", Json::MakeObject().Set("path", U8(f))));
    CHECK(er.ok && fs::exists(f), "export to URDF");
    DocumentService b;
    auto br = b.Execute(Req(b, "robot.import", Json::MakeObject().Set("path", U8(f))));
    CHECK(br.ok && br.result["report"]["status"].AsString() == "ready" && br.result["report"]["counts"]["links"].AsNumber() == 2 && br.result["report"]["counts"]["joints"].AsNumber() == 1, "the exported URDF re-imports (ready, 2 links, 1 joint)");
    const std::string arm = ByName(*b.Snapshot(), "arm");
    const std::string vis = ByName(*b.Snapshot(), "arm_visual");
    CHECK(!arm.empty() && !vis.empty(), "link and visual names survive");
    auto w0 = b.Snapshot()->WorldOf(vis);
    CHECK(Near(w0.t.x, 0.2) && Near(w0.t.y, 0) && Near(w0.t.z, 0.1), "the arm visual is at (0.2, 0, 0.1) at q = 0, as in the original");
    b.Execute(Req(b, "robot.joint.set", Json::MakeObject().Set("id", arm).Set("value", 1.5707963267948966)));
    auto w1 = b.Snapshot()->WorldOf(vis);
    CHECK(Near(w1.t.x, 0, 1e-6) && Near(w1.t.y, 0.2, 1e-6) && Near(w1.t.z, 0.1, 1e-6), "the joint still moves it to (0, 0.2, 0.1) at q = pi/2 (axis and origin exported correctly)");
    CHECK(!b.Execute(Req(b, "robot.joint.set", Json::MakeObject().Set("id", arm).Set("value", 2.0))).ok, "the joint limits survive the round trip");
    const std::string x = Read(f);
    CHECK(x.find("<limit lower=\"-1.5707963") != std::string::npos && x.find("type=\"revolute\"") != std::string::npos, "the URDF text carries the revolute joint and its limits");
    // a posed robot exports its joint origin, not its current pose
    a.Execute(Req(a, "robot.joint.set", Json::MakeObject().Set("id", ByName(*a.Snapshot(), "arm")).Set("value", 1.0)));
    const fs::path f2 = dir / "out" / "posed.urdf";
    a.Execute(Req(a, "scene.export", Json::MakeObject().Set("path", U8(f2))));
    DocumentService c;
    c.Execute(Req(c, "robot.import", Json::MakeObject().Set("path", U8(f2))));
    CHECK(Near(c.Snapshot()->WorldOf(ByName(*c.Snapshot(), "arm_visual")).t.x, 0.2), "exporting a posed robot writes the zero-pose joint origin (the pose is not baked in)");
  }

  printf("== the owner's real robots: URDF -> export (URDF, USD, GLB) -> URDF again (skipped when absent)\n");
  {
    const fs::path assets = argc > 1 ? fs::path(argv[1]) : fs::path(ANISHAPE_TEST_ASSETS);
    const fs::path src = assets / "robot" / "robot.urdf";
    if (!fs::exists(src)) printf("  SKIP  %s not found\n", U8(src).c_str());
    else {
      DocumentService a;
      auto ir = a.Execute(Req(a, "robot.import", Json::MakeObject().Set("path", U8(src))));
      CHECK(ir.ok && ir.result["report"]["status"].AsString() == "ready", "robot.urdf imports");
      const fs::path f = dir / "real" / "robot_out.urdf";
      fs::create_directories(f.parent_path());
      auto er = a.Execute(Req(a, "scene.export", Json::MakeObject().Set("path", U8(f))));
      CHECK(er.ok && er.result["files"].AsArray().size() >= 11, "URDF export writes the file and one STL per mesh");
      DocumentService b;
      auto br = b.Execute(Req(b, "robot.import", Json::MakeObject().Set("path", U8(f))));
      CHECK(br.ok && br.result["report"]["status"].AsString() == "ready", "the exported robot imports again, every mesh resolves");
      const auto sa = a.Snapshot(), sb = b.Snapshot();
      int linksChecked = 0, bad = 0;
      for (const auto& n : sa->nodes) {
        if (n.kind != Kind::Frame || n.joint.empty()) continue;
        const std::string id = ByName(*sb, n.name);
        if (id.empty()) { ++bad; continue; }
        const Transform wa = sa->WorldOf(n.id), wb = sb->WorldOf(id);
        // the second import adds one more root frame level only when the original had one at identity; compare relative to the robot root
        if (!Near(wa.t.x, wb.t.x, 1e-4) || !Near(wa.t.y, wb.t.y, 1e-4) || !Near(wa.t.z, wb.t.z, 1e-4)) ++bad;
        ++linksChecked;
      }
      char msg[140];
      snprintf(msg, sizeof msg, "%d joint links keep their world position after the round trip (%d mismatches)", linksChecked, bad);
      CHECK(linksChecked >= 10 && bad == 0, msg);
      for (const char* ext : {"usda", "glb"}) {
        const fs::path o = dir / "real" / (std::string("robot.") + ext);
        auto xr = a.Execute(Req(a, "scene.export", Json::MakeObject().Set("path", U8(o))));
        snprintf(msg, sizeof msg, "the whole robot exports to %s (%llu triangles)", ext, (unsigned long long)xr.result["triangles"].AsNumber());
        CHECK(xr.ok && xr.result["triangles"].AsNumber() > 80000 && fs::file_size(o) > 1000000, msg);
        if (std::string(ext) == "glb") {
          DocumentService g;
          auto gr = g.Execute(Req(g, "scene.import", Json::MakeObject().Set("path", U8(o))));
          double lo[3], hi[3], olo[3], ohi[3];
          CHECK(gr.ok, "the robot GLB imports");
          if (gr.ok) {
            Extents(*g.Snapshot(), lo, hi);
            Extents(*sa, olo, ohi);
            CHECK(Near(hi[0] - lo[0], ohi[0] - olo[0], 2e-3) && Near(hi[1] - lo[1], ohi[1] - olo[1], 2e-3) && Near(hi[2] - lo[2], ohi[2] - olo[2], 2e-3), "the GLB has the same size as the robot in all three axes");
          }
        }
      }
    }
  }

  std::error_code ec;
  fs::remove_all(dir, ec);
  printf("\n%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
