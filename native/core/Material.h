// Surface material graph (node editor model) and its compilation to what the renderer can evaluate per pixel.
// Graph JSON (stored on a node as `material`):
//   { "nodes": [ {"id":"c1","type":"color","rgb":[0.9,0.2,0.1],"x":40,"y":20},
//                {"id":"i1","type":"image","image":"<sha256 of an imported image>","tiling":[2,2]},
//                {"id":"v1","type":"value","v":0.3},
//                {"id":"m1","type":"multiply","a":"c1","b":"i1"},              // tint x image
//                {"id":"x1","type":"mix","a":"m1","b":"c1","factor":"v1"},    // factor: a Value node or a number
//                {"id":"out","type":"output","baseColor":"x1","roughness":"v1","metallic":0.1} ] }
// Inputs are node ids (edges) or, for scalars, plain numbers. The renderer evaluates  base = mix(A, B, f)  or  A * B  where each of A and B
// is a colour times an optional image, sampled with triplanar projection in the object's own space (meshes carry no UV coordinates).
// Anything else (an image driving roughness, three chained mixes, ...) is refused with a message that names the node: nothing is faked.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "Json.h"

namespace anishape::core {

struct SurfaceSource {
  float tint[3] = {1, 1, 1};
  std::string image;  // image asset id, empty = no image
  float tiling[2] = {1, 1};
};

struct SurfaceMaterial {
  SurfaceSource a, b;
  bool hasB = false, multiply = false;
  float mix = 0.5f;
  float roughness = 0.5f, metallic = 0.0f;
};

struct MaterialDiag {
  std::string message, entity;
};

/// Validates a graph and compiles it. `imageExists` (optional) checks image ids. Returns false and fills `diag` on the first problem.
bool CompileMaterialGraph(const Json& graph, const std::function<bool(const std::string&)>& imageExists, SurfaceMaterial* out, MaterialDiag* diag);
/// Image ids a graph refers to.
std::vector<std::string> GraphImages(const Json& graph);

}  // namespace anishape::core
