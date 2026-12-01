#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "MeshImport.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <unordered_map>

namespace fs = std::filesystem;

namespace anishape::io {

using core::MeshAsset;
using core::MeshMaterial;
using core::SubMesh;

// ---------------------------------------------------------------- helpers
int StagedImport::AddAsset(std::shared_ptr<MeshAsset> a) {
  for (size_t i = 0; i < assets.size(); ++i)
    if (assets[i]->id == a->id) return (int)i;
  triangles += a->TriangleCount();
  assets.push_back(std::move(a));
  return (int)assets.size() - 1;
}

std::string DetectFormat(const fs::path& p) {
  std::string e = p.extension().string();
  std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return (char)std::tolower(c); });
  if (e == ".stl") return "stl";
  if (e == ".obj") return "obj";
  if (e == ".gltf") return "gltf";
  if (e == ".glb") return "glb";
  if (e == ".dae") return "dae";
  return "";
}

bool LoadFileLimited(const fs::path& p, uint64_t maxBytes, std::string* out, std::string* err) {
  std::error_code ec;
  const auto size = fs::file_size(p, ec);
  if (ec) { if (err) *err = "cannot read " + p.filename().string() + ": " + ec.message(); return false; }
  if (size > maxBytes) { if (err) *err = p.filename().string() + " is larger than the import limit of " + std::to_string(maxBytes >> 20) + " MiB"; return false; }
  std::ifstream f(p, std::ios::binary);
  if (!f) { if (err) *err = "cannot open " + p.filename().string(); return false; }
  out->resize((size_t)size);
  f.read(out->data(), (std::streamsize)size);
  if (!f) { if (err) *err = "short read from " + p.filename().string(); return false; }
  return true;
}

std::string UrlDecode(const std::string& s) {
  std::string o;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size() && std::isxdigit((unsigned char)s[i + 1]) && std::isxdigit((unsigned char)s[i + 2])) {
      o += (char)std::stoi(s.substr(i + 1, 2), nullptr, 16);
      i += 2;
    } else o += s[i];
  }
  return o;
}

bool SafeSibling(const fs::path& importingFile, std::string ref, fs::path* out, std::string* err) {
  auto fail = [&](const std::string& m) { if (err) *err = m; return false; };
  ref = UrlDecode(ref);
  if (ref.rfind("file://", 0) == 0) ref = ref.substr(7);
  if (ref.empty()) return fail("empty file reference");
  if (ref.find("://") != std::string::npos) return fail("network reference refused: " + ref);
  for (char& c : ref) if (c == '\\') c = '/';
  if (ref[0] == '/' || (ref.size() > 1 && ref[1] == ':')) return fail("absolute path reference refused: " + ref);
  const fs::path base = importingFile.parent_path().lexically_normal();
  const fs::path full = (base / fs::path(std::u8string(ref.begin(), ref.end()))).lexically_normal();
  const fs::path rel = full.lexically_relative(base);
  if (rel.empty() || *rel.begin() == "..") return fail("reference escapes the import directory: " + ref);
  *out = full;
  return true;
}

Mat4 Mat4::AxisAngle(double x, double y, double z, double a) {
  const double l = std::sqrt(x * x + y * y + z * z);
  Mat4 r;
  if (l < 1e-12) return r;
  x /= l; y /= l; z /= l;
  const double c = std::cos(a), s = std::sin(a), t = 1 - c;
  r.m[0][0] = t * x * x + c;     r.m[0][1] = t * x * y - s * z; r.m[0][2] = t * x * z + s * y;
  r.m[1][0] = t * x * y + s * z; r.m[1][1] = t * y * y + c;     r.m[1][2] = t * y * z - s * x;
  r.m[2][0] = t * x * z - s * y; r.m[2][1] = t * y * z + s * x; r.m[2][2] = t * z * z + c;
  return r;
}

Mat4 Mat4::FromQuat(double x, double y, double z, double w) {
  const double l = std::sqrt(x * x + y * y + z * z + w * w);
  Mat4 r;
  if (l < 1e-12) return r;
  x /= l; y /= l; z /= l; w /= l;
  r.m[0][0] = 1 - 2 * (y * y + z * z); r.m[0][1] = 2 * (x * y - z * w);     r.m[0][2] = 2 * (x * z + y * w);
  r.m[1][0] = 2 * (x * y + z * w);     r.m[1][1] = 1 - 2 * (x * x + z * z); r.m[1][2] = 2 * (y * z - x * w);
  r.m[2][0] = 2 * (x * z - y * w);     r.m[2][1] = 2 * (y * z + x * w);     r.m[2][2] = 1 - 2 * (x * x + y * y);
  return r;
}

Mat4 Mat4::operator*(const Mat4& o) const {
  Mat4 r;
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j) {
      double s = 0;
      for (int k = 0; k < 4; ++k) s += m[i][k] * o.m[k][j];
      r.m[i][j] = s;
    }
  return r;
}

double Mat4::Det3() const {
  return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
}

Mat4 YUpToZUp() {
  Mat4 r;
  r.m[0][0] = 1; r.m[0][1] = 0; r.m[0][2] = 0;
  r.m[1][0] = 0; r.m[1][1] = 0; r.m[1][2] = -1;
  r.m[2][0] = 0; r.m[2][1] = 1; r.m[2][2] = 0;
  return r;
}

core::Vec3 BakeLinear(const Mat4& w, MeshAsset* a) {
  const double det = w.Det3();
  double c[3][3];  // cofactor matrix = det * inverse-transpose
  c[0][0] = w.m[1][1] * w.m[2][2] - w.m[1][2] * w.m[2][1];  c[0][1] = w.m[1][2] * w.m[2][0] - w.m[1][0] * w.m[2][2];  c[0][2] = w.m[1][0] * w.m[2][1] - w.m[1][1] * w.m[2][0];
  c[1][0] = w.m[0][2] * w.m[2][1] - w.m[0][1] * w.m[2][2];  c[1][1] = w.m[0][0] * w.m[2][2] - w.m[0][2] * w.m[2][0];  c[1][2] = w.m[0][1] * w.m[2][0] - w.m[0][0] * w.m[2][1];
  c[2][0] = w.m[0][1] * w.m[1][2] - w.m[0][2] * w.m[1][1];  c[2][1] = w.m[0][2] * w.m[1][0] - w.m[0][0] * w.m[1][2];  c[2][2] = w.m[0][0] * w.m[1][1] - w.m[0][1] * w.m[1][0];
  const bool identity = [&] { for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) if (w.m[i][j] != (i == j ? 1.0 : 0.0)) return false; return true; }();
  if (!identity) {
    for (size_t v = 0; v + 2 < a->positions.size(); v += 3) {
      const double x = a->positions[v], y = a->positions[v + 1], z = a->positions[v + 2];
      a->positions[v] = (float)(w.m[0][0] * x + w.m[0][1] * y + w.m[0][2] * z);
      a->positions[v + 1] = (float)(w.m[1][0] * x + w.m[1][1] * y + w.m[1][2] * z);
      a->positions[v + 2] = (float)(w.m[2][0] * x + w.m[2][1] * y + w.m[2][2] * z);
    }
    const double sgn = det < 0 ? -1.0 : 1.0;
    for (size_t v = 0; v + 2 < a->normals.size(); v += 3) {
      const double x = a->normals[v], y = a->normals[v + 1], z = a->normals[v + 2];
      double nx = sgn * (c[0][0] * x + c[0][1] * y + c[0][2] * z), ny = sgn * (c[1][0] * x + c[1][1] * y + c[1][2] * z), nz = sgn * (c[2][0] * x + c[2][1] * y + c[2][2] * z);
      const double l = std::sqrt(nx * nx + ny * ny + nz * nz);
      if (l > 1e-20) { nx /= l; ny /= l; nz /= l; } else { nx = 0; ny = 0; nz = 1; }
      a->normals[v] = (float)nx; a->normals[v + 1] = (float)ny; a->normals[v + 2] = (float)nz;
    }
    if (det < 0)
      for (size_t t = 0; t + 2 < a->indices.size(); t += 3) std::swap(a->indices[t + 1], a->indices[t + 2]);
  }
  return {w.m[0][3], w.m[1][3], w.m[2][3]};
}

namespace {

/// Whole-file conversion applied to every importer: unit scale and up-axis.
Mat4 GlobalConversion(const ImportOptions& opt, char fileUp, double fileUnit) {
  const char up = opt.upAxis ? opt.upAxis : fileUp;
  const double s = opt.unitScale > 0 ? opt.unitScale : fileUnit;
  Mat4 m = Mat4::Scale(s, s, s);
  if (up == 'Y') m = m * YUpToZUp();
  return m;
}

// ---------------------------------------------------------------- STL
bool ParseStl(const std::string& b, MeshAsset* a, std::string* err) {
  auto le32 = [&](size_t o) { uint32_t v; memcpy(&v, b.data() + o, 4); return v; };
  const bool binary = b.size() >= 84 && b.size() == 84 + (uint64_t)le32(80) * 50;
  if (binary) {
    const uint32_t n = le32(80);
    if (n == 0) { if (err) *err = "STL contains no triangles"; return false; }
    if ((uint64_t)n * 3 > core::MeshLimits::kMaxVertices) { if (err) *err = "STL has too many triangles"; return false; }
    a->positions.resize((size_t)n * 9);
    a->indices.resize((size_t)n * 3);
    for (uint32_t t = 0; t < n; ++t) {
      const char* rec = b.data() + 84 + (size_t)t * 50 + 12;  // skip the stored facet normal (recomputed from the vertices)
      memcpy(&a->positions[(size_t)t * 9], rec, 36);
      for (int k = 0; k < 3; ++k) a->indices[(size_t)t * 3 + k] = t * 3 + k;
    }
    return true;
  }
  if (b.compare(0, 5, "solid") != 0) { if (err) *err = "not an STL file (neither binary size match nor an ASCII 'solid')"; return false; }
  const char* p = b.c_str();
  const char* end = p + b.size();
  uint32_t count = 0;
  while ((p = strstr(p, "vertex")) && p < end) {
    p += 6;
    char* q = nullptr;
    float v[3];
    for (int k = 0; k < 3; ++k) { v[k] = strtof(p, &q); if (q == p) { if (err) *err = "malformed ASCII STL vertex"; return false; } p = q; }
    a->positions.insert(a->positions.end(), v, v + 3);
    a->indices.push_back(count++);
    if (count > core::MeshLimits::kMaxVertices) { if (err) *err = "STL has too many triangles"; return false; }
  }
  if (count == 0 || count % 3) { if (err) *err = "ASCII STL has no complete triangles"; return false; }
  return true;
}

// ---------------------------------------------------------------- OBJ / MTL
struct ObjMat { MeshMaterial m; };

void ParseMtl(const fs::path& objFile, const std::string& libName, std::unordered_map<std::string, MeshMaterial>* mats, StagedImport* out, uint64_t maxBytes) {
  fs::path mp;
  std::string err, text;
  if (!SafeSibling(objFile, libName, &mp, &err) || !LoadFileLimited(mp, std::min<uint64_t>(maxBytes, 64ull << 20), &text, &err)) {
    out->warnings.push_back("material library '" + libName + "' not loaded: " + err);
    return;
  }
  MeshMaterial* cur = nullptr;
  size_t pos = 0;
  while (pos < text.size()) {
    size_t e = text.find('\n', pos);
    if (e == std::string::npos) e = text.size();
    std::string line = text.substr(pos, e - pos);
    pos = e + 1;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    size_t s = line.find_first_not_of(" \t");
    if (s == std::string::npos || line[s] == '#') continue;
    line = line.substr(s);
    std::string key = line.substr(0, line.find_first_of(" \t"));
    std::string rest = line.size() > key.size() ? line.substr(key.size() + 1) : "";
    if (key == "newmtl") { cur = &(*mats)[rest]; cur->name = rest; }
    else if (!cur) continue;
    else if (key == "Kd") { double r = 0.7, g = 0.7, b = 0.7; if (sscanf(rest.c_str(), "%lf %lf %lf", &r, &g, &b) >= 1) { cur->color[0] = r; cur->color[1] = g; cur->color[2] = b; } }
    else if (key == "d") { double d = 1; if (sscanf(rest.c_str(), "%lf", &d) == 1) cur->alpha = d; }
    else if (key == "Tr") { double d = 0; if (sscanf(rest.c_str(), "%lf", &d) == 1) cur->alpha = 1 - d; }
    else if (key == "Ns") { double n = 0; if (sscanf(rest.c_str(), "%lf", &n) == 1) cur->roughness = std::clamp(1.0 - std::sqrt(std::max(0.0, n)) / 31.6, 0.05, 1.0); }
    else if (key == "Pr") { double r = 0.5; if (sscanf(rest.c_str(), "%lf", &r) == 1) cur->roughness = r; }
    else if (key == "Pm") { double m = 0; if (sscanf(rest.c_str(), "%lf", &m) == 1) cur->metallic = m; }
    else if (key == "map_Kd") {
      size_t sp = rest.find_last_of(' ');  // options come first, the file name last
      std::string tex = sp == std::string::npos ? rest : rest.substr(sp + 1);
      fs::path tp;
      std::string terr;
      if (SafeSibling(objFile, tex, &tp, &terr)) cur->texture = tp.filename().string();
      else out->warnings.push_back("texture '" + tex + "' ignored: " + terr);
    }
  }
}

}  // namespace

bool ImportStl(const std::string& bytes, const std::string& fileName, const ImportOptions& opt, StagedImport* out, std::string* err) {
  auto a = std::make_shared<MeshAsset>();
  if (!ParseStl(bytes, a.get(), err)) return false;
  a->name = fs::path(fileName).stem().string();
  a->sourceFormat = "stl";
  a->sourceFile = fileName;
  const core::Vec3 t = BakeLinear(GlobalConversion(opt, 'Z', 1.0), a.get());
  if (!a->Finalize(err)) return false;
  out->name = a->name;
  out->format = "stl";
  out->nodes.push_back({a->name, out->AddAsset(a), t, {}});
  return true;
}

bool ImportObj(const fs::path& file, const std::string& b, const ImportOptions& opt, StagedImport* out, std::string* err) {
  const std::string fileName = file.filename().string();
  std::vector<float> P, N;
  std::unordered_map<std::string, MeshMaterial> mats;
  struct Obj { std::string name; MeshAsset asset; std::vector<std::vector<uint32_t>> byMat; std::unordered_map<uint64_t, uint32_t> remap; std::vector<std::string> matNames; };
  std::vector<std::unique_ptr<Obj>> objs;
  auto newObj = [&](const std::string& n) { objs.push_back(std::make_unique<Obj>()); objs.back()->name = n; };
  newObj(file.stem().string());
  std::string curMat;
  auto matIndex = [&](Obj& o, const std::string& name) -> size_t {
    for (size_t i = 0; i < o.matNames.size(); ++i) if (o.matNames[i] == name) return i;
    o.matNames.push_back(name);
    o.byMat.emplace_back();
    return o.matNames.size() - 1;
  };
  const char* p = b.c_str();
  const char* end = p + b.size();
  uint64_t faces = 0;
  while (p < end) {
    const char* e = (const char*)memchr(p, '\n', end - p);
    if (!e) e = end;
    std::string line(p, e);
    p = e + 1;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
    if (line.size() < 2 || line[0] == '#') continue;
    const char* s = line.c_str();
    if (s[0] == 'v' && s[1] == ' ') {
      double x, y, z;
      if (sscanf(s + 2, "%lf %lf %lf", &x, &y, &z) != 3) { if (err) *err = "malformed vertex line in OBJ"; return false; }
      if (P.size() / 3 >= core::MeshLimits::kMaxVertices) { if (err) *err = "OBJ has too many vertices"; return false; }
      P.push_back((float)x); P.push_back((float)y); P.push_back((float)z);
    } else if (s[0] == 'v' && s[1] == 'n') {
      double x, y, z;
      if (sscanf(s + 3, "%lf %lf %lf", &x, &y, &z) == 3) { N.push_back((float)x); N.push_back((float)y); N.push_back((float)z); }
    } else if (s[0] == 'f' && s[1] == ' ') {
      Obj& o = *objs.back();
      std::vector<uint32_t> ring;
      const char* q = s + 2;
      while (*q) {
        while (*q == ' ' || *q == '\t') ++q;
        if (!*q) break;
        char* r = nullptr;
        long vi = strtol(q, &r, 10), ti = 0, ni = 0;
        if (r == q) { if (err) *err = "malformed face in OBJ"; return false; }
        q = r;
        bool hasN = false;
        if (*q == '/') {
          ++q;
          ti = strtol(q, &r, 10);
          q = r;
          if (*q == '/') { ++q; ni = strtol(q, &r, 10); if (r != q) hasN = true; q = r; }
        }
        (void)ti;
        const long nv = (long)(P.size() / 3), nn = (long)(N.size() / 3);
        long pi = vi < 0 ? nv + vi : vi - 1, nj = hasN ? (ni < 0 ? nn + ni : ni - 1) : -1;
        if (pi < 0 || pi >= nv || (hasN && (nj < 0 || nj >= nn))) { if (err) *err = "OBJ face references a missing vertex or normal"; return false; }
        const uint64_t key = (uint64_t)pi << 32 | (uint32_t)(nj + 1);
        auto it = o.remap.find(key);
        if (it == o.remap.end()) {
          it = o.remap.emplace(key, (uint32_t)(o.asset.positions.size() / 3)).first;
          o.asset.positions.insert(o.asset.positions.end(), &P[(size_t)pi * 3], &P[(size_t)pi * 3] + 3);
          if (hasN) o.asset.normals.insert(o.asset.normals.end(), &N[(size_t)nj * 3], &N[(size_t)nj * 3] + 3);
        }
        ring.push_back(it->second);
      }
      if (ring.size() < 3) continue;
      if (++faces > core::MeshLimits::kMaxIndices / 3) { if (err) *err = "OBJ has too many faces"; return false; }
      auto& dst = o.byMat[matIndex(o, curMat)];
      for (size_t k = 1; k + 1 < ring.size(); ++k) { dst.push_back(ring[0]); dst.push_back(ring[k]); dst.push_back(ring[k + 1]); }
    } else if (strncmp(s, "usemtl ", 7) == 0) {
      curMat = s + 7;
    } else if (strncmp(s, "mtllib ", 7) == 0) {
      ParseMtl(file, s + 7, &mats, out, opt.maxFileBytes);
    } else if ((s[0] == 'o' || s[0] == 'g') && s[1] == ' ') {
      if (!objs.back()->byMat.empty()) newObj(s + 2);
      else objs.back()->name = s + 2;
    }
  }
  const Mat4 conv = GlobalConversion(opt, 'Z', 1.0);
  for (auto& op : objs) {
    Obj& o = *op;
    if (o.byMat.empty()) continue;
    // partial normals (some corners had none) would misalign the arrays; fall back to generated normals in that case
    if (o.asset.normals.size() != o.asset.positions.size()) o.asset.normals.clear();
    for (size_t m = 0; m < o.byMat.size(); ++m) {
      MeshMaterial mm;
      auto it = mats.find(o.matNames[m]);
      if (it != mats.end()) mm = it->second;
      else mm.name = o.matNames[m].empty() ? "default" : o.matNames[m];
      o.asset.materials.push_back(mm);
      o.asset.submeshes.push_back({(uint32_t)o.asset.indices.size(), (uint32_t)o.byMat[m].size(), (uint32_t)m});
      o.asset.indices.insert(o.asset.indices.end(), o.byMat[m].begin(), o.byMat[m].end());
    }
    auto a = std::make_shared<MeshAsset>(std::move(o.asset));
    a->name = o.name.empty() ? file.stem().string() : o.name;
    a->sourceFormat = "obj";
    a->sourceFile = fileName;
    const core::Vec3 t = BakeLinear(conv, a.get());
    if (!a->Finalize(err)) return false;
    out->nodes.push_back({a->name, out->AddAsset(a), t, {}});
  }
  if (out->nodes.empty()) { if (err) *err = "OBJ contains no faces"; return false; }
  out->name = file.stem().string();
  out->format = "obj";
  return true;
}

bool ImportMeshFile(const fs::path& file, const ImportOptions& opt, StagedImport* out, std::string* err) {
  const std::string fmt = DetectFormat(file);
  if (fmt.empty()) { if (err) *err = "unsupported file type: " + file.extension().string() + " (supported: .stl .obj .gltf .glb .dae)"; return false; }
  std::string bytes;
  if (!LoadFileLimited(file, opt.maxFileBytes, &bytes, err)) return false;
  *out = StagedImport{};
  bool ok = false;
  try {
    if (fmt == "stl") ok = ImportStl(bytes, file.filename().string(), opt, out, err);
    else if (fmt == "obj") ok = ImportObj(file, bytes, opt, out, err);
    else if (fmt == "gltf" || fmt == "glb") ok = ImportGltf(file, bytes, fmt == "glb", opt, out, err);
    else ok = ImportDae(file, bytes, opt, out, err);
  } catch (const std::exception& e) {
    if (err) *err = std::string("import failed: ") + e.what();
    return false;
  }
  if (ok && out->nodes.empty()) { if (err) *err = "the file contains no mesh geometry"; return false; }
  if (ok && opt.smoothAngleDeg > 0.f) {  // flat-shaded sources (STL, per-face COLLADA) look like boxes: smooth them within the crease angle
    std::vector<std::shared_ptr<core::MeshAsset>> unique;
    std::vector<int> remap(out->assets.size(), -1);
    for (size_t i = 0; i < out->assets.size(); ++i) {
      auto& a = out->assets[i];
      if (a->SmoothNormals(opt.smoothAngleDeg, false)) {
        std::string ferr;
        if (!a->Finalize(&ferr)) { if (err) *err = "smoothing failed: " + ferr; return false; }
      }
      for (size_t j = 0; j < unique.size(); ++j) if (unique[j]->id == a->id) { remap[i] = (int)j; break; }
      if (remap[i] < 0) { unique.push_back(a); remap[i] = (int)unique.size() - 1; }
    }
    for (auto& n : out->nodes) if (n.asset >= 0) n.asset = remap[(size_t)n.asset];
    out->assets = std::move(unique);
  }
  return ok;
}

}  // namespace anishape::io
