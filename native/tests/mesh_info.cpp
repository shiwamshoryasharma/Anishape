// Developer tool: imports a mesh file and prints what the importer produced (staged nodes, assets, bounds, warnings).
#include <cstdio>
#include "../io/MeshImport.h"
using namespace anishape;
int main(int argc, char** argv) {
  if (argc < 2) { printf("usage: mesh_info <file> [unitScale] [Y|Z]\n"); return 2; }
  io::ImportOptions o;
  if (argc > 2) o.unitScale = atof(argv[2]);
  if (argc > 3) o.upAxis = argv[3][0];
  io::StagedImport s;
  std::string err;
  if (!io::ImportMeshFile(argv[1], o, &s, &err)) { printf("FAILED: %s\n", err.c_str()); return 1; }
  printf("%s: %zu nodes, %zu assets, %llu triangles\n", s.format.c_str(), s.nodes.size(), s.assets.size(), (unsigned long long)s.triangles);
  for (auto& n : s.nodes) {
    const auto& a = *s.assets[(size_t)n.asset];
    printf("  node '%s' t=(%.4f %.4f %.4f) asset %.8s tris=%zu mats=%zu bounds (%.3f %.3f %.3f)-(%.3f %.3f %.3f)\n", n.name.c_str(), n.translation.x, n.translation.y, n.translation.z, a.id.c_str(), a.TriangleCount(), a.materials.size(), a.boundsMin[0], a.boundsMin[1], a.boundsMin[2], a.boundsMax[0], a.boundsMax[1], a.boundsMax[2]);
  }
  for (auto& w : s.warnings) printf("  warning: %s\n", w.c_str());
  return 0;
}
