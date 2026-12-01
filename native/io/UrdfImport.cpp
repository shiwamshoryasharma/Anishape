#include "UrdfImport.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iterator>
#include <set>

#include "../core/Json.h"
#include "MeshImport.h"
#include "Xml.h"

namespace anishape::io {
namespace fs = std::filesystem;
using core::Quat;
using core::Vec3;

int StagedRobot::AddAsset(std::shared_ptr<core::MeshAsset> a) {
  for (size_t i = 0; i < assets.size(); ++i) if (assets[i]->id == a->id) return (int)i;
  assets.push_back(std::move(a));
  return (int)assets.size() - 1;
}
size_t StagedRobot::Errors() const { return (size_t)std::count_if(diags.begin(), diags.end(), [](const UrdfDiag& d) { return d.severity == "error"; }); }

// ---------------------------------------------------------------- resource resolution
namespace {
bool IsDrivePath(const std::string& s) { return s.size() >= 3 && std::isalpha((unsigned char)s[0]) && s[1] == ':' && (s[2] == '/' || s[2] == '\\'); }
bool IsUncPath(const std::string& s) { return s.size() > 2 && ((s[0] == '\\' && s[1] == '\\') || (s[0] == '/' && s[1] == '/' && s.find("://") == std::string::npos)); }
fs::path U8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

fs::path Canon(const fs::path& p) { std::error_code ec; fs::path c = fs::weakly_canonical(p, ec); return ec ? p.lexically_normal() : c; }

bool Inside(const fs::path& root, const fs::path& file) {
  const fs::path rel = Canon(file).lexically_relative(Canon(root));
  return !rel.empty() && rel != "." && *rel.begin() != "..";
}

std::string ReadSmall(const fs::path& p) {
  std::error_code ec;
  if (!fs::is_regular_file(p, ec) || fs::file_size(p, ec) > (1u << 20)) return {};
  std::ifstream f(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

/// Package root for `pkg`: explicit mapping first, then a bounded upward search (package.xml with that name, or a folder with that name).
bool FindPackageRoot(const std::string& pkg, const fs::path& urdfDir, const UrdfOptions& opt, fs::path* root) {
  if (auto it = opt.packageRoots.find(pkg); it != opt.packageRoots.end()) { *root = it->second; return true; }
  std::error_code ec;
  fs::path d = urdfDir;
  for (int up = 0; up < 6 && !d.empty(); ++up, d = d.parent_path()) {
    const std::string xml = ReadSmall(d / "package.xml");
    if (!xml.empty()) {
      const size_t a = xml.find("<name>"), b = xml.find("</name>");
      if (a != std::string::npos && b != std::string::npos && b > a && xml.substr(a + 6, b - a - 6) == pkg) { *root = d; return true; }
    }
    if (d.filename().string() == pkg) { *root = d; return true; }
    if (fs::is_directory(d / U8(pkg), ec)) { *root = d / U8(pkg); return true; }
    if (d == d.root_path()) break;
  }
  return false;
}

std::vector<fs::path> ApprovedRoots(const fs::path& urdfDir, const UrdfOptions& opt) {
  std::vector<fs::path> roots{urdfDir};
  fs::path d = urdfDir;
  for (int up = 0; up < 4 && d.has_parent_path() && d != d.root_path(); ++up, d = d.parent_path())
    if (!ReadSmall(d / "package.xml").empty()) { roots.push_back(d); break; }  // the URDF's own package: "../meshes" is fine
  for (const auto& [name, p] : opt.packageRoots) roots.push_back(p);
  return roots;
}
}  // namespace

UriResolution ResolveMeshUri(const std::string& uriIn, const fs::path& urdfFile, const UrdfOptions& opt) {
  UriResolution r;
  auto fail = [&](const char* code, std::string why) { r.ok = false; r.code = code; r.reason = std::move(why); return r; };
  std::string uri = uriIn;
  while (!uri.empty() && std::isspace((unsigned char)uri.back())) uri.pop_back();
  size_t s0 = uri.find_first_not_of(" \t\r\n");
  uri = s0 == std::string::npos ? "" : uri.substr(s0);
  if (uri.empty()) return fail("URI_INVALID", "empty mesh filename");
  const fs::path urdfDir = urdfFile.parent_path();
  const auto roots = ApprovedRoots(urdfDir, opt);
  auto finish = [&](const fs::path& p) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return fail("RESOURCE_MISSING", "no such file");
    r.ok = true;
    r.path = p;
    return r;
  };
  auto absolute = [&](const fs::path& p) {
    bool approved = opt.allowAbsolute;
    for (const auto& root : roots) approved = approved || Inside(root, p);
    if (!approved) return fail("ABSOLUTE_PATH_BLOCKED", "absolute path outside the approved folders");
    return finish(p);
  };

  const size_t scheme = uri.find("://");
  if (scheme != std::string::npos && scheme > 1) {  // a real URI scheme (a drive letter is one character)
    std::string sch = uri.substr(0, scheme);
    std::transform(sch.begin(), sch.end(), sch.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    const std::string rest = uri.substr(scheme + 3);
    if (sch == "package") {
      const size_t slash = rest.find('/');
      if (slash == std::string::npos || slash == 0) return fail("URI_INVALID", "package URI needs package://<name>/<path>");
      const std::string pkg = UrlDecode(rest.substr(0, slash)), sub = UrlDecode(rest.substr(slash + 1));
      fs::path root;
      if (!FindPackageRoot(pkg, urdfDir, opt, &root)) return fail("PACKAGE_UNKNOWN", "no root is known for package '" + pkg + "'");
      const fs::path full = root / U8(sub);
      if (!Inside(root, full)) return fail("PATH_ESCAPES_ROOT", "the path leaves the package root");
      return finish(full);
    }
    if (sch == "file") {
      std::string p = UrlDecode(rest);  // file:///D:/a b/x.stl  -> /D:/a b/x.stl ; file://server/share/x -> server/share/x
      if (p.size() > 2 && p[0] == '/' && std::isalpha((unsigned char)p[1]) && p[2] == ':') p = p.substr(1);
      else if (!p.empty() && p[0] != '/') p = "//" + p;
      return absolute(U8(p));
    }
    return fail("NETWORK_BLOCKED", "only local files are read; '" + sch + "' URIs are never fetched");
  }
  if (IsDrivePath(uri) || IsUncPath(uri)) return absolute(U8(uri));
  const fs::path full = (urdfDir / U8(UrlDecode(uri))).lexically_normal();
  bool ok = false;
  for (const auto& root : roots) ok = ok || Inside(root, full);
  if (!ok) return fail("PATH_ESCAPES_ROOT", "the path leaves the URDF folder and its package root");
  return finish(full);
}

// ---------------------------------------------------------------- parsing helpers
namespace {
bool Nums(const std::string& s, int n, double* out) {
  const char* p = s.c_str();
  for (int i = 0; i < n; ++i) {
    char* e = nullptr;
    out[i] = strtod(p, &e);
    if (e == p || !std::isfinite(out[i])) return false;
    p = e;
  }
  while (*p) if (!std::isspace((unsigned char)*p++)) return false;  // trailing garbage / wrong count
  return true;
}

struct Pose { Vec3 t; Quat q; };
bool ReadOrigin(const XNode* o, Pose* out, std::string* why) {
  *out = Pose{};
  if (!o) return true;
  double v[3];
  if (o->HasAttr("xyz")) { if (!Nums(o->Attr("xyz"), 3, v)) { *why = "origin xyz must be 3 finite numbers"; return false; } out->t = {v[0], v[1], v[2]}; }
  if (o->HasAttr("rpy")) { if (!Nums(o->Attr("rpy"), 3, v)) { *why = "origin rpy must be 3 finite numbers"; return false; } out->q = core::FromRpy(v[0], v[1], v[2]); }
  return true;
}
core::Json V3J(const Vec3& v) { return core::Json(core::Json::Array{v.x, v.y, v.z}); }

struct LinkInfo { const XNode* x; std::string name; };
struct JointInfo { const XNode* x; std::string name, type, parent, child; Pose origin; Vec3 axis{1, 0, 0}; bool limited = false; double lower = 0, upper = 0, effort = 0, velocity = 0; };
}  // namespace

bool ParseUrdf(const std::string& text, const fs::path& file, const UrdfOptions& opt, StagedRobot* out) {
  *out = StagedRobot{};
  out->sourceFile = file.filename().string();
  auto add = [&](const char* sev, const char* code, const char* stage, std::string msg, std::string entity = "", std::string uri = "", std::string path = "", std::string remedy = "") {
    out->diags.push_back({sev, code, stage, std::move(msg), std::move(entity), std::move(uri), std::move(path), std::move(remedy)});
  };
  auto fatal = [&](const char* code, const char* stage, std::string msg, std::string remedy = "") {
    add("error", code, stage, std::move(msg), "", "", "", std::move(remedy));
    out->status = "failed";
    return true;  // parsed as far as possible; the report says why nothing was staged
  };

  // Xacro is detected by what it USES (<xacro:...> elements, ${...} / $(...) substitutions) outside comments. Files that were already
  // expanded by xacro keep the xmlns:xacro declaration and header comments: they are plain URDF and must import.
  std::string live;
  live.reserve(text.size());
  for (size_t i = 0; i < text.size();) {
    if (text.compare(i, 4, "<!--") == 0) { const size_t e = text.find("-->", i + 4); i = e == std::string::npos ? text.size() : e + 3; continue; }
    live += text[i++];
  }
  if (live.find("<xacro:") != std::string::npos || live.find("${") != std::string::npos || live.find("$(") != std::string::npos)
    return fatal("XACRO_UNSUPPORTED", "Parsing", "This file uses Xacro (macros / ${...} / $(...)). It is not URDF and is never expanded or executed on import.", "Expand it first (xacro tool) and import the resulting .urdf.");
  XmlDoc xd;
  std::string xerr;
  if (!xd.Parse(text, &xerr)) return fatal("XML_INVALID", "Parsing", xerr, "Fix the XML syntax and import again.");
  const XNode* robot = xd.root;
  if (!robot || robot->name != "robot") return fatal("NOT_URDF", "Parsing", "The root element is not <robot>.");
  out->name = robot->Attr("name");
  if (out->name.empty()) { out->name = file.stem().string(); add("warning", "ROBOT_NAME_MISSING", "Parsing", "The <robot> element has no name; using the file name."); }

  // ---- materials declared at the top level
  std::map<std::string, Vec3> materials;
  for (const XNode* m : robot->Children("material"))
    if (const XNode* c = m->Child("color")) { double v[4]; if (Nums(c->Attr("rgba"), 4, v)) materials[m->Attr("name")] = {v[0], v[1], v[2]}; }

  // ---- links
  std::vector<LinkInfo> links;
  std::map<std::string, size_t> linkIndex;
  for (const XNode* l : robot->Children("link")) {
    const std::string name = l->Attr("name");
    if (name.empty()) { add("error", "LINK_NAME_MISSING", "Validating", "A <link> has no name."); continue; }
    if (linkIndex.count(name)) { add("error", "LINK_DUPLICATE", "Validating", "Link name is used twice.", name); continue; }
    linkIndex[name] = links.size();
    links.push_back({l, name});
  }
  if (links.size() > opt.maxLinks) add("error", "TOO_MANY_LINKS", "Validating", "The robot has " + std::to_string(links.size()) + " links (limit " + std::to_string(opt.maxLinks) + ").");
  if (links.empty() && out->Errors() == 0) add("error", "NO_LINKS", "Validating", "The robot has no links.");

  // ---- joints
  std::vector<JointInfo> joints;
  std::set<std::string> jointNames;
  for (const XNode* j : robot->Children("joint")) {
    JointInfo ji{j};
    ji.name = j->Attr("name");
    ji.type = j->Attr("type");
    const XNode* p = j->Child("parent");
    const XNode* c = j->Child("child");
    ji.parent = p ? p->Attr("link") : "";
    ji.child = c ? c->Attr("link") : "";
    if (ji.name.empty() || !jointNames.insert(ji.name).second) { add("error", ji.name.empty() ? "JOINT_NAME_MISSING" : "JOINT_DUPLICATE", "Validating", ji.name.empty() ? "A <joint> has no name." : "Joint name is used twice.", ji.name); continue; }
    static const std::set<std::string> kTypes = {"fixed", "revolute", "continuous", "prismatic", "planar", "floating"};
    if (!kTypes.count(ji.type)) { add("error", "JOINT_TYPE_INVALID", "Validating", "Unknown joint type '" + ji.type + "'.", ji.name); continue; }
    if (ji.type == "planar" || ji.type == "floating") add("warning", "JOINT_TYPE_UNSUPPORTED", "Validating", "Joint type '" + ji.type + "' is kept fixed: its motion is not implemented.", ji.name, "", "", "Treat it as fixed or split it into supported joints.");
    if (!linkIndex.count(ji.parent)) { add("error", "JOINT_PARENT_MISSING", "Validating", "Parent link '" + ji.parent + "' does not exist.", ji.name); continue; }
    if (!linkIndex.count(ji.child)) { add("error", "JOINT_CHILD_MISSING", "Validating", "Child link '" + ji.child + "' does not exist.", ji.name); continue; }
    std::string why;
    if (!ReadOrigin(j->Child("origin"), &ji.origin, &why)) { add("error", "ORIGIN_INVALID", "Validating", why, ji.name); continue; }
    if (const XNode* a = j->Child("axis")) {
      double v[3];
      if (!Nums(a->Attr("xyz"), 3, v)) { add("error", "AXIS_INVALID", "Validating", "axis xyz must be 3 finite numbers.", ji.name); continue; }
      const double len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
      if (len < 1e-9 && (ji.type == "revolute" || ji.type == "continuous" || ji.type == "prismatic")) { add("error", "AXIS_ZERO", "Validating", "A moving joint needs a non-zero axis.", ji.name); continue; }
      if (len >= 1e-9) ji.axis = {v[0] / len, v[1] / len, v[2] / len};
    }
    if (const XNode* lim = j->Child("limit")) {
      double v;
      auto num = [&](const char* k, double* dst) { if (lim->HasAttr(k)) { const std::string s = lim->Attr(k); char* e = nullptr; v = strtod(s.c_str(), &e); if (e == s.c_str() || !std::isfinite(v)) return false; *dst = v; } return true; };
      if (!num("lower", &ji.lower) || !num("upper", &ji.upper) || !num("effort", &ji.effort) || !num("velocity", &ji.velocity)) { add("error", "LIMIT_INVALID", "Validating", "Joint limit values must be finite numbers.", ji.name); continue; }
      if (ji.type == "revolute" || ji.type == "prismatic") {
        if (ji.lower > ji.upper) { add("error", "LIMIT_ORDER", "Validating", "lower is greater than upper.", ji.name); continue; }
        ji.limited = true;
      }
    } else if (ji.type == "revolute" || ji.type == "prismatic") {
      add("warning", "LIMIT_MISSING", "Validating", "A " + ji.type + " joint should have a <limit>; it is treated as unlimited.", ji.name);
    }
    if (j->Child("mimic")) add("warning", "MIMIC_NOT_SIMULATED", "Validating", "<mimic> is kept out of the model: the joint moves on its own.", ji.name);
    joints.push_back(std::move(ji));
  }

  // ---- graph: exactly one root, every child has one parent, connected and acyclic
  std::map<std::string, int> parentCount;
  std::map<std::string, std::vector<size_t>> childrenOf;
  for (size_t i = 0; i < joints.size(); ++i) { ++parentCount[joints[i].child]; childrenOf[joints[i].parent].push_back(i); }
  for (const auto& [c, n] : parentCount) if (n > 1) add("error", "LINK_MULTIPLE_PARENTS", "Validating", "Link has " + std::to_string(n) + " parent joints (closed chains are not supported).", c);
  std::vector<std::string> roots;
  for (const auto& l : links) if (!parentCount.count(l.name)) roots.push_back(l.name);
  if (!links.empty() && roots.size() != 1) {
    const std::string msg = roots.empty() ? "Every link has a parent: the joints form a cycle."
                                          : "The robot has " + std::to_string(roots.size()) + " root links (" + roots[0] + ", " + roots[1] + (roots.size() > 2 ? ", ..." : "") + "); a URDF needs exactly one.";
    add("error", roots.empty() ? "GRAPH_CYCLE" : "GRAPH_MULTIPLE_ROOTS", "Validating", msg);
  }
  out->links = links.size();
  out->joints = joints.size();
  if (out->Errors() > 0) { out->status = "failed"; return true; }

  // BFS from the root: parents are staged before children
  std::vector<size_t> order;  // link indices
  std::map<std::string, int> frameOf;  // link name -> staged node index
  struct Q { std::string link; int parentNode; const JointInfo* via; };
  std::vector<Q> queue{{roots[0], -1, nullptr}};
  std::map<std::string, std::shared_ptr<StagedImport>> meshCache;
  std::map<std::string, std::string> meshFail;
  std::set<std::string> reportedCollision;

  for (size_t qi = 0; qi < queue.size(); ++qi) {
    const Q q = queue[qi];
    const LinkInfo& L = links[linkIndex[q.link]];
    UrdfNode fn;
    fn.name = L.name;
    fn.parent = q.parentNode;
    fn.kind = core::Kind::Frame;
    fn.isLink = true;
    fn.scale = {0.15, 0.15, 0.15};  // small axes: the link frame, not a big gizmo
    if (q.via) {
      fn.translation = q.via->origin.t;
      fn.rotation = q.via->origin.q;
      core::Json jj = core::Json::MakeObject();
      jj.Set("type", q.via->type == "planar" || q.via->type == "floating" ? std::string("fixed") : q.via->type);
      jj.Set("axis", V3J(q.via->axis));
      jj.Set("limited", q.via->limited);
      jj.Set("lower", q.via->lower).Set("upper", q.via->upper).Set("effort", q.via->effort).Set("velocity", q.via->velocity);
      jj.Set("name", q.via->name).Set("origin", core::Json::MakeObject().Set("t", V3J(q.via->origin.t)).Set("q", core::Json(core::Json::Array{q.via->origin.q.x, q.via->origin.q.y, q.via->origin.q.z, q.via->origin.q.w})));
      jj.Set("q", 0.0);
      fn.joint = jj.Dump();
    }
    const int frameIdx = (int)out->nodes.size();
    out->nodes.push_back(std::move(fn));
    frameOf[L.name] = frameIdx;

    for (const XNode* c : L.x->Children("collision")) { (void)c; ++out->collisions; }
    if (out->collisions > 0 && reportedCollision.insert("x").second) add("info", "COLLISION_NOT_IMPORTED", "Staging", "Collision geometry is counted but not shown or stored yet (no collision layer in this build).");

    int vIdx = 0;
    for (const XNode* v : L.x->Children("visual")) {
      ++out->visuals;
      const std::string vname = v->Attr("name").empty() ? (vIdx == 0 ? L.name + "_visual" : L.name + "_visual_" + std::to_string(vIdx)) : v->Attr("name");
      ++vIdx;
      Pose vo;
      std::string why;
      if (!ReadOrigin(v->Child("origin"), &vo, &why)) { add("error", "ORIGIN_INVALID", "Staging", why, vname); continue; }
      const XNode* g = v->Child("geometry");
      if (!g || g->children.empty()) { add("error", "GEOMETRY_MISSING", "Staging", "The visual has no geometry.", vname); continue; }
      const XNode* shape = g->children[0];
      Vec3 color{1, 1, 1};
      bool haveColor = false;
      if (const XNode* m = v->Child("material")) {
        if (const XNode* c = m->Child("color")) { double rgba[4]; if (Nums(c->Attr("rgba"), 4, rgba)) { color = {rgba[0], rgba[1], rgba[2]}; haveColor = true; } }
        else if (auto it = materials.find(m->Attr("name")); it != materials.end()) { color = it->second; haveColor = true; }
      }
      auto stagePrimitive = [&](core::Kind k, Vec3 size) {
        UrdfNode n;
        n.name = vname;
        n.parent = frameIdx;
        n.kind = k;
        n.translation = vo.t;
        n.rotation = vo.q;
        n.scale = size;
        n.color = haveColor ? color : Vec3{0.62, 0.70, 0.86};
        out->nodes.push_back(std::move(n));
      };
      double d[3];
      if (shape->name == "box") {
        if (!Nums(shape->Attr("size"), 3, d) || d[0] <= 0 || d[1] <= 0 || d[2] <= 0) { add("error", "GEOMETRY_INVALID", "Staging", "box size must be 3 positive numbers.", vname); continue; }
        stagePrimitive(core::Kind::Box, {d[0], d[1], d[2]});
      } else if (shape->name == "cylinder") {
        if (!Nums(shape->Attr("radius"), 1, d) || !Nums(shape->Attr("length"), 1, d + 1) || d[0] <= 0 || d[1] <= 0) { add("error", "GEOMETRY_INVALID", "Staging", "cylinder needs a positive radius and length.", vname); continue; }
        stagePrimitive(core::Kind::Cylinder, {2 * d[0], 2 * d[0], d[1]});  // the renderer's unit cylinder has radius 0.5 and height 1
      } else if (shape->name == "sphere") {
        if (!Nums(shape->Attr("radius"), 1, d) || d[0] <= 0) { add("error", "GEOMETRY_INVALID", "Staging", "sphere needs a positive radius.", vname); continue; }
        stagePrimitive(core::Kind::Sphere, {2 * d[0], 2 * d[0], 2 * d[0]});
      } else if (shape->name == "mesh") {
        const std::string uri = shape->Attr("filename");
        Vec3 sc{1, 1, 1};
        if (shape->HasAttr("scale")) {
          if (!Nums(shape->Attr("scale"), 3, d) || d[0] <= 0 || d[1] <= 0 || d[2] <= 0) { add("error", "GEOMETRY_INVALID", "Staging", "mesh scale must be 3 positive numbers.", vname, uri); continue; }
          sc = {d[0], d[1], d[2]};
        }
        const UriResolution rr = ResolveMeshUri(uri, file, opt);
        if (!rr.ok) {
          ++out->meshesMissing;
          const char* remedy = rr.code == "PACKAGE_UNKNOWN" ? "Choose the folder that contains this package (package root) and import again."
                             : rr.code == "RESOURCE_MISSING" ? "Locate the file, or fix the filename in the URDF."
                             : rr.code == "ABSOLUTE_PATH_BLOCKED" ? "Allow absolute paths for this import, or copy the mesh next to the URDF."
                             : "Use a path inside the URDF folder or its package.";
          add("error", rr.code.c_str(), "Resolving", rr.reason, vname, uri, "", remedy);
          continue;
        }
        const std::string key = Canon(rr.path).string();
        if (!meshCache.count(key) && !meshFail.count(key)) {
          auto st = std::make_shared<StagedImport>();
          std::string merr;
          ImportOptions io;
          if (!ImportMeshFile(rr.path, io, st.get(), &merr)) meshFail[key] = merr;
          else { meshCache[key] = st; ++out->meshesDecoded; out->triangles += st->triangles; for (const auto& w : st->warnings) add("warning", "MESH_WARNING", "Decoding", w, vname, uri); }
        }
        if (auto f = meshFail.find(key); f != meshFail.end()) {
          ++out->meshesMissing;
          add("error", DetectFormat(rr.path).empty() ? "MESH_FORMAT_UNSUPPORTED" : "MESH_DECODE_FAILED", "Decoding", f->second, vname, uri, "", "Convert the mesh to STL, OBJ, glTF or COLLADA, or replace the file.");
          continue;
        }
        const auto& st = *meshCache[key];
        if (st.nodes.empty()) { add("error", "MESH_EMPTY", "Decoding", "The mesh file contains no geometry.", vname, uri); ++out->meshesMissing; continue; }
        int k = 0;
        for (const auto& sn : st.nodes) {
          if (sn.asset < 0) continue;
          UrdfNode n;
          n.name = st.nodes.size() == 1 ? vname : vname + "_" + std::to_string(k++);
          n.parent = frameIdx;
          n.kind = core::Kind::Mesh;
          // visual pose composed with the mesh's own node pose; the URDF scale applies to the mesh, translations included
          core::Transform local{{sn.translation.x * sc.x, sn.translation.y * sc.y, sn.translation.z * sc.z}, sn.rotation};
          core::Transform w = core::Compose(core::Transform{vo.t, vo.q}, local);
          n.translation = w.t;
          n.rotation = w.q;
          n.scale = sc;
          n.color = haveColor ? color : Vec3{1, 1, 1};  // white tint keeps the authored materials
          n.asset = out->AddAsset(st.assets[(size_t)sn.asset]);
          out->nodes.push_back(std::move(n));
        }
      } else {
        add("error", "GEOMETRY_UNSUPPORTED", "Staging", "Unknown geometry <" + std::string(shape->name) + ">.", vname);
      }
    }
    for (size_t ji : childrenOf[L.name]) queue.push_back({joints[ji].child, frameIdx, &joints[ji]});
  }
  if (queue.size() != links.size()) {
    std::string lost;
    for (const auto& l : links) if (!frameOf.count(l.name)) lost += (lost.empty() ? "" : ", ") + l.name;
    add("error", "GRAPH_DISCONNECTED", "Validating", "These links are not connected to the root: " + lost + ".");
    out->nodes.clear();
    out->status = "failed";
    return true;
  }
  out->graphValid = true;
  bool anyGeometry = false;
  for (const auto& n : out->nodes) anyGeometry = anyGeometry || n.kind != core::Kind::Frame;
  out->renderReady = anyGeometry;
  const size_t errs = out->Errors();
  out->status = errs == 0 ? "ready" : anyGeometry ? "partial" : "failed";
  if (out->status == "partial") add("warning", "IMPORT_PARTIAL", "Staging", "Some visuals could not be loaded; the robot is imported without them.", "", "", "", "Fix the listed resources and re-import.");
  return true;
}

bool ImportUrdfFile(const fs::path& file, const UrdfOptions& opt, StagedRobot* out, std::string* err) {
  std::string text;
  if (!LoadFileLimited(file, opt.maxFileBytes, &text, err)) return false;
  return ParseUrdf(text, file, opt, out);
}

}  // namespace anishape::io
