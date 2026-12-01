#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <cmath>
#include <cstdio>

#include "MeshImport.h"

namespace anishape::io {

bool ExportStl(const core::MeshAsset& m, const std::filesystem::path& path, double unitScale, std::string* err) {
  FILE* f = nullptr;
  if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) { if (err) *err = "cannot create " + path.filename().string(); return false; }
  char header[80] = {};
  snprintf(header, sizeof(header), "Anishape binary STL, unit scale %g", unitScale);
  bool ok = fwrite(header, 1, 80, f) == 80;
  const uint32_t n = (uint32_t)m.TriangleCount();
  ok = ok && fwrite(&n, 4, 1, f) == 1;
  for (uint32_t t = 0; t < n && ok; ++t) {
    float rec[12] = {};
    const float* p[3] = {&m.positions[(size_t)m.indices[t * 3] * 3], &m.positions[(size_t)m.indices[t * 3 + 1] * 3], &m.positions[(size_t)m.indices[t * 3 + 2] * 3]};
    const double e1[3] = {p[1][0] - (double)p[0][0], p[1][1] - (double)p[0][1], p[1][2] - (double)p[0][2]}, e2[3] = {p[2][0] - (double)p[0][0], p[2][1] - (double)p[0][1], p[2][2] - (double)p[0][2]};
    double nx = e1[1] * e2[2] - e1[2] * e2[1], ny = e1[2] * e2[0] - e1[0] * e2[2], nz = e1[0] * e2[1] - e1[1] * e2[0];
    const double l = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (l > 0) { nx /= l; ny /= l; nz /= l; }
    rec[0] = (float)nx; rec[1] = (float)ny; rec[2] = (float)nz;
    for (int k = 0; k < 3; ++k) for (int c = 0; c < 3; ++c) rec[3 + k * 3 + c] = (float)(p[k][c] * unitScale);
    const uint16_t attr = 0;
    ok = fwrite(rec, 4, 12, f) == 12 && fwrite(&attr, 2, 1, f) == 1;
  }
  ok = fflush(f) == 0 && ok;
  fclose(f);
  if (!ok && err) *err = "write failed";
  return ok;
}

}  // namespace anishape::io
