// Parametric CAD (M3) on OpenCascade (OCCT, LGPL-2.1 with exception, linked dynamically): a feature = sketch + extrude.
// Everything is in metres / Z-up like the document. STEP files are written/read in millimetres (the STEP default) and
// converted at the boundary.
//
// Feature JSON (schema 1, stored as text on a document part node, regenerated into a mesh by Build):
//   { "type": "extrude",
//     "sketch": { "plane": "XY" | "XZ" | "YZ", "offset": 0.0,
//                 "profiles": [ {"kind":"rect","x":0,"y":0,"w":0.04,"h":0.02,"hole":false},
//                               {"kind":"circle","cx":0.02,"cy":0.01,"r":0.004,"hole":true},
//                               {"kind":"polygon","points":[[0,0],[1,0],[0,1]],"hole":false} ] },
//     "depth": 0.01, "symmetric": false }
// Sketch coordinates (u, v): XY -> (x, y), extrude along +Z; XZ -> (x, z), extrude along -Y; YZ -> (y, z), extrude along +X.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "../core/Json.h"
#include "../core/Mesh.h"

namespace anishape::cad {

struct Diagnostic {
  std::string severity;  // error | warning | info
  std::string message;
  std::string entity;    // e.g. "sketch.profiles[1]"
};

struct PartProps {
  double volume = 0, area = 0;  // m^3, m^2 (exact B-rep values, not mesh estimates)
  double boundsMin[3] = {0, 0, 0}, boundsMax[3] = {0, 0, 0};
};

struct BuildResult {
  bool ok = false;
  std::shared_ptr<core::MeshAsset> mesh;  // tessellation of the solid
  PartProps props;
  std::vector<Diagnostic> diagnostics;
};

/// Checks a feature without touching OCCT: numbers, profile validity (area, self-intersection), holes, depth.
std::vector<Diagnostic> Validate(const core::Json& feature);
/// Validates, builds the B-rep, checks it, tessellates. Errors come back as diagnostics, never as exceptions.
BuildResult Build(const core::Json& feature, const std::string& name);
/// Writes the rebuilt solid as STEP AP214 in millimetres.
bool ExportStep(const core::Json& feature, const std::string& utf8Path, std::string* err);
/// Reads a STEP file (any unit), converts to metres and tessellates all solids/shells into one mesh asset.
BuildResult ImportStep(const std::string& utf8Path);
/// Binary STL writer for any mesh asset; `unitScale` multiplies lengths (1000 -> millimetres, the usual STL convention).
bool ExportStl(const core::MeshAsset& mesh, const std::string& utf8Path, double unitScale, std::string* err);

}  // namespace anishape::cad
