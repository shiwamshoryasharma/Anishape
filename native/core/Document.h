// Authoritative document model (M2). Platform-free C++20.
// Conventions (spec 05): right-handed, Z-up, metres, radians, kilograms. Quaternion = (x, y, z, w), normalized.
// A node's `scale` applies to its own geometry only; it does not propagate to children (robot-link semantics).
#pragma once
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "Json.h"
#include "Mesh.h"

namespace anishape::core {

struct Vec3 {
  double x = 0, y = 0, z = 0;
  bool operator==(const Vec3&) const = default;
};
struct Quat {
  double x = 0, y = 0, z = 0, w = 1;
  bool operator==(const Quat&) const = default;
};

Quat Mul(const Quat& a, const Quat& b);
Quat Normalized(const Quat& q);
Quat Conjugate(const Quat& q);
Vec3 Rotate(const Quat& q, const Vec3& v);
/// URDF roll/pitch/yaw (fixed axes, R = Rz(yaw) Ry(pitch) Rx(roll)) in radians.
Quat FromRpy(double roll, double pitch, double yaw);

enum class Kind { Box, Cylinder, Sphere, Frame, Mesh, Part };
const char* KindName(Kind k);
bool KindFromName(const std::string& s, Kind* out);

struct Node {
  std::string id;      // UUID v4 text, stable
  std::string name;    // display / URDF link name
  std::string parent;  // parent id, empty = root
  Kind kind = Kind::Box;
  Vec3 translation;    // parent-local, metres
  Quat rotation;       // parent-local
  Vec3 scale{1, 1, 1}; // geometry size multiplier (box: edge lengths in metres)
  Vec3 color{0.62, 0.70, 0.86};  // for meshes: a tint multiplied with the authored material colours
  std::string asset;   // Kind::Mesh / Kind::Part: id of a MeshAsset in Document::assets
  std::string feature; // Kind::Part: canonical JSON of the parametric feature (sketch + extrude); `asset` is its tessellation
  std::string joint;   // robot link frames: canonical JSON of the joint that attaches this link to its parent (type, axis, limits, origin, current position q)
  std::string material; // canonical JSON of the surface material graph (core/Material.h); empty = plain colour / authored mesh materials
  bool visible = true; // hidden nodes (and everything below them) are not drawn or picked; persisted only when false
  double roughness = 0.45;
  double metallic = 0.1;
  bool operator==(const Node&) const = default;
};

/// An imported picture: the ORIGINAL file bytes (PNG, JPEG, BMP, ...) content-addressed by their SHA-256. Decoding happens where pixels are needed.
struct ImageAsset {
  std::string id, name;
  std::vector<uint8_t> bytes;
  uint32_t width = 0, height = 0;
};

struct Transform {
  Vec3 t;
  Quat q;
};
Transform Compose(const Transform& parent, const Transform& local);
Transform Inverse(const Transform& a);

struct Meta {
  std::string projectId;
  std::string name = "Untitled";
  bool operator==(const Meta&) const = default;
};

std::string NewUuid();
bool IsUuid(const std::string& s);

class Document {
 public:
  Meta meta;
  std::vector<Node> nodes;  // creation order; parents may appear anywhere
  /// Content-addressed mesh assets (immutable, shared between document copies). Assets stay in memory after an undo so a redo can
  /// restore the node; only assets still referenced by a node are written to a project file.
  std::map<std::string, std::shared_ptr<const MeshAsset>> assets;
  /// Imported images (immutable, shared between document copies); only those a material graph still refers to are saved.
  std::map<std::string, std::shared_ptr<const ImageAsset>> images;

  const Node* Find(const std::string& id) const;
  int IndexOf(const std::string& id) const;
  std::vector<std::string> ChildrenOf(const std::string& id) const;
  /// All descendants, parents before children.
  std::vector<std::string> SubtreeOf(const std::string& id) const;
  bool IsDescendant(const std::string& candidate, const std::string& ancestor) const;
  Transform WorldOf(const std::string& id) const;
  std::string UniqueName(const std::string& base) const;

  Json ToJson() const;
  static bool FromJson(const Json& j, Document* out, std::string* err, const std::map<std::string, std::shared_ptr<const MeshAsset>>* assets = nullptr,
                       const std::map<std::string, std::shared_ptr<const ImageAsset>>* images = nullptr);
  /// Structural validation (ids, parents, cycles, finite numbers, name rules).
  bool Validate(std::string* err) const;
  std::vector<std::string> ReferencedAssets() const;
  std::vector<std::string> ReferencedImages() const;
  uint64_t Hash() const;  // FNV-1a over the canonical JSON (mesh nodes carry their content-addressed asset id)
  bool operator==(const Document& o) const { return meta == o.meta && nodes == o.nodes; }
};

}  // namespace anishape::core
