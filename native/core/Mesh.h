// Triangle-mesh asset (M3). Platform-free. Content-addressed: `id` is the SHA-256 of Serialize(), so identical meshes
// share one asset and a project file stores each asset once (assets/<id>.mesh).
// Conventions: metres, Z-up, right-handed, counter-clockwise front faces, one normal per vertex.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace anishape::core {

struct MeshMaterial {
  std::string name;
  double color[3] = {0.70, 0.72, 0.78};
  double alpha = 1.0;
  double roughness = 0.55, metallic = 0.0;
  std::string texture;  // diffuse/base-colour texture as authored (safe relative path); pixels are embedded from M5 on
  bool operator==(const MeshMaterial&) const = default;
};

struct SubMesh {
  uint32_t firstIndex = 0, indexCount = 0, material = 0;
  bool operator==(const SubMesh&) const = default;
};

struct MeshLimits {
  static constexpr uint64_t kMaxVertices = 20'000'000;
  static constexpr uint64_t kMaxIndices = 60'000'000;
  static constexpr uint64_t kMaxSubmeshes = 100'000;
  static constexpr uint64_t kMaxMaterials = 10'000;
};

struct MeshAsset {
  std::string id;  // SHA-256 hex of ContentBytes() (geometry + materials, not names/provenance); set by Finalize()
  std::string name, sourceFormat, sourceFile;  // sourceFile is the file NAME only (never a personal path)
  std::vector<float> positions;  // xyz per vertex
  std::vector<float> normals;    // xyz per vertex (generated when the source has none)
  std::vector<uint32_t> indices; // triangle list
  std::vector<SubMesh> submeshes;
  std::vector<MeshMaterial> materials;
  float boundsMin[3] = {0, 0, 0}, boundsMax[3] = {0, 0, 0};

  size_t VertexCount() const { return positions.size() / 3; }
  size_t TriangleCount() const { return indices.size() / 3; }
  /// Validates (finite values, index range, submesh coverage), generates missing normals, computes bounds and id.
  bool Finalize(std::string* err);
  /// Regenerates vertex normals with crease-angle smoothing (rounded surfaces turn smooth, sharp edges stay hard). Unless `force`, meshes
  /// that already carry authored smooth normals are left alone. Returns true when the geometry changed; call Finalize() afterwards.
  bool SmoothNormals(float creaseDeg, bool force = false);
  std::vector<uint8_t> ContentBytes() const;  // what the id hashes
  std::vector<uint8_t> Serialize() const;
  /// Strict reader: every count and index is range-checked before use. Recomputes bounds; does NOT trust a stored id.
  static bool Deserialize(const uint8_t* data, size_t size, MeshAsset* out, std::string* err);
  size_t ApproxBytes() const { return positions.size() * 4 + normals.size() * 4 + indices.size() * 4; }
  /// Enclosed volume (signed, from triangles) and surface area, for equivalence tests. Volume is meaningful for closed meshes.
  double Volume() const;
  double Area() const;
};

}  // namespace anishape::core
