// URDF importer (V3-1). Parses a URDF file into a STAGED robot (link frames, visuals as primitives or decoded meshes, joint
// metadata) without touching a document; the document merges the staged robot in ONE command (one undo step) and a failed
// import creates nothing.
// Policy: XML via the bounded reader (DOCTYPE entities refused), no network, no Xacro/plugin execution, mesh files must resolve
// inside an approved root (the URDF's folder, its package root, explicit package roots) and are decoded by the existing mesh
// importers. Everything that cannot be honoured is reported as a diagnostic with its stage, entity, URI and a remedy; nothing
// is silently dropped and a missing mesh makes the result "partial", never "ready".
#pragma once
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../core/Document.h"
#include "../core/Mesh.h"

namespace anishape::io {

struct UrdfOptions {
  std::map<std::string, std::filesystem::path> packageRoots;  // package name -> root folder chosen by the user
  bool allowAbsolute = false;                                 // absolute / UNC mesh paths outside the approved roots
  uint64_t maxFileBytes = 32ull << 20;
  size_t maxLinks = 4000;
};

struct UrdfDiag {
  std::string severity;  // info | warning | error
  std::string code, stage, message, entity, uri, resolvedPath, remedy;
};

/// One node of the staged robot, in creation order (parents always come first). parent = index into nodes, -1 = the robot root frame.
struct UrdfNode {
  std::string name;
  int parent = -1;
  core::Kind kind = core::Kind::Frame;
  core::Vec3 translation, scale{1, 1, 1}, color{1, 1, 1};
  core::Quat rotation;
  int asset = -1;      // index into StagedRobot::assets (meshes)
  std::string joint;   // canonical joint JSON on the child-link frame (see docs/FORMATS.md), empty otherwise
  bool isLink = false;
};

struct StagedRobot {
  std::string name, sourceFile;  // sourceFile: file name only, never a full path
  std::vector<UrdfNode> nodes;
  std::vector<std::shared_ptr<core::MeshAsset>> assets;
  std::vector<UrdfDiag> diags;
  size_t links = 0, joints = 0, visuals = 0, collisions = 0, meshesDecoded = 0, meshesMissing = 0;
  uint64_t triangles = 0;
  bool graphValid = false, renderReady = false;
  std::string status;  // ready | partial | failed
  int AddAsset(std::shared_ptr<core::MeshAsset> a);
  size_t Errors() const;
};

/// Parses URDF text. `file` is only used to resolve relative resources and for diagnostics.
bool ParseUrdf(const std::string& text, const std::filesystem::path& file, const UrdfOptions& opt, StagedRobot* out);
/// Reads (size-limited) and parses a URDF file. Returns false only when the file cannot be read at all; parse problems are in `out`.
bool ImportUrdfFile(const std::filesystem::path& file, const UrdfOptions& opt, StagedRobot* out, std::string* err);

struct UriResolution {
  bool ok = false;
  std::filesystem::path path;
  std::string code, reason;  // when !ok: PACKAGE_UNKNOWN | ABSOLUTE_PATH_BLOCKED | NETWORK_BLOCKED | PATH_ESCAPES_ROOT | RESOURCE_MISSING | URI_INVALID
};
/// Resolves a mesh URI (relative, package://, file://, drive/UNC path) against the URDF's location and the approved roots.
UriResolution ResolveMeshUri(const std::string& uri, const std::filesystem::path& urdfFile, const UrdfOptions& opt);

}  // namespace anishape::io
