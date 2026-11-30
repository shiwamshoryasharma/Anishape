#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
// glTF 2.0 / GLB importer. Dense accessors, triangle lists/strips/fans, node hierarchy (matrix or TRS), pbrMetallicRoughness
// base colour/factors. Not supported (reported as warnings or errors, never silently wrong): sparse accessors, Draco /
// meshopt compression, skins, morph targets, KHR_texture_transform. Texture pixels are embedded from M5 on.
#include <cmath>
#include <cstring>
#include <functional>

#include "MeshImport.h"

namespace fs = std::filesystem;

namespace anishape::io {

using core::Json;
using core::MeshAsset;
using core::MeshMaterial;

namespace {

bool Base64Decode(std::string_view s, std::string* out) {
  static int8_t T[256];
  static bool init = false;
  if (!init) {
    for (int i = 0; i < 256; ++i) T[i] = -1;
    const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (int i = 0; i < 64; ++i) T[(uint8_t)a[i]] = (int8_t)i;
    init = true;
  }
  out->clear();
  out->reserve(s.size() / 4 * 3);
  uint32_t acc = 0;
  int bits = 0;
  for (char c : s) {
    if (c == '=' || c == '\n' || c == '\r' || c == ' ') continue;
    const int8_t v = T[(uint8_t)c];
    if (v < 0) return false;
    acc = (acc << 6) | (uint32_t)v;
    bits += 6;
    if (bits >= 8) { bits -= 8; out->push_back((char)((acc >> bits) & 0xFF)); }
  }
  return true;
}

struct Gltf {
  const Json* root = nullptr;
  fs::path file;
  uint64_t maxBytes = 0;
  std::string glbBin;
  bool haveGlbBin = false;
  std::vector<std::string> buffers;
  std::vector<bool> loaded;
  StagedImport* out = nullptr;
  std::string error;

  bool Fail(const std::string& m) { if (error.empty()) error = m; return false; }

  const std::string* Buffer(size_t i) {
    const auto& arr = (*root)["buffers"].AsArray();
    if (i >= arr.size()) { Fail("buffer index out of range"); return nullptr; }
    if (buffers.empty()) { buffers.resize(arr.size()); loaded.assign(arr.size(), false); }
    if (loaded[i]) return &buffers[i];
    const Json& b = arr[i];
    const std::string& uri = b["uri"].AsString();
    if (uri.empty()) {
      if (i != 0 || !haveGlbBin) { Fail("buffer has no data (missing uri and no GLB binary chunk)"); return nullptr; }
      buffers[i] = glbBin;
    } else if (uri.rfind("data:", 0) == 0) {
      const size_t comma = uri.find(',');
      if (comma == std::string::npos || uri.find(";base64") == std::string::npos || !Base64Decode(std::string_view(uri).substr(comma + 1), &buffers[i])) { Fail("invalid data: URI in buffer"); return nullptr; }
    } else {
      fs::path p;
      std::string err;
      if (!SafeSibling(file, uri, &p, &err) || !LoadFileLimited(p, maxBytes, &buffers[i], &err)) { Fail("buffer '" + uri + "': " + err); return nullptr; }
    }
    if (buffers[i].size() < (size_t)b["byteLength"].AsNumber(0)) { Fail("buffer is shorter than its declared byteLength"); return nullptr; }
    loaded[i] = true;
    return &buffers[i];
  }

  /// Reads accessor `ai` into floats (n components each) or, with `asIndex`, into uint32 values.
  bool ReadAccessor(size_t ai, int wantComps, std::vector<float>* f, std::vector<uint32_t>* idx) {
    const auto& accs = (*root)["accessors"].AsArray();
    if (ai >= accs.size()) return Fail("accessor index out of range");
    const Json& a = accs[ai];
    if (a.Has("sparse")) return Fail("sparse accessors are not supported");
    if (!a["bufferView"].IsNumber()) return Fail("accessor without bufferView is not supported");
    const auto& views = (*root)["bufferViews"].AsArray();
    const size_t vi = (size_t)a["bufferView"].AsNumber();
    if (vi >= views.size()) return Fail("bufferView index out of range");
    const Json& v = views[vi];
    const std::string* buf = Buffer((size_t)v["buffer"].AsNumber());
    if (!buf) return false;
    const std::string& type = a["type"].AsString();
    const int comps = type == "SCALAR" ? 1 : type == "VEC2" ? 2 : type == "VEC3" ? 3 : type == "VEC4" ? 4 : 0;
    if (!comps || (wantComps && comps != wantComps)) return Fail("accessor has an unexpected type '" + type + "'");
    const int ct = (int)a["componentType"].AsNumber();
    const size_t csz = (ct == 5120 || ct == 5121) ? 1 : (ct == 5122 || ct == 5123) ? 2 : (ct == 5125 || ct == 5126) ? 4 : 0;
    if (!csz) return Fail("unsupported accessor componentType");
    const double countD = a["count"].AsNumber();
    if (countD < 0 || countD > (double)core::MeshLimits::kMaxIndices) return Fail("accessor count is too large");
    const size_t count = (size_t)countD;
    const size_t stride = v["byteStride"].IsNumber() ? (size_t)v["byteStride"].AsNumber() : comps * csz;
    const size_t start = (size_t)v["byteOffset"].AsNumber(0) + (size_t)a["byteOffset"].AsNumber(0);
    if (stride < comps * csz) return Fail("byteStride is smaller than the element size");
    if (count && (start > buf->size() || (count - 1) * stride + comps * csz > buf->size() - start)) return Fail("accessor reads past the end of its buffer");
    const bool norm = a["normalized"].AsBool(false);
    if (f) f->resize(count * comps);
    if (idx) idx->resize(count * comps);
    for (size_t i = 0; i < count; ++i)
      for (int c = 0; c < comps; ++c) {
        const uint8_t* p = (const uint8_t*)buf->data() + start + i * stride + c * csz;
        double val = 0;
        switch (ct) {
          case 5120: val = (int8_t)p[0]; if (norm) val = std::max(val / 127.0, -1.0); break;
          case 5121: val = p[0]; if (norm) val /= 255.0; break;
          case 5122: { int16_t x; memcpy(&x, p, 2); val = x; if (norm) val = std::max(val / 32767.0, -1.0); break; }
          case 5123: { uint16_t x; memcpy(&x, p, 2); val = x; if (norm) val /= 65535.0; break; }
          case 5125: { uint32_t x; memcpy(&x, p, 4); val = x; break; }
          default: { float x; memcpy(&x, p, 4); val = x; break; }
        }
        if (f) (*f)[i * comps + c] = (float)val;
        if (idx) (*idx)[i * comps + c] = (uint32_t)val;
      }
    return true;
  }

  MeshMaterial Material(int mi) {
    MeshMaterial m;
    const auto& mats = (*root)["materials"].AsArray();
    if (mi < 0 || (size_t)mi >= mats.size()) { m.name = "default"; return m; }
    const Json& j = mats[(size_t)mi];
    m.name = j["name"].AsString().empty() ? "material" + std::to_string(mi) : j["name"].AsString();
    const Json& pbr = j["pbrMetallicRoughness"];
    const auto& bc = pbr["baseColorFactor"].AsArray();
    if (bc.size() == 4) { for (int k = 0; k < 3; ++k) m.color[k] = bc[k].AsNumber(); m.alpha = bc[3].AsNumber(1); }
    else { m.color[0] = m.color[1] = m.color[2] = 1.0; }
    m.metallic = pbr["metallicFactor"].AsNumber(1.0);
    m.roughness = pbr["roughnessFactor"].AsNumber(1.0);
    if (pbr["baseColorTexture"].IsObject()) {
      const auto& texs = (*root)["textures"].AsArray();
      const size_t ti = (size_t)pbr["baseColorTexture"]["index"].AsNumber(-1);
      if (ti < texs.size()) {
        const auto& imgs = (*root)["images"].AsArray();
        const size_t ii = (size_t)texs[ti]["source"].AsNumber(-1);
        if (ii < imgs.size() && !imgs[ii]["uri"].AsString().empty() && imgs[ii]["uri"].AsString().rfind("data:", 0) != 0) {
          fs::path tp;
          std::string e;
          if (SafeSibling(file, imgs[ii]["uri"].AsString(), &tp, &e)) m.texture = tp.filename().string();
          else out->warnings.push_back("texture ignored: " + e);
        } else out->warnings.push_back("embedded texture data is not extracted yet (M5)");
      }
    }
    return m;
  }

  /// One mesh (all primitives) with `world` baked in.
  int BuildMesh(size_t meshIndex, const Mat4& world, const std::string& nodeName, core::Vec3* t) {
    const auto& meshes = (*root)["meshes"].AsArray();
    if (meshIndex >= meshes.size()) { Fail("mesh index out of range"); return -1; }
    const Json& mj = meshes[meshIndex];
    auto a = std::make_shared<MeshAsset>();
    bool haveNormals = true;
    for (const Json& prim : mj["primitives"].AsArray()) {
      const int mode = (int)prim["mode"].AsNumber(4);
      if (mode < 4 || mode > 6) { out->warnings.push_back("primitive with non-triangle mode " + std::to_string(mode) + " skipped"); continue; }
      if (!prim["attributes"]["POSITION"].IsNumber()) { out->warnings.push_back("primitive without POSITION skipped"); continue; }
      std::vector<float> pos, nor;
      if (!ReadAccessor((size_t)prim["attributes"]["POSITION"].AsNumber(), 3, &pos, nullptr)) return -1;
      const bool hasN = prim["attributes"]["NORMAL"].IsNumber();
      if (hasN && !ReadAccessor((size_t)prim["attributes"]["NORMAL"].AsNumber(), 3, &nor, nullptr)) return -1;
      if (hasN && nor.size() != pos.size()) { Fail("NORMAL count differs from POSITION"); return -1; }
      std::vector<uint32_t> ind;
      if (prim["indices"].IsNumber()) { if (!ReadAccessor((size_t)prim["indices"].AsNumber(), 1, nullptr, &ind)) return -1; }
      else { ind.resize(pos.size() / 3); for (size_t i = 0; i < ind.size(); ++i) ind[i] = (uint32_t)i; }
      std::vector<uint32_t> tri;
      if (mode == 4) tri = ind;
      else if (mode == 5) for (size_t i = 0; i + 2 < ind.size(); ++i) { if (i & 1) tri.insert(tri.end(), {ind[i + 1], ind[i], ind[i + 2]}); else tri.insert(tri.end(), {ind[i], ind[i + 1], ind[i + 2]}); }
      else for (size_t i = 1; i + 1 < ind.size(); ++i) tri.insert(tri.end(), {ind[0], ind[i], ind[i + 1]});
      tri.resize(tri.size() / 3 * 3);
      const uint32_t base = (uint32_t)a->VertexCount();
      if ((uint64_t)base + pos.size() / 3 > core::MeshLimits::kMaxVertices) { Fail("mesh has too many vertices"); return -1; }
      a->positions.insert(a->positions.end(), pos.begin(), pos.end());
      if (hasN) a->normals.insert(a->normals.end(), nor.begin(), nor.end()); else haveNormals = false;
      const uint32_t first = (uint32_t)a->indices.size();
      for (uint32_t i : tri) a->indices.push_back(i + base);
      const int mi = (int)prim["material"].AsNumber(-1);
      MeshMaterial mm = Material(mi);
      size_t slot = a->materials.size();
      for (size_t k = 0; k < a->materials.size(); ++k) if (a->materials[k] == mm) slot = k;
      if (slot == a->materials.size()) a->materials.push_back(mm);
      a->submeshes.push_back({first, (uint32_t)tri.size(), (uint32_t)slot});
    }
    if (a->indices.empty()) return -1;
    if (!haveNormals) a->normals.clear();
    a->name = mj["name"].AsString().empty() ? (nodeName.empty() ? "mesh" + std::to_string(meshIndex) : nodeName) : mj["name"].AsString();
    a->sourceFormat = "gltf";
    a->sourceFile = file.filename().string();
    *t = BakeLinear(world, a.get());
    std::string err;
    if (!a->Finalize(&err)) { Fail("mesh '" + a->name + "': " + err); return -1; }
    return out->AddAsset(a);
  }

  bool Walk(size_t ni, const Mat4& parent, int depth, uint32_t* budget) {
    const auto& nodes = (*root)["nodes"].AsArray();
    if (ni >= nodes.size()) return Fail("node index out of range");
    if (depth > 256 || ++*budget > 1'000'000) return Fail("node hierarchy is too deep or too large (cycle?)");
    const Json& n = nodes[ni];
    Mat4 local;
    const auto& mx = n["matrix"].AsArray();
    if (mx.size() == 16) { for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) local.m[r][c] = mx[(size_t)c * 4 + r].AsNumber(); }
    else {
      const auto& t = n["translation"].AsArray();
      const auto& q = n["rotation"].AsArray();
      const auto& s = n["scale"].AsArray();
      Mat4 T = t.size() == 3 ? Mat4::Translation(t[0].AsNumber(), t[1].AsNumber(), t[2].AsNumber()) : Mat4{};
      Mat4 R = q.size() == 4 ? Mat4::FromQuat(q[0].AsNumber(), q[1].AsNumber(), q[2].AsNumber(), q[3].AsNumber()) : Mat4{};
      Mat4 S = s.size() == 3 ? Mat4::Scale(s[0].AsNumber(1), s[1].AsNumber(1), s[2].AsNumber(1)) : Mat4{};
      local = T * R * S;
    }
    const Mat4 world = parent * local;
    if (n["mesh"].IsNumber()) {
      core::Vec3 t;
      const int ai = BuildMesh((size_t)n["mesh"].AsNumber(), world, n["name"].AsString(), &t);
      if (ai < 0 && !error.empty()) return false;
      if (ai >= 0) out->nodes.push_back({n["name"].AsString().empty() ? out->assets[(size_t)ai]->name : n["name"].AsString(), ai, t, {}});
    }
    if (n.Has("skin")) out->warnings.push_back("skins are ignored (the mesh is imported in its bind pose)");
    for (const Json& c : n["children"].AsArray()) if (!Walk((size_t)c.AsNumber(-1), world, depth + 1, budget)) return false;
    return true;
  }
};

}  // namespace

bool ImportGltf(const fs::path& file, const std::string& bytes, bool glb, const ImportOptions& opt, StagedImport* out, std::string* err) {
  Gltf g;
  g.file = file;
  g.maxBytes = opt.maxFileBytes;
  g.out = out;
  std::string_view jsonText = bytes;
  if (glb || bytes.compare(0, 4, "glTF") == 0) {
    if (bytes.size() < 20 || bytes.compare(0, 4, "glTF") != 0) { if (err) *err = "not a GLB file"; return false; }
    uint32_t ver, total;
    memcpy(&ver, bytes.data() + 4, 4);
    memcpy(&total, bytes.data() + 8, 4);
    if (ver != 2) { if (err) *err = "only glTF 2.0 is supported"; return false; }
    size_t off = 12;
    bool gotJson = false;
    while (off + 8 <= bytes.size() && off + 8 <= total) {
      uint32_t len, type;
      memcpy(&len, bytes.data() + off, 4);
      memcpy(&type, bytes.data() + off + 4, 4);
      off += 8;
      if (len > bytes.size() - off) { if (err) *err = "GLB chunk runs past the end of the file"; return false; }
      if (type == 0x4E4F534A && !gotJson) { jsonText = std::string_view(bytes).substr(off, len); gotJson = true; }
      else if (type == 0x004E4942 && !g.haveGlbBin) { g.glbBin.assign(bytes, off, len); g.haveGlbBin = true; }
      off += (len + 3) & ~3u;
    }
    if (!gotJson) { if (err) *err = "GLB has no JSON chunk"; return false; }
  }
  std::string perr;
  Json j = Json::Parse(jsonText, &perr);
  if (!perr.empty() || !j.IsObject()) { if (err) *err = "glTF JSON is invalid: " + perr; return false; }
  g.root = &j;
  if (j["asset"]["version"].AsString().rfind("2.", 0) != 0) { if (err) *err = "only glTF 2.0 is supported"; return false; }
  for (const Json& r : j["extensionsRequired"].AsArray())
    if (r.AsString() == "KHR_draco_mesh_compression" || r.AsString() == "EXT_meshopt_compression" || r.AsString() == "KHR_mesh_quantization")
      { if (err) *err = "required extension " + r.AsString() + " is not supported"; return false; }
  const Mat4 conv = [&] {
    const char up = opt.upAxis ? opt.upAxis : 'Y';
    const double s = opt.unitScale > 0 ? opt.unitScale : 1.0;
    Mat4 m = Mat4::Scale(s, s, s);
    if (up == 'Y') m = m * YUpToZUp();
    return m;
  }();
  out->name = file.stem().string();
  out->format = "gltf";
  uint32_t budget = 0;
  const auto& scenes = j["scenes"].AsArray();
  const auto& nodes = j["nodes"].AsArray();
  std::vector<size_t> roots;
  if (!scenes.empty()) {
    const size_t si = (size_t)j["scene"].AsNumber(0);
    for (const Json& r : scenes[si < scenes.size() ? si : 0]["nodes"].AsArray()) roots.push_back((size_t)r.AsNumber(-1));
  } else {
    std::vector<bool> isChild(nodes.size(), false);  // no scene: roots are the nodes nobody lists as a child
    for (const Json& n : nodes) for (const Json& c : n["children"].AsArray()) { const size_t ci = (size_t)c.AsNumber(-1); if (ci < isChild.size()) isChild[ci] = true; }
    for (size_t i = 0; i < nodes.size(); ++i) if (!isChild[i]) roots.push_back(i);
  }
  for (size_t r : roots) if (!g.Walk(r, conv, 0, &budget)) { if (err) *err = g.error; return false; }
  if (!g.error.empty()) { if (err) *err = g.error; return false; }
  return true;
}

}  // namespace anishape::io
