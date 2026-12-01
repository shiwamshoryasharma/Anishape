#include "Mesh.h"

#include <algorithm>
#include <unordered_map>
#include <cmath>
#include <cstring>

#include "Sha256.h"

namespace anishape::core {

namespace {
constexpr char kMagic[8] = {'A', 'N', 'M', 'E', 'S', 'H', '0', '1'};

struct Writer {
  std::vector<uint8_t> b;
  void Raw(const void* p, size_t n) { const auto* c = static_cast<const uint8_t*>(p); b.insert(b.end(), c, c + n); }
  void U32(uint32_t v) { Raw(&v, 4); }
  void U64(uint64_t v) { Raw(&v, 8); }
  void F64(double v) { Raw(&v, 8); }
  void Str(const std::string& s) { U32((uint32_t)s.size()); Raw(s.data(), s.size()); }
};

struct Reader {
  const uint8_t* p;
  size_t left;
  bool ok = true;
  bool Raw(void* out, size_t n) {
    if (!ok || n > left) { ok = false; return false; }
    memcpy(out, p, n);
    p += n;
    left -= n;
    return true;
  }
  uint32_t U32() { uint32_t v = 0; Raw(&v, 4); return v; }
  uint64_t U64() { uint64_t v = 0; Raw(&v, 8); return v; }
  double F64() { double v = 0; Raw(&v, 8); return v; }
  std::string Str(size_t maxLen = 4096) {
    uint32_t n = U32();
    if (!ok || n > maxLen || n > left) { ok = false; return {}; }
    std::string s((const char*)p, n);
    p += n;
    left -= n;
    return s;
  }
};
}  // namespace

std::vector<uint8_t> MeshAsset::ContentBytes() const {
  Writer w;
  w.U32((uint32_t)materials.size());
  for (const auto& m : materials) {
    w.Str(m.name);
    for (double c : m.color) w.F64(c);
    w.F64(m.alpha);
    w.F64(m.roughness);
    w.F64(m.metallic);
    w.Str(m.texture);
  }
  w.U32((uint32_t)submeshes.size());
  for (const auto& s : submeshes) { w.U32(s.firstIndex); w.U32(s.indexCount); w.U32(s.material); }
  w.U64(VertexCount());
  w.U64(indices.size());
  w.Raw(positions.data(), positions.size() * 4);
  w.Raw(normals.data(), normals.size() * 4);
  w.Raw(indices.data(), indices.size() * 4);
  return std::move(w.b);
}

std::vector<uint8_t> MeshAsset::Serialize() const {
  Writer w;
  w.Raw(kMagic, 8);
  w.Str(name);
  w.Str(sourceFormat);
  w.Str(sourceFile);
  const auto c = ContentBytes();
  w.Raw(c.data(), c.size());
  return std::move(w.b);
}

bool MeshAsset::Deserialize(const uint8_t* data, size_t size, MeshAsset* out, std::string* err) {
  auto fail = [&](const char* m) { if (err) *err = std::string("invalid mesh asset: ") + m; return false; };
  Reader r{data, size};
  char magic[8] = {};
  if (!r.Raw(magic, 8) || memcmp(magic, kMagic, 8) != 0) return fail("bad magic");
  MeshAsset a;
  a.name = r.Str();
  a.sourceFormat = r.Str();
  a.sourceFile = r.Str();
  const uint32_t nm = r.U32();
  if (!r.ok || nm > MeshLimits::kMaxMaterials) return fail("material count");
  for (uint32_t i = 0; i < nm && r.ok; ++i) {
    MeshMaterial m;
    m.name = r.Str();
    for (double& c : m.color) c = r.F64();
    m.alpha = r.F64();
    m.roughness = r.F64();
    m.metallic = r.F64();
    m.texture = r.Str();
    a.materials.push_back(std::move(m));
  }
  const uint32_t ns = r.U32();
  if (!r.ok || ns > MeshLimits::kMaxSubmeshes) return fail("submesh count");
  for (uint32_t i = 0; i < ns && r.ok; ++i) { SubMesh s; s.firstIndex = r.U32(); s.indexCount = r.U32(); s.material = r.U32(); a.submeshes.push_back(s); }
  const uint64_t nv = r.U64(), ni = r.U64();
  if (!r.ok || nv > MeshLimits::kMaxVertices || ni > MeshLimits::kMaxIndices) return fail("vertex/index count");
  if (nv * 24 + ni * 4 != r.left) return fail("size does not match the declared counts");
  a.positions.resize(nv * 3);
  a.normals.resize(nv * 3);
  a.indices.resize(ni);
  r.Raw(a.positions.data(), nv * 12);
  r.Raw(a.normals.data(), nv * 12);
  r.Raw(a.indices.data(), ni * 4);
  if (!r.ok) return fail("truncated");
  if (!a.Finalize(err)) return false;
  *out = std::move(a);
  return true;
}

bool MeshAsset::Finalize(std::string* err) {
  auto fail = [&](const std::string& m) { if (err) *err = m; return false; };
  if (positions.size() % 3 != 0) return fail("positions are not a multiple of 3");
  if (indices.size() % 3 != 0) return fail("indices are not a multiple of 3");
  const size_t nv = VertexCount();
  if (nv == 0 || indices.empty()) return fail("mesh has no triangles");
  if (nv > MeshLimits::kMaxVertices || indices.size() > MeshLimits::kMaxIndices) return fail("mesh is too large");
  for (float f : positions) if (!std::isfinite(f)) return fail("non-finite vertex position");
  for (uint32_t i : indices) if (i >= nv) return fail("index out of range");
  if (!normals.empty() && normals.size() != positions.size()) return fail("normals do not match positions");
  for (float f : normals) if (!std::isfinite(f)) return fail("non-finite normal");
  if (materials.empty()) materials.push_back(MeshMaterial{});
  if (submeshes.empty()) submeshes.push_back(SubMesh{0, (uint32_t)indices.size(), 0});
  for (const auto& s : submeshes) {
    if ((uint64_t)s.firstIndex + s.indexCount > indices.size() || s.firstIndex % 3 || s.indexCount % 3) return fail("submesh range is invalid");
    if (s.material >= materials.size()) return fail("submesh material index out of range");
  }
  for (auto& m : materials) {
    for (double& c : m.color) { if (!std::isfinite(c)) c = 0.7; c = std::clamp(c, 0.0, 1.0); }
    m.alpha = std::isfinite(m.alpha) ? std::clamp(m.alpha, 0.0, 1.0) : 1.0;
    m.roughness = std::isfinite(m.roughness) ? std::clamp(m.roughness, 0.0, 1.0) : 0.55;
    m.metallic = std::isfinite(m.metallic) ? std::clamp(m.metallic, 0.0, 1.0) : 0.0;
  }
  if (normals.empty()) {  // area-weighted smooth normals (unwelded sources such as STL come out flat-shaded)
    normals.assign(positions.size(), 0.f);
    for (size_t t = 0; t < indices.size(); t += 3) {
      const uint32_t a = indices[t], b = indices[t + 1], c = indices[t + 2];
      const float* pa = &positions[a * 3];
      const float* pb = &positions[b * 3];
      const float* pc = &positions[c * 3];
      const float e1[3] = {pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2]}, e2[3] = {pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2]};
      const float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
      for (uint32_t v : {a, b, c})
        for (int k = 0; k < 3; ++k) normals[v * 3 + k] += n[k];
    }
    for (size_t v = 0; v < nv; ++v) {
      float* n = &normals[v * 3];
      const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
      if (len > 1e-20f) { n[0] /= len; n[1] /= len; n[2] /= len; } else { n[0] = 0; n[1] = 0; n[2] = 1; }
    }
  }
  for (int k = 0; k < 3; ++k) { boundsMin[k] = positions[k]; boundsMax[k] = positions[k]; }
  for (size_t v = 1; v < nv; ++v)
    for (int k = 0; k < 3; ++k) { boundsMin[k] = std::min(boundsMin[k], positions[v * 3 + k]); boundsMax[k] = std::max(boundsMax[k], positions[v * 3 + k]); }
  const auto bytes = ContentBytes();
  id = Sha256::Hex(bytes.data(), bytes.size());
  return true;
}

double MeshAsset::Volume() const {
  double v = 0;
  for (size_t t = 0; t + 2 < indices.size(); t += 3) {
    const float* a = &positions[indices[t] * 3];
    const float* b = &positions[indices[t + 1] * 3];
    const float* c = &positions[indices[t + 2] * 3];
    v += ((double)a[0] * ((double)b[1] * c[2] - (double)b[2] * c[1]) - (double)a[1] * ((double)b[0] * c[2] - (double)b[2] * c[0]) + (double)a[2] * ((double)b[0] * c[1] - (double)b[1] * c[0])) / 6.0;
  }
  return v;
}

double MeshAsset::Area() const {
  double s = 0;
  for (size_t t = 0; t + 2 < indices.size(); t += 3) {
    const float* a = &positions[indices[t] * 3];
    const float* b = &positions[indices[t + 1] * 3];
    const float* c = &positions[indices[t + 2] * 3];
    const double e1[3] = {b[0] - (double)a[0], b[1] - (double)a[1], b[2] - (double)a[2]}, e2[3] = {c[0] - (double)a[0], c[1] - (double)a[1], c[2] - (double)a[2]};
    const double n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
    s += 0.5 * std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
  }
  return s;
}


// ---------------------------------------------------------------- crease-angle smoothing
namespace {
struct CellKey {
  int64_t x, y, z;
  bool operator==(const CellKey& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct CellHash {
  size_t operator()(const CellKey& k) const {
    uint64_t h = (uint64_t)k.x * 0x9E3779B97F4A7C15ull;
    h ^= (uint64_t)k.y * 0xC2B2AE3D27D4EB4Full + (h << 6) + (h >> 2);
    h ^= (uint64_t)k.z * 0x165667B19E3779F9ull + (h << 6) + (h >> 2);
    return (size_t)h;
  }
};
}  // namespace

bool MeshAsset::SmoothNormals(float creaseDeg, bool force) {
  const size_t nv = VertexCount(), nt = TriangleCount();
  if (nv == 0 || nt == 0 || creaseDeg <= 0.f) return false;
  // face normals (unit) and area-weighted vectors
  std::vector<float> fn(nt * 3), fv(nt * 3);
  for (size_t t = 0; t < nt; ++t) {
    const float* a = &positions[indices[t * 3] * 3];
    const float* b = &positions[indices[t * 3 + 1] * 3];
    const float* c = &positions[indices[t * 3 + 2] * 3];
    const float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    const float n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
    const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    for (int k = 0; k < 3; ++k) { fv[t * 3 + k] = n[k]; fn[t * 3 + k] = len > 1e-20f ? n[k] / len : 0.f; }
  }
  if (!force && !normals.empty()) {  // keep authored smooth normals: only repair meshes that are shaded flat
    size_t flat = 0, total = 0;
    for (size_t t = 0; t < nt; t += (nt > 20000 ? 7 : 1))
      for (int k = 0; k < 3; ++k) {
        const float* n = &normals[indices[t * 3 + k] * 3];
        if (n[0] * fn[t * 3] + n[1] * fn[t * 3 + 1] + n[2] * fn[t * 3 + 2] > 0.995f) ++flat;
        ++total;
      }
    if (total && (double)flat / (double)total < 0.6) return false;
  }
  // weld vertices that share a position (0.01 mm) so that unindexed sources (STL, per-face DAE) can be smoothed
  float lo[3] = {positions[0], positions[1], positions[2]}, hi[3] = {lo[0], lo[1], lo[2]};
  for (size_t v = 1; v < nv; ++v)
    for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], positions[v * 3 + k]); hi[k] = std::max(hi[k], positions[v * 3 + k]); }
  const double diag = std::sqrt(std::pow((double)hi[0] - lo[0], 2) + std::pow((double)hi[1] - lo[1], 2) + std::pow((double)hi[2] - lo[2], 2));
  const double cell = std::max(1e-6, std::min(1e-5, diag * 1e-6));
  std::unordered_map<CellKey, uint32_t, CellHash> weld;
  weld.reserve(nv);
  std::vector<uint32_t> weldOf(nv);
  for (size_t v = 0; v < nv; ++v) {
    const CellKey k{(int64_t)std::llround(positions[v * 3] / cell), (int64_t)std::llround(positions[v * 3 + 1] / cell), (int64_t)std::llround(positions[v * 3 + 2] / cell)};
    weldOf[v] = weld.try_emplace(k, (uint32_t)weld.size()).first->second;
  }
  const size_t nw = weld.size();
  // triangles incident to each welded vertex (CSR)
  std::vector<uint32_t> start(nw + 1, 0), fill(nw, 0), tris(nt * 3);
  for (size_t i = 0; i < nt * 3; ++i) ++start[weldOf[indices[i]] + 1];
  for (size_t w = 0; w < nw; ++w) start[w + 1] += start[w];
  for (size_t t = 0; t < nt; ++t)
    for (int k = 0; k < 3; ++k) { const uint32_t w = weldOf[indices[t * 3 + k]]; tris[start[w] + fill[w]++] = (uint32_t)t; }
  const float cosCrease = std::cos(creaseDeg * 3.14159265f / 180.f);
  // one output vertex per (welded position, quantised normal)
  struct OutKey {
    uint32_t w;
    int16_t nx, ny, nz;
    bool operator==(const OutKey& o) const { return w == o.w && nx == o.nx && ny == o.ny && nz == o.nz; }
  };
  struct OutHash {
    size_t operator()(const OutKey& k) const { return (size_t)((uint64_t)k.w * 0x9E3779B97F4A7C15ull ^ ((uint64_t)(uint16_t)k.nx << 32) ^ ((uint64_t)(uint16_t)k.ny << 16) ^ (uint16_t)k.nz); }
  };
  std::unordered_map<OutKey, uint32_t, OutHash> outMap;
  outMap.reserve(nv);
  std::vector<float> np, nn;
  std::vector<uint32_t> ni(indices.size());
  np.reserve(nv * 3);
  nn.reserve(nv * 3);
  for (size_t t = 0; t < nt; ++t) {
    for (int k = 0; k < 3; ++k) {
      const uint32_t v = indices[t * 3 + k], w = weldOf[v];
      float s[3] = {0, 0, 0};
      const uint32_t b = start[w], e = std::min<uint32_t>(start[w + 1], b + 96);  // a vertex shared by hundreds of faces (a cone tip) is capped
      for (uint32_t i = b; i < e; ++i) {
        const size_t u = tris[i];
        if (fn[u * 3] * fn[t * 3] + fn[u * 3 + 1] * fn[t * 3 + 1] + fn[u * 3 + 2] * fn[t * 3 + 2] >= cosCrease)
          for (int c = 0; c < 3; ++c) s[c] += fv[u * 3 + c];
      }
      float len = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
      if (len < 1e-20f) { for (int c = 0; c < 3; ++c) s[c] = fn[t * 3 + c]; len = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]); }
      if (len < 1e-20f) { s[0] = 0; s[1] = 0; s[2] = 1; len = 1; }
      for (int c = 0; c < 3; ++c) s[c] /= len;
      const OutKey key{w, (int16_t)std::lround(s[0] * 1000.f), (int16_t)std::lround(s[1] * 1000.f), (int16_t)std::lround(s[2] * 1000.f)};
      auto it = outMap.find(key);
      if (it == outMap.end()) {
        it = outMap.emplace(key, (uint32_t)(np.size() / 3)).first;
        for (int c = 0; c < 3; ++c) { np.push_back(positions[v * 3 + c]); nn.push_back(s[c]); }
      }
      ni[t * 3 + k] = it->second;
    }
  }
  positions = std::move(np);
  normals = std::move(nn);
  indices = std::move(ni);
  return true;
}

}  // namespace anishape::core
