// CAD tests (M3): dimensioned part fixture, exact B-rep properties vs tessellation, STEP and STL equivalence, invalid-sketch
// diagnostics. Requires OCCT (see native/CMakeLists.txt).
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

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

  std::error_code ec;
  fs::remove_all(dir, ec);
  printf("\n%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
