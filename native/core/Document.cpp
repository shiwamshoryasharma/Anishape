#include "Document.h"
#include "Material.h"

#include <algorithm>
#include <cstdio>
#include <random>
#include <set>

namespace anishape::core {

// ---------------------------------------------------------------- math
Quat Mul(const Quat& a, const Quat& b) {
  return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
          a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
Quat Normalized(const Quat& q) {
  double n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
  if (!(n > 1e-12) || !std::isfinite(n)) return {0, 0, 0, 1};
  return {q.x / n, q.y / n, q.z / n, q.w / n};
}
Quat Conjugate(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }
Vec3 Rotate(const Quat& q, const Vec3& v) {
  Quat r = Mul(Mul(q, Quat{v.x, v.y, v.z, 0}), Conjugate(q));
  return {r.x, r.y, r.z};
}
Quat FromRpy(double roll, double pitch, double yaw) {
  Quat qx{std::sin(roll / 2), 0, 0, std::cos(roll / 2)};
  Quat qy{0, std::sin(pitch / 2), 0, std::cos(pitch / 2)};
  Quat qz{0, 0, std::sin(yaw / 2), std::cos(yaw / 2)};
  return Normalized(Mul(qz, Mul(qy, qx)));
}
Transform Compose(const Transform& p, const Transform& l) {
  Vec3 r = Rotate(p.q, l.t);
  return {{p.t.x + r.x, p.t.y + r.y, p.t.z + r.z}, Normalized(Mul(p.q, l.q))};
}
Transform Inverse(const Transform& a) {
  Quat qi = Conjugate(a.q);
  Vec3 t = Rotate(qi, a.t);
  return {{-t.x, -t.y, -t.z}, qi};
}

const char* KindName(Kind k) {
  switch (k) {
    case Kind::Box: return "box";
    case Kind::Cylinder: return "cylinder";
    case Kind::Sphere: return "sphere";
    case Kind::Frame: return "frame";
    case Kind::Mesh: return "mesh";
    case Kind::Part: return "part";
  }
  return "box";
}
bool KindFromName(const std::string& s, Kind* out) {
  for (Kind k : {Kind::Box, Kind::Cylinder, Kind::Sphere, Kind::Frame, Kind::Mesh, Kind::Part})
    if (s == KindName(k)) { *out = k; return true; }
  return false;
}

// ---------------------------------------------------------------- uuid
std::string NewUuid() {
  static thread_local std::mt19937_64 rng{std::random_device{}() ^ (static_cast<uint64_t>(std::random_device{}()) << 32)};
  uint64_t a = rng(), b = rng();
  a = (a & 0xFFFFFFFFFFFF0FFFull) | 0x0000000000004000ull;  // version 4
  b = (b & 0x3FFFFFFFFFFFFFFFull) | 0x8000000000000000ull;  // variant 10
  char buf[40];
  snprintf(buf, sizeof(buf), "%08x-%04x-%04x-%04x-%012llx", (unsigned)(a >> 32), (unsigned)((a >> 16) & 0xFFFF), (unsigned)(a & 0xFFFF), (unsigned)(b >> 48),
           (unsigned long long)(b & 0xFFFFFFFFFFFFull));
  return buf;
}
bool IsUuid(const std::string& s) {
  if (s.size() != 36) return false;
  for (size_t i = 0; i < 36; ++i) {
    char c = s[i];
    if (i == 8 || i == 13 || i == 18 || i == 23) { if (c != '-') return false; }
    else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}

// ---------------------------------------------------------------- queries
const Node* Document::Find(const std::string& id) const {
  for (const auto& n : nodes) if (n.id == id) return &n;
  return nullptr;
}
int Document::IndexOf(const std::string& id) const {
  for (size_t i = 0; i < nodes.size(); ++i) if (nodes[i].id == id) return (int)i;
  return -1;
}
std::vector<std::string> Document::ChildrenOf(const std::string& id) const {
  std::vector<std::string> c;
  for (const auto& n : nodes) if (n.parent == id && !id.empty()) c.push_back(n.id);
  return c;
}
std::vector<std::string> Document::SubtreeOf(const std::string& id) const {
  std::vector<std::string> out{id};
  for (size_t i = 0; i < out.size(); ++i)
    for (auto& c : ChildrenOf(out[i])) out.push_back(c);
  return out;
}
bool Document::IsDescendant(const std::string& cand, const std::string& anc) const {
  std::string cur = cand;
  for (size_t guard = 0; guard <= nodes.size() && !cur.empty(); ++guard) {
    if (cur == anc) return true;
    const Node* n = Find(cur);
    if (!n) return false;
    cur = n->parent;
  }
  return false;
}
Transform Document::WorldOf(const std::string& id) const {
  std::vector<const Node*> chain;
  std::string cur = id;
  for (size_t guard = 0; guard <= nodes.size() && !cur.empty(); ++guard) {
    const Node* n = Find(cur);
    if (!n) break;
    chain.push_back(n);
    cur = n->parent;
  }
  Transform w{{0, 0, 0}, {0, 0, 0, 1}};
  for (auto it = chain.rbegin(); it != chain.rend(); ++it) w = Compose(w, Transform{(*it)->translation, (*it)->rotation});
  return w;
}
std::string Document::UniqueName(const std::string& base) const {
  auto taken = [&](const std::string& n) { return std::any_of(nodes.begin(), nodes.end(), [&](const Node& x) { return x.name == n; }); };
  if (!taken(base)) return base;
  for (int i = 2;; ++i) {
    std::string c = base + "_" + std::to_string(i);
    if (!taken(c)) return c;
  }
}

// ---------------------------------------------------------------- validation / serialization
static bool Finite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

bool Document::Validate(std::string* err) const {
  auto fail = [&](const std::string& m) { if (err) *err = m; return false; };
  if (!IsUuid(meta.projectId)) return fail("projectId is not a UUID");
  if (meta.name.empty() || meta.name.size() > 256) return fail("project name must be 1-256 characters");
  std::set<std::string> ids;
  for (const auto& n : nodes) {
    if (!IsUuid(n.id)) return fail("node id is not a UUID: " + n.id);
    if (!ids.insert(n.id).second) return fail("duplicate node id " + n.id);
    if (n.name.empty() || n.name.size() > 128) return fail("node name must be 1-128 characters (" + n.id + ")");
    if (!Finite(n.translation) || !Finite(n.scale) || !Finite(n.color)) return fail("non-finite number in node " + n.name);
    if (!std::isfinite(n.rotation.x + n.rotation.y + n.rotation.z + n.rotation.w)) return fail("non-finite rotation in node " + n.name);
    if (std::abs(n.rotation.x * n.rotation.x + n.rotation.y * n.rotation.y + n.rotation.z * n.rotation.z + n.rotation.w * n.rotation.w - 1) > 1e-6)
      return fail("rotation is not a unit quaternion in node " + n.name);
    if (n.scale.x < 1e-6 || n.scale.y < 1e-6 || n.scale.z < 1e-6) return fail("scale must be positive in node " + n.name);
    if (n.color.x < 0 || n.color.x > 1 || n.color.y < 0 || n.color.y > 1 || n.color.z < 0 || n.color.z > 1) return fail("colour outside 0..1 in node " + n.name);
    if (!(n.roughness >= 0 && n.roughness <= 1 && n.metallic >= 0 && n.metallic <= 1)) return fail("roughness/metallic outside 0..1 in node " + n.name);
    if (n.kind == Kind::Mesh || n.kind == Kind::Part) {
      if (n.asset.empty() || !assets.count(n.asset)) return fail("mesh node " + n.name + " references a missing asset");
    } else if (!n.asset.empty()) return fail("only mesh and part nodes may carry an asset (" + n.name + ")");
    if (n.kind == Kind::Part) {
      std::string perr;
      if (n.feature.empty() || n.feature.size() > (1u << 20) || !Json::Parse(n.feature, &perr).IsObject() || !perr.empty()) return fail("part " + n.name + " has no valid feature");
    } else if (!n.feature.empty()) return fail("only part nodes may carry a feature (" + n.name + ")");
    if (!n.material.empty()) {
      std::string perr;
      MaterialDiag md;
      const Json g = n.material.size() > (1u << 18) ? Json() : Json::Parse(n.material, &perr);
      if (!g.IsObject() || !perr.empty()) return fail("node " + n.name + " has an invalid material graph");
      if (!CompileMaterialGraph(g, nullptr, nullptr, &md)) return fail("material of " + n.name + ": " + md.message + " (" + md.entity + ")");
    }
  }
  for (const auto& n : nodes) {
    if (n.parent.empty()) continue;
    if (!ids.count(n.parent)) return fail("node " + n.name + " references missing parent " + n.parent);
  }
  for (const auto& n : nodes) {  // cycle check
    std::string cur = n.parent;
    for (size_t g = 0; !cur.empty(); ++g) {
      if (g > nodes.size()) return fail("parent cycle through node " + n.name);
      cur = Find(cur)->parent;
    }
  }
  return true;
}

static Json V3(const Vec3& v) { return Json(Json::Array{v.x, v.y, v.z}); }

Json Document::ToJson() const {
  Json d = Json::MakeObject();
  d.Set("meta", Json::MakeObject().Set("projectId", meta.projectId).Set("name", meta.name));
  Json arr = Json::MakeArray();
  for (const auto& n : nodes) {
    Json o = Json::MakeObject();
    o.Set("id", n.id).Set("name", n.name).Set("parent", n.parent.empty() ? Json() : Json(n.parent)).Set("kind", KindName(n.kind));
    o.Set("translation", V3(n.translation)).Set("rotation", Json(Json::Array{n.rotation.x, n.rotation.y, n.rotation.z, n.rotation.w})).Set("scale", V3(n.scale));
    o.Set("color", V3(n.color)).Set("roughness", n.roughness).Set("metallic", n.metallic);
    if (!n.visible) o.Set("visible", false);
    if (!n.joint.empty()) { std::string e; o.Set("joint", Json::Parse(n.joint, &e)); }
    if (n.kind == Kind::Mesh || n.kind == Kind::Part) o.Set("asset", n.asset);
    if (n.kind == Kind::Part) { std::string e; o.Set("feature", Json::Parse(n.feature, &e)); }
    if (!n.material.empty()) { std::string e; o.Set("material", Json::Parse(n.material, &e)); }
    arr.Push(std::move(o));
  }
  d.Set("nodes", std::move(arr));
  return d;
}

static bool ReadVec(const Json& j, size_t n, double* out) {
  if (!j.IsArray() || j.AsArray().size() != n) return false;
  for (size_t i = 0; i < n; ++i) {
    if (!j.AsArray()[i].IsNumber()) return false;
    out[i] = j.AsArray()[i].AsNumber();
  }
  return true;
}

bool Document::FromJson(const Json& j, Document* out, std::string* err, const std::map<std::string, std::shared_ptr<const MeshAsset>>* assets,
                        const std::map<std::string, std::shared_ptr<const ImageAsset>>* images) {
  auto fail = [&](const std::string& m) { if (err) *err = m; return false; };
  if (!j.IsObject() || !j["nodes"].IsArray() || !j["meta"].IsObject()) return fail("document.json: missing meta/nodes");
  Document d;
  if (assets) d.assets = *assets;
  if (images) d.images = *images;
  d.meta.projectId = j["meta"]["projectId"].AsString();
  d.meta.name = j["meta"]["name"].AsString();
  for (const auto& e : j["nodes"].AsArray()) {
    if (!e.IsObject()) return fail("node entry is not an object");
    Node n;
    n.id = e["id"].AsString();
    n.name = e["name"].AsString();
    n.parent = e["parent"].IsNull() ? "" : e["parent"].AsString();
    if (!KindFromName(e["kind"].AsString(), &n.kind)) return fail("unknown node kind '" + e["kind"].AsString() + "'");
    double v[4];
    if (!ReadVec(e["translation"], 3, v)) return fail("bad translation in " + n.name);
    n.translation = {v[0], v[1], v[2]};
    if (!ReadVec(e["rotation"], 4, v)) return fail("bad rotation in " + n.name);
    n.rotation = {v[0], v[1], v[2], v[3]};
    if (!ReadVec(e["scale"], 3, v)) return fail("bad scale in " + n.name);
    n.scale = {v[0], v[1], v[2]};
    if (!ReadVec(e["color"], 3, v)) return fail("bad colour in " + n.name);
    n.color = {v[0], v[1], v[2]};
    if (!e["roughness"].IsNumber() || !e["metallic"].IsNumber()) return fail("bad material numbers in " + n.name);
    n.roughness = e["roughness"].AsNumber();
    n.metallic = e["metallic"].AsNumber();
    if (e.Has("joint")) { if (!e["joint"].IsObject()) return fail("bad joint in " + n.name); n.joint = e["joint"].Dump(); }
    if (e.Has("visible")) { if (!e["visible"].IsBool()) return fail("bad visible flag in " + n.name); n.visible = e["visible"].AsBool(); }
    if (n.kind == Kind::Mesh || n.kind == Kind::Part) n.asset = e["asset"].AsString();
    if (n.kind == Kind::Part) n.feature = e["feature"].Dump();
    if (e.Has("material")) { if (!e["material"].IsObject()) return fail("bad material in " + n.name); n.material = e["material"].Dump(); }
    d.nodes.push_back(std::move(n));
  }
  if (!d.Validate(err)) return false;
  *out = std::move(d);
  return true;
}

std::vector<std::string> Document::ReferencedAssets() const {
  std::vector<std::string> ids;
  for (const auto& n : nodes)
    if ((n.kind == Kind::Mesh || n.kind == Kind::Part) && !n.asset.empty() && std::find(ids.begin(), ids.end(), n.asset) == ids.end()) ids.push_back(n.asset);
  return ids;
}

std::vector<std::string> Document::ReferencedImages() const {
  std::vector<std::string> ids;
  for (const auto& n : nodes) {
    if (n.material.empty()) continue;
    std::string e;
    for (const auto& id : GraphImages(Json::Parse(n.material, &e))) if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
  }
  return ids;
}

uint64_t Document::Hash() const {
  uint64_t h = 1469598103934665603ull;
  for (unsigned char c : ToJson().Dump()) { h ^= c; h *= 1099511628211ull; }
  return h;
}

}  // namespace anishape::core
