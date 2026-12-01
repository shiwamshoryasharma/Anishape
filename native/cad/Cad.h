// Parametric CAD on OpenCascade (OCCT, LGPL-2.1 with exception, linked dynamically): sketches, extrude / revolve, booleans,
// fillet / chamfer, a rollback bar and per-feature suppression, plus 2D drawings (SVG / DXF) of the result.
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
// Sketch profile kinds (all lengths in metres, angles in degrees; "hole": true cuts instead of adds):
//   rect {x,y,w,h}   circle {cx,cy,r}   ellipse {cx,cy,rx,ry,rot}   slot {x1,y1,x2,y2,w}   ngon {cx,cy,r,n,rot}   polygon {points}
//
// Schema 2: a part is an ordered feature list. {"type":"extrude"} above is the one-feature special case.
//   { "type": "part", "rollback": 5,                      // optional: build only the first 5 features
//     "features": [
//       {"type":"sketch","id":"base","plane":"XY","offset":0,"profiles":[...]},
//       {"type":"extrude","sketch":"base","depth":0.01,"symmetric":false,"mode":"add"},  // mode add | cut | intersect; cut may use "through":true
//       {"type":"revolve","sketch":"s2","angle":360,"axis":"v","axisOffset":0,"mode":"add"},  // axis = a sketch axis (u or v)
//       {"type":"fillet","radius":0.002,"edges":"vertical"},       // edges: all|vertical|top|bottom|circular|x|y|z or a list
//       {"type":"chamfer","distance":0.001,"edges":["top"]},
//       {"type":"primitive","shape":"box","x":0,"y":0,"z":0,"w":.01,"d":.01,"h":.01,"mode":"cut"},  // box | cylinder{cx,cy,cz,r,h,axis} | sphere{cx,cy,cz,r}
//       {"type":"extrude", ..., "suppressed": true}              // any feature can be suppressed
//     ] }
// An extrude / revolve with no "sketch" uses the latest sketch feature; "sketch" may also be an inline sketch object.
// Diagnostics name the feature that caused them ("features[2].depth", "features[1].profiles[0]").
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
struct DrawingInfo {
  double scale = 1, widthMm = 0, depthMm = 0, heightMm = 0;  // sheet scale (3.0 = 3:1, 0.5 = 1:2) and overall part size
  int lines = 0;                                             // visible + hidden line segments written
  std::string format;                                        // "svg" | "dxf"
};
/// Rebuilds the part and writes a third-angle drawing (front / top / right, hidden lines dashed, overall dimensions, title block)
/// on an A4 landscape sheet. The format follows the extension: .svg or .dxf (R12 ASCII, millimetres).
bool ExportDrawing(const core::Json& feature, const std::string& title, const std::string& utf8Path, DrawingInfo* info, std::string* err);
/// Reads a STEP file (any unit), converts to metres and tessellates all solids/shells into one mesh asset.
BuildResult ImportStep(const std::string& utf8Path);
}  // namespace anishape::cad
