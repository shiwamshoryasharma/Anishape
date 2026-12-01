// USD import tests: hand-written stages in the style Isaac Sim / Omniverse produce (UsdPhysics joints, references, sublayers,
// variants, upAxis / metersPerUnit, xformOp stacks, material bindings), refusal of binary crate files, the Anishape export read back
// through the importer, and (when present) the owner's real USD from geometry-testing-files.
#define _USE_MATH_DEFINES
#include <windows.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "../core/Document.h"
#include "../core/DocumentService.h"
#include "../io/UsdImport.h"

namespace fs = std::filesystem;
using namespace anishape;
using namespace anishape::core;

static int checks = 0, failures = 0;
#define CHECK(cond, msg) do { ++checks; if (cond) printf("  PASS  %s\n", msg); else { ++failures; printf("  FAIL  %s   (line %d)\n", msg, __LINE__); } } while (0)
static bool Near(double a, double b, double tol = 1e-6) { return std::fabs(a - b) <= tol; }
static std::string U8(const fs::path& p) { auto u = p.u8string(); return std::string(u.begin(), u.end()); }

static fs::path Dir() {
  fs::path d = fs::temp_directory_path() / ("anishape-usd-tests-" + std::to_string(GetCurrentProcessId()));
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d);
  return d;
}
static void Write(const fs::path& p, const std::string& t) { fs::create_directories(p.parent_path()); std::ofstream f(p, std::ios::binary); f << t; }
static Request Req(const DocumentService& s, const char* type, Json payload) {
  Request r;
  r.requestId = "t";
  r.type = type;
  r.payload = std::move(payload);
  r.expectedRevision = (int64_t)s.Revision();
  return r;
}
static const io::UrdfNode* Find(const io::StagedRobot& r, const char* name) { for (const auto& n : r.nodes) if (n.name == name) return &n; return nullptr; }
static bool HasDiag(const io::StagedRobot& r, const char* code) { for (const auto& d : r.diags) if (d.code == code) return true; return false; }

// a tetrahedron-ish pyramid: 4 triangles + quad base given as a quad (fan triangulation)
static const char* kPyramid =
    "def Mesh \"pyr\" {\n"
    "  int[] faceVertexCounts = [3, 3, 3, 3, 4]\n"
    "  int[] faceVertexIndices = [0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0, 4, 3, 2, 1, 0]\n"
    "  point3f[] points = [(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0), (0.5, 0.5, 1)]\n"
    "}\n";

int main(int argc, char** argv) {
  const fs::path dir = Dir();

  printf("== basic stage: upAxis, metersPerUnit, xformOps, primitives, mesh, material\n");
  {
    const std::string usd =
        "#usda 1.0\n(\n  upAxis = \"Y\"\n  metersPerUnit = 0.01\n  defaultPrim = \"World\"\n)\n"
        "def Xform \"World\" {\n"
        "  def Xform \"grp\" {\n"
        "    double3 xformOp:translate = (100, 0, 0)\n"
        "    float3 xformOp:rotateXYZ = (0, 90, 0)\n"
        "    uniform token[] xformOpOrder = [\"xformOp:translate\", \"xformOp:rotateXYZ\"]\n"
        "    def Cube \"box\" ( prepend apiSchemas = [\"MaterialBindingAPI\"] ) {\n"
        "      double size = 2\n"
        "      double3 xformOp:scale = (50, 10, 20)\n"
        "      uniform token[] xformOpOrder = [\"xformOp:scale\"]\n"
        "      rel material:binding = </World/Looks/red>\n"
        "    }\n"
        "    def Cylinder \"cyl\" { double radius = 5\n double height = 40\n uniform token axis = \"X\" }\n"
        "    def Sphere \"ball\" { double radius = 10 }\n"
        "    def Mesh \"pyr\" {\n"
        "      int[] faceVertexCounts = [3, 3, 3, 3, 4]\n"
        "      int[] faceVertexIndices = [0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0, 4, 3, 2, 1, 0]\n"
        "      point3f[] points = [(0, 0, 0), (100, 0, 0), (100, 100, 0), (0, 100, 0), (50, 50, 100)]\n"
        "      color3f[] primvars:displayColor = [(0.1, 0.8, 0.2)]\n"
        "    }\n"
        "    def Mesh \"hidden\" { token visibility = \"invisible\"\n int[] faceVertexCounts = [3]\n int[] faceVertexIndices = [0,1,2]\n point3f[] points = [(0,0,0),(1,0,0),(0,1,0)] }\n"
        "  }\n"
        "  def Scope \"Looks\" {\n"
        "    def Material \"red\" {\n"
        "      token outputs:surface.connect = </World/Looks/red/pbr.outputs:surface>\n"
        "      def Shader \"pbr\" {\n"
        "        uniform token info:id = \"UsdPreviewSurface\"\n"
        "        color3f inputs:diffuseColor = (0.9, 0.1, 0.2)\n"
        "        float inputs:roughness = 0.3\n float inputs:metallic = 0.7\n"
        "        token outputs:surface\n"
        "      }\n"
        "    }\n"
        "  }\n"
        "}\n";
    Write(dir / "basic.usda", usd);
    io::StagedRobot r;
    io::UsdOptions opt;
    const bool ok = io::ParseUsdText(usd, dir / "basic.usda", opt, &r);
    CHECK(ok && r.status == "ready" && r.nodes.size() >= 5, "a plain stage imports as ready");
    const auto* box = Find(r, "box");
    const auto* cyl = Find(r, "cyl");
    const auto* ball = Find(r, "ball");
    const auto* pyr = Find(r, "pyr");
    CHECK(box && cyl && ball && pyr, "Cube, Cylinder, Sphere and Mesh prims become nodes");
    CHECK(!Find(r, "hidden"), "an invisible prim is not imported");
    if (box && cyl && ball && pyr) {
      // scale 0.01 m per unit, Y-up: group translate (100,0,0) units = 1 m along X; box size 2 * (50,10,20) units * 0.01 = (1, 0.2, 0.4) m
      CHECK(box->kind == Kind::Box && Near(box->scale.x, 1.0) && Near(box->scale.y, 0.2) && Near(box->scale.z, 0.4), "the box is 2 x (50, 10, 20) units at 0.01 m per unit = 1.0 x 0.2 x 0.4 m");
      CHECK(Near(ball->scale.x, 0.2, 1e-9) && Near(ball->scale.y, 0.2, 1e-9), "a sphere of radius 10 units is 0.2 m across");
      CHECK(cyl->kind == Kind::Cylinder, "the cylinder is a cylinder");
      CHECK(Near(std::fabs(cyl->scale.z), 0.4, 1e-9) && Near(cyl->scale.x, 0.1, 1e-9), "a cylinder along X: diameter 0.1 m, length 0.4 m (axis folded into the pose)");
      CHECK(pyr->kind == Kind::Mesh && r.assets[(size_t)pyr->asset]->TriangleCount() == 6, "the pyramid has 4 side triangles and a fan-triangulated base (6)");
      CHECK(Near(r.assets[(size_t)pyr->asset]->materials[0].color[1], 0.8, 1e-6), "displayColor is used when no material is bound");
    }
    DocumentService d;
    auto resp = d.Execute(Req(d, "robot.import", Json::MakeObject().Set("path", U8(dir / "basic.usda"))));
    if (!resp.ok) printf("        %s\n", resp.errorMessage.c_str());
    CHECK(resp.ok, "robot.import accepts a .usda file");
    const auto snap = d.Snapshot();
    double zmin = 1e30, zmax = -1e30;
    for (const auto& n : snap->nodes) {
      const Transform w = snap->WorldOf(n.id);
      if (n.name == "ball") { zmin = w.t.z; zmax = w.t.z; }
    }
    // Y-up: world (x, y, z) -> (x, -z, y). The group is at (100, 0, 0) units -> (1, 0, 0) m; the ball at the group origin.
    CHECK(resp.ok && Near(zmin, 0, 1e-6) && Near(zmax, 0, 1e-6), "Y-up stage: the group's origin stays at z = 0");
    for (const auto& n : snap->nodes) if (n.name == "ball") { const Transform w = snap->WorldOf(n.id); CHECK(Near(w.t.x, 1.0, 1e-6), "translate (100, 0, 0) units = 1 m along x"); }
  }

  printf("== UsdPhysics: flat links, revolute and prismatic joints (the layout Isaac Sim's URDF importer writes)\n");
  {
    const std::string usd =
        "#usda 1.0\n(\n  upAxis = \"Z\"\n  metersPerUnit = 1\n  defaultPrim = \"robot\"\n)\n"
        "def Xform \"robot\" ( prepend apiSchemas = [\"PhysicsArticulationRootAPI\"] ) {\n"
        "  def Xform \"base_link\" ( prepend apiSchemas = [\"PhysicsRigidBodyAPI\"] ) {\n"
        "    def Cube \"vis\" { double size = 1\n double3 xformOp:scale = (0.4, 0.4, 0.1)\n uniform token[] xformOpOrder = [\"xformOp:scale\"] }\n"
        "  }\n"
        "  def Xform \"arm\" ( prepend apiSchemas = [\"PhysicsRigidBodyAPI\"] ) {\n"
        "    double3 xformOp:translate = (0.5, 0, 0.3)\n"
        "    uniform token[] xformOpOrder = [\"xformOp:translate\"]\n"
        "    def Cylinder \"vis\" { double radius = 0.05\n double height = 0.6 }\n"
        "  }\n"
        "  def Xform \"slider\" ( prepend apiSchemas = [\"PhysicsRigidBodyAPI\"] ) {\n"
        "    double3 xformOp:translate = (0.5, 0.2, 0.3)\n"
        "    uniform token[] xformOpOrder = [\"xformOp:translate\"]\n"
        "    def Sphere \"vis\" { double radius = 0.04 }\n"
        "  }\n"
        "  def Scope \"joints\" {\n"
        "    def PhysicsRevoluteJoint \"shoulder\" {\n"
        "      rel physics:body0 = </robot/base_link>\n rel physics:body1 = </robot/arm>\n"
        "      point3f physics:localPos0 = (0.5, 0, 0.3)\n point3f physics:localPos1 = (0, 0, 0)\n"
        "      quatf physics:localRot0 = (1, 0, 0, 0)\n quatf physics:localRot1 = (1, 0, 0, 0)\n"
        "      uniform token physics:axis = \"Z\"\n float physics:lowerLimit = -90\n float physics:upperLimit = 45\n"
        "    }\n"
        "    def PhysicsPrismaticJoint \"slide\" {\n"
        "      rel physics:body0 = </robot/arm>\n rel physics:body1 = </robot/slider>\n"
        "      uniform token physics:axis = \"Y\"\n float physics:lowerLimit = 0\n float physics:upperLimit = 0.3\n"
        "    }\n"
        "    def PhysicsFixedJoint \"root_fix\" { rel physics:body1 = </robot/base_link> }\n"
        "  }\n"
        "}\n";
    Write(dir / "phys.usda", usd);
    io::StagedRobot r;
    io::ParseUsdText(usd, dir / "phys.usda", io::UsdOptions{}, &r);
    CHECK(r.status == "ready" && r.joints == 2, "two physics joints are found (the world-fixed root joint is not a link joint)");
    const auto* arm = Find(r, "arm");
    const auto* base = Find(r, "base_link");
    const auto* slider = Find(r, "slider");
    CHECK(base && arm && slider, "the three bodies become link frames");
    if (base && arm && slider) {
      const int baseIdx = (int)(base - r.nodes.data()), armIdx = (int)(arm - r.nodes.data());
      CHECK(arm->parent == baseIdx && slider->parent == armIdx, "bodies are re-parented by their joints: arm under base_link, slider under arm");
      std::string e;
      const Json j = Json::Parse(arm->joint, &e);
      CHECK(j["type"].AsString() == "revolute" && j["limited"].AsBool() && Near(j["lower"].AsNumber(), -M_PI / 2, 1e-9) && Near(j["upper"].AsNumber(), M_PI / 4, 1e-9), "revolute joint with limits converted from degrees to radians");
      CHECK(Near(j["axis"].AsArray()[2].AsNumber(), 1.0), "axis Z");
      CHECK(Near(arm->translation.x, 0.5) && Near(arm->translation.z, 0.3), "joint origin = the body's pose relative to its parent");
      const Json k = Json::Parse(slider->joint, &e);
      CHECK(k["type"].AsString() == "prismatic" && Near(k["upper"].AsNumber(), 0.3, 1e-9) && Near(k["axis"].AsArray()[1].AsNumber(), 1.0), "prismatic joint, axis Y, limit in metres");
      CHECK(Near(slider->translation.y, 0.2), "slider offset relative to the arm");
    }
    DocumentService d;
    auto resp = d.Execute(Req(d, "robot.import", Json::MakeObject().Set("path", U8(dir / "phys.usda"))));
    CHECK(resp.ok, "the physics stage imports through robot.import");
    if (resp.ok) {
      const auto snap = d.Snapshot();
      std::string armId;
      for (const auto& n : snap->nodes) if (n.name == "arm") armId = n.id;
      const double before = snap->WorldOf(armId).t.x;
      auto jr = d.Execute(Req(d, "robot.joint.set", Json::MakeObject().Set("id", armId).Set("value", M_PI / 4)));
      CHECK(jr.ok, "the imported joint can be driven with robot.joint.set");
      (void)before;
    }
  }

  printf("== composition: sublayers, references, variants, internal references\n");
  {
    Write(dir / "lib" / "wheel.usda",
          "#usda 1.0\n(\n  defaultPrim = \"Wheel\"\n  upAxis = \"Z\"\n)\n"
          "def Xform \"Wheel\" {\n  def Cylinder \"tire\" { double radius = 0.1\n double height = 0.05\n color3f[] primvars:displayColor = [(0.1, 0.1, 0.1)] }\n"
          "  variantSet \"size\" = {\n    \"big\" { def Sphere \"hub\" { double radius = 0.5 } }\n    \"small\" { def Sphere \"hub\" { double radius = 0.02 } }\n  }\n}\n");
    Write(dir / "layers" / "base.usda", "#usda 1.0\n(\n  upAxis = \"Z\"\n)\ndef Xform \"Car\" {\n  def Cube \"body\" { double size = 1 }\n}\n");
    Write(dir / "layers" / "tweak.usda", "#usda 1.0\n(\n  upAxis = \"Z\"\n)\nover \"Car\" {\n  over \"body\" { double size = 3 }\n}\n");
    const std::string main =
        "#usda 1.0\n(\n  upAxis = \"Z\"\n  defaultPrim = \"Scene\"\n  subLayers = [@./layers/tweak.usda@, @./layers/base.usda@]\n)\n"
        "def Xform \"Scene\" {\n"
        "  def Xform \"left\" ( prepend references = @./lib/wheel.usda@ ) {\n    double3 xformOp:translate = (-1, 0, 0)\n    uniform token[] xformOpOrder = [\"xformOp:translate\"]\n  }\n"
        "  def Xform \"right\" ( prepend references = @./lib/wheel.usda@</Wheel> variants = { string size = \"big\" } ) {\n    double3 xformOp:translate = (1, 0, 0)\n    uniform token[] xformOpOrder = [\"xformOp:translate\"]\n  }\n"
        "  def Xform \"copy\" ( prepend references = </Car> ) { double3 xformOp:translate = (0, 5, 0)\n uniform token[] xformOpOrder = [\"xformOp:translate\"] }\n"
        "}\n";
    Write(dir / "main.usda", main);
    io::StagedRobot r;
    std::string e;
    CHECK(io::ImportUsdFile(dir / "main.usda", io::UsdOptions{}, &r, &e), "a stage with sublayers and references loads");
    int tires = 0;
    for (const auto& n : r.nodes) tires += n.name == "tire";
    CHECK(tires == 2, "the same wheel is referenced twice");
    int hubs = 0;
    double bigR = 0;
    for (const auto& n : r.nodes) if (n.name == "hub") { ++hubs; bigR = n.scale.x; }
    CHECK(hubs == 1 && Near(bigR, 1.0), "variant selection 'big' is applied on one reference only (the other has no selection)");
    const auto* body = Find(r, "body");
    CHECK(body && Near(body->scale.x, 3.0), "the stronger sublayer's override (size 3) wins");
    int bodies = 0;
    for (const auto& n : r.nodes) bodies += n.name == "body";
    CHECK(bodies == 2, "an internal reference copies the prim (/Car and /Scene/copy)");
    CHECK(r.status == "ready", "no diagnostics errors for composed stages");

    Write(dir / "missing.usda", "#usda 1.0\ndef Xform \"A\" ( prepend references = @./nope.usda@ ) { def Cube \"c\" { double size = 1 } }\n");
    io::StagedRobot m;
    io::ImportUsdFile(dir / "missing.usda", io::UsdOptions{}, &m, &e);
    CHECK(HasDiag(m, "USD_REFERENCE_MISSING") && m.status == "partial", "a missing referenced file is reported, the rest still imports (partial)");
    Write(dir / "url.usda", "#usda 1.0\ndef Xform \"A\" ( prepend references = @omniverse://server/x.usd@ ) { def Cube \"c\" { double size = 1 } }\n");
    io::StagedRobot u;
    io::ImportUsdFile(dir / "url.usda", io::UsdOptions{}, &u, &e);
    CHECK(HasDiag(u, "USD_REFERENCE_BLOCKED"), "network references are never fetched");
  }

  printf("== refusals\n");
  {
    io::StagedRobot r;
    io::ParseUsdText(std::string("PXR-USDC\0\0\0\0binary", 20), dir / "crate.usd", io::UsdOptions{}, &r);
    CHECK(r.status == "failed" && HasDiag(r, "USD_BINARY_UNSUPPORTED"), "a binary crate file is refused with the usdcat remedy");
    bool remedy = false;
    for (const auto& d : r.diags) remedy = remedy || d.remedy.find("usdcat") != std::string::npos;
    CHECK(remedy, "the message tells how to convert it");
    io::StagedRobot b;
    io::ParseUsdText("#usda 1.0\ndef Xform \"A\" {\n  def Cube \"c\" {\n", dir / "bad.usda", io::UsdOptions{}, &b);
    CHECK(b.status == "failed" && HasDiag(b, "USD_PARSE_ERROR"), "a truncated file reports a parse error with a line number");
    io::StagedRobot e2;
    io::ParseUsdText("#usda 1.0\ndef Xform \"A\" { }\n", dir / "empty.usda", io::UsdOptions{}, &e2);
    CHECK(e2.status == "failed" && HasDiag(e2, "USD_NO_GEOMETRY"), "a stage without geometry says so");
    io::StagedRobot bm;
    io::ParseUsdText("#usda 1.0\ndef Mesh \"m\" { int[] faceVertexCounts = [3]\n int[] faceVertexIndices = [0,1,9]\n point3f[] points = [(0,0,0),(1,0,0),(0,1,0)] }\n", dir / "badmesh.usda", io::UsdOptions{}, &bm);
    CHECK(bm.status == "failed" && HasDiag(bm, "USD_MESH_INVALID"), "an out-of-range face index is rejected");
  }

  printf("== the Anishape export reads back: URDF robot -> .usda -> import\n");
  {
    const fs::path urdf = fs::path(ANISHAPE_TEST_FIXTURES) / "urdf" / "minimal-two-link.urdf";
    DocumentService a;
    auto ir = a.Execute(Req(a, "robot.import", Json::MakeObject().Set("path", U8(urdf))));
    CHECK(ir.ok, "the fixture robot imports");
    const fs::path out = dir / "roundtrip.usda";
    auto er = a.Execute(Req(a, "scene.export", Json::MakeObject().Set("path", U8(out))));
    CHECK(er.ok && fs::exists(out), "exported as .usda");
    DocumentService b;
    auto br = b.Execute(Req(b, "robot.import", Json::MakeObject().Set("path", U8(out))));
    if (!br.ok) printf("        %s\n", br.errorMessage.c_str());
    CHECK(br.ok, "the exported USD imports again");
    if (ir.ok && br.ok) {
      const auto sa = a.Snapshot(), sb = b.Snapshot();
      int ja = 0, jb = 0;
      for (const auto& n : sa->nodes) ja += !n.joint.empty();
      for (const auto& n : sb->nodes) jb += !n.joint.empty();
      CHECK(ja > 0 && ja == jb, "every joint survives the round trip");
      uint64_t ta = 0, tb = 0;
      for (const auto& n : sa->nodes) if (n.kind == Kind::Mesh) ta += sa->assets.at(n.asset)->TriangleCount();
      for (const auto& n : sb->nodes) if (n.kind == Kind::Mesh) tb += sb->assets.at(n.asset)->TriangleCount();
      CHECK(ta == tb, "mesh triangles are preserved");
      // link world poses
      bool same = true;
      for (const auto& n : sa->nodes) {
        if (n.joint.empty()) continue;
        std::string idB;
        for (const auto& m : sb->nodes) if (m.name == n.name) idB = m.id;
        if (idB.empty()) { same = false; continue; }
        const Transform wa = sa->WorldOf(n.id), wb = sb->WorldOf(idB);
        same = same && Near(wa.t.x, wb.t.x, 1e-5) && Near(wa.t.y, wb.t.y, 1e-5) && Near(wa.t.z, wb.t.z, 1e-5);
      }
      CHECK(same, "link frames land at the same world positions");
    }
    // the file must carry what Isaac Sim reads: rigid bodies, an articulation root and Physics*Joint prims
    std::string txt;
    { std::ifstream f(out, std::ios::binary); txt.assign(std::istreambuf_iterator<char>(f), {}); }
    CHECK(txt.find("PhysicsRigidBodyAPI") != std::string::npos && txt.find("PhysicsArticulationRootAPI") != std::string::npos, "links are rigid bodies and the base link is the articulation root");
    CHECK(txt.find("PhysicsRevoluteJoint") != std::string::npos || txt.find("PhysicsPrismaticJoint") != std::string::npos || txt.find("PhysicsFixedJoint") != std::string::npos, "joints are UsdPhysics joints");
    // physics only: remove the Anishape-specific joint attributes and import what a stock USD reader would see
    std::string stripped;
    for (size_t pos = 0; pos < txt.size();) {
      size_t e = txt.find('\n', pos);
      if (e == std::string::npos) e = txt.size();
      const std::string line = txt.substr(pos, e - pos);
      if (line.find("anishape:joint") == std::string::npos) stripped += line + "\n";
      pos = e + 1;
    }
    const fs::path out2 = dir / "physics-only.usda";
    Write(out2, stripped);
    DocumentService c;
    auto cr = c.Execute(Req(c, "robot.import", Json::MakeObject().Set("path", U8(out2))));
    if (!cr.ok) printf("        %s\n", cr.errorMessage.c_str());
    CHECK(cr.ok, "the file imports from its UsdPhysics data alone");
    if (ir.ok && cr.ok) {
      const auto sa = a.Snapshot(), sc = c.Snapshot();
      bool same = true;
      int jc = 0, ja = 0;
      for (const auto& n : sa->nodes) {
        if (n.joint.empty()) continue;
        ++ja;
        std::string idC;
        for (const auto& m : sc->nodes) if (m.name == n.name) idC = m.id;
        if (idC.empty()) { same = false; continue; }
        const Node* nc = sc->Find(idC);
        jc += !nc->joint.empty();
        std::string e1, e2;
        const Json x = Json::Parse(n.joint, &e1), y = Json::Parse(nc->joint, &e2);
        same = same && x["type"].AsString() == y["type"].AsString() && Near(x["lower"].AsNumber(), y["lower"].AsNumber(), 1e-5) && Near(x["upper"].AsNumber(), y["upper"].AsNumber(), 1e-5);
        for (int k = 0; k < 3; ++k) same = same && Near(x["axis"].AsArray()[(size_t)k].AsNumber(), y["axis"].AsArray()[(size_t)k].AsNumber(), 1e-5);
        const Transform wa = sa->WorldOf(n.id), wc = sc->WorldOf(idC);
        same = same && Near(wa.t.x, wc.t.x, 1e-5) && Near(wa.t.y, wc.t.y, 1e-5) && Near(wa.t.z, wc.t.z, 1e-5);
      }
      CHECK(ja > 0 && ja == jc, "every joint is recovered from UsdPhysics alone");
      CHECK(same, "joint type, axis, limits and the link's world position match the original");
    }
  }

  printf("== real USD from geometry-testing-files (skipped when absent)\n");
  {
    fs::path assets = argc > 1 ? fs::path(argv[1]) : fs::path(ANISHAPE_TEST_ASSETS);
    const fs::path f = assets / "AMR-TEST-001.usda";
    if (!fs::exists(f)) printf("  SKIP  %s not present\n", U8(f).c_str());
    else {
      const auto t0 = std::chrono::steady_clock::now();
      io::StagedRobot r;
      std::string e;
      const bool ok = io::ImportUsdFile(f, io::UsdOptions{}, &r, &e);
      const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      printf("        status=%s nodes=%zu links=%zu joints=%zu triangles=%llu meshes=%zu in %.1f s\n", r.status.c_str(), r.nodes.size(), r.links, r.joints, (unsigned long long)r.triangles, r.meshesDecoded, sec);
      for (const auto& d : r.diags) printf("        %s %s: %s\n", d.severity.c_str(), d.code.c_str(), d.message.c_str());
      CHECK(ok && r.status == "ready" && r.joints > 0 && r.triangles > 1000, "the owner's exported AMR imports as ready with joints and geometry");
    }
  }

  std::error_code ec;
  fs::remove_all(dir, ec);
  printf("\n%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
