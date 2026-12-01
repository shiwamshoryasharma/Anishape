// Mesh importer tests (M3): synthetic fixtures per format, hostile inputs, mesh asset serialization, and (when present) the
// owner's real STL/DAE robot assets from geometry-testing-files (never committed; passed as argv[1] or found via the
// ANISHAPE_TEST_ASSETS compile definition).
#include <windows.h>
#include <psapi.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

#include "../core/Mesh.h"
#include "../io/MeshImport.h"

namespace fs = std::filesystem;
using namespace anishape;

static int checks = 0, failures = 0;
#define CHECK(cond, msg) do { ++checks; if (cond) printf("  PASS  %s\n", msg); else { ++failures; printf("  FAIL  %s\n", msg); } } while (0)
static bool Near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

static fs::path Dir() {
  wchar_t t[MAX_PATH];
  GetTempPathW(MAX_PATH, t);
  fs::path d = fs::path(t) / ("anishape-mesh-tests-" + std::to_string(GetCurrentProcessId()));
  fs::create_directories(d);
  return d;
}
static void Write(const fs::path& p, const std::string& s) { std::ofstream f(p, std::ios::binary); f.write(s.data(), (std::streamsize)s.size()); }

static io::StagedImport Imp(const fs::path& f, std::string* err, io::ImportOptions o = {}) {
  io::StagedImport s;
  err->clear();
  if (!io::ImportMeshFile(f, o, &s, err)) s = io::StagedImport{};
  return s;
}
static bool Fails(const fs::path& f, const char* needle) {
  std::string e;
  io::StagedImport s;
  const bool ok = io::ImportMeshFile(f, {}, &s, &e);
  if (ok) return false;
  return needle == nullptr || e.find(needle) != std::string::npos;
}

// unit cube [0,1]^3 as 12 triangles
static const float kCube[8][3] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
static const int kCubeTri[12][3] = {{0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7}, {0, 1, 5}, {0, 5, 4}, {1, 2, 6}, {1, 6, 5}, {2, 3, 7}, {2, 7, 6}, {3, 0, 4}, {3, 4, 7}};

static std::string BinaryStl() {
  std::string b(80, ' ');
  uint32_t n = 12;
  b.append((const char*)&n, 4);
  for (auto& t : kCubeTri) {
    float nrm[3] = {0, 0, 0};
    b.append((const char*)nrm, 12);
    for (int k = 0; k < 3; ++k) b.append((const char*)kCube[t[k]], 12);
    b.append(2, '\0');
  }
  return b;
}

static std::string Glb(const std::string& json, const std::string& bin) {
  auto pad = [](std::string s, char c) { while (s.size() % 4) s += c; return s; };
  std::string j = pad(json, ' '), b = pad(bin, '\0');
  std::string o = "glTF";
  uint32_t ver = 2, total = 12 + 8 + (uint32_t)j.size() + 8 + (uint32_t)b.size(), jl = (uint32_t)j.size(), jt = 0x4E4F534A, bl = (uint32_t)b.size(), bt = 0x004E4942;
  o.append((const char*)&ver, 4); o.append((const char*)&total, 4);
  o.append((const char*)&jl, 4); o.append((const char*)&jt, 4); o += j;
  o.append((const char*)&bl, 4); o.append((const char*)&bt, 4); o += b;
  return o;
}

int main(int argc, char** argv) {
  const fs::path dir = Dir();
  std::string err;

  printf("== crease-angle smoothing\n");
  {
    // a coarse flat-shaded sphere (octahedron subdivided once, every triangle with its own three vertices) and a flat-shaded cube
    auto addTri = [](core::MeshAsset& m, const float* a, const float* b, const float* c) {
      const uint32_t base = (uint32_t)m.VertexCount();
      for (const float* p : {a, b, c}) for (int k = 0; k < 3; ++k) m.positions.push_back(p[k]);
      m.indices.insert(m.indices.end(), {base, base + 1, base + 2});
    };
    core::MeshAsset sph;
    const float V[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const int F[8][3] = {{0, 2, 4}, {2, 1, 4}, {1, 3, 4}, {3, 0, 4}, {2, 0, 5}, {1, 2, 5}, {3, 1, 5}, {0, 3, 5}};
    auto mid = [](const float* a, const float* b, float* o) { for (int k = 0; k < 3; ++k) o[k] = (a[k] + b[k]) * 0.5f; const float l = std::sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]); for (int k = 0; k < 3; ++k) o[k] /= l; };
    for (const auto& f : F) {
      float ab[3], bc[3], ca[3];
      mid(V[f[0]], V[f[1]], ab); mid(V[f[1]], V[f[2]], bc); mid(V[f[2]], V[f[0]], ca);
      addTri(sph, V[f[0]], ab, ca); addTri(sph, ab, V[f[1]], bc); addTri(sph, ca, bc, V[f[2]]); addTri(sph, ab, bc, ca);
    }
    std::string e;
    CHECK(sph.Finalize(&e), "flat sphere finalises");
    const size_t flatVerts = sph.VertexCount();
    CHECK(sph.SmoothNormals(80.f) && sph.Finalize(&e), "smoothing a flat-shaded sphere changes it");  // a coarse sphere has ~65 degree facets: needs a wider crease
    float worst = 1;
    for (size_t v = 0; v < sph.VertexCount(); ++v) {
      const float* p = &sph.positions[v * 3];
      const float* n = &sph.normals[v * 3];
      worst = std::min(worst, p[0] * n[0] + p[1] * n[1] + p[2] * n[2]);  // the sphere is unit radius: a smooth normal equals the position
    }
    CHECK(worst > 0.97f, "after smoothing every vertex normal points radially out (no faceting left)");
    CHECK(sph.VertexCount() < flatVerts && sph.TriangleCount() == 32, "vertices are shared again (fewer than 3 per triangle), triangle count unchanged");

    core::MeshAsset cube;
    const float C[8][3] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
    const int Q[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
    for (const auto& q : Q) { addTri(cube, C[q[0]], C[q[1]], C[q[2]]); addTri(cube, C[q[0]], C[q[2]], C[q[3]]); }
    CHECK(cube.Finalize(&e), "flat cube finalises");
    CHECK(cube.SmoothNormals(50.f) && cube.Finalize(&e), "smoothing a cube runs");
    bool hard = true;
    for (size_t v = 0; v < cube.VertexCount(); ++v) {
      const float* n = &cube.normals[v * 3];
      hard = hard && (std::fabs(n[0]) > 0.999f || std::fabs(n[1]) > 0.999f || std::fabs(n[2]) > 0.999f);  // 90 degree edges stay hard
    }
    CHECK(hard, "the 90 degree edges of a cube stay hard (each normal is axis-aligned)");
    core::MeshAsset keep = sph;
    CHECK(!keep.SmoothNormals(80.f), "meshes that already carry smooth/authored normals are left alone");
    CHECK(Near(cube.Volume(), 1.0, 1e-6) && Near(cube.Area(), 6.0, 1e-5), "smoothing never moves geometry (volume 1, area 6)");
  }

  printf("== mesh asset\n");
  {
    auto a = std::make_shared<core::MeshAsset>();
    a->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    a->indices = {0, 1, 2};
    a->name = "tri";
    CHECK(a->Finalize(&err), "a triangle finalizes (normals generated, bounds, id)");
    CHECK(a->id.size() == 64 && Near(a->normals[2], 1.0, 1e-6) && a->boundsMax[0] == 1.f, "id is a SHA-256 hex digest; normal is +Z; bounds computed");
    const auto bytes = a->Serialize();
    core::MeshAsset b;
    CHECK(core::MeshAsset::Deserialize(bytes.data(), bytes.size(), &b, &err) && b.id == a->id && b.positions == a->positions && b.indices == a->indices, "serialize -> deserialize round-trips with the same content id");
    auto trunc = bytes;
    trunc.resize(bytes.size() - 5);
    CHECK(!core::MeshAsset::Deserialize(trunc.data(), trunc.size(), &b, &err), "truncated asset refused");
    auto badIdx = bytes;
    memcpy(&badIdx[badIdx.size() - 4], "\xFF\xFF\xFF\x7F", 4);
    CHECK(!core::MeshAsset::Deserialize(badIdx.data(), badIdx.size(), &b, &err), "out-of-range index refused");
    auto nanv = *a;
    nanv.positions[0] = NAN;
    CHECK(!nanv.Finalize(&err), "non-finite vertex refused");
    uint8_t junk[16] = {1, 2, 3};
    CHECK(!core::MeshAsset::Deserialize(junk, sizeof(junk), &b, &err), "junk refused");
  }

  printf("== STL\n");
  {
    Write(dir / "cube.stl", BinaryStl());
    auto s = Imp(dir / "cube.stl", &err);
    CHECK(s.nodes.size() == 1 && s.assets.size() == 1 && s.assets[0]->TriangleCount() == 12, "binary STL imports 12 triangles");
    CHECK(s.assets.empty() ? false : Near(s.assets[0]->Volume(), 1.0, 1e-6) && Near(s.assets[0]->Area(), 6.0, 1e-6), "cube volume 1 and area 6");
    std::string ascii = "solid c\n";
    for (auto& t : kCubeTri) { ascii += "facet normal 0 0 0\n outer loop\n"; for (int k = 0; k < 3; ++k) ascii += " vertex " + std::to_string(kCube[t[k]][0]) + " " + std::to_string(kCube[t[k]][1]) + " " + std::to_string(kCube[t[k]][2]) + "\n"; ascii += " endloop\nendfacet\n"; }
    ascii += "endsolid c\n";
    Write(dir / "ascii.stl", ascii);
    auto s2 = Imp(dir / "ascii.stl", &err);
    CHECK(!s2.assets.empty() && Near(s2.assets[0]->Volume(), 1.0, 1e-5), "ASCII STL imports with the same volume");
    io::ImportOptions mm;
    mm.unitScale = 0.001;
    auto s3 = Imp(dir / "cube.stl", &err, mm);
    CHECK(!s3.assets.empty() && Near(s3.assets[0]->boundsMax[0], 0.001, 1e-9), "unitScale override (mm -> m) applies");
    io::ImportOptions up;
    up.upAxis = 'Y';
    auto s4 = Imp(dir / "cube.stl", &err, up);
    CHECK(!s4.assets.empty() && Near(s4.assets[0]->boundsMin[1], -1.0, 1e-6) && Near(s4.assets[0]->boundsMax[2], 1.0, 1e-6), "Y-up override rotates to Z-up (y -> z, z -> -y)");
    CHECK(Near(s4.assets.empty() ? 0 : s4.assets[0]->Volume(), 1.0, 1e-5), "rotation keeps the volume positive (winding preserved)");
    auto bin = BinaryStl();
    Write(dir / "trunc.stl", bin.substr(0, bin.size() - 20));
    CHECK(Fails(dir / "trunc.stl", nullptr), "truncated binary STL refused");
    std::string huge(84, ' ');
    uint32_t n = 0x7FFFFFFF;
    memcpy(&huge[80], &n, 4);
    Write(dir / "huge.stl", huge);
    CHECK(Fails(dir / "huge.stl", nullptr), "STL declaring 2 billion triangles refused (size mismatch, no allocation)");
    Write(dir / "empty.stl", "");
    CHECK(Fails(dir / "empty.stl", nullptr), "empty file refused");
    Write(dir / "text.stl", "solid x\nvertex 1 2\nendsolid");
    CHECK(Fails(dir / "text.stl", nullptr), "malformed ASCII STL refused");
  }

  printf("== OBJ + MTL\n");
  {
    Write(dir / "q.mtl", "newmtl red\nKd 1 0 0\nNs 100\nd 0.5\nnewmtl blue\nKd 0 0 1\nmap_Kd tex.png\n");
    Write(dir / "q.obj",
          "mtllib q.mtl\no quad\nv 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nv 0 0 1\nv 1 0 1\nvn 0 0 1\n"
          "usemtl red\nf 1//1 2//1 3//1 4//1\nusemtl blue\nf -2 -1 3\nf 1 2 -2\n");
    auto s = Imp(dir / "q.obj", &err);
    CHECK(s.nodes.size() == 1 && !s.assets.empty(), "OBJ imports one object");
    if (!s.assets.empty()) {
      const auto& a = *s.assets[0];
      CHECK(a.TriangleCount() == 4, "quad is triangulated (2) plus 2 triangles, negative indices resolved");
      CHECK(a.materials.size() == 2 && a.submeshes.size() == 2, "two materials, two submeshes");
      CHECK(Near(a.materials[0].color[0], 1.0, 1e-9) && Near(a.materials[0].alpha, 0.5, 1e-9), "MTL Kd and d are read");
      CHECK(a.materials[1].texture == "tex.png", "map_Kd is kept as a safe relative name");
    }
    Write(dir / "bad.obj", "v 0 0 0\nv 1 0 0\nf 1 2 7\n");
    CHECK(Fails(dir / "bad.obj", "missing vertex"), "OBJ face referencing a missing vertex refused");
    Write(dir / "abs.obj", "mtllib C:/Windows/win.ini\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
    auto sa = Imp(dir / "abs.obj", &err);
    bool warned = false;
    for (auto& w : sa.warnings) warned = warned || w.find("not loaded") != std::string::npos;
    CHECK(!sa.assets.empty() && warned, "absolute mtllib path is refused with a warning (geometry still imports)");
    Write(dir / "nof.obj", "v 0 0 0\n");
    CHECK(Fails(dir / "nof.obj", nullptr), "OBJ without faces refused");
  }

  printf("== glTF / GLB\n");
  {
    // one triangle, Y-up: (0,0,0) (1,0,0) (0,1,0) in glTF = a triangle whose third vertex is +Y -> +Z after conversion
    float pos[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    uint16_t ind[3] = {0, 1, 2};
    std::string bin((const char*)pos, 36);
    bin.append((const char*)ind, 6);
    bin.append(2, '\0');
    const std::string meshes =
        R"("asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0,"translation":[1,2,3],"name":"tri"}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],)"
        R"("materials":[{"name":"m","pbrMetallicRoughness":{"baseColorFactor":[0.2,0.4,0.6,1],"metallicFactor":0.3,"roughnessFactor":0.7}}],)"
        R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":6}],)";
    Write(dir / "t.glb", Glb("{" + meshes + R"("buffers":[{"byteLength":44}]})", bin));
    auto s = Imp(dir / "t.glb", &err);
    CHECK(s.nodes.size() == 1 && !s.assets.empty(), "GLB with one triangle imports");
    if (!s.assets.empty()) {
      const auto& a = *s.assets[0];
      CHECK(Near(s.nodes[0].translation.x, 1, 1e-9) && Near(s.nodes[0].translation.y, -3, 1e-9) && Near(s.nodes[0].translation.z, 2, 1e-9), "node translation (1,2,3) Y-up becomes (1,-3,2) Z-up");
      CHECK(Near(a.boundsMax[2], 1.0, 1e-6) && Near(a.boundsMin[1], 0.0, 1e-6), "vertex +Y becomes +Z");
      CHECK(Near(a.materials[0].color[2], 0.6, 1e-9) && Near(a.materials[0].roughness, 0.7, 1e-9) && Near(a.materials[0].metallic, 0.3, 1e-9), "pbrMetallicRoughness factors are read");
    }
    // same file as .gltf with a base64 data URI buffer
    static const char* b64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string enc;
    for (size_t i = 0; i < bin.size(); i += 3) {
      uint32_t v = (uint8_t)bin[i] << 16 | (i + 1 < bin.size() ? (uint8_t)bin[i + 1] << 8 : 0) | (i + 2 < bin.size() ? (uint8_t)bin[i + 2] : 0);
      enc += b64[v >> 18 & 63]; enc += b64[v >> 12 & 63]; enc += i + 1 < bin.size() ? b64[v >> 6 & 63] : '='; enc += i + 2 < bin.size() ? b64[v & 63] : '=';
    }
    Write(dir / "t.gltf", "{" + meshes + R"("buffers":[{"byteLength":44,"uri":"data:application/octet-stream;base64,)" + enc + R"("}]})");
    auto s2 = Imp(dir / "t.gltf", &err);
    CHECK(!s2.assets.empty() && !s.assets.empty() && s2.assets[0]->id == s.assets[0]->id, "glTF with a data URI gives the identical asset (same content id) as the GLB");
    Write(dir / "esc.gltf", "{" + meshes + R"("buffers":[{"byteLength":44,"uri":"../secret.bin"}]})");
    CHECK(Fails(dir / "esc.gltf", "escapes"), "buffer URI escaping the directory refused");
    Write(dir / "net.gltf", "{" + meshes + R"("buffers":[{"byteLength":44,"uri":"http://example.com/x.bin"}]})");
    CHECK(Fails(dir / "net.gltf", "network"), "network URI refused (no network access)");
    std::string oob = meshes;
    const size_t at = oob.find("\"count\":3,\"type\":\"VEC3\"");
    oob.replace(at, 23, "\"count\":9000,\"type\":\"VEC3\"");
    Write(dir / "oob.glb", Glb("{" + oob + R"("buffers":[{"byteLength":44}]})", bin));
    CHECK(Fails(dir / "oob.glb", "past the end"), "accessor reading past its buffer refused");
    Write(dir / "dr.gltf", R"({"asset":{"version":"2.0"},"extensionsRequired":["KHR_draco_mesh_compression"]})");
    CHECK(Fails(dir / "dr.gltf", "not supported"), "Draco-compressed file refused with a clear message");
    Write(dir / "junk.glb", "glTF\x02\x00\x00\x00\x10\x00\x00\x00");
    CHECK(Fails(dir / "junk.glb", nullptr), "truncated GLB refused");
    Write(dir / "cyc.gltf", R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"children":[0]}]})");
    CHECK(Fails(dir / "cyc.gltf", "deep"), "node cycle refused instead of looping");
  }

  printf("== COLLADA\n");
  {
    const std::string dae =
        R"(<?xml version="1.0"?><COLLADA xmlns="http://www.collada.org/2005/11/COLLADASchema" version="1.4.1">)"
        R"(<asset><unit meter="0.001" name="millimeter"/><up_axis>Z_UP</up_axis></asset>)"
        R"(<library_effects><effect id="eff"><profile_COMMON><technique sid="s"><phong><diffuse><color>0.8 0.1 0.1 1</color></diffuse><shininess><float>64</float></shininess></phong></technique></profile_COMMON></effect></library_effects>)"
        R"(<library_materials><material id="mat" name="red"><instance_effect url="#eff"/></material></library_materials>)"
        R"(<library_geometries><geometry id="g" name="plate"><mesh>)"
        R"(<source id="p"><float_array id="pa" count="12">0 0 0 1000 0 0 1000 1000 0 0 1000 0</float_array><technique_common><accessor source="#pa" count="4" stride="3"><param name="X" type="float"/><param name="Y" type="float"/><param name="Z" type="float"/></accessor></technique_common></source>)"
        R"(<vertices id="v"><input semantic="POSITION" source="#p"/></vertices>)"
        R"(<polylist material="m1" count="1"><input semantic="VERTEX" source="#v" offset="0"/><vcount>4</vcount><p>0 1 2 3</p></polylist>)"
        R"(</mesh></geometry></library_geometries>)"
        R"(<library_visual_scenes><visual_scene id="vs"><node id="n" name="plateNode"><translate>1000 0 0</translate><rotate>0 0 1 90</rotate><instance_geometry url="#g"><bind_material><technique_common><instance_material symbol="m1" target="#mat"/></technique_common></bind_material></instance_geometry></node></visual_scene></library_visual_scenes>)"
        R"(<scene><instance_visual_scene url="#vs"/></scene></COLLADA>)";
    Write(dir / "plate.dae", dae);
    auto s = Imp(dir / "plate.dae", &err);
    CHECK(s.nodes.size() == 1 && !s.assets.empty(), "DAE imports a polylist quad");
    if (!s.assets.empty()) {
      const auto& a = *s.assets[0];
      CHECK(a.TriangleCount() == 2 && Near(a.Area(), 1.0, 1e-6), "quad -> 2 triangles; unit mm -> 1 m x 1 m = 1 m^2");
      CHECK(Near(s.nodes[0].translation.x, 1.0, 1e-9), "node translate 1000 mm -> 1 m");
      CHECK(Near(a.boundsMin[0], -1.0, 1e-5) && Near(a.boundsMax[0], 0.0, 1e-5) && Near(a.boundsMax[1], 1.0, 1e-5), "node rotate 90 deg about Z is baked into the vertices");
      CHECK(Near(a.materials[0].color[0], 0.8, 1e-6) && a.materials[0].name == "mat", "material bound through bind_material -> effect diffuse colour");
      CHECK(Near(a.materials[0].roughness, 1.0 - std::sqrt(0.5), 1e-6), "shininess maps to roughness");
      CHECK(a.normals[2] > 0.99f, "normals generated, pointing up");
    }
    std::string yup = dae;
    yup.replace(yup.find("Z_UP"), 4, "Y_UP");
    Write(dir / "yup.dae", yup);
    auto sy = Imp(dir / "yup.dae", &err);
    CHECK(!sy.assets.empty() && Near(sy.assets[0]->boundsMin[2], 0.0, 1e-5) && Near(sy.assets[0]->boundsMax[2], 1.0, 1e-5), "Y_UP documents are converted to Z-up");
    Write(dir / "xxe.dae", R"(<?xml version="1.0"?><!DOCTYPE c [<!ENTITY a "aaaa"><!ENTITY b "&a;&a;&a;&a;">]><COLLADA>&b;</COLLADA>)");
    CHECK(Fails(dir / "xxe.dae", "DOCTYPE"), "DOCTYPE with entity declarations refused (billion laughs / XXE)");
    Write(dir / "mis.dae", "<COLLADA><asset></COLLADA>");
    CHECK(Fails(dir / "mis.dae", "mismatched"), "mismatched XML tags refused");
    Write(dir / "notc.dae", "<html></html>");
    CHECK(Fails(dir / "notc.dae", "not a COLLADA"), "non-COLLADA XML refused");
    std::string oob = dae;
    oob.replace(oob.find("0 1 2 3"), 7, "0 1 2 9");
    Write(dir / "oob.dae", oob);
    CHECK(Fails(dir / "oob.dae", "out of range"), "vertex index out of range refused");
    std::string deep = "<COLLADA>";
    for (int i = 0; i < 700; ++i) deep += "<a>";
    Write(dir / "deep.dae", deep);
    CHECK(Fails(dir / "deep.dae", "deeply"), "700-level nesting refused");
    std::string badnum = dae;
    badnum.replace(badnum.find("1000 1000 0 0 1000 0"), 20, "1000 1000 0 0 x    0");
    Write(dir / "num.dae", badnum);
    CHECK(Fails(dir / "num.dae", "invalid number"), "non-numeric float_array refused");
    std::string tex = dae;
    tex.replace(tex.find("<color>0.8 0.1 0.1 1</color>"), 28, "<texture texture=\"img\" texcoord=\"UV\"/>");
    tex.replace(tex.find("<library_effects>"), 17, "<library_images><image id=\"img\"><init_from>..\\..\\secret.png</init_from></image></library_images><library_effects>");
    Write(dir / "tex.dae", tex);
    auto st = Imp(dir / "tex.dae", &err);
    bool refused = false;
    for (auto& w : st.warnings) refused = refused || w.find("escapes") != std::string::npos;
    CHECK(!st.assets.empty() && refused && st.assets[0]->materials[0].texture.empty(), "texture path escaping the directory is dropped with a warning");
  }

  printf("== unsupported / missing\n");
  CHECK(Fails(dir / "nope.obj", nullptr), "missing file refused");
  Write(dir / "x.step", "ISO-10303-21;");
  CHECK(Fails(dir / "x.step", "unsupported file type"), "STEP is not a mesh format here (handled by the CAD path)");

  // ---- the owner's real robot assets
  fs::path assets = argc > 1 ? fs::path(argv[1]) :
#ifdef ANISHAPE_TEST_ASSETS
      fs::path(ANISHAPE_TEST_ASSETS);
#else
      fs::path();
#endif
  printf("== real assets (%s)\n", assets.empty() ? "none" : "geometry-testing-files");
  if (assets.empty() || !fs::exists(assets)) {
    printf("  SKIP  geometry-testing-files not found; real-asset checks not run\n");
  } else {
    int dae = 0, daeOk = 0, pairs = 0, pairsMatch = 0, extentMatch = 0;
    double daeSeconds = 0;
    uint64_t tris = 0;
    std::string firstFail;
    for (auto& e : fs::recursive_directory_iterator(assets)) {
      if (!e.is_regular_file() || io::DetectFormat(e.path()) != "dae") continue;
      ++dae;
      const auto t0 = std::chrono::steady_clock::now();
      io::StagedImport s;
      std::string er;
      const bool ok = io::ImportMeshFile(e.path(), {}, &s, &er);
      daeSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
      if (!ok || s.assets.empty()) { if (firstFail.empty()) firstFail = e.path().filename().string() + ": " + er; continue; }
      ++daeOk;
      tris += s.triangles;
      fs::path stl = e.path();
      stl.replace_extension(".stl");
      if (!fs::exists(stl)) continue;
      io::StagedImport t;
      std::string er2;
      if (!io::ImportMeshFile(stl, {}, &t, &er2) || t.assets.empty()) continue;
      ++pairs;
      // compare overall bounds of everything in the DAE (node translations included) against the STL
      double mn[3] = {1e30, 1e30, 1e30}, mx[3] = {-1e30, -1e30, -1e30};
      for (auto& n : s.nodes) {
        if (n.asset < 0) continue;
        const auto& a = *s.assets[(size_t)n.asset];
        const double tr[3] = {n.translation.x, n.translation.y, n.translation.z};
        for (int k = 0; k < 3; ++k) { mn[k] = std::min(mn[k], a.boundsMin[k] + tr[k]); mx[k] = std::max(mx[k], a.boundsMax[k] + tr[k]); }
      }
      const auto& b = *t.assets[0];
      double diag = 0, worst = 0;
      for (int k = 0; k < 3; ++k) { diag += (b.boundsMax[k] - b.boundsMin[k]) * (b.boundsMax[k] - b.boundsMin[k]); worst = std::max({worst, std::fabs(mn[k] - b.boundsMin[k]), std::fabs(mx[k] - b.boundsMax[k])}); }
      diag = std::sqrt(diag);
      double extentErr = 0;
      for (int k = 0; k < 3; ++k) extentErr = std::max(extentErr, std::fabs((mx[k] - mn[k]) - (b.boundsMax[k] - b.boundsMin[k])));
      if (extentErr <= 0.002 * std::max(diag, 0.1)) ++extentMatch;
      if (worst <= 0.002 * std::max(diag, 0.1)) ++pairsMatch;
      else printf("    note: %s differs in position/orientation from its STL by %.4f m (diagonal %.3f m, extent error %.5f m); the DAE scene transform is applied as authored\n", e.path().filename().string().c_str(), worst, diag, extentErr);
    }
    char msg[200];
    snprintf(msg, sizeof(msg), "all %d real DAE files import (%d ok, %.1f s total, %llu triangles) %s", dae, daeOk, daeSeconds, (unsigned long long)tris, firstFail.c_str());
    CHECK(dae > 0 && daeOk == dae, msg);
    snprintf(msg, sizeof(msg), "DAE and STL of the same part have matching size per axis (%d of %d pairs; %d also match in position)", extentMatch, pairs, pairsMatch);
    CHECK(pairs > 0 && extentMatch == pairs, msg);
    PROCESS_MEMORY_COUNTERS pmc{};
    GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc));
    printf("  peak working set during real-asset import: %.0f MB\n", pmc.PeakWorkingSetSize / 1048576.0);
  }

  std::error_code ec;
  fs::remove_all(dir, ec);
  printf("\n%d checks, %d failed\n", checks, failures);
  return failures ? 1 : 0;
}
