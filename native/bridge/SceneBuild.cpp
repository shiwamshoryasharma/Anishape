#include "SceneBuild.h"

#include <mutex>
#include <unordered_map>

namespace anishape::bridge {

namespace {
std::mutex g_mu;
std::unordered_map<std::string, uint32_t> g_toRuntime;
std::unordered_map<uint32_t, std::string> g_toUuid;
uint32_t g_next = 1;
}  // namespace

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
  for (const auto& n : doc.nodes) {
    core::Transform w = doc.WorldOf(n.id);
    render::SceneObject o;
    o.id = RuntimeId(n.id);
    o.position = {(float)w.t.x, (float)w.t.y, (float)w.t.z};
    o.rotation = {(float)w.q.x, (float)w.q.y, (float)w.q.z, (float)w.q.w};
    o.size = {(float)n.scale.x, (float)n.scale.y, (float)n.scale.z};
    o.color = {(float)n.color.x, (float)n.color.y, (float)n.color.z};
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
