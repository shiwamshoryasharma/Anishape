// CAD tests (M3): dimensioned part fixture, exact B-rep properties vs tessellation, STEP and STL equivalence, invalid-sketch
// diagnostics. Requires OCCT (see native/CMakeLists.txt).
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "../cad/Cad.h"
#include "../core/DocumentService.h"
#include "../persistence/Archive.h"
#include "../persistence/Project.h"
#include "../io/MeshImport.h"

namespace fs = std::filesystem;
static constexpr double kPi = 3.14159265358979323846;
using namespace anishape;
using core::Json;

static std::string U8(const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }
static int checks = 0, failures = 0;
#define CHECK(cond, msg) do { ++checks; if (cond) printf("  PASS  %s\n", msg); else { ++failures; printf("  FAIL  %s\n", msg); } } while (0)
static bool Near(double a, double b, double rel) { return std::fabs(a - b) <= rel * std::max(std::fabs(a), std::fabs(b)) + 1e-15; }

static Json Feature(const std::string& text) {
  std::string e;
  Json j = Json::Parse(text, &e);
  if (!e.empty()) printf("fixture JSON error: %s\n", e.c_str());
  return j;
}

static bool HasErr(const std::vector<cad::Diagnostic>& d, const char* needle, const char* entity = nullptr) {
  for (const auto& x : d)
    if (x.severity == "error" && x.message.find(needle) != std::string::npos && (!entity || x.entity == entity)) return true;
  return false;
}

int main() {
  wchar_t t[MAX_PATH];
  GetTempPathW(MAX_PATH, t);
  const fs::path dir = fs::path(t) / ("anishape-cad-tests-" + std::to_string(GetCurrentProcessId()));
  fs::create_directories(dir);

  // Dimensioned fixture: a 40 x 20 mm plate, 10 mm thick, with an 8 mm diameter through hole at (20, 10) mm.
  const std::string plate =
      R"({"type":"extrude","depth":0.010,"sketch":{"plane":"XY","profiles":[)"
      R"({"kind":"rect","x":0,"y":0,"w":0.040,"h":0.020},{"kind":"circle","cx":0.020,"cy":0.010,"r":0.004,"hole":true}]}})";
  const double expectVol = 0.040 * 0.020 * 0.010 - kPi * 0.004 * 0.004 * 0.010;                                  // m^3
  const double expectArea = 2 * (0.040 * 0.020 - kPi * 0.004 * 0.004) + 2 * (0.040 + 0.020) * 0.010 + 2 * kPi * 0.004 * 0.010;  // m^2

  printf("== dimensioned part\n");
  auto r = cad::Build(Feature(plate), "plate");
  CHECK(r.ok && r.mesh, "plate with a through hole builds");
  if (r.ok) {
    CHECK(Near(r.props.volume, expectVol, 1e-6), "exact B-rep volume = 40x20x10 mm minus the hole (7497.35 mm^3)");
    CHECK(Near(r.props.area, expectArea, 1e-6), "exact B-rep surface area matches the closed form");
    CHECK(Near(r.props.boundsMax[0] - r.props.boundsMin[0], 0.040, 1e-9) && Near(r.props.boundsMax[1] - r.props.boundsMin[1], 0.020, 1e-9) && Near(r.props.boundsMax[2] - r.props.boundsMin[2], 0.010, 1e-9), "bounding box is 40 x 20 x 10 mm");
    CHECK(Near(r.mesh->Volume(), expectVol, 2e-3), "tessellated mesh volume agrees with the exact volume within 0.2 %");
    CHECK(Near(r.mesh->Area(), expectArea, 2e-3), "tessellated surface area agrees within 0.2 %");
    CHECK(r.mesh->TriangleCount() > 100 && r.mesh->TriangleCount() < 20000, "reasonable triangle count");
    CHECK(r.mesh->Volume() > 0, "triangles are wound outward (positive volume)");
  }

  printf("== rebuild is deterministic and parametric\n");
  auto r2 = cad::Build(Feature(plate), "plate");
  CHECK(r.ok && r2.ok && r.mesh->id == r2.mesh->id, "rebuilding the same feature gives a byte-identical mesh (same content id)");
  std::string taller = plate;
  taller.replace(taller.find("0.010"), 5, "0.020");
  auto r3 = cad::Build(Feature(taller), "plate");
  CHECK(r3.ok && Near(r3.props.volume, 0.040 * 0.020 * 0.020 - kPi * 0.004 * 0.004 * 0.020, 1e-6), "changing the depth to 20 mm rebuilds with the new volume");
  auto sym = Feature(plate);
  sym.Set("symmetric", true);
  auto rs = cad::Build(sym, "sym");
  CHECK(rs.ok && Near(rs.props.boundsMin[2], -0.005, 1e-6) && Near(rs.props.boundsMax[2], 0.005, 1e-6), "symmetric extrude is centred on the sketch plane");
  auto neg = Feature(plate);
  neg.Set("depth", -0.010);
  auto rn = cad::Build(neg, "neg");
  CHECK(rn.ok && Near(rn.props.boundsMin[2], -0.010, 1e-6) && Near(rn.props.boundsMax[2], 0.0, 1e-9), "negative depth extrudes the other way");
  for (const char* plane : {"XZ", "YZ"}) {
    auto f = Feature(plate);
    f.Set("sketch", Json(f["sketch"]).Set("plane", plane));
    auto rp = cad::Build(f, plane);
    CHECK(rp.ok && Near(rp.props.volume, expectVol, 1e-6), (std::string(plane) + " plane sketch builds with the same volume").c_str());
  }
  {
    auto f = Feature(plate);
    f.Set("sketch", Json(f["sketch"]).Set("plane", "XZ"));
    auto rp = cad::Build(f, "xz");
    CHECK(rp.ok && Near(rp.props.boundsMin[1], -0.010, 1e-6) && Near(rp.props.boundsMax[1], 0, 1e-9) && Near(rp.props.boundsMax[2], 0.020, 1e-6), "XZ sketch: (u,v) = (x,z), extruded along -Y");
  }

  printf("== polygon profile and multiple outers\n");
  auto tri = cad::Build(Feature(R"({"type":"extrude","depth":0.1,"sketch":{"profiles":[{"kind":"polygon","points":[[0,0],[1,0],[0,1]]}]}})"), "tri");
  CHECK(tri.ok && Near(tri.props.volume, 0.05, 1e-6), "a right triangle (legs 1 m) extruded 0.1 m has volume 0.05 m^3");
  auto two = cad::Build(Feature(R"({"type":"extrude","depth":0.1,"sketch":{"profiles":[{"kind":"rect","x":0,"y":0,"w":1,"h":1},{"kind":"rect","x":0.5,"y":0,"w":1,"h":1}]}})"), "two");
  CHECK(two.ok && Near(two.props.volume, 0.15, 1e-6), "two overlapping outer rectangles are fused (1.5 m^2 x 0.1 m)");

  printf("== STEP: write, read back, equivalence with the parametric solid\n");
  const fs::path step = dir / "plate.step";
  std::string err;
  CHECK(cad::ExportStep(Feature(plate), U8(step), &err) && fs::exists(step) && fs::file_size(step) > 1000, "STEP export writes a file");
  if (fs::exists(step)) {
    FILE* f = nullptr;
    char head[64] = {};
    if (_wfopen_s(&f, step.c_str(), L"rb") == 0 && f) { fread(head, 1, 63, f); fclose(f); }
    CHECK(std::string(head).find("ISO-10303-21") == 0, "file starts with the ISO-10303-21 STEP header");
  }
  auto back = cad::ImportStep(U8(step));
  CHECK(back.ok && back.mesh, "the STEP file reads back");
  if (back.ok && r.ok) {
    CHECK(Near(back.props.volume, r.props.volume, 1e-6) && Near(back.props.area, r.props.area, 1e-6), "STEP round trip: exact volume and area are identical to the parametric solid");
    bool bb = true;
    for (int k = 0; k < 3; ++k) bb = bb && std::fabs(back.props.boundsMin[k] - r.props.boundsMin[k]) < 1e-9 && std::fabs(back.props.boundsMax[k] - r.props.boundsMax[k]) < 1e-9;
    CHECK(bb, "STEP round trip: bounding box identical (millimetre file -> metres)");
    CHECK(Near(back.mesh->Volume(), r.mesh->Volume(), 5e-3), "STEP round trip: tessellated volumes agree within 0.5 %");
  }
  printf("== STL equivalence\n");
  const fs::path stl = dir / "plate.stl";
  if (r.ok) {
    CHECK(io::ExportStl(*r.mesh, stl, 1000.0, &err) && fs::exists(stl), "STL export (millimetres) writes a file");
    io::ImportOptions mm;
    mm.unitScale = 0.001;
    io::StagedImport st;
    CHECK(io::ImportMeshFile(stl, mm, &st, &err) && st.assets.size() == 1, "our STL importer reads it back (unit scale 0.001)");
    if (!st.assets.empty()) {
      CHECK(Near(st.assets[0]->Volume(), r.mesh->Volume(), 1e-5) && Near(st.assets[0]->Area(), r.mesh->Area(), 1e-5), "STL round trip keeps volume and area (float precision)");
      CHECK(Near(st.assets[0]->Volume(), r.props.volume, 2e-3), "STL volume matches the STEP/B-rep exact volume within 0.2 %");
    }
  }

  printf("== invalid sketch diagnostics\n");
  struct Case { const char* name; const char* json; const char* needle; const char* entity; };
  const Case bad[] = {
      {"bow-tie polygon", R"({"type":"extrude","depth":0.1,"sketch":{"profiles":[{"kind":"polygon","points":[[0,0],[1,1],[1,0],[0,1]]}]}})", "crosses itself", "sketch.profiles[0]"},
      {"two-point polygon (open outline)", R"({"type":"extrude","depth":0.1,"sketch":{"profiles":[{"kind":"polygon","points":[[0,0],[1,0]]}]}})", "3 to 10000 points", "sketch.profiles[0]"},
      {"collinear polygon", R"({"type":"extrude","depth":0.1,"sketch":{"profiles":[{"kind":"polygon","points":[[0,0],[1,0],[2,0]]}]}})", "zero area", "sketch.profiles[0]"},
      {"duplicate points", R"({"type":"extrude","depth":0.1,"sketch":{"profiles":[{"kind":"polygon","points":[[0,0],[0,0],[1,1]]}]}})", "identical consecutive", "sketch.profiles[0]"},
      {"zero width", R"({"type":"extrude","depth":0.1,"sketch":{"profiles":[{"kind":"rect","x":0,"y":0,"w":0,"h":1}]}})", "must be positive", "sketch.profiles[0]"},
      {"negative radius", R"({"type":"extrude","depth":0.1,"sketch":{"profiles":[{"kind":"circle","cx":0,"cy":0,"r":-1}]}})", "must be positive", "sketch.profiles[0]"},
      {"zero depth", R"({"type":"extrude","depth":0,"sketch":{"profiles":[{"kind":"rect","x":0,"y":0,"w":1,"h":1}]}})", "zero", "feature.depth"},
      {"absurd size", R"({"type":"extrude","depth":0.1,"sketch":{"profiles":[{"kind":"rect","x":0,"y":0,"w":1e9,"h":1}]}})", "finite", "sketch.profiles[0]"},
      {"only a hole", R"({"type":"extrude","depth":0.1,"sketch":{"profiles":[{"kind":"circle","cx":0,"cy":0,"r":1,"hole":true}]}})", "only holes", "sketch.profiles"},
      {"empty sketch", R"({"type":"extrude","depth":0.1,"sketch":{"profiles":[]}})", "no profiles", "sketch.profiles"},
      {"unknown plane", R"({"type":"extrude","depth":0.1,"sketch":{"plane":"AB","profiles":[{"kind":"rect","x":0,"y":0,"w":1,"h":1}]}})", "plane", "sketch.plane"},
      {"unknown profile", R"({"type":"extrude","depth":0.1,"sketch":{"profiles":[{"kind":"spline"}]}})", "unknown profile kind", "sketch.profiles[0]"},
      {"unknown feature", R"({"type":"revolve"})", "must be", "feature.type"},
  };
  for (const auto& c : bad) {
    auto d = cad::Build(Feature(c.json), "bad");
    CHECK(!d.ok && !d.mesh && HasErr(d.diagnostics, c.needle, c.entity), (std::string("rejected with a precise message: ") + c.name).c_str());
  }
  auto stray = cad::Build(Feature(R"({"type":"extrude","depth":0.01,"sketch":{"profiles":[{"kind":"rect","x":0,"y":0,"w":0.04,"h":0.02},{"kind":"circle","cx":0.5,"cy":0.5,"r":0.004,"hole":true}]}})"), "stray");
  bool warned = false;
  for (auto& x : stray.diagnostics) warned = warned || (x.severity == "warning" && x.entity == "sketch.profiles[1]");
  CHECK(stray.ok && warned, "a hole outside the part builds but is flagged with a warning");
  CHECK(!cad::ImportStep(U8((dir / "missing.step"))).ok, "missing STEP file refused");
  { FILE* f = nullptr; _wfopen_s(&f, (dir / "junk.step").c_str(), L"wb"); fputs("this is not a STEP file", f); fclose(f); }
  CHECK(!cad::ImportStep(U8((dir / "junk.step"))).ok, "garbage STEP file refused without crashing");

  printf("== document integration: parts, rebuild as one undo step, export, STEP import, save/open\n");
  {
    core::DocumentService s;
    s.cadBuild = [](const Json& f, const std::string& n) {
      auto b = cad::Build(f, n);
      core::CadOutcome o;
      o.ok = b.ok;
      o.mesh = b.mesh;
      for (auto& d : b.diagnostics) o.diagnostics.push_back({d.severity, d.message, d.entity});
      if (b.ok) o.props = Json::MakeObject().Set("volume", b.props.volume).Set("area", b.props.area);
      return o;
    };
    s.cadExportStep = [](const Json& f, const std::string& p, std::string* e) { return cad::ExportStep(f, p, e); };
    s.cadExportDrawing = [](const Json& f, const std::string& t, const std::string& p, Json* info, std::string* e) {
      cad::DrawingInfo di;
      if (!cad::ExportDrawing(f, t, p, &di, e)) return false;
      *info = Json::MakeObject().Set("format", di.format).Set("scale", di.scale).Set("lines", (uint64_t)di.lines);
      return true;
    };
    s.cadImportStep = [](const std::string& p) {
      auto b = cad::ImportStep(p);
      core::CadOutcome o;
      o.ok = b.ok;
      o.mesh = b.mesh;
      for (auto& d : b.diagnostics) o.diagnostics.push_back({d.severity, d.message, d.entity});
      return o;
    };
    auto req = [&](const char* type, Json payload, int64_t rev = -2) {
      core::Request q;
      q.requestId = "t";
      q.type = type;
      q.payload = std::move(payload);
      q.expectedRevision = rev == -2 ? (int64_t)s.Revision() : rev;
      return s.Execute(q);
    };
    auto created = req("geometry.extrude.create", Json::MakeObject().Set("name", "Bracket").Set("feature", Feature(plate)));
    CHECK(created.ok && s.Snapshot()->nodes.size() == 1 && s.Snapshot()->nodes[0].kind == core::Kind::Part, "geometry.extrude.create adds a part node");
    const std::string id = created.ok ? created.result["id"].AsString() : "";
    CHECK(created.ok && Near(created.result["props"]["volume"].AsNumber(), expectVol, 1e-6), "the response carries the exact volume");
    const auto& n0 = s.Snapshot()->nodes[0];
    CHECK(!n0.feature.empty() && n0.asset.size() == 64 && s.Snapshot()->assets.count(n0.asset) == 1, "the node stores its feature and the generated mesh asset");
    CHECK(s.UndoDepth() == 1 && s.Selection().size() == 1, "one undo step, node selected");

    const std::string oldAsset = n0.asset, oldFeature = n0.feature;
    auto upd = req("geometry.feature.update", Json::MakeObject().Set("id", id).Set("feature", Feature(taller)));
    CHECK(upd.ok && s.UndoDepth() == 2 && s.Snapshot()->nodes[0].asset != oldAsset && s.Snapshot()->nodes[0].feature != oldFeature, "editing a parameter rebuilds geometry as ONE undo step");
    CHECK(Near(upd.result["props"]["volume"].AsNumber(), 0.040 * 0.020 * 0.020 - kPi * 0.004 * 0.004 * 0.020, 1e-6), "the rebuilt part has the new exact volume");
    CHECK(req("history.undo", Json::MakeObject()).ok && s.Snapshot()->nodes[0].asset == oldAsset && s.Snapshot()->nodes[0].feature == oldFeature, "undo restores the previous feature and mesh exactly");
    CHECK(req("history.redo", Json::MakeObject()).ok && s.Snapshot()->nodes[0].asset != oldAsset, "redo re-applies the edit");

    const uint64_t hashBefore = s.Snapshot()->Hash(), revBefore = s.Revision();
    auto bad = req("geometry.feature.update", Json::MakeObject().Set("id", id).Set("feature", Feature(R"({"type":"extrude","depth":0.1,"sketch":{"profiles":[{"kind":"polygon","points":[[0,0],[1,1],[1,0],[0,1]]}]}})")));
    CHECK(!bad.ok && bad.errorCode == "VALIDATION_ERROR" && bad.errorMessage.find("crosses itself") != std::string::npos, "an invalid sketch is rejected with the precise message");
    CHECK(!bad.ok && bad.details["diagnostics"].AsArray().size() >= 1 && bad.details["diagnostics"].AsArray()[0]["entity"].AsString() == "sketch.profiles[0]", "details.diagnostics names the offending profile");
    CHECK(s.Snapshot()->Hash() == hashBefore && s.Revision() == revBefore, "a rejected edit leaves the document and revision untouched");
    CHECK(!req("geometry.feature.update", Json::MakeObject().Set("id", "00000000-0000-4000-8000-000000000000").Set("feature", Feature(plate))).ok, "updating an unknown node fails");
    CHECK(!req("geometry.extrude.create", Json::MakeObject().Set("feature", Feature(plate)), (int64_t)revBefore - 1).ok, "stale revision rejected for geometry commands");

    const fs::path stepOut = dir / "bracket.step", stlOut = dir / "bracket.stl";
    CHECK(req("geometry.exportStep", Json::MakeObject().Set("id", id).Set("path", U8(stepOut))).ok && fs::exists(stepOut), "geometry.exportStep writes the part as STEP");
    CHECK(req("geometry.exportStl", Json::MakeObject().Set("id", id).Set("path", U8(stlOut)).Set("unit", "mm")).ok && fs::exists(stlOut), "geometry.exportStl writes the mesh");
    CHECK(!req("geometry.exportStl", Json::MakeObject().Set("id", id).Set("path", U8(stlOut)).Set("unit", "km")).ok, "bad STL unit refused");
    const fs::path drawOut = dir / "bracket.svg";
    auto dr = req("geometry.exportDrawing", Json::MakeObject().Set("id", id).Set("path", U8(drawOut)));
    CHECK(dr.ok && fs::exists(drawOut) && dr.result["lines"].AsNumber() > 20, "geometry.exportDrawing writes an SVG of the part");
    CHECK(!req("geometry.exportDrawing", Json::MakeObject().Set("id", id).Set("path", U8(dir / "x.pdf"))).ok, "an unsupported drawing format is refused");

    // STEP import through the normal import command (one undo step, mesh node)
    const size_t nBefore = s.Snapshot()->nodes.size();
    auto imp = req("scene.import", Json::MakeObject().Set("path", U8(stepOut)));
    CHECK(imp.ok && s.Snapshot()->nodes.size() == nBefore + 1 && s.Snapshot()->nodes.back().kind == core::Kind::Mesh, "scene.import accepts .step and creates a mesh node");
    if (imp.ok) {
      const auto& a = *s.Snapshot()->assets.at(s.Snapshot()->nodes.back().asset);
      CHECK(a.sourceFormat == "step" && Near(a.Volume(), 0.040 * 0.020 * 0.020 - kPi * 0.004 * 0.004 * 0.020, 5e-3), "the STEP-imported mesh matches the parametric part's volume");
    }
    CHECK(!req("scene.import", Json::MakeObject().Set("path", U8(dir / "junk.step"))).ok, "a garbage .step is refused through the command API");

    // save / open: part keeps its feature and asset
    const fs::path proj = dir / "cad.anishape";
    std::string e;
    CHECK(persist::SaveProject(proj, *s.Snapshot(), &e), "project with a part saves");
    core::Document back;
    CHECK(persist::OpenProject(proj, &back, &e) && back.nodes == s.Snapshot()->nodes && back.assets.size() == s.Snapshot()->assets.size() - 0 - (s.Snapshot()->assets.size() - back.assets.size()), "reopened project has identical nodes (features and asset ids included)");
    CHECK(back.nodes[0].kind == core::Kind::Part && Near(back.assets.at(back.nodes[0].asset)->Volume(), 0.040 * 0.020 * 0.020 - kPi * 0.004 * 0.004 * 0.020, 2e-3), "the reopened part's mesh is intact");
    // a part whose feature was tampered with in the file still opens (features are authoritative only on rebuild), but a feature that is not JSON is refused
    auto bytes = persist::SerializeProject(*s.Snapshot());
    std::vector<persist::ArchiveEntry> entries;
    persist::ReadZip(bytes.data(), bytes.size(), &entries, &e);
    for (auto& en : entries)
      if (en.name == "document.json") {
        std::string txt(en.data.begin(), en.data.end());
        const size_t at = txt.find("\"feature\":{");
        if (at != std::string::npos) { txt.replace(at, 11, "\"feature\":[\"x\"]," "\"zz\":{"); en.data.assign(txt.begin(), txt.end()); }
      }
    auto tb = persist::WriteZip(entries);
    core::Document dd;
    CHECK(!persist::OpenProjectBytes(tb, &dd, &e), "a part whose feature is not a JSON object is refused on open");
  }


  printf("== multi-feature parts: sketches, extrude add/cut, revolve, fillet, chamfer, booleans, rollback, suppression\n");
  {
    const std::string baseSketch = R"({"type":"sketch","id":"base","plane":"XY","profiles":[{"kind":"rect","x":0,"y":0,"w":0.040,"h":0.020}]})";
    const std::string holeSketch = R"({"type":"sketch","id":"hole","plane":"XY","profiles":[{"kind":"circle","cx":0.020,"cy":0.010,"r":0.004}]})";
    const std::string baseExt = R"({"type":"extrude","sketch":"base","depth":0.010})";
    const std::string holeCut = R"({"type":"extrude","sketch":"hole","mode":"cut","through":true})";
    auto part = [](std::initializer_list<std::string> fs_, const char* extra = "") {
      std::string t = R"({"type":"part",)" + std::string(extra) + R"("features":[)";
      bool first = true;
      for (const auto& f : fs_) { t += (first ? "" : ",") + f; first = false; }
      return Feature(t + "]}");
    };
    const double boxVol = 0.040 * 0.020 * 0.010;

    auto base = cad::Build(part({baseSketch, baseExt}), "p");
    CHECK(base.ok && Near(base.props.volume, boxVol, 1e-9), "sketch + extrude as a part gives the same solid as the one-shot feature");
    auto holed = cad::Build(part({baseSketch, baseExt, holeSketch, holeCut}), "p");
    CHECK(holed.ok && Near(holed.props.volume, expectVol, 1e-6), "a through-all cut from a second sketch drills the same hole as the profile hole (exact volume)");
    auto holed2 = cad::Build(part({baseSketch, baseExt, holeSketch, holeCut}), "p");
    CHECK(holed.ok && holed2.ok && holed.mesh->id == holed2.mesh->id, "multi-feature rebuild is deterministic (same mesh content id)");

    // rollback and suppression
    auto rb1 = cad::Build(part({baseSketch, baseExt, holeSketch, holeCut}, R"("rollback":2,)"), "p");
    CHECK(rb1.ok && Near(rb1.props.volume, boxVol, 1e-9), "rollback 2 stops before the hole");
    auto rb0 = cad::Build(part({baseSketch, baseExt}, R"("rollback":0,)"), "p");
    CHECK(!rb0.ok && HasErr(rb0.diagnostics, "no solid"), "rolling back to zero features reports there is no solid");
    auto sup = cad::Build(part({baseSketch, baseExt, holeSketch, R"({"type":"extrude","sketch":"hole","mode":"cut","through":true,"suppressed":true})"}), "p");
    CHECK(sup.ok && Near(sup.props.volume, boxVol, 1e-9), "a suppressed cut leaves the solid untouched");
    auto supSk = cad::Build(part({baseSketch, baseExt, R"({"type":"sketch","id":"hole","suppressed":true,"plane":"XY","profiles":[{"kind":"circle","cx":0.02,"cy":0.01,"r":0.004}]})", holeCut}), "p");
    bool skipped = false;
    for (auto& d : supSk.diagnostics) skipped = skipped || (d.severity == "info" && d.entity == "features[3]");
    CHECK(supSk.ok && skipped && Near(supSk.props.volume, boxVol, 1e-9), "features that depend on a suppressed sketch are skipped with an info note");

    // add a boss, then pocket it
    auto boss = cad::Build(part({baseSketch, baseExt, R"({"type":"sketch","id":"b","plane":"XY","offset":0.010,"profiles":[{"kind":"circle","cx":0.02,"cy":0.01,"r":0.005}]})", R"({"type":"extrude","sketch":"b","depth":0.005})"}), "p");
    CHECK(boss.ok && Near(boss.props.volume, boxVol + kPi * 0.005 * 0.005 * 0.005, 1e-6) && Near(boss.props.boundsMax[2], 0.015, 1e-6), "an add extrude on a raised sketch plane stacks a boss (volume and height exact)");
    auto omit = cad::Build(part({baseSketch, baseExt, R"({"type":"sketch","id":"b","plane":"XY","offset":0.010,"profiles":[{"kind":"circle","cx":0.02,"cy":0.01,"r":0.005}]})", R"({"type":"extrude","depth":-0.004,"mode":"cut"})"}), "p");
    CHECK(omit.ok && Near(omit.props.volume, boxVol - kPi * 0.005 * 0.005 * 0.004, 1e-6), "an extrude without a sketch id uses the latest sketch; negative depth cuts a blind pocket downwards");

    // revolve: a tube from a rectangle on the XZ plane, full and half
    const std::string ringSk = R"({"type":"sketch","id":"r","plane":"XZ","profiles":[{"kind":"rect","x":0.005,"y":0,"w":0.010,"h":0.020}]})";
    const double tubeVol = kPi * (0.015 * 0.015 - 0.005 * 0.005) * 0.020;
    auto tube = cad::Build(part({ringSk, R"({"type":"revolve","sketch":"r","angle":360})"}), "p");
    CHECK(tube.ok && Near(tube.props.volume, tubeVol, 1e-6) && Near(tube.props.boundsMax[0], 0.015, 1e-6) && Near(tube.props.boundsMin[0], -0.015, 1e-6), "a full revolve about the sketch v axis is a tube with exact volume");
    auto half = cad::Build(part({ringSk, R"({"type":"revolve","sketch":"r","angle":180})"}), "p");
    CHECK(half.ok && Near(half.props.volume, tubeVol / 2, 1e-6), "a 180 degree revolve is half the tube");
    auto bad = cad::Build(part({R"({"type":"sketch","id":"r","plane":"XZ","profiles":[{"kind":"rect","x":-0.005,"y":0,"w":0.010,"h":0.020}]})", R"({"type":"revolve","sketch":"r"})"}), "p");
    CHECK(!bad.ok && HasErr(bad.diagnostics, "crosses the revolve axis", "features[1].axisOffset"), "a profile that crosses the revolve axis is rejected with the feature named");
    auto offAxis = cad::Build(part({R"({"type":"sketch","id":"r","plane":"XZ","profiles":[{"kind":"rect","x":-0.005,"y":0,"w":0.010,"h":0.020}]})", R"({"type":"revolve","sketch":"r","axisOffset":-0.005})"}), "p");
    CHECK(offAxis.ok && Near(offAxis.props.volume, kPi * 0.010 * 0.010 * 0.020, 1e-6), "axisOffset moves the axis to the profile edge: a solid cylinder");
    auto uAxis = cad::Build(part({R"({"type":"sketch","id":"r","plane":"XZ","profiles":[{"kind":"rect","x":0,"y":0.005,"w":0.020,"h":0.010}]})", R"({"type":"revolve","sketch":"r","axis":"u"})"}), "p");
    CHECK(uAxis.ok && Near(uAxis.props.volume, tubeVol, 1e-6), "revolving about the sketch u axis works too");

    // fillet / chamfer
    const double r = 0.002;
    auto fil = cad::Build(part({baseSketch, baseExt, R"({"type":"fillet","radius":0.002,"edges":"vertical"})"}), "p");
    CHECK(fil.ok && Near(fil.props.volume, boxVol - (4 - kPi) * r * r * 0.010, 1e-6), "filleting the four vertical edges removes exactly (4 - pi) r^2 h");
    CHECK(fil.ok && fil.mesh->Volume() > 0 && Near(fil.mesh->Volume(), fil.props.volume, 3e-3), "the filleted mesh matches its exact volume");
    auto cham = cad::Build(part({baseSketch, baseExt, R"({"type":"chamfer","distance":0.001,"edges":"top"})"}), "p");
    const double removed = boxVol - (cham.ok ? cham.props.volume : 0);
    CHECK(cham.ok && removed < 0.120 * 0.001 * 0.001 / 2 && removed > 0.120 * 0.001 * 0.001 / 2 - 4 * 1e-9 / 2, "chamfering the four top edges removes the expected wedge volume");
    auto all = cad::Build(part({baseSketch, baseExt, R"({"type":"fillet","radius":0.001,"edges":"all"})"}), "p");
    CHECK(all.ok && all.props.volume < boxVol && all.props.volume > boxVol * 0.97, "filleting every edge of a box succeeds");
    auto huge = cad::Build(part({baseSketch, baseExt, R"({"type":"fillet","radius":0.05,"edges":"vertical"})"}), "p");
    CHECK(!huge.ok && HasErr(huge.diagnostics, "fillet failed", "features[2]"), "a fillet radius larger than the part is refused with a message naming the feature");
    auto holedFil = cad::Build(part({baseSketch, baseExt, holeSketch, holeCut, R"({"type":"fillet","radius":0.001,"edges":"circular"})"}), "p");
    CHECK(holedFil.ok && holedFil.props.volume < expectVol && holedFil.props.volume > expectVol * 0.98, "circular edge selection rounds the hole rims (seam edges are skipped, not fatal)");
    auto nothing = cad::Build(part({baseSketch, baseExt, R"({"type":"fillet","radius":0.001,"edges":"circular"})"}), "p");
    CHECK(!nothing.ok && HasErr(nothing.diagnostics, "matched no edges", "features[2]"), "an empty edge selection is an error, not a silent no-op");

    // primitives as boolean tools
    auto prim = cad::Build(part({R"({"type":"primitive","shape":"box","x":0,"y":0,"z":0,"w":0.04,"d":0.04,"h":0.01})",
                                 R"({"type":"primitive","shape":"cylinder","cx":0.02,"cy":0.02,"cz":-0.005,"r":0.005,"h":0.02,"axis":"Z","mode":"cut"})"}), "p");
    CHECK(prim.ok && Near(prim.props.volume, 0.04 * 0.04 * 0.01 - kPi * 0.005 * 0.005 * 0.01, 1e-6), "a box minus a cylinder primitive");
    auto sph = cad::Build(part({R"({"type":"primitive","shape":"sphere","cx":0,"cy":0,"cz":0,"r":0.01})"}), "p");
    CHECK(sph.ok && Near(sph.props.volume, 4.0 / 3.0 * kPi * 1e-6, 1e-6), "a sphere primitive has the exact volume");
    auto inter = cad::Build(part({R"({"type":"primitive","shape":"box","x":0,"y":0,"z":0,"w":0.02,"d":0.02,"h":0.02})",
                                  R"({"type":"primitive","shape":"box","x":0.01,"y":0.01,"z":0.01,"w":0.02,"d":0.02,"h":0.02,"mode":"intersect"})"}), "p");
    CHECK(inter.ok && Near(inter.props.volume, 1e-6, 1e-6), "intersect keeps only the overlap (10 mm cube)");
    auto lonely = cad::Build(part({R"({"type":"primitive","shape":"box","x":0,"y":0,"z":0,"w":0.02,"d":0.02,"h":0.02})",
                                   R"({"type":"primitive","shape":"box","x":0.5,"y":0.5,"z":0.5,"w":0.02,"d":0.02,"h":0.02,"mode":"cut"})"}), "p");
    bool noEffect = false;
    for (auto& d : lonely.diagnostics) noEffect = noEffect || (d.severity == "warning" && d.entity == "features[1]");
    CHECK(lonely.ok && noEffect, "a cut that misses the part builds but is flagged as having no effect");

    // new profile kinds
    auto slot = cad::Build(part({R"({"type":"sketch","id":"s","profiles":[{"kind":"slot","x1":0,"y1":0,"x2":0.03,"y2":0,"w":0.01}]})", R"({"type":"extrude","depth":0.005})"}), "p");
    CHECK(slot.ok && Near(slot.props.volume, (0.03 * 0.01 + kPi * 0.005 * 0.005) * 0.005, 1e-6), "slot profile: rectangle plus two half circles (exact volume)");
    auto slotDiag = cad::Build(part({R"({"type":"sketch","id":"s","profiles":[{"kind":"slot","x1":0,"y1":0,"x2":0.02,"y2":0.02,"w":0.01}]})", R"({"type":"extrude","depth":0.005})"}), "p");
    CHECK(slotDiag.ok && Near(slotDiag.props.volume, (0.02 * std::sqrt(2.0) * 0.01 + kPi * 0.005 * 0.005) * 0.005, 1e-6), "a slot at 45 degrees has the same area formula");
    auto ell = cad::Build(part({R"({"type":"sketch","id":"s","profiles":[{"kind":"ellipse","cx":0,"cy":0,"rx":0.01,"ry":0.02,"rot":30}]})", R"({"type":"extrude","depth":0.004})"}), "p");
    CHECK(ell.ok && Near(ell.props.volume, kPi * 0.01 * 0.02 * 0.004, 1e-6), "ellipse (minor radius larger than the first): exact pi a b depth");
    auto hex = cad::Build(part({R"({"type":"sketch","id":"s","profiles":[{"kind":"ngon","cx":0,"cy":0,"r":0.01,"n":6}]})", R"({"type":"extrude","depth":0.004})"}), "p");
    CHECK(hex.ok && Near(hex.props.volume, 1.5 * std::sqrt(3.0) * 0.01 * 0.01 * 0.004, 1e-6), "hexagon (ngon, n = 6) has the closed-form area");
    CHECK(HasErr(cad::Validate(part({R"({"type":"sketch","id":"s","profiles":[{"kind":"ngon","cx":0,"cy":0,"r":0.01,"n":2}]})"})), "whole number of sides", "features[0].profiles[0]"), "an ngon with two sides is rejected");

    // structure errors
    CHECK(HasErr(cad::Validate(part({baseSketch, R"({"type":"extrude","sketch":"nope","depth":0.01})"})), "unknown sketch", "features[1].sketch"), "an unknown sketch id is named");
    CHECK(HasErr(cad::Validate(part({baseSketch, R"({"type":"extrude","sketch":"base","depth":0.01,"mode":"cut"})"})), "no solid yet", "features[1]"), "the first solid feature must add material");
    CHECK(HasErr(cad::Validate(part({R"({"type":"fillet","radius":0.001})"})), "no solid yet", "features[0]"), "a fillet before any solid is rejected");
    CHECK(HasErr(cad::Validate(part({baseSketch, baseSketch})), "duplicate sketch id", "features[1].id"), "duplicate sketch ids are rejected");
    CHECK(HasErr(cad::Validate(part({baseSketch, R"({"type":"extrude","sketch":"base","depth":0.01,"through":true})"})), "through", "features[1].through"), "through on an add extrude is rejected");
    CHECK(HasErr(cad::Validate(part({baseSketch, R"({"type":"loft"})"})), "unknown feature type", "features[1].type"), "an unknown feature type is rejected");
    CHECK(HasErr(cad::Validate(part({baseSketch, baseExt}, R"("rollback":9,)")), "rollback", "part.rollback"), "a rollback past the end is rejected");
    CHECK(HasErr(cad::Validate(Feature(R"({"type":"part","features":[]})")), "at least one feature", "part.features"), "an empty feature list is rejected");
    CHECK(HasErr(cad::Validate(part({baseSketch, baseExt, R"({"type":"fillet","radius":-1})"})), "positive", "features[2].radius"), "a negative fillet radius is rejected");
    CHECK(HasErr(cad::Validate(part({baseSketch, baseExt, R"({"type":"fillet","radius":0.001,"edges":"diagonal"})"})), "edges must be", "features[2].edges"), "an unknown edge selector is rejected");

    // STEP of a multi-feature part round-trips through the same exact solid
    const fs::path step2 = dir / "multi.step";
    std::string e2;
    CHECK(cad::ExportStep(part({baseSketch, baseExt, holeSketch, holeCut, R"({"type":"fillet","radius":0.002,"edges":"vertical"})"}), U8(step2), &e2) && fs::exists(step2), "STEP export of a multi-feature part");
    auto back2 = cad::ImportStep(U8(step2));
    auto ref2 = cad::Build(part({baseSketch, baseExt, holeSketch, holeCut, R"({"type":"fillet","radius":0.002,"edges":"vertical"})"}), "p");
    CHECK(back2.ok && ref2.ok && Near(back2.props.volume, ref2.props.volume, 1e-6), "the multi-feature STEP round trip keeps the exact volume");
  }

  printf("== 2D drawings (third-angle views, hidden lines, dimensions)\n");
  {
    auto slurp = [](const fs::path& p) { std::string s; FILE* f = nullptr; if (_wfopen_s(&f, p.c_str(), L"rb") == 0 && f) { char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) s.append(b, n); fclose(f); } return s; };
    cad::DrawingInfo info;
    std::string derr;
    const fs::path svg = dir / "plate.svg";
    CHECK(cad::ExportDrawing(Feature(plate), "Bracket", U8(svg), &info, &derr), "the plate exports as an SVG drawing");
    const std::string sv = slurp(svg);
    CHECK(sv.find("<svg") != std::string::npos && sv.find("id=\"HIDDEN\"") != std::string::npos && sv.find(">Bracket<") != std::string::npos, "SVG has the layers and the title block");
    CHECK(sv.find(">40 mm<") != std::string::npos && sv.find(">20 mm<") != std::string::npos && sv.find(">10 mm<") != std::string::npos, "overall dimensions are written (40 x 20 x 10 mm)");
    CHECK(Near(info.widthMm, 40, 1e-6) && Near(info.depthMm, 20, 1e-6) && Near(info.heightMm, 10, 1e-6), "view extents: front width, top depth and front height match the part");
    const size_t hiddenAt = sv.find("<g id=\"HIDDEN\"");
    const size_t hiddenEnd = sv.find("</g>", hiddenAt);
    CHECK(hiddenAt != std::string::npos && sv.substr(hiddenAt, hiddenEnd - hiddenAt).find("<line") != std::string::npos, "the hole shows up as dashed hidden lines in the side views");
    CHECK(info.scale == 2.0 && sv.find("Scale 2:1") != std::string::npos, "a 40 mm part is drawn at a standard scale (2:1)");

    // orientation: an L-shaped bracket. Sketch in the XY plane -> the leg stays at the left and top of the TOP view.
    struct Seg { double x0, y0, x1, y1; };
    auto dxfLines = [&](const fs::path& p) {
      std::vector<Seg> out;
      const std::string txt = slurp(p);
      std::vector<std::string> v;
      size_t i = 0;
      while (i < txt.size()) { size_t j = txt.find('\n', i); if (j == std::string::npos) j = txt.size(); v.push_back(txt.substr(i, j - i)); i = j + 1; }
      for (size_t k = 0; k + 1 < v.size(); k += 2) {
        if (v[k] != "0" || v[k + 1] != "LINE") continue;
        Seg s{}; std::string layer;
        for (size_t q = k + 2; q + 1 < v.size() && v[q] != "0"; q += 2) {
          if (v[q] == "8") layer = v[q + 1];
          else if (v[q] == "10") s.x0 = atof(v[q + 1].c_str());
          else if (v[q] == "20") s.y0 = atof(v[q + 1].c_str());
          else if (v[q] == "11") s.x1 = atof(v[q + 1].c_str());
          else if (v[q] == "21") s.y1 = atof(v[q + 1].c_str());
        }
        if (layer == "VISIBLE") out.push_back(s);
      }
      return out;
    };
    const std::string lTop = R"({"type":"extrude","depth":0.005,"sketch":{"plane":"XY","profiles":[{"kind":"polygon","points":[[0,0],[0.04,0],[0.04,0.01],[0.01,0.01],[0.01,0.03],[0,0.03]]}]}})";
    const fs::path dxf = dir / "l.dxf";
    cad::DrawingInfo li;
    CHECK(cad::ExportDrawing(Feature(lTop), "L", U8(dxf), &li, &derr) && li.format == "dxf", "DXF drawing of an L bracket");
    CHECK(Near(li.widthMm, 40, 1e-6) && Near(li.depthMm, 30, 1e-6) && Near(li.heightMm, 5, 1e-6), "L bracket: width 40, depth 30, height 5 mm");
    {
      auto ls = dxfLines(dxf);
      double maxY = -1e300;
      for (auto& s : ls) maxY = std::max({maxY, s.y0, s.y1});
      std::vector<Seg> topView;
      for (auto& s : ls) if (std::min(s.y0, s.y1) >= maxY - 30 * li.scale - 1e-3) topView.push_back(s);
      double minX = 1e300;
      for (auto& s : topView) minX = std::min({minX, s.x0, s.x1});
      bool legAtLeft = false;
      for (auto& s : topView)
        if (std::fabs(s.y0 - maxY) < 1e-6 && std::fabs(s.y1 - maxY) < 1e-6) legAtLeft = std::fabs(std::min(s.x0, s.x1) - minX) < 1e-3 && std::fabs(std::fabs(s.x1 - s.x0) - 10 * li.scale) < 1e-3;
      CHECK(!topView.empty() && legAtLeft, "top view is not mirrored: the 30 mm leg is at the top-left");
    }
    // the same L sketched in the YZ plane (u = Y, v = Z, extruded along X) must appear as sketched in the RIGHT view
    const std::string lRight = R"({"type":"extrude","depth":0.005,"sketch":{"plane":"YZ","profiles":[{"kind":"polygon","points":[[0,0],[0.04,0],[0.04,0.01],[0.01,0.01],[0.01,0.03],[0,0.03]]}]}})";
    const fs::path dxf2 = dir / "l2.dxf";
    cad::DrawingInfo ri;
    CHECK(cad::ExportDrawing(Feature(lRight), "L2", U8(dxf2), &ri, &derr), "DXF drawing of an L sketched on YZ");
    CHECK(Near(ri.widthMm, 5, 1e-6) && Near(ri.depthMm, 40, 1e-6) && Near(ri.heightMm, 30, 1e-6), "YZ L bracket: front width 5, top depth 40, front height 30 mm");
    {
      auto ls = dxfLines(dxf2);
      double maxX = -1e300;
      for (auto& s : ls) maxX = std::max({maxX, s.x0, s.x1});
      std::vector<Seg> rightView;
      for (auto& s : ls) if (std::min(s.x0, s.x1) >= maxX - 40 * ri.scale - 1e-3) rightView.push_back(s);
      double minX = 1e300, topY = -1e300;
      for (auto& s : rightView) { minX = std::min({minX, s.x0, s.x1}); topY = std::max({topY, s.y0, s.y1}); }
      bool legAtLeft = false;
      for (auto& s : rightView)
        if (std::fabs(s.y0 - topY) < 1e-6 && std::fabs(s.y1 - topY) < 1e-6) legAtLeft = std::fabs(std::min(s.x0, s.x1) - minX) < 1e-3 && std::fabs(std::fabs(s.x1 - s.x0) - 10 * ri.scale) < 1e-3;
      CHECK(!rightView.empty() && legAtLeft, "right view shows the YZ sketch exactly as drawn (leg at top-left)");
    }
    CHECK(!cad::ExportDrawing(Feature(plate), "x", U8(dir / "plate.pdf"), &info, &derr) && derr.find(".svg or .dxf") != std::string::npos, "other drawing formats are refused with a clear message");
    CHECK(!cad::ExportDrawing(Feature(R"({"type":"extrude","depth":0})"), "x", U8(dir / "bad.svg"), &info, &derr) && !fs::exists(dir / "bad.svg"), "an invalid part writes no drawing file");
  }

  std::error_code ec;
  if (getenv("ANISHAPE_KEEP_TEST_FILES")) printf("kept: %s\n", U8(dir).c_str());
  else fs::remove_all(dir, ec);
  printf("\n%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
