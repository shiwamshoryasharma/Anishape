// USD importer (text .usda, and .usdz packages holding .usda). Reads a stage the way Isaac Sim / Omniverse authored it: layer
// metadata (upAxis, metersPerUnit, defaultPrim), sublayers, prim references and payloads (relative files), variant selections,
// the xformOp stack, UsdGeom Mesh / Cube / Sphere / Cylinder, UsdShade bindings (UsdPreviewSurface and OmniPBR constants) and
// UsdPhysics rigid bodies and joints (revolute, prismatic, fixed) which become the same link/joint frames as a URDF import.
// Files exported by Anishape (nested Xforms with `anishape:joint` attributes) round-trip exactly.
// Not read: binary crate files (.usd / .usdc written by Pixar's tools: they need usdcat to become .usda), time samples (the
// default value is used), instancing semantics (instances are expanded), skinning, lights, cameras, textures (colour constants only).
#pragma once
#include <filesystem>
#include <string>

#include "UrdfImport.h"

namespace anishape::io {

struct UsdOptions {
  uint64_t maxFileBytes = 1ull << 30;
  size_t maxPrims = 400000;
  bool allowAbsolute = false;  // absolute / URL references are refused unless the user allows absolute paths
  float smoothAngleDeg = 50.f; // normals are generated for meshes without authored normals
};

bool IsUsdExtension(const std::filesystem::path& p);  // .usd .usda .usdc .usdz
/// Parses USD text. `file` is only used to resolve references and for diagnostics.
bool ParseUsdText(const std::string& text, const std::filesystem::path& file, const UsdOptions& opt, StagedRobot* out);
/// Reads a file (size-limited). Returns false only when it cannot be read at all; everything else is in `out` (status, diagnostics).
bool ImportUsdFile(const std::filesystem::path& file, const UsdOptions& opt, StagedRobot* out, std::string* err);

}  // namespace anishape::io
