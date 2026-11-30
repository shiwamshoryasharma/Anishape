#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
// COLLADA (.dae) importer: library_geometries (triangles / polylist / polygons), library_materials -> effects (phong, blinn,
// lambert, constant: diffuse colour or texture reference, transparency, shininess), library_nodes, visual scenes with
// matrix/translate/rotate/scale, instance_geometry + bind_material, <unit>, <up_axis>. Skinning is ignored (bind pose).
#include <charconv>
#include <cmath>
#include <map>
#include <unordered_map>

#include "MeshImport.h"
#include "Xml.h"

namespace fs = std::filesystem;

namespace anishape::io {

using core::MeshAsset;
using core::MeshMaterial;

namespace {

constexpr double kPi = 3.14159265358979323846;

bool ParseFloats(std::string_view s, std::vector<float>* out, size_t reserve = 0) {
  out->clear();
  out->reserve(reserve);
  size_t i = 0;
  const size_t n = s.size();
  while (i < n) {
    while (i < n && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) ++i;
    if (i >= n) break;
    if (s[i] == '+') ++i;
    float v;
    auto r = std::from_chars(s.data() + i, s.data() + n, v);
    if (r.ec != std::errc() || !std::isfinite(v)) return false;
    out->push_back(v);
    i = (size_t)(r.ptr - s.data());
  }
  return true;
}

bool ParseUInts(std::string_view s, std::vector<uint32_t>* out) {
  out->clear();
  size_t i = 0;
  const size_t n = s.size();
  while (i < n) {
    while (i < n && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) ++i;
    if (i >= n) break;
    uint32_t v;
    auto r = std::from_chars(s.data() + i, s.data() + n, v);
    if (r.ec != std::errc()) return false;
    out->push_back(v);
    i = (size_t)(r.ptr - s.data());
  }
  return true;
}

std::string Ref(const std::string& url) { return !url.empty() && url[0] == '#' ? url.substr(1) : url; }

struct Source { std::vector<float> data; int stride = 3; };
struct Prim { std::string material; std::vector<uint32_t> idx; };
struct Geo { std::string name; std::vector<float> pos, nor; std::vector<Prim> prims; bool hasNormals = false; };

struct Dae {
  XmlDoc xml;
  std::string error;
  fs::path file;
  StagedImport* out = nullptr;
  std::map<std::string, const XNode*> byId;        // every element with an id
  std::map<std::string, Geo> geos;                 // parsed lazily
  std::map<std::string, MeshMaterial> effects;     // effect id -> material
  std::map<std::string, std::string> materialEffect;  // material id -> effect id
  std::map<std::string, std::string> images;       // image id -> path
  std::map<std::string, std::string> controllers;  // controller id -> source geometry id

  bool Fail(const std::string& m) { if (error.empty()) error = m; return false; }

  void Index(const XNode* n, int depth = 0) {
    if (n->HasAttr("id")) byId[n->Attr("id")] = n;
    for (auto* c : n->children) Index(c, depth + 1);
  }

  // ---- geometry
  bool ParseGeometry(const std::string& id, Geo** result) {
    auto it = geos.find(id);
    if (it != geos.end()) { *result = &it->second; return true; }
    auto bi = byId.find(id);
    if (bi == byId.end() || bi->second->name != "geometry") return Fail("geometry '" + id + "' not found");
    const XNode* mesh = bi->second->Child("mesh");
    if (!mesh) { out->warnings.push_back("geometry '" + id + "' has no <mesh> (convex_mesh/spline unsupported); skipped"); *result = nullptr; return true; }
    std::map<std::string, Source> sources;
    for (const XNode* s : mesh->Children("source")) {
      const XNode* fa = s->Child("float_array");
      if (!fa) continue;
      Source src;
      const XNode* tc = s->Child("technique_common");
      const XNode* acc = tc ? tc->Child("accessor") : nullptr;
      if (acc && acc->HasAttr("stride")) src.stride = std::max(1, atoi(acc->Attr("stride").c_str()));
      const size_t cnt = (size_t)atoll(fa->Attr("count").c_str());
      if (cnt > core::MeshLimits::kMaxVertices * 3) return Fail("float_array is too large");
      if (!ParseFloats(fa->text, &src.data, cnt)) return Fail("invalid number in float_array of source '" + s->Attr("id") + "'");
      sources[s->Attr("id")] = std::move(src);
    }
    std::string vertPos, vertNor;
    std::string vertId;
    if (const XNode* v = mesh->Child("vertices")) {
      vertId = v->Attr("id");
      for (const XNode* in : v->Children("input")) {
        if (in->Attr("semantic") == "POSITION") vertPos = Ref(in->Attr("source"));
        else if (in->Attr("semantic") == "NORMAL") vertNor = Ref(in->Attr("source"));
      }
    }
    if (vertPos.empty() || !sources.count(vertPos)) return Fail("geometry '" + id + "' has no POSITION source");
    Geo g;
    g.name = bi->second->Attr("name").empty() ? id : bi->second->Attr("name");
    const Source& P = sources[vertPos];
    if (P.stride < 3) return Fail("POSITION source has stride < 3");
    const size_t nP = P.data.size() / P.stride;
    std::unordered_map<uint64_t, uint32_t> remap;
    const Source* Nsrc = nullptr;
    auto addVertex = [&](uint32_t pi, long ni) -> uint32_t {
      const uint64_t key = (uint64_t)pi << 32 | (uint32_t)(ni + 1);
      auto f = remap.find(key);
      if (f != remap.end()) return f->second;
      const uint32_t v = (uint32_t)(g.pos.size() / 3);
      g.pos.insert(g.pos.end(), &P.data[(size_t)pi * P.stride], &P.data[(size_t)pi * P.stride] + 3);
      if (Nsrc && ni >= 0) g.nor.insert(g.nor.end(), &Nsrc->data[(size_t)ni * Nsrc->stride], &Nsrc->data[(size_t)ni * Nsrc->stride] + 3);
      remap.emplace(key, v);
      return v;
    };
    for (const char* tag : {"triangles", "polylist", "polygons"}) {
      for (const XNode* pr : mesh->Children(tag)) {
        int stride = 1, offV = -1, offN = -1;
        std::string normSrc = vertNor;  // normals declared on <vertices> are indexed with the vertex index
        for (const XNode* in : pr->Children("input")) {
          const int off = atoi(in->Attr("offset").c_str());
          stride = std::max(stride, off + 1);
          const std::string sem = in->Attr("semantic");
          if (sem == "VERTEX") offV = off;
          else if (sem == "NORMAL") { offN = off; normSrc = Ref(in->Attr("source")); }
        }
        if (offV < 0) return Fail("<" + std::string(tag) + "> without a VERTEX input");
        const bool normFromVertices = offN < 0 && !vertNor.empty();
        Nsrc = nullptr;
        if (!normSrc.empty() && sources.count(normSrc) && sources[normSrc].stride >= 3 && (offN >= 0 || normFromVertices)) Nsrc = &sources[normSrc];
        std::vector<uint32_t> p, vc;
        std::vector<uint32_t> allP;
        const std::string tg = tag;
        if (tg == "polygons") { for (const XNode* pp : pr->Children("p")) { std::vector<uint32_t> one; if (!ParseUInts(pp->text, &one)) return Fail("invalid <p> data"); allP.insert(allP.end(), one.begin(), one.end()); allP.push_back(UINT32_MAX); } }
        else { const XNode* pp = pr->Child("p"); if (pp && !ParseUInts(pp->text, &allP)) return Fail("invalid <p> data"); }
        if (tg == "polylist") { const XNode* v = pr->Child("vcount"); if (!v || !ParseUInts(v->text, &vc)) return Fail("polylist without valid <vcount>"); }
        Prim prim;
        prim.material = pr->Attr("material");
        auto corner = [&](size_t base) -> uint32_t {  // base = index of the corner's first value in allP
          const uint32_t pi = allP[base + offV];
          if (pi >= nP) { Fail("vertex index out of range"); return 0; }
          long ni = -1;
          if (Nsrc) {
            const uint32_t raw = normFromVertices ? pi : allP[base + offN];
            if ((size_t)raw >= Nsrc->data.size() / Nsrc->stride) { Fail("normal index out of range"); return 0; }
            ni = (long)raw;
          }
          return addVertex(pi, ni);
        };
        std::vector<uint32_t> poly;
        auto flush = [&]() {
          for (size_t k = 1; k + 1 < poly.size(); ++k) { prim.idx.push_back(poly[0]); prim.idx.push_back(poly[k]); prim.idx.push_back(poly[k + 1]); }
          poly.clear();
        };
        size_t pos = 0;
        if (tg == "triangles") {
          if (allP.size() % ((size_t)stride * 3)) return Fail("triangles <p> length does not match the input layout");
          for (; pos + stride <= allP.size(); pos += stride) { poly.push_back(corner(pos)); if (poly.size() == 3) flush(); if (!error.empty()) return false; }
        } else if (tg == "polylist") {
          for (uint32_t cnt : vc) {
            if ((uint64_t)pos + (uint64_t)cnt * stride > allP.size()) return Fail("polylist <vcount> exceeds <p>");
            for (uint32_t k = 0; k < cnt; ++k) { poly.push_back(corner(pos)); pos += stride; }
            flush();
            if (!error.empty()) return false;
          }
        } else {
          for (; pos < allP.size();) {
            if (allP[pos] == UINT32_MAX) { flush(); ++pos; continue; }
            if (pos + stride > allP.size()) return Fail("polygons <p> is truncated");
            poly.push_back(corner(pos));
            pos += stride;
            if (!error.empty()) return false;
          }
        }
        if (g.pos.size() / 3 > core::MeshLimits::kMaxVertices) return Fail("geometry has too many vertices");
        if (!prim.idx.empty()) g.prims.push_back(std::move(prim));
        if (Nsrc) g.hasNormals = true;
      }
    }
    for (const char* tag : {"trifans", "tristrips", "lines", "linestrips"})
      if (!mesh->Children(tag).empty()) out->warnings.push_back(std::string("<") + tag + "> primitives in geometry '" + id + "' are not imported");
    if (g.hasNormals && g.nor.size() != g.pos.size()) g.nor.clear();  // mixed primitives: let Finalize generate normals
    auto ins = geos.emplace(id, std::move(g));
    *result = &ins.first->second;
    return true;
  }

  // ---- materials
  void ParseLibraries(const XNode* root) {
    for (const XNode* lib : root->Children("library_images"))
      for (const XNode* im : lib->Children("image")) {
        const XNode* from = im->Child("init_from");
        if (from) images[im->Attr("id")] = XNode::Decode(from->text);
      }
    for (const XNode* lib : root->Children("library_effects"))
      for (const XNode* ef : lib->Children("effect")) effects[ef->Attr("id")] = ParseEffect(ef);
    for (const XNode* lib : root->Children("library_materials"))
      for (const XNode* m : lib->Children("material")) {
        const XNode* ie = m->Child("instance_effect");
        if (ie) materialEffect[m->Attr("id")] = Ref(ie->Attr("url"));
      }
    for (const XNode* lib : root->Children("library_controllers"))
      for (const XNode* c : lib->Children("controller"))
        if (const XNode* sk = c->Child("skin")) controllers[c->Attr("id")] = Ref(sk->Attr("source"));
  }

  MeshMaterial ParseEffect(const XNode* ef) {
    MeshMaterial m;
    m.name = ef->Attr("id");
    const XNode* common = ef->Child("profile_COMMON");
    if (!common) return m;
    std::map<std::string, std::string> param;  // sampler/surface newparam sid -> image id or next sid
    for (const XNode* np : common->Children("newparam")) {
      if (const XNode* s = np->Child("surface")) { if (const XNode* f = s->Child("init_from")) param[np->Attr("sid")] = std::string(f->text); }
      else if (const XNode* sm = np->Child("sampler2D")) { if (const XNode* f = sm->Child("source")) param[np->Attr("sid")] = std::string(f->text); }
    }
    const XNode* tech = common->Child("technique");
    if (!tech) return m;
    const XNode* shade = nullptr;
    for (const char* t : {"phong", "blinn", "lambert", "constant"}) if ((shade = tech->Child(t))) break;
    if (!shade) return m;
    if (const XNode* d = shade->Child("diffuse")) {
      if (const XNode* c = d->Child("color")) {
        std::vector<float> v;
        if (ParseFloats(c->text, &v) && v.size() >= 3) { for (int k = 0; k < 3; ++k) m.color[k] = v[k]; if (v.size() >= 4) m.alpha = v[3]; }
      } else if (const XNode* tx = d->Child("texture")) {
        std::string key = tx->Attr("texture");
        for (int hop = 0; hop < 4 && param.count(key); ++hop) key = param[key];
        auto im = images.find(key);
        std::string path = im != images.end() ? im->second : key;
        fs::path safe;
        std::string e;
        if (!path.empty() && SafeSibling(file, path, &safe, &e)) m.texture = safe.filename().string();
        else if (!path.empty()) out->warnings.push_back("texture '" + path + "' ignored: " + e);
        m.color[0] = m.color[1] = m.color[2] = 1.0;  // a textured surface is modulated by white until texturing lands (M5)
      }
    }
    if (const XNode* tr = shade->Child("transparency")) {
      if (const XNode* f = tr->Child("float")) {
        const double t = atof(std::string(f->text).c_str());
        const XNode* tc = shade->Child("transparent");
        const bool rgbZero = tc && tc->Attr("opaque") == "RGB_ZERO";
        m.alpha = rgbZero ? 1.0 - t : t;
        if (m.alpha <= 0.0) m.alpha = 1.0;  // many exporters write 0 meaning "not transparent"
      }
    }
    if (const XNode* sh = shade->Child("shininess")) {
      if (const XNode* f = sh->Child("float")) { const double s = atof(std::string(f->text).c_str()); m.roughness = std::clamp(1.0 - std::sqrt(std::max(0.0, s) / 128.0), 0.05, 1.0); }
    }
    return m;
  }

  // ---- scene
  Mat4 LocalTransform(const XNode* n) {
    Mat4 m;
    for (const XNode* c : n->children) {
      std::vector<float> v;
      const std::string nm(c->name);
      if (nm == "matrix") { if (ParseFloats(c->text, &v) && v.size() == 16) { Mat4 t; for (int r = 0; r < 4; ++r) for (int k = 0; k < 4; ++k) t.m[r][k] = v[(size_t)r * 4 + k]; m = m * t; } }
      else if (nm == "translate") { if (ParseFloats(c->text, &v) && v.size() == 3) m = m * Mat4::Translation(v[0], v[1], v[2]); }
      else if (nm == "rotate") { if (ParseFloats(c->text, &v) && v.size() == 4) m = m * Mat4::AxisAngle(v[0], v[1], v[2], v[3] * kPi / 180.0); }
      else if (nm == "scale") { if (ParseFloats(c->text, &v) && v.size() == 3) m = m * Mat4::Scale(v[0], v[1], v[2]); }
      else if (nm == "lookat" || nm == "skew") out->warnings.push_back("<" + nm + "> transforms are ignored");
    }
    return m;
  }

  bool Instantiate(const std::string& geoId, const XNode* inst, const Mat4& world, const std::string& nodeName) {
    Geo* g = nullptr;
    if (!ParseGeometry(geoId, &g)) return false;
    if (!g || g->prims.empty()) return true;
    std::map<std::string, std::string> bind;  // symbol -> material id
    if (inst)
      if (const XNode* bm = inst->Child("bind_material"))
        if (const XNode* tc = bm->Child("technique_common"))
          for (const XNode* im : tc->Children("instance_material")) bind[im->Attr("symbol")] = Ref(im->Attr("target"));
    auto a = std::make_shared<MeshAsset>();
    a->positions = g->pos;
    if (g->hasNormals) a->normals = g->nor;
    for (const Prim& pr : g->prims) {
      MeshMaterial mm;
      mm.name = pr.material.empty() ? "default" : pr.material;
      auto b = bind.find(pr.material);
      std::string matId = b != bind.end() ? b->second : pr.material;
      auto me = materialEffect.find(matId);
      if (me != materialEffect.end() && effects.count(me->second)) { mm = effects[me->second]; mm.name = matId; }
      size_t slot = a->materials.size();
      for (size_t k = 0; k < a->materials.size(); ++k) if (a->materials[k] == mm) slot = k;
      if (slot == a->materials.size()) a->materials.push_back(mm);
      a->submeshes.push_back({(uint32_t)a->indices.size(), (uint32_t)pr.idx.size(), (uint32_t)slot});
      a->indices.insert(a->indices.end(), pr.idx.begin(), pr.idx.end());
    }
    a->name = !nodeName.empty() ? nodeName : g->name;
    a->sourceFormat = "dae";
    a->sourceFile = file.filename().string();
    const core::Vec3 t = BakeLinear(world, a.get());
    std::string err;
    if (!a->Finalize(&err)) return Fail("geometry '" + geoId + "': " + err);
    out->nodes.push_back({a->name, out->AddAsset(a), t, {}});
    return true;
  }

  bool WalkNode(const XNode* n, const Mat4& parent, int depth, uint32_t* budget) {
    if (depth > 256 || ++*budget > 2'000'000) return Fail("scene hierarchy is too deep or too large (instance cycle?)");
    const Mat4 world = parent * LocalTransform(n);
    const std::string nm = n->Attr("name").empty() ? n->Attr("id") : n->Attr("name");
    for (const XNode* c : n->children) {
      const std::string_view cn = c->name;
      if (cn == "instance_geometry") { if (!Instantiate(Ref(c->Attr("url")), c, world, nm)) return false; }
      else if (cn == "instance_controller") {
        auto ct = controllers.find(Ref(c->Attr("url")));
        if (ct != controllers.end()) { out->warnings.push_back("skinned mesh '" + nm + "' imported in its bind pose"); if (!Instantiate(ct->second, c, world, nm)) return false; }
      } else if (cn == "node") { if (!WalkNode(c, world, depth + 1, budget)) return false; }
      else if (cn == "instance_node") {
        auto it = byId.find(Ref(c->Attr("url")));
        if (it != byId.end() && !WalkNode(it->second, world, depth + 1, budget)) return false;
      }
    }
    return true;
  }
};

}  // namespace

bool ImportDae(const fs::path& file, const std::string& bytes, const ImportOptions& opt, StagedImport* out, std::string* err) {
  Dae d;
  d.file = file;
  d.out = out;
  std::string perr;
  if (!d.xml.Parse(bytes, &perr)) { if (err) *err = perr; return false; }
  const XNode* root = d.xml.root;
  if (root->name != "COLLADA") { if (err) *err = "not a COLLADA document (root element is <" + std::string(root->name) + ">)"; return false; }
  d.Index(root);
  double unit = 1.0;
  char up = 'Z';
  if (const XNode* as = root->Child("asset")) {
    if (const XNode* u = as->Child("unit")) { const double m = atof(u->Attr("meter").c_str()); if (m > 0 && std::isfinite(m)) unit = m; }
    if (const XNode* ua = as->Child("up_axis")) {
      if (ua->text == "Y_UP") up = 'Y';
      else if (ua->text == "X_UP") out->warnings.push_back("X_UP documents are imported as Z_UP");
    }
  }
  if (opt.unitScale > 0) unit = opt.unitScale;
  if (opt.upAxis) up = opt.upAxis;
  Mat4 conv = Mat4::Scale(unit, unit, unit);
  if (up == 'Y') conv = conv * YUpToZUp();
  d.ParseLibraries(root);
  out->name = file.stem().string();
  out->format = "dae";
  uint32_t budget = 0;
  const XNode* scene = nullptr;
  if (const XNode* sc = root->Child("scene"))
    if (const XNode* ivs = sc->Child("instance_visual_scene")) { auto it = d.byId.find(Ref(ivs->Attr("url"))); if (it != d.byId.end()) scene = it->second; }
  if (!scene)
    for (const XNode* lib : root->Children("library_visual_scenes")) if (!lib->Children("visual_scene").empty()) { scene = lib->Children("visual_scene")[0]; break; }
  if (scene) {
    for (const XNode* n : scene->Children("node")) if (!d.WalkNode(n, conv, 0, &budget)) { if (err) *err = d.error; return false; }
  } else {
    out->warnings.push_back("no visual scene found; geometries placed at the origin");
    for (const XNode* lib : root->Children("library_geometries"))
      for (const XNode* g : lib->Children("geometry")) if (!d.Instantiate(g->Attr("id"), nullptr, conv, "")) { if (err) *err = d.error; return false; }
  }
  if (!d.error.empty()) { if (err) *err = d.error; return false; }
  return true;
}

}  // namespace anishape::io
