#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "Cad.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <vector>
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
#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <GCPnts_QuasiUniformDeflection.hxx>
#include <GeomAbs_CurveType.hxx>
#include <HLRAlgo_Projector.hxx>
#include <HLRBRep_Algo.hxx>
#include <HLRBRep_HLRToShape.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax1.hxx>
#include <gp_Elips.hxx>

namespace anishape::cad {

using core::Json;
using core::MeshAsset;
namespace fs = std::filesystem;

namespace {

constexpr double kMaxCoord = 1.0e4;  // metres; anything larger is a unit mistake, not a part

PartProps PropsOf(const TopoDS_Shape& s);

constexpr double kPi = 3.14159265358979323846;

struct Profile {
  std::string kind;  // rect | circle | polygon | slot | ellipse   (ngon is expanded to a polygon while parsing)
  bool hole = false;
  double x = 0, y = 0, w = 0, h = 0, cx = 0, cy = 0, r = 0;
  double x2 = 0, y2 = 0, ry = 0, rot = 0;  // slot end centre / ellipse minor radius and rotation (radians)
  std::vector<std::pair<double, double>> pts;
};

/// One sketch: a plane, an offset along its normal and the profiles drawn on it. `pfx` / `owner` only name entities in diagnostics.
struct Spec {
  std::string plane = "XY";
  double offset = 0, depth = 0;
  bool symmetric = false;
  std::vector<Profile> profiles;
  std::string pfx = "sketch.", owner = "feature";
};

struct Feature {
  std::string type;  // sketch | extrude | revolve | fillet | chamfer | primitive
  std::string id, mode = "add", sketchId, shape, axis = "v";
  bool suppressed = false, symmetric = false, through = false;
  Spec sk;
  double depth = 0, angle = 2 * kPi, axisOffset = 0, size = 0;
  std::vector<std::string> edges;
  std::vector<double> n;  // primitive numbers: box x y z w d h | cylinder cx cy cz r h | sphere cx cy cz r
};

struct Part {
  std::vector<Feature> features;
  int rollback = -1;  // apply only the first N features; -1 = all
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

/// Parses one profile; the problem (if any) becomes a diagnostic that names `ent`.
bool ParseProfile(const Json& p, const std::string& ent, Profile* out, std::vector<Diagnostic>* diags) {
  auto err = [&](const std::string& m) { diags->push_back({"error", m, ent}); return false; };
  Profile pr;
  pr.kind = p["kind"].AsString();
  pr.hole = p["hole"].AsBool(false);
  if (pr.kind == "rect") {
    if (!Num(p["x"], &pr.x) || !Num(p["y"], &pr.y) || !Num(p["w"], &pr.w) || !Num(p["h"], &pr.h)) return err("rect needs finite x, y, w, h");
    if (pr.w <= 0 || pr.h <= 0) return err("rect width and height must be positive");
  } else if (pr.kind == "circle") {
    if (!Num(p["cx"], &pr.cx) || !Num(p["cy"], &pr.cy) || !Num(p["r"], &pr.r)) return err("circle needs finite cx, cy, r");
    if (pr.r <= 0) return err("circle radius must be positive");
  } else if (pr.kind == "ellipse") {
    double rotDeg = 0;
    if (!Num(p["cx"], &pr.cx) || !Num(p["cy"], &pr.cy) || !Num(p["rx"], &pr.r) || !Num(p["ry"], &pr.ry)) return err("ellipse needs finite cx, cy, rx, ry");
    if (p.Has("rot") && !Num(p["rot"], &rotDeg)) return err("ellipse rot must be a finite angle in degrees");
    if (pr.r <= 0 || pr.ry <= 0) return err("ellipse radii must be positive");
    pr.rot = rotDeg * kPi / 180;
  } else if (pr.kind == "slot") {
    if (!Num(p["x1"], &pr.x) || !Num(p["y1"], &pr.y) || !Num(p["x2"], &pr.x2) || !Num(p["y2"], &pr.y2) || !Num(p["w"], &pr.w)) return err("slot needs finite x1, y1, x2, y2 (end centres) and w (width)");
    if (pr.w <= 0) return err("slot width must be positive");
    if (std::hypot(pr.x2 - pr.x, pr.y2 - pr.y) < 1e-9) return err("slot end centres coincide: use a circle instead");
  } else if (pr.kind == "ngon") {
    double n = 0, rotDeg = 0;
    if (!Num(p["cx"], &pr.cx) || !Num(p["cy"], &pr.cy) || !Num(p["r"], &pr.r) || !Num(p["n"], &n)) return err("ngon needs finite cx, cy, r (circumradius) and n (side count)");
    if (p.Has("rot") && !Num(p["rot"], &rotDeg)) return err("ngon rot must be a finite angle in degrees");
    if (pr.r <= 0) return err("ngon radius must be positive");
    if (n < 3 || n > 256 || n != std::floor(n)) return err("ngon needs a whole number of sides from 3 to 256");
    pr.kind = "polygon";
    for (int k = 0; k < (int)n; ++k) {
      const double a = (rotDeg + 360.0 * k / n) * kPi / 180;
      pr.pts.emplace_back(pr.cx + pr.r * std::cos(a), pr.cy + pr.r * std::sin(a));
    }
  } else if (pr.kind == "polygon") {
    const auto& pts = p["points"].AsArray();
    if (pts.size() < 3 || pts.size() > 10000) return err("a polygon needs 3 to 10000 points (an open or degenerate outline cannot form a face)");
    for (const Json& q : pts) {
      double u, v;
      if (!q.IsArray() || q.AsArray().size() != 2 || !Num(q.AsArray()[0], &u) || !Num(q.AsArray()[1], &v)) return err("polygon points must be [x, y] pairs of finite numbers");
      pr.pts.emplace_back(u, v);
    }
    if (pr.pts.front() == pr.pts.back() && pr.pts.size() > 3) pr.pts.pop_back();  // explicitly closed outline
    bool dup = false;
    for (size_t k = 0; k < pr.pts.size(); ++k) dup = dup || (std::hypot(pr.pts[k].first - pr.pts[(k + 1) % pr.pts.size()].first, pr.pts[k].second - pr.pts[(k + 1) % pr.pts.size()].second) < 1e-9);
    if (dup) return err("polygon has two identical consecutive points");
    bool cross = false;
    const size_t n = pr.pts.size();
    for (size_t a = 0; a < n && !cross; ++a)
      for (size_t b = a + 2; b < n && !cross; ++b) {
        if (a == 0 && b == n - 1) continue;  // adjacent through the closing edge
        cross = SegmentsCross(pr.pts[a], pr.pts[(a + 1) % n], pr.pts[b], pr.pts[(b + 1) % n]);
      }
    if (cross) return err("polygon outline crosses itself (self-intersecting sketch)");
    if (std::fabs(PolyArea(pr.pts)) < 1e-12) return err("polygon has zero area (collinear points)");
  } else {
    return err("unknown profile kind '" + pr.kind + "' (rect, circle, ellipse, slot, ngon, polygon)");
  }
  *out = std::move(pr);
  return true;
}

/// `sk` carries plane / offset / profiles. Every problem is reported with `pfx` + the field, e.g. "sketch.profiles[1]".
bool ParseSketch(const Json& sk, const std::string& pfx, const std::string& owner, Spec* out, std::vector<Diagnostic>* diags) {
  auto err = [&](const std::string& m, const std::string& e) { diags->push_back({"error", m, pfx + e}); return false; };
  Spec s;
  s.pfx = pfx;
  s.owner = owner;
  s.plane = sk["plane"].IsString() ? sk["plane"].AsString() : "XY";
  if (s.plane != "XY" && s.plane != "XZ" && s.plane != "YZ") return err("sketch plane must be XY, XZ or YZ", "plane");
  if (sk.Has("offset") && !Num(sk["offset"], &s.offset)) return err("sketch offset must be a finite number (metres)", "offset");
  const auto& arr = sk["profiles"].AsArray();
  if (arr.empty()) return err("the sketch has no profiles", "profiles");
  if (arr.size() > 512) return err("too many profiles (limit 512)", "profiles");
  bool ok = true, anyOuter = false;
  for (size_t i = 0; i < arr.size(); ++i) {
    Profile pr;
    if (!ParseProfile(arr[i], pfx + "profiles[" + std::to_string(i) + "]", &pr, diags)) { ok = false; continue; }
    anyOuter = anyOuter || !pr.hole;
    s.profiles.push_back(std::move(pr));
  }
  if (!ok) return false;
  if (!anyOuter) return err("the sketch has only holes; at least one outer profile is required", "profiles");
  *out = std::move(s);
  return true;
}

bool ParseEdges(const Json& j, std::vector<std::string>* out) {
  out->clear();
  if (j.IsNull()) { out->push_back("all"); return true; }
  std::vector<std::string> raw;
  if (j.IsString()) raw.push_back(j.AsString());
  else if (j.IsArray()) for (const Json& e : j.AsArray()) { if (!e.IsString()) return false; raw.push_back(e.AsString()); }
  else return false;
  for (const auto& s : raw) {
    if (s != "all" && s != "vertical" && s != "top" && s != "bottom" && s != "circular" && s != "x" && s != "y" && s != "z") return false;
    out->push_back(s);
  }
  return !out->empty();
}

constexpr int kMaxFeatures = 200;

bool ParseFeature(const Json& j, int index, const std::vector<Feature>& done, Feature* out, std::vector<Diagnostic>* diags) {
  const std::string owner = "features[" + std::to_string(index) + "]";
  auto err = [&](const std::string& m, const std::string& e = "") { diags->push_back({"error", m, e.empty() ? owner : owner + "." + e}); return false; };
  if (!j.IsObject()) return err("a feature must be an object");
  Feature f;
  f.type = j["type"].AsString();
  f.suppressed = j["suppressed"].AsBool(false);
  f.mode = j["mode"].IsString() ? j["mode"].AsString() : "add";
  if (f.mode != "add" && f.mode != "cut" && f.mode != "intersect") return err("mode must be add, cut or intersect", "mode");

  const auto sketchFor = [&]() {  // inline object, the id of an earlier sketch feature, or (omitted) the latest one
    const Json& s = j["sketch"];
    if (s.IsObject()) return ParseSketch(s, owner + ".sketch.", owner, &f.sk, diags);
    std::string id;
    if (s.IsString()) id = s.AsString();
    else if (s.IsNull()) { for (auto it = done.rbegin(); it != done.rend(); ++it) if (it->type == "sketch") { id = it->id; break; } }
    else return err("sketch must be a sketch id or an inline sketch object", "sketch");
    if (id.empty()) return err("no sketch to use: add a sketch feature first", "sketch");
    for (const auto& d : done) if (d.type == "sketch" && d.id == id) { f.sk = d.sk; f.sketchId = id; return true; }
    return err("unknown sketch '" + id + "' (a sketch must come earlier in the list)", "sketch");
  };

  if (f.type == "sketch") {
    f.id = j["id"].AsString();
    if (f.id.empty()) return err("a sketch feature needs an id that extrude / revolve can refer to", "id");
    for (const auto& d : done) if (d.type == "sketch" && d.id == f.id) return err("duplicate sketch id '" + f.id + "'", "id");
    if (!ParseSketch(j, owner + ".", owner, &f.sk, diags)) return false;
  } else if (f.type == "extrude") {
    if (!sketchFor()) return false;
    f.through = j["through"].AsBool(false);
    f.symmetric = j["symmetric"].AsBool(false);
    if (f.through && f.mode == "add") return err("\"through\" only makes sense for cut or intersect", "through");
    if (!f.through) {
      if (!Num(j["depth"], &f.depth)) return err("depth must be a finite number (metres)", "depth");
      if (std::fabs(f.depth) < 1e-9) return err("extrude depth is zero: the feature would have no volume", "depth");
    }
    f.sk.depth = f.depth;
    f.sk.symmetric = f.symmetric;
  } else if (f.type == "revolve") {
    if (!sketchFor()) return false;
    double deg = 360;
    if (j.Has("angle") && !Num(j["angle"], &deg)) return err("angle must be a finite number of degrees", "angle");
    if (deg <= 0 || deg > 360) return err("revolve angle must be above 0 and at most 360 degrees", "angle");
    f.angle = deg * kPi / 180;
    f.axis = j["axis"].IsString() ? j["axis"].AsString() : "v";
    if (f.axis != "u" && f.axis != "v") return err("axis must be \"u\" or \"v\" (a sketch axis)", "axis");
    if (j.Has("axisOffset") && !Num(j["axisOffset"], &f.axisOffset)) return err("axisOffset must be a finite number (metres)", "axisOffset");
    // every outline must stay on one side of the axis, otherwise the swept solid intersects itself
    double lo = 1e300, hi = -1e300;
    for (const auto& p : f.sk.profiles) {
      if (p.hole) continue;
      const bool alongU = f.axis == "u";  // axis along u -> the perpendicular coordinate is v
      double a = 0, b = 0;
      if (p.kind == "rect") { a = alongU ? p.y : p.x; b = a + (alongU ? p.h : p.w); }
      else if (p.kind == "circle") { a = (alongU ? p.cy : p.cx) - p.r; b = a + 2 * p.r; }
      else if (p.kind == "ellipse") {
        const double c = std::cos(p.rot), s = std::sin(p.rot);
        const double half = alongU ? std::sqrt(p.r * p.r * s * s + p.ry * p.ry * c * c) : std::sqrt(p.r * p.r * c * c + p.ry * p.ry * s * s);
        a = (alongU ? p.cy : p.cx) - half; b = a + 2 * half;
      } else if (p.kind == "slot") {
        a = std::min(alongU ? p.y : p.x, alongU ? p.y2 : p.x2) - p.w / 2;
        b = std::max(alongU ? p.y : p.x, alongU ? p.y2 : p.x2) + p.w / 2;
      } else { a = 1e300; b = -1e300; for (const auto& q : p.pts) { const double v = alongU ? q.second : q.first; a = std::min(a, v); b = std::max(b, v); } }
      lo = std::min(lo, a); hi = std::max(hi, b);
    }
    if (lo < f.axisOffset - 1e-9 && hi > f.axisOffset + 1e-9) return err("the profile crosses the revolve axis; keep it on one side (or move axisOffset)", "axisOffset");
  } else if (f.type == "fillet" || f.type == "chamfer") {
    const char* key = f.type == "fillet" ? "radius" : "distance";
    if (!Num(j[key], &f.size) || f.size <= 0) return err(std::string(key) + " must be a positive finite number (metres)", key);
    if (!ParseEdges(j["edges"], &f.edges)) return err("edges must be all, vertical, top, bottom, circular, x, y, z (or a list of those)", "edges");
  } else if (f.type == "primitive") {
    f.shape = j["shape"].AsString();
    const std::vector<const char*> keys = f.shape == "box" ? std::vector<const char*>{"x", "y", "z", "w", "d", "h"}
                                        : f.shape == "cylinder" ? std::vector<const char*>{"cx", "cy", "cz", "r", "h"}
                                        : f.shape == "sphere" ? std::vector<const char*>{"cx", "cy", "cz", "r"} : std::vector<const char*>{};
    if (keys.empty()) return err("primitive shape must be box, cylinder or sphere", "shape");
    for (const char* k : keys) {
      double v;
      if (!Num(j[k], &v)) return err(std::string("primitive needs a finite '") + k + "'", k);
      f.n.push_back(v);
    }
    if (f.shape == "box" && (f.n[3] <= 0 || f.n[4] <= 0 || f.n[5] <= 0)) return err("box w, d, h must be positive");
    if (f.shape == "cylinder" && (f.n[3] <= 0 || f.n[4] <= 0)) return err("cylinder r and h must be positive");
    if (f.shape == "sphere" && f.n[3] <= 0) return err("sphere r must be positive", "r");
    if (f.shape == "cylinder") {
      f.axis = j["axis"].IsString() ? j["axis"].AsString() : "Z";
      if (f.axis != "X" && f.axis != "Y" && f.axis != "Z") return err("cylinder axis must be X, Y or Z", "axis");
    }
  } else {
    return err("unknown feature type '" + f.type + "' (sketch, extrude, revolve, fillet, chamfer, primitive)", "type");
  }
  *out = std::move(f);
  return true;
}

bool ParsePart(const Json& j, Part* out, std::vector<Diagnostic>* diags) {
  const auto& arr = j["features"].AsArray();
  if (arr.empty()) { diags->push_back({"error", "a part needs at least one feature", "part.features"}); return false; }
  if ((int)arr.size() > kMaxFeatures) { diags->push_back({"error", "too many features (limit 200)", "part.features"}); return false; }
  Part p;
  if (j.Has("rollback")) {
    const Json& r = j["rollback"];
    if (!r.IsNumber() || r.AsNumber() != std::floor(r.AsNumber()) || r.AsNumber() < 0 || r.AsNumber() > (double)arr.size()) {
      diags->push_back({"error", "rollback must be a whole number from 0 to the feature count", "part.rollback"});
      return false;
    }
    p.rollback = (int)r.AsNumber();
  }
  bool ok = true;
  for (size_t i = 0; i < arr.size(); ++i) {
    Feature f;
    if (!ParseFeature(arr[i], (int)i, p.features, &f, diags)) { ok = false; break; }  // later features may depend on this one
    p.features.push_back(std::move(f));
  }
  if (!ok) return false;
  // the first solid feature has to add material; features that act on a solid need one
  bool have = false;
  const int lim = p.rollback < 0 ? (int)p.features.size() : p.rollback;
  for (int i = 0; i < lim; ++i) {
    const Feature& f = p.features[i];
    if (f.suppressed || f.type == "sketch") continue;
    if (!have && (f.mode != "add" || f.type == "fillet" || f.type == "chamfer")) {
      diags->push_back({"error", "there is no solid yet: the first feature that builds geometry must add material", "features[" + std::to_string(i) + "]"});
      return false;
    }
    have = true;
  }
  *out = std::move(p);
  return true;
}

/// A bare {"type":"extrude"} is the one-feature special case of a part, so both share one build path.
bool Parse(const Json& f, Part* out, std::vector<Diagnostic>* diags) {
  if (f.IsObject() && f["type"].AsString() == "part") return ParsePart(f, out, diags);
  if (!f.IsObject() || f["type"].AsString() != "extrude") { diags->push_back({"error", "feature type must be \"extrude\" or \"part\"", "feature.type"}); return false; }
  Feature e;
  e.type = "extrude";
  if (!f["sketch"].IsObject()) { diags->push_back({"error", "feature has no sketch", "feature.sketch"}); return false; }
  if (!ParseSketch(f["sketch"], "sketch.", "feature", &e.sk, diags)) return false;
  if (!Num(f["depth"], &e.depth)) { diags->push_back({"error", "depth must be a finite number (metres)", "feature.depth"}); return false; }
  if (std::fabs(e.depth) < 1e-9) { diags->push_back({"error", "extrude depth is zero: the part would have no volume", "feature.depth"}); return false; }
  e.symmetric = f["symmetric"].AsBool(false);
  e.sk.depth = e.depth;
  e.sk.symmetric = e.symmetric;
  out->features.push_back(std::move(e));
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
  } else if (p.kind == "ellipse") {
    double a = p.r, b = p.ry, th = p.rot;
    if (b > a) { std::swap(a, b); th += kPi / 2; }  // gp_Elips wants the major radius first
    const gp_Vec xd = gp_Vec(ax.XDirection()) * std::cos(th) + gp_Vec(ax.YDirection()) * std::sin(th);
    gp_Ax2 a2(ToWorld(ax, p.cx, p.cy), ax.Direction(), gp_Dir(xd));
    wire = BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(gp_Elips(a2, a, b)).Edge()).Wire();
  } else if (p.kind == "slot") {  // two straight sides and two half-circle ends, walked counter-clockwise
    const double L = std::hypot(p.x2 - p.x, p.y2 - p.y), ux = (p.x2 - p.x) / L, uy = (p.y2 - p.y) / L, r = p.w / 2;
    const double nx = -uy * r, ny = ux * r;
    const gp_Pnt b1 = ToWorld(ax, p.x - nx, p.y - ny), b2 = ToWorld(ax, p.x2 - nx, p.y2 - ny);
    const gp_Pnt t2 = ToWorld(ax, p.x2 + nx, p.y2 + ny), t1 = ToWorld(ax, p.x + nx, p.y + ny);
    const gp_Circ end2(gp_Ax2(ToWorld(ax, p.x2, p.y2), ax.Direction(), ax.XDirection()), r);
    const gp_Circ end1(gp_Ax2(ToWorld(ax, p.x, p.y), ax.Direction(), ax.XDirection()), r);
    BRepBuilderAPI_MakeWire mw;
    mw.Add(BRepBuilderAPI_MakeEdge(b1, b2).Edge());
    mw.Add(BRepBuilderAPI_MakeEdge(end2, b2, t2).Edge());
    mw.Add(BRepBuilderAPI_MakeEdge(t2, t1).Edge());
    mw.Add(BRepBuilderAPI_MakeEdge(end1, t1, b1).Edge());
    wire = mw.Wire();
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

bool Valid(const TopoDS_Shape& s) { return BRepCheck_Analyzer(s).IsValid(); }
double VolumeOf(const TopoDS_Shape& s) { GProp_GProps g; BRepGProp::VolumeProperties(s, g); return g.Mass(); }

/// Sweeps every outer profile of a sketch (extrude or revolve), fuses them, then cuts the hole profiles out.
template <class Sweep>
Built SketchSolid(const Spec& s, Sweep sweep) {
  Built b;
  const gp_Ax3 ax = PlaneAxes(s);
  TopoDS_Shape solid;
  bool first = true;
  for (const auto& p : s.profiles) {
    if (p.hole) continue;
    TopoDS_Shape pr = sweep(FaceOf(p, ax), ax, false);
    if (first) { solid = pr; first = false; }
    else {
      BRepAlgoAPI_Fuse fuse(solid, pr);
      if (!fuse.IsDone()) { b.diags.push_back({"error", "could not merge overlapping outer profiles", s.pfx + "profiles"}); return b; }
      solid = fuse.Shape();
    }
  }
  double before = VolumeOf(solid);
  for (size_t i = 0; i < s.profiles.size(); ++i) {
    const auto& p = s.profiles[i];
    if (!p.hole) continue;
    const std::string ent = s.pfx + "profiles[" + std::to_string(i) + "]";
    BRepAlgoAPI_Cut cut(solid, sweep(FaceOf(p, ax), ax, true));
    if (!cut.IsDone()) { b.diags.push_back({"error", "the hole could not be cut", ent}); return b; }
    const double after = VolumeOf(cut.Shape());
    if (std::fabs(after - before) < 1e-15) b.diags.push_back({"warning", "this hole does not intersect the part and has no effect", ent});
    solid = cut.Shape();
    before = after;
  }
  if (!Valid(solid)) { b.diags.push_back({"error", "the resulting solid failed the OCCT validity check", s.owner}); return b; }
  if (VolumeOf(solid) < 1e-15) { b.diags.push_back({"error", "the result has no volume", s.owner}); return b; }
  b.shape = solid;
  b.ok = true;
  return b;
}

/// Edges chosen by selector words; seam edges of cylinders and cones are never offered because they cannot be rounded.
std::vector<TopoDS_Edge> SelectEdges(const TopoDS_Shape& shape, const std::vector<std::string>& sel) {
  std::vector<TopoDS_Shape> seams;
  for (TopExp_Explorer fe(shape, TopAbs_FACE); fe.More(); fe.Next())
    for (TopExp_Explorer ee(fe.Current(), TopAbs_EDGE); ee.More(); ee.Next())
      if (BRep_Tool::IsClosed(TopoDS::Edge(ee.Current()), TopoDS::Face(fe.Current()))) seams.push_back(ee.Current());
  Bnd_Box all;
  BRepBndLib::Add(shape, all);
  double x0, y0, z0, x1, y1, z1;
  all.Get(x0, y0, z0, x1, y1, z1);
  const double tol = 1e-6 + std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0) + (z1 - z0) * (z1 - z0)) * 1e-6;
  NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> edges;
  TopExp::MapShapes(shape, TopAbs_EDGE, edges);
  std::vector<TopoDS_Edge> out;
  for (int i = 1; i <= edges.Extent(); ++i) {
    const TopoDS_Edge e = TopoDS::Edge(edges(i));
    if (BRep_Tool::Degenerated(e)) continue;
    bool seam = false;
    for (const auto& s : seams) seam = seam || s.IsSame(e);
    if (seam) continue;
    BRepAdaptor_Curve c(e);
    Bnd_Box eb;
    BRepBndLib::Add(e, eb);
    double ex0, ey0, ez0, ex1, ey1, ez1;
    eb.Get(ex0, ey0, ez0, ex1, ey1, ez1);
    bool hit = false;
    for (const auto& s : sel) {
      if (s == "all") hit = true;
      else if (s == "circular") hit = hit || c.GetType() == GeomAbs_Circle;
      else if (s == "top") hit = hit || (ez0 > z1 - tol && ez1 > z1 - tol);
      else if (s == "bottom") hit = hit || (ez0 < z0 + tol && ez1 < z0 + tol);
      else if (c.GetType() == GeomAbs_Line) {
        const gp_Dir d = c.Line().Direction();
        const double along = s == "x" ? d.X() : s == "y" ? d.Y() : d.Z();  // "vertical" is the same as "z"
        hit = hit || std::fabs(along) > 1.0 - 1e-9;
      }
    }
    if (hit) out.push_back(e);
  }
  return out;
}

TopoDS_Shape Primitive(const Feature& f) {
  const auto& n = f.n;
  if (f.shape == "box") return BRepPrimAPI_MakeBox(gp_Pnt(n[0], n[1], n[2]), n[3], n[4], n[5]).Shape();
  if (f.shape == "sphere") return BRepPrimAPI_MakeSphere(gp_Pnt(n[0], n[1], n[2]), n[3]).Shape();
  const gp_Dir d = f.axis == "X" ? gp_Dir(1, 0, 0) : f.axis == "Y" ? gp_Dir(0, 1, 0) : gp_Dir(0, 0, 1);
  return BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(n[0], n[1], n[2]), d), n[3], n[4]).Shape();
}

TopoDS_Shape Tidy(const TopoDS_Shape& s) {  // merges coplanar / co-cylindrical faces left behind by booleans, so later edge picks see real edges
  try {
    ShapeUpgrade_UnifySameDomain u(s, true, true, true);
    u.Build();
    return u.Shape();
  } catch (const Standard_Failure&) { return s; }
}

Built BuildPart(const Part& part) {
  Built b;
  TopoDS_Shape body;
  bool have = false;
  const int n = (int)part.features.size();
  const int lim = part.rollback < 0 ? n : std::min(n, part.rollback);
  std::vector<std::string> offSketches;
  for (int i = 0; i < lim; ++i) {
    const Feature& f = part.features[i];
    const std::string own = "features[" + std::to_string(i) + "]";
    auto fail = [&](const std::string& m) { b.diags.push_back({"error", m, own}); return b; };
    if (f.suppressed) { if (f.type == "sketch") offSketches.push_back(f.id); continue; }
    if (f.type == "sketch") continue;
    if (!f.sketchId.empty() && std::find(offSketches.begin(), offSketches.end(), f.sketchId) != offSketches.end()) {
      b.diags.push_back({"info", "skipped because its sketch is suppressed", own});
      continue;
    }
    if (f.type == "fillet" || f.type == "chamfer") {
      if (!have) return fail("there is no solid to " + f.type);
      const auto edges = SelectEdges(body, f.edges);
      if (edges.empty()) return fail("the edge selection matched no edges");
      TopoDS_Shape result;
      if (f.type == "fillet") {
        BRepFilletAPI_MakeFillet mk(body);
        for (const auto& e : edges) mk.Add(f.size, e);
        mk.Build();
        if (!mk.IsDone()) return fail("the fillet failed: the radius is probably too large for the selected edges");
        result = mk.Shape();
      } else {
        BRepFilletAPI_MakeChamfer mk(body);
        for (const auto& e : edges) mk.Add(f.size, e);
        mk.Build();
        if (!mk.IsDone()) return fail("the chamfer failed: the distance is probably too large for the selected edges");
        result = mk.Shape();
      }
      if (!Valid(result) || VolumeOf(result) < 1e-15) return fail("the " + f.type + " produced an invalid solid; try a smaller size");
      body = result;
      continue;
    }
    TopoDS_Shape tool;
    if (f.type == "primitive") {
      tool = Primitive(f);
    } else {
      Spec s = f.sk;
      if (s.owner != "feature") s.owner = own;  // a bare extrude keeps the historical "feature" entity
      Built t;
      if (f.type == "extrude") {
        if (f.through) {  // long enough to clear the whole body in both directions
          const PartProps pp = have ? PropsOf(body) : PartProps{};
          const double diag = std::sqrt(std::pow(pp.boundsMax[0] - pp.boundsMin[0], 2) + std::pow(pp.boundsMax[1] - pp.boundsMin[1], 2) + std::pow(pp.boundsMax[2] - pp.boundsMin[2], 2));
          s.depth = 4 * diag + std::fabs(s.offset) * 2 + 0.01;
          s.symmetric = true;
        }
        t = SketchSolid(s, [&s](const TopoDS_Face& face, const gp_Ax3& ax, bool hole) { return Prism(face, ax, s.depth, s.symmetric, hole ? std::max(1e-4, std::fabs(s.depth) * 0.1) : 0); });
      } else {
        const gp_Ax3 pax = PlaneAxes(s);
        const bool alongU = f.axis == "u";
        const gp_Ax1 axis(alongU ? ToWorld(pax, 0, f.axisOffset) : ToWorld(pax, f.axisOffset, 0), alongU ? pax.XDirection() : pax.YDirection());
        t = SketchSolid(s, [&](const TopoDS_Face& face, const gp_Ax3&, bool) { return BRepPrimAPI_MakeRevol(face, axis, f.angle).Shape(); });
      }
      for (auto& d : t.diags) b.diags.push_back(d);
      if (!t.ok) return b;
      tool = t.shape;
    }
    if (!have) { body = tool; have = true; if (!Valid(body)) return fail("the first feature produced an invalid solid"); continue; }
    const double before = VolumeOf(body);
    TopoDS_Shape result;
    if (f.mode == "add") { BRepAlgoAPI_Fuse op(body, tool); if (!op.IsDone()) return fail("could not merge the new material with the part"); result = op.Shape(); }
    else if (f.mode == "cut") { BRepAlgoAPI_Cut op(body, tool); if (!op.IsDone()) return fail("the cut failed"); result = op.Shape(); }
    else { BRepAlgoAPI_Common op(body, tool); if (!op.IsDone()) return fail("the intersection failed"); result = op.Shape(); }
    result = Tidy(result);
    if (!Valid(result)) return fail("the result failed the OCCT validity check");
    const double after = VolumeOf(result);
    if (after < 1e-15) return fail("the result has no volume: the feature removed everything");
    if (f.mode != "add" && std::fabs(after - before) < 1e-15) b.diags.push_back({"warning", "this feature does not touch the part and has no effect", own});
    if (f.mode == "add" && std::fabs(after - before) < 1e-15) b.diags.push_back({"warning", "this feature adds no material (it lies inside the part)", own});
    body = result;
  }
  if (!have) { b.diags.push_back({"error", "no solid: every feature is suppressed or rolled back", "part.features"}); return b; }
  b.shape = body;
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


namespace {

// ---- 2D drawings: three orthographic views (third-angle) with hidden-line removal, overall dimensions and a title block.

struct Prim {
  bool text = false;
  double x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // sheet millimetres, origin bottom-left, y up
  std::string layer, s;                   // layer: VISIBLE | HIDDEN | DIM | TEXT | FRAME
  double height = 3.5;
};

struct ViewSegs {
  std::vector<std::array<double, 4>> vis, hid;
  double minX = 1e300, minY = 1e300, maxX = -1e300, maxY = -1e300;
};

void Collect(const TopoDS_Shape& compound, bool hidden, ViewSegs* v) {
  if (compound.IsNull()) return;
  for (TopExp_Explorer ex(compound, TopAbs_EDGE); ex.More(); ex.Next()) {
    BRepAdaptor_Curve c(TopoDS::Edge(ex.Current()));
    std::vector<gp_Pnt> pts;
    if (c.GetType() == GeomAbs_Line) {
      pts = {c.Value(c.FirstParameter()), c.Value(c.LastParameter())};
    } else {
      GCPnts_QuasiUniformDeflection d(c, 0.02);  // 20 micrometres on the sheet's millimetre scale
      if (!d.IsDone()) continue;
      for (int k = 1; k <= d.NbPoints(); ++k) pts.push_back(d.Value(k));
    }
    for (size_t k = 0; k + 1 < pts.size(); ++k) {
      std::array<double, 4> s = {pts[k].X(), pts[k].Y(), pts[k + 1].X(), pts[k + 1].Y()};
      if (std::hypot(s[2] - s[0], s[3] - s[1]) < 1e-9) continue;
      (hidden ? v->hid : v->vis).push_back(s);
      if (!hidden) for (int q = 0; q < 2; ++q) { v->minX = std::min(v->minX, s[q * 2]); v->maxX = std::max(v->maxX, s[q * 2]); v->minY = std::min(v->minY, s[q * 2 + 1]); v->maxY = std::max(v->maxY, s[q * 2 + 1]); }
    }
  }
}

/// `cs` direction points at the observer; edges come back in that view's own (x right, y up) plane.
ViewSegs ProjectView(const TopoDS_Shape& shapeMm, const gp_Ax2& cs) {
  Handle(HLRBRep_Algo) algo = new HLRBRep_Algo();
  algo->Add(shapeMm);
  algo->Projector(HLRAlgo_Projector(cs));
  algo->Update();
  algo->Hide();
  HLRBRep_HLRToShape hs(algo);
  ViewSegs v;
  Collect(hs.VCompound(), false, &v);
  Collect(hs.OutLineVCompound(), false, &v);
  Collect(hs.HCompound(), true, &v);
  Collect(hs.OutLineHCompound(), true, &v);
  return v;
}

std::string Mm(double v) {
  char b[48];
  std::snprintf(b, sizeof b, "%.2f", v);
  std::string s = b;
  while (!s.empty() && s.back() == '0') s.pop_back();
  if (!s.empty() && s.back() == '.') s.pop_back();
  return s + " mm";
}

void DimLine(std::vector<Prim>* out, double x0, double y0, double x1, double y1, double offx, double offy, const std::string& label) {
  // extension lines from the feature to the dimension line, the line itself, two arrow heads and the value
  auto line = [&](double a, double b, double c, double d, const char* layer) { Prim p; p.x0 = a; p.y0 = b; p.x1 = c; p.y1 = d; p.layer = layer; out->push_back(p); };
  const double ax = x0 + offx, ay = y0 + offy, bx = x1 + offx, by = y1 + offy;
  line(x0 + (offx > 0 ? 1 : offx < 0 ? -1 : 0), y0 + (offy > 0 ? 1 : offy < 0 ? -1 : 0), ax + (offx > 0 ? 1.5 : offx < 0 ? -1.5 : 0), ay + (offy > 0 ? 1.5 : offy < 0 ? -1.5 : 0), "DIM");
  line(x1 + (offx > 0 ? 1 : offx < 0 ? -1 : 0), y1 + (offy > 0 ? 1 : offy < 0 ? -1 : 0), bx + (offx > 0 ? 1.5 : offx < 0 ? -1.5 : 0), by + (offy > 0 ? 1.5 : offy < 0 ? -1.5 : 0), "DIM");
  line(ax, ay, bx, by, "DIM");
  const double L = std::hypot(bx - ax, by - ay);
  if (L < 1e-9) return;
  const double ux = (bx - ax) / L, uy = (by - ay) / L, nx = -uy, ny = ux, hl = std::min(3.0, L / 3), hw = hl / 4;
  for (int end = 0; end < 2; ++end) {
    const double px = end ? bx : ax, py = end ? by : ay, s = end ? -1 : 1;
    line(px, py, px + s * ux * hl + nx * hw, py + s * uy * hl + ny * hw, "DIM");
    line(px, py, px + s * ux * hl - nx * hw, py + s * uy * hl - ny * hw, "DIM");
  }
  Prim t;
  t.text = true;
  t.layer = "TEXT";
  t.s = label;
  t.height = 3;
  const double w = label.size() * t.height * 0.55;
  const bool vertical = std::fabs(uy) > std::fabs(ux);
  t.x0 = vertical ? (ax + bx) / 2 - 1.2 - w : (ax + bx) / 2 - w / 2;
  t.y0 = vertical ? (ay + by) / 2 - t.height / 2 : (ay + by) / 2 + (offy < 0 ? -t.height - 0.8 : 0.8);
  out->push_back(t);
}

std::string F(double v) { char b[48]; std::snprintf(b, sizeof b, "%.4f", v); return b; }

std::string XmlEscape(const std::string& s) {
  std::string o;
  for (char c : s) { if (c == '&') o += "&amp;"; else if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '"') o += "&quot;"; else o += c; }
  return o;
}

std::string ToSvg(const std::vector<Prim>& prims) {
  std::string o = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"297mm\" height=\"210mm\" viewBox=\"0 0 297 210\">\n<rect width=\"297\" height=\"210\" fill=\"#ffffff\"/>\n";
  for (const char* layer : {"FRAME", "HIDDEN", "DIM", "VISIBLE"}) {
    const std::string l = layer;
    const std::string style = l == "VISIBLE" ? "stroke=\"#111\" stroke-width=\"0.35\"" : l == "HIDDEN" ? "stroke=\"#666\" stroke-width=\"0.18\" stroke-dasharray=\"1.6 1\"" : l == "DIM" ? "stroke=\"#1f5fbf\" stroke-width=\"0.18\"" : "stroke=\"#111\" stroke-width=\"0.5\"";
    o += "<g id=\"" + l + "\" fill=\"none\" stroke-linecap=\"round\" " + style + ">\n";
    for (const auto& p : prims)
      if (!p.text && p.layer == l) o += "<line x1=\"" + F(p.x0) + "\" y1=\"" + F(210 - p.y0) + "\" x2=\"" + F(p.x1) + "\" y2=\"" + F(210 - p.y1) + "\"/>\n";
    o += "</g>\n";
  }
  o += "<g id=\"TEXT\" font-family=\"Segoe UI, Arial, sans-serif\" fill=\"#111\">\n";
  for (const auto& p : prims)
    if (p.text) o += "<text x=\"" + F(p.x0) + "\" y=\"" + F(210 - p.y0 - p.height * 0.2) + "\" font-size=\"" + F(p.height) + "\">" + XmlEscape(p.s) + "</text>\n";
  return o + "</g>\n</svg>\n";
}

std::string ToDxf(const std::vector<Prim>& prims) {  // R12 ASCII: every viewer opens it; layers carry the line style (HIDDEN is grey)
  std::string o = "0\nSECTION\n2\nENTITIES\n";
  for (const auto& p : prims) {
    const int color = p.layer == "HIDDEN" ? 8 : p.layer == "DIM" ? 5 : 7;
    if (p.text) o += "0\nTEXT\n8\n" + p.layer + "\n62\n7\n10\n" + F(p.x0) + "\n20\n" + F(p.y0) + "\n30\n0\n40\n" + F(p.height) + "\n1\n" + p.s + "\n";
    else o += "0\nLINE\n8\n" + p.layer + "\n62\n" + std::to_string(color) + "\n10\n" + F(p.x0) + "\n20\n" + F(p.y0) + "\n30\n0\n11\n" + F(p.x1) + "\n21\n" + F(p.y1) + "\n31\n0\n";
  }
  return o + "0\nENDSEC\n0\nEOF\n";
}

}  // namespace

std::vector<Diagnostic> Validate(const Json& feature) {
  std::vector<Diagnostic> d;
  Part p;
  Parse(feature, &p, &d);
  return d;
}

BuildResult Build(const Json& feature, const std::string& name) {
  BuildResult r;
  Part part;
  if (!Parse(feature, &part, &r.diagnostics)) return r;
  try {
    Built b = BuildPart(part);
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
  Part part;
  if (!Parse(feature, &part, &d)) { if (err) *err = d.empty() ? "invalid feature" : d[0].message; return false; }
  try {
    Built b = BuildPart(part);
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

bool ExportDrawing(const Json& feature, const std::string& title, const std::string& path, DrawingInfo* info, std::string* err) {
  const std::string ext = [&] { std::string e = P(path).extension().string(); std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return (char)std::tolower(c); }); return e; }();
  if (ext != ".svg" && ext != ".dxf") { if (err) *err = "drawings are written as .svg or .dxf"; return false; }
  std::vector<Diagnostic> d;
  Part part;
  if (!Parse(feature, &part, &d)) { if (err) *err = d.empty() ? "invalid feature" : d[0].message; return false; }
  try {
    Built b = BuildPart(part);
    if (!b.ok) { if (err) *err = b.diags.empty() ? "build failed" : b.diags.back().message; return false; }
    gp_Trsf toMm;
    toMm.SetScaleFactor(1000.0);
    const TopoDS_Shape mm = BRepBuilderAPI_Transform(b.shape, toMm, true).Shape();
    // third-angle: front looks along +Y (x right, z up), top looks down (x right, y up), right looks along -X (y right, z up)
    ViewSegs front = ProjectView(mm, gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(0, -1, 0), gp_Dir(1, 0, 0)));
    ViewSegs top = ProjectView(mm, gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)));
    ViewSegs right = ProjectView(mm, gp_Ax2(gp_Pnt(0, 0, 0), gp_Dir(1, 0, 0), gp_Dir(0, 1, 0)));
    if (front.vis.empty() || top.vis.empty() || right.vis.empty()) { if (err) *err = "the hidden-line projection produced no visible edges"; return false; }
    const double W = front.maxX - front.minX, H = front.maxY - front.minY, D = top.maxY - top.minY;
    const double gap = 28, availW = 297 - 2 * 28 - gap, availH = 210 - 2 * 14 - 34 - 24 - gap;
    double s = std::min(availW / (W + D), availH / (H + D));
    double scale = 1e-3;
    for (double c : {100.0, 50.0, 20.0, 10.0, 5.0, 2.0, 1.0, 0.5, 0.2, 0.1, 0.05, 0.02, 0.01, 0.005, 0.002, 0.001}) if (c <= s) { scale = c; break; }
    const double totalW = (W + D) * scale + gap, totalH = (H + D) * scale + gap;
    const double ox = (297 - totalW) / 2, oy = 44 + (210 - 14 - 44 - totalH) / 2;
    std::vector<Prim> prims;
    auto place = [&](const ViewSegs& v, double px, double py) {
      for (int pass = 0; pass < 2; ++pass)
        for (const auto& sg : pass ? v.hid : v.vis) {
          Prim p;
          p.layer = pass ? "HIDDEN" : "VISIBLE";
          p.x0 = px + (sg[0] - v.minX) * scale; p.y0 = py + (sg[1] - v.minY) * scale;
          p.x1 = px + (sg[2] - v.minX) * scale; p.y1 = py + (sg[3] - v.minY) * scale;
          prims.push_back(p);
        }
    };
    const double fx = ox, fy = oy, tx = ox, ty = oy + H * scale + gap, rx = ox + W * scale + gap, ry = oy;
    place(front, fx, fy);
    place(top, tx, ty);
    place(right, rx, ry);
    auto label = [&](const std::string& t, double x, double y) { Prim p; p.text = true; p.layer = "TEXT"; p.s = t; p.x0 = x; p.y0 = y; p.height = 3; prims.push_back(p); };
    label("FRONT", fx, fy - 15);
    label("TOP", tx, ty + D * scale + 4);
    label("RIGHT", rx, ry - 15);
    DimLine(&prims, fx, fy, fx + W * scale, fy, 0, -7, Mm(W));
    DimLine(&prims, fx, fy, fx, fy + H * scale, -7, 0, Mm(H));
    DimLine(&prims, rx, ry, rx + D * scale, ry, 0, -7, Mm(D));
    // frame and title block
    auto rect = [&](double x0, double y0, double x1, double y1) {
      for (auto q : {std::array<double, 4>{x0, y0, x1, y0}, {x1, y0, x1, y1}, {x1, y1, x0, y1}, {x0, y1, x0, y0}}) { Prim p; p.layer = "FRAME"; p.x0 = q[0]; p.y0 = q[1]; p.x1 = q[2]; p.y1 = q[3]; prims.push_back(p); }
    };
    rect(7, 7, 290, 203);
    rect(190, 7, 290, 31);
    const std::string sc = scale >= 1 ? std::to_string((int)std::lround(scale)) + ":1" : "1:" + std::to_string((int)std::lround(1 / scale));
    label(title.empty() ? "Part" : title, 193, 24);
    label("Scale " + sc + "   Units mm   Third-angle projection", 193, 17);
    label("Overall " + Mm(W) + " x " + Mm(D) + " x " + Mm(H) + "   Anishape", 193, 10);
    const std::string body = ext == ".svg" ? ToSvg(prims) : ToDxf(prims);
    std::ofstream f(P(path), std::ios::binary | std::ios::trunc);
    f.write(body.data(), (std::streamsize)body.size());
    f.flush();
    if (!f) { if (err) *err = "cannot write " + path; return false; }
    if (info) {
      info->scale = scale; info->widthMm = W; info->depthMm = D; info->heightMm = H;
      info->lines = (int)std::count_if(prims.begin(), prims.end(), [](const Prim& p) { return !p.text && (p.layer == "VISIBLE" || p.layer == "HIDDEN"); });
      info->format = ext.substr(1);
    }
    return true;
  } catch (const Standard_Failure& e) {
    if (err) *err = std::string("drawing error: ") + e.what();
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

}  // namespace anishape::cad
