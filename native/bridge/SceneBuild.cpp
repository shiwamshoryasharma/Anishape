#include "SceneBuild.h"

#include "../core/Material.h"

#include <mutex>
#include <unordered_map>

namespace anishape::bridge {

namespace {
std::mutex g_mu;
std::unordered_map<std::string, uint32_t> g_toRuntime;
std::unordered_map<uint32_t, std::string> g_toUuid;
uint32_t g_next = 1;
ImageDecoder g_decoder;
std::unordered_map<std::string, std::weak_ptr<const render::ImageData>> g_images;  // image id -> decoded pixels (stable GPU cache key while any object uses them)
std::unordered_map<std::string, std::weak_ptr<const render::MeshData>> g_meshes;  // asset id -> shared render mesh (stable GPU cache key)

/// Zero-copy view of a document asset for the renderer; the asset itself stays alive through `owner`.
std::shared_ptr<const render::MeshData> RenderMeshOf(const std::shared_ptr<const core::MeshAsset>& a) {
  std::lock_guard l(g_mu);
  if (auto it = g_meshes.find(a->id); it != g_meshes.end())
    if (auto sp = it->second.lock()) return sp;
  auto m = std::make_shared<render::MeshData>();
  m->positions = a->positions.data();
  m->normals = a->normals.data();
  m->indices = a->indices.data();
  m->vertexCount = (uint32_t)a->VertexCount();
  m->indexCount = (uint32_t)a->indices.size();
  for (const auto& sm : a->submeshes) {
    render::MeshSubset s;
    s.first = sm.firstIndex;
    s.count = sm.indexCount;
    const auto& mat = a->materials[sm.material];
    s.color[0] = (float)mat.color[0]; s.color[1] = (float)mat.color[1]; s.color[2] = (float)mat.color[2]; s.color[3] = (float)mat.alpha;
    m->subsets.push_back(s);
  }
  for (int k = 0; k < 3; ++k) { m->boundsMin[k] = a->boundsMin[k]; m->boundsMax[k] = a->boundsMax[k]; }
  m->owner = a;
  g_meshes[a->id] = m;
  return m;
}
std::shared_ptr<const render::ImageData> ImageOf(const core::Document& doc, const std::string& id) {
  std::lock_guard l(g_mu);
  if (auto it = g_images.find(id); it != g_images.end())
    if (auto sp = it->second.lock()) return sp;
  auto a = doc.images.find(id);
  if (!g_decoder || a == doc.images.end()) return nullptr;
  auto px = g_decoder(*a->second);
  if (px) g_images[id] = px;
  return px;
}

/// Compiles a node's material graph for the renderer; a graph that no longer compiles (image missing after a project moved) falls back to the plain colour.
render::SurfaceMat MaterialOf(const core::Document& doc, const core::Node& n) {
  render::SurfaceMat m;
  if (n.material.empty()) return m;
  std::string e;
  core::SurfaceMaterial sm;
  core::MaterialDiag md;
  if (!core::CompileMaterialGraph(core::Json::Parse(n.material, &e), nullptr, &sm, &md)) return m;
  m.use = true;
  m.hasB = sm.hasB;
  m.multiply = sm.multiply;
  m.mix = sm.mix;
  m.roughness = sm.roughness;
  m.metallic = sm.metallic;
  const core::SurfaceSource* src[2] = {&sm.a, &sm.b};
  for (int k = 0; k < 2; ++k) {
    for (int c = 0; c < 3; ++c) m.tint[k][c] = src[k]->tint[c];
    m.tiling[k][0] = src[k]->tiling[0];
    m.tiling[k][1] = src[k]->tiling[1];
    if (!src[k]->image.empty()) m.img[k] = ImageOf(doc, src[k]->image);
  }
  return m;
}
}  // namespace

void SetImageDecoder(ImageDecoder d) {
  std::lock_guard l(g_mu);
  g_decoder = std::move(d);
}

uint32_t RuntimeId(const std::string& uuid) {
  std::lock_guard l(g_mu);
  auto it = g_toRuntime.find(uuid);
  if (it != g_toRuntime.end()) return it->second;
  uint32_t id = g_next++;
  g_toRuntime[uuid] = id;
  g_toUuid[id] = uuid;
  return id;
}

std::string UuidOf(uint32_t id) {
  std::lock_guard l(g_mu);
  auto it = g_toUuid.find(id);
  return it == g_toUuid.end() ? std::string() : it->second;
}

std::vector<render::SceneObject> BuildScene(const core::Document& doc) {
  std::vector<render::SceneObject> out;
  out.reserve(doc.nodes.size());
  const auto hidden = [&](const core::Node& n) {  // hidden itself or through an ancestor
    for (const core::Node* c = &n; c; c = c->parent.empty() ? nullptr : doc.Find(c->parent)) if (!c->visible) return true;
    return false;
  };
  for (const auto& n : doc.nodes) {
    if (hidden(n)) continue;
    core::Transform w = doc.WorldOf(n.id);
    render::SceneObject o;
    o.id = RuntimeId(n.id);
    o.position = {(float)w.t.x, (float)w.t.y, (float)w.t.z};
    o.rotation = {(float)w.q.x, (float)w.q.y, (float)w.q.z, (float)w.q.w};
    o.size = {(float)n.scale.x, (float)n.scale.y, (float)n.scale.z};
    o.color = {(float)n.color.x, (float)n.color.y, (float)n.color.z};
    o.mat = MaterialOf(doc, n);
    if (n.kind == core::Kind::Mesh || n.kind == core::Kind::Part) {
      auto it = doc.assets.find(n.asset);
      if (it == doc.assets.end()) continue;  // Validate() prevents this; never draw a broken reference
      o.shape = render::Shape::Mesh;
      o.mesh = RenderMeshOf(it->second);
      out.push_back(o);
      continue;
    }
    o.shape = n.kind == core::Kind::Cylinder ? render::Shape::Cylinder : n.kind == core::Kind::Sphere ? render::Shape::Sphere : n.kind == core::Kind::Frame ? render::Shape::Frame : render::Shape::Box;
    out.push_back(o);
  }
  return out;
}

core::Transform LocalFromWorld(const core::Document& doc, const std::string& parentId, const core::Transform& world) {
  if (parentId.empty()) return {world.t, core::Normalized(world.q)};
  return core::Compose(core::Inverse(doc.WorldOf(parentId)), world);
}

}  // namespace anishape::bridge
