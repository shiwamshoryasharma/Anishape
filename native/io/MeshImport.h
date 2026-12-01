// Mesh importers (M3): STL (binary/ASCII), OBJ (+MTL), glTF 2.0 / GLB, COLLADA (.dae). Platform-free C++20.
// Every importer parses into a STAGED result (assets + a flat list of nodes). Nothing touches a document until the
// staged result has been fully parsed and validated; the document then merges it in ONE command (one undo step).
// Hostile-input policy: file and element limits, no network access, external references (.bin, .mtl, textures) must stay
// inside the importing file's directory, malformed input fails with a message instead of crashing.
#pragma once
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "../core/Document.h"
#include "../core/Mesh.h"

namespace anishape::io {

struct ImportOptions {
  double unitScale = 0;  // 0 = from the file (DAE <unit>, glTF = metres, STL/OBJ = 1); otherwise multiplies every length
  char upAxis = 0;       // 0 = from the file (DAE <up_axis>, glTF = Y, STL/OBJ = Z); 'Y' or 'Z' overrides
  float smoothAngleDeg = 50.f;  // crease angle for regenerating flat-shaded normals on import (0 = keep the file's normals as they are)
  uint64_t maxFileBytes = 768ull << 20;
};

struct StagedNode {
  std::string name;
  int asset = -1;  // index into StagedImport::assets; -1 = pure frame/group
  core::Vec3 translation;
  core::Quat rotation;
};

struct StagedImport {
  std::string name, format;
  std::vector<std::shared_ptr<core::MeshAsset>> assets;  // deduplicated by content id
  std::vector<StagedNode> nodes;                         // all children of the import root, in file order
  std::vector<std::string> warnings;
  uint64_t triangles = 0;
  /// Adds an asset (or returns the index of an identical one that is already staged).
  int AddAsset(std::shared_ptr<core::MeshAsset> a);
};

/// Binary STL writer for any mesh asset; `unitScale` multiplies lengths (1000 -> millimetres, the usual STL convention).
bool ExportStl(const core::MeshAsset& mesh, const std::filesystem::path& path, double unitScale, std::string* err);

/// "stl" | "obj" | "gltf" | "glb" | "dae" | "" (unknown), from the extension (case-insensitive).
std::string DetectFormat(const std::filesystem::path& p);
bool ImportMeshFile(const std::filesystem::path& file, const ImportOptions& opt, StagedImport* out, std::string* err);

// per-format entry points (also used directly by tests)
bool ImportStl(const std::string& bytes, const std::string& fileName, const ImportOptions& opt, StagedImport* out, std::string* err);
bool ImportObj(const std::filesystem::path& file, const std::string& bytes, const ImportOptions& opt, StagedImport* out, std::string* err);
bool ImportGltf(const std::filesystem::path& file, const std::string& bytes, bool glb, const ImportOptions& opt, StagedImport* out, std::string* err);
bool ImportDae(const std::filesystem::path& file, const std::string& bytes, const ImportOptions& opt, StagedImport* out, std::string* err);

// ---- shared helpers (ImportCommon.cpp)
bool LoadFileLimited(const std::filesystem::path& p, uint64_t maxBytes, std::string* out, std::string* err);
/// Resolves a reference found inside a file against that file's directory. Refuses absolute paths, drive letters, URLs and
/// anything that escapes the directory ("..").
bool SafeSibling(const std::filesystem::path& importingFile, std::string reference, std::filesystem::path* out, std::string* err);
std::string UrlDecode(const std::string& s);

struct Mat4 {
  double m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};  // column-vector convention: p' = M p
  static Mat4 Translation(double x, double y, double z) { Mat4 r; r.m[0][3] = x; r.m[1][3] = y; r.m[2][3] = z; return r; }
  static Mat4 Scale(double x, double y, double z) { Mat4 r; r.m[0][0] = x; r.m[1][1] = y; r.m[2][2] = z; return r; }
  static Mat4 AxisAngle(double x, double y, double z, double rad);
  static Mat4 FromQuat(double qx, double qy, double qz, double qw);
  Mat4 operator*(const Mat4& o) const;
  double Det3() const;
};
/// Y-up (glTF, many DAE) to Z-up: (x, y, z) -> (x, -z, y).
Mat4 YUpToZUp();

/// Bakes `world`'s linear part into the geometry (positions, normals) and returns the node translation; flips winding when
/// the matrix mirrors. `a` must still be un-finalized.
core::Vec3 BakeLinear(const Mat4& world, core::MeshAsset* a);

}  // namespace anishape::io
