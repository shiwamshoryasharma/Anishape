#include "Cad.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include <windows.h>

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <Interface_Static.hxx>
#include <Poly_Triangulation.hxx>
#include <STEPControl_Reader.hxx>
#include <STEPControl_Writer.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax2.hxx>
#include <gp_Ax3.hxx>
#include <gp_Circ.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

namespace anishape::cad {

using core::Json;
using core::MeshAsset;
namespace fs = std::filesystem;

namespace {

constexpr double kMaxCoord = 1.0e4;  // metres; anything larger is a unit mistake, not a part

struct Profile {
  std::string kind;
  bool hole = false;
  double x = 0, y = 0, w = 0, h = 0, cx = 0, cy = 0, r = 0;
  std::vector<std::pair<double, double>> pts;
};

struct Spec {
  std::string plane = "XY";
  double offset = 0, depth = 0;
  bool symmetric = false;
  std::vector<Profile> profiles;
};

bool Num(const Json& j, double* out) {
  if (!j.IsNumber() || !std::isfinite(j.AsNumber()) || std::fabs(j.AsNumber()) > kMaxCoord) return false;
  *out = j.AsNumber();
  return true;
}

double Cross(double ax, double ay, double bx, double by) { return ax * by - ay * bx; }

bool SegmentsCross(const std::pair<double, double>& a, const std::pair<double, double>& b, const std::pair<double, double>& c, const std::pair<double, double>& d) {
  const double d1 = Cross(b.first - a.first, b.second - a.second, c.first - a.first, c.second - a.second);
  const double d2 = Cross(b.first - a.first, b.second - a.second, d.first - a.first, d.second - a.second);
  const double d3 = Cross(d.first - c.first, d.second - c.second, a.first - c.first, a.second - c.second);
  const double d4 = Cross(d.first - c.first, d.second - c.second, b.first - c.first, b.second - c.second);
  return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0)) && d1 != 0 && d2 != 0 && d3 != 0 && d4 != 0;
}

double PolyArea(const std::vector<std::pair<double, double>>& p) {
  double a = 0;
  for (size_t i = 0; i < p.size(); ++i) { const auto& u = p[i]; const auto& v = p[(i + 1) % p.size()]; a += u.first * v.second - v.first * u.second; }
  return a / 2;
}

/// Parses and validates; every problem becomes a diagnostic with the entity that caused it.
bool ParseSpec(const Json& f, Spec* out, std::vector<Diagnostic>* diags) {
  auto err = [&](const std::string& m, const std::string& e) { diags->push_back({"error", m, e}); return false; };
  if (!f.IsObject() || f["type"].AsString() != "extrude") return err("feature type must be \"extrude\"", "feature.type");
  Spec s;
  const Json& sk = f["sketch"];
  if (!sk.IsObject()) return err("feature has no sketch", "feature.sketch");
  s.plane = sk["plane"].IsString() ? sk["plane"].AsString() : "XY";
  if (s.plane != "XY" && s.plane != "XZ" && s.plane != "YZ") return err("sketch plane must be XY, XZ or YZ", "sketch.plane");
  if (sk.Has("offset") && !Num(sk["offset"], &s.offset)) return err("sketch offset must be a finite number (metres)", "sketch.offset");
  if (!Num(f["depth"], &s.depth)) return err("depth must be a finite number (metres)", "feature.depth");
  if (std::fabs(s.depth) < 1e-9) return err("extrude depth is zero: the part would have no volume", "feature.depth");
  s.symmetric = f["symmetric"].AsBool(false);
  const auto& arr = sk["profiles"].AsArray();
  if (arr.empty()) return err("the sketch has no profiles", "sketch.profiles");
  if (arr.size() > 512) return err("too many profiles (limit 512)", "sketch.profiles");
  bool ok = true, anyOuter = false;
  for (size_t i = 0; i < arr.size(); ++i) {
    const Json& p = arr[i];
    const std::string ent = "sketch.profiles[" + std::to_string(i) + "]";
    Profile pr;
    pr.kind = p["kind"].AsString();
    pr.hole = p["hole"].AsBool(false);
    if (pr.kind == "rect") {
      if (!Num(p["x"], &pr.x) || !Num(p["y"], &pr.y) || !Num(p["w"], &pr.w) || !Num(p["h"], &pr.h)) { ok = err("rect needs finite x, y, w, h", ent); continue; }
      if (pr.w <= 0 || pr.h <= 0) { ok = err("rect width and height must be positive", ent); continue; }
    } else if (pr.kind == "circle") {
      if (!Num(p["cx"], &pr.cx) || !Num(p["cy"], &pr.cy) || !Num(p["r"], &pr.r)) { ok = err("circle needs finite cx, cy, r", ent); continue; }
      if (pr.r <= 0) { ok = err("circle radius must be positive", ent); continue; }
    } else if (pr.kind == "polygon") {
      const auto& pts = p["points"].AsArray();
      if (pts.size() < 3 || pts.size() > 10000) { ok = err("a polygon needs 3 to 10000 points (an open or degenerate outline cannot form a face)", ent); continue; }
      bool good = true;
      for (const Json& q : pts) {
        double u, v;
        if (!q.IsArray() || q.AsArray().size() != 2 || !Num(q.AsArray()[0], &u) || !Num(q.AsArray()[1], &v)) { good = false; break; }
        pr.pts.emplace_back(u, v);
      }
      if (!good) { ok = err("polygon points must be [x, y] pairs of finite numbers", ent); continue; }
      if (pr.pts.front() == pr.pts.back() && pr.pts.size() > 3) pr.pts.pop_back();  // explicitly closed outline
      bool dup = false;
      for (size_t k = 0; k < pr.pts.size(); ++k) dup = dup || (std::hypot(pr.pts[k].first - pr.pts[(k + 1) % pr.pts.size()].first, pr.pts[k].second - pr.pts[(k + 1) % pr.pts.size()].second) < 1e-9);
      if (dup) { ok = err("polygon has two identical consecutive points", ent); continue; }
      bool cross = false;
      const size_t n = pr.pts.size();
      for (size_t a = 0; a < n && !cross; ++a)
        for (size_t b = a + 2; b < n && !cross; ++b) {
          if (a == 0 && b == n - 1) continue;  // adjacent through the closing edge
          cross = SegmentsCross(pr.pts[a], pr.pts[(a + 1) % n], pr.pts[b], pr.pts[(b + 1) % n]);
        }
      if (cross) { ok = err("polygon outline crosses itself (self-intersecting sketch)", ent); continue; }
      if (std::fabs(PolyArea(pr.pts)) < 1e-12) { ok = err("polygon has zero area (collinear points)", ent); continue; }
    } else {
      ok = err("unknown profile kind '" + pr.kind + "' (rect, circle, polygon)", ent);
      continue;
    }
    anyOuter = anyOuter || !pr.hole;
    s.profiles.push_back(std::move(pr));
  }
  if (!ok) return false;
  if (!anyOuter) return err("the sketch has only holes; at least one outer profile is required", "sketch.profiles");
  *out = std::move(s);
  return true;
}

gp_Ax3 PlaneAxes(const Spec& s) {
  if (s.plane == "XY") return gp_Ax3(gp_Pnt(0, 0, s.offset), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0));
  if (s.plane == "XZ") return gp_Ax3(gp_Pnt(0, s.offset, 0), gp_Dir(0, -1, 0), gp_Dir(1, 0, 0));  // normal = u x v = -Y
  return gp_Ax3(gp_Pnt(s.offset, 0, 0), gp_Dir(1, 0, 0), gp_Dir(0, 1, 0));                          // u = Y, v = Z, normal +X
}

gp_Pnt ToWorld(const gp_Ax3& ax, double u, double v) {
  gp_Vec p = gp_Vec(ax.Location().XYZ()) + gp_Vec(ax.XDirection()) * u + gp_Vec(ax.YDirection()) * v;
  return gp_Pnt(p.X(), p.Y(), p.Z());
}

TopoDS_Face FaceOf(const Profile& p, const gp_Ax3& ax) {
  TopoDS_Wire wire;
  if (p.kind == "circle") {
    gp_Ax2 a2(ToWorld(ax, p.cx, p.cy), ax.Direction(), ax.XDirection());
    wire = BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(gp_Circ(a2, p.r)).Edge()).Wire();
  } else {
    BRepBuilderAPI_MakePolygon poly;
    if (p.kind == "rect") {
      for (auto uv : {std::pair<double, double>{p.x, p.y}, {p.x + p.w, p.y}, {p.x + p.w, p.y + p.h}, {p.x, p.y + p.h}}) poly.Add(ToWorld(ax, uv.first, uv.second));
    } else {
      for (const auto& uv : p.pts) poly.Add(ToWorld(ax, uv.first, uv.second));
    }
    poly.Close();
    wire = poly.Wire();
  }
  return BRepBuilderAPI_MakeFace(gp_Pln(ax), wire).Face();
}

TopoDS_Shape Prism(const TopoDS_Face& f, const gp_Ax3& ax, double depth, bool symmetric, double extra = 0) {
  const gp_Vec n(ax.Direction());
  const double d = std::fabs(depth);
  const double dir = depth < 0 ? -1.0 : 1.0;
  TopoDS_Shape face = f;
  double len = d;
  if (symmetric) {
    gp_Trsf t;
    t.SetTranslation(n * (-dir * d / 2));
    face = BRepBuilderAPI_Transform(f, t, true).Shape();
  }
  if (extra > 0) {  // holes: start a little before and end a little after so the cut is clean
    gp_Trsf t;
    t.SetTranslation(n * (-dir * extra));
    face = BRepBuilderAPI_Transform(face, t, true).Shape();
    len += 2 * extra;
  }
  return BRepPrimAPI_MakePrism(face, n * (dir * len)).Shape();
}

struct Built {
  TopoDS_Shape shape;
  std::vector<Diagnostic> diags;
  bool ok = false;
};

Built BuildShape(const Spec& s) {
  Built b;
  const gp_Ax3 ax = PlaneAxes(s);
  TopoDS_Shape solid;
  bool first = true;
  for (const auto& p : s.profiles) {
    if (p.hole) continue;
    TopoDS_Shape pr = Prism(FaceOf(p, ax), ax, s.depth, s.symmetric);
    if (first) { solid = pr; first = false; }
    else {
      BRepAlgoAPI_Fuse fuse(solid, pr);
      if (!fuse.IsDone()) { b.diags.push_back({"error", "could not merge overlapping outer profiles", "sketch.profiles"}); return b; }
      solid = fuse.Shape();
    }
  }
  GProp_GProps before;
  BRepGProp::VolumeProperties(solid, before);
  for (size_t i = 0; i < s.profiles.size(); ++i) {
    const auto& p = s.profiles[i];
    if (!p.hole) continue;
    const std::string ent = "sketch.profiles[" + std::to_string(i) + "]";
    BRepAlgoAPI_Cut cut(solid, Prism(FaceOf(p, ax), ax, s.depth, s.symmetric, std::max(1e-4, std::fabs(s.depth) * 0.1)));
    if (!cut.IsDone()) { b.diags.push_back({"error", "the hole could not be cut", ent}); return b; }
    GProp_GProps after;
    BRepGProp::VolumeProperties(cut.Shape(), after);
    if (std::fabs(after.Mass() - before.Mass()) < 1e-15) b.diags.push_back({"warning", "this hole does not intersect the part and has no effect", ent});
    solid = cut.Shape();
    before = after;
  }
  BRepCheck_Analyzer chk(solid);
  if (!chk.IsValid()) { b.diags.push_back({"error", "the resulting solid failed the OCCT validity check", "feature"}); return b; }
  GProp_GProps vp;
  BRepGProp::VolumeProperties(solid, vp);
  if (vp.Mass() < 1e-15) { b.diags.push_back({"error", "the result has no volume", "feature"}); return b; }
  b.shape = solid;
  b.ok = true;
  return b;
}

PartProps PropsOf(const TopoDS_Shape& s) {
  PartProps p;
  GProp_GProps v, a;
  BRepGProp::VolumeProperties(s, v);
  BRepGProp::SurfaceProperties(s, a);
  p.volume = v.Mass();
  p.area = a.Mass();
  Bnd_Box box;
  BRepBndLib::AddOptimal(s, box, false, false);
  double x0, y0, z0, x1, y1, z1;
  box.Get(x0, y0, z0, x1, y1, z1);
  p.boundsMin[0] = x0; p.boundsMin[1] = y0; p.boundsMin[2] = z0;
  p.boundsMax[0] = x1; p.boundsMax[1] = y1; p.boundsMax[2] = z1;
  return p;
}

/// Tessellates every face of `shape` (units: metres). One vertex set per face keeps hard edges crisp.
bool Tessellate(const TopoDS_Shape& shape, const std::string& name, MeshAsset* out, std::string* err) {
  Bnd_Box box;
  BRepBndLib::AddOptimal(shape, box, false, false);
  double x0, y0, z0, x1, y1, z1;
  box.Get(x0, y0, z0, x1, y1, z1);
  const double diag = std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0) + (z1 - z0) * (z1 - z0));
  BRepMesh_IncrementalMesh mesher(shape, std::max(1e-7, diag * 1e-3), false, 0.35, true);
  (void)mesher;
  MeshAsset a;
  for (TopExp_Explorer ex(shape, TopAbs_FACE); ex.More(); ex.Next()) {
    const TopoDS_Face face = TopoDS::Face(ex.Current());
    TopLoc_Location loc;
    Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(face, loc);
    if (tri.IsNull()) continue;
    const uint32_t base = (uint32_t)(a.positions.size() / 3);
    for (int i = 1; i <= tri->NbNodes(); ++i) {
      const gp_Pnt p = tri->Node(i).Transformed(loc.Transformation());
      a.positions.push_back((float)p.X());
      a.positions.push_back((float)p.Y());
      a.positions.push_back((float)p.Z());
    }
    const bool rev = face.Orientation() == TopAbs_REVERSED;
    for (int i = 1; i <= tri->NbTriangles(); ++i) {
      int n1, n2, n3;
      tri->Triangle(i).Get(n1, n2, n3);
      if (rev) std::swap(n2, n3);
      a.indices.push_back(base + (uint32_t)n1 - 1);
      a.indices.push_back(base + (uint32_t)n2 - 1);
      a.indices.push_back(base + (uint32_t)n3 - 1);
    }
  }
  if (a.indices.empty()) { if (err) *err = "tessellation produced no triangles"; return false; }
  a.name = name;
  a.sourceFormat = "brep";
  core::MeshMaterial m;
  m.name = "steel";
  m.color[0] = 0.62; m.color[1] = 0.66; m.color[2] = 0.72;
  m.metallic = 0.6; m.roughness = 0.4;
  a.materials.push_back(m);
  if (!a.Finalize(err)) return false;
  *out = std::move(a);
  return true;
}

fs::path P(const std::string& u8) { return fs::path(std::u8string(u8.begin(), u8.end())); }
std::wstring W(const std::string& u8) { return P(u8).wstring(); }

/// OCCT's file functions take narrow (ANSI) paths, which cannot hold every Unicode name, so all STEP I/O goes through a
/// temporary file with an ASCII name that is copied to / from the real location.
struct TempFile {
  fs::path path;
  explicit TempFile(const char* ext) {
    static int counter = 0;
    path = fs::temp_directory_path() / ("anishape-occt-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(++counter) + ext);
  }
  ~TempFile() { std::error_code ec; fs::remove(path, ec); }
};

}  // namespace

std::vector<Diagnostic> Validate(const Json& feature) {
  std::vector<Diagnostic> d;
  Spec s;
  ParseSpec(feature, &s, &d);
  return d;
}

BuildResult Build(const Json& feature, const std::string& name) {
  BuildResult r;
  Spec s;
  if (!ParseSpec(feature, &s, &r.diagnostics)) return r;
  try {
    Built b = BuildShape(s);
    for (auto& d : b.diags) r.diagnostics.push_back(d);
    if (!b.ok) return r;
    std::string err;
    auto mesh = std::make_shared<MeshAsset>();
    if (!Tessellate(b.shape, name, mesh.get(), &err)) { r.diagnostics.push_back({"error", err, "feature"}); return r; }
    r.mesh = std::move(mesh);
    r.props = PropsOf(b.shape);
    r.ok = true;
  } catch (const Standard_Failure& e) {
    r.diagnostics.push_back({"error", std::string("geometry kernel error: ") + e.what(), "feature"});
  }
  return r;
}

bool ExportStep(const Json& feature, const std::string& path, std::string* err) {
  std::vector<Diagnostic> d;
  Spec s;
  if (!ParseSpec(feature, &s, &d)) { if (err) *err = d.empty() ? "invalid feature" : d[0].message; return false; }
  try {
    Built b = BuildShape(s);
    if (!b.ok) { if (err) *err = b.diags.empty() ? "build failed" : b.diags.back().message; return false; }
    gp_Trsf toMm;
    toMm.SetScaleFactor(1000.0);
    TopoDS_Shape mm = BRepBuilderAPI_Transform(b.shape, toMm, true).Shape();
    Interface_Static::SetCVal("write.step.unit", "MM");
    STEPControl_Writer w;
    if (w.Transfer(mm, STEPControl_AsIs) != IFSelect_RetDone) { if (err) *err = "STEP transfer failed"; return false; }
    TempFile tmp(".stp");
    if (w.Write(tmp.path.string().c_str()) != IFSelect_RetDone) { if (err) *err = "STEP write failed"; return false; }
    std::error_code ec;
    fs::copy_file(tmp.path, P(path), fs::copy_options::overwrite_existing, ec);
    if (ec) { if (err) *err = "cannot write " + path + ": " + ec.message(); return false; }
    return true;
  } catch (const Standard_Failure& e) {
    if (err) *err = std::string("geometry kernel error: ") + e.what();
    return false;
  }
}

BuildResult ImportStep(const std::string& path) {
  BuildResult r;
  try {
    Interface_Static::SetCVal("xstep.cascade.unit", "MM");
    STEPControl_Reader rd;
    std::error_code ec;
    if (!fs::exists(P(path), ec)) { r.diagnostics.push_back({"error", "file not found", "path"}); return r; }
    if (fs::file_size(P(path), ec) > (512ull << 20)) { r.diagnostics.push_back({"error", "STEP file is larger than 512 MiB", "path"}); return r; }
    TempFile tmp(".stp");
    fs::copy_file(P(path), tmp.path, fs::copy_options::overwrite_existing, ec);
    if (ec) { r.diagnostics.push_back({"error", "cannot read the file: " + ec.message(), "path"}); return r; }
    if (rd.ReadFile(tmp.path.string().c_str()) != IFSelect_RetDone) { r.diagnostics.push_back({"error", "not a readable STEP file", "path"}); return r; }
    if (rd.TransferRoots() <= 0) { r.diagnostics.push_back({"error", "the STEP file contains no transferable shapes", "path"}); return r; }
    TopoDS_Shape shape = rd.OneShape();
    if (shape.IsNull()) { r.diagnostics.push_back({"error", "the STEP file produced an empty shape", "path"}); return r; }
    gp_Trsf toM;
    toM.SetScaleFactor(0.001);  // the reader converts to the xstep.cascade.unit above (millimetres)
    TopoDS_Shape m = BRepBuilderAPI_Transform(shape, toM, true).Shape();
    std::string err;
    auto mesh = std::make_shared<MeshAsset>();
    if (!Tessellate(m, fs::path(W(path)).stem().string(), mesh.get(), &err)) { r.diagnostics.push_back({"error", err, "path"}); return r; }
    mesh->sourceFormat = "step";
    mesh->sourceFile = fs::path(W(path)).filename().string();
    if (!mesh->Finalize(&err)) { r.diagnostics.push_back({"error", err, "path"}); return r; }
    r.mesh = std::move(mesh);
    r.props = PropsOf(m);
    r.ok = true;
  } catch (const Standard_Failure& e) {
    r.diagnostics.push_back({"error", std::string("STEP reader error: ") + e.what(), "path"});
  }
  return r;
}

bool ExportStl(const MeshAsset& m, const std::string& path, double unitScale, std::string* err) {
  FILE* f = nullptr;
  if (_wfopen_s(&f, W(path).c_str(), L"wb") != 0 || !f) { if (err) *err = "cannot create " + path; return false; }
  char header[80] = {};
  snprintf(header, sizeof(header), "Anishape binary STL, unit scale %g", unitScale);
  fwrite(header, 1, 80, f);
  const uint32_t n = (uint32_t)m.TriangleCount();
  fwrite(&n, 4, 1, f);
  for (uint32_t t = 0; t < n; ++t) {
    float rec[12] = {};
    const float* p[3] = {&m.positions[m.indices[t * 3] * 3], &m.positions[m.indices[t * 3 + 1] * 3], &m.positions[m.indices[t * 3 + 2] * 3]};
    const double e1[3] = {p[1][0] - (double)p[0][0], p[1][1] - (double)p[0][1], p[1][2] - (double)p[0][2]}, e2[3] = {p[2][0] - (double)p[0][0], p[2][1] - (double)p[0][1], p[2][2] - (double)p[0][2]};
    double nx = e1[1] * e2[2] - e1[2] * e2[1], ny = e1[2] * e2[0] - e1[0] * e2[2], nz = e1[0] * e2[1] - e1[1] * e2[0];
    const double l = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (l > 0) { nx /= l; ny /= l; nz /= l; }
    rec[0] = (float)nx; rec[1] = (float)ny; rec[2] = (float)nz;
    for (int k = 0; k < 3; ++k) for (int c = 0; c < 3; ++c) rec[3 + k * 3 + c] = (float)(p[k][c] * unitScale);
    fwrite(rec, 4, 12, f);
    const uint16_t attr = 0;
    fwrite(&attr, 2, 1, f);
  }
  const bool ok = fflush(f) == 0;
  fclose(f);
  if (!ok && err) *err = "write failed";
  return ok;
}

}  // namespace anishape::cad
