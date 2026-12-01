// Developer tool: opens a .anishape project with the strict reader and prints what it contains (or why it is refused).
#include <cstdio>
#include "../persistence/Project.h"
using namespace anishape;
int main(int argc, char** argv) {
  if (argc < 2) { printf("usage: project_info <file.anishape>\n"); return 2; }
  core::Document d;
  std::string err;
  if (!persist::OpenProject(argv[1], &d, &err)) { printf("REFUSED: %s\n", err.c_str()); return 1; }
  printf("project '%s' (%s): %zu nodes, %zu assets\n", d.meta.name.c_str(), d.meta.projectId.c_str(), d.nodes.size(), d.assets.size());
  for (auto& n : d.nodes) printf("  %-10s %s%s\n", core::KindName(n.kind), n.name.c_str(), n.feature.empty() ? "" : "  [parametric]");
  return 0;
}
