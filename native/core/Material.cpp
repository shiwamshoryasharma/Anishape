#include "Material.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace anishape::core {

namespace {
struct Ctx {
  const Json& g;
  const std::function<bool(const std::string&)>& imageExists;
  MaterialDiag* diag;
  const Json* Find(const std::string& id) const {
    for (const Json& n : g["nodes"].AsArray()) if (n["id"].AsString() == id) return &n;
    return nullptr;
  }
  bool Fail(const std::string& m, const std::string& e) const { if (diag) *diag = {m, e}; return false; }
};

bool Rgb(const Json& j, float* o) {
  if (!j.IsArray() || j.AsArray().size() != 3) return false;
  for (int i = 0; i < 3; ++i) {
    const Json& c = j.AsArray()[(size_t)i];
    if (!c.IsNumber() || !std::isfinite(c.AsNumber()) || c.AsNumber() < 0 || c.AsNumber() > 16) return false;
    o[i] = (float)c.AsNumber();
  }
  return true;
}

/// A scalar input: a number or a Value node.
bool Scalar(const Ctx& c, const Json& in, const std::string& owner, const char* what, float* out) {
  if (in.IsNull()) return true;  // keep the default
  if (in.IsNumber()) {
    if (!std::isfinite(in.AsNumber())) return c.Fail(std::string(what) + " must be a finite number", owner);
    *out = (float)in.AsNumber();
    return true;
  }
  if (!in.IsString()) return c.Fail(std::string(what) + " must be a number or the id of a Value node", owner);
  const Json* n = c.Find(in.AsString());
  if (!n) return c.Fail(std::string(what) + " refers to an unknown node '" + in.AsString() + "'", owner);
  if ((*n)["type"].AsString() != "value" || !(*n)["v"].IsNumber()) return c.Fail(std::string(what) + " can only be driven by a Value node (an image or colour cannot drive it in this build)", in.AsString());
  *out = (float)(*n)["v"].AsNumber();
  return true;
}

/// A colour source: Colour, Image, or Colour x Image (either order).
bool Leaf(const Ctx& c, const std::string& id, const std::string& owner, SurfaceSource* out, int depth) {
  if (depth > 8) return c.Fail("the graph is nested too deeply (or contains a cycle)", owner);
  const Json* n = c.Find(id);
  if (!n) return c.Fail("refers to an unknown node '" + id + "'", owner);
  const std::string t = (*n)["type"].AsString();
  SurfaceSource s;
  if (t == "color") {
    if (!Rgb((*n)["rgb"], s.tint)) return c.Fail("colour needs rgb: three numbers from 0 to 16", id);
  } else if (t == "image") {
    s.image = (*n)["image"].AsString();
    if (s.image.empty()) return c.Fail("the image node has no image yet", id);
    if (c.imageExists && !c.imageExists(s.image)) return c.Fail("the image is not in this project (import it again)", id);
    if ((*n).Has("tiling")) {
      const Json& tl = (*n)["tiling"];
      if (!tl.IsArray() || tl.AsArray().size() != 2 || !tl.AsArray()[0].IsNumber() || !tl.AsArray()[1].IsNumber()) return c.Fail("tiling must be two numbers", id);
      s.tiling[0] = (float)tl.AsArray()[0].AsNumber();
      s.tiling[1] = (float)tl.AsArray()[1].AsNumber();
      if (!(std::fabs(s.tiling[0]) >= 1e-3f && std::fabs(s.tiling[0]) <= 1e3f && std::fabs(s.tiling[1]) >= 1e-3f && std::fabs(s.tiling[1]) <= 1e3f)) return c.Fail("tiling must be between 0.001 and 1000", id);
    }
  } else if (t == "multiply") {
    SurfaceSource x, y;
    if (!Leaf(c, (*n)["a"].AsString(), id, &x, depth + 1) || !Leaf(c, (*n)["b"].AsString(), id, &y, depth + 1)) return false;
    if (!x.image.empty() && !y.image.empty()) return c.Fail("multiplying two images is not a single source; use the Multiply mode of the node that feeds the Output", id);
    const SurfaceSource& img = !x.image.empty() ? x : y;
    s = img;
    for (int i = 0; i < 3; ++i) s.tint[i] = x.tint[i] * y.tint[i];
  } else {
    return c.Fail("a " + t + " node cannot be used as a colour source here (use Colour, Image or Multiply of those)", id);
  }
  *out = s;
  return true;
}
}  // namespace

bool CompileMaterialGraph(const Json& graph, const std::function<bool(const std::string&)>& imageExists, SurfaceMaterial* out, MaterialDiag* diag) {
  Ctx c{graph, imageExists, diag};
  if (!graph.IsObject() || !graph["nodes"].IsArray()) return c.Fail("the material graph needs a nodes array", "graph");
  const auto& nodes = graph["nodes"].AsArray();
  if (nodes.size() > 64) return c.Fail("too many nodes (limit 64)", "graph");
  std::set<std::string> ids;
  const Json* output = nullptr;
  for (const Json& n : nodes) {
    const std::string id = n["id"].AsString();
    if (id.empty() || id.size() > 40) return c.Fail("every node needs an id of 1 to 40 characters", "graph");
    if (!ids.insert(id).second) return c.Fail("duplicate node id '" + id + "'", id);
    const std::string t = n["type"].AsString();
    if (t != "color" && t != "image" && t != "value" && t != "multiply" && t != "mix" && t != "output") return c.Fail("unknown node type '" + t + "'", id);
    if (t == "output") {
      if (output) return c.Fail("a graph has exactly one Output node", id);
      output = &n;
    }
    if (t == "value" && (!n["v"].IsNumber() || !std::isfinite(n["v"].AsNumber()))) return c.Fail("a Value node needs a finite number v", id);
  }
  if (!output) return c.Fail("the graph has no Output node", "graph");
  SurfaceMaterial m;
  const std::string oid = (*output)["id"].AsString();
  const Json& base = (*output)["baseColor"];
  if (!Scalar(c, (*output)["roughness"], oid, "roughness", &m.roughness) || !Scalar(c, (*output)["metallic"], oid, "metallic", &m.metallic)) return false;
  m.roughness = std::clamp(m.roughness, 0.0f, 1.0f);
  m.metallic = std::clamp(m.metallic, 0.0f, 1.0f);
  if (!base.IsString() || base.AsString().empty()) return c.Fail("connect something to the Output's base colour", oid);
  const Json* b = c.Find(base.AsString());
  if (!b) return c.Fail("base colour refers to an unknown node '" + base.AsString() + "'", oid);
  const std::string bt = (*b)["type"].AsString();
  const std::string bid = base.AsString();
  if (bt == "mix") {
    if (!Leaf(c, (*b)["a"].AsString(), bid, &m.a, 0) || !Leaf(c, (*b)["b"].AsString(), bid, &m.b, 0)) return false;
    m.hasB = true;
    m.mix = 0.5f;
    if (!Scalar(c, (*b)["factor"], bid, "factor", &m.mix)) return false;
    m.mix = std::clamp(m.mix, 0.0f, 1.0f);
  } else if (bt == "multiply") {
    SurfaceSource x, y;
    if (!Leaf(c, (*b)["a"].AsString(), bid, &x, 0) || !Leaf(c, (*b)["b"].AsString(), bid, &y, 0)) return false;
    if (!x.image.empty() && !y.image.empty()) {
      m.a = x;
      m.b = y;
      m.hasB = true;
      m.multiply = true;
    } else if (!Leaf(c, bid, oid, &m.a, 0)) return false;
  } else if (!Leaf(c, bid, oid, &m.a, 0)) return false;
  if (out) *out = m;
  return true;
}

std::vector<std::string> GraphImages(const Json& graph) {
  std::vector<std::string> ids;
  for (const Json& n : graph["nodes"].AsArray()) {
    if (n["type"].AsString() != "image") continue;
    const std::string id = n["image"].AsString();
    if (!id.empty() && std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
  }
  return ids;
}

}  // namespace anishape::core
