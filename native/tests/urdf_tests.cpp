// URDF import tests (V3-1): the committed minimal fixture with numeric FK, joint limits and motion, every failure mode (no document
// mutation), the resource resolver (relative, package://, file://, drive paths, escapes, network), mesh decoding, hostile input,
// undo, persistence of joint data, and (when present) the owner's real URDF robots from geometry-testing-files.
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "../core/Document.h"
#include "../core/DocumentService.h"
#include "../io/UrdfImport.h"

namespace fs = std::filesystem;
using namespace anishape;
using namespace anishape::core;

static int checks = 0, failures = 0;
#define CHECK(cond, msg) do { ++checks; if (cond) printf("  PASS  %s\n", msg); else { ++failures; printf("  FAIL  %s   (line %d)\n", msg, __LINE__); } } while (0)
static bool Near(double a, double b, double tol = 1e-6) { return std::fabs(a - b) <= tol; }

static fs::path Dir() {
  fs::path d = fs::temp_directory_path() / ("anishape-urdf-tests-" + std::to_string(GetCurrentProcessId()));
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d);
  return d;
}
static void Write(const fs::path& p, const std::string& s) { fs::create_directories(p.parent_path()); std::ofstream f(p, std::ios::binary); f.write(s.data(), (std::streamsize)s.size()); }
static std::string U8(const fs::path& p) { auto u = p.u8string(); return std::string(u.begin(), u.end()); }

static Request Req(const DocumentService& s, const char* type, Json payload) {
  Request r;
  r.requestId = "t";
  r.type = type;
  r.payload = std::move(payload);
  r.expectedRevision = (int64_t)s.Revision();
  return r;
}
static std::string FindByName(const Document& d, const std::string& name) { for (const auto& n : d.nodes) if (n.name == name) return n.id; return ""; }

// the fixture from the V3 contract (tests/assets/urdf/minimal-two-link.urdf)
static const char* kMinimal = R"(<?xml version="1.0"?>
<robot name="minimal_two_link">
  <link name="base">
    <visual><geometry><box size="0.2 0.2 0.1"/></geometry></visual>
    <collision><geometry><box size="0.2 0.2 0.1"/></geometry></collision>
    <inertial><mass value="1"/><inertia ixx="0.0041666667" ixy="0" ixz="0" iyy="0.0041666667" iyz="0" izz="0.0066666667"/></inertial>
  </link>
  <link name="arm">
    <visual><origin xyz="0.2 0 0"/><geometry><box size="0.4 0.05 0.05"/></geometry></visual>
    <collision><origin xyz="0.2 0 0"/><geometry><box size="0.4 0.05 0.05"/></geometry></collision>
    <inertial><origin xyz="0.2 0 0"/><mass value="0.5"/><inertia ixx="0.0002083333" ixy="0" ixz="0" iyy="0.0067708333" iyz="0" izz="0.0067708333"/></inertial>
  </link>
  <joint name="shoulder" type="revolute">
    <parent link="base"/><child link="arm"/><origin xyz="0 0 0.1" rpy="0 0 0"/><axis xyz="0 0 1"/><limit lower="-1.57079632679" upper="1.57079632679" effort="10" velocity="2"/>
  </joint>
</robot>
)";

static const char* kAsciiStl = "solid t\n facet normal 0 0 1\n  outer loop\n   vertex 0 0 0\n   vertex 1 0 0\n   vertex 0 1 0\n  endloop\n endfacet\nendsolid t\n";

static io::StagedRobot Parse(const std::string& text, const fs::path& file, io::UrdfOptions o = {}) {
  io::StagedRobot r;
  io::ParseUrdf(text, file, o, &r);
  return r;
}
static bool HasCode(const io::StagedRobot& r, const char* code) { for (const auto& d : r.diags) if (d.code == code) return true; return false; }

int main(int argc, char** argv) {
  const fs::path dir = Dir();

  printf("== minimal fixture: counts, graph, FK, joint motion, undo\n");
  {
    const fs::path f = dir / "minimal-two-link.urdf";
    Write(f, kMinimal);
    auto r = Parse(kMinimal, f);
    CHECK(r.status == "ready" && r.graphValid && r.renderReady, "minimal fixture is ready");
    CHECK(r.links == 2 && r.joints == 1 && r.visuals == 2 && r.collisions == 2 && r.meshesDecoded == 0 && r.meshesMissing == 0, "2 links, 1 joint, 2 visuals, 2 collisions, 0 meshes");
    DocumentService s;
    auto ok = s.Execute(Req(s, "robot.import", Json::MakeObject().Set("path", U8(f))));
    const auto snap = s.Snapshot();
    CHECK(ok.ok && ok.result["report"]["status"].AsString() == "ready" && !ok.result["report"]["dynamicsReady"].AsBool(true), "robot.import succeeds; dynamics are not claimed");
    CHECK(snap->nodes.size() == 1 + 2 + 2, "root frame + 2 link frames + 2 visuals");
    const std::string vArm = FindByName(*snap, "arm_visual"), armId = FindByName(*snap, "arm");
    auto w0 = snap->WorldOf(vArm);
    CHECK(Near(w0.t.x, 0.2) && Near(w0.t.y, 0) && Near(w0.t.z, 0.1), "arm visual centre is (0.2, 0, 0.1) at q = 0");
    CHECK(s.UndoDepth() == 1, "the whole robot is ONE undo step");
    auto mv = s.Execute(Req(s, "robot.joint.set", Json::MakeObject().Set("id", armId).Set("value", 1.5707963267948966)));
    auto w1 = s.Snapshot()->WorldOf(vArm);
    CHECK(mv.ok && Near(w1.t.x, 0, 1e-9) && Near(w1.t.y, 0.2, 1e-9) && Near(w1.t.z, 0.1, 1e-9), "at q = pi/2 the arm visual centre is (0, 0.2, 0.1)");
    CHECK(s.UndoDepth() == 2, "a joint move is one undo step");
    auto over = s.Execute(Req(s, "robot.joint.set", Json::MakeObject().Set("id", armId).Set("value", 2.0)));
    CHECK(!over.ok && over.errorCode == "VALIDATION_ERROR", "a value outside the limits is rejected");
    CHECK(!s.Execute(Req(s, "robot.joint.set", Json::MakeObject().Set("id", FindByName(*s.Snapshot(), "base")).Set("value", 0.1))).ok, "a link without a joint cannot be moved");
    s.Execute(Req(s, "history.undo", Json()));
    CHECK(Near(s.Snapshot()->WorldOf(vArm).t.x, 0.2), "undo returns the arm to q = 0");
    // joint data survives JSON round trip (project save/open path)
    Document back;
    std::string e;
    CHECK(Document::FromJson(s.Snapshot()->ToJson(), &back, &e) && back.Find(armId)->joint == s.Snapshot()->Find(armId)->joint, "joint metadata round-trips through the document JSON");
    s.Execute(Req(s, "history.undo", Json()));
    CHECK(s.Snapshot()->nodes.empty(), "undoing the import removes the whole robot");
  }

  printf("== FK: rpy, prismatic, continuous, fixed, visual offsets, mesh-free scale\n");
  {
    const std::string x = R"(<robot name="fk"><link name="a"/><link name="b"><visual><origin xyz="0 0 0.5" rpy="0 1.5707963267948966 0"/><geometry><cylinder radius="0.1" length="1"/></geometry></visual></link>
      <link name="c"/><link name="d"/>
      <joint name="j1" type="fixed"><parent link="a"/><child link="b"/><origin xyz="1 2 3" rpy="0 0 1.5707963267948966"/></joint>
      <joint name="j2" type="prismatic"><parent link="b"/><child link="c"/><origin xyz="0 0 0"/><axis xyz="0 1 0"/><limit lower="0" upper="1" effort="1" velocity="1"/></joint>
      <joint name="j3" type="continuous"><parent link="c"/><child link="d"/><axis xyz="1 0 0"/></joint></robot>)";
    const fs::path f = dir / "fk.urdf";
    Write(f, x);
    DocumentService s;
    auto ok = s.Execute(Req(s, "robot.import", Json::MakeObject().Set("path", U8(f))));
    const auto snap = s.Snapshot();
    CHECK(ok.ok, "fk fixture imports");
    auto wb = snap->WorldOf(FindByName(*snap, "b"));
    CHECK(Near(wb.t.x, 1) && Near(wb.t.y, 2) && Near(wb.t.z, 3), "fixed joint translation");
    auto wv = snap->WorldOf(FindByName(*snap, "b_visual"));  // visual: +0.5 along link z, rotated about y by 90 deg inside a link yawed 90 deg about z
    CHECK(Near(wv.t.x, 1) && Near(wv.t.y, 2) && Near(wv.t.z, 3.5), "visual origin offset is applied in the link frame");
    const Node* cyl = snap->Find(FindByName(*snap, "b_visual"));
    CHECK(cyl->kind == Kind::Cylinder && Near(cyl->scale.x, 0.2) && Near(cyl->scale.z, 1.0), "cylinder radius/length become the unit-cylinder scale (diameter, length)");
    s.Execute(Req(s, "robot.joint.set", Json::MakeObject().Set("id", FindByName(*snap, "c")).Set("value", 0.5)));
    auto wc = s.Snapshot()->WorldOf(FindByName(*s.Snapshot(), "c"));  // prismatic along local +y; the link is yawed 90 deg so local y is world -x
    CHECK(Near(wc.t.x, 0.5) && Near(wc.t.y, 2) && Near(wc.t.z, 3), "prismatic motion follows the joint axis in the parent frame");
    auto big = s.Execute(Req(s, "robot.joint.set", Json::MakeObject().Set("id", FindByName(*snap, "d")).Set("value", 40.0)));
    CHECK(big.ok, "a continuous joint has no limits");
    CHECK(!s.Execute(Req(s, "robot.joint.set", Json::MakeObject().Set("id", FindByName(*snap, "b")).Set("value", 0.1))).ok, "a fixed joint does not move");
  }

  printf("== invalid input: actionable failure, the document is not touched\n");
  {
    struct Case { const char* name; std::string text; const char* code; };
    const Case cases[] = {
        {"invalid XML", "<robot name=\"x\"><link name=\"a\"></robot>", "XML_INVALID"},
        {"duplicate link", "<robot name=\"x\"><link name=\"a\"/><link name=\"a\"/></robot>", "LINK_DUPLICATE"},
        {"missing parent link", "<robot name=\"x\"><link name=\"a\"/><link name=\"b\"/><joint name=\"j\" type=\"fixed\"><parent link=\"nope\"/><child link=\"b\"/></joint></robot>", "JOINT_PARENT_MISSING"},
        {"cycle", "<robot name=\"x\"><link name=\"a\"/><link name=\"b\"/><joint name=\"j1\" type=\"fixed\"><parent link=\"a\"/><child link=\"b\"/></joint><joint name=\"j2\" type=\"fixed\"><parent link=\"b\"/><child link=\"a\"/></joint></robot>", "GRAPH_CYCLE"},
        {"two roots", "<robot name=\"x\"><link name=\"a\"/><link name=\"b\"/></robot>", "GRAPH_MULTIPLE_ROOTS"},
        {"two parents", "<robot name=\"x\"><link name=\"a\"/><link name=\"b\"/><link name=\"c\"/><joint name=\"j1\" type=\"fixed\"><parent link=\"a\"/><child link=\"c\"/></joint><joint name=\"j2\" type=\"fixed\"><parent link=\"b\"/><child link=\"c\"/></joint></robot>", "LINK_MULTIPLE_PARENTS"},
        {"zero axis", "<robot name=\"x\"><link name=\"a\"/><link name=\"b\"/><joint name=\"j\" type=\"revolute\"><parent link=\"a\"/><child link=\"b\"/><axis xyz=\"0 0 0\"/><limit lower=\"0\" upper=\"1\"/></joint></robot>", "AXIS_ZERO"},
        {"lower > upper", "<robot name=\"x\"><link name=\"a\"/><link name=\"b\"/><joint name=\"j\" type=\"revolute\"><parent link=\"a\"/><child link=\"b\"/><limit lower=\"2\" upper=\"1\"/></joint></robot>", "LIMIT_ORDER"},
        {"NaN origin", "<robot name=\"x\"><link name=\"a\"/><link name=\"b\"/><joint name=\"j\" type=\"fixed\"><parent link=\"a\"/><child link=\"b\"/><origin xyz=\"nan 0 0\"/></joint></robot>", "ORIGIN_INVALID"},
        {"Xacro macro element", "<robot xmlns:xacro=\"http://www.ros.org/wiki/xacro\" name=\"x\"><xacro:macro name=\"m\"/><link name=\"a\"/></robot>", "XACRO_UNSUPPORTED"},
        {"Xacro substitution", "<robot name=\"x\"><link name=\"${prefix}a\"/></robot>", "XACRO_UNSUPPORTED"},
        {"entity expansion (DOCTYPE with internal subset)", "<?xml version=\"1.0\"?><!DOCTYPE robot [<!ENTITY a \"aaaa\">]><robot name=\"x\"><link name=\"a\"/></robot>", "XML_INVALID"},
        {"not a robot", "<model name=\"x\"/>", "NOT_URDF"},
        {"no links", "<robot name=\"x\"/>", "NO_LINKS"},
    };
    DocumentService s;
    for (const auto& c : cases) {
      const fs::path f = dir / "bad.urdf";
      Write(f, c.text);
      auto r = Parse(c.text, f);
      const uint64_t rev = s.Revision();
      auto resp = s.Execute(Req(s, "robot.import", Json::MakeObject().Set("path", U8(f))));
      char msg[160];
      snprintf(msg, sizeof msg, "%s -> %s, import refused, document unchanged", c.name, c.code);
      CHECK(r.status == "failed" && HasCode(r, c.code) && !resp.ok && resp.errorCode == "IMPORT_FAILED" && s.Revision() == rev && s.Snapshot()->nodes.empty() && !resp.details["report"]["diagnostics"].AsArray().empty(), msg);
    }
    auto huge = s.Execute(Req(s, "robot.import", Json::MakeObject().Set("path", U8(dir / "does-not-exist.urdf"))));
    CHECK(!huge.ok && s.Snapshot()->nodes.empty(), "a missing file is an error, not a success");
  }

  printf("== resource resolver\n");
  {
    const fs::path pkg = dir / "ws" / "my_robot";
    Write(pkg / "package.xml", "<package><name>my_robot</name></package>");
    Write(pkg / "urdf" / "r.urdf", "<robot name=\"r\"/>");
    Write(pkg / "meshes" / "a.stl", kAsciiStl);
    Write(pkg / "meshes" / "with space.stl", kAsciiStl);
    Write(dir / "elsewhere" / "outside.stl", kAsciiStl);
    const fs::path urdf = pkg / "urdf" / "r.urdf";
    io::UrdfOptions o;
    auto R = [&](const std::string& u, io::UrdfOptions op = {}) { return io::ResolveMeshUri(u, urdf, op); };
    CHECK(R("../meshes/a.stl").ok, "relative path inside the URDF's package root (../meshes) resolves");
    CHECK(R("package://my_robot/meshes/a.stl").ok, "package:// resolves through package.xml found above the URDF");
    CHECK(R("package://my_robot/meshes/with%20space.stl").ok, "percent-encoded names are decoded once");
    CHECK(R("package://other_pkg/meshes/a.stl").code == "PACKAGE_UNKNOWN", "an unknown package is reported with its name");
    io::UrdfOptions mapped;
    mapped.packageRoots["other_pkg"] = dir / "elsewhere";
    CHECK(R("package://other_pkg/outside.stl", mapped).ok, "an explicit package root mapping resolves it");
    CHECK(R("package://my_robot/../../elsewhere/outside.stl").code == "PATH_ESCAPES_ROOT", "package:// traversal is blocked");
    CHECK(R("../../../elsewhere/outside.stl").code == "PATH_ESCAPES_ROOT", "relative traversal out of the roots is blocked");
    CHECK(R("../meshes/missing.stl").code == "RESOURCE_MISSING", "a missing file is RESOURCE_MISSING");
    CHECK(R("http://example.com/a.stl").code == "NETWORK_BLOCKED" && R("https://example.com/a.stl").code == "NETWORK_BLOCKED", "network URIs are never fetched");
    const std::string outside = U8(dir / "elsewhere" / "outside.stl");
    CHECK(R(outside).code == "ABSOLUTE_PATH_BLOCKED", "an absolute path outside the approved roots is blocked by default");
    io::UrdfOptions allow;
    allow.allowAbsolute = true;
    CHECK(R(outside, allow).ok, "...and allowed when the user permits absolute paths");
    std::string fileUri = "file:///" + outside;
    for (auto& ch : fileUri) if (ch == '\\') ch = '/';
    CHECK(R(fileUri).code == "ABSOLUTE_PATH_BLOCKED" && R(fileUri, allow).ok, "file:// URIs are parsed (drive letter recognised) and need the same permission");
    CHECK(R("meshes/a.stl").code == "RESOURCE_MISSING", "a relative path is resolved against the URDF folder, not the working directory");
    CHECK(R("").code == "URI_INVALID", "an empty filename is invalid");
  }

  printf("== xacro-generated URDF (namespace kept, comments mention xacro) imports\n");
  {
    const std::string x = "<?xml version=\"1.0\"?><!-- autogenerated by xacro from ${some/path}.xacro --><robot name=\"gen\" xmlns:xacro=\"http://ros.org/wiki/xacro\"><link name=\"a\"><visual><geometry><sphere radius=\"0.1\"/></geometry></visual></link></robot>";
    auto r = Parse(x, dir / "gen.urdf");
    CHECK(r.status == "ready" && r.links == 1, "a file already expanded by xacro is plain URDF and imports");
  }

  printf("== meshes: decode, scale, partial vs failed\n");
  {
    const fs::path d = dir / "mesh";
    Write(d / "meshes" / "tri.stl", kAsciiStl);
    const std::string head = "<robot name=\"m\"><link name=\"a\">";
    const std::string tail = "</link></robot>";
    const std::string ok = head + "<visual><origin xyz=\"0 0 1\"/><geometry><mesh filename=\"meshes/tri.stl\" scale=\"2 3 4\"/></geometry></visual>" + tail;
    Write(d / "ok.urdf", ok);
    auto r = Parse(ok, d / "ok.urdf");
    CHECK(r.status == "ready" && r.meshesDecoded == 1 && r.meshesMissing == 0 && r.triangles == 1, "an STL visual is decoded and counted");
    bool scaled = false;
    for (const auto& n : r.nodes) if (n.kind == Kind::Mesh) scaled = Near(n.scale.x, 2) && Near(n.scale.y, 3) && Near(n.scale.z, 4) && Near(n.translation.z, 1);
    CHECK(scaled, "the URDF mesh scale is the node scale and the visual origin is kept");

    const std::string part = head + "<visual><geometry><box size=\"1 1 1\"/></geometry></visual><visual><geometry><mesh filename=\"meshes/gone.stl\"/></geometry></visual>" + tail;
    Write(d / "part.urdf", part);
    auto p = Parse(part, d / "part.urdf");
    CHECK(p.status == "partial" && p.meshesMissing == 1 && HasCode(p, "RESOURCE_MISSING") && HasCode(p, "IMPORT_PARTIAL"), "a missing mesh next to a primitive makes the import PARTIAL, never ready");
    DocumentService s;
    auto resp = s.Execute(Req(s, "robot.import", Json::MakeObject().Set("path", U8(d / "part.urdf"))));
    CHECK(resp.ok && resp.result["report"]["status"].AsString() == "partial" && resp.result["report"]["counts"]["missingMeshes"].AsNumber() == 1, "the commit reports partial with the missing count");

    const std::string none = head + "<visual><geometry><mesh filename=\"meshes/gone.stl\"/></geometry></visual>" + tail;
    Write(d / "none.urdf", none);
    auto n = Parse(none, d / "none.urdf");
    CHECK(n.status == "failed" && !n.renderReady, "nothing renderable: failed, not a green success");
    const std::string unk = head + "<visual><geometry><mesh filename=\"meshes/model.fbx\"/></geometry></visual>" + tail;
    Write(d / "meshes" / "model.fbx", "x");
    Write(d / "unk.urdf", unk);
    auto u = Parse(unk, d / "unk.urdf");
    CHECK(HasCode(u, "MESH_FORMAT_UNSUPPORTED") || HasCode(u, "MESH_DECODE_FAILED"), "an unsupported mesh format is an explicit diagnostic");
    DocumentService s2;
    const std::string spaces = head + "<visual><geometry><mesh filename=\"meshes/tri.stl\"/></geometry></visual>" + tail;
    Write(d / "dir with space" / "r.urdf", spaces);
    Write(d / "dir with space" / "meshes" / "tri.stl", kAsciiStl);
    auto sp = Parse(spaces, d / "dir with space" / "r.urdf");
    CHECK(sp.status == "ready", "a folder with spaces in its name works");
  }

  printf("== real robots from geometry-testing-files (skipped when absent)\n");
  {
    fs::path assets = argc > 1 ? fs::path(argv[1]) : fs::path(ANISHAPE_TEST_ASSETS);
    if (!fs::exists(assets)) printf("  SKIP  %s not found\n", assets.string().c_str());
    else {
      int seen = 0;
      for (auto it = fs::recursive_directory_iterator(assets); it != fs::recursive_directory_iterator(); ++it) {
        if (it->path().extension() != ".urdf") continue;
        io::StagedRobot r;
        std::string err;
        const bool read = io::ImportUrdfFile(it->path(), {}, &r, &err);
        DocumentService s;
        auto resp = s.Execute(Req(s, "robot.import", Json::MakeObject().Set("path", U8(it->path()))));
        printf("  INFO  %s: %s, %zu links, %zu joints, %zu visuals, meshes %zu decoded / %zu missing, %llu triangles, %zu error(s)\n", it->path().filename().string().c_str(), r.status.c_str(), r.links, r.joints, r.visuals,
               r.meshesDecoded, r.meshesMissing, (unsigned long long)r.triangles, r.Errors());
        for (const auto& dg : r.diags) if (dg.severity == "error") printf("        %s [%s] %s (%s)\n", dg.code.c_str(), dg.entity.c_str(), dg.message.c_str(), dg.uri.c_str());
        char msg[200];
        snprintf(msg, sizeof msg, "%s: parsed, graph valid, committed to the document", it->path().filename().string().c_str());
        CHECK(read && r.graphValid && r.links > 0 && resp.ok && s.Snapshot()->nodes.size() > r.links, msg);
        ++seen;
      }
      CHECK(seen > 0, "at least one real URDF was found");
    }
  }

  std::error_code ec;
  fs::remove_all(dir, ec);
  printf("\n%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
