#include "SceneExport.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>

#include "../core/Json.h"
#include "MeshImport.h"

namespace anishape::io {
namespace fs = std::filesystem;
using core::Document;
using core::Json;
using core::Kind;
using core::MeshAsset;
using core::Node;
using core::Quat;
using core::Transform;
using core::Vec3;

namespace {
// ---------------------------------------------------------------- shared helpers
struct Gathered {
  std::vector<const Node*> nodes;  // the exported subtree in document order (parents first)
  std::map<std::string, int> index;
};

bool Gather(const Document& d, const std::string& rootId, Gathered* g, std::string* err) {
  if (rootId.empty()) {
    for (const auto& n : d.nodes) { g->index[n.id] = (int)g->nodes.size(); g->nodes.push_back(&n); }
  } else {
    if (!d.Find(rootId)) { if (err) *err = "the node to export was not found"; return false; }
    for (const auto& id : d.SubtreeOf(rootId)) { g->index[id] = (int)g->nodes.size(); g->nodes.push_back(d.Find(id)); }
  }
  if (g->nodes.empty()) { if (err) *err = "the document is empty: nothing to export"; return false; }
  return true;
}

/// Unit primitives in the renderer's convention: box edge 1, cylinder radius 0.5 height 1 along Z, sphere radius 0.5.
const MeshAsset& UnitShape(Kind k) {
  static std::map<int, std::shared_ptr<MeshAsset>> cache;
  auto it = cache.find((int)k);
  if (it != cache.end()) return *it->second;
  auto m = std::make_shared<MeshAsset>();
  auto vert = [&](float x, float y, float z, float nx, float ny, float nz) {
    m->positions.insert(m->positions.end(), {x, y, z});
    m->normals.insert(m->normals.end(), {nx, ny, nz});
    return (uint32_t)(m->positions.size() / 3 - 1);
  };
  auto tri = [&](uint32_t a, uint32_t b, uint32_t c) { m->indices.insert(m->indices.end(), {a, b, c}); };
  if (k == Kind::Box) {
    const float N[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const auto& n : N) {
      float u[3] = {0, 0, 0}, w[3] = {0, 0, 0};
      if (n[0] != 0) { u[1] = 1; w[2] = 1; } else if (n[1] != 0) { u[0] = 1; w[2] = 1; } else { u[0] = 1; w[1] = 1; }
      const float sg[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
      float p[4][3];
      for (int i = 0; i < 4; ++i) for (int c = 0; c < 3; ++c) p[i][c] = n[c] * 0.5f + u[c] * 0.5f * sg[i][0] + w[c] * 0.5f * sg[i][1];
      const float e1[3] = {p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]}, e2[3] = {p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2]};
      const float cr[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
      const bool flip = cr[0] * n[0] + cr[1] * n[1] + cr[2] * n[2] < 0;  // keep the winding counter-clockwise seen from outside
      uint32_t id[4];
      for (int i = 0; i < 4; ++i) id[i] = vert(p[i][0], p[i][1], p[i][2], n[0], n[1], n[2]);
      if (flip) { tri(id[0], id[2], id[1]); tri(id[0], id[3], id[2]); } else { tri(id[0], id[1], id[2]); tri(id[0], id[2], id[3]); }
    }
  } else if (k == Kind::Cylinder) {
    const int S = 40;
    for (int i = 0; i <= S; ++i) {
      const float a = 6.2831853f * (float)i / (float)S, c = std::cos(a), s = std::sin(a);
      vert(0.5f * c, 0.5f * s, -0.5f, c, s, 0);
      vert(0.5f * c, 0.5f * s, 0.5f, c, s, 0);
    }
    for (int i = 0; i < S; ++i) { const uint32_t a = (uint32_t)i * 2, b = a + 1, c = a + 2, e = a + 3; tri(a, c, b); tri(b, c, e); }
    for (int cap = 0; cap < 2; ++cap) {
      const float z = cap ? 0.5f : -0.5f, nz = cap ? 1.f : -1.f;
      const uint32_t centre = vert(0, 0, z, 0, 0, nz);
      const uint32_t first = (uint32_t)(m->positions.size() / 3);
      for (int i = 0; i < S; ++i) { const float a = 6.2831853f * (float)i / (float)S; vert(0.5f * std::cos(a), 0.5f * std::sin(a), z, 0, 0, nz); }
      for (int i = 0; i < S; ++i) { const uint32_t a = first + (uint32_t)i, b = first + (uint32_t)((i + 1) % S); if (cap) tri(centre, a, b); else tri(centre, b, a); }
    }
  } else {  // sphere
    const int LAT = 16, LON = 32;
    for (int i = 0; i <= LAT; ++i) {
      const float th = 3.14159265f * (float)i / (float)LAT, st = std::sin(th), ct = std::cos(th);
      for (int j = 0; j <= LON; ++j) { const float ph = 6.2831853f * (float)j / (float)LON; vert(0.5f * st * std::cos(ph), 0.5f * st * std::sin(ph), 0.5f * ct, st * std::cos(ph), st * std::sin(ph), ct); }
    }
    for (int i = 0; i < LAT; ++i)
      for (int j = 0; j < LON; ++j) {
        const uint32_t a = (uint32_t)(i * (LON + 1) + j), b = a + (uint32_t)LON + 1;
        if (i > 0) tri(a, a + 1, b);
        if (i < LAT - 1) tri(a + 1, b + 1, b);
      }
  }
  std::string e;
  m->Finalize(&e);
  return *cache.emplace((int)k, m).first->second;
}

struct Geo {
  const MeshAsset* a = nullptr;
  Vec3 scale{1, 1, 1}, tint{1, 1, 1};
};
Geo GeoOf(const Document& d, const Node& n) {
  Geo g;
  if (n.kind == Kind::Mesh || n.kind == Kind::Part) {
    auto it = d.assets.find(n.asset);
    if (it != d.assets.end()) { g.a = it->second.get(); g.scale = n.scale; g.tint = n.color; }
  } else if (n.kind == Kind::Box || n.kind == Kind::Cylinder || n.kind == Kind::Sphere) {
    g.a = &UnitShape(n.kind);
    g.scale = n.scale;
    g.tint = n.color;
  }
  return g;
}

/// The subtree root carries its world pose, every other node its parent-local pose.
Transform LocalPose(const Document& d, const Gathered& g, const Node& n) {
  if (!n.parent.empty() && g.index.count(n.parent)) return Transform{n.translation, n.rotation};
  return d.WorldOf(n.id);
}

std::string SafeName(std::string s) {
  for (char& c : s) if (!(std::isalnum((unsigned char)c) || c == '_')) c = '_';
  if (s.empty() || std::isdigit((unsigned char)s[0])) s.insert(s.begin(), '_');
  return s;
}
std::string F(double v) {
  char b[40];
  snprintf(b, sizeof b, "%.9g", v);
  return b;
}
bool WriteText(const fs::path& p, const std::string& text, std::string* err) {
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  if (!f) { if (err) *err = "cannot create " + p.filename().string(); return false; }
  f.write(text.data(), (std::streamsize)text.size());
  f.flush();
  if (!f) { if (err) *err = "write failed: " + p.filename().string(); return false; }
  return true;
}
std::string FileName(const fs::path& p) { auto u = p.filename().u8string(); return std::string(u.begin(), u.end()); }

/// Vertex p of an asset placed with scale S and pose w (the node scale applies to its own geometry only, never to children).
void PlaceVertex(const float* p, const float* n, const Vec3& s, const Transform& w, float* po, float* no) {
  const Vec3 q = core::Rotate(w.q, Vec3{p[0] * s.x, p[1] * s.y, p[2] * s.z});
  po[0] = (float)(w.t.x + q.x); po[1] = (float)(w.t.y + q.y); po[2] = (float)(w.t.z + q.z);
  Vec3 m = core::Rotate(w.q, Vec3{n[0] / s.x, n[1] / s.y, n[2] / s.z});
  const double l = std::sqrt(m.x * m.x + m.y * m.y + m.z * m.z);
  if (l > 1e-20) { m.x /= l; m.y /= l; m.z /= l; } else { m = {0, 0, 1}; }
  no[0] = (float)m.x; no[1] = (float)m.y; no[2] = (float)m.z;
}
bool MirrorsWinding(const Vec3& s) { return (s.x < 0) != (s.y < 0) != (s.z < 0); }

// ---------------------------------------------------------------- glTF binary
struct Bin {
  std::vector<uint8_t> data;
  Json views = Json::MakeArray(), accessors = Json::MakeArray();
  int AddView(const void* p, size_t bytes, int target) {
    while (data.size() % 4) data.push_back(0);
    Json v = Json::MakeObject();
    v.Set("buffer", 0).Set("byteOffset", (uint64_t)data.size()).Set("byteLength", (uint64_t)bytes).Set("target", target);
    data.insert(data.end(), (const uint8_t*)p, (const uint8_t*)p + bytes);
    views.Push(std::move(v));
    return (int)views.AsArray().size() - 1;
  }
  int AddAccessor(int view, size_t byteOffset, int comp, size_t count, const char* type, const std::vector<double>* mn = nullptr, const std::vector<double>* mx = nullptr) {
    Json a = Json::MakeObject();
    a.Set("bufferView", view).Set("byteOffset", (uint64_t)byteOffset).Set("componentType", comp).Set("count", (uint64_t)count).Set("type", type);
    if (mn) { Json j = Json::MakeArray(); for (double v : *mn) j.Push(v); a.Set("min", std::move(j)); }
    if (mx) { Json j = Json::MakeArray(); for (double v : *mx) j.Push(v); a.Set("max", std::move(j)); }
    accessors.Push(std::move(a));
    return (int)accessors.AsArray().size() - 1;
  }
};
Json Arr3(double a, double b, double c) { return Json(Json::Array{a, b, c}); }
Json Arr4(double a, double b, double c, double d) { return Json(Json::Array{a, b, c, d}); }
}  // namespace

std::string DetectExportFormat(const fs::path& p) {
  std::string e = p.extension().string();
  std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return (char)std::tolower(c); });
  if (e == ".glb") return "glb";
  if (e == ".obj") return "obj";
  if (e == ".stl") return "stl";
  if (e == ".usda" || e == ".usd") return "usda";
  if (e == ".urdf") return "urdf";
  return "";
}

bool ExportGlb(const Document& d, const ExportOptions& o, const fs::path& file, ExportStats* st, std::string* err) {
  Gathered g;
  if (!Gather(d, o.rootId, &g, err)) return false;
  Bin bin;
  struct AssetAcc { int pos = -1, nor = -1; std::vector<int> idx; };
  std::map<const MeshAsset*, AssetAcc> acc;
  Json materials = Json::MakeArray(), meshes = Json::MakeArray(), nodes = Json::MakeArray();
  std::map<std::string, int> matCache;
  auto material = [&](const core::MeshMaterial& m, const Vec3& tint) {
    char key[200];
    snprintf(key, sizeof key, "%.4f|%.4f|%.4f|%.3f|%.3f|%.3f", m.color[0] * tint.x, m.color[1] * tint.y, m.color[2] * tint.z, m.alpha, m.roughness, m.metallic);
    auto it = matCache.find(key);
    if (it != matCache.end()) return it->second;
    Json pbr = Json::MakeObject();
    pbr.Set("baseColorFactor", Arr4(std::clamp(m.color[0] * tint.x, 0.0, 1.0), std::clamp(m.color[1] * tint.y, 0.0, 1.0), std::clamp(m.color[2] * tint.z, 0.0, 1.0), m.alpha)).Set("metallicFactor", m.metallic).Set("roughnessFactor", m.roughness);
    Json mj = Json::MakeObject();
    mj.Set("name", m.name.empty() ? "material" : m.name).Set("pbrMetallicRoughness", std::move(pbr));
    if (m.alpha < 0.999) mj.Set("alphaMode", "BLEND");
    materials.Push(std::move(mj));
    return matCache[key] = (int)materials.AsArray().size() - 1;
  };
  std::vector<int> nodeIdx(g.nodes.size(), -1);
  std::vector<std::vector<int>> kids(g.nodes.size());
  std::vector<int> roots;
  for (size_t i = 0; i < g.nodes.size(); ++i) {
    const Node& n = *g.nodes[i];
    auto it = g.index.find(n.parent);
    if (!n.parent.empty() && it != g.index.end()) kids[(size_t)it->second].push_back((int)i); else roots.push_back((int)i);
  }
  // one glTF node per document node (pose only) plus a child node carrying the geometry and its scale: glTF would otherwise scale the children too
  std::vector<Json> out(g.nodes.size());
  std::vector<int> geomNode(g.nodes.size(), -1);
  for (size_t i = 0; i < g.nodes.size(); ++i) {
    const Node& n = *g.nodes[i];
    const Transform p = LocalPose(d, g, n);
    Json nj = Json::MakeObject();
    nj.Set("name", n.name).Set("translation", Arr3(p.t.x, p.t.y, p.t.z)).Set("rotation", Arr4(p.q.x, p.q.y, p.q.z, p.q.w));
    const Geo ge = GeoOf(d, n);
    if (ge.a && !ge.a->indices.empty()) {
      AssetAcc& a = acc[ge.a];
      if (a.pos < 0) {
        const size_t nv = ge.a->VertexCount();
        std::vector<double> mn{1e30, 1e30, 1e30}, mx{-1e30, -1e30, -1e30};
        for (size_t v = 0; v < nv; ++v) for (int k = 0; k < 3; ++k) { mn[(size_t)k] = std::min<double>(mn[(size_t)k], ge.a->positions[v * 3 + (size_t)k]); mx[(size_t)k] = std::max<double>(mx[(size_t)k], ge.a->positions[v * 3 + (size_t)k]); }
        a.pos = bin.AddAccessor(bin.AddView(ge.a->positions.data(), ge.a->positions.size() * 4, 34962), 0, 5126, nv, "VEC3", &mn, &mx);
        a.nor = bin.AddAccessor(bin.AddView(ge.a->normals.data(), ge.a->normals.size() * 4, 34962), 0, 5126, nv, "VEC3");
        const int iv = bin.AddView(ge.a->indices.data(), ge.a->indices.size() * 4, 34963);
        for (const auto& sm : ge.a->submeshes) a.idx.push_back(bin.AddAccessor(iv, (size_t)sm.firstIndex * 4, 5125, sm.indexCount, "SCALAR"));
      }
      Json prims = Json::MakeArray();
      for (size_t s = 0; s < ge.a->submeshes.size(); ++s) {
        Json pr = Json::MakeObject();
        pr.Set("attributes", Json::MakeObject().Set("POSITION", a.pos).Set("NORMAL", a.nor)).Set("indices", a.idx[s]).Set("mode", 4);
        pr.Set("material", material(ge.a->materials[ge.a->submeshes[s].material], ge.tint));
        prims.Push(std::move(pr));
      }
      meshes.Push(Json::MakeObject().Set("name", n.name).Set("primitives", std::move(prims)));
      Json gj = Json::MakeObject();
      gj.Set("name", n.name + "_geometry").Set("mesh", (int)meshes.AsArray().size() - 1).Set("scale", Arr3(ge.scale.x, ge.scale.y, ge.scale.z));
      geomNode[i] = (int)nodes.AsArray().size();
      nodes.Push(std::move(gj));
      st->geometries++;
      st->triangles += ge.a->TriangleCount();
    }
    out[i] = std::move(nj);
  }
  // assign indices: geometry nodes are already in `nodes`; append the pose nodes after them
  std::vector<int> poseIdx(g.nodes.size());
  for (size_t i = 0; i < g.nodes.size(); ++i) poseIdx[i] = (int)nodes.AsArray().size() + (int)i;
  for (size_t i = 0; i < g.nodes.size(); ++i) {
    Json ch = Json::MakeArray();
    if (geomNode[i] >= 0) ch.Push(geomNode[i]);
    for (int k : kids[i]) ch.Push(poseIdx[(size_t)k]);
    if (!ch.AsArray().empty()) out[i].Set("children", std::move(ch));
  }
  for (size_t i = 0; i < g.nodes.size(); ++i) nodes.Push(std::move(out[i]));
  // glTF is Y-up: one root node turns the document's Z-up frame into it (x, y, z) -> (x, z, -y)
  Json rootKids = Json::MakeArray();
  for (int r : roots) rootKids.Push(poseIdx[(size_t)r]);
  const int rootNode = (int)nodes.AsArray().size();
  nodes.Push(Json::MakeObject().Set("name", "Z_up_to_Y_up").Set("rotation", Arr4(-0.70710678118654752, 0, 0, 0.70710678118654752)).Set("children", std::move(rootKids)));
  Json root = Json::MakeObject();
  root.Set("asset", Json::MakeObject().Set("version", "2.0").Set("generator", "Anishape"));
  root.Set("scene", 0).Set("scenes", Json(Json::Array{Json::MakeObject().Set("name", "Anishape").Set("nodes", Json(Json::Array{rootNode}))}));
  root.Set("nodes", std::move(nodes)).Set("meshes", std::move(meshes)).Set("materials", std::move(materials));
  root.Set("buffers", Json(Json::Array{Json::MakeObject().Set("byteLength", (uint64_t)bin.data.size())}));
  root.Set("bufferViews", std::move(bin.views)).Set("accessors", std::move(bin.accessors));
  std::string js = root.Dump();
  while (js.size() % 4) js += ' ';
  while (bin.data.size() % 4) bin.data.push_back(0);
  const uint32_t total = (uint32_t)(12 + 8 + js.size() + 8 + bin.data.size());
  std::ofstream f(file, std::ios::binary | std::ios::trunc);
  if (!f) { if (err) *err = "cannot create " + FileName(file); return false; }
  auto u32 = [&](uint32_t v) { f.write((const char*)&v, 4); };
  f.write("glTF", 4); u32(2); u32(total);
  u32((uint32_t)js.size()); f.write("JSON", 4); f.write(js.data(), (std::streamsize)js.size());
  u32((uint32_t)bin.data.size()); f.write("BIN\0", 4); f.write((const char*)bin.data.data(), (std::streamsize)bin.data.size());
  f.flush();
  if (!f) { if (err) *err = "write failed"; return false; }
  st->nodes = g.nodes.size();
  st->files.push_back(FileName(file));
  for (const auto* n : g.nodes) if (n->kind == Kind::Part) { st->warnings.push_back("parametric parts are exported as their tessellated mesh (the feature history stays in the .anishape project)"); break; }
  return true;
}

// ---------------------------------------------------------------- OBJ (+MTL) and binary STL: everything baked to world space
bool ExportObj(const Document& d, const ExportOptions& o, const fs::path& file, ExportStats* st, std::string* err) {
  Gathered g;
  if (!Gather(d, o.rootId, &g, err)) return false;
  std::string obj, mtl;
  const std::string mtlName = FileName(fs::path(file).replace_extension(".mtl"));
  obj += "# Anishape OBJ export (metres, Z up)\nmtllib " + mtlName + "\n";
  uint64_t base = 1;
  std::set<std::string> usedMat;
  std::map<std::string, std::string> nameOf;
  std::string lineBuf;
  for (const Node* n : g.nodes) {
    const Geo ge = GeoOf(d, *n);
    if (!ge.a) continue;
    const Transform w = d.WorldOf(n->id);
    obj += "o " + SafeName(n->name) + "\n";
    const size_t nv = ge.a->VertexCount();
    std::vector<float> po(nv * 3), no(nv * 3);
    for (size_t v = 0; v < nv; ++v) PlaceVertex(&ge.a->positions[v * 3], &ge.a->normals[v * 3], ge.scale, w, &po[v * 3], &no[v * 3]);
    char b[160];
    for (size_t v = 0; v < nv; ++v) { snprintf(b, sizeof b, "v %.7g %.7g %.7g\n", po[v * 3], po[v * 3 + 1], po[v * 3 + 2]); obj += b; }
    for (size_t v = 0; v < nv; ++v) { snprintf(b, sizeof b, "vn %.6g %.6g %.6g\n", no[v * 3], no[v * 3 + 1], no[v * 3 + 2]); obj += b; }
    const bool flip = MirrorsWinding(ge.scale);
    for (const auto& sm : ge.a->submeshes) {
      const auto& m = ge.a->materials[sm.material];
      char key[200];
      snprintf(key, sizeof key, "%.4f|%.4f|%.4f|%.3f", m.color[0] * ge.tint.x, m.color[1] * ge.tint.y, m.color[2] * ge.tint.z, m.alpha);
      auto it = nameOf.find(key);
      if (it == nameOf.end()) {
        const std::string nm = "mat_" + std::to_string(nameOf.size());
        it = nameOf.emplace(key, nm).first;
        snprintf(b, sizeof b, "newmtl %s\nKd %.4f %.4f %.4f\nd %.3f\n\n", nm.c_str(), std::clamp(m.color[0] * ge.tint.x, 0.0, 1.0), std::clamp(m.color[1] * ge.tint.y, 0.0, 1.0), std::clamp(m.color[2] * ge.tint.z, 0.0, 1.0), m.alpha);
        mtl += b;
      }
      obj += "usemtl " + it->second + "\n";
      for (uint32_t t = 0; t < sm.indexCount; t += 3) {
        uint64_t i0 = base + ge.a->indices[sm.firstIndex + t], i1 = base + ge.a->indices[sm.firstIndex + t + 1], i2 = base + ge.a->indices[sm.firstIndex + t + 2];
        if (flip) std::swap(i1, i2);
        snprintf(b, sizeof b, "f %llu//%llu %llu//%llu %llu//%llu\n", (unsigned long long)i0, (unsigned long long)i0, (unsigned long long)i1, (unsigned long long)i1, (unsigned long long)i2, (unsigned long long)i2);
        obj += b;
      }
    }
    base += nv;
    st->geometries++;
    st->triangles += ge.a->TriangleCount();
  }
  if (st->geometries == 0) { if (err) *err = "nothing in the selection has geometry"; return false; }
  if (!WriteText(file, obj, err) || !WriteText(fs::path(file).replace_extension(".mtl"), mtl, err)) return false;
  st->nodes = g.nodes.size();
  st->files = {FileName(file), mtlName};
  st->warnings.push_back("OBJ has no hierarchy or joints: every part is exported at its world pose");
  return true;
}

bool ExportSceneStl(const Document& d, const ExportOptions& o, const fs::path& file, ExportStats* st, std::string* err) {
  Gathered g;
  if (!Gather(d, o.rootId, &g, err)) return false;
  std::vector<float> tris;  // 9 floats per triangle
  for (const Node* n : g.nodes) {
    const Geo ge = GeoOf(d, *n);
    if (!ge.a) continue;
    const Transform w = d.WorldOf(n->id);
    const size_t nv = ge.a->VertexCount();
    std::vector<float> po(nv * 3), no(nv * 3);
    for (size_t v = 0; v < nv; ++v) PlaceVertex(&ge.a->positions[v * 3], &ge.a->normals[v * 3], ge.scale, w, &po[v * 3], &no[v * 3]);
    const bool flip = MirrorsWinding(ge.scale);
    for (size_t t = 0; t + 2 < ge.a->indices.size(); t += 3) {
      uint32_t i[3] = {ge.a->indices[t], ge.a->indices[t + 1], ge.a->indices[t + 2]};
      if (flip) std::swap(i[1], i[2]);
      for (int k = 0; k < 3; ++k) for (int c = 0; c < 3; ++c) tris.push_back(po[(size_t)i[k] * 3 + (size_t)c] * (float)o.stlScale);
    }
    st->geometries++;
  }
  if (tris.empty()) { if (err) *err = "nothing in the selection has geometry"; return false; }
  std::ofstream f(file, std::ios::binary | std::ios::trunc);
  if (!f) { if (err) *err = "cannot create " + FileName(file); return false; }
  char header[80] = {};
  snprintf(header, sizeof header, "Anishape scene STL, unit scale %g", o.stlScale);
  f.write(header, 80);
  const uint32_t nt = (uint32_t)(tris.size() / 9);
  f.write((const char*)&nt, 4);
  for (uint32_t t = 0; t < nt; ++t) {
    const float* p = &tris[(size_t)t * 9];
    const double e1[3] = {p[3] - (double)p[0], p[4] - (double)p[1], p[5] - (double)p[2]}, e2[3] = {p[6] - (double)p[0], p[7] - (double)p[1], p[8] - (double)p[2]};
    double nx = e1[1] * e2[2] - e1[2] * e2[1], ny = e1[2] * e2[0] - e1[0] * e2[2], nz = e1[0] * e2[1] - e1[1] * e2[0];
    const double l = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (l > 0) { nx /= l; ny /= l; nz /= l; }
    const float nf[3] = {(float)nx, (float)ny, (float)nz};
    f.write((const char*)nf, 12);
    f.write((const char*)p, 36);
    const uint16_t attr = 0;
    f.write((const char*)&attr, 2);
  }
  f.flush();
  if (!f) { if (err) *err = "write failed"; return false; }
  st->nodes = g.nodes.size();
  st->triangles = nt;
  st->files = {FileName(file)};
  st->warnings.push_back("STL has no colours, hierarchy or joints; all parts are merged at their world pose");
  return true;
}

// ---------------------------------------------------------------- USD (ASCII)
bool ExportUsda(const Document& d, const ExportOptions& o, const fs::path& file, ExportStats* st, std::string* err) {
  Gathered g;
  if (!Gather(d, o.rootId, &g, err)) return false;
  std::vector<std::vector<int>> kids(g.nodes.size());
  std::vector<int> roots;
  for (size_t i = 0; i < g.nodes.size(); ++i) {
    auto it = g.index.find(g.nodes[i]->parent);
    if (!g.nodes[i]->parent.empty() && it != g.index.end()) kids[(size_t)it->second].push_back((int)i); else roots.push_back((int)i);
  }
  std::string usd, mats;
  usd.reserve(1 << 20);
  usd += "#usda 1.0\n(\n    defaultPrim = \"Anishape\"\n    doc = \"Exported by Anishape. Z up, metres. Joints are UsdPhysics joints plus anishape:joint attributes for an exact round trip.\"\n    metersPerUnit = 1\n    upAxis = \"Z\"\n)\n\n";
  usd += "def Xform \"Anishape\"\n{\n";
  std::map<std::string, int> matIds;
  auto matPath = [&](const core::MeshMaterial& m, const Vec3& tint) {
    char key[200];
    snprintf(key, sizeof key, "%.4f|%.4f|%.4f|%.3f|%.3f|%.3f", m.color[0] * tint.x, m.color[1] * tint.y, m.color[2] * tint.z, m.alpha, m.roughness, m.metallic);
    auto it = matIds.find(key);
    if (it == matIds.end()) {
      const int id = (int)matIds.size();
      it = matIds.emplace(key, id).first;
      const std::string nm = "mat_" + std::to_string(id);
      mats += "        def Material \"" + nm + "\"\n        {\n            token outputs:surface.connect = </Anishape/Materials/" + nm + "/pbr.outputs:surface>\n            def Shader \"pbr\"\n            {\n                uniform token info:id = \"UsdPreviewSurface\"\n";
      mats += "                color3f inputs:diffuseColor = (" + F(std::clamp(m.color[0] * tint.x, 0.0, 1.0)) + ", " + F(std::clamp(m.color[1] * tint.y, 0.0, 1.0)) + ", " + F(std::clamp(m.color[2] * tint.z, 0.0, 1.0)) + ")\n";
      mats += "                float inputs:roughness = " + F(m.roughness) + "\n                float inputs:metallic = " + F(m.metallic) + "\n                float inputs:opacity = " + F(m.alpha) + "\n                token outputs:surface\n            }\n        }\n";
    }
    return "</Anishape/Materials/mat_" + std::to_string(it->second) + ">";
  };
  // UsdPhysics (what Isaac Sim reads): link frames are rigid bodies (a body nested in another body resets its transform stack and carries
  // its world pose, as PhysX requires), every joint becomes a Physics*Joint prim with body0 / body1 and joint frames, the base link is
  // the articulation root. Mass, inertia and collision shapes are NOT authored (the document does not store them).
  std::vector<char> isBody(g.nodes.size(), 0), isArtRoot(g.nodes.size(), 0);
  bool anyJoint = false;
  for (size_t i = 0; i < g.nodes.size(); ++i) {
    if (g.nodes[i]->joint.empty()) continue;
    anyJoint = true;
    isBody[i] = 1;
    auto it = g.index.find(g.nodes[i]->parent);
    if (it != g.index.end()) isBody[(size_t)it->second] = 1;
  }
  for (size_t i = 0; i < g.nodes.size(); ++i) {
    if (!isBody[i] || !g.nodes[i]->joint.empty()) continue;
    bool bodyAbove = false;
    for (auto it = g.index.find(g.nodes[i]->parent); it != g.index.end(); it = g.index.find(g.nodes[(size_t)it->second]->parent)) bodyAbove = bodyAbove || isBody[(size_t)it->second];
    isArtRoot[i] = !bodyAbove;
  }
  std::vector<std::string> usdPath(g.nodes.size());
  std::function<void(int, int, const std::string&, bool)> emit = [&](int i, int depth, const std::string& parentPath, bool bodyAbove) {
    const Node& n = *g.nodes[(size_t)i];
    const std::string pad((size_t)(depth + 1) * 4, ' ');
    const Transform p = LocalPose(d, g, n);
    std::set<std::string> used;
    auto uniq = [&](std::string s) { std::string r = s; for (int k = 2; used.count(r); ++k) r = s + "_" + std::to_string(k); used.insert(r); return r; };
    const std::string primName = SafeName(n.name) + "_" + std::to_string(i);
    const std::string path = parentPath + "/" + primName;
    usdPath[(size_t)i] = path;
    const bool resetStack = isBody[(size_t)i] && bodyAbove;
    const Transform xf = resetStack ? d.WorldOf(n.id) : p;
    usd += pad + "def Xform \"" + primName + "\"";
    if (isBody[(size_t)i]) usd += " (\n" + pad + "    prepend apiSchemas = [\"PhysicsRigidBodyAPI\"" + (isArtRoot[(size_t)i] ? ", \"PhysicsArticulationRootAPI\"" : "") + "]\n" + pad + ")";
    usd += "\n" + pad + "{\n";
    usd += pad + "    custom string anishape:name = '" + [&] { std::string s; for (char c : n.name) { if (c == '\'' || c == '\\') s += '\\'; s += c; } return s; }() + "'\n";
    usd += pad + "    double3 xformOp:translate = (" + F(xf.t.x) + ", " + F(xf.t.y) + ", " + F(xf.t.z) + ")\n";
    usd += pad + "    quatf xformOp:orient = (" + F(xf.q.w) + ", " + F(xf.q.x) + ", " + F(xf.q.y) + ", " + F(xf.q.z) + ")\n";
    usd += pad + std::string("    uniform token[] xformOpOrder = [") + (resetStack ? "\"!resetXformStack!\", " : "") + "\"xformOp:translate\", \"xformOp:orient\"]\n";
    if (!n.joint.empty()) usd += pad + "    custom string anishape:joint = '" + n.joint + "'\n";
    if (!n.joint.empty()) {
      std::string perr;
      const Json jj = Json::Parse(n.joint, &perr);
      auto pit = g.index.find(n.parent);
      if (perr.empty() && pit != g.index.end() && !usdPath[(size_t)pit->second].empty()) {
        const std::string type = jj["type"].AsString();
        const char* jt = type == "revolute" || type == "continuous" ? "PhysicsRevoluteJoint" : type == "prismatic" ? "PhysicsPrismaticJoint" : "PhysicsFixedJoint";
        const auto& ax = jj["axis"].AsArray();
        Vec3 a{ax.size() > 2 ? ax[0].AsNumber() : 1, ax.size() > 2 ? ax[1].AsNumber() : 0, ax.size() > 2 ? ax[2].AsNumber() : 0};
        const double al = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
        if (al > 1e-12) { a.x /= al; a.y /= al; a.z /= al; } else a = {1, 0, 0};
        Quat R;  // takes the physics axis (X) onto the joint axis
        if (a.x < -0.999999) R = Quat{0, 0, 1, 0};
        else R = core::Normalized(Quat{0, -a.z, a.y, 1 + a.x});
        const bool moving = std::string(jt) != "PhysicsFixedJoint";
        if (!moving) R = Quat{};
        const auto& oq = jj["origin"]["q"].AsArray();
        const auto& ot = jj["origin"]["t"].AsArray();
        const Quat origin = oq.size() == 4 ? core::Normalized(Quat{oq[0].AsNumber(), oq[1].AsNumber(), oq[2].AsNumber(), oq[3].AsNumber()}) : p.q;
        const Vec3 originT = ot.size() == 3 ? Vec3{ot[0].AsNumber(), ot[1].AsNumber(), ot[2].AsNumber()} : p.t;
        const Quat r0 = core::Mul(origin, R);
        const std::string jp = pad + "    ";
        usd += jp + "def " + jt + " \"" + uniq("joint_" + SafeName(n.name)) + "\"\n" + jp + "{\n";
        usd += jp + "    rel physics:body0 = <" + usdPath[(size_t)pit->second] + ">\n" + jp + "    rel physics:body1 = <" + path + ">\n";
        usd += jp + "    point3f physics:localPos0 = (" + F(originT.x) + ", " + F(originT.y) + ", " + F(originT.z) + ")\n" + jp + "    point3f physics:localPos1 = (0, 0, 0)\n";
        usd += jp + "    quatf physics:localRot0 = (" + F(r0.w) + ", " + F(r0.x) + ", " + F(r0.y) + ", " + F(r0.z) + ")\n";
        usd += jp + "    quatf physics:localRot1 = (" + F(R.w) + ", " + F(R.x) + ", " + F(R.y) + ", " + F(R.z) + ")\n";
        if (moving) usd += jp + "    uniform token physics:axis = \"X\"\n";
        if (moving && jj["limited"].AsBool()) {
          const double k = type == "prismatic" ? 1.0 : 180.0 / 3.14159265358979323846;  // revolute limits are degrees in UsdPhysics
          usd += jp + "    float physics:lowerLimit = " + F(jj["lower"].AsNumber() * k) + "\n" + jp + "    float physics:upperLimit = " + F(jj["upper"].AsNumber() * k) + "\n";
        }
        usd += jp + "}\n";
      }
    }
    if (!n.visible) usd += pad + "    token visibility = \"invisible\"\n";
    const Geo ge = GeoOf(d, n);
    if (ge.a) {
      const std::string scale = "(" + F(ge.scale.x) + ", " + F(ge.scale.y) + ", " + F(ge.scale.z) + ")";
      const bool prim = n.kind == Kind::Box || n.kind == Kind::Cylinder || n.kind == Kind::Sphere;
      const auto& m0 = ge.a->materials.empty() ? core::MeshMaterial{} : ge.a->materials[0];
      if (prim) {
        const std::string type = n.kind == Kind::Box ? "Cube" : n.kind == Kind::Cylinder ? "Cylinder" : "Sphere";
        usd += pad + "    def " + type + " \"geometry\" (\n" + pad + "        prepend apiSchemas = [\"MaterialBindingAPI\"]\n" + pad + "    )\n" + pad + "    {\n";
        if (n.kind == Kind::Box) usd += pad + "        double size = 1\n";
        else if (n.kind == Kind::Cylinder) usd += pad + "        double height = 1\n" + pad + "        double radius = 0.5\n" + pad + "        uniform token axis = \"Z\"\n";
        else usd += pad + "        double radius = 0.5\n";
        usd += pad + "        double3 xformOp:scale = " + scale + "\n" + pad + "        uniform token[] xformOpOrder = [\"xformOp:scale\"]\n";
        usd += pad + "        rel material:binding = " + matPath(m0, ge.tint) + "\n" + pad + "    }\n";
      } else {
        int part = 0;
        for (const auto& sm : ge.a->submeshes) {  // one Mesh per material range, re-indexed so each carries only its own points
          std::map<uint32_t, uint32_t> remap;
          std::vector<uint32_t> ids;
          std::string pts, nrm, fi;
          for (uint32_t t = 0; t < sm.indexCount; ++t) {
            const uint32_t v = ge.a->indices[sm.firstIndex + t];
            auto it = remap.find(v);
            if (it == remap.end()) {
              it = remap.emplace(v, (uint32_t)remap.size()).first;
              pts += (pts.empty() ? "(" : ", (") + F(ge.a->positions[v * 3]) + ", " + F(ge.a->positions[v * 3 + 1]) + ", " + F(ge.a->positions[v * 3 + 2]) + ")";
              nrm += (nrm.empty() ? "(" : ", (") + F(ge.a->normals[v * 3]) + ", " + F(ge.a->normals[v * 3 + 1]) + ", " + F(ge.a->normals[v * 3 + 2]) + ")";
            }
            fi += (fi.empty() ? "" : ", ") + std::to_string(it->second);
          }
          std::string counts;
          for (uint32_t t = 0; t < sm.indexCount / 3; ++t) counts += (t ? ", 3" : "3");
          usd += pad + "    def Mesh \"" + uniq("geometry_" + std::to_string(part++)) + "\" (\n" + pad + "        prepend apiSchemas = [\"MaterialBindingAPI\"]\n" + pad + "    )\n" + pad + "    {\n";
          usd += pad + "        int[] faceVertexCounts = [" + counts + "]\n" + pad + "        int[] faceVertexIndices = [" + fi + "]\n";
          usd += pad + "        point3f[] points = [" + pts + "]\n" + pad + "        normal3f[] normals = [" + nrm + "] (\n" + pad + "            interpolation = \"vertex\"\n" + pad + "        )\n";
          usd += pad + "        uniform token subdivisionScheme = \"none\"\n" + pad + "        uniform bool doubleSided = false\n";
          usd += pad + "        double3 xformOp:scale = " + scale + "\n" + pad + "        uniform token[] xformOpOrder = [\"xformOp:scale\"]\n";
          usd += pad + "        rel material:binding = " + matPath(ge.a->materials[sm.material], ge.tint) + "\n" + pad + "    }\n";
        }
      }
      st->geometries++;
      st->triangles += ge.a->TriangleCount();
    }
    for (int k : kids[(size_t)i]) emit(k, depth + 1, path, bodyAbove || isBody[(size_t)i]);
    usd += pad + "}\n";
  };
  for (int r : roots) emit(r, 0, "/Anishape", false);
  usd += "    def Scope \"Materials\"\n    {\n" + mats + "    }\n}\n";
  if (!WriteText(file, usd, err)) return false;
  st->nodes = g.nodes.size();
  st->files = {FileName(file)};
  st->warnings.push_back(anyJoint ? "written as ASCII USD (.usda) with UsdPhysics rigid bodies, joints and an articulation root (the layout Isaac Sim reads); mass, inertia and collision shapes are not authored; not validated with Pixar's USD tools"
                                   : "written as ASCII USD (.usda); not validated with Pixar's USD tools");
  return true;
}

// ---------------------------------------------------------------- URDF
namespace {
void ToRpy(const Quat& q, double* r) {
  const double x = q.x, y = q.y, z = q.z, w = q.w;
  const double r20 = 2 * (x * z - w * y);
  const double pitch = std::asin(std::clamp(-r20, -1.0, 1.0));
  if (std::fabs(r20) > 0.999999) {
    r[0] = 0; r[1] = pitch;
    r[2] = std::atan2(-2 * (x * y - w * z), 1 - 2 * (x * x + z * z));
  } else {
    r[0] = std::atan2(2 * (y * z + w * x), 1 - 2 * (x * x + y * y));
    r[1] = pitch;
    r[2] = std::atan2(2 * (x * y + w * z), 1 - 2 * (y * y + z * z));
  }
}
std::string Xml(const std::string& s) {
  std::string o;
  for (char c : s) { if (c == '&') o += "&amp;"; else if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '"') o += "&quot;"; else o += c; }
  return o;
}
}  // namespace

bool ExportUrdf(const Document& d, const ExportOptions& o, const fs::path& file, ExportStats* st, std::string* err) {
  // the robot root: the requested node, or the first parentless frame that has joint-bearing links below it
  std::string rootId = o.rootId;
  if (rootId.empty()) {
    for (const auto& n : d.nodes) {
      if (!n.parent.empty() || n.kind != Kind::Frame) continue;
      for (const auto& id : d.SubtreeOf(n.id)) if (!d.Find(id)->joint.empty()) { rootId = n.id; break; }
      if (!rootId.empty()) break;
    }
  }
  if (rootId.empty()) { if (err) *err = "no robot found: import a URDF first (a robot is a frame with link frames that carry joints)"; return false; }
  Gathered g;
  if (!Gather(d, rootId, &g, err)) return false;
  const Node& robotRoot = *g.nodes[0];
  if (robotRoot.kind != Kind::Frame) { if (err) *err = "the selected node is not a robot (select the robot's root frame)"; return false; }
  // links = frame nodes below the root; visuals = their non-frame children
  std::vector<int> links;
  std::map<std::string, int> linkOf;  // node id -> link slot
  for (size_t i = 1; i < g.nodes.size(); ++i)
    if (g.nodes[i]->kind == Kind::Frame) { linkOf[g.nodes[i]->id] = (int)links.size(); links.push_back((int)i); }
  if (links.empty()) { if (err) *err = "the robot has no links (frame nodes)"; return false; }
  std::set<std::string> usedNames;
  std::vector<std::string> linkName(links.size());
  for (size_t k = 0; k < links.size(); ++k) { std::string b = SafeName(g.nodes[(size_t)links[k]]->name), r = b; for (int c = 2; usedNames.count(r); ++c) r = b + "_" + std::to_string(c); usedNames.insert(r); linkName[k] = r; }
  const std::string stem = SafeName(fs::path(file).stem().string());
  const fs::path meshDir = fs::path(file).parent_path() / (stem + "_meshes");
  std::map<const MeshAsset*, std::string> meshFile;
  std::string x = "<?xml version=\"1.0\"?>\n<!-- Exported by Anishape. Metres, radians. Inertial data is not stored by Anishape and is not written. -->\n<robot name=\"" + Xml(SafeName(robotRoot.name)) + "\">\n";
  std::string joints;
  int rootLinks = 0;
  for (size_t k = 0; k < links.size(); ++k) {
    const Node& ln = *g.nodes[(size_t)links[k]];
    x += "  <link name=\"" + linkName[k] + "\">\n";
    for (const auto& id : d.ChildrenOf(ln.id)) {
      const Node* c = d.Find(id);
      if (!c || c->kind == Kind::Frame) continue;
      const Geo ge = GeoOf(d, *c);
      if (!ge.a) continue;
      double rpy[3];
      ToRpy(c->rotation, rpy);
      x += "    <visual name=\"" + Xml(SafeName(c->name)) + "\">\n      <origin xyz=\"" + F(c->translation.x) + " " + F(c->translation.y) + " " + F(c->translation.z) + "\" rpy=\"" + F(rpy[0]) + " " + F(rpy[1]) + " " + F(rpy[2]) + "\"/>\n      <geometry>\n";
      if (c->kind == Kind::Box) x += "        <box size=\"" + F(c->scale.x) + " " + F(c->scale.y) + " " + F(c->scale.z) + "\"/>\n";
      else if (c->kind == Kind::Cylinder) x += "        <cylinder radius=\"" + F(c->scale.x / 2) + "\" length=\"" + F(c->scale.z) + "\"/>\n";
      else if (c->kind == Kind::Sphere) { x += "        <sphere radius=\"" + F(c->scale.x / 2) + "\"/>\n"; if (std::fabs(c->scale.x - c->scale.y) > 1e-9 || std::fabs(c->scale.x - c->scale.z) > 1e-9) st->warnings.push_back("sphere '" + c->name + "' is not round; URDF spheres are, so its X size is used"); }
      else {
        auto it = meshFile.find(ge.a);
        if (it == meshFile.end()) {
          std::error_code ec;
          fs::create_directories(meshDir, ec);
          const std::string name = SafeName(c->name) + "_" + ge.a->id.substr(0, 8) + ".stl";
          if (!ExportStl(*ge.a, meshDir / name, 1.0, err)) return false;
          it = meshFile.emplace(ge.a, stem + "_meshes/" + name).first;
          st->files.push_back(it->second);
        }
        x += "        <mesh filename=\"" + Xml(it->second) + "\"";
        if (std::fabs(c->scale.x - 1) > 1e-9 || std::fabs(c->scale.y - 1) > 1e-9 || std::fabs(c->scale.z - 1) > 1e-9) x += " scale=\"" + F(c->scale.x) + " " + F(c->scale.y) + " " + F(c->scale.z) + "\"";
        x += "/>\n";
      }
      x += "      </geometry>\n";
      if (std::fabs(c->color.x - 1) > 1e-3 || std::fabs(c->color.y - 1) > 1e-3 || std::fabs(c->color.z - 1) > 1e-3 || c->kind != Kind::Mesh)
        x += "      <material name=\"m_" + std::to_string(st->geometries) + "\"><color rgba=\"" + F(c->color.x) + " " + F(c->color.y) + " " + F(c->color.z) + " 1\"/></material>\n";
      x += "    </visual>\n";
      st->geometries++;
      st->triangles += ge.a->TriangleCount();
    }
    x += "  </link>\n";
    // the joint to the parent link
    auto pit = linkOf.find(ln.parent);
    if (pit == linkOf.end()) { ++rootLinks; continue; }
    std::string type = "fixed", axis = "1 0 0", limit;
    double ot[3] = {ln.translation.x, ln.translation.y, ln.translation.z}, orpy[3];
    Quat oq = ln.rotation;
    std::string jname = linkName[k] + "_joint";
    if (!ln.joint.empty()) {
      std::string pe;
      const Json j = Json::Parse(ln.joint, &pe);
      type = j["type"].AsString();
      const auto& a = j["axis"].AsArray();
      if (a.size() == 3) axis = F(a[0].AsNumber()) + " " + F(a[1].AsNumber()) + " " + F(a[2].AsNumber());
      const auto& t = j["origin"]["t"].AsArray();
      const auto& q = j["origin"]["q"].AsArray();
      if (t.size() == 3 && q.size() == 4) { for (int c = 0; c < 3; ++c) ot[c] = t[(size_t)c].AsNumber(); oq = {q[0].AsNumber(), q[1].AsNumber(), q[2].AsNumber(), q[3].AsNumber()}; }  // the joint origin at q = 0, not the current pose
      if (!j["name"].AsString().empty()) jname = SafeName(j["name"].AsString());
      if (type == "revolute" || type == "prismatic") limit = "      <limit lower=\"" + F(j["lower"].AsNumber()) + "\" upper=\"" + F(j["upper"].AsNumber()) + "\" effort=\"" + F(j["effort"].AsNumber()) + "\" velocity=\"" + F(j["velocity"].AsNumber()) + "\"/>\n";
      if ((type == "revolute" || type == "prismatic") && !j["limited"].AsBool()) limit = "      <limit lower=\"-1000\" upper=\"1000\" effort=\"0\" velocity=\"0\"/>\n";
    }
    ToRpy(oq, orpy);
    joints += "  <joint name=\"" + Xml(jname) + "_" + std::to_string(k) + "\" type=\"" + type + "\">\n    <parent link=\"" + linkName[(size_t)pit->second] + "\"/>\n    <child link=\"" + linkName[k] + "\"/>\n    <origin xyz=\"" + F(ot[0]) + " " + F(ot[1]) + " " + F(ot[2]) + "\" rpy=\"" + F(orpy[0]) + " " + F(orpy[1]) + " " + F(orpy[2]) + "\"/>\n";
    if (type != "fixed") joints += "    <axis xyz=\"" + axis + "\"/>\n" + limit;
    joints += "  </joint>\n";
  }
  if (rootLinks != 1) { if (err) *err = "the robot has " + std::to_string(rootLinks) + " root links; a URDF needs exactly one tree"; return false; }
  x += joints + "</robot>\n";
  if (!WriteText(file, x, err)) return false;
  st->nodes = g.nodes.size();
  st->files.insert(st->files.begin(), FileName(file));
  st->warnings.push_back("meshes are written as STL (colours and per-material shading are not kept); inertial and collision data are not stored by Anishape");
  return true;
}

bool ExportByFormat(const std::string& format, const Document& d, const ExportOptions& o, const fs::path& file, ExportStats* st, std::string* err) {
  if (format == "glb") return ExportGlb(d, o, file, st, err);
  if (format == "obj") return ExportObj(d, o, file, st, err);
  if (format == "stl") return ExportSceneStl(d, o, file, st, err);
  if (format == "usda") return ExportUsda(d, o, file, st, err);
  if (format == "urdf") return ExportUrdf(d, o, file, st, err);
  if (err) *err = "unsupported export format '" + format + "' (glb, obj, stl, usda, urdf)";
  return false;
}

}  // namespace anishape::io
